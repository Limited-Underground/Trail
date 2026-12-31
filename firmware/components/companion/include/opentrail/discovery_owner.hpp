#pragma once
// D-271 discovery of people: who answers a probe, and the prober's search
// (DESIGN.md 4.2, 8.2, 8.4; SR-12, SR-19). RAM only; a restart forgets it all.
//
// No periodic beacons. A board sends probes only while its person searches:
// one probe ID per search, at most 3 probes for it, and at most 6 probes per
// 10 minutes per board whatever the screen does. A discoverable board answers
// a probe once, after a random delay slot (one of 24), with its public name
// and a fresh reply token. Probes 2 and 3 of a search carry a filter of the
// replies already heard; a board that is in it stays quiet, a board that is
// not (its reply collided) answers again with the same reply.
//
// Reply limits (DESIGN.md 4.2): first replies to different probes at least
// 15 s apart; at most 40 replies an hour, of which 10 are kept for answering
// again a probe that has not heard this board yet, so a prober that sends new
// probes all the time cannot use up the last 10. A determined attacker can
// still make a board slower to find (8.4); that is a nuisance, not access.
// Two readings of DESIGN.md 4.2 made here: probes 2 and 3 of a search share
// its probe ID (that is what lets a board find its own reply in the filter),
// and the 10 reserved replies serve repeats, the only probes a board can tell
// have not heard it.
//
// Accepted limits (DESIGN.md 8.4, "slower to find", never access): probes are
// not authenticated, so anyone who heard a probe can send more with the same
// ID (spending this board's 2 repeats for that search and part of the
// reserve) or with an all-ones filter (keeping boards that answered it
// quiet), and anyone can send replies to a search (filling the prober's list
// of 16). Nothing checks the probe's other fields because a listener copies
// them too.
//
// Time: callers pass a monotonic millisecond clock. If it ever steps back,
// the owners keep using the latest time they saw, so no window or limit
// restarts.
//
// The board keeps the last 32 replies it sent (probe ID, salt, token) for 5
// minutes, so a later request naming one of its tokens can be recognised
// (DESIGN.md 4.3 step 1). Turning Discoverable off forgets them.
//
// App task only; no radio here: the caller transmits the frames this returns.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "opentrail/discovery_tokens.hpp"
#include "opentrail/secure_random.hpp"

namespace opentrail::companion::discovery {

inline constexpr std::size_t kRecentReplies = 32;
inline constexpr std::size_t kMaxRepliesPerWindow = 40;
inline constexpr std::size_t kMaxHeard = 16;

struct ResponderLimits {
    std::uint64_t gap_ms{15000};           // between first replies to different probes
    std::uint64_t window_ms{3600000};      // the hourly budget's window
    unsigned per_window{40};               // all replies (at most kMaxRepliesPerWindow)
    unsigned reserve{10};                  // of those, only for answering a probe again
    unsigned repeats_per_probe{2};         // probes 2 and 3 of one search
    std::uint64_t recent_ms{300000};       // how long a sent token is remembered
    unsigned slots{24};                    // random delay slots (DESIGN.md 8.2)
};

struct RecentReply {
    wire::ProbeId probe{};
    wire::Salt salt{};
    wire::Token token{};
    std::uint64_t sent_ms{0};
    unsigned repeats{0};
};

class DiscoveryResponder {
public:
    struct Reply {
        wire::PersonReply frame{};
        std::uint8_t slot{0};  // 0..slots-1: wait slot x slot width before sending
        bool repeat{false};
    };

    DiscoveryResponder(security::SecureRandomSource& random, const IdentityKey& identity,
                       ResponderLimits limits = {})
        : random_(random), identity_(identity), limits_(limits) {}
    DiscoveryResponder(const DiscoveryResponder&) = delete;
    DiscoveryResponder& operator=(const DiscoveryResponder&) = delete;

    // On by default (D-271). Off: no reply at all, and the sent tokens are
    // forgotten so no request can name them.
    void set_discoverable(bool on);
    [[nodiscard]] bool discoverable() const { return discoverable_; }
    // The stored public name, fitted to 20 bytes at a character boundary.
    // False, and no name (so no reply), unless the whole input is a valid
    // discovery name (DESIGN.md 5.1: nothing invisible, no controls).
    bool set_name(const std::uint8_t* bytes, std::size_t size);
    void clear_name() { name_ = {}; }
    [[nodiscard]] bool has_name() const { return name_.size != 0; }

    // The reply to send for this probe, if any.
    [[nodiscard]] std::optional<Reply> on_probe(const wire::Probe& probe, std::uint64_t now_ms);
    // A token this board sent within the last recent_ms, or nullptr.
    [[nodiscard]] const RecentReply* recent(const wire::Token& token, std::uint64_t now_ms) const;
    [[nodiscard]] unsigned replies_in_window(std::uint64_t now_ms) const;
    // Restart or factory reset: forget every reply, token and budget entry.
    void reset();

private:
    struct Sent {
        std::uint64_t at{0};
        bool used{false}, first{false};
    };
    bool draw_slot(std::uint8_t& slot);
    void record(std::uint64_t now_ms, bool first);
    unsigned count(std::uint64_t now_ms, bool firsts_only) const;
    RecentReply* find_probe(const wire::ProbeId& probe, std::uint64_t now_ms);
    RecentReply& remember(std::uint64_t now_ms);
    bool live(const RecentReply& r, std::uint64_t now_ms) const;
    std::uint64_t observe(std::uint64_t now_ms);
    std::uint64_t seen(std::uint64_t now_ms) const { return now_ms > latest_ms_ ? now_ms : latest_ms_; }

    security::SecureRandomSource& random_;
    const IdentityKey identity_;
    const ResponderLimits limits_;
    bool discoverable_{true};
    wire::Name<wire::kReplyNameMaxBytes> name_{};
    std::array<RecentReply, kRecentReplies> recent_{};
    std::array<Sent, kMaxRepliesPerWindow> sent_{};
    std::size_t next_sent_{0};
    std::optional<std::uint64_t> last_first_ms_{};
    std::uint64_t latest_ms_{0};
};

struct ProberLimits {
    unsigned probes_per_search{3};
    std::uint64_t window_ms{600000};
    unsigned per_window{6};  // probes per board per window, whatever the screen does (SR-19)
};

class DiscoveryProber {
public:
    explicit DiscoveryProber(security::SecureRandomSource& random, ProberLimits limits = {})
        : random_(random), limits_(limits) {}
    DiscoveryProber(const DiscoveryProber&) = delete;
    DiscoveryProber& operator=(const DiscoveryProber&) = delete;

    // A new search with a fresh probe ID; forgets the previous search's list.
    // False without secure random bytes or for an ask v1 does not know.
    bool start(std::uint8_t ask);
    void stop() { searching_ = false; }
    // The phone is gone: stop, and forget the list (names, tokens, salts).
    void forget() {
        searching_ = false;
        heard_ = {};
        heard_count_ = 0;
        probe_ = {};
        sent_in_search_ = 0;
    }
    [[nodiscard]] bool searching() const { return searching_; }
    [[nodiscard]] const wire::ProbeId& probe_id() const { return probe_.id; }
    // This probe is this board's own newest one, sent back by a repeater or a
    // replay (I-557). Known also after the search ends or is forgotten.
    [[nodiscard]] bool own(const wire::ProbeId& id) const { return id != wire::ProbeId{} && id == own_; }
    // The next probe to transmit now (with the filter of what was heard), or
    // nothing when this search has sent its 3 or the board its 6 per window.
    // A returned probe counts as sent.
    [[nodiscard]] std::optional<wire::Probe> next_probe(std::uint64_t now_ms);
    // A reply to this search: true if it is a new entry for the list.
    bool on_reply(const wire::PersonReply& reply);
    [[nodiscard]] std::size_t heard_count() const { return heard_count_; }
    [[nodiscard]] const wire::PersonReply& heard(std::size_t index) const { return heard_[index]; }

private:
    security::SecureRandomSource& random_;
    const ProberLimits limits_;
    bool searching_{false};
    unsigned sent_in_search_{0};
    wire::Probe probe_{};
    wire::ProbeId own_{};
    std::array<wire::PersonReply, kMaxHeard> heard_{};
    std::size_t heard_count_{0};
    std::array<std::uint64_t, 16> probe_times_{};
    std::size_t probe_times_count_{0};
    std::uint64_t latest_ms_{0};
};

}  // namespace opentrail::companion::discovery
