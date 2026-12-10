// Host checks for the Wio Tracker L1 Pro internal-flash storage layer: the
// page journal and its key/value binding to the shared PersistentKvBackend.
// The fake flash refuses and misbehaves like the nRF52840 NVMC (R-08): word
// aligned programming that can only clear bits, at most two writes per word
// between erases, a power cut that leaves the cut word half programmed or the
// cut page half erased, and a SoftDevice-owned mode that refuses everything.

#include "../../firmware/targets/wio_tracker_l1_radio_off/src/wio_l1_flash_journal.hpp"
#include "../../firmware/targets/wio_tracker_l1_radio_off/src/wio_l1_journal_kv.hpp"
#include "opentrail/persistent_storage_kv.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

namespace storage = opentrail::wio_l1::storage;
namespace persistence = opentrail::persistence;
using storage::FlashResult;
using storage::JournalStatus;
using storage::RegionState;

int failures = 0;

void check(bool condition, const std::string& message)
{
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message.c_str());
        ++failures;
    }
}

class Random {
public:
    explicit Random(std::uint32_t seed) : state_(seed == 0 ? 0x9E3779B9U : seed) {}
    std::uint32_t next()
    {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 17;
        state_ ^= state_ << 5;
        return state_;
    }

private:
    std::uint32_t state_;
};

class FakeFlash final : public storage::FlashPort {
public:
    explicit FakeFlash(std::uint32_t seed = 1)
        : bytes_(storage::kRegionPages * storage::kPageBytes, 0xFFU),
          writes_(bytes_.size() / 4, 0),
          erases_(storage::kRegionPages, 0),
          random_(seed)
    {
    }

    std::uint32_t page_count() const override { return storage::kRegionPages; }

    FlashResult read(std::uint32_t offset, std::uint8_t* out, std::size_t size) override
    {
        if (powered_off_ || fail_reads_ || out == nullptr || offset > bytes_.size() || size > bytes_.size() - offset) {
            return FlashResult::failed;
        }
        std::memcpy(out, bytes_.data() + offset, size);
        return FlashResult::ok;
    }

    FlashResult erase_page(std::uint32_t page) override
    {
        if (refuse_ || page >= storage::kRegionPages) {
            return FlashResult::refused;
        }
        if (powered_off_) {
            return FlashResult::failed;
        }
        ++operations_;
        ++erases_[page];
        auto* base = bytes_.data() + page * storage::kPageBytes;
        if (cut_now()) {
            // An erase cut short only moves bits towards one.
            for (std::uint32_t index = 0; index < storage::kPageBytes; ++index) {
                base[index] = static_cast<std::uint8_t>(base[index] | (random_.next() & 0xFFU));
            }
            return FlashResult::failed;
        }
        std::fill(base, base + storage::kPageBytes, 0xFFU);
        std::fill(writes_.begin() + page * storage::kPageBytes / 4,
                  writes_.begin() + (page + 1) * storage::kPageBytes / 4, 0);
        return FlashResult::ok;
    }

    FlashResult program_word(std::uint32_t offset, std::uint32_t word) override
    {
        if (refuse_) {
            return FlashResult::refused;
        }
        if ((offset % 4) != 0 || offset >= bytes_.size()) {
            ++violations_;
            return FlashResult::refused;
        }
        if (powered_off_) {
            return FlashResult::failed;
        }
        ++operations_;
        ++programs_;
        auto& count = writes_[offset / 4];
        ++count;
        if (count > 1) {
            ++rewrites_;  // nRF52840 allows two; this journal is designed for one
        }
        if (count > 2) {
            ++violations_;
        }
        std::uint32_t old = load(offset);
        if ((old & word) != word) {
            ++zero_to_one_;  // the NVMC cannot set a bit; the result is old & word
        }
        if (cut_now()) {
            const std::uint32_t partial = word | (random_.next() & ~word);
            store(offset, old & partial);
            return FlashResult::failed;
        }
        store(offset, old & word);
        return FlashResult::ok;
    }

    std::uint32_t load(std::uint32_t offset) const
    {
        return static_cast<std::uint32_t>(bytes_[offset]) | (static_cast<std::uint32_t>(bytes_[offset + 1]) << 8) |
               (static_cast<std::uint32_t>(bytes_[offset + 2]) << 16) |
               (static_cast<std::uint32_t>(bytes_[offset + 3]) << 24);
    }
    void store(std::uint32_t offset, std::uint32_t word)
    {
        for (int index = 0; index < 4; ++index) {
            bytes_[offset + index] = static_cast<std::uint8_t>(word >> (8 * index));
        }
    }

    // Power is cut during operation number `after + 1` (counting from now).
    void cut_after(std::uint64_t after)
    {
        cut_at_ = operations_ + after + 1;
    }
    void reseed(std::uint32_t seed) { random_ = Random(seed); }
    void reboot()
    {
        powered_off_ = false;
        cut_at_ = 0;
    }

    std::vector<std::uint8_t> bytes_;
    std::vector<std::uint8_t> writes_;
    std::vector<std::uint32_t> erases_;
    std::uint64_t operations_{0};
    std::uint64_t programs_{0};
    std::uint64_t violations_{0};
    std::uint64_t rewrites_{0};
    std::uint64_t zero_to_one_{0};
    bool refuse_{false};
    bool fail_reads_{false};
    bool powered_off_{false};

private:
    bool cut_now()
    {
        if (cut_at_ != 0 && operations_ == cut_at_) {
            powered_off_ = true;
            return true;
        }
        return false;
    }

    std::uint64_t cut_at_{0};
    Random random_;
};

std::vector<std::uint8_t> value_of(std::uint32_t tag, std::size_t size)
{
    std::vector<std::uint8_t> value(size);
    for (std::size_t index = 0; index < size; ++index) {
        value[index] = static_cast<std::uint8_t>(tag * 131U + index * 7U + 1U);
    }
    return value;
}

bool read_equals(storage::FlashJournal& journal, const char* key, const std::vector<std::uint8_t>& expected)
{
    std::array<std::uint8_t, storage::kMaxValueBytes> out{};
    std::size_t actual = 0;
    return journal.read(key, out.data(), out.size(), actual) == JournalStatus::ok && actual == expected.size() &&
           std::equal(expected.begin(), expected.end(), out.begin());
}

void test_crc_matches_the_standard_check_value()
{
    const char text[] = "123456789";
    check(storage::crc32(reinterpret_cast<const std::uint8_t*>(text), 9) == 0xCBF43926U, "CRC-32 check value");
    check(storage::crc32(reinterpret_cast<const std::uint8_t*>(text) + 4, 5,
                         storage::crc32(reinterpret_cast<const std::uint8_t*>(text), 4)) == 0xCBF43926U,
          "CRC-32 continues across calls");
}

void test_blank_region_is_formatted_only_when_opened_for_writes()
{
    FakeFlash flash;
    storage::FlashJournal journal(flash);
    const auto read_only = journal.open_read_only();
    check(read_only.state == RegionState::blank, "erased region reads as blank");
    check(flash.operations_ == 0, "read-only open never writes");
    check(journal.write("a/b/c", nullptr, 0) == JournalStatus::not_ready, "a blank region opened read-only refuses writes");
    const auto read_write = journal.open_read_write();
    check(read_write.state == RegionState::journal && read_write.generation == 1, "read-write open formats a blank region");
    check(read_write.live_keys == 0 && read_write.free_bytes == storage::kPageBytes - storage::kPageHeaderBytes,
          "a fresh journal is empty");
    check(flash.erases_ == std::vector<std::uint32_t>(storage::kRegionPages, 0), "formatting erased pages erases nothing");
}

void test_foreign_region_is_never_touched()
{
    FakeFlash flash;
    // Another firmware's data in page 3 (for example a LittleFS image).
    for (std::uint32_t offset = 3 * storage::kPageBytes; offset < 3 * storage::kPageBytes + 300; offset += 4) {
        flash.store(offset, 0x12345678U ^ offset);
    }
    const auto before = flash.bytes_;
    storage::FlashJournal journal(flash);
    check(journal.open_read_only().state == RegionState::foreign, "foreign data is reported as foreign");
    check(journal.open_read_write().state == RegionState::foreign, "read-write open leaves a foreign region closed");
    check(journal.write("a/b/c", reinterpret_cast<const std::uint8_t*>("x"), 1) == JournalStatus::not_ready,
          "a foreign region refuses writes");
    check(flash.bytes_ == before && flash.operations_ == 0, "a foreign region is never erased or programmed");
    check(journal.erase_region() == JournalStatus::ok, "the explicit erase clears it");
    check(journal.open_read_write().state == RegionState::journal, "after the explicit erase the region formats");
}

void test_round_trip_and_arguments()
{
    FakeFlash flash;
    storage::FlashJournal journal(flash);
    static_cast<void>(journal.open_read_write());
    const auto one = value_of(1, 64);
    const auto two = value_of(2, 512);
    check(journal.write("ot_state/ot_config/slot_a", one.data(), one.size()) == JournalStatus::ok, "write succeeds");
    check(read_equals(journal, "ot_state/ot_config/slot_a", one), "read returns the written value");
    check(journal.write("ot_state/ot_config/slot_a", two.data(), two.size()) == JournalStatus::ok, "512 bytes fit");
    check(read_equals(journal, "ot_state/ot_config/slot_a", two), "the newest value wins");
    std::array<std::uint8_t, 16> small{};
    std::size_t actual = 0;
    check(journal.read("ot_state/ot_config/slot_a", small.data(), small.size(), actual) ==
                  JournalStatus::invalid_argument && actual == 512,
          "a short buffer is refused and told the size");
    check(journal.read("ot_state/ot_config/slot_b", small.data(), small.size(), actual) == JournalStatus::not_found,
          "absent key is not found");
    check(journal.erase("ot_state/ot_config/slot_b") == JournalStatus::not_found, "erasing an absent key changes nothing");
    check(journal.erase("ot_state/ot_config/slot_a") == JournalStatus::ok, "erase succeeds");
    check(journal.contains("ot_state/ot_config/slot_a") == JournalStatus::not_found, "erased key is gone");
    check(journal.write("ot_state/ot_config/empty", nullptr, 0) == JournalStatus::ok, "an empty value is a value");
    check(journal.contains("ot_state/ot_config/empty") == JournalStatus::ok, "the empty value is present");

    const auto big = value_of(3, storage::kMaxValueBytes + 1);
    const std::string long_key(storage::kMaxKeyBytes + 1, 'a');
    for (const char* bad : {"", "Upper/case", "space key", "dash-key", static_cast<const char*>(nullptr)}) {
        check(journal.write(bad, one.data(), one.size()) == JournalStatus::invalid_argument, "bad key refused");
    }
    check(journal.write(long_key.c_str(), one.data(), one.size()) == JournalStatus::invalid_argument, "long key refused");
    check(journal.write("a/b/c", big.data(), big.size()) == JournalStatus::invalid_argument, "513 bytes refused");
    check(journal.write("a/b/c", nullptr, 4) == JournalStatus::invalid_argument, "null data refused");
    check(flash.violations_ == 0 && flash.zero_to_one_ == 0 && flash.rewrites_ == 0,
          "every word was programmed once, from erased");
}

void test_live_limit_refuses_before_any_change()
{
    FakeFlash flash;
    storage::FlashJournal journal(flash);
    static_cast<void>(journal.open_read_write());
    const auto value = value_of(4, 200);
    int stored = 0;
    JournalStatus status = JournalStatus::ok;
    while (status == JournalStatus::ok && stored < 100) {
        const std::string key = "k/" + std::to_string(stored);
        status = journal.write(key.c_str(), value.data(), value.size());
        if (status == JournalStatus::ok) {
            ++stored;
        }
    }
    check(status == JournalStatus::no_space, "the live limit refuses");
    check(stored == static_cast<int>(storage::kMaxLiveBytes / storage::entry_footprint(4, 200)),
          "the live limit is the documented 2048 bytes");
    const auto programs = flash.programs_;
    const auto erases = flash.erases_;
    check(journal.write("k/new", value.data(), value.size()) == JournalStatus::no_space &&
              flash.programs_ == programs && flash.erases_ == erases,
          "a refused write changes no flash");
    check(journal.write("k/0", value_of(5, 200).data(), 200) == JournalStatus::ok,
          "replacing an existing key at the limit still works");
    check(journal.erase("k/1") == JournalStatus::ok && journal.write("k/new", value.data(), value.size()) == JournalStatus::ok,
          "erasing frees room");
}

void test_compaction_spreads_wear_and_survives_reopen()
{
    FakeFlash flash;
    storage::FlashJournal journal(flash);
    static_cast<void>(journal.open_read_write());
    const char* keys[] = {"ot_state/ot_config/slot_a", "ot_state/ot_config/slot_b", "ot_state/ot_proto/slot_a",
                          "ot_v1/owner/owner_v0"};
    std::vector<std::vector<std::uint8_t>> latest(4);
    bool all_ok = true;
    constexpr int kWrites = 20000;
    for (int index = 0; index < kWrites; ++index) {
        const int slot = index % 4;
        latest[slot] = value_of(static_cast<std::uint32_t>(index), slot == 3 ? 32 : 64);
        all_ok = all_ok && journal.write(keys[slot], latest[slot].data(), latest[slot].size()) == JournalStatus::ok;
        all_ok = all_ok && read_equals(journal, keys[slot], latest[slot]);
    }
    check(all_ok, "20000 writes and read-backs succeed across compactions");
    const auto [low, high] = std::minmax_element(flash.erases_.begin(), flash.erases_.end());
    check(*high - *low <= 1, "every page of the ring wears the same");
    check(flash.violations_ == 0 && flash.zero_to_one_ == 0 && flash.rewrites_ == 0,
          "no word was programmed twice or against a cleared bit");
    storage::FlashJournal reopened(flash);
    const auto report = reopened.open_read_write();
    check(report.state == RegionState::journal && report.live_keys == 4 && report.stale_pages == 0, "reopen finds the live set");
    for (int slot = 0; slot < 4; ++slot) {
        check(read_equals(reopened, keys[slot], latest[slot]), "reopened values equal the last written");
    }
    std::printf("wear: %d writes of 32-64 B, erases per page %u..%u\n", kWrites, *low, *high);
}


// Builds a journal with p/a = old, p/b = keep and, when `fill`, a filler key
// rewritten until the next p/a write must compact.
struct Prepared {
    FakeFlash flash;
    std::vector<std::uint8_t> old_a;
    std::vector<std::uint8_t> keep_b;
    std::vector<std::uint8_t> filler;
};

Prepared prepare(bool fill)
{
    Prepared prepared;
    storage::FlashJournal journal(prepared.flash);
    static_cast<void>(journal.open_read_write());
    prepared.old_a = value_of(10, 64);
    prepared.keep_b = value_of(11, 32);
    static_cast<void>(journal.write("p/a", prepared.old_a.data(), prepared.old_a.size()));
    static_cast<void>(journal.write("p/b", prepared.keep_b.data(), prepared.keep_b.size()));
    if (fill) {
        std::uint32_t tag = 100;
        while (journal.report().free_bytes >= storage::entry_footprint(3, 200) && tag < 200) {
            prepared.filler = value_of(tag++, 200);
            static_cast<void>(journal.write("p/f", prepared.filler.data(), prepared.filler.size()));
        }
        const std::uint32_t rest = journal.report().free_bytes;
        if (rest >= storage::entry_footprint(3, 64)) {
            // One filler sized to use the page exactly: footprint(3, rest - 19) == rest.
            prepared.filler = value_of(tag, rest - 19);
            static_cast<void>(journal.write("p/f", prepared.filler.data(), prepared.filler.size()));
        }
        check(journal.report().free_bytes < storage::entry_footprint(3, 64), "the filler leaves no room for p/a");
    }
    return prepared;
}

void sweep_power_cuts(bool fill)
{
    const std::string label = fill ? "compacting write" : "plain write";
    const Prepared base = prepare(fill);
    const auto next_a = value_of(20, 64);
    const auto third_a = value_of(21, 48);

    FakeFlash measure = base.flash;
    storage::FlashJournal measuring(measure);
    static_cast<void>(measuring.open_read_write());
    const auto before = measure.operations_;
    check(measuring.write("p/a", next_a.data(), next_a.size()) == JournalStatus::ok, label + ": uncut write succeeds");
    const auto total = measure.operations_ - before;
    check(!fill || measure.erases_ != base.flash.erases_, label + ": the write compacts");

    int kept_old = 0;
    int got_new = 0;
    // cut == total: the cut comes after the write's last operation.
    for (std::uint64_t cut = 0; cut <= total; ++cut) {
        for (int second_cut = 0; second_cut < 2; ++second_cut) {
            FakeFlash flash = base.flash;
            flash.reseed(static_cast<std::uint32_t>(cut * 7919U + second_cut + 1));
            storage::FlashJournal journal(flash);
            static_cast<void>(journal.open_read_write());
            flash.cut_after(cut);
            const auto status = journal.write("p/a", next_a.data(), next_a.size());
            const std::string at = label + " cut at operation " + std::to_string(cut + 1) + "/" + std::to_string(total);
            if (cut < total) {
                check(status == JournalStatus::uncertain, at + ": a cut write reports uncertain");
                check(journal.write("p/b", base.keep_b.data(), base.keep_b.size()) == JournalStatus::not_ready,
                      at + ": the journal latches closed after an uncertain write");
            } else {
                check(status == JournalStatus::ok, at + ": a write finished before the cut succeeds");
            }
            flash.reboot();
            if (second_cut != 0) {
                // A second cut during the repair at the next start.
                storage::FlashJournal repairing(flash);
                flash.cut_after(0);
                static_cast<void>(repairing.open_read_write());
                flash.reboot();
            }
            storage::FlashJournal after(flash);
            const auto report = after.open_read_write();
            check(report.state == RegionState::journal && report.stale_pages == 0, at + ": reopens as a clean journal");
            const bool old_value = read_equals(after, "p/a", base.old_a);
            const bool new_value = read_equals(after, "p/a", next_a);
            check(old_value || new_value, at + ": p/a is the old or the new value, never anything else");
            check(cut < total || new_value, at + ": a finished write keeps the new value");
            kept_old += old_value ? 1 : 0;
            got_new += new_value ? 1 : 0;
            check(read_equals(after, "p/b", base.keep_b), at + ": the untouched key survives");
            if (fill) {
                check(read_equals(after, "p/f", base.filler), at + ": the filler survives");
            }
            check(after.write("p/a", third_a.data(), third_a.size()) == JournalStatus::ok &&
                      read_equals(after, "p/a", third_a),
                  at + ": the next write works");
            check(flash.violations_ == 0, at + ": no word was written more than twice");
        }
    }
    check(kept_old > 0 && got_new > 0, label + ": cuts produced both outcomes");
    std::printf("power cuts, %s: %llu operations, %d cuts kept the old value, %d the new\n", label.c_str(),
                static_cast<unsigned long long>(total), kept_old, got_new);
}

void test_random_cuts_over_a_long_run()
{
    FakeFlash flash(77);
    Random random(1234);
    const char* keys[] = {"r/0", "r/1", "r/2", "r/3", "r/4", "r/5"};
    std::vector<std::vector<std::uint8_t>> committed(6);
    std::vector<bool> present(6, false);
    auto journal = std::make_unique<storage::FlashJournal>(flash);
    static_cast<void>(journal->open_read_write());
    int cuts = 0;
    bool consistent = true;
    for (int step = 0; step < 4000 && consistent; ++step) {
        const auto slot = random.next() % 6;
        const bool erase = present[slot] && random.next() % 8 == 0;
        const auto value = value_of(random.next(), 1 + random.next() % 300);
        const bool cut = random.next() % 40 == 0;
        if (cut) {
            flash.cut_after(random.next() % 30);
        }
        const auto status = erase ? journal->erase(keys[slot]) : journal->write(keys[slot], value.data(), value.size());
        if (status == JournalStatus::ok) {
            committed[slot] = erase ? std::vector<std::uint8_t>{} : value;
            present[slot] = !erase;
        }
        consistent = cut || status == JournalStatus::ok;
        if (cut) {
            cuts += flash.powered_off_ ? 1 : 0;
            flash.reboot();  // a cut beyond this write's operations simply did not happen
            journal = std::make_unique<storage::FlashJournal>(flash);
            consistent = journal->open_read_write().state == RegionState::journal;
            for (std::size_t index = 0; index < 6 && consistent; ++index) {
                const bool attempted = index == slot && status != JournalStatus::ok;
                std::array<std::uint8_t, storage::kMaxValueBytes> out{};
                std::size_t size = 0;
                const auto read = journal->read(keys[index], out.data(), out.size(), size);
                const std::vector<std::uint8_t> now(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(size));
                const bool matches_committed =
                    present[index] ? (read == JournalStatus::ok && now == committed[index]) : read == JournalStatus::not_found;
                const bool matches_attempt =
                    attempted && (erase ? read == JournalStatus::not_found : (read == JournalStatus::ok && now == value));
                consistent = matches_committed || matches_attempt;
                if (consistent && matches_attempt && !matches_committed) {
                    committed[index] = erase ? std::vector<std::uint8_t>{} : value;
                    present[index] = !erase;
                }
            }
        }
    }
    check(consistent, "random cuts over 4000 steps never lose or mix a value");
    check(flash.violations_ == 0, "random cuts never make a word be written more than twice");
    std::printf("random run: 4000 steps, %d power cuts, erases per page %u..%u\n", cuts,
                *std::min_element(flash.erases_.begin(), flash.erases_.end()),
                *std::max_element(flash.erases_.begin(), flash.erases_.end()));
}

void test_softdevice_refusal_changes_nothing()
{
    Prepared prepared = prepare(true);
    storage::FlashJournal journal(prepared.flash);
    static_cast<void>(journal.open_read_write());
    const auto before = prepared.flash.bytes_;
    prepared.flash.refuse_ = true;
    const auto next = value_of(30, 64);
    check(journal.write("p/a", next.data(), next.size()) == JournalStatus::not_ready,
          "a write the flash refuses reports not_ready");
    check(prepared.flash.bytes_ == before, "a refused write changes nothing");
    check(journal.writable(), "a clean refusal does not latch the journal");
    prepared.flash.refuse_ = false;
    check(journal.write("p/a", next.data(), next.size()) == JournalStatus::ok && read_equals(journal, "p/a", next),
          "the write works once the flash is free");
}

void test_read_only_open_leaves_stale_pages()
{
    // Cut after the new page is sealed but before the old page is erased.
    const Prepared base = prepare(true);
    const auto next = value_of(40, 64);
    std::uint64_t seal_cut = 0;
    for (std::uint64_t cut = 0; cut < 2000; ++cut) {
        FakeFlash flash = base.flash;
        storage::FlashJournal journal(flash);
        static_cast<void>(journal.open_read_write());
        flash.cut_after(cut);
        static_cast<void>(journal.write("p/a", next.data(), next.size()));
        flash.reboot();
        storage::FlashJournal probe(flash);
        const auto report = probe.open_read_only();
        if (report.state == RegionState::journal && report.generation == 2 && report.stale_pages == 1) {
            seal_cut = cut;
            const auto operations = flash.operations_;
            check(read_equals(probe, "p/b", base.keep_b), "read-only open reads the sealed copy");
            check(probe.write("p/b", base.keep_b.data(), base.keep_b.size()) == JournalStatus::not_ready,
                  "read-only open refuses writes");
            check(flash.operations_ == operations, "read-only open does not erase the stale page");
            storage::FlashJournal repaired(flash);
            check(repaired.open_read_write().stale_pages == 0, "read-write open erases the stale page");
            break;
        }
    }
    check(seal_cut > 0, "the seal-then-erase window exists");
}

void test_torn_header_tail_forces_compaction()
{
    FakeFlash flash;
    storage::FlashJournal journal(flash);
    static_cast<void>(journal.open_read_write());
    const auto value = value_of(50, 64);
    static_cast<void>(journal.write("t/a", value.data(), value.size()));
    const auto report = journal.report();
    const std::uint32_t end = report.authoritative_page * storage::kPageBytes + storage::kPageBytes - report.free_bytes;
    // Only the first header word of a new entry reached flash.
    check(flash.program_word(end, 0x00400003U) == FlashResult::ok, "fake accepts the torn header");
    storage::FlashJournal reopened(flash);
    const auto torn = reopened.open_read_write();
    check(torn.torn_tail && torn.free_bytes == 0, "a torn header ends the log and fills the page");
    const auto next = value_of(51, 64);
    check(reopened.write("t/b", next.data(), next.size()) == JournalStatus::ok, "the next write compacts past it");
    check(read_equals(reopened, "t/a", value) && read_equals(reopened, "t/b", next), "values survive the torn tail");
    check(reopened.report().generation == 2, "compaction moved to the next page");
}

void test_shared_kv_seam_round_trip()
{
    FakeFlash flash;
    {
        storage::FlashJournal journal(flash);
        static_cast<void>(journal.open_read_write());
        storage::JournalKvBackend backend(journal);
        persistence::PersistentStorageKv store(backend);
        std::array<std::uint8_t, persistence::kPersistentSlotBytes> slot{};
        const auto first = store.read_slot(persistence::StorageDomain::configuration, 0, {slot.data(), slot.size()});
        check(first.read() && std::all_of(slot.begin(), slot.end(), [](std::uint8_t b) { return b == 0xFFU; }),
              "a never-written slot reads erased");
        check(store.erase_slot(persistence::StorageDomain::configuration, 0) == persistence::StorageError::none,
              "erasing an absent slot works");
        const auto data = value_of(60, persistence::kPersistentSlotBytes);
        check(store.write_slot(persistence::StorageDomain::configuration, 0, 0, {data.data(), data.size()}) ==
                      persistence::StorageError::none &&
                  store.sync_slot(persistence::StorageDomain::configuration, 0) == persistence::StorageError::none,
              "shared adapter writes and syncs through the journal");
        check(journal.contains("ot_state/ot_config/slot_a") == JournalStatus::ok,
              "the slot is stored as partition/namespace/key");
    }
    storage::FlashJournal journal(flash);
    static_cast<void>(journal.open_read_write());
    storage::JournalKvBackend backend(journal);
    persistence::PersistentStorageKv store(backend);
    std::array<std::uint8_t, persistence::kPersistentSlotBytes> slot{};
    const auto data = value_of(60, persistence::kPersistentSlotBytes);
    check(store.read_slot(persistence::StorageDomain::configuration, 0, {slot.data(), slot.size()}).read() &&
              std::equal(data.begin(), data.end(), slot.begin()),
          "the slot survives a restart");

    // Backend contract: one staged mutation, committed only for its namespace.
    const std::uint8_t byte = 0x42;
    check(backend.write_blob("ot_state", "ot_proto", "slot_a", &byte, 1) == persistence::PersistentKvBackendError::none,
          "a write is staged");
    check(backend.write_blob("ot_state", "ot_proto", "slot_b", &byte, 1) ==
              persistence::PersistentKvBackendError::invalid_argument,
          "a second staged mutation is refused");
    check(backend.commit("ot_state", "ot_counter") == persistence::PersistentKvBackendError::invalid_argument &&
              !backend.pending() && journal.contains("ot_state/ot_proto/slot_a") == JournalStatus::not_found,
          "a commit for another namespace applies nothing");
    check(backend.commit("ot_state", "ot_proto") == persistence::PersistentKvBackendError::none,
          "a commit with nothing staged is fine");
    check(backend.erase_key("ot_state", "ot_proto", "slot_a") == persistence::PersistentKvBackendError::not_found,
          "erasing an absent key is not found");
    check(backend.write_blob("ot_state", "sixteen_chars_xx", "k", &byte, 1) ==
              persistence::PersistentKvBackendError::invalid_argument,
          "names longer than 15 are refused");
    check(backend.write_blob("ot_state", "ot/proto", "k", &byte, 1) ==
              persistence::PersistentKvBackendError::invalid_argument,
          "a separator inside a name is refused");

    // A refused flash surfaces as io_failure and the shared adapter then
    // demands an erase before the slot is written again.
    flash.refuse_ = true;
    check(store.erase_slot(persistence::StorageDomain::protocol_state, 1) == persistence::StorageError::none,
          "erase of an absent slot needs no flash");
    const auto other = value_of(61, persistence::kPersistentSlotBytes);
    check(store.write_slot(persistence::StorageDomain::protocol_state, 1, 0, {other.data(), other.size()}) ==
              persistence::StorageError::none,
          "a write is staged in the shared adapter");
    check(store.sync_slot(persistence::StorageDomain::protocol_state, 1) == persistence::StorageError::io_failure,
          "a refused flash is an io_failure");
    check(store.write_slot(persistence::StorageDomain::protocol_state, 1, 0, {other.data(), other.size()}) ==
              persistence::StorageError::write_requires_erase,
          "the slot is uncertain until erased");
    flash.refuse_ = false;
}


void test_cut_first_format_never_bricks_the_region()
{
    // A power cut at every step of the first format, and again during the
    // repair that follows: the region must end as a journal, never foreign.
    FakeFlash measure;
    storage::FlashJournal measuring(measure);
    static_cast<void>(measuring.open_read_write());
    const auto total = measure.operations_;
    check(total == 4, "a first format is three header words and the seal");
    int recovered = 0;
    for (std::uint64_t cut = 0; cut < total; ++cut) {
        for (std::uint64_t second = 0; second <= total + 1; ++second) {
            FakeFlash flash(static_cast<std::uint32_t>(cut * 31 + second + 5));
            {
                storage::FlashJournal journal(flash);
                flash.cut_after(cut);
                static_cast<void>(journal.open_read_write());
                flash.reboot();
            }
            storage::FlashJournal probe(flash);
            const auto state = probe.open_read_only().state;
            check(state == RegionState::blank, "a cut first format reads as blank, not foreign");
            {
                // The repair erases the unfinished page and formats again; cut it too.
                storage::FlashJournal journal(flash);
                flash.cut_after(second);
                static_cast<void>(journal.open_read_write());
                flash.reboot();
            }
            storage::FlashJournal after(flash);
            const auto report = after.open_read_write();
            const auto value = value_of(70, 16);
            const bool ok = report.state == RegionState::journal &&
                            after.write("f/a", value.data(), value.size()) == JournalStatus::ok &&
                            read_equals(after, "f/a", value);
            check(ok, "after cuts in the first format the region formats and works");
            recovered += ok ? 1 : 0;
        }
    }
    std::printf("first format: %llu operations, %d cut pairs recovered\n", static_cast<unsigned long long>(total),
                recovered);
}

void test_cut_erase_of_leftover_pages_never_bricks_the_region()
{
    // Unfinished headers in pages 0, 2 and 5 (cut formats); the format that
    // follows erases them, and each erase is cut in turn.
    FakeFlash base;
    for (std::uint32_t page : {0U, 2U, 5U}) {
        base.store(page * storage::kPageBytes, storage::kPageMagic);
        base.store(page * storage::kPageBytes + 4, 1U);
    }
    storage::FlashJournal probe(base);
    check(probe.open_read_only().state == RegionState::blank, "unfinished headers read as blank");
    FakeFlash measure = base;
    storage::FlashJournal measuring(measure);
    static_cast<void>(measuring.open_read_write());
    const auto total = measure.operations_;
    for (std::uint64_t cut = 0; cut < total; ++cut) {
        FakeFlash flash = base;
        flash.reseed(static_cast<std::uint32_t>(cut + 99));
        {
            storage::FlashJournal journal(flash);
            flash.cut_after(cut);
            static_cast<void>(journal.open_read_write());
            flash.reboot();
        }
        storage::FlashJournal after(flash);
        const auto report = after.open_read_write();
        check(report.state == RegionState::journal && report.stale_pages == 0,
              "a cut erase of a leftover page leaves a region that formats (cut " + std::to_string(cut + 1) + ")");
    }
}

void test_read_failure_is_not_absence()
{
    FakeFlash flash;
    storage::FlashJournal journal(flash);
    static_cast<void>(journal.open_read_write());
    const auto one = value_of(80, 40);
    const auto two = value_of(81, 40);
    static_cast<void>(journal.write("x/a", one.data(), one.size()));
    flash.fail_reads_ = true;
    std::array<std::uint8_t, 64> out{};
    std::size_t size = 0;
    check(journal.write("x/a", two.data(), two.size()) == JournalStatus::not_ready, "a failed lookup refuses the write");
    check(journal.erase("x/a") == JournalStatus::not_ready, "a failed lookup refuses the erase");
    check(journal.contains("x/a") == JournalStatus::not_ready, "a failed lookup is not 'absent'");
    check(journal.read("x/a", out.data(), out.size(), size) == JournalStatus::not_ready, "a failed read is not 'absent'");
    flash.fail_reads_ = false;
    check(read_equals(journal, "x/a", one) && journal.report().live_keys == 1, "nothing changed and the key is listed once");
}
}  // namespace

int main()
{
    test_crc_matches_the_standard_check_value();
    test_blank_region_is_formatted_only_when_opened_for_writes();
    test_foreign_region_is_never_touched();
    test_round_trip_and_arguments();
    test_live_limit_refuses_before_any_change();
    test_compaction_spreads_wear_and_survives_reopen();
    sweep_power_cuts(false);
    sweep_power_cuts(true);
    test_random_cuts_over_a_long_run();
    test_softdevice_refusal_changes_nothing();
    test_read_only_open_leaves_stale_pages();
    test_torn_header_tail_forces_compaction();
    test_shared_kv_seam_round_trip();
    test_cut_first_format_never_bricks_the_region();
    test_cut_erase_of_leftover_pages_never_bricks_the_region();
    test_read_failure_is_not_absence();
    if (failures != 0) {
        std::fprintf(stderr, "%d Wio storage check(s) failed\n", failures);
        return 1;
    }
    std::printf("Wio Tracker L1 storage tests passed\n");
    return 0;
}
