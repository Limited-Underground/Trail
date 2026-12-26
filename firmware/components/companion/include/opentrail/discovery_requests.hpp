#pragma once
// D-271 discovery: chat requests and answers between two boards that found
// each other (DESIGN.md 4.3, 3.3, 3.5, 8.6; SR-6, SR-7, SR-9). RAM only.
//
// Asker: its phone picks a person reply (token t, probe ID P, salt r) and
// says Ask. The board makes its own one-time token t_s for this request
// (same probe ID, fresh salt s_s) and a nonce, and sends a request frame
// naming t. Target: a discoverable board that sent t within the last 5
// minutes holds the request (at most 3 waiting, a new one replaces the
// oldest; at most 6 new ones per 10 minutes whatever the sender) and tells
// its phone "Someone using the name ... wants to chat". Accept sends an
// answer frame; Not now sends nothing (the asker's phone shows "No answer"
// when the request expires: no "Declined" from an unauthenticated frame);
// Mute keeps the same request from showing again for an hour (RAM only; it
// never touches the durable block list).
//
// Once answered, both boards start the direct pairing (asker = initiator)
// with the code 1 + (H(both tokens, both nonces) mod 999999), within a
// machine window of 2 minutes, and keep the other side's token, probe ID and
// salt: the pairing accepts only a candidate whose identity key matches it
// (candidate_matches, DESIGN.md 3.3), first frame and end.
//
// Consent: the phone's own protected commands (Ask, Accept), as for the
// code route in checkpoint 1; this owner holds the exact binding they name.
// Names here are claims, never shown with a Known/Verified mark (SR-6).
//
// D-295: who is asking. The request's own token, under the probe ID of our
// reply it names, is checked against the board's keys (DiscoveryPeerPolicy).
// A blocked device's request is dropped without a word, whatever its kind.
// With contacts-only on, a first-time request from a device this board does
// not trust is dropped the same way. Any of these drops looks like being out
// of range.
//
// D-296: a request to start again (kind again) does not answer a search: it
// is sent straight to a contact, tagged with the pair's contact secret
// (discovery_tokens.hpp), and the board answers it by itself, with no Accept
// and also while it is not discoverable (discoverable governs strangers
// only). Only for a contact this board still trusts and has not blocked, and
// only while its phone is there to run the pairing; otherwise it is dropped.
// Nobody without the secret can make the tag, so a forged request matches no
// contact, is dropped before the request budget and tells nothing. The
// pairing must still reach exactly the contact's key (candidate_matches).
//
// D-304: no request to start again takes effect twice. Its nonce carries the
// asker's counter for that contact (saved by the asker before it goes); this
// board takes a counter only above the highest it accepted from that contact
// and saves it before anything else. Copies of that same request are still
// answered while it is live here (kAgainSeen, RAM only, as long as the
// request may wait); after that, or after a restart, a copy gets nothing and
// spends nothing. I-372: a request this board never heard is new to it, so a
// copy played later is answered once (a pairing that cannot reach the asker's
// key); any later request it hears from that contact makes it worthless.
//
// D-328, I-415: a request to start again from a device the person removed is
// held for the person. At most one of the 3 waiting is such a card, it takes
// only a free place, and a first-time request takes its place before any other.
//
// Time: a monotonic millisecond clock; if it steps back, the owner keeps the
// latest time it saw, so no deadline, mute or limit restarts (as the
// discovery owners).
//
// App task only; no radio here: the caller transmits the frames returned.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "opentrail/discovery_owner.hpp"

namespace opentrail::companion::discovery {

inline constexpr std::size_t kWaitingRequests = 3;
inline constexpr std::size_t kMutedTokens = 16;
inline constexpr std::size_t kNewRequestTimes = 8;
inline constexpr std::size_t kTombstones = 8;
inline constexpr std::size_t kPendingStarts = 4;
inline constexpr std::size_t kAgainSeen = 4;  // D-304: requests to start again live here
inline constexpr char kRequestCodeDomain[] = "MeshTrail request code v1";

// D-295: what this board knows about the device behind a one-time token.
enum class PeerStanding : std::uint8_t { unknown, trusted, blocked };
class DiscoveryPeerPolicy {
public:
    virtual ~DiscoveryPeerPolicy() = default;
    [[nodiscard]] virtual PeerStanding standing(const wire::ProbeId& probe, const wire::Salt& salt,
                                                const wire::Token& token) = 0;
    // "Only my contacts can ask to chat"; on when it cannot be read.
    [[nodiscard]] virtual bool contacts_only() = 0;
    // D-296: the trusted, not blocked contact whose contact secret tags this
    // request to start again (its target), if any.
    [[nodiscard]] virtual std::optional<IdentityKey> again_asker(const wire::Request& request) {
        (void)request;
        return std::nullopt;
    }
    // D-296: the contact secret this board holds with a trusted, not blocked
    // contact, once both halves are here.
    [[nodiscard]] virtual std::optional<ContactSecret> contact_secret_for(const IdentityKey& peer) {
        (void)peer;
        return std::nullopt;
    }
    // D-296: a trusted, not blocked contact (with or without the secret yet).
    [[nodiscard]] virtual bool is_contact(const IdentityKey& peer) {
        (void)peer;
        return false;
    }
    // D-304: the next request counter for this contact, saved before the
    // request goes; nothing when it cannot be saved or is at its limit.
    [[nodiscard]] virtual std::optional<std::uint32_t> next_again_counter(const IdentityKey& peer) {
        (void)peer;
        return std::nullopt;
    }
    // D-304: true only for a counter above the highest accepted from this
    // contact, once it is saved.
    [[nodiscard]] virtual bool accept_again_counter(const IdentityKey& peer, std::uint32_t counter) {
        (void)peer;
        (void)counter;
        return false;
    }
    // D-328 (I-415): the device this board's person removed from contacts,
    // not blocked, whose kept contact secret tags this request to start
    // again. Its request is shown to the person, never answered by itself.
    [[nodiscard]] virtual std::optional<IdentityKey> removed_asker(const wire::Request& request) {
        (void)request;
        return std::nullopt;
    }
    // D-328: as accept_again_counter, for a removed device.
    [[nodiscard]] virtual bool accept_removed_counter(const IdentityKey& peer, std::uint32_t counter) {
        (void)peer;
        (void)counter;
        return false;
    }
};

struct RequestLimits {
    std::uint64_t request_ms{300000};   // D-110: the human wait, at most 5 minutes
    std::uint64_t machine_ms{120000};   // OD-6: the pairing after the answer
    unsigned new_per_window{6};         // new requests a board takes, whatever the sender (accepted limit)
    std::uint64_t window_ms{600000};
    std::uint64_t mute_ms{3600000};
};

enum class PairingRole : std::uint8_t { initiator, responder };

// What the direct pairing needs once a request is answered.
struct PairingStart {
    PairingRole role{PairingRole::initiator};
    std::uint32_t code{0};              // 1..999999; separates attempts, not a secret
    wire::ProbeId probe{};              // the peer's token commitment ...
    wire::Token peer_token{};
    wire::Salt peer_salt{};
    wire::Nonce answer_nonce{};         // which answer this start comes from
    wire::Name<wire::kReplyNameMaxBytes> peer_name{};  // a claim, for the phone's card
    std::uint64_t machine_deadline_ms{0};
    bool again{false};                  // D-295: starting a chat again (the phone runs it without asking)
};

// The pairing's candidate filter: true only for the identity key behind the
// token the person picked or accepted.
[[nodiscard]] bool candidate_matches(const PairingStart& start, const IdentityKey& candidate);
[[nodiscard]] std::uint32_t request_code(const wire::Token& request_token, const wire::Token& answer_token,
                                         const wire::Nonce& request_nonce, const wire::Nonce& answer_nonce);

struct IncomingRequest {
    std::uint32_t id{0};                // local handle for the phone, never 0 when used
    wire::Request frame{};
    wire::ProbeId probe{};              // of our reply the request names
    std::uint64_t received_ms{0}, deadline_ms{0};
    std::uint32_t order{0};             // arrival order: a first-time request replaces the oldest waiting
};

struct OutgoingRequest {
    wire::Request frame{};              // to send (and send again) until paired or expired
    wire::ProbeId probe{};
    wire::Token target_token{};         // the target's reply token (frame.target, or for again computed here)
    wire::Salt target_salt{};
    wire::Name<wire::kReplyNameMaxBytes> target_name{};
    std::uint64_t deadline_ms{0};
    bool paired{false};
};

enum class RequestResult : std::uint8_t {
    ignored,        // dropped quietly: not for us, not discoverable, muted, over a limit, malformed
    held,           // a new waiting request for the phone
    repeat,         // a request already held, dismissed (Not now, Mute) or answered: nothing new
    answer_again,   // a request already accepted: send stored_answer() again
    answered,       // D-295: a request to start again, answered now: send stored_answer()
};

// answered: the pairing reached the answering board's key (confirm_paired).
enum class OutgoingStatus : std::uint8_t { none, waiting, answered, no_answer };

class PeerRequestOwner {
public:
    PeerRequestOwner(security::SecureRandomSource& random, DiscoveryResponder& responder, const IdentityKey& identity,
                     RequestLimits limits = {})
        : random_(random), responder_(responder), identity_(identity), limits_(limits) {}
    PeerRequestOwner(const PeerRequestOwner&) = delete;
    PeerRequestOwner& operator=(const PeerRequestOwner&) = delete;

    // This board's public name, cut to 13 bytes for request frames; refused
    // unless the whole input is a valid name.
    bool set_name(const std::uint8_t* bytes, std::size_t size);

    // D-295: the board's keys (blocked and trusted devices). Without one,
    // nobody is blocked or trusted here and contacts-only is off.
    void set_policy(DiscoveryPeerPolicy* policy) { policy_ = policy; }

    // Asker. One outgoing request at a time; a new Ask (or a cancel) replaces
    // it and drops every start it gave that was not taken yet. again (D-295):
    // a request to start again with a contact.
    [[nodiscard]] std::optional<wire::Request> ask(const wire::PersonReply& picked, std::uint64_t now_ms);
    // D-296: ask a contact (its identity key and the pair's contact secret)
    // to start a chat again, without a search.
    [[nodiscard]] std::optional<wire::Request> ask_again(const IdentityKey& peer, const ContactSecret& secret,
                                                         std::uint32_t counter, std::uint64_t now_ms);
    [[nodiscard]] OutgoingStatus outgoing_status(std::uint64_t now_ms) const;
    [[nodiscard]] const OutgoingRequest* outgoing(std::uint64_t now_ms) const;
    void cancel_outgoing();
    // An answer frame naming our request exactly. Its fields are public on
    // the air, so anyone can forge one: each distinct answer gives its own
    // start (4 places; when full, a new answer replaces the oldest not yet
    // taken, so forged answers cannot keep the real one out), the request
    // stays open, and only the pairing that reaches the picked key settles it
    // (confirm_paired). A forged answer costs a failed attempt, never the
    // real exchange. Answers never take the place of an accepted request's
    // start: each role has its own.
    bool on_answer(const wire::Answer& answer, std::uint64_t now_ms);
    // The pairing from this start reached the matching key and committed.
    // Trusts the caller: the pairing runtime must have checked
    // candidate_matches(start, peer key) on the key the handshake reached,
    // first frame and end, before calling this (slice 3b, Portfolio I-280).
    bool confirm_paired(const PairingStart& start, std::uint64_t now_ms);

    // Target. may_answer (D-295): this board may answer a request to start
    // again now (its phone is there and no other start waits for it).
    [[nodiscard]] RequestResult on_request(const wire::Request& request, std::uint64_t now_ms,
                                           bool may_answer = false);
    [[nodiscard]] std::optional<wire::Answer> stored_answer(const wire::Request& request, std::uint64_t now_ms) const;
    // I-511: a contact's request to start again whose counter was taken here
    // and which is still open (a copy or replay of an older one is not).
    [[nodiscard]] bool again_open(const wire::Request& request, std::uint64_t now_ms) const;
    // I-511: the start of this answer is gone without a pairing. Its copies
    // must not go out any more (the asker would pair with nobody); a later
    // copy of the request may get a new answer.
    void withdraw_answer(const wire::Nonce& answer_nonce);
    // I-511: the asker's pairing from this start was never answered: the
    // outgoing request ends now, with no answer.
    void give_up(const PairingStart& start, std::uint64_t now_ms);
    [[nodiscard]] std::size_t waiting_count(std::uint64_t now_ms) const;
    [[nodiscard]] const IncomingRequest* waiting(std::size_t index, std::uint64_t now_ms) const;
    [[nodiscard]] const IncomingRequest* find(std::uint32_t id, std::uint64_t now_ms) const;
    // The phone's answers. Accept returns the answer frame to send; refused
    // while an accepted request's pairing has not started yet.
    [[nodiscard]] std::optional<wire::Answer> accept(std::uint32_t id, std::uint64_t now_ms);
    bool not_now(std::uint32_t id, std::uint64_t now_ms);
    bool mute(std::uint32_t id, std::uint64_t now_ms);

    // The next pairing to start now, oldest first; each is given once.
    [[nodiscard]] std::optional<PairingStart> take_start(std::uint64_t now_ms);
    // Restart, factory reset or Discoverable off: forget every request.
    void reset();
    // I-282: the phone disconnected, or another connection of the same owner
    // took its place. Its own data goes (its outgoing request and every start
    // from its Ask or Accept); requests from others waiting for an answer (at
    // most kWaitingRequests, DESIGN.md 3.5) stay in RAM for its return, with
    // what keeps their copies from showing again (answered and dismissed
    // requests, mutes, the new-request budget). Another owner: reset().
    void phone_gone();

private:
    // A request answered or dismissed is remembered until its own deadline,
    // so copies of it (retransmissions, replays) never show again.
    struct Tombstone {
        wire::Token own{};
        wire::Nonce nonce{};
        std::uint64_t until_ms{0};
        bool answered{false};
        wire::Answer answer{};
    };
    bool live(const IncomingRequest& r, std::uint64_t now_ms) const {
        return r.id != 0 && r.deadline_ms > now_ms;
    }
    IncomingRequest* find_live(std::uint32_t id, std::uint64_t now_ms);
    const Tombstone* tombstone(const wire::Request& request, std::uint64_t now_ms) const;
    void bury(const IncomingRequest& r, const wire::Answer* answer, std::uint64_t now_ms);
    bool add_start(const PairingStart& start, std::uint64_t now_ms);
    void drop_starts(PairingRole role);
    bool pending_start(PairingRole role, std::uint64_t now_ms) const;
    std::uint64_t seen(std::uint64_t now_ms) const { return now_ms > latest_ms_ ? now_ms : latest_ms_; }
    std::uint64_t observe(std::uint64_t now_ms) { return latest_ms_ = seen(now_ms); }
    bool muted(const wire::Token& token, std::uint64_t now_ms) const;
    bool take_new(std::uint64_t now_ms);
    template <std::size_t N>
    bool fill(std::array<std::uint8_t, N>& out);
    RequestResult on_again(const wire::Request& request, std::uint64_t now_ms, bool may_answer);
    RequestResult on_removed_again(const wire::Request& request, std::uint64_t now_ms);
    std::optional<wire::Answer> answer(const wire::Request& request, const wire::ProbeId& probe, bool again,
                                       std::uint64_t until_ms, std::uint64_t now_ms);

    security::SecureRandomSource& random_;
    DiscoveryResponder& responder_;
    const IdentityKey identity_;
    const RequestLimits limits_;
    DiscoveryPeerPolicy* policy_{nullptr};
    struct AgainSeen {
        wire::Token own{};
        wire::Nonce nonce{};
        std::uint64_t until_ms{0};
    };
    std::array<AgainSeen, kAgainSeen> again_seen_{};
    wire::Name<wire::kRequestNameMaxBytes> name_{};
    std::array<IncomingRequest, kWaitingRequests> incoming_{};
    std::array<Tombstone, kTombstones> tombstones_{};
    std::optional<OutgoingRequest> outgoing_{};
    struct Muted { wire::Token token{}; std::uint64_t until_ms{0}; };
    std::array<Muted, kMutedTokens> muted_{};
    std::array<std::uint64_t, kNewRequestTimes> new_times_{};
    std::array<std::optional<PairingStart>, kPendingStarts> starts_{};  // the asker's (initiator)
    std::optional<PairingStart> target_start_{};                        // the target's (responder)
    std::uint32_t next_id_{1};
    std::uint64_t latest_ms_{0};
};

}  // namespace opentrail::companion::discovery
