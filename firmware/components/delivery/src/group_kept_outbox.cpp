#include "opentrail/group_kept_outbox.hpp"

#include <algorithm>

namespace opentrail::delivery {
namespace {

using Error = GroupKeptOutboxError;
using KvError = persistence::PersistentKvBackendError;
using Outbox = GroupKeptOutbox;

constexpr auto& kPartition = persistence::kPersistentKvPartitionLabel;
constexpr const char* kKeys[] = {"o00", "o01", "o02", "o03", "o04", "o05", "o06", "o07",
                                 "o08", "o09", "o10", "o11", "o12", "o13", "o14", "o15",
                                 "o16", "o17", "o18", "o19", "o20", "o21", "o22", "o23"};
static_assert(sizeof(kKeys) / sizeof(kKeys[0]) == Outbox::kSlots);

constexpr std::array<std::uint8_t, 4> kMagic{{'O', 'T', 'O', 1}};
constexpr std::size_t kGroup = 4;
constexpr std::size_t kNumber = kGroup + 8;
constexpr std::size_t kOrder = kNumber + 4;
constexpr std::size_t kAge = kOrder + 4;
constexpr std::size_t kNoPair = kAge + 4;
constexpr std::size_t kSize = kNoPair + 1;
constexpr std::size_t kCount = kSize + 1;
constexpr std::size_t kRecipients = kCount + 1;
constexpr std::size_t kPlain = kRecipients + Outbox::kRecipients * Outbox::kRecipientBytes;
constexpr std::size_t kCrc = kPlain + Outbox::kPlainBytes;
static_assert(kCrc + 4 == Outbox::kRecordBytes);

using Record = std::array<std::uint8_t, Outbox::kRecordBytes>;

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

bool valid_entry(const Outbox::Entry& e) {
    if (e.group == 0 || e.number == 0 || e.size == 0 || e.size > Outbox::kPlainBytes ||
        e.count > Outbox::kRecipients)
        return false;
    for (std::size_t i = 0; i < e.count; ++i)
        if (static_cast<std::uint8_t>(e.recipients[i].state) > 2) return false;
    return true;
}

void encode(const Outbox::Entry& e, Record& r) {
    r = {};
    std::copy(kMagic.begin(), kMagic.end(), r.begin());
    put_be(r.data() + kGroup, 8, e.group);
    put_be(r.data() + kNumber, 4, e.number);
    put_be(r.data() + kOrder, 4, e.order);
    put_be(r.data() + kAge, 4, e.age_ms);
    r[kNoPair] = e.no_pair;
    r[kSize] = e.size;
    r[kCount] = e.count;
    for (std::size_t i = 0; i < e.count; ++i) {
        auto* at = r.data() + kRecipients + i * Outbox::kRecipientBytes;
        at[0] = e.recipients[i].position;
        std::copy(e.recipients[i].peer.begin(), e.recipients[i].peer.end(), at + 1);
        at[1 + Outbox::kPeerPrefixBytes] = static_cast<std::uint8_t>(e.recipients[i].state);
    }
    std::copy_n(e.plain.begin(), e.size, r.begin() + kPlain);
    put_be(r.data() + kCrc, 4, crc32(r.data(), kCrc));
}

bool decode(const Record& r, Outbox::Entry& e) {
    if (!std::equal(kMagic.begin(), kMagic.end(), r.begin()) || get_be(r.data() + kCrc, 4) != crc32(r.data(), kCrc))
        return false;
    e = {};
    e.group = get_be(r.data() + kGroup, 8);
    e.number = static_cast<std::uint32_t>(get_be(r.data() + kNumber, 4));
    e.order = static_cast<std::uint32_t>(get_be(r.data() + kOrder, 4));
    e.age_ms = static_cast<std::uint32_t>(get_be(r.data() + kAge, 4));
    e.no_pair = r[kNoPair];
    e.size = r[kSize];
    e.count = r[kCount];
    if (e.size > Outbox::kPlainBytes || e.count > Outbox::kRecipients) return false;
    for (std::size_t i = 0; i < e.count; ++i) {
        const auto* at = r.data() + kRecipients + i * Outbox::kRecipientBytes;
        e.recipients[i].position = at[0];
        std::copy_n(at + 1, Outbox::kPeerPrefixBytes, e.recipients[i].peer.begin());
        e.recipients[i].state = static_cast<Outbox::Delivery>(at[1 + Outbox::kPeerPrefixBytes]);
    }
    std::copy_n(r.begin() + kPlain, e.size, e.plain.begin());
    return valid_entry(e);
}

}  // namespace

GroupKeptOutboxError GroupKeptOutbox::load() {
    loaded_ = false;
    faulted_ = false;
    slots_ = {};
    used_ = {};
    for (std::size_t i = 0; i < kSlots; ++i) {
        Record record{};
        std::size_t size = 0;
        const auto read = backend_.read_blob(kPartition, kNamespace, kKeys[i], record.data(), record.size(), size);
        if (read == KvError::not_found) continue;
        if (read != KvError::none) {
            faulted_ = true;
            return Error::storage_failure;
        }
        Entry e{};
        if (size != record.size() || !decode(record, e)) {
            // A damaged record is unreadable anyway; it must not block a slot.
            ++dropped_;
            if (erase(i) != Error::none) return Error::storage_failure;
            continue;
        }
        slots_[i] = e;
        used_[i] = true;
    }
    loaded_ = true;
    return Error::none;
}

GroupKeptOutboxError GroupKeptOutbox::save(std::size_t index, const Entry& entry) {
    if (!loaded()) return Error::not_loaded;
    if (index >= kSlots || !valid_entry(entry)) return Error::invalid;
    Record record{};
    encode(entry, record);
    Record check{};
    std::size_t size = 0;
    if (backend_.write_blob(kPartition, kNamespace, kKeys[index], record.data(), record.size()) != KvError::none ||
        backend_.commit(kPartition, kNamespace) != KvError::none ||
        backend_.read_blob(kPartition, kNamespace, kKeys[index], check.data(), check.size(), size) != KvError::none ||
        size != check.size() || check != record) {
        faulted_ = true;
        return Error::storage_failure;
    }
    slots_[index] = entry;
    used_[index] = true;
    return Error::none;
}

GroupKeptOutboxError GroupKeptOutbox::erase(std::size_t index) {
    if (index >= kSlots) return Error::invalid;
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
    used_[index] = false;
    return Error::none;
}

}  // namespace opentrail::delivery
