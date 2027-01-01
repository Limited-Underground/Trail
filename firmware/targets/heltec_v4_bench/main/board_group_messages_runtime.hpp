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
// I-159: it also runs the board's introduced pairs (GroupIntroducedPairs):
// their handshake frames are routed to it first, its committed pairs are
// links of the messenger, and it answers Group Pairs (OTGC 15).
#include <array>
#include <cstdint>
#include <optional>

#include "heltec_group_roster_identity.hpp"
#include "heltec_v4_lora.hpp"
#include "opentrail/companion_group_configuration.hpp"
#include "opentrail/group_introduced_pairs.hpp"
#include "opentrail/group_member_messenger.hpp"
#if OPENTRAIL_SERVER_DIRECT
#include "opentrail/server_direct_phone.hpp"
#endif
#include "opentrail/secure_random.hpp"
#include "pairing_nvs_storage.hpp"

namespace opentrail::target::heltec_v4_bench {

class BoardGroupMessagesRuntime final : private companion::GroupMessengerPort,
                                        private companion::IntroducedPairsPort {
public:
    BoardGroupMessagesRuntime(HeltecV4Lora& radio, security::SecureRandomSource& random);
    BoardGroupMessagesRuntime(const BoardGroupMessagesRuntime&) = delete;
    BoardGroupMessagesRuntime& operator=(const BoardGroupMessagesRuntime&) = delete;

    // True when a group pair link took the frame.
    bool on_receive(const std::uint8_t* frame, std::size_t size, std::uint64_t now_ms);
    // `may_send`: the app may queue a group frame on this poll.
    void service(std::uint64_t now_ms, bool may_send);
    // I-550: a pass that leaves the group work for later (a join is exchanging
    // frames). Only the clock moves on, for the phone's commands.
    void skip_pass(std::uint64_t now_ms) { now_ms_ = now_ms; }
    // I-418 (bench 2026-12-19): where a service() call spends its time, for
    // the bench log: the introduced pairs' service, then the messenger's calls
    // into this runtime (its local key, pair keys, admin question, roster
    // views, signed rosters, positions and introduced links), and the whole
    // messenger service. The longest of each in one call since the last
    // take, in microseconds; taking clears them.
    enum class Step : std::uint8_t {
        introduced, local, pairs, owns, views, rosters, positions, links, messenger, count
    };
    static constexpr std::size_t kSteps = static_cast<std::size_t>(Step::count);
    std::array<std::int64_t, kSteps> take_step_times() {
        const auto most = step_most_;
        step_most_ = {};
        return most;
    }
    // A group frame this runtime queued is still in the radio queue.
    [[nodiscard]] bool frame_queued() const { return queued_; }
    // I-633: "Need assistance" waits for the radio; the queued frame never left.
    [[nodiscard]] bool urgent_waiting() { return messenger_ != nullptr && messenger_->urgent_waiting(); }
    void frame_unsent(std::uint64_t now_ms) {
        if (queued_ && messenger_ != nullptr) messenger_->frame_unsent(now_ms);
    }
    void queue_drained() {
        queued_ = false;
        if (messenger_ != nullptr) messenger_->queue_drained();
    }
    // Asked before each launch of a queued group frame: a position goes only
    // while this board still shares with its group (D-286, stop wins).
    [[nodiscard]] bool launch_allowed();
    [[nodiscard]] bool has_work() const {
        return (messenger_ != nullptr && messenger_->has_work()) || (introduced_ != nullptr && introduced_->has_work());
    }
    void close();
    // OTGC 10 to 13 (the phone's group chat and group locations).
    [[nodiscard]] companion::GroupConfigurationResult command(const companion::GroupConfigurationCommand&);
    // I-199: room when the free number records and receive histories cover
    // everything `groups` could still claim (a number record each, up to five
    // histories each, less what they hold). Read only; unavailable when the
    // stores are not ready or cannot be read.
    [[nodiscard]] companion::GroupRecordsRoom records_room(const identity::roster::GroupName* groups, std::size_t count,
                                                           const identity::roster::Fingerprint& local);
    // I-160: frees a cleared group's receive histories and, with `numbers`,
    // its sender-number record. False when the stores are not ready or a
    // record could not be confirmed gone.
    [[nodiscard]] bool forget_records(const identity::roster::GroupName& group,
                                      const identity::roster::Fingerprint& local, bool numbers);
#if OPENTRAIL_SERVER_DIRECT
    // Group operations 29 to 33, and what the connected app can show.
    [[nodiscard]] companion::ServerDirectResult direct_command(const companion::ServerDirectCommand&);
    void app_shows_direct(bool can) { direct_phone_.app_shows(can); }
#endif
    // Gateway build (D-374): the messenger for the gateway link, which reads
    // and collects texts and positions in the phone's place. App task only,
    // as for phone commands; null when the runtime cannot start.
    [[nodiscard]] companion::GroupMemberMessenger* gateway_messenger() { return begin() ? messenger_ : nullptr; }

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

    // The board identity, for introduced-pair starts and bindings only.
    class PairSigner final : public identity::roster::RosterSigner {
    public:
        bool refresh();
        const identity::roster::PublicKey& public_key() const override { return key_; }
        bool sign(const std::uint8_t* bytes, std::size_t size, identity::roster::Signature& out) const override;

    private:
        identity::roster::PublicKey key_{};
    };
    // The introduced pair records and lanes: two namespaces, one store each.
    class PairStorage final : public persistence::PersistentKvBackend {
    public:
        using Error = persistence::PersistentKvBackendError;
        [[nodiscard]] bool ready() { return records_.ready() && lanes_.ready(); }
        void retire() {
            records_.retire();
            lanes_.retire();
        }
        Error read_blob(const char*, const char*, const char*, std::uint8_t*, std::size_t, std::size_t&) override;
        Error write_blob(const char*, const char*, const char*, const std::uint8_t*, std::size_t) override;
        Error erase_key(const char*, const char*, const char*) override;
        Error commit(const char*, const char*) override;

    private:
        GroupNvsStorage* store(const char* space);
        GroupNvsStorage records_{GroupNvsStorage::Store::pair_records};
        GroupNvsStorage lanes_{GroupNvsStorage::Store::pair_lanes};
    };
    // I-499: the ended groups' progress, one blob in default NVS.
    class EndedStorage final : public persistence::PersistentKvBackend {
    public:
        using Error = persistence::PersistentKvBackendError;
        Error read_blob(const char*, const char*, const char*, std::uint8_t*, std::size_t, std::size_t&) override;
        Error write_blob(const char*, const char*, const char*, const std::uint8_t*, std::size_t) override;
        Error erase_key(const char*, const char*, const char*) override;
        Error commit(const char*, const char*) override;
    };
    bool begin();
    void log_introduced(const companion::GroupIntroducedPairs::Counters& before);
    // GroupMessengerPort and IntroducedPairsPort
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
    std::int64_t clock_us() override;
    persistence::PersistentKvBackend& number_storage() override { return numbers_; }
    persistence::PersistentKvBackend& receive_storage() override { return receive_; }
    // D-377 (I-465): received texts kept until the phone collects them.
    persistence::PersistentKvBackend* inbox_storage() override { return &inbox_; }
    // D-377 part 2: sent texts kept until every recipient confirmed them.
    persistence::PersistentKvBackend* outbox_storage() override { return &outbox_; }
    persistence::PersistentKvBackend* ended_storage() override { return &ended_; }
#if OPENTRAIL_SERVER_DIRECT
    // Private texts with the group's server; only the gateway build may be the
    // server's board.
    bool direct_parts(DirectParts& out) override;
    bool direct_random(std::uint8_t* out, std::size_t size) override { return random(out, size); }
#endif
    location::v1::Share position(std::uint64_t group, std::uint64_t now_ms) override;
    bool introduced_at(std::size_t index, bool lanes, companion::GroupIntroducedPairs::Link& out) override;
    // D-337 (I-425): member Leave.
    bool sign_leave(const std::uint8_t* body, std::size_t size, identity::roster::Signature& out) override;
    bool verify_leave(const identity::roster::PublicKey& member, const std::uint8_t* body, std::size_t size,
                      const identity::roster::Signature& signature) override;
    bool remove_member(std::uint64_t group, const identity::roster::PublicKey& member) override;
    bool keep_leave(std::uint64_t group, std::uint32_t version) override;
    KeptLeave kept_leave(std::uint64_t& group, std::uint32_t& version) override;
    void leave_done(std::uint64_t group) override;
    void leave_dropped(std::uint64_t group) override;
    void text_kept(std::uint64_t group, const identity::roster::PublicKey& sender, std::uint32_t number,
                   std::uint32_t serial) override;
    bool wipe_ended_group_keys(std::uint64_t group) override;
    bool pairs_readable() override;
    void text_dropped(std::uint64_t group, std::uint32_t number, unsigned members, TextDrop reason) override;
    void introduced_opened(std::size_t index, const identity::roster::Digest& transaction) override;
    // IntroducedPairsPort
    const identity::roster::RosterCrypto& crypto() override { return crypto_; }
    const identity::roster::RosterSigner* signer() override;
    bool random(std::uint8_t* out, std::size_t size) override;
    persistence::PersistentKvBackend& rosters() override;
    persistence::PersistentKvBackend& catalog() override;
    persistence::PersistentKvBackend& pair_records() override { return pairs_; }
    companion::GroupConfigurationResult group_pairs(const companion::GroupConfigurationCommand&);
    companion::GroupConfigurationResult group_coming(const companion::GroupConfigurationCommand&);

    HeltecV4Lora& radio_;
    security::SecureRandomSource& random_;
    Air air_;
    HeltecGroupRosterCrypto crypto_;
    GroupNvsStorage lanes_{GroupNvsStorage::Store::qr_lanes};
    GroupNvsStorage numbers_{GroupNvsStorage::Store::numbers};
    GroupNvsStorage receive_{GroupNvsStorage::Store::receive};
    GroupNvsStorage inbox_{GroupNvsStorage::Store::inbox};
    GroupNvsStorage outbox_{GroupNvsStorage::Store::outbox};
#if OPENTRAIL_SERVER_DIRECT
    GroupNvsStorage direct_inbox_{GroupNvsStorage::Store::direct_inbox};
    GroupNvsStorage direct_outbox_{GroupNvsStorage::Store::direct_outbox};
    GroupNvsStorage direct_state_{GroupNvsStorage::Store::direct_state};
    companion::ServerDirectPhone direct_phone_{OPENTRAIL_GATEWAY != 0};
#endif
    PairStorage pairs_;
    PairSigner signer_;
    persistence::PersistentKvBackend* rosters_{nullptr};
    persistence::PersistentKvBackend* catalog_{nullptr};
    // About 30 KB (three open pair links): made once in PSRAM at first use,
    // so internal RAM stays as before. The pair keys it holds are also kept
    // in plain flash (D-179), so PSRAM weakens nothing.
    companion::GroupMemberMessenger* messenger_{nullptr};
    // I-159: the introduced pairs (rosters, handshake state and four records
    // per group), made once in PSRAM next to the messenger. Their keys live in
    // memory only and are wiped on close.
    companion::GroupIntroducedPairs* introduced_{nullptr};
    // I-418: step timing (see take_step_times).
    struct Timed {
        BoardGroupMessagesRuntime& owner;
        Step step;
        std::int64_t started;
        Timed(BoardGroupMessagesRuntime& o, Step s);
        ~Timed();
    };
    std::array<std::int64_t, kSteps> step_pass_{}, step_most_{};
    bool in_service_{false};
    std::uint64_t now_ms_{0}, retry_at_{0};
    std::uint32_t boot_{0};
    // I-504: the last phone read logged, so an idle phone's repeated empty reads log once.
    std::uint32_t logged_read_after_{0xffffffffU};
    EndedStorage ended_{};
    bool may_send_{false}, queued_{false}, closed_{false};
    bool pairs_readable_{true};  // I-518: as last logged
};

#if OPENTRAIL_SERVER_DIRECT
// The phone's private texts with a server, answered by the one runtime above.
companion::ConfigurationServerDirectBackend& companion_server_direct_backend();
#endif

}  // namespace opentrail::target::heltec_v4_bench
