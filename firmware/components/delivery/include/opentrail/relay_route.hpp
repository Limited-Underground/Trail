#pragma once
// A board's side of the MeshTrail Repeater: whether one is there for it and a
// contact, which copies of a protected frame go in the relay form, and in which
// form an answer goes (docs/protocol/REPEATER_RELAY_ENVELOPE_V1.md).
//
// Without an announcement that names this board and the contact, every frame
// goes as before. RAM only, no secrets, no radio. App task only.
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "opentrail/relay_envelope.hpp"

namespace opentrail::delivery {

class RelayRoute final {
public:
    // Three announcements missed, and a little.
    static constexpr std::uint64_t kPresentMs = 200000;
    // A contact reached only through the repeater: that long, frames go to it
    // at once; then a frame's first copy goes directly again.
    static constexpr std::uint64_t kViaRepeaterMs = 600000;
    // The same frame again this soon is the repeater's copy.
    static constexpr std::uint64_t kCopyMs = 2000;
    // An answer to a frame in the relay form heard from its sender waits until
    // the repeater's copy is over.
    static constexpr std::uint64_t kAnswerWaitMs = 400;
    static constexpr std::size_t kContacts = 16;

    // How a frame came: directly, in the relay form from its sender's own radio,
    // or as the repeater's copy.
    enum class Came : std::uint8_t { direct, relay_form, through_repeater };

    void set_own_key(const relay::PublicKey& key) { own_ = key; }

    // True when the frame is an announcement (taken, whoever it serves).
    bool on_announcement(radio::ByteView frame, std::uint64_t now_ms);
    // The repeater that passes frames between this board and the contact, 0 for none.
    [[nodiscard]] std::uint32_t repeater_for(const relay::PublicKey& contact, std::uint64_t now_ms) const;

    // The repeater this copy of a Packet-v1 frame goes through, 0 for a direct
    // copy. An answer goes in the form its frame came in (either relay one). Copies of a DATA: the
    // first directly, the second relayed, later ones relayed when the contact is
    // known to read that form, else directly.
    [[nodiscard]] std::uint32_t choose(const relay::PublicKey& contact, radio::ByteView packet,
                                       std::uint64_t now_ms) const;
    // The answer has to wait a moment longer.
    [[nodiscard]] bool answer_waits(radio::ByteView packet, std::uint64_t now_ms) const;
    // The radio took this copy.
    void sent(radio::ByteView packet);

    // This frame was taken from the contact a moment ago: a copy of it.
    [[nodiscard]] bool is_copy(radio::ByteView packet, std::uint64_t now_ms) const;
    // A frame of this contact was taken (it decrypted). fresh: not a repeat, so
    // it proves which way the contact is reached.
    void taken(const relay::PublicKey& contact, radio::ByteView packet, Came came, bool fresh,
               std::uint64_t now_ms);
    [[nodiscard]] bool via_repeater(const relay::PublicKey& contact, std::uint64_t now_ms) const;

private:
    struct Contact {
        relay::PublicKey key{};
        bool used{false};
        std::uint64_t via_until_ms{0};  // 0: directly
        std::uint64_t at_ms{0};
    };
    using Tag = std::array<std::uint8_t, relay::kPacketTagBytes>;
    static bool tag_of(radio::ByteView packet, Tag& out);
    const Contact* find(const relay::PublicKey& key) const;
    Contact& place(const relay::PublicKey& key);

    relay::PublicKey own_{};
    // The last announcement that named this board.
    std::array<std::uint8_t, relay::kAnnouncementMaximumBytes> announcement_{};
    std::size_t announcement_bytes_{0};
    std::uint64_t announced_ms_{0};
    std::array<Contact, kContacts> contacts_{};  // used: reads the relay form
    Tag out_{};               // the DATA being sent
    std::uint8_t copies_{0};  // its copies so far
    Tag in_{};                // the last frame taken
    std::uint64_t in_ms_{0};
    bool in_any_{false};
    // The last DATA taken: its answer goes the same way.
    std::uint32_t answers_id_{0};
    bool answer_relayed_{false};
    std::uint64_t answer_from_ms_{0};
};

}  // namespace opentrail::delivery
