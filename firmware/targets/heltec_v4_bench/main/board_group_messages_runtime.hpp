#pragma once
// F8 member messages on the board (GROUP_PAIRWISE_V1.md, "Member messages on
// the board"). Link Test only, like the QR join (D-170 b, D-163): group frames
// go over the radio only in that build.
//
// One app-task owner:
// - routes received frames to the board's group pair links before F5
//   messaging and first pairing see them (only authentic frames are taken);
// - sends one frame at a time, only into an empty radio queue, never during
//   first pairing or a QR join, and under the same transmit grant;
// - answers the phone's Send Group Text, Read Group Messages and Group
//   Delivery commands (OTGC 10 to 12), and Read Group Locations (OTGC 13):
//   the members' positions this board received (I-212).
// - sends this board's own position to each member while its phone shares it
//   (the board's sharing lease, D-155), and "stopped" when sharing ends.
// Pair keys, rosters and the board identity come only from the existing
// owners (GroupQrPairKeys, ConfigurationGroupOwner, the identity owner).
#include <cstdint>
#include <optional>

#include "heltec_group_roster_identity.hpp"
#include "heltec_v4_lora.hpp"
#include "opentrail/companion_group_configuration.hpp"
#include "opentrail/group_member_messenger.hpp"
#include "opentrail/secure_random.hpp"
#include "pairing_nvs_storage.hpp"

namespace opentrail::target::heltec_v4_bench {

class BoardGroupMessagesRuntime final : private companion::GroupMessengerPort {
public:
    BoardGroupMessagesRuntime(HeltecV4Lora& radio, security::SecureRandomSource& random);
    BoardGroupMessagesRuntime(const BoardGroupMessagesRuntime&) = delete;
    BoardGroupMessagesRuntime& operator=(const BoardGroupMessagesRuntime&) = delete;

    // True when a group pair link took the frame.
    bool on_receive(const std::uint8_t* frame, std::size_t size, std::uint64_t now_ms);
    // `may_send`: the app may queue a group frame on this poll.
    void service(std::uint64_t now_ms, bool may_send);
    // A group frame this runtime queued is still in the radio queue.
    [[nodiscard]] bool frame_queued() const { return queued_; }
    void queue_drained() { queued_ = false; }
    [[nodiscard]] bool has_work() const { return messenger_ != nullptr && messenger_->has_work(); }
    void close();
    // OTGC 10 to 13 (the phone's group chat and group locations).
    [[nodiscard]] companion::GroupConfigurationResult command(const companion::GroupConfigurationCommand&);

private:
    class Air final : public radio::RadioTransport {
    public:
        explicit Air(BoardGroupMessagesRuntime& owner) : owner_(owner) {}
        std::size_t mtu() const override { return owner_.radio_.mtu(); }
        radio::TransportStatus status() const override { return owner_.radio_.status(); }
        radio::SendResult send(radio::ByteView frame, std::uint64_t now_ms) override;
        radio::ReceiveResult receive(radio::MutableByteView) override { return {}; }
        void service(std::uint64_t) override {}

    private:
        BoardGroupMessagesRuntime& owner_;
    };

    bool begin();
    // GroupMessengerPort
    bool local(identity::roster::PublicKey& out) override;
    bool fingerprint(const identity::roster::PublicKey&, identity::roster::Fingerprint&) override;
    bool pair_at(std::size_t group_slot, std::size_t peer_slot, std::uint64_t& group,
                 persistence::GroupQrPairKeys::Entry& out) override;
    bool mark_lanes_started(std::size_t group_slot, std::size_t peer_slot,
                            const identity::roster::Digest& transaction) override;
    bool owns_group(std::uint64_t group) override;
    bool view(std::uint64_t group, companion::GroupMemberView& out) override;
    std::size_t signed_roster(std::uint64_t group, std::uint8_t* out, std::size_t capacity) override;
    bool offer_roster(std::uint64_t group, const identity::roster::PublicKey& admin, const std::uint8_t* bytes,
                      std::size_t size) override;
    persistence::PersistentKvBackend& lane_storage() override { return lanes_; }
    persistence::PersistentKvBackend& number_storage() override { return numbers_; }
    persistence::PersistentKvBackend& receive_storage() override { return receive_; }
    std::optional<location::v1::Frame> position(std::uint64_t group, std::uint64_t now_ms) override;

    HeltecV4Lora& radio_;
    security::SecureRandomSource& random_;
    Air air_;
    HeltecGroupRosterCrypto crypto_;
    GroupNvsStorage lanes_{GroupNvsStorage::Store::qr_lanes};
    GroupNvsStorage numbers_{GroupNvsStorage::Store::numbers};
    GroupNvsStorage receive_{GroupNvsStorage::Store::receive};
    // About 30 KB (three open pair links): made once in PSRAM at first use,
    // so internal RAM stays as before. The pair keys it holds are also kept
    // in plain flash (D-179), so PSRAM weakens nothing.
    companion::GroupMemberMessenger* messenger_{nullptr};
    std::uint64_t now_ms_{0}, retry_at_{0};
    std::uint32_t boot_{0};
    bool may_send_{false}, queued_{false}, closed_{false};
};

}  // namespace opentrail::target::heltec_v4_bench
