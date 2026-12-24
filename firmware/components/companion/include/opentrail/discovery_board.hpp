#pragma once
// D-271 checkpoint 2: the board's people-nearby owner (DESIGN.md 4.1-4.3).
// It joins the discovery responder and prober and the request owner to the
// radio (frames in, frames out at their time) and to the phone (OTDC search,
// heard, ask, outgoing, requests, answer, start). RAM only; app task only.
//
// Discoverable is the stored public profile's "visible" with a valid public
// name: on by default (an absent profile is visible), off answers no probe and
// holds no request (DESIGN.md 4.1, 8.4).
//
// Radio: nothing is sent until the person searches or someone probes. A
// search sends its probes 2 s apart (the prober's limits apply); a reply goes
// out in its random slot (40 ms each on the bench profile); an outgoing
// request is repeated every 3 s while it waits (30 s apart once an answer has
// arrived); an answer is sent at once and again for each repeat of the request.
//
// Pairing: an answered request gives a start (role, code, the peer's token
// commitment). The phone reads it (start) and sends begin with that role and
// code; the board's direct pairing then claims it (claim_start) and must keep
// to it: candidate_matches on every candidate before locking onto it and on
// the key the handshake reached, before committing and before confirm()
// (Portfolio I-280).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "opentrail/direct_discovery_port.hpp"
#include "opentrail/discovery_requests.hpp"

namespace opentrail::companion::discovery {

struct BoardDiscoveryTiming {
    std::uint64_t slot_ms{40};          // reply slot width (bench profile v2, DESIGN.md 8.2)
    std::uint64_t probe_every_ms{2000}; // between the probes of one search
    std::uint64_t search_ms{10000};     // a search listens this long after its first probe
    std::uint64_t request_every_ms{3000};
    std::uint64_t answered_quiet_ms{30000};  // no repeat this long after an answer arrived
    std::uint64_t answer_again_ms{1000};     // a stored answer goes out again at most this often
    // I-391 (bench 2026-12-16): an answer waits this long after the request,
    // so the asker's radio is back on receive. A board re-arms receive only in
    // its loop; while it held a chat its loop took about 270 ms and missed
    // every answer sent at once. The request's own repeat comes about 650 ms
    // later, so the answer goes between the two.
    std::uint64_t answer_after_ms{400};
};

inline constexpr std::size_t kDiscoveryOutbox = 6;

// I-411 (bench 2026-12-17): the chat that works on this board now. After a
// board restart its phone, whose texts had gone unanswered meanwhile, asked to
// start the chat again (D-306) a few seconds after the chat had come back by
// itself; both boards then claimed the start and closed the working chat for
// about a minute. A start again with the other device of a working chat is
// out of date: it is neither sent nor claimed.
class LiveChatPort {
public:
    virtual ~LiveChatPort() = default;
    // The other device of the chat this board holds, while that chat works
    // (the other board was heard on its keys lately); none otherwise.
    [[nodiscard]] virtual std::optional<IdentityKey> live_peer(std::uint64_t now_ms) const = 0;
    // I-511: the same for each chat in turn, also one that waits while another
    // holds the radio: the other device of chat number index, while it works.
    static constexpr std::size_t kChats = 8;
    [[nodiscard]] virtual std::optional<IdentityKey> working_peer(std::size_t index, std::uint64_t now_ms) const {
        return index == 0 ? live_peer(now_ms) : std::nullopt;
    }
    // I-511: that device asked to start the working chat again. It is not
    // answered; the chat may renew its keys instead.
    virtual void asked_again(const IdentityKey& peer, std::uint64_t now_ms) {
        (void)peer;
        (void)now_ms;
    }
};

class BoardDiscovery final : public DirectDiscoveryPort {
public:
    BoardDiscovery(security::SecureRandomSource& random, const IdentityKey& identity, BoardDiscoveryTiming timing = {},
                   ResponderLimits responder_limits = {}, ProberLimits prober_limits = {},
                   RequestLimits request_limits = {})
        : timing_(timing), random_(random), identity_(identity), responder_(random, identity, responder_limits),
          prober_(random, prober_limits), requests_(random, responder_, identity, request_limits) {}
    BoardDiscovery(const BoardDiscovery&) = delete;
    BoardDiscovery& operator=(const BoardDiscovery&) = delete;

    // The stored public profile (name and visible). Call at start and after
    // every change. Hidden or nameless: no reply and no request; turning off
    // also drops every frame not yet sent, the waiting and outgoing requests
    // and every start (DESIGN.md 4.1: off answers no probe, holds no request).
    void set_profile(const std::uint8_t* name, std::size_t size, bool visible);
    // The phone that used these commands is gone (disconnected, or another
    // connection of the same owner now): stop the search and forget
    // everything it saw or set up: the list (names, tokens, salts), its own
    // request, the starts, and every frame not yet sent. Replies to others'
    // probes keep working. I-282: others' requests waiting for an answer
    // (at most 3, DESIGN.md 3.5) stay for the same owner's return.
    [[nodiscard]] bool discoverable() const { return responder_.discoverable() && responder_.has_name(); }
    // D-295: the board's blocked and trusted devices and contacts-only.
    // Probes carrying the token of a blocked device get no reply (D-295).
    void set_policy(DiscoveryPeerPolicy* policy) {
        policy_ = policy;
        requests_.set_policy(policy);
    }
    // I-411: the working chat, if any (none: every start stands).
    void set_live_chat(LiveChatPort* chat) { live_chat_ = chat; }
    // D-295: the phone is linked now (it can run a pairing). phone_gone clears it.
    void set_phone_linked(bool linked) { phone_linked_ = linked; }

    // A received radio frame. True if it was a discovery frame (consumed,
    // whatever its content); false leaves it to the other owners.
    bool on_frame(const std::uint8_t* data, std::size_t size, std::uint64_t now_ms);
    // The next frame due now, if any (out holds at least wire::kMaxFrameBytes).
    // answers_only (D-306, bench 2026-12-15): while a pairing holds the radio,
    // only a waiting answer may go. A request to start again starts the
    // answering board's pairing at once, so the asker's copies must still
    // get that answer if the first was not heard; otherwise both sides wait
    // until the pairing's request ends (5 minutes) and nothing starts.
    [[nodiscard]] bool next_frame(std::uint64_t now_ms, std::uint8_t* out, std::size_t& size,
                                  bool answers_only = false);
    // I-287: the frame next_frame last gave the radio may still wait there (a
    // CAD back-off). It may go only while it is still wanted: whatever drops
    // the outbox's frames (Discoverable off, the phone gone, a new or stopped
    // search for a probe, a reset) withdraws it too. The radio asks this just
    // before it transmits a discovery frame.
    [[nodiscard]] bool handed_frame_wanted() const { return handed_.live; }
    [[nodiscard]] bool has_work(std::uint64_t now_ms) const;

    // DirectDiscoveryPort: the phone's people-nearby commands.
    [[nodiscard]] DirectConfigurationResult discovery(const DirectConfigurationCommand&, std::uint64_t now_ms) override;

    // The phone's begin with this role and code: the start it names, once.
    [[nodiscard]] std::optional<PairingStart> claim_start(PairingRole role, std::uint32_t code, std::uint64_t now_ms);
    [[nodiscard]] bool start_waiting(bool initiator, std::uint32_t code, std::uint64_t now_ms) override;
    // The pairing from a claimed start reached its key and committed.
    bool confirm(const PairingStart& start, std::uint64_t now_ms) { return requests_.confirm_paired(start, now_ms); }
    // I-511: nobody answered the pairing of this start again, so its request
    // ends too (the phone reads no answer) instead of starting it once more.
    void unanswered(const PairingStart& start, std::uint64_t now_ms) {
        requests_.give_up(start, now_ms);
        // The answering side: its answer named a pairing that is over.
        if (start.again && start.role == PairingRole::responder) requests_.withdraw_answer(start.answer_nonce);
    }
    // Restart, factory reset: forget everything.
    void reset();
    void phone_gone();
    // I-282: another owner (a new owner generation): phone_gone(), and the
    // waiting requests go too.
    void owner_changed();

    // I-391 (bench 2026-12-16): what became of each answer to this board's
    // request, for the bench log (counts only). An answer taken makes a start;
    // the phone reads it (OTDC 25), claims it with its begin, or the start's
    // 2-minute window ends unclaimed. I-411: or it is dropped because the chat
    // it would start again works (live), and a request to start a working chat
    // again is not sent (again_refused_live).
    struct StartCounters {
        std::uint32_t answers_taken{0}, starts_read{0}, starts_claimed{0}, starts_expired{0};
        std::uint32_t starts_live{0}, again_refused_live{0};
        bool operator==(const StartCounters& o) const {
            return answers_taken == o.answers_taken && starts_read == o.starts_read &&
                   starts_claimed == o.starts_claimed && starts_expired == o.starts_expired &&
                   starts_live == o.starts_live && again_refused_live == o.again_refused_live;
        }
    };
    [[nodiscard]] StartCounters start_counters(std::uint64_t now_ms) {
        expire_starts(seen(now_ms));
        return start_counters_;
    }
    // I-407 (bench 2026-12-16): what became of others' probes, for the bench
    // log (counts only). Each probe heard is answered or refused: blocked (a
    // device this board blocked, or the chat list could not be read), hidden
    // (not discoverable, or no name), or limited (the reply limits, or a probe
    // that does not ask for people).
    struct ProbeCounters {
        std::uint32_t heard{0}, answered{0}, blocked{0}, hidden{0}, limited{0};
        bool operator==(const ProbeCounters& o) const {
            return heard == o.heard && answered == o.answered && blocked == o.blocked && hidden == o.hidden &&
                   limited == o.limited;
        }
    };
    [[nodiscard]] ProbeCounters probe_counters() const { return probe_counters_; }

    // For tests and logs.
    [[nodiscard]] std::size_t queued_frames() const;
    [[nodiscard]] const DiscoveryResponder& responder() const { return responder_; }
    [[nodiscard]] PeerRequestOwner& requests() { return requests_; }

private:
    struct Out {
        wire::FrameBuffer bytes{};
        std::size_t size{0};
        std::uint64_t not_before_ms{0};
    };
    struct Handed {
        bool live{false};
        bool probe{false};
    };
    template <class Frame>
    bool queue(const Frame& frame, std::uint64_t not_before_ms);
    void pull_starts(std::uint64_t now_ms);
    void drop_queued(bool probes_only);
    void forget_exchanges();
    std::uint64_t seen(std::uint64_t now_ms) const { return now_ms > latest_ms_ ? now_ms : latest_ms_; }

    // D-295: this board's own one-time token in each of its probes.
    bool add_asker(wire::Probe& probe);

    const BoardDiscoveryTiming timing_;
    security::SecureRandomSource& random_;
    const IdentityKey identity_;
    DiscoveryPeerPolicy* policy_{nullptr};
    DiscoveryResponder responder_;
    DiscoveryProber prober_;
    PeerRequestOwner requests_;
    std::array<Out, kDiscoveryOutbox> outbox_{};
    Handed handed_{};
    std::uint64_t search_until_ms_{0}, next_probe_ms_{0}, next_request_ms_{0}, next_answer_ms_{0}, latest_ms_{0};
    // Starts taken from the request owner, waiting for the phone's begin.
    std::array<std::optional<PairingStart>, kPendingStarts + 1> starts_{};
    bool phone_linked_{false};
    // I-391: the start counters, and which held starts the phone has read.
    void expire_starts(std::uint64_t now_ms);
    // I-411: drops each start again with the other device of the working chat.
    void drop_live_starts(std::uint64_t now_ms);
    // I-511: the working chat's device whose key pred accepts, if any.
    template <class Pred>
    std::optional<IdentityKey> working(std::uint64_t now_ms, Pred pred) const;
    LiveChatPort* live_chat_{nullptr};
    StartCounters start_counters_{};
    ProbeCounters probe_counters_{};
    std::array<bool, kPendingStarts + 1> start_read_{};
    bool responder_waiting(std::uint64_t now_ms) const;
};

}  // namespace opentrail::companion::discovery
