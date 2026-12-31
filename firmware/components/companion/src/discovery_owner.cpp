#include "opentrail/discovery_owner.hpp"

#include <algorithm>

namespace opentrail::companion::discovery {
namespace {

template <std::size_t N>
bool fill(security::SecureRandomSource& random, std::array<std::uint8_t, N>& out) {
    if (random.state() != security::EntropyState::ready) return false;
    const auto result = random.fill(out.data(), out.size());
    return result.ok() && result.bytes_written == out.size();
}

bool within(std::uint64_t at, std::uint64_t now_ms, std::uint64_t window_ms) {
    return at <= now_ms && now_ms - at < window_ms;
}

}  // namespace

void DiscoveryResponder::set_discoverable(bool on) {
    discoverable_ = on;
    if (!on) recent_ = {};
}

bool DiscoveryResponder::set_name(const std::uint8_t* bytes, std::size_t size) {
    name_ = {};
    // The whole input must be valid, not only the part that fits.
    if (bytes == nullptr || !wire::valid_name(bytes, size, size)) return false;
    const auto fit = wire::fitted_name_size(bytes, size, wire::kReplyNameMaxBytes);
    if (!wire::valid_name(bytes, fit, wire::kReplyNameMaxBytes)) return false;
    name_.size = static_cast<std::uint8_t>(fit);
    std::copy(bytes, bytes + fit, name_.bytes.begin());
    return true;
}

bool DiscoveryResponder::live(const RecentReply& r, std::uint64_t now_ms) const {
    return r.sent_ms != 0 && within(r.sent_ms, seen(now_ms), limits_.recent_ms);
}

std::uint64_t DiscoveryResponder::observe(std::uint64_t now_ms) {
    latest_ms_ = seen(now_ms);
    return latest_ms_;
}

RecentReply* DiscoveryResponder::find_probe(const wire::ProbeId& probe, std::uint64_t now_ms) {
    for (auto& r : recent_) if (live(r, now_ms) && r.probe == probe) return &r;
    return nullptr;
}

const RecentReply* DiscoveryResponder::recent(const wire::Token& token, std::uint64_t now_ms) const {
    if (!discoverable_) return nullptr;
    for (const auto& r : recent_) if (live(r, now_ms) && r.token == token) return &r;
    return nullptr;
}

RecentReply& DiscoveryResponder::remember(std::uint64_t now_ms) {
    // An expired or empty entry first, otherwise the oldest.
    auto* slot = &recent_[0];
    for (auto& r : recent_) {
        if (!live(r, now_ms)) { slot = &r; break; }
        if (r.sent_ms < slot->sent_ms) slot = &r;
    }
    *slot = {};
    return *slot;
}

void DiscoveryResponder::record(std::uint64_t now_ms, bool first) {
    sent_[next_sent_] = {now_ms, true, first};
    next_sent_ = (next_sent_ + 1) % sent_.size();
}

unsigned DiscoveryResponder::count(std::uint64_t now_ms, bool firsts_only) const {
    now_ms = seen(now_ms);
    unsigned n = 0;
    for (const auto& s : sent_) {
        if (s.used && within(s.at, now_ms, limits_.window_ms) && (!firsts_only || s.first)) ++n;
    }
    return n;
}

unsigned DiscoveryResponder::replies_in_window(std::uint64_t now_ms) const { return count(now_ms, false); }

bool DiscoveryResponder::draw_slot(std::uint8_t& slot) {
    const unsigned slots = std::max(1U, std::min(limits_.slots, 256U));
    const unsigned limit = 256U - 256U % slots;  // unbiased
    for (int tries = 0; tries < 16; ++tries) {
        std::array<std::uint8_t, 1> byte{};
        if (!fill(random_, byte)) return false;
        if (byte[0] < limit) { slot = static_cast<std::uint8_t>(byte[0] % slots); return true; }
    }
    return false;
}

std::optional<DiscoveryResponder::Reply> DiscoveryResponder::on_probe(const wire::Probe& probe,
                                                                       std::uint64_t now_ms) {
    if (now_ms == 0) return std::nullopt;
    now_ms = observe(now_ms);
    if (!discoverable_ || name_.size == 0 || (probe.ask & wire::kAskPeople) == 0 || now_ms == 0) return std::nullopt;
    const unsigned cap = std::min<unsigned>(limits_.per_window, kMaxRepliesPerWindow);
    const unsigned total = count(now_ms, false);
    Reply reply{};
    if (auto* earlier = find_probe(probe.id, now_ms)) {
        // The same search again: quiet if it heard this board, otherwise the
        // same reply once more (no new salt, nothing new to link). The limits
        // come first: the heard-filter hash runs only for a repeat still allowed.
        if (earlier->repeats >= limits_.repeats_per_probe || total >= cap ||
            heard(probe.heard, earlier->probe, earlier->token) || !draw_slot(reply.slot)) return std::nullopt;
        ++earlier->repeats;
        record(now_ms, false);
        reply.frame = {earlier->probe, earlier->salt, earlier->token, 0, name_};
        reply.repeat = true;
        return reply;
    }
    const unsigned general = cap > limits_.reserve ? cap - limits_.reserve : 0;
    if (count(now_ms, true) >= general || total >= cap) return std::nullopt;
    if (last_first_ms_ && now_ms - *last_first_ms_ < limits_.gap_ms) return std::nullopt;
    wire::Salt salt{};
    if (!fill(random_, salt) || !draw_slot(reply.slot)) return std::nullopt;
    auto& entry = remember(now_ms);
    entry.probe = probe.id;
    entry.salt = salt;
    entry.token = reply_token(identity_, probe.id, salt);
    entry.sent_ms = now_ms;
    last_first_ms_ = now_ms;
    record(now_ms, true);
    reply.frame = {entry.probe, entry.salt, entry.token, 0, name_};
    return reply;
}

void DiscoveryResponder::reset() {
    recent_ = {};
    sent_ = {};
    next_sent_ = 0;
    last_first_ms_.reset();
    // latest_ms_ stays: a reset does not move the clock back.
}

bool DiscoveryProber::start(std::uint8_t ask) {
    searching_ = false;
    if (ask == 0 || (ask & ~wire::kAskKnown) != 0) return false;
    wire::ProbeId id{};
    if (!fill(random_, id) || id == wire::ProbeId{}) return false;
    probe_ = {};
    probe_.id = own_ = id;
    probe_.ask = ask;
    heard_count_ = 0;
    sent_in_search_ = 0;
    searching_ = true;
    return true;
}

std::optional<wire::Probe> DiscoveryProber::next_probe(std::uint64_t now_ms) {
    if (now_ms > latest_ms_) latest_ms_ = now_ms;
    now_ms = latest_ms_;
    if (!searching_ || sent_in_search_ >= limits_.probes_per_search) return std::nullopt;
    const auto cap = std::min<std::size_t>(limits_.per_window, probe_times_.size());
    std::size_t recent = 0;
    for (std::size_t i = 0; i < probe_times_count_; ++i) {
        if (within(probe_times_[i], now_ms, limits_.window_ms)) ++recent;
    }
    if (recent >= cap) return std::nullopt;
    // Keep the newest times only.
    if (probe_times_count_ == probe_times_.size()) {
        std::rotate(probe_times_.begin(), probe_times_.begin() + 1, probe_times_.end());
        --probe_times_count_;
    }
    probe_times_[probe_times_count_++] = now_ms;
    ++sent_in_search_;
    return probe_;
}

bool DiscoveryProber::on_reply(const wire::PersonReply& reply) {
    if (!searching_ || reply.probe != probe_.id || heard_count_ == heard_.size()) return false;
    for (std::size_t i = 0; i < heard_count_; ++i) if (heard_[i].token == reply.token) return false;
    heard_[heard_count_++] = reply;
    mark_heard(probe_.heard, reply.probe, reply.token);
    return true;
}

}  // namespace opentrail::companion::discovery
