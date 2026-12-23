#include "opentrail/group_kept_inbox.hpp"

#include <algorithm>

namespace opentrail::delivery {
namespace {

using Error = GroupKeptInboxError;
using KvError = persistence::PersistentKvBackendError;

constexpr auto& kPartition = persistence::kPersistentKvPartitionLabel;
constexpr const char* kKeys[] = {"i00", "i01", "i02", "i03", "i04", "i05", "i06", "i07",
                                 "i08", "i09", "i10", "i11", "i12", "i13", "i14", "i15"};
static_assert(sizeof(kKeys) / sizeof(kKeys[0]) == GroupKeptInbox::kSlots);

constexpr std::array<std::uint8_t, 4> kMagic{{'O', 'T', 'I', 1}};
constexpr std::size_t kState = 4;
constexpr std::size_t kSerial = kState + 1;
constexpr std::size_t kGroup = kSerial + 4;
constexpr std::size_t kSender = kGroup + 8;
constexpr std::size_t kNumber = kSender + GroupKeptInbox::kSenderBytes;
constexpr std::size_t kConflict = kNumber + 4;
constexpr std::size_t kMissing = kConflict + 1;
constexpr std::size_t kSize = kMissing + 1;
constexpr std::size_t kText = kSize + 1;
constexpr std::size_t kCrc = kText + kGroupBodyMaxBytes;
static_assert(kCrc + 4 == GroupKeptInbox::kRecordBytes);

using Record = std::array<std::uint8_t, GroupKeptInbox::kRecordBytes>;

void put_be(std::uint8_t* out, std::size_t size, std::uint64_t value) {
    for (std::size_t i = size; i > 0; --i) {
        out[i - 1] = static_cast<std::uint8_t>(value);
        value >>= 8U;
    }
}

std::uint64_t get_be(const std::uint8_t* in, std::size_t size) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < size; ++i) value = (value << 8U) | in[i];
    return value;
}

std::uint32_t crc32(const std::uint8_t* data, std::size_t size) {
    std::uint32_t crc = 0xFFFFFFFFU;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
    }
    return ~crc;
}

// A "collected" marker keeps only the serial: no text, sender or group stays.
GroupKeptInbox::Entry marker(std::uint32_t serial) {
    GroupKeptInbox::Entry e{};
    e.serial = serial;
    return e;
}

}  // namespace

GroupKeptInboxError GroupKeptInbox::load() {
    loaded_ = false;
    faulted_ = false;
    slots_ = {};
    for (std::size_t i = 0; i < kSlots; ++i) {
        Record record{};
        std::size_t size = 0;
        const auto read = backend_.read_blob(kPartition, kNamespace, kKeys[i], record.data(), record.size(), size);
        if (read == KvError::not_found) continue;
        if (read != KvError::none) {
            faulted_ = true;
            return Error::storage_failure;
        }
        const auto state = static_cast<State>(record[kState]);
        const bool valid = size == record.size() && std::equal(kMagic.begin(), kMagic.end(), record.begin()) &&
                           (state == State::kept || state == State::collected) &&
                           get_be(record.data() + kCrc, 4) == crc32(record.data(), kCrc) &&
                           record[kSize] <= kGroupBodyMaxBytes && get_be(record.data() + kSerial, 4) != 0;
        if (!valid) {
            // A damaged record is unreadable anyway; it must not block a slot.
            ++dropped_;
            if (erase(i) != Error::none) return Error::storage_failure;
            continue;
        }
        auto& slot = slots_[i];
        slot.state = state;
        auto& e = slot.entry;
        e.serial = static_cast<std::uint32_t>(get_be(record.data() + kSerial, 4));
        e.group = get_be(record.data() + kGroup, 8);
        std::copy_n(record.begin() + kSender, e.sender.size(), e.sender.begin());
        e.number = static_cast<std::uint32_t>(get_be(record.data() + kNumber, 4));
        e.conflict = record[kConflict] != 0;
        e.missing_before = record[kMissing];
        e.size = record[kSize];
        std::copy_n(record.begin() + kText, e.size, e.text.begin());
    }
    const auto highest = highest_serial();
    next_serial_ = highest == 0xFFFFFFFFU ? 1 : highest + 1;
    loaded_ = true;
    return Error::none;
}

std::uint32_t GroupKeptInbox::highest_serial() const {
    std::uint32_t highest = 0;
    for (const auto& slot : slots_)
        if (slot.state != State::empty) highest = std::max(highest, slot.entry.serial);
    return highest;
}

bool GroupKeptInbox::has_room() const {
    if (!loaded()) return false;
    return std::any_of(slots_.begin(), slots_.end(), [](const Slot& s) { return s.state != State::kept; });
}

std::size_t GroupKeptInbox::kept() const {
    return static_cast<std::size_t>(
        std::count_if(slots_.begin(), slots_.end(), [](const Slot& s) { return s.state == State::kept; }));
}

GroupKeptInboxError GroupKeptInbox::write(std::size_t index, State state, const Entry& entry) {
    Record record{};
    std::copy(kMagic.begin(), kMagic.end(), record.begin());
    record[kState] = static_cast<std::uint8_t>(state);
    put_be(record.data() + kSerial, 4, entry.serial);
    put_be(record.data() + kGroup, 8, entry.group);
    std::copy(entry.sender.begin(), entry.sender.end(), record.begin() + kSender);
    put_be(record.data() + kNumber, 4, entry.number);
    record[kConflict] = entry.conflict ? 1 : 0;
    record[kMissing] = entry.missing_before;
    record[kSize] = entry.size;
    std::copy_n(entry.text.begin(), entry.size, record.begin() + kText);
    put_be(record.data() + kCrc, 4, crc32(record.data(), kCrc));
    Record check{};
    std::size_t size = 0;
    if (backend_.write_blob(kPartition, kNamespace, kKeys[index], record.data(), record.size()) != KvError::none ||
        backend_.commit(kPartition, kNamespace) != KvError::none ||
        backend_.read_blob(kPartition, kNamespace, kKeys[index], check.data(), check.size(), size) != KvError::none ||
        size != check.size() || check != record) {
        faulted_ = true;
        return Error::storage_failure;
    }
    slots_[index].state = state;
    slots_[index].entry = entry;
    return Error::none;
}

GroupKeptInboxError GroupKeptInbox::erase(std::size_t index) {
    const auto erased = backend_.erase_key(kPartition, kNamespace, kKeys[index]);
    if ((erased != KvError::none && erased != KvError::not_found) ||
        backend_.commit(kPartition, kNamespace) != KvError::none) {
        faulted_ = true;
        return Error::storage_failure;
    }
    Record check{};
    std::size_t size = 0;
    if (backend_.read_blob(kPartition, kNamespace, kKeys[index], check.data(), check.size(), size) !=
        KvError::not_found) {
        faulted_ = true;
        return Error::storage_failure;
    }
    slots_[index] = {};
    return Error::none;
}

GroupKeptInboxError GroupKeptInbox::keep(Entry& entry) {
    if (!loaded()) return Error::not_loaded;
    // An empty slot first; otherwise the "collected" marker's slot (the new
    // serial is higher, so the marker is no longer needed).
    std::size_t index = kSlots;
    for (std::size_t i = 0; i < kSlots && index == kSlots; ++i)
        if (slots_[i].state == State::empty) index = i;
    for (std::size_t i = 0; i < kSlots && index == kSlots; ++i)
        if (slots_[i].state == State::collected) index = i;
    if (index == kSlots) return Error::full;
    entry.size = static_cast<std::uint8_t>(std::min<std::size_t>(entry.size, kGroupBodyMaxBytes));
    entry.serial = next_serial_;
    const auto result = write(index, State::kept, entry);
    if (result != Error::none) return result;
    next_serial_ = next_serial_ == 0xFFFFFFFFU ? 1 : next_serial_ + 1;
    return Error::none;
}

bool GroupKeptInbox::next(std::uint32_t after, Entry& out) const {
    if (!loaded()) return false;
    const Slot* best = nullptr;
    for (const auto& slot : slots_)
        if (slot.state == State::kept && slot.entry.serial > after && (!best || slot.entry.serial < best->entry.serial))
            best = &slot;
    if (!best) return false;
    out = best->entry;
    return true;
}

GroupKeptInboxError GroupKeptInbox::collect(std::uint32_t after) {
    if (!loaded()) return Error::not_loaded;
    const auto highest = highest_serial();
    for (std::size_t i = 0; i < kSlots; ++i) {
        auto& slot = slots_[i];
        if (slot.state != State::kept || slot.entry.serial > after) continue;
        // The highest serial ever handed out stays as a marker, so a restart
        // with nothing kept still continues above it.
        const auto result = slot.entry.serial == highest ? write(i, State::collected, marker(slot.entry.serial)) : erase(i);
        if (result != Error::none) return result;
    }
    // An older marker is no longer the highest once a later text was kept.
    for (std::size_t i = 0; i < kSlots; ++i)
        if (slots_[i].state == State::collected && slots_[i].entry.serial != highest_serial()) {
            const auto result = erase(i);
            if (result != Error::none) return result;
        }
    return Error::none;
}

GroupKeptInboxError GroupKeptInbox::forget_group(std::uint64_t group) {
    if (!loaded()) return Error::not_loaded;
    const auto highest = highest_serial();
    for (std::size_t i = 0; i < kSlots; ++i) {
        auto& slot = slots_[i];
        if (slot.state != State::kept || slot.entry.group != group) continue;
        const auto result = slot.entry.serial == highest ? write(i, State::collected, marker(slot.entry.serial)) : erase(i);
        if (result != Error::none) return result;
    }
    return Error::none;
}

}  // namespace opentrail::delivery
