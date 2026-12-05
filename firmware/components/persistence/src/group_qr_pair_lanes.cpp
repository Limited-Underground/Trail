#include "opentrail/group_qr_pair_lanes.hpp"
#include "opentrail/f12_cut_point.hpp"

#include <algorithm>
#include <cstdio>

#include "opentrail/configuration_store.hpp"
#include "opentrail/outbound_counter_lease_store.hpp"

namespace opentrail::persistence {
namespace {

constexpr std::array<std::uint8_t, 4> kMagic{'O', 'T', 'Q', 'L'};
constexpr std::size_t kLocal = kMagic.size();
constexpr std::size_t kGroup = kLocal + identity::roster::kPublicKeyBytes;
constexpr std::size_t kPeer = kGroup + 8;
constexpr std::size_t kTransaction = kPeer + identity::roster::kPublicKeyBytes;
constexpr std::size_t kLane = kTransaction + identity::roster::kDigestBytes;
constexpr std::size_t kImage = kLane + 1;
constexpr std::size_t kCrc = kImage + GroupQrPairLanes::kImageBytes;
static_assert(kCrc + 4 == GroupQrPairLanes::kRecordBytes);

using Record = std::array<std::uint8_t, GroupQrPairLanes::kRecordBytes>;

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

std::uint32_t crc(const Record& record) { return configuration_crc32({record.data(), kCrc}); }

// Both counter and replay slots end with a 4-byte commit marker written by a
// second sync (outbound_counter_lease_store.cpp, evaluation_replay_store.hpp).
constexpr std::size_t kMarker = kPersistentSlotBytes - 4;
static_assert(kOutboundCounterCommitOffset == kMarker);

bool erased(const std::uint8_t* bytes, std::size_t size) {
    return std::all_of(bytes, bytes + size, [](std::uint8_t b) { return b == 0xff; });
}

template <std::size_t Size>
bool nonzero(const std::array<std::uint8_t, Size>& value) {
    return std::any_of(value.begin(), value.end(), [](std::uint8_t b) { return b != 0; });
}

}  // namespace

GroupQrPairLanes::GroupQrPairLanes(PersistentKvBackend& backend, const Binding& binding)
    : backend_(backend), binding_(binding), lanes_{{{*this, 0}, {*this, 1}, {*this, 2}, {*this, 3}}} {}

bool GroupQrPairLanes::key(std::uint8_t group_slot, std::uint8_t peer_slot, GroupPairLane lane, Key& out) {
    const auto index = static_cast<unsigned>(lane);
    if (group_slot > 9 || peer_slot > 9 || index >= kLanes) return false;
    out = {};
    return std::snprintf(out.data(), out.size(), "q%u%u%u", static_cast<unsigned>(group_slot),
                         static_cast<unsigned>(peer_slot), index) == 4;
}

bool GroupQrPairLanes::valid_binding() const {
    return binding_.group != 0 && nonzero(binding_.local) && nonzero(binding_.peer) &&
           binding_.local != binding_.peer && nonzero(binding_.transaction) && binding_.group_slot <= 9 &&
           binding_.peer_slot <= 9;
}

bool GroupQrPairLanes::open() {
    if (opened_ || faulted_ || !valid_binding()) {
        faulted_ = true;
        return false;
    }
    started_ = 0;
    for (std::size_t lane = 0; lane < kLanes; ++lane) {
        bool blank = false;
        if (!load(lane, images_[lane], blank)) {
            faulted_ = true;
            return false;
        }
        blank_[lane] = blank;
        if (!blank) started_ |= static_cast<std::uint8_t>(1U << lane);
    }
    // Lanes that must have a record: all four once the key record says so,
    // otherwise every lane before the last started one.
    std::uint8_t required = binding_.lanes_started ? kAll : 0;
    for (std::size_t lane = 0; lane < kLanes; ++lane)
        if (started_ & (1U << lane)) required |= static_cast<std::uint8_t>((1U << lane) - 1U);
    if ((required & ~started_) != 0) {
        // A counter or replay record of these keys is gone: never restart it.
        lost_ = true;
        faulted_ = true;
        return false;
    }
    fresh_ = started_ == 0;
    opened_ = true;
    return true;
}

bool GroupQrPairLanes::load(std::size_t lane, Image& image, bool& blank) {
    Key name{};
    if (!key(binding_.group_slot, binding_.peer_slot, static_cast<GroupPairLane>(lane), name)) return false;
    Record record{};
    std::size_t size = 0;
    const auto read = backend_.read_blob(kPersistentKvPartitionLabel, kNamespace, name.data(), record.data(),
                                         record.size(), size);
    image.fill(0xff);
    blank = true;
    if (read == PersistentKvBackendError::not_found) return true;
    if (read != PersistentKvBackendError::none || size != record.size()) return false;
    if (!std::equal(kMagic.begin(), kMagic.end(), record.begin()) ||
        get_be(record.data() + kCrc, 4) != crc(record) || record[kLane] != lane) return false;
    const bool same = std::equal(binding_.local.begin(), binding_.local.end(), record.data() + kLocal) &&
                      get_be(record.data() + kGroup, 8) == binding_.group &&
                      std::equal(binding_.peer.begin(), binding_.peer.end(), record.data() + kPeer) &&
                      std::equal(binding_.transaction.begin(), binding_.transaction.end(),
                                 record.data() + kTransaction);
    // An intact record of an earlier pair at this position: its keys are
    // gone, so these lanes start blank and replace it on the first write.
    if (!same) return true;
    std::copy_n(record.data() + kImage, kImageBytes, image.begin());
    // A slot cut between its two syncs never committed: it reads as erased.
    for (std::size_t slot = 0; slot < kPersistentSlotCount; ++slot) {
        auto* bytes = image.data() + slot * kPersistentSlotBytes;
        if (erased(bytes + kMarker, 4)) std::fill_n(bytes, kPersistentSlotBytes, 0xff);
    }
    blank = erased(image.data(), image.size());
    return true;
}

bool GroupQrPairLanes::save(std::size_t lane, const Image& image) {
    Key name{};
    if (faulted_ || !opened_ || !key(binding_.group_slot, binding_.peer_slot, static_cast<GroupPairLane>(lane), name))
        return false;
    Record record{};
    std::copy(kMagic.begin(), kMagic.end(), record.begin());
    std::copy(binding_.local.begin(), binding_.local.end(), record.begin() + kLocal);
    put_be(record.data() + kGroup, 8, binding_.group);
    std::copy(binding_.peer.begin(), binding_.peer.end(), record.begin() + kPeer);
    std::copy(binding_.transaction.begin(), binding_.transaction.end(), record.begin() + kTransaction);
    record[kLane] = static_cast<std::uint8_t>(lane);
    std::copy(image.begin(), image.end(), record.begin() + kImage);
    put_be(record.data() + kCrc, 4, crc(record));
    Record readback{};
    std::size_t size = 0;
    if (backend_.write_blob(kPersistentKvPartitionLabel, kNamespace, name.data(), record.data(), record.size()) !=
            PersistentKvBackendError::none ||
        backend_.commit(kPersistentKvPartitionLabel, kNamespace) != PersistentKvBackendError::none ||
        backend_.read_blob(kPersistentKvPartitionLabel, kNamespace, name.data(), readback.data(), readback.size(),
                           size) != PersistentKvBackendError::none ||
        size != readback.size() || readback != record) {
        // The committed state is unknown: stop using this instance.
        faulted_ = true;
        return false;
    }
    images_[lane] = image;
    return true;
}

PersistentStorage* GroupQrPairLanes::lane(GroupPairLane lane) {
    const auto index = static_cast<std::size_t>(lane);
    return opened_ && !faulted_ && index < kLanes ? &lanes_[index] : nullptr;
}

bool GroupQrPairLanes::LaneStorage::usable(StorageDomain domain, std::size_t slot) const {
    return domain == StorageDomain::outbound_counter_state && slot < kPersistentSlotCount && owner_.opened_ &&
           !owner_.faulted_;
}

StorageReadResult GroupQrPairLanes::LaneStorage::read_slot(StorageDomain domain, std::size_t slot,
                                                           MutableStorageByteView destination) {
    if (!usable(domain, slot) || !destination.data || destination.size != kPersistentSlotBytes)
        return {StorageError::invalid_argument, 0};
    std::copy_n(owner_.images_[lane_].data() + slot * kPersistentSlotBytes, kPersistentSlotBytes, destination.data);
    return {StorageError::none, kPersistentSlotBytes};
}

StorageError GroupQrPairLanes::LaneStorage::erase_slot(StorageDomain domain, std::size_t slot) {
    if (!usable(domain, slot)) return StorageError::invalid_argument;
    auto image = owner_.images_[lane_];
    std::fill_n(image.data() + slot * kPersistentSlotBytes, kPersistentSlotBytes, 0xff);
    if (!owner_.save(lane_, image)) return StorageError::io_failure;
    working_[slot] = {};
    working_[slot].bytes.fill(0xff);
    working_[slot].erased = true;
    return StorageError::none;
}

StorageError GroupQrPairLanes::LaneStorage::write_slot(StorageDomain domain, std::size_t slot, std::size_t offset,
                                                        StorageByteView source) {
    if (!usable(domain, slot) || !source.data || !source.size || offset > kPersistentSlotBytes ||
        source.size > kPersistentSlotBytes - offset)
        return StorageError::invalid_argument;
    auto& working = working_[slot];
    if (!working.erased) return StorageError::write_requires_erase;
    for (std::size_t i = 0; i < source.size; ++i)
        if ((working.bytes[offset + i] & source.data[i]) != source.data[i]) return StorageError::write_requires_erase;
    std::copy_n(source.data, source.size, working.bytes.data() + offset);
    working.dirty = true;
    return StorageError::none;
}

StorageError GroupQrPairLanes::LaneStorage::sync_slot(StorageDomain domain, std::size_t slot) {
    if (!usable(domain, slot)) return StorageError::invalid_argument;
    auto& working = working_[slot];
    if (!working.erased) return StorageError::write_requires_erase;
    if (!working.dirty) return StorageError::none;
    auto image = owner_.images_[lane_];
    std::copy(working.bytes.begin(), working.bytes.end(), image.data() + slot * kPersistentSlotBytes);
    if (!owner_.save(lane_, image)) return StorageError::io_failure;
    working.dirty = false;
    f12_cut_point(*this, domain, CutPath::group_qr_pair, static_cast<unsigned>(lane_), slot,
                  owner_.binding_.group_slot * 16U + owner_.binding_.peer_slot);
    return StorageError::none;
}

}  // namespace opentrail::persistence
