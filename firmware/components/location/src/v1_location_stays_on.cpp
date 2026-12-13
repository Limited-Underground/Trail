#include "opentrail/v1_location_stays_on.hpp"

#include <algorithm>

namespace opentrail::location::v1 {
namespace {

constexpr std::array<std::uint8_t, 4> kMagic{{'O', 'T', 'L', 'S'}};
constexpr std::uint8_t kRecordVersion = 1;
constexpr std::size_t kEntryBytes = 9;

bool valid_kind(ScopeKind kind) { return kind == ScopeKind::direct || kind == ScopeKind::group; }

std::size_t limit(ScopeKind kind) {
    return kind == ScopeKind::direct ? kSharingDirectEntries : kSharingGroupEntries;
}

}  // namespace

bool SharingChoices::on(ScopeKind kind, std::uint64_t id) const {
    if (id == 0 || !valid_kind(kind)) return false;
    return std::find(entries_.begin(), entries_.end(), SharingEntry{kind, id}) != entries_.end();
}

bool SharingChoices::turn_on(ScopeKind kind, std::uint64_t id) {
    if (id == 0 || !valid_kind(kind)) return false;
    if (on(kind, id)) return true;
    const auto same_kind = static_cast<std::size_t>(std::count_if(
        entries_.begin(), entries_.end(), [kind](const SharingEntry& e) { return e.id != 0 && e.kind == kind; }));
    if (same_kind >= limit(kind)) return false;
    const auto free = std::find_if(entries_.begin(), entries_.end(), [](const SharingEntry& e) { return e.id == 0; });
    if (free == entries_.end()) return false;
    *free = {kind, id};
    return true;
}

bool SharingChoices::turn_off(ScopeKind kind, std::uint64_t id) {
    if (id == 0) return false;
    bool was = false;
    for (auto& entry : entries_) {
        if (entry.id == id && entry.kind == kind) {
            entry = {};
            was = true;
        }
    }
    return was;
}

std::size_t SharingChoices::encode(std::uint8_t* output, std::size_t capacity) const {
    if (!output || capacity < kSharingRecordBytes) return 0;
    std::fill_n(output, kSharingRecordBytes, std::uint8_t{0});
    std::copy(kMagic.begin(), kMagic.end(), output);
    output[4] = kRecordVersion;
    auto* entry = output + 8;
    for (const auto& choice : entries_) {
        if (choice.id != 0) {
            entry[0] = static_cast<std::uint8_t>(choice.kind);
            for (std::size_t n = 0; n < 8; ++n)
                entry[1 + n] = static_cast<std::uint8_t>(choice.id >> (8 * (7 - n)));
        }
        entry += kEntryBytes;
    }
    return kSharingRecordBytes;
}

bool SharingChoices::decode(const std::uint8_t* input, std::size_t size) {
    entries_ = {};
    if (!input || size != kSharingRecordBytes || !std::equal(kMagic.begin(), kMagic.end(), input) ||
        input[4] != kRecordVersion || input[5] != 0 || input[6] != 0 || input[7] != 0)
        return false;
    SharingChoices decoded{};
    const auto* entry = input + 8;
    for (std::size_t index = 0; index < kSharingEntries; ++index, entry += kEntryBytes) {
        std::uint64_t id = 0;
        for (std::size_t n = 0; n < 8; ++n) id = (id << 8) | entry[1 + n];
        if (entry[0] == 0 && id == 0) continue;
        const auto kind = static_cast<ScopeKind>(entry[0]);
        // A duplicate, an unknown kind, an empty ID or too many of one kind:
        // the record is not one this board wrote.
        if (id == 0 || !valid_kind(kind) || decoded.on(kind, id) || !decoded.turn_on(kind, id)) return false;
    }
    entries_ = decoded.entries_;
    return true;
}

}  // namespace opentrail::location::v1
