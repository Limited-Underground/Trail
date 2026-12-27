#pragma once

// F8 step 2c (D-170): the QR group join over LoRa, Link Test builds only
// (D-170 b, until I-079 is settled). One app-task owner:
// - joiner board: opens a join from the group owner's live pending join
//   (the invite this board verified and claimed over Bluetooth);
// - admin board: listens for a Start while it has a live issued invite.
// It runs GroupQrJoinConversation with the board's GroupQrJoinBoardAuthority
// over the durable QR receipts (ot_group_qrr). The board identity signs only
// QR session frames, and its X25519 static (D-172) is used only inside the
// identity owner, whichever owner holds it (the retained identity, or the
// messaging runtime). Nothing runs while first pairing owns the identity.
//
// Each board reviews the join on its own screen and button (step 2d): this
// board's ID and the other board's ID, then an 8-character code both boards show.
// The person holds the button 1 to 3 seconds on each page; a longer hold
// refuses and ends the join. Pair activation follows in a later step.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "heltec_enrollment_input_arbiter.hpp"
#include "opentrail/companion_group_configuration.hpp"
#include "heltec_group_roster_identity.hpp"
#include "opentrail/group_qr_invite.hpp"
#include "opentrail/group_qr_join_pace.hpp"
#include "opentrail/secure_random.hpp"

namespace opentrail::companion { class ConfigurationGroupOwner; }

namespace opentrail::target::heltec_v4_bench {

class BoardPairingRuntime;
class BoardMessagingRuntime;

class BoardGroupJoinRuntime {
public:
    BoardGroupJoinRuntime(HeltecEnrollmentInputArbiter& input, security::SecureRandomSource& random);
    ~BoardGroupJoinRuntime();
    BoardGroupJoinRuntime(const BoardGroupJoinRuntime&) = delete;
    BoardGroupJoinRuntime& operator=(const BoardGroupJoinRuntime&) = delete;

    // The radio owners that may hold the board identity.
    void attach(BoardPairingRuntime* pairing, BoardMessagingRuntime* messaging);

    // A received frame. True when it belongs to a QR group join: then it is
    // not passed to pairing or messaging.
    bool on_receive(const std::uint8_t* bytes, std::size_t size, std::uint64_t now_ms);
    // Starts, advances and ends joins. Call once per radio poll.
    void service(std::uint64_t now_ms);
    // The next frame to send now, then the radio's answer.
    bool next(identity::roster::qr::RadioFrame& out);
    // The radio queue's answer for that frame. An accepted frame counts as
    // sent only once it launches; one dropped before launch is reported back
    // (I-112), so its copy is offered again.
    void sent(bool accepted);
    void launched();
    void unsent();
    // A join is under way (beacons pause).
    [[nodiscard]] bool active() const;
    // I-550: group messages wait for a join, but not for a finished one that
    // only answers repeats; slow group work waits while join frames come and go.
    [[nodiscard]] bool holds_group_messages(std::uint64_t now_ms) const {
        return active() && !pace_.lets_groups_send(now_ms);
    }
    [[nodiscard]] bool exchanging(std::uint64_t now_ms) const { return active() && pace_.exchanging(now_ms); }
    // Factory reset or radio loss: ends any join and releases storage.
    void close();

private:
    struct Parts;
    static std::optional<Parts>& parts_storage();
    bool prepare();
    bool identity_free() const;
    void add_member(companion::ConfigurationGroupOwner& group, Parts& parts);
    void publish(std::uint64_t now_ms);
    void advance(std::uint64_t now_ms);
    // #546 review: staged pair keys whose committed receipt is kept go into
    // place (an aborted join's go); run between joins, at start too.
    void reconcile_staged_keys(Parts& parts);
    // I-424 (#568 review): a group whose join this board committed since it
    // started; its roster may still be coming, so its pair keys are kept.
    void note_fresh_group(std::uint64_t group);
    void activate_pair(Parts& parts, const std::array<std::uint8_t, 32>& transmit,
                       const std::array<std::uint8_t, 32>& receive);

    HeltecEnrollmentInputArbiter& input_;
    security::SecureRandomSource& random_;
    BoardPairingRuntime* pairing_{nullptr};
    BoardMessagingRuntime* messaging_{nullptr};
    Parts* parts_{nullptr};
    std::uint64_t now_{0}, retry_at_{0}, linger_until_{0};
    // #546 review: a staged-key repair that failed waits before it tries again
    // (30 s, doubling to 10 minutes), so a failing store is not written every pass.
    std::uint64_t reconcile_at_{0}, reconcile_backoff_ms_{0};
    std::array<std::uint64_t, 4> fresh_groups_{};
    // #579 review: the group of this admin's started, unfinished join (0: none).
    std::uint64_t running_group_{0};
    std::size_t fresh_next_{0};
    bool awaiting_launch_{false};
    security_evaluation::GroupQrJoinPace pace_{};
    bool recovery_checked_{false};
    // F8 step 2e: the app's view of this board's join. A finished join stays
    // visible for kResultMs; the group is read once per join.
    std::uint64_t progress_group_{0}, result_until_{0};
    std::uint32_t conversation_serial_{0}, progress_serial_{0};
    companion::GroupJoinProgress result_{};
    std::optional<identity::roster::qr::Nonce> last_opened_;
    bool closed_{false};
};

}  // namespace opentrail::target::heltec_v4_bench
