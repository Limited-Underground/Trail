#pragma once

// V1 version check (D-352, D-353, D-354): the phone and the board each say
// their protocol step, the oldest partner step they still serve and their
// feature bits. The rules and the feature registry are in
// docs/protocol/COMPATIBILITY.md; a host test keeps this file in step with it.
// - Within a step every change is additive: a receiver ignores bytes past the
//   fields it knows and feature bits it does not know.
// - A side whose step is below the other's oldest partner step is out of the
//   window: the app shows "Update the MeshTrail app" or "Update your device".
// - A feature is used only when both sides advertise its bit.

#include <cstddef>
#include <cstdint>

namespace opentrail::companion {

// This firmware's protocol step and the oldest app step it serves. Normally
// oldest = step - 1; a major release (D-354) raises it.
inline constexpr std::uint16_t kProtocolStep = 1;
inline constexpr std::uint16_t kOldestAppStep = 1;

// The feature registry (docs/protocol/COMPATIBILITY.md). A bit is never reused.
enum class Feature : std::uint8_t {
    group_messages = 0,
    group_locations = 1,
    qr_group_join = 2,
    member_leave = 3,
    end_and_forget_group = 4,
    direct_messages = 5,
    timed_location_sharing = 6,
    public_profile = 7,
    region_configuration = 8,
    factory_reset = 9,
    board_gnss = 10,
    people_nearby = 11,
    chat_again = 12,
    contacts_only_and_blocked = 13,
    request_location = 14,
    // I-158 (OT-0584): Group Delivery with number 0 answers an ended group's end
    // progress (a board without it refuses that command at the GATT write).
    group_end_progress = 15,
    // D-377 part 3: Group Coming (group operation 18) answers how many texts
    // each member's board still has coming. A board without it does not decode
    // the operation.
    group_coming = 16,
    // I-501: Group Admin (group operation 19) answers whether this board is a
    // group's administrator, for a phone that lost its own record of it.
    group_admin = 17,
    // Kept for groups nearby (OT-0658), which no normal build has.
    groups_nearby = 18,
    // I-538: End chat leaves location sharing alone (OTDC 30, 31, read state 5).
    location_after_end = 19,
    // I-539: a chat by code is reviewed only after both boards proved the code
    // (OTDC statuses 9 to 11).
    chat_code_proof = 20,
    // Kept for direct messages with a server (docs/security/
    // SERVER_DIRECT_MESSAGES_V1.md), which no build has yet.
    server_direct = 21,
    // I-563 (D-428): an urgent chat text goes before the texts the board
    // holds (OTDC 32).
    chat_send_first = 22,
};
inline constexpr std::size_t kFeatureCount = 23;

[[nodiscard]] constexpr std::uint64_t feature_bit(Feature feature) {
    return std::uint64_t{1} << static_cast<unsigned>(feature);
}
inline constexpr std::uint64_t kKnownFeatures = (std::uint64_t{1} << kFeatureCount) - 1;

// What a board without the radio runtime serves: no group, chat or people
// nearby features.
inline constexpr std::uint64_t kStandaloneFeatures =
    feature_bit(Feature::region_configuration) | feature_bit(Feature::factory_reset) |
    feature_bit(Feature::board_gnss);
// What a board with the radio runtime (the Link Test build today) serves.
inline constexpr std::uint64_t kRadioFeatures =
    kKnownFeatures & ~(feature_bit(Feature::groups_nearby) | feature_bit(Feature::server_direct));

// The compatibility exchange: the app's first configuration command in every
// session (kind 0x0d), answered with kind 0x91. Both payloads start with the
// 8-byte header 'OTCV', version 1, three zero bytes; all fields little-endian.
inline constexpr std::uint8_t kConfigurationCompatibilityKind = 0x0d;
inline constexpr std::uint8_t kConfigurationCompatibilityResultKind = 0x91;
inline constexpr std::size_t kCompatibilityHeaderBytes = 8;
inline constexpr std::size_t kCompatibilityRequestBytes = kCompatibilityHeaderBytes + 12;
inline constexpr std::size_t kCompatibilityResultBytes = kCompatibilityHeaderBytes + 13;
inline constexpr std::uint8_t kCompatibilityVersion = 1;

enum class CompatibilityStatus : std::uint8_t {
    ok = 0,
    app_update_needed = 1,     // the app's step is below this board's oldest app step
    device_update_needed = 2,  // this board's step is below the app's oldest device step
};

struct CompatibilityRequest {
    std::uint16_t app_step{0};
    std::uint16_t oldest_device_step{0};
    std::uint64_t app_features{0};
};

struct CompatibilityResult {
    CompatibilityStatus status{CompatibilityStatus::ok};
    std::uint16_t device_step{kProtocolStep};
    std::uint16_t oldest_app_step{kOldestAppStep};
    std::uint64_t device_features{0};
};

namespace compatibility_detail {
inline constexpr std::uint8_t kMagic[4] = {'O', 'T', 'C', 'V'};
inline void put(std::uint8_t* p, std::uint64_t value, std::size_t bytes) {
    for (std::size_t i = 0; i < bytes; ++i) p[i] = static_cast<std::uint8_t>(value >> (8 * i));
}
inline std::uint64_t get(const std::uint8_t* p, std::size_t bytes) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < bytes; ++i) value |= static_cast<std::uint64_t>(p[i]) << (8 * i);
    return value;
}
inline void header(std::uint8_t* out) {
    for (std::size_t i = 0; i < 4; ++i) out[i] = kMagic[i];
    out[4] = kCompatibilityVersion;
    out[5] = out[6] = out[7] = 0;
}
inline bool header_ok(const std::uint8_t* in) {
    for (std::size_t i = 0; i < 4; ++i)
        if (in[i] != kMagic[i]) return false;
    return in[4] == kCompatibilityVersion;  // bytes 5-7 are ignored (room to grow)
}
}  // namespace compatibility_detail

// The request: at least kCompatibilityRequestBytes; a longer one is read and
// its tail ignored. Steps must be nonzero.
[[nodiscard]] inline bool decode_compatibility_request(const std::uint8_t* in, std::size_t size,
                                                       CompatibilityRequest& out) {
    using namespace compatibility_detail;
    if (in == nullptr || size < kCompatibilityRequestBytes || !header_ok(in)) return false;
    CompatibilityRequest value{};
    value.app_step = static_cast<std::uint16_t>(get(in + 8, 2));
    value.oldest_device_step = static_cast<std::uint16_t>(get(in + 10, 2));
    value.app_features = get(in + 12, 8);
    if (value.app_step == 0 || value.oldest_device_step == 0) return false;
    out = value;
    return true;
}

[[nodiscard]] inline std::size_t encode_compatibility_request(const CompatibilityRequest& value, std::uint8_t* out,
                                                              std::size_t capacity) {
    using namespace compatibility_detail;
    if (out == nullptr || capacity < kCompatibilityRequestBytes) return 0;
    header(out);
    put(out + 8, value.app_step, 2);
    put(out + 10, value.oldest_device_step, 2);
    put(out + 12, value.app_features, 8);
    return kCompatibilityRequestBytes;
}

[[nodiscard]] inline std::size_t encode_compatibility_result(const CompatibilityResult& value, std::uint8_t* out,
                                                             std::size_t capacity) {
    using namespace compatibility_detail;
    if (out == nullptr || capacity < kCompatibilityResultBytes) return 0;
    header(out);
    out[8] = static_cast<std::uint8_t>(value.status);
    put(out + 9, value.device_step, 2);
    put(out + 11, value.oldest_app_step, 2);
    put(out + 13, value.device_features, 8);
    return kCompatibilityResultBytes;
}

[[nodiscard]] inline bool decode_compatibility_result(const std::uint8_t* in, std::size_t size,
                                                      CompatibilityResult& out) {
    using namespace compatibility_detail;
    if (in == nullptr || size < kCompatibilityResultBytes || !header_ok(in) || in[8] > 2) return false;
    CompatibilityResult value{};
    value.status = static_cast<CompatibilityStatus>(in[8]);
    value.device_step = static_cast<std::uint16_t>(get(in + 9, 2));
    value.oldest_app_step = static_cast<std::uint16_t>(get(in + 11, 2));
    value.device_features = get(in + 13, 8);
    out = value;
    return true;
}

// The window check, the same on both sides.
[[nodiscard]] constexpr CompatibilityStatus compatibility_status(std::uint16_t app_step,
                                                                 std::uint16_t oldest_device_step,
                                                                 std::uint16_t device_step,
                                                                 std::uint16_t oldest_app_step) {
    if (app_step < oldest_app_step) return CompatibilityStatus::app_update_needed;
    if (device_step < oldest_device_step) return CompatibilityStatus::device_update_needed;
    return CompatibilityStatus::ok;
}

}  // namespace opentrail::companion
