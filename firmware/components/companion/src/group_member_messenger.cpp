#include "opentrail/group_member_messenger.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

#include <sodium/utils.h>

namespace opentrail::companion {
namespace {

namespace roster = identity::roster;
namespace wire = group_member_wire;
namespace loc = location::v1;
using Pairs = persistence::GroupQrPairKeys;

std::uint64_t bit_of(std::size_t pair) { return std::uint64_t{1} << pair; }

std::uint64_t alias(const roster::PublicKey& key) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i) value = (value << 8) | key[i];
    return value;
}

std::uint64_t get_be(const std::uint8_t* in, std::size_t size) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < size; ++i) value = (value << 8U) | in[i];
    return value;
}

void put_be(std::uint8_t* out, std::size_t size, std::uint64_t value) {
    for (std::size_t i = size; i > 0; --i) {
        out[i - 1] = static_cast<std::uint8_t>(value);
        value >>= 8U;
    }
}

unsigned bits(std::uint64_t value) {
    unsigned n = 0;
    for (; value != 0; value &= value - 1) ++n;
    return n;
}

delivery::GroupDigestPrefix prefix_of(const roster::Digest& digest) {
    delivery::GroupDigestPrefix out{};
    std::copy_n(digest.begin(), out.size(), out.begin());
    return out;
}

bool listed(const GroupMemberView& view, const roster::PublicKey& key) {
    return std::any_of(view.members.begin(), view.members.begin() + view.member_count,
                       [&](const roster::PublicKey& member) { return member == key; });
}

}  // namespace

GroupMemberMessenger::GroupMemberMessenger(GroupMessengerPort& port, radio::RadioTransport& radio)
    : port_(port), radio_(radio) {}

// ---- Pair table ----

void GroupMemberMessenger::forget_pair(std::size_t index) {
    auto& pair = pairs_[index];
    if (!pair.used) return;
    // The pair ended or was replaced: its link and work end too.
    for (std::size_t i = 0; i < live_.size(); ++i)
        if (live_[i] && live_[i]->pair == index) drop_live(i);
    // D-377 part 2: a member whose QR pair ended (removed, or the pair
    // replaced) stops counting: its waiting texts are not delivered. I-518: an
    // introduced pair also goes away for a while each time either board
    // restarts and they rekey; settle_sent() decides about its texts.
    if (!pair.introduced)
        for (std::size_t i = 0; i < sent_.size(); ++i)
            if (sent_[i].used) drop_text(i, bit_of(index), GroupMessengerPort::TextDrop::pair_ended);
    if (timed_pair_ == index) timed_pair_.reset();
    pair = {};
}

void GroupMemberMessenger::refresh(std::uint64_t now_ms) {
    if (refresh_at_ != 0 && now_ms < refresh_at_) return;
    refresh_at_ = now_ms + kRefreshMs;
    // I-518: the board identity cannot be read while a pairing holds it (up to
    // minutes). Once known it stays known: the pairs and their waiting texts
    // did not end.
    roster::PublicKey local{};
    const bool readable = port_.local(local);
    if (readable) {
        if (views_blind_) views_at_ = 0;  // views read without it are empty
        views_blind_ = false;
        local_ = local;
        have_local_ = true;
    }
    local_readable_ = readable;
    pairs_readable_ = have_local_ && port_.pairs_readable();
    // Roster views are read again every kViewMs, or at once after a roster
    // arrives (invalidate()).
    if (views_at_ == 0 || now_ms >= views_at_) {
        for (auto& cached : views_) cached = {};
        owned_ = {};
        views_at_ = now_ms + kViewMs;
    }
    // D-377 part 2: the texts kept before a restart come back once.
    if (!sent_restored_) restore_sent(now_ms);
    expire_sent(now_ms);
    follow_leave();
    // Whether this board administers each group: once per group, not per pair,
    // and (I-418) kept with the views between their readings.
    auto& owned = owned_;
    for (std::size_t g = 0; pairs_readable_ && g < Pairs::kGroups; ++g) {
        for (std::size_t p = 0; p < Pairs::kPeers; ++p) {
            const auto index = g * Pairs::kPeers + p;
            auto& pair = pairs_[index];
            std::uint64_t group = 0;
            Pairs::Entry entry{};
            const bool kept = port_.pair_at(g, p, group, entry) && entry.peer != local_;
            const bool same = kept && pair.used && pair.group == group && pair.peer == entry.peer &&
                              pair.transaction == entry.transaction;
            if (!same) forget_pair(index);
            // Without the identity its admin cannot be told: taken later.
            if (kept && !same && local_readable_) {
                pair.used = true;
                pair.group = group;
                pair.peer = entry.peer;
                pair.transaction = entry.transaction;
                // The silent-member clock (I-212) starts when the pair is seen.
                pair.heard_at = now_ms;
                pair.from_before = !started_ms_;
            }
            if (kept && local_readable_) {
                auto slot = std::find_if(owned.begin(), owned.end(),
                                         [&](const auto& o) { return o.first == group; });
                if (slot == owned.end()) {
                    slot = std::find_if(owned.begin(), owned.end(), [](const auto& o) { return o.first == 0; });
                    if (slot != owned.end()) *slot = {group, port_.owns_group(group)};
                }
                pair.local_is_admin = slot != owned.end() ? slot->second : port_.owns_group(group);
                pair.admin = pair.local_is_admin ? local_ : pair.peer;
            }
            sodium_memzero(&entry, sizeof entry);
        }
    }
    // I-159: committed introduced pairs (names, keys and transcript only;
    // their lanes are read when the link opens).
    for (std::size_t i = 0; i < kIntroducedPairs; ++i) {
        const auto index = kQrPairs + i;
        auto& pair = pairs_[index];
        GroupIntroducedPairs::Link link{};
        const bool kept = have_local_ && port_.introduced_at(i, false, link) && link.peer != local_;
        const bool same = kept && pair.used && pair.group == link.group && pair.peer == link.peer &&
                          pair.transaction == link.transaction;
        if (!same) forget_pair(index);
        if (kept && !same) {
            pair.used = true;
            pair.introduced = true;
            pair.group = link.group;
            pair.peer = link.peer;
            pair.admin = link.admin;
            pair.transaction = link.transaction;
            pair.local_is_admin = false;
            pair.heard_at = now_ms;
            pair.from_before = !started_ms_;
        }
        sodium_memzero(&link, sizeof link);
    }
    if (!started_ms_ && pairs_readable_ && local_readable_) started_ms_ = now_ms;
    settle_sent();
#if OPENTRAIL_SERVER_DIRECT
    if (pairs_readable_ && local_readable_) sync_direct(now_ms);
#endif
}

#if OPENTRAIL_SERVER_DIRECT
// ---- Direct messages with a server (SERVER_DIRECT_MESSAGES_V1.md) ----

// Asked again for every frame in and out: the pair's keys being there is never
// enough, the roster this board holds now has to list both.
ServerDirect::Place GroupMemberMessenger::direct_place(std::size_t pair) {
    ServerDirect::Place place{};
    if (pair >= kQrPairs || !pairs_[pair].used || pairs_[pair].introduced) return place;
    const auto& state = pairs_[pair];
    place.used = true;
    place.administrator = state.local_is_admin;
    place.chat.group = state.group;
    std::copy(state.peer.begin(), state.peer.end(), place.chat.peer.begin());
    std::copy_n(state.transaction.begin(), place.chat.join.size(), place.chat.join.begin());
    place.heard_at = state.heard ? state.heard_at : 0;
    // Tapping Leave ends it here, before the administrator knows.
    if (!state.local_is_admin && leave_.group == state.group && leave_.state != LeaveState::none) {
        place.standing = ServerDirect::Standing::removed;
        return place;
    }
    GroupMemberView view{};
    if (!cached_view(state.group, view)) return place;
    // "Not mine" is also the answer when that record could not be read. The
    // roster naming this board says it is: change nothing until both agree.
    if (!state.local_is_admin && view.admin == local_) return place;
    if (view.ended) place.standing = ServerDirect::Standing::ended;
    else if (!listed(view, local_) || !listed(view, state.peer) ||
             view.admin != (state.local_is_admin ? local_ : state.peer))
        place.standing = ServerDirect::Standing::removed;
    else place.standing = ServerDirect::Standing::present;
    return place;
}

void GroupMemberMessenger::sync_direct(std::uint64_t now_ms) {
    if (!direct_) {
        GroupMessengerPort::DirectParts parts{};
        if (!port_.direct_parts(parts) || !parts.inbox || !parts.outbox || !parts.state) return;
        direct_.emplace(*parts.inbox, *parts.outbox, *parts.state, parts.gateway,
                        [](void* port, std::uint8_t* out, std::size_t size) {
                            return static_cast<GroupMessengerPort*>(port)->direct_random(out, size);
                        },
                        &port_);
    }
    ServerDirect::Places places{};
    for (std::size_t i = 0; i < places.size(); ++i) places[i] = direct_place(i);
    direct_->sync(places, now_ms);
}

ServerDirect* GroupMemberMessenger::direct(std::uint64_t now_ms) {
    now_ms_ = now_ms;
    refresh(now_ms);
    return direct_ && direct_->ready() ? &*direct_ : nullptr;
}

std::optional<ServerDirect::Chat> GroupMemberMessenger::direct_with(std::uint64_t group,
                                                                    const roster::PublicKey* member) {
    refresh(now_ms_);
    for (std::size_t i = 0; i < kQrPairs; ++i) {
        const auto place = direct_place(i);
        if (place.used && place.chat.group == group && place.administrator == (member != nullptr) &&
            (member == nullptr || pairs_[i].peer == *member))
            return place.chat;
    }
    return std::nullopt;
}

std::optional<ServerDirect::Chat> GroupMemberMessenger::direct_member_at(std::size_t index) {
    const auto place = direct_place(index);
    if (!place.used || !place.administrator || place.standing != ServerDirect::Standing::present) return std::nullopt;
    return place.chat;
}

std::optional<bool> GroupMemberMessenger::forget_direct(std::uint64_t group) {
    if (!direct_) return std::nullopt;
    return direct_->forget(group);
}

// A roster or group text on another pair that could go now.
bool GroupMemberMessenger::group_work_due(std::uint64_t now_ms) {
    for (std::size_t i = 0; i < pairs_.size(); ++i) {
        const auto& state = pairs_[i];
        if (!state.used || state.flight != Flight::none || (state.retry_at != 0 && now_ms < state.retry_at)) continue;
        GroupMemberView view{};
        const bool held = cached_view(state.group, view);
        if (roster_due(state, view, held, now_ms) || text_due(i) != nullptr) return true;
    }
    return false;
}

bool GroupMemberMessenger::pump_direct(std::size_t pair, std::uint64_t now_ms) {
    if (!direct_ || pair >= kQrPairs) return false;
    const auto place = direct_place(pair);
    const auto out = direct_->next(pair, place, now_ms);
    if (!out || (out->extra && group_work_due(now_ms))) return false;
    auto* live = live_for(pair, now_ms, true);
    if (!live || live->channel->busy()) return true;  // its turn, once the link is free
    const auto id = next_id_++;
    if (next_id_ == 0) next_id_ = 1;
    if (!live->channel->send(id, {out->plain.data(), out->size}, now_ms)) return true;
    direct_->started(pair);
    pairs_[pair].flight = Flight::direct;
    pairs_[pair].flight_id = id;
    return true;
}
#endif

bool GroupMemberMessenger::cached_view(std::uint64_t group, GroupMemberView& out) {
    if (group == 0) return false;
    for (const auto& cached : views_)
        if (cached.group == group) {
            out = cached.view;
            return cached.held;
        }
    auto slot = std::find_if(views_.begin(), views_.end(), [](const ViewCache& c) { return c.group == 0; });
    GroupMemberView view{};
    const bool held = port_.view(group, view) && view.version != 0 && view.member_count != 0 &&
                      view.member_count <= roster::kMaximumMembers;
    if (slot != views_.end()) *slot = {group, held, view};
    if (!held && !local_readable_) views_blind_ = true;
    out = view;
    return held;
}

bool GroupMemberMessenger::group_name(std::uint64_t group, const GroupMemberView& view, roster::GroupName& out) {
    out = {};
    out.group_id = group;
    return port_.fingerprint(view.admin, out.admin) && out.admin != roster::Fingerprint{};
}

// ---- Live links ----

void GroupMemberMessenger::drop_live(std::size_t index) {
    if (index >= live_.size() || !live_[index]) return;
    const auto pair = live_[index]->pair;
    live_[index].reset();
    if (pair < pairs_.size() && pairs_[pair].flight != Flight::none) finish(pair, false);
}

GroupMemberMessenger::Live* GroupMemberMessenger::live_for(std::size_t pair, std::uint64_t now_ms, bool evict) {
    auto& state = pairs_[pair];
    if (!state.used || !have_local_) return nullptr;
    for (std::size_t i = 0; i < live_.size(); ++i) {
        if (!live_[i] || live_[i]->pair != pair) continue;
        if (live_[i]->channel && live_[i]->channel->usable()) {
            live_[i]->used_at = now_ms;
            return &*live_[i];
        }
        drop_live(i);
    }
    if (state.retry_at != 0 && now_ms < state.retry_at) return nullptr;

    auto free = std::find_if(live_.begin(), live_.end(), [](const std::optional<Live>& l) { return !l; });
    if (free == live_.end() && evict) {
        // Close the least recently used idle link; its lanes stay kept.
        std::optional<std::size_t> oldest;
        for (std::size_t i = 0; i < live_.size(); ++i) {
            const auto& l = live_[i];
            if (!l || pairs_[l->pair].flight != Flight::none || (l->channel && l->channel->busy())) continue;
            if (!oldest || l->used_at < live_[*oldest]->used_at) oldest = i;
        }
        if (oldest) {
            drop_live(*oldest);
            free = live_.begin() + static_cast<std::ptrdiff_t>(*oldest);
        }
    }
    if (free == live_.end()) return nullptr;

    auto& live = free->emplace(*this, pair);
    live.used_at = now_ms;
    const bool opened = state.introduced ? open_introduced(live, state, pair) : open_qr(live, state, pair);
    if (!opened) {
        ++counters_.storage_errors;
        free->reset();
        state.retry_at = now_ms + kRetryMs;
        return nullptr;
    }
    ++counters_.links_opened;
    return &live;
}

GroupPairChannel::Keys GroupMemberMessenger::link_keys(const Pairs::Entry& entry, std::uint64_t group,
                                                       bool local_is_admin) const {
    GroupPairChannel::Keys keys{};
    keys.local = local_;
    keys.peer = entry.peer;
    keys.group = group;
    keys.epoch = entry.epoch;
    keys.transaction = entry.transaction;
    keys.transmit = entry.transmit;
    keys.receive = entry.receive;
    keys.local_is_admin = local_is_admin;
    return keys;
}

GroupPairChannel::Keys GroupMemberMessenger::link_keys(const GroupIntroducedPairs::Link& link) const {
    GroupPairChannel::Keys keys{};
    keys.local = local_;
    keys.peer = link.peer;
    keys.group = link.group;
    keys.epoch = link.epoch;
    keys.transaction = link.transaction;
    keys.transmit = link.transmit;
    keys.receive = link.receive;
    keys.local_is_admin = link.local_is_initiator;  // direction 0 from the initiator
    keys.introduced = true;
    return keys;
}

bool GroupMemberMessenger::frame_is_from(std::size_t pair, protocol::v1::View frame) {
    const auto& state = pairs_[pair];
    if (static_cast<protocol::v1::Type>(frame.data[3]) != protocol::v1::Type::data) return false;
    GroupPairChannel::Keys keys{};
    bool kept = false;
    if (state.introduced) {
        GroupIntroducedPairs::Link link{};
        kept = port_.introduced_at(pair - kQrPairs, false, link) && link.group == state.group &&
               link.peer == state.peer && link.transaction == state.transaction;
        if (kept) keys = link_keys(link);
        sodium_memzero(&link, sizeof link);
    } else {
        std::uint64_t group = 0;
        Pairs::Entry entry{};
        kept = port_.pair_at(pair / Pairs::kPeers, pair % Pairs::kPeers, group, entry) && group == state.group &&
               entry.peer == state.peer && entry.transaction == state.transaction;
        if (kept) keys = link_keys(entry, group, state.local_is_admin);
        sodium_memzero(&entry, sizeof entry);
    }
    const bool mine = kept && GroupPairChannel::authentic(keys, frame);
    sodium_memzero(&keys, sizeof keys);
    return mine;
}

bool GroupMemberMessenger::open_qr(Live& live, Pair& state, std::size_t pair) {
    const auto group_slot = pair / Pairs::kPeers, peer_slot = pair % Pairs::kPeers;
    std::uint64_t group = 0;
    Pairs::Entry entry{};
    if (!port_.pair_at(group_slot, peer_slot, group, entry) || group != state.group || entry.peer != state.peer ||
        entry.transaction != state.transaction) {
        sodium_memzero(&entry, sizeof entry);
        invalidate();
        return false;
    }
    persistence::GroupQrPairLanes::Binding binding{};
    binding.local = local_;
    binding.peer = state.peer;
    binding.group = state.group;
    binding.transaction = state.transaction;
    binding.group_slot = static_cast<std::uint8_t>(group_slot);
    binding.peer_slot = static_cast<std::uint8_t>(peer_slot);
    binding.lanes_started = entry.lanes_started;
    auto& lanes = live.lanes.emplace(port_.lane_storage(), binding);
    auto at = port_.clock_us();
    bool opened = lanes.open();
    frame_times_.lanes += port_.clock_us() - at;
    if (opened) {
        using Lane = persistence::GroupPairLane;
        auto keys = link_keys(entry, group, state.local_is_admin);
        GroupPairChannel::Lanes channel_lanes{lanes.lane(Lane::data_tx), lanes.lane(Lane::ack_tx),
                                              lanes.lane(Lane::data_rx), lanes.lane(Lane::ack_rx),
                                              lanes.blank(Lane::data_rx), lanes.blank(Lane::ack_rx)};
        // A receive history starts only with a new pair's keys, before their
        // data lane takes its first frame (repeating it keeps what is there).
        at = port_.clock_us();
        if (lanes.blank(Lane::data_rx)) opened = provision_history(state);
        frame_times_.history += port_.clock_us() - at;
        live.channel.emplace(keys, channel_lanes, radio_, &GroupMemberMessenger::admit, &live);
        sodium_memzero(&keys, sizeof keys);
        opened = opened && live.channel->open(clock(), &frame_times_.opening);
        // F12: all four lanes now have committed records. The key record says
        // so before any frame goes out, so losing the lanes later is refused.
        if (opened && !entry.lanes_started)
            opened = port_.mark_lanes_started(group_slot, peer_slot, state.transaction);
    }
    sodium_memzero(&entry, sizeof entry);
    return opened;
}

bool GroupMemberMessenger::open_introduced(Live& live, Pair& state, std::size_t pair) {
    const auto index = pair - kQrPairs;
    GroupIntroducedPairs::Link link{};
    auto at = port_.clock_us();
    const bool lent = port_.introduced_at(index, true, link);
    frame_times_.lanes += port_.clock_us() - at;
    if (!lent || link.group != state.group || link.peer != state.peer ||
        link.transaction != state.transaction) {
        sodium_memzero(&link, sizeof link);
        invalidate();
        return false;
    }
    auto keys = link_keys(link);
    // A receive history starts with this member's first pair (repeating it
    // keeps what is there, so a rekey keeps the history).
    at = port_.clock_us();
    bool opened = !link.lanes.data_rx_blank || provision_history(state);
    frame_times_.history += port_.clock_us() - at;
    live.channel.emplace(keys, link.lanes, radio_, &GroupMemberMessenger::admit, &live);
    sodium_memzero(&keys, sizeof keys);
    sodium_memzero(&link, sizeof link);
    opened = opened && live.channel->open(clock(), &frame_times_.opening);
    if (opened) port_.introduced_opened(index, state.transaction);
    return opened;
}

bool GroupMemberMessenger::provision_history(const Pair& state) {
    roster::GroupName name{};
    roster::Fingerprint local{}, peer{};
    name.group_id = state.group;
    if (!port_.fingerprint(state.admin, name.admin) || !port_.fingerprint(local_, local) ||
        !port_.fingerprint(state.peer, peer))
        return false;
    delivery::GroupReceiveState history(port_.receive_storage(), name, local, peer);
    return history.initialize() == delivery::GroupReceiveStateError::none;
}

// ---- Receiving ----

bool GroupMemberMessenger::admit(void* context, protocol::v1::View plain) {
    auto* live = static_cast<Live*>(context);
    if (!live) return false;
    auto& owner = live->owner;
    const auto at = owner.port_.clock_us();
    const bool taken = owner.admit_plain(live->pair, plain);
    owner.frame_times_.admit += owner.port_.clock_us() - at;
    return taken;
}

bool GroupMemberMessenger::admit_plain(std::size_t pair, protocol::v1::View plain) {
    auto& state = pairs_[pair];
    if (!state.used || !plain.data || plain.size < 2) return false;
    // #485 review: an authentic frame from this member, even one refused
    // below (a text into an ended group), shows it is in range again: a
    // roster it has not taken goes at once.
    state.roster_retry_at = 0;
    const auto kind = plain.data[0];
    if (kind == wire::kLeave) {
        // D-337 (I-425): only the admin board takes a leave, only from its QR
        // pair with that member, for this pair's group, signed by that member.
        if (!state.local_is_admin || state.introduced || plain.size != wire::kLeavePlaintext ||
            get_be(plain.data + 1, 8) != state.group || !have_local_)
            return false;
        const auto version = static_cast<std::uint32_t>(get_be(plain.data + 9, 4));
        std::array<std::uint8_t, wire::kLeaveBodyBytes> body{};
        roster::Signature signature{};
        std::copy_n(plain.data + 13, signature.size(), signature.begin());
        if (!leave_body(state.group, local_, state.peer, version, body) ||
            !port_.verify_leave(state.peer, body.data(), body.size(), signature)) {
            ++counters_.refused;
            return false;
        }
        // #549 review: a leave counts only for the member's current membership:
        // signed at a roster version from the one that (re)added it up to the
        // one this board holds. A leave signed before a removal and a rejoin is
        // refused (no ACK). One from a member no longer listed is taken (ACK)
        // and changes nothing.
        GroupMemberView view{};
        if (!cached_view(state.group, view) || version > view.version) {
            ++counters_.refused;
            return false;
        }
        bool listed_now = false;
        for (std::size_t i = 0; i < view.member_count && i < view.members.size(); ++i) {
            if (view.members[i] != state.peer) continue;
            listed_now = true;
            if (version < view.added_in[i]) {
                ++counters_.refused;
                return false;
            }
        }
        // Bench 2026-12-21: the ACK says the leave is taken, so the member is
        // off the roster before it goes. A removal that fails gets no ACK
        // and the member's board sends the leave again.
        if (listed_now) {
            if (!port_.remove_member(state.group, state.peer)) {
                ++counters_.storage_errors;
                return false;
            }
            ++counters_.leaves_taken;
            invalidate();
        }
        return true;
    }
    if (kind == wire::kText) {
        GroupMemberView view{};
        delivery::DecodedGroupFrame frame{};
        if (!cached_view(state.group, view) || view.ended ||
            delivery::decode_group_frame(delivery::GroupContent::text, plain.data + 1, plain.size - 1, frame) !=
                delivery::GroupFrameError::none ||
            !listed(view, state.peer) || !listed(view, local_)) {
            ++counters_.refused;
            return false;
        }
        // A newer roster, or another roster of the same version: not shown
        // and not acknowledged until this board holds the same roster.
        if (frame.header.roster_version > view.version ||
            (frame.header.roster_version == view.version && frame.header.digest_prefix != prefix_of(view.digest))) {
            ++counters_.refused;
            return false;
        }
        return take_text(pair, plain);
    }
    if (kind == wire::kPosition) {
        // I-212: a position (or "stopped") from a member of this board's
        // roster. A frame naming a newer roster, or another roster of the same
        // version, waits until this board holds it (no ACK). A "stopped" is
        // taken even when the rule is now off: it only clears.
        GroupMemberView view{};
        loc::Frame frame{};
        if (!cached_view(state.group, view) || !listed(view, state.peer) || !listed(view, local_) ||
            !loc::decode_frame(plain.data + 1, plain.size - 1, frame) || frame.scope.kind != loc::ScopeKind::group ||
            frame.scope.id != state.group || frame.scope.roster_version > view.version ||
            (frame.scope.roster_version == view.version && frame.scope.roster_digest != view.digest) ||
            (frame.event == loc::Event::position && (view.rule == roster::LocationRule::off || view.ended))) {
            ++counters_.refused;
            return false;
        }
        return true;
    }
    if (kind == wire::kRosterPiece) {
        // Only a member board takes rosters, and only from its pair with the
        // admin (a member's only QR pair), never from another member.
        if (state.local_is_admin || state.introduced || plain.size <= wire::kRosterHeader) return false;
        const auto version = static_cast<std::uint32_t>(get_be(plain.data + 1, 4));
        const auto total = static_cast<std::size_t>(get_be(plain.data + 5, 2));
        const auto offset = static_cast<std::size_t>(get_be(plain.data + 7, 2));
        const auto size = plain.size - wire::kRosterHeader;
        if (version == 0 || total == 0 || total > roster::kMaximumRosterBytes || offset >= total ||
            size != std::min(wire::kRosterPieceBytes, total - offset))
            return false;
        if (offset == 0) return true;  // a new transfer starts over
        const auto* assembly = assembly_for(state.group);
        return assembly && assembly->group == state.group && assembly->version == version &&
               assembly->total == total && assembly->received == offset;
    }
#if OPENTRAIL_SERVER_DIRECT
    // Only on the QR pair between a member and the administrator, never on one
    // between two members (direct_place). Stored before its confirmation.
    if (direct_ &&
        (kind == delivery::server_direct::kNotice || kind == delivery::server_direct::kAnswer ||
         kind == delivery::server_direct::kText))
        return direct_->admit(pair, direct_place(pair), plain.data, plain.size, now_ms_);
#endif
    if (kind == wire::kWant || kind == wire::kGone) {
        // D-377 part 3: this member asks for one of this board's texts in the
        // pair's group, or answers that it no longer keeps one asked for.
        return plain.size == wire::kGapPlaintext && get_be(plain.data + 1, 4) != 0;
    }
    return false;
}

GroupMemberMessenger::Assembly* GroupMemberMessenger::assembly_for(std::uint64_t group) {
    for (auto& a : assemblies_)
        if (a.group == group) return &a;
    for (auto& a : assemblies_)
        if (a.group == 0) return &a;
    return nullptr;
}

void GroupMemberMessenger::delivered(std::size_t pair, protocol::v1::View plain) {
    const auto state = pairs_[pair];
    if (!state.used || !plain.data || plain.size < 2) return;
    ++counters_.received;
    // D-377 (I-465): a text was taken (numbered and kept) at admission,
    // before its ACK.
    if (plain.data[0] == wire::kText) return;
    if ((plain.data[0] == wire::kWant || plain.data[0] == wire::kGone) && plain.size == wire::kGapPlaintext) {
        const auto number = static_cast<std::uint32_t>(get_be(plain.data + 1, 4));
        if (plain.data[0] == wire::kWant) {
            take_want(pair, number);
            return;
        }
        ++counters_.gone_received;
        for (auto& ask : pairs_[pair].asks)
            if (ask.number == number) ask.gone = true;
        return;
    }
    if (plain.data[0] == wire::kPosition) {
        loc::Frame frame{};
        if (!loc::decode_frame(plain.data + 1, plain.size - 1, frame)) return;
        auto& held = pairs_[pair];
        if (frame.event == loc::Event::stop) {
            held.pin = false;
            held.pin_position = {};
            held.pin_stopped = true;
            held.pin_at = now_ms_;
            return;
        }
        held.pin = true;
        held.pin_stopped = false;
        held.pin_roster = frame.scope.roster_version;
        held.pin_position = frame.position;
        held.pin_age_ms = frame.fix_age_ms;
        held.pin_at = now_ms_;
        ++counters_.positions_received;
        return;
    }
    // D-337: a leave was taken at admission (the member removed before the
    // ACK); roster N+1 then goes to every pair, the leaving member's too.
    if (plain.data[0] == wire::kLeave) return;
    if (plain.data[0] == wire::kRosterPiece && !state.local_is_admin && !state.introduced) {
        auto* assembly = assembly_for(state.group);
        if (!assembly) return;
        const auto version = static_cast<std::uint32_t>(get_be(plain.data + 1, 4));
        const auto total = static_cast<std::uint16_t>(get_be(plain.data + 5, 2));
        const auto offset = static_cast<std::uint16_t>(get_be(plain.data + 7, 2));
        const auto size = plain.size - wire::kRosterHeader;
        if (offset == 0) {
            *assembly = {};
            assembly->group = state.group;
            assembly->version = version;
            assembly->total = total;
        }
        if (assembly->group != state.group || assembly->received != offset || offset + size > assembly->total) return;
        std::copy_n(plain.data + wire::kRosterHeader, size, assembly->bytes.begin() + offset);
        assembly->received = static_cast<std::uint16_t>(assembly->received + size);
        if (assembly->received != assembly->total) return;
        const bool kept = port_.offer_roster(state.group, state.peer, assembly->bytes.data(), assembly->total);
        sodium_memzero(assembly, sizeof *assembly);
        if (kept) {
            ++counters_.rosters_received;
            invalidate();
        }
    }
}

delivery::GroupKeptInbox* GroupMemberMessenger::kept_inbox() {
    auto* storage = port_.inbox_storage();
    if (!storage) return nullptr;
    if (!kept_) {
        kept_.emplace(*storage);
        if (kept_->load() != delivery::GroupKeptInboxError::none) {
            kept_.reset();
            return nullptr;
        }
    }
    return kept_->loaded() ? &*kept_ : nullptr;
}

bool GroupMemberMessenger::take_text(std::size_t pair, protocol::v1::View plain) {
    const auto& state = pairs_[pair];
    // With kept storage, a text this board cannot keep is refused before its
    // number counts as received: no ACK, and its sender tries again.
    const bool keeping = port_.inbox_storage() != nullptr;
    auto* kept = kept_inbox();
    if (keeping && !kept) {
        ++counters_.storage_errors;
        return false;
    }
    if (kept && !kept->has_room()) {
        ++counters_.inbox_full;
        ++counters_.refused;
        return false;
    }
    GroupMemberView view{};
    roster::GroupName name{};
    roster::Fingerprint local{}, sender{};
    if (!cached_view(state.group, view) || !group_name(state.group, view, name) ||
        !port_.fingerprint(local_, local) || !port_.fingerprint(state.peer, sender)) {
        ++counters_.storage_errors;
        return false;
    }
    const delivery::GroupView group_view{view.version, prefix_of(view.digest),
                                         view.rule != roster::LocationRule::off};
    const delivery::SenderStanding standing{listed(view, state.peer), true};
    delivery::GroupReceiveState history(port_.receive_storage(), name, local, sender);
    const auto result =
        history.receive(standing, group_view, delivery::GroupContent::text, plain.data + 1, plain.size - 1);
    if (result.error != delivery::GroupReceiveStateError::none || !result.disposition) {
        ++counters_.storage_errors;
        return false;
    }
    const auto outcome = result.disposition->outcome;
    // D-377 part 3: the window changed; its missing numbers are read again
    // before the next ask.
    if (result.disposition->skipped || result.disposition->missing_before > 0 ||
        std::any_of(state.asks.begin(), state.asks.end(), [](const Pair::Ask& a) { return a.number != 0; }))
        pairs_[pair].gaps_dirty = true;
    // D-481: the texts an urgent one passed follow it by themselves; they are
    // asked for only once a regular text shows some are lost, or after a while.
    if (result.disposition->missing_before > 0) pairs_[pair].asks_wait_until = 0;
    else if (result.disposition->skipped) pairs_[pair].asks_wait_until = now_ms_ + kPassedTextsMs;
    // Already shown, too old or not for this roster: acknowledged, not shown.
    if (outcome != delivery::GroupReceive::shown && outcome != delivery::GroupReceive::conflict) return true;
    delivery::DecodedGroupFrame frame{};
    if (delivery::decode_group_frame(delivery::GroupContent::text, plain.data + 1, plain.size - 1, frame) !=
        delivery::GroupFrameError::none)
        return true;
    if (!kept) {
        push_inbound(state.group, state.peer, frame.header.message_number,
                     outcome == delivery::GroupReceive::conflict, result.disposition->missing_before, frame.body,
                     frame.body_size);
        return true;
    }
    delivery::GroupKeptInbox::Entry entry{};
    entry.group = state.group;
    std::copy_n(state.peer.begin(), entry.sender.size(), entry.sender.begin());
    entry.number = frame.header.message_number;
    entry.conflict = outcome == delivery::GroupReceive::conflict;
    entry.missing_before = static_cast<std::uint8_t>(std::min<std::uint32_t>(result.disposition->missing_before, 0xff));
    entry.size = static_cast<std::uint8_t>(std::min<std::size_t>(frame.body_size, entry.text.size()));
    std::copy_n(frame.body, entry.size, entry.text.begin());
    if (kept->keep(entry) != delivery::GroupKeptInboxError::none) {
        // The number already counts as received: only a failing flash gets
        // here, and the kept inbox stops (storage_errors).
        ++counters_.storage_errors;
        return false;
    }
    port_.text_kept(state.group, state.peer, entry.number, entry.serial);
    return true;
}

void GroupMemberMessenger::push_inbound(std::uint64_t group, const roster::PublicKey& sender, std::uint32_t number,
                                        bool conflict, std::uint32_t missing, const std::uint8_t* text,
                                        std::size_t size) {
    auto& slot = inbox_[inbox_head_ % kInbox];
    ++inbox_head_;
    slot = {};
    slot.serial = next_serial_++;
    if (next_serial_ == 0) next_serial_ = 1;
    slot.group = group;
    slot.sender = sender;
    slot.number = number;
    slot.conflict = conflict;
    slot.missing_before = static_cast<std::uint8_t>(std::min<std::uint32_t>(missing, 0xff));
    slot.size = static_cast<std::uint8_t>(std::min(size, slot.text.size()));
    std::copy_n(text, slot.size, slot.text.begin());
}

bool GroupMemberMessenger::on_receive(const std::uint8_t* frame, std::size_t size, std::uint64_t now_ms) {
    now_ms_ = now_ms;
    frame_times_ = {};
    if (!frame || size < protocol::v1::header_bytes + protocol::v1::tag_bytes || frame[0] != 'O' ||
        frame[1] != 'T' || frame[2] != 1 || (frame[3] != 1 && frame[3] != 2))
        return false;
    refresh(now_ms);
    if (!have_local_ || get_be(frame + 22, 8) != alias(local_)) return false;
    const auto sender = get_be(frame + 14, 8);
    // I-418 (bench 2026-12-19): the header names the sender, not the group,
    // and two boards in several groups share a pair per group. The links
    // already open try the frame first; a closed link opens (lanes read, both
    // send counters reserved: about 700 ms on the board) only when none of
    // them took it. Each frame used to open the sender's links in slot order,
    // closing others, so frames that no link takes cost a pass of 800 ms.
    // I-524 (bench 2026-12-23): a chat frame between two boards that share
    // groups has the same sender and recipient, and no link takes it; opening
    // every closed one for it held the main loop for up to 3.9 s. So a closed
    // link opens only for a DATA its kept keys authenticate. An ACK never
    // opens one: a closed link has nothing in flight.
    for (int open_pass = 0; open_pass < 2; ++open_pass)
    for (std::size_t pair = 0; pair < pairs_.size(); ++pair) {
        if (!pairs_[pair].used || alias(pairs_[pair].peer) != sender) continue;
        const bool open_now = std::any_of(live_.begin(), live_.end(), [&](const std::optional<Live>& l) {
            return l && l->pair == pair && l->channel && l->channel->usable();
        });
        if (open_now != (open_pass == 0)) continue;
        if (!open_now && !frame_is_from(pair, {frame, size})) continue;
        auto* live = live_for(pair, now_ms, true);
        if (!live) continue;
        const auto at = port_.clock_us();
        const auto result = live->channel->receive({frame, size}, now_ms);
        frame_times_.receive += port_.clock_us() - at;
        using Received = GroupPairChannel::Received;
        if (result == Received::delivered || result == Received::duplicate || result == Received::acknowledged) {
            pairs_[pair].heard_at = now_ms;
            pairs_[pair].heard = true;
            pairs_[pair].roster_retry_at = 0;
        }
        switch (result) {
        case Received::delivered: {
            const auto plain = live->channel->last_plain();
            std::array<std::uint8_t, GroupPairChannel::kPlaintextBytes> copy{};
            const auto n = std::min(plain.size, copy.size());
            std::copy_n(plain.data, n, copy.begin());
            delivered(pair, {copy.data(), n});
            sodium_memzero(copy.data(), copy.size());
            return true;
        }
        case Received::duplicate:
            return true;
        case Received::acknowledged:
            finish(pair, true);
            return true;
        case Received::failed:
            ++counters_.storage_errors;
            for (std::size_t i = 0; i < live_.size(); ++i)
                if (live_[i] && live_[i]->pair == pair) drop_live(i);
            return true;
        case Received::not_mine:
            break;
        }
    }
    return false;
}

// ---- Leaving (D-337, I-425) ----

bool GroupMemberMessenger::leave_body(std::uint64_t group, const roster::PublicKey& admin,
                                      const roster::PublicKey& member, std::uint32_t version,
                                      std::array<std::uint8_t, wire::kLeaveBodyBytes>& out) const {
    if (group == 0 || version == 0) return false;
    constexpr std::size_t domain = sizeof(wire::kLeaveDomain) - 1;
    std::copy_n(wire::kLeaveDomain, domain, out.begin());
    put_be(out.data() + domain, 8, group);
    std::copy(admin.begin(), admin.end(), out.begin() + domain + 8);
    std::copy(member.begin(), member.end(), out.begin() + domain + 8 + 32);
    put_be(out.data() + domain + 8 + 64, 4, version);
    return true;
}

bool GroupMemberMessenger::request_leave(std::uint64_t group) {
    refresh(now_ms_);
    if (group == 0 || !local_readable_) return false;
    if (leave_.state == LeaveState::waiting && leave_.group != group) return false;
    GroupMemberView view{};
    if (!cached_view(group, view) || view.admin == local_ || !listed(view, local_)) return false;
    const bool paired_with_admin = std::any_of(pairs_.begin(), pairs_.begin() + kQrPairs, [&](const Pair& p) {
        return p.used && !p.introduced && p.group == group && p.peer == view.admin;
    });
    if (!paired_with_admin) return false;
    // #549 review: kept across a restart before it counts as waiting.
    if (!port_.keep_leave(group, view.version)) return false;
    leave_ = {};
    leave_.loaded = true;
    leave_.group = group;
    leave_.version = view.version;
    leave_.state = LeaveState::waiting;
#if OPENTRAIL_SERVER_DIRECT
    refresh_at_ = 0;  // its waiting private texts end now
#endif
    return true;
}

// #549 review: the kept leave comes back after a restart; the admin's roster
// that no longer lists this board ends it; a later roster that lists it again
// (a rejoin) clears it.
void GroupMemberMessenger::follow_leave() {
    if (!leave_.loaded) {
        std::uint64_t group = 0;
        std::uint32_t version = 0;
        const auto kept = port_.kept_leave(group, version);
        // #549 review: a store not ready (or a failed read) is read again on
        // the next refresh.
        if (kept == GroupMessengerPort::KeptLeave::unavailable) return;
        leave_.loaded = true;
        if (kept == GroupMessengerPort::KeptLeave::kept && group != 0 && version != 0) {
            leave_.group = group;
            leave_.version = version;
            leave_.state = LeaveState::waiting;
        }
    }
    if (leave_.group == 0 || !have_local_) return;
    GroupMemberView view{};
    if (!cached_view(leave_.group, view)) return;  // e.g. a Stop Trust: the leave goes on (D-340)
    // #549 review: the group ended: there is nothing to leave.
    if (view.ended && leave_.state == LeaveState::waiting) {
        port_.leave_done(leave_.group);
        const auto loaded = leave_.loaded;
        leave_ = {};
        leave_.loaded = loaded;
        return;
    }
    // #549 review: listed again in a membership newer than the leave (removed
    // and re-added, even without this board seeing the removal): the leave
    // is over, and its kept record goes.
    for (std::size_t i = 0; i < view.member_count && i < view.members.size(); ++i) {
        if (view.members[i] != local_ || view.added_in[i] <= leave_.version) continue;
        if (leave_.state == LeaveState::waiting) port_.leave_dropped(leave_.group);
        const auto loaded = leave_.loaded;
        leave_ = {};
        leave_.loaded = loaded;
        return;
    }
    if (!listed(view, local_)) {
        if (!leave_.removed && leave_.state == LeaveState::waiting) {
            // Removed before the ACK came: the admin holds the leave.
            leave_.state = LeaveState::acknowledged;
            port_.leave_done(leave_.group);
        }
        leave_.removed = true;
        return;
    }
    if (leave_.removed) {
        const auto loaded = leave_.loaded;
        leave_ = {};
        leave_.loaded = loaded;
    }
}

void GroupMemberMessenger::join_completed(std::uint64_t group) {
    if (group == 0 || leave_.group != group) return;
    if (leave_.state == LeaveState::waiting) port_.leave_dropped(group);
    // A leave still in flight on that group's link goes with it (its link is
    // closed; the rejoin's new keys open the next one).
    for (std::size_t pair = 0; pair < pairs_.size(); ++pair) {
        auto& state = pairs_[pair];
        if (!state.used || state.group != group || state.flight != Flight::leave) continue;
        state.flight = Flight::none;
        state.flight_id = 0;
        for (std::size_t i = 0; i < live_.size(); ++i)
            if (live_[i] && live_[i]->pair == pair) drop_live(i);
    }
    const auto loaded = leave_.loaded;
    leave_ = {};
    leave_.loaded = loaded;
}

GroupMemberMessenger::LeaveState GroupMemberMessenger::leave_state(std::uint64_t group) const {
    return group != 0 && leave_.group == group ? leave_.state : LeaveState::none;
}

bool GroupMemberMessenger::send_leave(std::size_t pair, Live& live, std::uint64_t now_ms) {
    auto& state = pairs_[pair];
    std::array<std::uint8_t, wire::kLeaveBodyBytes> body{};
    roster::Signature signature{};
    if (!leave_body(state.group, state.peer, local_, leave_.version, body) ||
        !port_.sign_leave(body.data(), body.size(), signature)) {
        ++counters_.storage_errors;
        state.retry_at = now_ms + kRetryMs;
        return false;
    }
    std::array<std::uint8_t, wire::kLeavePlaintext> plain{};
    plain[0] = wire::kLeave;
    put_be(plain.data() + 1, 8, state.group);
    put_be(plain.data() + 9, 4, leave_.version);
    std::copy(signature.begin(), signature.end(), plain.begin() + 13);
    const auto id = next_id_++;
    if (next_id_ == 0) next_id_ = 1;
    if (!live.channel->send(id, {plain.data(), plain.size()}, now_ms)) return false;
    state.flight = Flight::leave;
    state.flight_id = id;
    ++counters_.leaves_sent;
    return true;
}

// ---- Sending ----

void GroupMemberMessenger::finish(std::size_t pair, bool acknowledged) {
    auto& state = pairs_[pair];
    const auto flight = state.flight;
    state.flight = Flight::none;
    state.flight_id = 0;
    if (timed_pair_ == pair) {
        timed_pair_.reset();
        if (!acknowledged) timed_free_at_ = now_ms_ + kTextTryGapMs;
    }
    if (flight == Flight::text) {
        if (auto* sent = sent_for(state.group, state.flight_number)) {
            const auto bit = bit_of(pair);
            if (acknowledged) {
                sent->delivered |= bit;
                ++counters_.delivered;
                persist(static_cast<std::size_t>(sent - sent_.data()));
            } else {
                // D-377 part 2: not failed. The text waits for this member and
                // goes again once it is heard (any authentic frame or ACK) or,
                // I-533, after a while.
                if (state.heard_at != state.held_heard) state.text_tries = 0;
                const bool silent = now_ms_ >= state.heard_at && now_ms_ - state.heard_at >= kSilentMs;
                state.text_try_at = now_ms_ + (state.text_tries < kFirstTextTriesMs.size()
                                                   ? kFirstTextTriesMs[state.text_tries++]
                                                   : silent ? kSilentCheckInMs : kTextTryMs);
                if (sent->urgent && !silent) state.text_try_at = std::min(state.text_try_at, now_ms_ + kUrgentTryMs);
                state.texts_held = true;
                state.held_heard = state.heard_at;
                ++counters_.text_waits;
            }
        }
        // A member that does not acknowledge texts may not hold the roster
        // they name (its board refused it, or lost it). I-633: mostly the
        // frames were lost, so the list does not go again each time. At once:
        // when the member was heard since this round began or since the last
        // unanswered one (it is near and does not take the text), and the first time under a list it never confirmed a text
        // with. Otherwise after the second unanswered round in a row.
        if (acknowledged) {
            state.texts_missed = 0;
            state.missed_at = 0;
            state.roster_proven = state.roster_done;
        } else if (state.roster_done != 0) {
            const bool near = state.heard && state.heard_at >= (state.missed_at != 0 ? state.missed_at : state.text_started);
            state.missed_at = now_ms_;
            const bool doubt = state.roster_proven != state.roster_done && state.roster_doubted != state.roster_done;
            if (++state.texts_missed >= 2 || near || doubt) {
                state.roster_doubted = state.roster_done;
                state.texts_missed = 0;
                state.roster_again = true;
                state.roster_done = 0;
                // Others' texts get this link first.
                if (!near) state.roster_retry_at = now_ms_ + kDoubtGapMs;
                state.roster_offset = 0;
            }
        }
#if OPENTRAIL_SERVER_DIRECT
    } else if (flight == Flight::direct) {
        // Own waits; the member's roster and its group texts are untouched.
        if (direct_) direct_->finished(pair, state.heard ? state.heard_at : 0, acknowledged, now_ms_);
#endif
    } else if (flight == Flight::leave) {
        // D-337: once acknowledged, the admin holds the request; its roster
        // N+1 follows. Unanswered: tried again after kRetryMs.
        if (acknowledged && leave_.group == state.group && leave_.state == LeaveState::waiting) {
            leave_.state = LeaveState::acknowledged;
            ++counters_.leaves_acknowledged;
            port_.leave_done(state.group);  // the kept record goes (and D-340 keys)
        } else if (!acknowledged) {
            state.retry_at = now_ms_ + kRetryMs;
        }
    } else if (flight == Flight::position) {
        // A delivered position stays shown there until replaced or stopped;
        // an unanswered "stopped" is given up (the position expires there).
        if (acknowledged) state.position_live = !state.flight_stop;
        if (state.flight_stop) {
            state.position_live = false;
            state.position_maybe = false;
        }
        state.flight_stop = false;
    } else if (flight == Flight::roster) {
        if (acknowledged) {
            state.roster_offset = static_cast<std::uint16_t>(state.roster_offset + state.flight_bytes);
        } else if (GroupMemberView view{}; state.roster_again && cached_view(state.group, view) &&
                   view.version == state.roster_version) {
            // Only to be sure, and nobody there: the texts ask again, not the list.
            state.roster_again = false;
            state.roster_offset = 0;
            state.roster_done = state.roster_version;
        } else {
            state.roster_offset = 0;
            state.retry_at = now_ms_ + kRetryMs;
            // I-158 review: a member silent for kSilentMs gets the roster once
            // per kSilentCheckInMs until it is heard again.
            if (now_ms_ >= state.heard_at && now_ms_ - state.heard_at >= kSilentMs)
                state.roster_retry_at = now_ms_ + kSilentCheckInMs;
        }
    }
    state.flight_number = 0;
    state.flight_bytes = 0;
}

bool GroupMemberMessenger::send_roster_piece(std::size_t pair, Live& live, std::uint64_t now_ms) {
    auto& state = pairs_[pair];
    const auto size = port_.signed_roster(state.group, roster_scratch_.data(), roster_scratch_.size());
    roster::Roster decoded{};
    if (size == 0 || size > roster::kMaximumRosterBytes ||
        roster::decode(roster_scratch_.data(), size, decoded) != roster::FormatError::none ||
        decoded.group_id != state.group) {
        state.retry_at = now_ms + kRetryMs;
        return false;
    }
    if (decoded.version != state.roster_version) {
        state.roster_version = decoded.version;
        state.roster_offset = 0;
    }
    if (state.roster_offset >= size) {
        state.roster_done = state.roster_version;
        state.roster_again = false;
        state.removal_taken = std::none_of(decoded.members.begin(), decoded.members.begin() + decoded.member_count,
                                           [&](const roster::Member& m) { return m.key == state.peer; });
        ++counters_.rosters_sent;
        // I-499 (D-231): the end progress survives this board's restart.
        if (auto* kept = ended_progress(); kept && (decoded.flags & roster::kFlagEnded) != 0)
            for (std::size_t m = 0; m < decoded.member_count; ++m)
                if (decoded.members[m].key == state.peer && !kept->add(state.group, decoded.version, m))
                    ++counters_.storage_errors;
        return false;
    }
    const auto n = std::min(wire::kRosterPieceBytes, size - state.roster_offset);
    std::array<std::uint8_t, GroupPairChannel::kPlaintextBytes> plain{};
    plain[0] = wire::kRosterPiece;
    put_be(plain.data() + 1, 4, state.roster_version);
    put_be(plain.data() + 5, 2, size);
    put_be(plain.data() + 7, 2, state.roster_offset);
    std::copy_n(roster_scratch_.data() + state.roster_offset, n, plain.data() + wire::kRosterHeader);
    const auto id = next_id_++;
    if (next_id_ == 0) next_id_ = 1;
    if (!live.channel->send(id, {plain.data(), wire::kRosterHeader + n}, now_ms)) return false;
    state.flight = Flight::roster;
    state.flight_id = id;
    state.flight_bytes = static_cast<std::uint16_t>(n);
    return true;
}

bool GroupMemberMessenger::position_due(std::size_t pair, const GroupMemberView& view, std::uint64_t now_ms,
                                        std::optional<loc::Frame>& frame) {
    auto& state = pairs_[pair];
    auto share = port_.position(state.group, now_ms);
    frame = share.frame;
    // D-286: a kept choice names no roster; it goes under the roster held now.
    if (frame && frame->scope.kind == loc::ScopeKind::group && frame->scope.roster_version == 0) {
        frame->scope.roster_version = view.version;
        frame->scope.roster_digest = view.digest;
    }
    // Only a position under the exact roster this board holds, to a member on
    // it, while the rule allows sharing.
    const bool allowed = !view.ended && view.rule != roster::LocationRule::off && listed(view, local_) &&
                         listed(view, state.peer);
    bool sharing = share.sharing && allowed;
    if (frame && (!allowed || frame->event != loc::Event::position || frame->scope.kind != loc::ScopeKind::group ||
                  frame->scope.id != state.group || frame->scope.roster_version != view.version ||
                  frame->scope.roster_digest != view.digest)) {
        frame.reset();
        // A lease named another roster: that consent no longer covers this one.
        sharing = false;
    }
    const auto since = [&](std::uint64_t at) { return now_ms >= at ? now_ms - at : 0; };
    // Sharing on with no fresh fix: nothing goes this time; the pin there ages.
    if (sharing && !frame) return false;
    if (!frame) {
        // Sharing ended: tell a member that may hold our position (its ACK
        // may have been lost), at once and once (an unanswered "stopped" is
        // given up in finish()).
        // I-537: what it holds from before a restart counts too, but choices
        // that cannot be read yet are not an off, and an ended group shows none.
        const bool before = state.from_before && share.known && !view.ended && started_ms_ &&
                            since(*started_ms_) < kRemovePinMs;
        if (!state.position_live && !state.position_maybe) {
            if (!before || now_ms < next_restart_stop_ms_) return false;
            next_restart_stop_ms_ = now_ms + kRestartStopGapMs;
        }
        frame = loc::Frame{{loc::ScopeKind::group, state.group, view.version, view.digest}, loc::Event::stop, {}, 0};
        return true;
    }
    if (state.position_at == 0) return true;
    // D-313 (amends D-309, I-338): a member silent for kSilentMs gets one
    // check-in per kSilentCheckInMs; the full rate is back once it is heard
    // (heard_at moves on its next authentic frame or ACK).
    const bool silent = since(state.heard_at) >= kSilentMs;
    const auto gap = silent ? kSilentCheckInMs : state.position_live ? kPositionIntervalMs : kRetryMs;
    return since(state.position_at) >= gap;
}

bool GroupMemberMessenger::roster_due(const Pair& state, const GroupMemberView& view, bool held,
                                      std::uint64_t now_ms) const {
    return state.local_is_admin && !state.introduced && held && view.version != state.roster_done &&
           (state.roster_retry_at == 0 || now_ms >= state.roster_retry_at);
}

GroupMemberMessenger::Sent* GroupMemberMessenger::text_due(std::size_t pair) {
    auto& state = pairs_[pair];
    const auto bit = bit_of(pair);
    Sent* text = nullptr;
    Sent* urgent = nullptr;
    // D-377 part 2: texts to a member that left one unanswered wait until it
    // is heard again, or for its next timed try (I-533).
    if (state.texts_held && !texts_unheard(state)) state.texts_held = false;
    for (std::size_t i = 0; i < sent_.size() && !texts_wait(state); ++i) {
        auto& sent = sent_[i];
        if (!sent.used || sent.group != state.group || !(sent.recipients & bit) ||
            ((sent.delivered | sent.failed) & bit))
            continue;
        // A kept text names the peer of each recipient position: a pair at
        // that position with another peer (replaced while the board was off)
        // is not its recipient (settle_sent() decides about it).
        bool same = false;
        for (std::size_t r = 0; r < sent.count; ++r)
            if (sent.positions[r] == pair)
                same = std::equal(sent.peers[r].begin(), sent.peers[r].end(), state.peer.begin());
        if (!same) continue;
        if (!text || sent.order < text->order) text = &sent;
        if (sent.urgent && (!urgent || sent.order < urgent->order)) urgent = &sent;
    }
    // D-481: an urgent text goes before the older ones, but not so far ahead
    // that the receiver would take the oldest of them as too old to show.
    if (urgent && urgent->number - text->number < delivery::kGroupInboxWindow) return urgent;
    return text;
}

void GroupMemberMessenger::pump(std::size_t pair, std::uint64_t now_ms) {
    auto& state = pairs_[pair];
    if (!state.used || state.flight != Flight::none || (state.retry_at != 0 && now_ms < state.retry_at)) return;
    state.retry_at = 0;
    GroupMemberView view{};
    const bool held = cached_view(state.group, view);
    const bool roster_work = roster_due(state, view, held, now_ms);
    // D-337: a waiting leave goes first, to the admin's pair only.
    // A member board's only QR pair in a group is the one with its admin. The
    // leave needs no roster view: D-340, it goes on after a Stop Trust too.
    // #549 review: only a leave that went out this pass takes the turn; a
    // leave waiting for its retry never holds back texts or positions.
    if (leave_.state == LeaveState::waiting && leave_.group == state.group && !state.local_is_admin &&
        !state.introduced) {
        auto* leaving = live_for(pair, now_ms, true);
        if (leaving && !leaving->channel->busy() && send_leave(pair, *leaving, now_ms)) return;
    }
    Sent* text = text_due(pair);
#if OPENTRAIL_SERVER_DIRECT
    // Notice, answer and private texts: after the roster and group texts.
    if (!roster_work && !text && pump_direct(pair, now_ms)) return;
#endif
    // D-377 part 3: then "gone" answers and asks for missing numbers.
    if (state.gaps_dirty && held) check_gaps(pair);
    const auto since = [&](std::uint64_t at) { return now_ms >= at ? now_ms - at : 0; };
    const bool can_ask = state.heard && since(state.heard_at) < kSilentMs && now_ms >= state.asks_wait_until;
    const bool ask_due =
        can_ask && std::any_of(state.asks.begin(), state.asks.end(), [&](const Pair::Ask& a) {
            return a.number != 0 && !a.gone && (a.asked_at == 0 || since(a.asked_at) >= kAskIntervalMs);
        });
    const bool gap_work = !roster_work && !text && (state.gone_queue[0] != 0 || ask_due);
    // Positions go only when the roster, texts and gap work have nothing waiting.
    std::optional<loc::Frame> position;
    const bool position_work =
        !roster_work && !text && !gap_work && held && position_due(pair, view, now_ms, position);
    if (!roster_work && !text && !gap_work && !position_work) return;
    auto* live = live_for(pair, now_ms, true);
    if (!live || live->channel->busy()) return;
    if (roster_work) {
        // The roster goes first: a member shows texts only under the roster
        // they name.
        if (send_roster_piece(pair, *live, now_ms) || !text || state.roster_done != view.version) return;
    }
    if (text) {
        const auto id = next_id_++;
        if (next_id_ == 0) next_id_ = 1;
        if (!live->channel->send(id, {text->plain.data(), text->size}, now_ms)) return;
        if (state.texts_held) timed_pair_ = pair;
        state.flight = Flight::text;
        state.text_started = now_ms;
        state.flight_id = id;
        state.flight_number = text->number;
        return;
    }
    if (gap_work) {
        (void)send_gap(pair, *live, now_ms);
        return;
    }
    std::array<std::uint8_t, wire::kPositionPlaintext> plain{};
    plain[0] = wire::kPosition;
    const auto size = loc::encode_frame(*position, plain.data() + 1, plain.size() - 1);
    const bool stop = position->event == loc::Event::stop;
    const bool restart_stop = stop && !state.position_live && !state.position_maybe;
    state.from_before = false;
    // Counted as an attempt either way, so a refused frame is not retried at
    // once. A stop after a restart is no position: sharing still starts at once.
    if (!restart_stop) state.position_at = now_ms;
    if (size == 0) return;
    const auto id = next_id_++;
    if (next_id_ == 0) next_id_ = 1;
    const bool sent = live->channel->send(id, {plain.data(), size + 1}, now_ms);
    sodium_memzero(plain.data(), plain.size());
    if (!sent) return;
    state.flight = Flight::position;
    state.flight_id = id;
    state.flight_stop = stop;
    if (!stop) state.position_maybe = true;
    ++(restart_stop ? counters_.restart_stops : counters_.positions_sent);
}

// ---- Gap check (D-377 part 3) ----

bool GroupMemberMessenger::missing_numbers(const Pair& state,
                                           std::array<std::uint32_t, delivery::kGroupInboxWindow>& out,
                                           std::size_t& count) {
    count = 0;
    GroupMemberView view{};
    roster::GroupName name{};
    roster::Fingerprint local{}, sender{};
    if (!state.used || !cached_view(state.group, view) || !group_name(state.group, view, name) ||
        !port_.fingerprint(local_, local) || !port_.fingerprint(state.peer, sender))
        return false;
    delivery::GroupReceiveState history(port_.receive_storage(), name, local, sender);
    return history.missing_numbers(out, count) == delivery::GroupReceiveStateError::none;
}

void GroupMemberMessenger::check_gaps(std::size_t pair) {
    auto& state = pairs_[pair];
    std::array<std::uint32_t, delivery::kGroupInboxWindow> missing{};
    std::size_t n = 0;
    if (!missing_numbers(state, missing, n)) return;  // read again next time
    state.gaps_dirty = false;
    const auto end = missing.begin() + static_cast<std::ptrdiff_t>(n);
    // A number that arrived is no longer asked for.
    for (auto& ask : state.asks)
        if (ask.number != 0 && std::find(missing.begin(), end, ask.number) == end) ask = {};
    // The newest missing numbers first, as many as there are places.
    for (std::size_t i = 0; i < n; ++i) {
        const auto number = missing[i];
        if (std::any_of(state.asks.begin(), state.asks.end(), [&](const Pair::Ask& a) { return a.number == number; }))
            continue;
        auto free = std::find_if(state.asks.begin(), state.asks.end(), [](const Pair::Ask& a) { return a.number == 0; });
        if (free == state.asks.end()) break;
        *free = {number, 0, false};
    }
}

void GroupMemberMessenger::take_want(std::size_t pair, std::uint32_t number) {
    auto& state = pairs_[pair];
    ++counters_.wants_received;
    const auto bit = bit_of(pair);
    if (auto* sent = sent_for(state.group, number); sent && (sent->recipients & bit) && !(sent->delivered & bit)) {
        bool same = false;
        for (std::size_t r = 0; r < sent->count; ++r)
            if (sent->positions[r] == pair)
                same = std::equal(sent->peers[r].begin(), sent->peers[r].end(), state.peer.begin());
        // I-518: not for a member removed since, nor in an ended group.
        GroupMemberView view{};
        const bool gone = cached_view(state.group, view) && (view.ended || !listed(view, state.peer));
        if (same && !gone) {
            // Still kept for this member: it goes again (a failed recipient,
            // its pair since made again with the same member, counts again).
            sent->failed &= ~bit;
            state.texts_held = false;
            persist(static_cast<std::size_t>(sent - sent_.data()));
            ++counters_.resent_on_want;
            return;
        }
    }
    // Not kept (evicted, given up, never sent to it, or already confirmed):
    // "gone", once. A full queue drops it; the member asks again later.
    if (std::find(state.gone_queue.begin(), state.gone_queue.end(), number) != state.gone_queue.end()) return;
    auto free = std::find(state.gone_queue.begin(), state.gone_queue.end(), 0U);
    if (free != state.gone_queue.end()) *free = number;
}

bool GroupMemberMessenger::send_gap(std::size_t pair, Live& live, std::uint64_t now_ms) {
    auto& state = pairs_[pair];
    std::array<std::uint8_t, wire::kGapPlaintext> plain{};
    Pair::Ask* ask = nullptr;
    if (state.gone_queue[0] != 0) {
        plain[0] = wire::kGone;
        put_be(plain.data() + 1, 4, state.gone_queue[0]);
    } else {
        const auto since = [&](std::uint64_t at) { return now_ms >= at ? now_ms - at : 0; };
        for (auto& a : state.asks)
            if (a.number != 0 && !a.gone && (a.asked_at == 0 || since(a.asked_at) >= kAskIntervalMs) &&
                (!ask || a.number < ask->number))
                ask = &a;
        if (!ask) return false;
        plain[0] = wire::kWant;
        put_be(plain.data() + 1, 4, ask->number);
    }
    const auto id = next_id_++;
    if (next_id_ == 0) next_id_ = 1;
    if (!live.channel->send(id, {plain.data(), plain.size()}, now_ms)) return false;
    state.flight_id = id;
    if (ask) {
        // Counted as asked when it goes: at most once per kAskIntervalMs.
        ask->asked_at = now_ms != 0 ? now_ms : 1;
        state.flight = Flight::want;
        ++counters_.wants_sent;
    } else {
        std::copy(state.gone_queue.begin() + 1, state.gone_queue.end(), state.gone_queue.begin());
        state.gone_queue.back() = 0;
        state.flight = Flight::gone;
        ++counters_.gone_sent;
    }
    return true;
}

std::optional<std::uint32_t> GroupMemberMessenger::coming(std::uint64_t group, const roster::PublicKey& member) {
    for (const auto& state : pairs_) {
        if (!state.used || state.group != group || state.peer != member) continue;
        std::array<std::uint32_t, delivery::kGroupInboxWindow> missing{};
        std::size_t n = 0;
        if (!missing_numbers(state, missing, n)) return std::nullopt;
        std::uint32_t count = 0;
        for (std::size_t i = 0; i < n; ++i)
            if (!std::any_of(state.asks.begin(), state.asks.end(),
                             [&](const Pair::Ask& a) { return a.number == missing[i] && a.gone; }))
                ++count;
        return count;
    }
    return std::nullopt;
}

std::optional<std::uint32_t> GroupMemberMessenger::next_number(std::uint64_t group, const roster::GroupName& name) {
    roster::Fingerprint local{};
    if (!port_.fingerprint(local_, local)) return std::nullopt;
    auto slot = std::find_if(numbers_.begin(), numbers_.end(), [&](const Numbers& n) { return n.group == group; });
    if (slot == numbers_.end())
        slot = std::find_if(numbers_.begin(), numbers_.end(), [](const Numbers& n) { return n.group == 0; });
    if (slot == numbers_.end()) slot = numbers_.begin();
    if (slot->group != group || !slot->owner) {
        slot->owner.reset();
        slot->group = group;
        auto& owner = slot->owner.emplace(port_.number_storage(), name, local);
        if (owner.initialize() != delivery::GroupMessageNumberError::none) {
            slot->owner.reset();
            slot->group = 0;
            return std::nullopt;
        }
    }
    const auto next = slot->owner->next();
    if (next.error != delivery::GroupMessageNumberError::none) {
        // Discard the owner after any failure; the next call reopens it.
        slot->owner.reset();
        slot->group = 0;
        return std::nullopt;
    }
    return next.number;
}

std::size_t GroupMemberMessenger::claim_sent(std::uint64_t group, bool urgent) const {
    // D-377 part 2: at most kSentPerGroup texts of one group, so one busy
    // group cannot push out the others'. When full, the oldest text whose
    // recipients all answered goes first, otherwise the oldest regular one.
    // D-481: an urgent text somebody still misses makes room only for another
    // urgent one; a regular text then finds no place (kSent).
    const auto in_group = static_cast<std::size_t>(
        std::count_if(sent_.begin(), sent_.end(), [&](const Sent& s) { return s.used && s.group == group; }));
    const bool group_full = in_group >= kSentPerGroup;
    if (!group_full) {
        auto free = std::find_if(sent_.begin(), sent_.end(), [](const Sent& s) { return !s.used; });
        if (free != sent_.end()) return static_cast<std::size_t>(free - sent_.begin());
    }
    std::size_t oldest_complete = kSent, oldest = kSent, oldest_urgent = kSent;
    for (std::size_t i = 0; i < sent_.size(); ++i) {
        const auto& s = sent_[i];
        if (!s.used || (group_full && s.group != group)) continue;
        const bool complete = (s.recipients & ~(s.delivered | s.failed)) == 0;
        if (complete && (oldest_complete == kSent || s.order < sent_[oldest_complete].order)) oldest_complete = i;
        if (complete) continue;
        auto& waiting = s.urgent ? oldest_urgent : oldest;
        if (waiting == kSent || s.order < sent_[waiting].order) waiting = i;
    }
    if (oldest_complete != kSent) return oldest_complete;
    if (oldest != kSent) return oldest;
    return urgent ? oldest_urgent : kSent;
}

delivery::GroupKeptOutbox* GroupMemberMessenger::kept_outbox() {
    auto* storage = port_.outbox_storage();
    if (!storage) return nullptr;
    if (!kept_out_) {
        kept_out_.emplace(*storage);
        if (kept_out_->load() != delivery::GroupKeptOutboxError::none) {
            kept_out_.reset();
            return nullptr;
        }
    }
    return kept_out_->loaded() ? &*kept_out_ : nullptr;
}

delivery::GroupEndedProgress* GroupMemberMessenger::ended_progress() {
    if (!ended_)
        if (auto* storage = port_.ended_storage()) ended_.emplace(*storage);
    return ended_ ? &*ended_ : nullptr;
}

void GroupMemberMessenger::restore_sent(std::uint64_t now_ms) {
    if (!port_.outbox_storage()) {
        sent_restored_ = true;
        return;
    }
    auto* kept = kept_outbox();
    if (!kept) return;  // tried again on the next refresh
    sent_restored_ = true;
    for (std::size_t i = 0; i < kSent; ++i) {
        if (!kept->used(i)) continue;
        const auto& e = kept->entry(i);
        Sent s{};
        s.used = true;
        s.group = e.group;
        s.number = e.number;
        s.order = e.order;
        s.no_pair = e.no_pair;
        s.size = e.size;
        std::copy_n(e.plain.begin(), e.size, s.plain.begin());
        delivery::DecodedGroupFrame frame{};
        if (e.size > 1 && delivery::decode_group_frame(delivery::GroupContent::text, s.plain.data() + 1, e.size - 1U,
                                                       frame) == delivery::GroupFrameError::none) {
            s.version = frame.header.roster_version;
            s.urgent = delivery::group_text_urgent(frame.body, frame.body_size);
        }
        s.count = e.count;
        for (std::size_t r = 0; r < e.count; ++r) {
            const auto& who = e.recipients[r];
            if (who.position >= kPairs) continue;
            const auto bit = bit_of(who.position);
            s.positions[r] = who.position;
            s.peers[r] = who.peer;
            s.recipients |= bit;
            if (who.state == delivery::GroupKeptOutbox::Delivery::delivered) s.delivered |= bit;
            if (who.state == delivery::GroupKeptOutbox::Delivery::failed) s.failed |= bit;
        }
        s.age_ms = e.age_ms;
        s.kept_at = now_ms;
        sent_[i] = s;
        sent_clock_ = std::max(sent_clock_, e.order);
        ++counters_.texts_restored;
    }
}

void GroupMemberMessenger::persist(std::size_t index) {
    if (index >= kSent || !port_.outbox_storage()) return;
    auto* kept = kept_outbox();
    const auto& s = sent_[index];
    if (!kept || !s.used) {
        if (!kept) ++counters_.storage_errors;
        return;
    }
    delivery::GroupKeptOutbox::Entry e{};
    e.group = s.group;
    e.number = s.number;
    e.order = s.order;
    const auto ran = now_ms_ >= s.kept_at ? now_ms_ - s.kept_at : 0;
    e.age_ms = static_cast<std::uint32_t>(std::min<std::uint64_t>(s.age_ms + ran, kSentLifetimeMs));
    e.no_pair = s.no_pair;
    e.size = s.size;
    std::copy_n(s.plain.begin(), s.size, e.plain.begin());
    e.count = s.count;
    for (std::size_t r = 0; r < s.count; ++r) {
        auto& who = e.recipients[r];
        const auto bit = bit_of(s.positions[r]);
        who.position = s.positions[r];
        who.peer = s.peers[r];
        who.state = (s.delivered & bit) ? delivery::GroupKeptOutbox::Delivery::delivered
                    : (s.failed & bit)  ? delivery::GroupKeptOutbox::Delivery::failed
                                        : delivery::GroupKeptOutbox::Delivery::waiting;
    }
    if (kept->save(index, e) != delivery::GroupKeptOutboxError::none) ++counters_.storage_errors;
}

void GroupMemberMessenger::expire_sent(std::uint64_t now_ms) {
    for (std::size_t i = 0; i < sent_.size(); ++i) {
        auto& s = sent_[i];
        const auto waiting = s.recipients & ~(s.delivered | s.failed);
        if (!s.used || waiting == 0) continue;
        const auto ran = now_ms >= s.kept_at ? now_ms - s.kept_at : 0;
        if (s.age_ms + ran < kSentLifetimeMs) continue;
        // 24 h of running time: the members still waiting are not delivered.
        ++counters_.texts_expired;
        drop_text(i, waiting,
                  local_readable_ && pairs_readable_ ? GroupMessengerPort::TextDrop::expired
                                                     : GroupMessengerPort::TextDrop::expired_unreadable);
    }
}

void GroupMemberMessenger::drop_text(std::size_t index, std::uint64_t recipients,
                                     GroupMessengerPort::TextDrop reason) {
    auto& s = sent_[index];
    const auto lost = recipients & s.recipients & ~(s.delivered | s.failed);
    if (!s.used || lost == 0) return;
    s.failed |= lost;
    counters_.failed += bits(lost);
    persist(index);
    port_.text_dropped(s.group, s.number, bits(lost), reason);
}

void GroupMemberMessenger::settle_sent() {
    if (!have_local_) return;
    for (std::size_t i = 0; i < sent_.size(); ++i) {
        auto& s = sent_[i];
        if (!s.used) continue;
        bool moved = false;
        for (std::size_t r = 0; r < s.count; ++r) {
            const auto bit = bit_of(s.positions[r]);
            if (!(s.recipients & ~(s.delivered | s.failed) & bit)) continue;
            const auto& who = s.peers[r];
            const auto is_member = [&](const roster::PublicKey& key) {
                return std::equal(who.begin(), who.end(), key.begin());
            };
            const auto is_pair = [&](const Pair& p) { return p.used && p.group == s.group && is_member(p.peer); };
            // The signed roster says who is waited for. The admin keeps its QR
            // pair with a member it removed, so the pair alone does not tell.
            GroupMemberView view{};
            if (cached_view(s.group, view)) {
                const auto end = view.members.begin() + view.member_count;
                const auto at = std::find_if(view.members.begin(), end, is_member);
                if (view.ended) {
                    drop_text(i, bit, GroupMessengerPort::TextDrop::group_ended);
                    continue;
                }
                if (at == end) {
                    drop_text(i, bit, GroupMessengerPort::TextDrop::left_group);
                    continue;
                }
                if (view.added_in[static_cast<std::size_t>(at - view.members.begin())] > s.version) {
                    drop_text(i, bit, GroupMessengerPort::TextDrop::added_again);
                    continue;
                }
            }
            if (s.positions[r] < kQrPairs) {
                // Its pair ended while the board was off or could not look.
                if (local_readable_ && pairs_readable_ && !is_pair(pairs_[s.positions[r]]))
                    drop_text(i, bit, GroupMessengerPort::TextDrop::pair_ended);
                continue;
            }
            // Two members: no pair now means a rekey is under way.
            const auto found = std::find_if(pairs_.begin() + kQrPairs, pairs_.end(), is_pair);
            if (found == pairs_.end()) continue;
            const auto position = static_cast<std::uint8_t>(found - pairs_.begin());
            if (position == s.positions[r]) continue;
            // The pair table was read again in another order: this member and
            // whichever recipient held that position change places.
            const auto other = bit_of(position);
            for (auto* set : {&s.recipients, &s.delivered, &s.failed}) {
                const bool a = (*set & bit) != 0, b = (*set & other) != 0;
                *set = (*set & ~(bit | other)) | (a ? other : 0) | (b ? bit : 0);
            }
            for (std::size_t o = 0; o < s.count; ++o)
                if (s.positions[o] == position) s.positions[o] = s.positions[r];
            s.positions[r] = position;
            moved = true;
        }
        if (moved) persist(i);
    }
}

bool GroupMemberMessenger::forget_outbound(std::uint64_t group) {
    bool ok = true;
    auto* kept = port_.outbox_storage() ? kept_outbox() : nullptr;
    if (port_.outbox_storage() && !kept) ok = false;
    for (std::size_t i = 0; i < sent_.size(); ++i) {
        if (!sent_[i].used || sent_[i].group != group) continue;
        const auto waiting = sent_[i].recipients & ~(sent_[i].delivered | sent_[i].failed);
        if (waiting != 0)
            port_.text_dropped(group, sent_[i].number, bits(waiting), GroupMessengerPort::TextDrop::cleared);
        sodium_memzero(&sent_[i], sizeof sent_[i]);
        sent_[i] = {};
        if (kept && kept->erase(i) != delivery::GroupKeptOutboxError::none) ok = false;
    }
    // A kept text of that group not yet read back (restore failed) goes too.
    if (kept)
        for (std::size_t i = 0; i < kSent; ++i)
            if (kept->used(i) && kept->entry(i).group == group && kept->erase(i) != delivery::GroupKeptOutboxError::none)
                ok = false;
    if (auto* ended = ended_progress(); ended && !ended->forget(group)) ok = false;
    return ok;
}

GroupMemberMessenger::SendResult GroupMemberMessenger::send_text(std::uint64_t group, const std::uint8_t* text,
                                                                 std::size_t size, std::uint64_t now_ms) {
    now_ms_ = now_ms;
    refresh(now_ms);
    if (!local_readable_) return {Status::unavailable};
    if (!text || size == 0 || size > delivery::kGroupBodyMaxBytes || !delivery::strict_utf8(text, size))
        return {Status::refused};
    GroupMemberView view{};
    if (!cached_view(group, view)) return {Status::missing};
    if (!listed(view, local_) || view.ended) return {Status::refused};
    roster::GroupName name{};
    if (!group_name(group, view, name)) return {Status::not_taken};
    // D-377 part 2: with kept storage, the text is stored before its first
    // copy goes; a text the board cannot store is not sent.
    if (port_.outbox_storage() && !sent_restored_) restore_sent(now_ms);
    const bool urgent = delivery::group_text_urgent(text, size);
    const auto index = claim_sent(group, urgent);
    if (index >= kSent) {
        // Refused before it takes a number, so it leaves no gap.
        ++counters_.texts_no_place;
        return {Status::not_taken};
    }
    const auto number = next_number(group, name);
    if (!number) return {Status::not_taken};

    Sent staged{};
    staged.used = true;
    staged.group = group;
    staged.number = *number;
    staged.urgent = urgent;
    staged.version = view.version;
    staged.order = ++sent_clock_;
    staged.plain[0] = wire::kText;
    delivery::GroupFrameError error{};
    const auto frame_size = delivery::encode_group_frame(
        delivery::GroupContent::text, {view.version, prefix_of(view.digest), *number}, text, size,
        staged.plain.data() + 1, staged.plain.size() - 1, error);
    if (frame_size == 0) return {Status::refused};
    staged.size = static_cast<std::uint8_t>(frame_size + 1);
    for (std::size_t m = 0; m < view.member_count; ++m) {
        const auto& member = view.members[m];
        if (member == local_) continue;
        const auto found = std::find_if(pairs_.begin(), pairs_.end(), [&](const Pair& p) {
            return p.used && p.group == group && p.peer == member;
        });
        if (found == pairs_.end()) {
            ++staged.no_pair;
        } else if (staged.count < staged.positions.size()) {
            const auto position = static_cast<std::size_t>(found - pairs_.begin());
            staged.recipients |= bit_of(position);
            // A new text is one more try to a member its earlier texts wait
            // for (they go first: an urgent one, then oldest first), and starts its timed tries
            // from the first wait again (I-533).
            found->texts_held = false;
            found->text_tries = 0;
            staged.positions[staged.count] = static_cast<std::uint8_t>(position);
            std::copy_n(member.begin(), staged.peers[staged.count].size(), staged.peers[staged.count].begin());
            ++staged.count;
        }
    }
    staged.kept_at = now_ms;
    const auto replaced = sent_[index];
    sent_[index] = staged;
    if (port_.outbox_storage()) {
        auto* kept = kept_outbox();
        const auto errors = counters_.storage_errors;
        persist(index);
        if (!kept || counters_.storage_errors != errors) {
            sent_[index] = replaced;
            return {Status::uncertain};
        }
    }
    const auto evicted = replaced.recipients & ~(replaced.delivered | replaced.failed);
    if (replaced.used && evicted != 0) {
        ++counters_.texts_evicted;  // members still waiting lose it
        port_.text_dropped(replaced.group, replaced.number, bits(evicted), GroupMessengerPort::TextDrop::evicted);
    }
    ++counters_.sent;
    return {Status::ok, *number, static_cast<std::uint8_t>(bits(staged.recipients)), staged.no_pair};
}

GroupMemberMessenger::Sent* GroupMemberMessenger::sent_for(std::uint64_t group, std::uint32_t number) {
    for (auto& s : sent_)
        if (s.used && s.group == group && s.number == number) return &s;
    return nullptr;
}

const GroupMemberMessenger::Sent* GroupMemberMessenger::sent_for(std::uint64_t group, std::uint32_t number) const {
    for (const auto& s : sent_)
        if (s.used && s.group == group && s.number == number) return &s;
    return nullptr;
}

std::optional<GroupMemberMessenger::Delivery> GroupMemberMessenger::delivery(std::uint64_t group,
                                                                             std::uint32_t number) const {
    const auto* s = sent_for(group, number);
    if (!s) return std::nullopt;
    return Delivery{static_cast<std::uint8_t>(bits(s->delivered)), static_cast<std::uint8_t>(bits(s->recipients)),
                    static_cast<std::uint8_t>(bits(s->failed)), s->no_pair};
}

std::optional<GroupMemberMessenger::Delivery> GroupMemberMessenger::end_progress(std::uint64_t group) {
    refresh(now_ms_);
    GroupMemberView view{};
    if (!have_local_ || !cached_view(group, view) || !view.ended || view.admin != local_) return std::nullopt;
    Delivery d{};
    // I-499: also those reached before this board's last restart.
    auto* kept = ended_progress();
    const unsigned reached = kept ? kept->reached(group, view.version) : 0U;
    for (std::size_t m = 0; m < view.member_count && m < view.members.size(); ++m) {
        const auto& member = view.members[m];
        if (member == local_) continue;
        const auto found = std::find_if(pairs_.begin(), pairs_.end(), [&](const Pair& p) {
            return p.used && !p.introduced && p.group == group && p.peer == member;
        });
        if (found == pairs_.end()) {
            ++d.no_pair;
            continue;
        }
        ++d.total;
        if (found->roster_done == view.version || ((reached >> m) & 1U) != 0) ++d.delivered;
    }
    return d;
}

void GroupMemberMessenger::collect_inbound(std::uint32_t after) {
    // Also loads the kept texts after a restart, before the phone's first read.
    auto* kept = kept_inbox();
    if (kept && kept->collect(after) != delivery::GroupKeptInboxError::none) ++counters_.storage_errors;
}

bool GroupMemberMessenger::forget_inbound(std::uint64_t group) {
    for (auto& entry : inbox_)
        if (entry.group == group) entry = {};
    if (!port_.inbox_storage()) return true;
    auto* kept = kept_inbox();
    return kept && kept->forget_group(group) == delivery::GroupKeptInboxError::none;
}

bool GroupMemberMessenger::next_inbound(std::uint32_t after, Inbound& out) const {
    if (kept_ && kept_->loaded()) {
        delivery::GroupKeptInbox::Entry entry{};
        if (!kept_->next(after, entry)) return false;
        out = {};
        out.serial = entry.serial;
        out.group = entry.group;
        std::copy_n(entry.sender.begin(), out.sender.size(), out.sender.begin());
        out.number = entry.number;
        out.conflict = entry.conflict;
        out.missing_before = entry.missing_before;
        out.size = entry.size;
        std::copy_n(entry.text.begin(), entry.size, out.text.begin());
        return true;
    }
    const Inbound* best = nullptr;
    for (const auto& entry : inbox_)
        if (entry.serial != 0 && entry.serial > after && (!best || entry.serial < best->serial)) best = &entry;
    if (!best) return false;
    out = *best;
    return true;
}

// ---- Received positions (I-212) ----

bool GroupMemberMessenger::pin_current(const Pair& state, std::uint64_t now_ms) {
    if (!state.used || !state.pin) return false;
    GroupMemberView view{};
    if (!cached_view(state.group, view) || view.ended || view.rule == roster::LocationRule::off ||
        !listed(view, state.peer) ||
        !listed(view, local_) || state.pin_roster > view.version || now_ms < state.pin_at ||
        state.pin_age_ms + (now_ms - state.pin_at) >= kRemovePinMs)
        return false;
    return true;
}

std::size_t GroupMemberMessenger::pin_count(std::uint64_t group, std::uint64_t now_ms) {
    refresh(now_ms);
    std::size_t n = 0;
    for (auto& state : pairs_) {
        if (state.group != group) continue;
        if (pin_current(state, now_ms)) {
            ++n;
        } else if (state.pin) {
            state.pin = false;
            state.pin_position = {};
        }
    }
    return n;
}

bool GroupMemberMessenger::pin_at(std::uint64_t group, std::size_t index, std::uint64_t now_ms, Pin& out) {
    refresh(now_ms);
    for (auto& state : pairs_) {
        if (state.group != group || !pin_current(state, now_ms)) continue;
        if (index-- != 0) continue;
        out = {};
        out.group = group;
        out.member = state.peer;
        out.position = state.pin_position;
        out.age_ms = state.pin_age_ms + static_cast<std::uint32_t>(now_ms - state.pin_at);
        out.heard_at = state.pin_at;
        out.stale = out.age_ms >= kStalePinMs;
        return true;
    }
    return false;
}

bool GroupMemberMessenger::any_pin_at(std::size_t index, std::uint64_t now_ms, Pin& out) {
    refresh(now_ms);
    for (auto& state : pairs_) {
        if (!state.used || !pin_current(state, now_ms)) continue;
        if (index-- != 0) continue;
        out = {};
        out.group = state.group;
        out.member = state.peer;
        out.position = state.pin_position;
        out.age_ms = state.pin_age_ms + static_cast<std::uint32_t>(now_ms - state.pin_at);
        out.heard_at = state.pin_at;
        out.stale = out.age_ms >= kStalePinMs;
        return true;
    }
    return false;
}

bool GroupMemberMessenger::any_stop_at(std::size_t index, std::uint64_t now_ms, Stop& out) {
    refresh(now_ms);
    for (const auto& state : pairs_) {
        if (!state.used || !state.pin_stopped) continue;
        if (index-- != 0) continue;
        out = {state.group, state.peer, state.pin_at};
        return true;
    }
    return false;
}

// ---- Poll ----

void GroupMemberMessenger::service(std::uint64_t now_ms) {
    now_ms_ = now_ms;
    refresh(now_ms);
    // I-633: "Need assistance" first, the new ones and those on their way; the
    // radio takes one frame at a time.
    std::uint64_t first = 0;
    for (std::size_t pair = 0; pair < pairs_.size(); ++pair)
        if (urgent_for(pair)) first |= bit_of(pair);
    const auto pump_pair = [&](std::size_t pair) {
        handing_ = pair;
        pump(pair, now_ms);
        handing_.reset();
    };
    for (std::size_t pair = 0; first != 0 && pair < pairs_.size(); ++pair)
        if (first & bit_of(pair)) pump_pair(pair);
    for (const bool urgent : {true, false}) {
        for (std::size_t i = 0; i < live_.size(); ++i) {
            if (!live_[i] || ((first & bit_of(live_[i]->pair)) != 0) != urgent) continue;
            auto& live = *live_[i];
            if (!live.channel) {
                drop_live(i);
                continue;
            }
            handing_ = live.pair;
            live.channel->service(now_ms);
            handing_.reset();
            const auto failed = live.channel->take_failure();
            auto& state = pairs_[live.pair];
            if (failed && state.flight != Flight::none && state.flight_id == *failed) finish(live.pair, false);
            if (!live.channel->usable()) drop_live(i);
        }
    }
    for (std::size_t pair = 0; pair < pairs_.size(); ++pair)
        if (!(first & bit_of(pair))) pump_pair(pair);
    wipe_ended_keys(now_ms);
}

// I-314: a member board keeps an ended group's QR pair keys only while the
// admin may still need its ACK of the "group ended" roster.
void GroupMemberMessenger::wipe_ended_keys(std::uint64_t now_ms) {
    for (auto& state : pairs_) {
        if (!state.used || state.introduced || state.local_is_admin) continue;
        GroupMemberView view{};
        if (!cached_view(state.group, view) || !view.ended) continue;
        if (state.ended_seen == 0) state.ended_seen = now_ms == 0 ? 1 : now_ms;
        const auto quiet_since = std::max(state.ended_seen, state.heard_at);
        if (now_ms < quiet_since || now_ms - quiet_since < kEndedQuietMs || now_ms < state.ended_wipe_at) continue;
        state.ended_wipe_at = now_ms + kEndedQuietMs;  // a failed wipe is tried again later
        if (port_.wipe_ended_group_keys(state.group)) invalidate();
    }
}

radio::AirPriority GroupMemberMessenger::air_priority(bool data) const {
    if (!data) return radio::AirPriority::prompt;  // a confirmation
    if (!handing_ || *handing_ >= pairs_.size()) return radio::AirPriority::normal;
    const auto& state = pairs_[*handing_];
    if (state.flight == Flight::position && !state.flight_stop) return radio::AirPriority::background;
    if (state.flight != Flight::text) return radio::AirPriority::normal;
    const auto urgent = std::any_of(sent_.begin(), sent_.end(), [&](const Sent& s) {
        return s.used && s.urgent && s.group == state.group && s.number == state.flight_number;
    });
    return urgent ? radio::AirPriority::urgent : radio::AirPriority::normal;
}

bool GroupMemberMessenger::urgent_for(std::size_t pair) const {
    return pairs_[pair].used && std::any_of(sent_.begin(), sent_.end(), [&](const Sent& s) {
        return s.used && s.urgent && (s.recipients & ~(s.delivered | s.failed) & bit_of(pair)) != 0;
    });
}

bool GroupMemberMessenger::urgent_waiting() {
    for (const auto& s : sent_) {
        if (!s.used || !s.urgent) continue;
        const auto waiting = s.recipients & ~(s.delivered | s.failed);
        for (std::size_t p = 0; p < pairs_.size(); ++p) {
            const auto& state = pairs_[p];
            if (!(waiting & bit_of(p)) || !state.used) continue;
            // On its way already: it waits for the radio only between attempts.
            if (state.flight == Flight::text && state.flight_number == s.number && state.group == s.group) {
                const auto live = std::find_if(live_.begin(), live_.end(),
                                               [&](const std::optional<Live>& l) { return l && l->pair == p; });
                if (live != live_.end() && (*live)->channel && (*live)->channel->offer_due(now_ms_)) return true;
            } else if (!texts_wait(state) && (state.retry_at == 0 || now_ms_ >= state.retry_at)) {
                return true;
            }
        }
    }
    return false;
}

void GroupMemberMessenger::frame_unsent(std::uint64_t now_ms) {
    if (!taken_pair_) return;
    for (auto& live : live_)
        if (live && live->pair == *taken_pair_ && live->channel) live->channel->unsent(now_ms);
    taken_pair_.reset();
}

void GroupMemberMessenger::frame_taken(bool data) {
    queued_position_.reset();
    taken_pair_.reset();
    if (!data || !handing_ || *handing_ >= pairs_.size()) return;
    taken_pair_ = *handing_;
    const auto& state = pairs_[*handing_];
    if (state.used && state.flight == Flight::position && !state.flight_stop)
        queued_position_ = QueuedPosition{*handing_, state.group, state.peer};
}

bool GroupMemberMessenger::launch_allowed() {
    if (!queued_position_) return true;
    // Stop wins at the last moment too: a position handed to the link before
    // sharing ended (or the rule went Off, or this board left the group, or
    // the pair went) never goes. The link gives that frame up; the "stopped"
    // follows where a member may hold the last one.
    const auto& queued = *queued_position_;
    const auto& state = pairs_[queued.pair];
    GroupMemberView view{};
    const bool allowed = state.used && state.group == queued.group && state.peer == queued.peer &&
                         cached_view(queued.group, view) && !view.ended && view.rule != roster::LocationRule::off &&
                         listed(view, local_) && listed(view, queued.peer);
    if (allowed && port_.position(queued.group, now_ms_).sharing) return true;
    ++counters_.positions_dropped_at_launch;
    return false;
}

bool GroupMemberMessenger::has_work() const {
    for (const auto& pair : pairs_)
        if (pair.used && (pair.flight != Flight::none || pair.gone_queue[0] != 0)) return true;
    // D-377 part 3: a "gone" answer waiting is work; asks are not (one per
    // number per kAskIntervalMs, sent with the pair's other traffic).
    // D-377 part 2: a kept text waiting for a member not heard since its last
    // unanswered round is not work until that member is heard or its next
    // timed try is due (I-533).
    for (const auto& s : sent_) {
        if (!s.used) continue;
        const auto waiting = s.recipients & ~(s.delivered | s.failed);
        for (std::size_t p = 0; p < pairs_.size(); ++p)
            if ((waiting & bit_of(p)) && pairs_[p].used && !texts_wait(pairs_[p])) return true;
    }
    return false;
}

void GroupMemberMessenger::introduced_ending(std::size_t index) {
    if (index >= kIntroducedPairs) return;
    const auto pair = kQrPairs + index;
    for (std::size_t i = 0; i < live_.size(); ++i)
        if (live_[i] && live_[i]->pair == pair) drop_live(i);
    // The next poll reads the pair table again.
    refresh_at_ = 0;
}

bool GroupMemberMessenger::paired(std::uint64_t group, const roster::PublicKey& member) {
    refresh(now_ms_);
    return std::any_of(pairs_.begin(), pairs_.end(),
                       [&](const Pair& p) { return p.used && p.group == group && p.peer == member; });
}

void GroupMemberMessenger::reset() {
    for (auto& live : live_) live.reset();
    pairs_ = {};
    timed_pair_.reset();
    timed_free_at_ = 0;
    sent_ = {};
    have_local_ = local_readable_ = pairs_readable_ = false;
    // D-377 part 2: read the kept sent texts again (a factory reset erased them).
    kept_out_.reset();
    ended_.reset();
    sent_restored_ = false;
#if OPENTRAIL_SERVER_DIRECT
    direct_.reset();
#endif
    for (auto& a : assemblies_) sodium_memzero(&a, sizeof a);
    for (auto& n : numbers_) {
        n.owner.reset();
        n.group = 0;
    }
    for (auto& v : views_) v = {};
    refresh_at_ = 0;
    views_at_ = 0;
    handing_.reset();
    // Read the kept texts again from storage (a factory reset erased it).
    kept_.reset();
    // A position already in the radio stays refused: its pair is gone now.
}

}  // namespace opentrail::companion
