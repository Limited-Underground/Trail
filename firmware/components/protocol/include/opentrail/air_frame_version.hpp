#pragma once

// V1 version check, board to board (D-352, D-353, D-354; COMPATIBILITY.md).
// Every frame family a board sends another over the radio carries its own
// version: there is no outer header over all of them. This names the family
// of a received frame and its version, so a board can tell a frame from a
// newer partner (a known family, a version above the one it speaks) from one
// it simply does not know. Unknown means ignore: a newer frame is counted,
// never parsed further and never answered.
//
// Inner payloads (group plaintext kinds, OTLP positions, OTXT texts, OTCR
// receipts) travel inside an authenticated pair packet and carry their own
// version or kind; they are checked after decryption.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace opentrail::protocol::air {

enum class Family : std::uint8_t {
    unknown = 0,
    link_test,         // 'OTLT', version at [4]
    discovery,         // 'O' 'D', version in the high nibble of [2] (people nearby)
    pairing,           // 'O' 'P', version in the high nibble of [2] (F5 board pairing)
    qr_join,           // 'OTGJ', version at [4]
    qr_noise,          // 'OTGN', version at [4]
    introduced_pairs,  // 'OTGP', version at [4]
    f5_rekey,          // 'OTF5', version at [4] (direct conversation start and rekey)
    pair_packet,       // 'O' 'T', binary version at [2], header size 44 at [5] (Packet-v1)
};
inline constexpr std::size_t kFamilyCount = 9;

struct FrameVersion {
    Family family{Family::unknown};
    std::uint8_t version{0};  // as on the air
    std::uint8_t spoken{0};   // the highest version this firmware speaks
    // A known family whose version is above what this firmware speaks.
    [[nodiscard]] constexpr bool newer() const { return family != Family::unknown && version > spoken; }
};

// The highest version of each family this firmware speaks.
inline constexpr std::uint8_t kLinkTestVersion = 1;
inline constexpr std::uint8_t kDiscoveryVersion = 1;
inline constexpr std::uint8_t kPairingVersion = 3;  // 1 pairing, 2 completion, 3 direct completion
inline constexpr std::uint8_t kQrJoinVersion = 1;
inline constexpr std::uint8_t kQrNoiseVersion = 1;
inline constexpr std::uint8_t kIntroducedPairsVersion = 1;
inline constexpr std::uint8_t kF5RekeyVersion = 2;
inline constexpr std::uint8_t kPairPacketVersion = 1;

[[nodiscard]] inline FrameVersion classify(const std::uint8_t* frame, std::size_t size) {
    if (frame == nullptr || size < 3 || frame[0] != 'O') return {};
    // #584 review: people nearby keeps its type in the low nibble, like pairing.
    if (frame[1] == 'D') return {Family::discovery, static_cast<std::uint8_t>(frame[2] >> 4), kDiscoveryVersion};
    if (frame[1] == 'P') return {Family::pairing, static_cast<std::uint8_t>(frame[2] >> 4), kPairingVersion};
    if (frame[1] != 'T') return {};
    // Packet-v1: a binary version byte (ASCII magics use letters here) and
    // its fixed 44-byte header length at [5].
    if (frame[2] < 0x20) {
        if (size < 6 || frame[5] != 44) return {};
        return {Family::pair_packet, frame[2], kPairPacketVersion};
    }
    if (size < 5) return {};
    struct Magic {
        char a, b;
        Family family;
        std::uint8_t spoken;
    };
    static constexpr Magic kMagics[] = {
        {'L', 'T', Family::link_test, kLinkTestVersion},
        {'G', 'J', Family::qr_join, kQrJoinVersion},
        {'G', 'N', Family::qr_noise, kQrNoiseVersion},
        {'G', 'P', Family::introduced_pairs, kIntroducedPairsVersion},
        {'F', '5', Family::f5_rekey, kF5RekeyVersion},
    };
    for (const auto& m : kMagics)
        if (frame[2] == static_cast<std::uint8_t>(m.a) && frame[3] == static_cast<std::uint8_t>(m.b))
            return {m.family, frame[4], m.spoken};
    return {};
}

// Frames from newer partners, per family, for the board's log and the phone.
struct NewerFrameCounter {
    std::uint32_t total{0};
    std::uint32_t by_family[kFamilyCount]{};
    // Counts `frame` when it is from a newer partner; true then.
    bool observe(const std::uint8_t* frame, std::size_t size) {
        const auto v = classify(frame, size);
        if (!v.newer()) return false;
        if (total != UINT32_MAX) ++total;
        auto& f = by_family[static_cast<std::size_t>(v.family)];
        if (f != UINT32_MAX) ++f;
        return true;
    }
};

}  // namespace opentrail::protocol::air
