#include "wio_l1_flash_journal.hpp"

#include <cstring>

namespace opentrail::wio_l1::storage {
namespace {

constexpr std::uint32_t kErasedWord = 0xFFFFFFFFU;
constexpr std::uint32_t kSealedWord = 0x00000000U;
constexpr std::uint32_t kCommitWord = 0x00000000U;
constexpr std::uint8_t kFlagValue = 0x00U;
constexpr std::uint8_t kFlagTombstone = 0x01U;

constexpr std::uint32_t page_base(std::uint32_t page)
{
    return page * kPageBytes;
}

constexpr std::uint32_t entry_header_word(std::size_t key_bytes, std::uint8_t flags, std::size_t value_bytes)
{
    return static_cast<std::uint32_t>(key_bytes) | (static_cast<std::uint32_t>(flags) << 8) |
           (static_cast<std::uint32_t>(value_bytes) << 16);
}

void put_word(std::uint8_t* out, std::uint32_t word)
{
    out[0] = static_cast<std::uint8_t>(word);
    out[1] = static_cast<std::uint8_t>(word >> 8);
    out[2] = static_cast<std::uint8_t>(word >> 16);
    out[3] = static_cast<std::uint8_t>(word >> 24);
}

std::uint32_t entry_crc(std::uint32_t header, const std::uint8_t* data, std::size_t size)
{
    std::uint8_t header_bytes[4]{};
    put_word(header_bytes, header);
    return crc32(data, size, crc32(header_bytes, sizeof(header_bytes)));
}

// Runs a cleanup when the enclosing scope ends, on every return path.
template <typename Cleanup>
class OnExit {
public:
    explicit OnExit(Cleanup cleanup) : cleanup_(cleanup) {}
    ~OnExit() { cleanup_(); }
    OnExit(const OnExit&) = delete;
    OnExit& operator=(const OnExit&) = delete;

private:
    Cleanup cleanup_;
};

}  // namespace

void secure_wipe(void* data, std::size_t size)
{
    auto* bytes = static_cast<volatile std::uint8_t*>(data);
    while (size > 0) {
        *bytes = 0;
        ++bytes;
        --size;
    }
}

const char* region_state_name(RegionState state)
{
    switch (state) {
    case RegionState::unread:
        return "unread";
    case RegionState::blank:
        return "blank";
    case RegionState::journal:
        return "journal";
    case RegionState::foreign:
        return "foreign";
    case RegionState::unreadable:
        return "unreadable";
    }
    return "unknown";
}

const char* journal_status_name(JournalStatus status)
{
    switch (status) {
    case JournalStatus::ok:
        return "ok";
    case JournalStatus::not_found:
        return "not_found";
    case JournalStatus::invalid_argument:
        return "invalid_argument";
    case JournalStatus::no_space:
        return "no_space";
    case JournalStatus::not_ready:
        return "not_ready";
    case JournalStatus::uncertain:
        return "uncertain";
    }
    return "unknown";
}

std::uint32_t crc32(const std::uint8_t* data, std::size_t size, std::uint32_t crc)
{
    // CRC-32 (IEEE 802.3, reflected 0xEDB88320), four bits per step.
    static constexpr std::uint32_t kNibble[16] = {
        0x00000000U, 0x1DB71064U, 0x3B6E20C8U, 0x26D930ACU, 0x76DC4190U, 0x6B6B51F4U, 0x4DB26158U, 0x5005713CU,
        0xEDB88320U, 0xF00F9344U, 0xD6D6A3E8U, 0xCB61B38CU, 0x9B64C2B0U, 0x86D3D2D4U, 0xA00AE278U, 0xBDBDF21CU};
    crc = ~crc;
    for (std::size_t index = 0; index < size; ++index) {
        crc ^= data[index];
        crc = (crc >> 4) ^ kNibble[crc & 0x0FU];
        crc = (crc >> 4) ^ kNibble[crc & 0x0FU];
    }
    return ~crc;
}

FlashJournal::FlashJournal(FlashPort& flash) : flash_(flash) {}

FlashJournal::~FlashJournal()
{
    wipe_scratch();
}

void FlashJournal::wipe_scratch()
{
    secure_wipe(scratch_.data(), scratch_.size());
}

bool FlashJournal::scratch_clear() const
{
    for (const auto byte : scratch_) {
        if (byte != 0) {
            return false;
        }
    }
    return true;
}

bool FlashJournal::valid_key(const char* key, std::size_t& length)
{
    length = 0;
    if (key == nullptr) {
        return false;
    }
    while (key[length] != '\0') {
        const char c = key[length];
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '/';
        if (!allowed || length >= kMaxKeyBytes) {
            return false;
        }
        ++length;
    }
    return length > 0;
}

bool FlashJournal::read_word(std::uint32_t offset, std::uint32_t& word)
{
    std::uint8_t bytes[4]{};
    if (flash_.read(offset, bytes, sizeof(bytes)) != FlashResult::ok) {
        return false;
    }
    word = static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);
    return true;
}

bool FlashJournal::page_erased(std::uint32_t page, bool& erased)
{
    std::uint8_t chunk[64]{};
    const ScopedWipe wipe_chunk(chunk, sizeof(chunk));
    erased = true;
    for (std::uint32_t at = 0; at < kPageBytes; at += sizeof(chunk)) {
        if (flash_.read(page_base(page) + at, chunk, sizeof(chunk)) != FlashResult::ok) {
            return false;
        }
        for (const auto byte : chunk) {
            if (byte != 0xFFU) {
                erased = false;
                return true;
            }
        }
    }
    return true;
}

bool FlashJournal::page_body_is_entries(std::uint32_t page)
{
    const OnExit wipe([this] { wipe_scratch(); });
    const std::uint32_t page_end = page_base(page) + kPageBytes;
    std::uint32_t offset = page_base(page) + kPageHeaderBytes;
    while (offset + kEntryOverheadBytes <= page_end) {
        std::uint32_t w0 = 0;
        if (!read_word(offset, w0)) {
            return false;
        }
        if (w0 == kErasedWord) {
            break;
        }
        Entry entry{};
        bool torn_header = false;
        if (!parse_entry(offset, page_end, entry, torn_header) || torn_header || !entry.valid) {
            return false;
        }
        offset += entry_footprint(entry.key_bytes, entry.value_bytes);
    }
    std::uint8_t chunk[16]{};
    const ScopedWipe wipe_chunk(chunk, sizeof(chunk));
    while (offset < page_end) {
        const std::uint32_t take = page_end - offset < sizeof(chunk) ? page_end - offset : sizeof(chunk);
        if (flash_.read(offset, chunk, take) != FlashResult::ok) {
            return false;
        }
        for (std::uint32_t index = 0; index < take; ++index) {
            if (chunk[index] != 0xFFU) {
                return false;
            }
        }
        offset += take;
    }
    return true;
}

FlashJournal::PageInfo FlashJournal::classify_page(std::uint32_t page)
{
    bool erased = false;
    if (!page_erased(page, erased)) {
        return {PageKind::unreadable, 0};
    }
    if (erased) {
        return {PageKind::erased, 0};
    }
    std::uint32_t header[4]{};
    for (std::uint32_t index = 0; index < 4; ++index) {
        if (!read_word(page_base(page) + index * kWordBytes, header[index])) {
            return {PageKind::unreadable, 0};
        }
    }
    if (header[0] == kPageMagic && header[2] == ~header[1]) {
        // A seal word that is not exactly zero (never written, or cut while
        // being programmed) leaves the page unsealed: its copy is not trusted.
        return {header[3] == kSealedWord ? PageKind::sealed : PageKind::unsealed, header[1]};
    }
    // With no sealed page anywhere, the only unfinished page of ours is the
    // first format: page 0, generation 1 (format_fresh). A cut while it was
    // programmed, or a cut while it was erased again, leaves every word
    // between erased and written: the magic word keeps every magic bit,
    // generation keeps bit 0, its complement keeps all bits but bit 0, and
    // the body stays erased. The seal word can hold anything (a cut seal,
    // then a cut erase). Pages of later generations are only ever unfinished
    // beside a sealed page, where any other page is stale anyway. Anything
    // else is somebody else's data and stays untouched.
    if (page == 0 && (header[0] & kPageMagic) == kPageMagic && (header[1] & 1U) != 0 &&
        (header[2] | 1U) == kErasedWord && page_body_is_entries(page)) {
        return {PageKind::unsealed, 0};
    }
    return {PageKind::other, 0};
}

bool FlashJournal::parse_entry(std::uint32_t offset, std::uint32_t page_end, Entry& entry, bool& torn_header)
{
    entry = Entry{};
    entry.offset = offset;
    torn_header = false;
    std::uint32_t w0 = 0;
    std::uint32_t w1 = 0;
    if (!read_word(offset, w0) || !read_word(offset + kWordBytes, w1)) {
        return false;
    }
    const auto key_bytes = static_cast<std::uint8_t>(w0 & 0xFFU);
    const auto flags = static_cast<std::uint8_t>((w0 >> 8) & 0xFFU);
    const auto value_bytes = static_cast<std::uint16_t>(w0 >> 16);
    if (w1 != ~w0 || key_bytes == 0 || key_bytes > kMaxKeyBytes || value_bytes > kMaxValueBytes ||
        (flags != kFlagValue && flags != kFlagTombstone) || (flags == kFlagTombstone && value_bytes != 0) ||
        entry_footprint(key_bytes, value_bytes) > page_end - offset) {
        // The header itself is incomplete or not ours: its length cannot be
        // trusted, so the log ends here and the page takes no more appends.
        torn_header = true;
        return true;
    }
    entry.key_bytes = key_bytes;
    entry.value_bytes = value_bytes;
    entry.tombstone = flags == kFlagTombstone;
    std::uint32_t stored_crc = 0;
    std::uint32_t commit = 0;
    const std::size_t data_bytes = static_cast<std::size_t>(key_bytes) + value_bytes;
    if (!read_word(offset + 2 * kWordBytes, stored_crc) ||
        flash_.read(offset + 3 * kWordBytes, scratch_.data(), data_bytes) != FlashResult::ok ||
        !read_word(offset + entry_footprint(key_bytes, value_bytes) - kWordBytes, commit)) {
        return false;
    }
    entry.valid = commit == kCommitWord && stored_crc == entry_crc(w0, scratch_.data(), data_bytes);
    return true;
}

int FlashJournal::live_key_equals(const Live& live, const char* key, std::size_t key_length)
{
    if (live.key_bytes != key_length) {
        return 0;
    }
    std::uint8_t stored[kMaxKeyBytes]{};
    const OnExit wipe([&stored] { secure_wipe(stored, sizeof(stored)); });
    if (flash_.read(page_base(page_) + live.offset + 3 * kWordBytes, stored, key_length) != FlashResult::ok) {
        return -1;
    }
    return std::memcmp(stored, key, key_length) == 0 ? 1 : 0;
}

int FlashJournal::find_live(const char* key, std::size_t key_length)
{
    for (int index = 0; index < live_count_; ++index) {
        const int equal = live_key_equals(live_[static_cast<std::size_t>(index)], key, key_length);
        if (equal != 0) {
            return equal > 0 ? index : -1;
        }
    }
    return live_count_;
}

std::uint32_t FlashJournal::live_bytes_except(int skip) const
{
    std::uint32_t bytes = 0;
    for (int index = 0; index < live_count_; ++index) {
        if (index != skip) {
            const auto& live = live_[static_cast<std::size_t>(index)];
            bytes += entry_footprint(live.key_bytes, live.value_bytes);
        }
    }
    return bytes;
}

void FlashJournal::index_set(int at, const Live& live)
{
    live_[static_cast<std::size_t>(at)] = live;
    if (at == live_count_) {
        ++live_count_;
    }
}

void FlashJournal::index_remove(int at)
{
    for (int index = at; index + 1 < live_count_; ++index) {
        live_[static_cast<std::size_t>(index)] = live_[static_cast<std::size_t>(index + 1)];
    }
    --live_count_;
}

bool FlashJournal::build_index(std::uint32_t page, PageScan& scan)
{
    // page_ must name this page for the key comparisons below.
    page_ = page;
    live_count_ = 0;
    scan = PageScan{};
    const std::uint32_t page_end = page_base(page) + kPageBytes;
    std::uint32_t offset = page_base(page) + kPageHeaderBytes;
    while (offset + kEntryOverheadBytes <= page_end) {
        std::uint32_t w0 = 0;
        if (!read_word(offset, w0)) {
            return false;
        }
        if (w0 == kErasedWord) {
            break;
        }
        Entry entry{};
        bool torn_header = false;
        if (!parse_entry(offset, page_end, entry, torn_header)) {
            return false;
        }
        if (torn_header) {
            scan.torn = true;
            break;
        }
        if (entry.valid) {
            char key[kMaxKeyBytes]{};
            std::memcpy(key, scratch_.data(), entry.key_bytes);
            const int at = find_live(key, entry.key_bytes);
            secure_wipe(key, sizeof(key));
            if (at < 0) {
                return false;
            }
            if (entry.tombstone) {
                if (at < live_count_) {
                    index_remove(at);
                }
            } else {
                if (at == live_count_ && live_count_ == static_cast<int>(kMaxLiveKeys)) {
                    return false;  // more live keys than this journal ever writes
                }
                index_set(at, {static_cast<std::uint16_t>(offset - page_base(page)), entry.key_bytes,
                               entry.value_bytes});
            }
        }
        offset += entry_footprint(entry.key_bytes, entry.value_bytes);
    }
    scan.end = offset;
    return true;
}

JournalStatus FlashJournal::fail_uncertain()
{
    faulted_ = true;
    open_ = false;
    writable_ = false;
    return JournalStatus::uncertain;
}

JournalStatus FlashJournal::program(std::uint32_t offset, std::uint32_t word)
{
    if (word == kErasedWord) {
        return JournalStatus::ok;  // erased already; programming all ones changes nothing
    }
    const auto result = flash_.program_word(offset, word);
    if (result == FlashResult::refused) {
        return JournalStatus::not_ready;
    }
    std::uint32_t readback = 0;
    if (result != FlashResult::ok || !read_word(offset, readback) || readback != word) {
        return JournalStatus::uncertain;
    }
    return JournalStatus::ok;
}

JournalStatus FlashJournal::append(std::uint32_t at, std::size_t key_bytes, std::size_t value_bytes, bool tombstone,
                                   std::uint32_t& next)
{
    const std::uint32_t header = entry_header_word(key_bytes, tombstone ? kFlagTombstone : kFlagValue, value_bytes);
    const std::size_t data_bytes = key_bytes + value_bytes;
    const std::uint32_t footprint = entry_footprint(key_bytes, value_bytes);
    // The first word decides whether anything changed: a refusal there is clean.
    auto status = program(at, header);
    if (status != JournalStatus::ok) {
        return status == JournalStatus::not_ready ? JournalStatus::not_ready : JournalStatus::uncertain;
    }
    std::uint32_t words[3] = {~header, entry_crc(header, scratch_.data(), data_bytes), 0};
    const OnExit wipe_words([&words] { secure_wipe(words, sizeof(words)); });
    for (std::uint32_t index = 0; index < 2; ++index) {
        if (program(at + (index + 1) * kWordBytes, words[index]) != JournalStatus::ok) {
            return JournalStatus::uncertain;
        }
    }
    for (std::size_t done = 0; done < data_bytes; done += kWordBytes) {
        std::uint8_t chunk[4] = {0xFFU, 0xFFU, 0xFFU, 0xFFU};
        const std::size_t take = data_bytes - done < kWordBytes ? data_bytes - done : kWordBytes;
        std::memcpy(chunk, scratch_.data() + done, take);
        const std::uint32_t word = static_cast<std::uint32_t>(chunk[0]) | (static_cast<std::uint32_t>(chunk[1]) << 8) |
                                   (static_cast<std::uint32_t>(chunk[2]) << 16) |
                                   (static_cast<std::uint32_t>(chunk[3]) << 24);
        const auto programmed = program(at + 3 * kWordBytes + static_cast<std::uint32_t>(done), word);
        secure_wipe(chunk, sizeof(chunk));
        if (programmed != JournalStatus::ok) {
            return JournalStatus::uncertain;
        }
    }
    if (program(at + footprint - kWordBytes, kCommitWord) != JournalStatus::ok) {
        return JournalStatus::uncertain;
    }
    next = at + footprint;
    return JournalStatus::ok;
}

JournalStatus FlashJournal::write_page_header(std::uint32_t page, std::uint32_t generation)
{
    // Header first (magic, generation, ~generation); the seal word comes last,
    // after the caller has copied the live entries.
    const std::uint32_t base = page_base(page);
    auto status = program(base, kPageMagic);
    if (status != JournalStatus::ok) {
        return status == JournalStatus::not_ready ? JournalStatus::not_ready : JournalStatus::uncertain;
    }
    if (program(base + kWordBytes, generation) != JournalStatus::ok ||
        program(base + 2 * kWordBytes, ~generation) != JournalStatus::ok) {
        return JournalStatus::uncertain;
    }
    return JournalStatus::ok;
}

JournalStatus FlashJournal::erase_stale_pages()
{
    for (std::uint32_t page = 0; page < flash_.page_count(); ++page) {
        if (open_ && page == page_) {
            continue;
        }
        bool erased = false;
        if (!page_erased(page, erased)) {
            return JournalStatus::not_ready;
        }
        if (erased) {
            continue;
        }
        const auto result = flash_.erase_page(page);
        if (result == FlashResult::refused) {
            return JournalStatus::not_ready;
        }
        if (result != FlashResult::ok || !page_erased(page, erased) || !erased) {
            return JournalStatus::uncertain;
        }
    }
    return JournalStatus::ok;
}

JournalStatus FlashJournal::format_fresh()
{
    // Only reached for a blank region: nothing in it is ours to keep.
    open_ = false;
    auto status = erase_stale_pages();
    if (status != JournalStatus::ok) {
        return status;
    }
    status = write_page_header(0, 1);
    if (status != JournalStatus::ok) {
        return status;
    }
    if (program(page_base(0) + 3 * kWordBytes, kSealedWord) != JournalStatus::ok) {
        return JournalStatus::uncertain;
    }
    return JournalStatus::ok;
}

RegionReport FlashJournal::classify()
{
    RegionReport report{};
    const std::uint32_t pages = flash_.page_count();
    if (pages == 0 || pages > kRegionPages) {
        report.state = RegionState::unreadable;
        return report;
    }
    bool have_authoritative = false;
    bool unreadable = false;
    bool other = false;
    std::uint32_t non_erased = 0;
    for (std::uint32_t page = 0; page < pages; ++page) {
        const auto info = classify_page(page);
        switch (info.kind) {
        case PageKind::erased:
            break;
        case PageKind::sealed:
            ++non_erased;
            if (!have_authoritative || info.generation > report.generation) {
                have_authoritative = true;
                report.generation = info.generation;
                report.authoritative_page = page;
            }
            break;
        case PageKind::unsealed:
            ++non_erased;
            break;
        case PageKind::other:
            ++non_erased;
            other = true;
            break;
        case PageKind::unreadable:
            unreadable = true;
            break;
        }
    }
    if (unreadable) {
        report.state = RegionState::unreadable;
        return report;
    }
    if (!have_authoritative) {
        // Erased pages and unfinished formats only: blank. Anything else is
        // somebody else's data and is never formatted automatically.
        report.state = other ? RegionState::foreign : RegionState::blank;
        report.stale_pages = other ? 0 : non_erased;
        return report;
    }
    report.state = RegionState::journal;
    // Other non-erased pages are leftovers of an interrupted compaction or of
    // an erase cut short; the authoritative page never depends on them.
    report.stale_pages = non_erased - 1;
    return report;
}

void FlashJournal::refresh_report()
{
    report_.generation = generation_;
    report_.authoritative_page = page_;
    report_.free_bytes = page_full_ ? 0 : page_base(page_) + kPageBytes - end_;
    report_.torn_tail = page_full_;
    report_.live_bytes = live_bytes_except(-1);
    report_.live_keys = static_cast<std::uint32_t>(live_count_);
}

RegionReport FlashJournal::open_read_only()
{
    const OnExit wipe([this] { wipe_scratch(); });
    open_ = false;
    writable_ = false;
    faulted_ = false;
    live_count_ = 0;
    report_ = classify();
    if (report_.state != RegionState::journal) {
        return report_;
    }
    PageScan scan{};
    if (!build_index(report_.authoritative_page, scan)) {
        live_count_ = 0;
        report_.state = RegionState::unreadable;
        return report_;
    }
    generation_ = report_.generation;
    end_ = scan.end;
    page_full_ = scan.torn;
    open_ = true;
    refresh_report();
    return report_;
}

RegionReport FlashJournal::open_read_write()
{
    auto report = open_read_only();
    if (report.state == RegionState::blank) {
        const auto formatted = format_fresh();
        if (formatted == JournalStatus::uncertain) {
            static_cast<void>(fail_uncertain());
            return report_;
        }
        if (formatted != JournalStatus::ok) {
            return report_;
        }
        report = open_read_only();
    }
    if (report.state != RegionState::journal) {
        return report_;
    }
    const auto cleaned = erase_stale_pages();
    if (cleaned == JournalStatus::uncertain) {
        static_cast<void>(fail_uncertain());
        return report_;
    }
    if (cleaned != JournalStatus::ok) {
        open_ = false;
        return report_;
    }
    report_.stale_pages = 0;
    writable_ = true;
    return report_;
}

JournalStatus FlashJournal::erase_region()
{
    const OnExit wipe([this] { wipe_scratch(); });
    open_ = false;
    writable_ = false;
    faulted_ = false;
    const auto status = erase_stale_pages();
    report_ = classify();
    if (status == JournalStatus::uncertain) {
        faulted_ = true;
    }
    return status;
}

JournalStatus FlashJournal::read(const char* key, std::uint8_t* out, std::size_t capacity, std::size_t& actual_size)
{
    const OnExit wipe([this] { wipe_scratch(); });
    actual_size = 0;
    std::size_t key_length = 0;
    if (!valid_key(key, key_length) || (out == nullptr && capacity != 0)) {
        return JournalStatus::invalid_argument;
    }
    if (!open_ || faulted_) {
        return JournalStatus::not_ready;
    }
    const int at = find_live(key, key_length);
    if (at < 0) {
        return JournalStatus::not_ready;
    }
    if (at == live_count_) {
        return JournalStatus::not_found;
    }
    const auto& live = live_[static_cast<std::size_t>(at)];
    actual_size = live.value_bytes;
    if (live.value_bytes > capacity) {
        return JournalStatus::invalid_argument;
    }
    // Re-read and re-check the entry so the bytes handed out are checked ones.
    Entry entry{};
    bool torn_header = false;
    if (!parse_entry(page_base(page_) + live.offset, page_base(page_) + kPageBytes, entry, torn_header) ||
        torn_header || !entry.valid || entry.tombstone || entry.value_bytes != live.value_bytes) {
        actual_size = 0;
        return JournalStatus::not_ready;
    }
    if (entry.value_bytes != 0) {
        std::memcpy(out, scratch_.data() + entry.key_bytes, entry.value_bytes);
    }
    return JournalStatus::ok;
}

JournalStatus FlashJournal::contains(const char* key)
{
    std::size_t key_length = 0;
    if (!valid_key(key, key_length)) {
        return JournalStatus::invalid_argument;
    }
    if (!open_ || faulted_) {
        return JournalStatus::not_ready;
    }
    const int at = find_live(key, key_length);
    if (at < 0) {
        return JournalStatus::not_ready;
    }
    return at < live_count_ ? JournalStatus::ok : JournalStatus::not_found;
}

JournalStatus FlashJournal::compact()
{
    const std::uint32_t pages = flash_.page_count();
    const std::uint32_t old_page = page_;
    const std::uint32_t target = (page_ + 1) % pages;
    const std::uint32_t generation = generation_ + 1;
    bool erased = false;
    if (!page_erased(target, erased)) {
        return JournalStatus::not_ready;
    }
    if (!erased) {
        // A leftover from an earlier cut: the authoritative page does not need it.
        const auto result = flash_.erase_page(target);
        if (result == FlashResult::refused) {
            return JournalStatus::not_ready;
        }
        if (result != FlashResult::ok || !page_erased(target, erased) || !erased) {
            return JournalStatus::uncertain;
        }
    }
    const auto header = write_page_header(target, generation);
    if (header != JournalStatus::ok) {
        return header;
    }
    // Copy each live key's newest entry; the old page stays authoritative
    // until the seal word below is programmed.
    const OnExit wipe([this] { wipe_scratch(); });
    std::array<std::uint16_t, kMaxLiveKeys> moved{};
    const OnExit wipe_moved([&moved] { secure_wipe(moved.data(), sizeof(moved)); });
    std::uint32_t at = page_base(target) + kPageHeaderBytes;
    for (int index = 0; index < live_count_; ++index) {
        const auto& live = live_[static_cast<std::size_t>(index)];
        Entry entry{};
        bool torn_header = false;
        if (!parse_entry(page_base(old_page) + live.offset, page_base(old_page) + kPageBytes, entry, torn_header) ||
            torn_header || !entry.valid || entry.tombstone) {
            return JournalStatus::uncertain;
        }
        std::uint32_t next = 0;
        if (append(at, entry.key_bytes, entry.value_bytes, false, next) != JournalStatus::ok) {
            return JournalStatus::uncertain;
        }
        moved[static_cast<std::size_t>(index)] = static_cast<std::uint16_t>(at - page_base(target));
        at = next;
    }
    if (program(page_base(target) + 3 * kWordBytes, kSealedWord) != JournalStatus::ok) {
        return JournalStatus::uncertain;
    }
    page_ = target;
    generation_ = generation;
    end_ = at;
    page_full_ = false;
    for (int index = 0; index < live_count_; ++index) {
        live_[static_cast<std::size_t>(index)].offset = moved[static_cast<std::size_t>(index)];
    }
    const auto result = flash_.erase_page(old_page);
    if (result != FlashResult::ok || !page_erased(old_page, erased) || !erased) {
        return JournalStatus::uncertain;
    }
    return JournalStatus::ok;
}

JournalStatus FlashJournal::mutate(const char* key, const std::uint8_t* value, std::size_t size, bool tombstone,
                                   Retention retention)
{
    const OnExit wipe([this] { wipe_scratch(); });
    std::size_t key_length = 0;
    if (!valid_key(key, key_length) || size > kMaxValueBytes || (value == nullptr && size != 0)) {
        return JournalStatus::invalid_argument;
    }
    if (!open_ || !writable_ || faulted_) {
        return JournalStatus::not_ready;
    }
    const int at = find_live(key, key_length);
    if (at < 0) {
        return JournalStatus::not_ready;
    }
    if (tombstone && at == live_count_) {
        return JournalStatus::not_found;
    }
    const std::uint32_t footprint = entry_footprint(key_length, size);
    if (!tombstone && (live_bytes_except(at) + footprint > kMaxLiveBytes ||
                       (at == live_count_ && live_count_ == static_cast<int>(kMaxLiveKeys)))) {
        return JournalStatus::no_space;
    }
    if (page_full_ || end_ + footprint > page_base(page_) + kPageBytes) {
        const auto compacted = compact();
        if (compacted == JournalStatus::uncertain) {
            return fail_uncertain();
        }
        if (compacted != JournalStatus::ok) {
            return compacted;
        }
    }
    std::memcpy(scratch_.data(), key, key_length);
    if (size != 0) {
        std::memcpy(scratch_.data() + key_length, value, size);
    }
    const std::uint32_t written_at = end_;
    std::uint32_t next = 0;
    const auto appended = append(written_at, key_length, size, tombstone, next);
    if (appended == JournalStatus::not_ready) {
        return JournalStatus::not_ready;
    }
    if (appended != JournalStatus::ok) {
        return fail_uncertain();
    }
    end_ = next;
    // Read the new entry back and check it before the index points at it.
    Entry entry{};
    bool torn_header = false;
    if (!parse_entry(written_at, page_base(page_) + kPageBytes, entry, torn_header) || torn_header || !entry.valid ||
        entry.tombstone != tombstone || entry.key_bytes != key_length || entry.value_bytes != size ||
        std::memcmp(scratch_.data(), key, key_length) != 0 ||
        (size != 0 && std::memcmp(scratch_.data() + key_length, value, size) != 0)) {
        return fail_uncertain();
    }
    if (tombstone) {
        index_remove(at);
    } else {
        index_set(at, {static_cast<std::uint16_t>(written_at - page_base(page_)), static_cast<std::uint8_t>(key_length),
                       static_cast<std::uint16_t>(size)});
    }
    if (retention == Retention::scrub) {
        // The new value (or tombstone) is durable; compacting now copies only
        // live entries and erases the page that held the older value. The
        // ring target was erased first, so no other page keeps it either.
        if (compact() != JournalStatus::ok) {
            return fail_uncertain();
        }
    }
    refresh_report();
    return JournalStatus::ok;
}

JournalStatus FlashJournal::write(const char* key, const std::uint8_t* data, std::size_t size, Retention retention)
{
    return mutate(key, data, size, false, retention);
}

JournalStatus FlashJournal::erase(const char* key, Retention retention)
{
    return mutate(key, nullptr, 0, true, retention);
}

}  // namespace opentrail::wio_l1::storage
