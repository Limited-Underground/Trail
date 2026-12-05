#include "opentrail/group_introduced_pairs.hpp"

#include <algorithm>
#include <cstring>

#include <sodium/crypto_hash_sha256.h>
#include <sodium/crypto_kdf_hkdf_sha256.h>
#include <sodium/crypto_scalarmult_curve25519.h>
#include <sodium/utils.h>

namespace opentrail::companion {
namespace {

namespace roster = identity::roster;
namespace wire = introduced_wire;
using RecordsError = persistence::GroupPairRecordsError;
using RosterError = roster::DurableRosterError;

constexpr char kKeysInfo[] = "OpenTrail introduced group pair keys v1";
constexpr char kTagInfo[] = "OpenTrail introduced group pair activated v1";

void put_be(std::uint8_t* out, std::size_t size, std::uint64_t value) {
    for (std::size_t i = size; i > 0; --i) {
        out[i - 1] = static_cast<std::uint8_t>(value);
        value >>= 8U;
    }
}

std::uint64_t get_be(const std::uint8_t* in, std::size_t size) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < size; ++i) value = (value << 8U) | in[i];
    return value;
}

template <std::size_t Size>
const std::uint8_t* take(const std::uint8_t* in, std::array<std::uint8_t, Size>& out) {
    std::copy_n(in, Size, out.begin());
    return in + Size;
}

template <std::size_t Size>
std::uint8_t* put(std::uint8_t* out, const std::array<std::uint8_t, Size>& in) {
    return std::copy(in.begin(), in.end(), out);
}

template <std::size_t Size>
bool zero(const std::array<std::uint8_t, Size>& value) {
    return std::all_of(value.begin(), value.end(), [](std::uint8_t b) { return b == 0; });
}

std::array<std::uint8_t, wire::kPrefixBytes> prefix(const roster::Fingerprint& fingerprint) {
    std::array<std::uint8_t, wire::kPrefixBytes> out{};
    std::copy_n(fingerprint.begin(), out.size(), out.begin());
    return out;
}

std::size_t index_of(const roster::Roster& held, const roster::PublicKey& key) {
    for (std::size_t i = 0; i < held.member_count; ++i)
        if (held.members[i].key == key) return i;
    return roster::kMaximumMembers;
}

// A fresh X25519 ephemeral from the board's random source.
template <class Port>
bool ephemeral(Port& port, std::array<std::uint8_t, 32>& secret, roster::Ephemeral& out) {
    if (!port.random(secret.data(), secret.size())) return false;
    return crypto_scalarmult_curve25519_base(out.data(), secret.data()) == 0 && !zero(out);
}

}  // namespace

GroupIntroducedPairs::GroupIntroducedPairs(IntroducedPairsPort& port, radio::RadioTransport& radio)
    : port_(port), radio_(radio), random_(port) {}

GroupIntroducedPairs::~GroupIntroducedPairs() { reset(); }

// ---- Groups and peers ----

void GroupIntroducedPairs::forget_binding(Peer& peer) {
    peer.stage = Stage::none;
    peer.binding = 0;
    peer.epoch = 0;
    peer.initiator = false;
    peer.lanes_started = false;
    peer.activate_until = peer.resend_at = 0;
    sodium_memzero(peer.transmit.data(), peer.transmit.size());
    sodium_memzero(peer.receive.data(), peer.receive.size());
    sodium_memzero(peer.tag.data(), peer.tag.size());
    peer.transcript = {};
    peer.reply_signature = {};
    peer.confirm_signature = {};
}

void GroupIntroducedPairs::end_link(Group& group, std::size_t index) {
    auto& peer = group.peers[index];
    if (peer.stage == Stage::committed && ending_) ending_(ending_context_, link_index(group, index));
    forget_binding(peer);
}

void GroupIntroducedPairs::drop_peer(Group& group, std::size_t index) {
    auto& peer = group.peers[index];
    if (!peer.used) return;
    end_link(group, index);
    release(peer.records);
    sodium_memzero(peer.own_secret.data(), peer.own_secret.size());
    for (auto& answer : peer.answers) sodium_memzero(&answer, sizeof answer);
    peer.used = peer.own = peer.hydrated = peer.failed = peer.peer_newer = false;
    peer.key = {};
    peer.fingerprint = {};
    peer.added = 0;
    peer.retry_at = peer.own_started = peer.own_sent = peer.next_start = 0;
    peer.gap = kStartGapMs;
    peer.start_frame = {};
    peer.own_ephemeral = {};
}

void GroupIntroducedPairs::drop_group(std::size_t slot) {
    auto& held = groups_[slot];
    if (!held) return;
    for (std::size_t i = 0; i < kPeers; ++i) drop_peer(*held, i);
    held.reset();
}

void GroupIntroducedPairs::reset() {
    for (std::size_t slot = 0; slot < kGroups; ++slot) drop_group(slot);
    for (auto& holder : holders_) holder.reset();
    index_.reset();
    for (auto& out : outbox_) out = {};
    sodium_memzero(roster_scratch_.data(), roster_scratch_.size());
    have_local_ = false;
    reload_at_ = 0;
    calm_ = false;
}

GroupIntroducedPairs::Group* GroupIntroducedPairs::group_for(std::uint64_t id) {
    for (auto& held : groups_)
        if (held && held->active && held->id == id) return &*held;
    return nullptr;
}

GroupIntroducedPairs::Peer* GroupIntroducedPairs::peer_for(
    Group& group, const std::array<std::uint8_t, wire::kPrefixBytes>& sender, std::size_t& index) {
    for (std::size_t i = 0; i < kPeers; ++i) {
        auto& peer = group.peers[i];
        if (peer.used && prefix(peer.fingerprint) == sender) {
            index = i;
            return &peer;
        }
    }
    return nullptr;
}

persistence::GroupPairRecords* GroupIntroducedPairs::hold(Group& group, Peer& peer) {
    // One records owner holds one binding; a new binding needs a new owner.
    // The GroupState already holds this peer's imported history.
    auto free = std::find_if(holders_.begin(), holders_.end(), [](const auto& h) { return !h.has_value(); });
    if (free == holders_.end()) return nullptr;  // not reached: one holder more than peers
    return &free->emplace(port_.pair_records(), *group.roster, *group.state, peer.key, peer.fingerprint);
}

void GroupIntroducedPairs::release(persistence::GroupPairRecords*& records) {
    if (!records) return;
    for (auto& holder : holders_)
        if (holder && &*holder == records) holder.reset();
    records = nullptr;
}

void GroupIntroducedPairs::adopt(Group& group, Peer& peer, persistence::GroupPairRecords* staged) {
    if (peer.records == staged) return;
    end_link(group, static_cast<std::size_t>(&peer - group.peers.data()));
    release(peer.records);
    peer.records = staged;
}

void GroupIntroducedPairs::calm(Peer& peer, std::uint64_t now_ms) {
    peer.gap = kStartGapMs;
    // A start already waiting out a longer gap comes sooner.
    const auto base = peer.own ? peer.own_started + roster::kPairLifetimeMs : now_ms;
    peer.next_start = std::min(peer.next_start, base + kStartGapMs);
}

std::uint64_t GroupIntroducedPairs::start_gap(std::size_t index) const {
    if (index >= kLinks) return 0;
    const auto& held = groups_[index / kPeers];
    return held ? held->peers[index % kPeers].gap : 0;
}

bool GroupIntroducedPairs::add_peer(Group& group, Peer& peer, std::uint64_t now_ms) {
    peer.records = hold(group, peer);
    if (!peer.records) return false;
    auto& records = *peer.records;
    persistence::GroupPairHistory history{};
    auto result = records.history(history);
    if (result == RecordsError::unavailable) {
        // No pair index entry yet for this peer: make its records (empty history).
        result = records.provision();
        if (result == RecordsError::none) result = records.history(history);
    }
    if (result == RecordsError::none) result = records.hydrate(port_.crypto());
    if (result != RecordsError::none) {
        ++counters_.storage_errors;
        release(peer.records);
        peer.failed = true;
        peer.retry_at = now_ms + kFailureRetryMs;
        return false;
    }
    peer.hydrated = true;
    peer.failed = false;
    return true;
}

void GroupIntroducedPairs::sync_peers(Group& group, std::uint64_t now_ms) {
    const auto& state = group.state->roster();
    const auto& held = state.roster();
    const auto self = index_of(held, local_);
    if (self == roster::kMaximumMembers) {
        for (std::size_t i = 0; i < kPeers; ++i) drop_peer(group, i);
        return;
    }
    if (held.members[self].added_in != group.local_added) {
        // This board was added again (or read for the first time): which
        // member is newer, and so who starts, is decided again for every peer.
        for (std::size_t i = 0; i < kPeers; ++i) drop_peer(group, i);
        group.local_added = held.members[self].added_in;
    }
    // A member removed, or removed and added again, ends its pair (the
    // GroupState already ended its record when the roster was applied).
    for (std::size_t i = 0; i < kPeers; ++i) {
        auto& peer = group.peers[i];
        if (!peer.used) continue;
        const auto at = index_of(held, peer.key);
        if (at == roster::kMaximumMembers || held.members[at].added_in != peer.added ||
            held.members[at].role == roster::Role::admin)
            drop_peer(group, i);
    }
    for (std::size_t m = 0; m < held.member_count; ++m) {
        const auto& member = held.members[m];
        if (member.role == roster::Role::admin || member.key == local_) continue;
        const bool known = std::any_of(group.peers.begin(), group.peers.end(),
                                       [&](const Peer& p) { return p.used && p.key == member.key; });
        if (known) continue;
        auto free = std::find_if(group.peers.begin(), group.peers.end(), [](const Peer& p) { return !p.used; });
        if (free == group.peers.end()) break;
        free->used = true;
        free->key = member.key;
        free->fingerprint = state.fingerprints()[m];
        free->added = member.added_in;
        free->peer_newer = member.added_in > group.local_added;
        // A restarted board rekeys; the one with the higher fingerprint waits
        // a little first so two restarted boards rarely cross.
        free->next_start = now_ms + (local_fingerprint_ < free->fingerprint ? 0 : kRekeyDelayMs);
    }
    for (auto& peer : group.peers) {
        if (!peer.used) continue;
        // A newer member: nothing is stored or answered for it before this
        // board's person taps to accept it (the roster owner refuses its
        // records until then). A tap the group owner stored reaches the live
        // state here.
        bool consented = !peer.peer_newer || state.accepted(peer.key);
        if (!consented && group.roster->accepted(peer.key)) consented = group.state->accept_member(peer.key);
        if (consented && !peer.hydrated && now_ms >= peer.retry_at) add_peer(group, peer, now_ms);
    }
}

void GroupIntroducedPairs::open_group(std::size_t slot, const roster::DurableRosterSlot& found, std::uint64_t now_ms) {
    auto& group = groups_[slot].emplace();
    group.slot = slot;
    group.id = found.group_id;
    group.admin = found.admin;
    group.minimum_version = found.minimum_version;
    if (!port_.crypto().fingerprint(found.admin, group.admin_fingerprint)) return;
    auto& owner = group.roster.emplace(port_.rosters(), *index_, port_.crypto(), found.admin, found.group_id,
                                       found.local, found.minimum_version);
    if (owner.reopen() != RosterError::none) return;
    roster::DurableRosterSnapshot snapshot{};
    if (owner.snapshot(snapshot, roster_scratch_.data(), roster_scratch_.size()) != RosterError::none ||
        snapshot.state != roster::State::active)
        return;
    auto& live = group.state.emplace(roster::PairHistoryMode::durable);
    if (!live.initialize(found.admin, found.group_id, found.local, found.minimum_version) ||
        owner.hydrate_group(live) != RosterError::none) {
        group.state.reset();
        return;
    }
    group.digest = snapshot.digest;
    group.version = snapshot.version;
    group.active = true;
    ++counters_.groups_loaded;
    sync_peers(group, now_ms);
}

void GroupIntroducedPairs::refresh_group(Group& group, std::uint64_t now_ms) {
    roster::DurableRosterSnapshot snapshot{};
    auto& owner = *group.roster;
    auto result = owner.snapshot(snapshot, roster_scratch_.data(), roster_scratch_.size());
    if (result == RosterError::not_ready || result == RosterError::invalid_record) {
        // The group owner wrote the record (a new roster, a tap): read it again.
        if (owner.reopen() == RosterError::none)
            result = owner.snapshot(snapshot, roster_scratch_.data(), roster_scratch_.size());
    }
    if (result != RosterError::none || snapshot.state != roster::State::active) {
        // Ended, distrusted, left or unreadable: no introduced pairs in it.
        drop_group(group.slot);
        return;
    }
    if (snapshot.digest != group.digest) {
        const auto outcome = group.state->offer(roster_scratch_.data(), snapshot.bytes, port_.crypto());
        if (outcome != roster::Outcome::accepted && outcome != roster::Outcome::duplicate) {
            // The live state no longer follows the store: start it again.
            drop_group(group.slot);
            return;
        }
        group.digest = snapshot.digest;
        group.version = snapshot.version;
        // Attempts made under the old roster cannot finish (GroupState
        // dropped them); a committed pair of an unaffected member stays.
        for (std::size_t i = 0; i < kPeers; ++i) {
            auto& peer = group.peers[i];
            if (!peer.used) continue;
            const auto status = group.state->pair_status(peer.key);
            if (peer.stage == Stage::activating && (!status || status->binding != roster::PairStep::activation_possible))
                forget_binding(peer);
            if (!status || status->step != roster::PairStep::awaiting_reply) peer.own = false;
            calm(peer, now_ms);
        }
    }
    sync_peers(group, now_ms);
}

void GroupIntroducedPairs::sync(std::uint64_t now_ms) {
    if (reload_at_ != 0 && now_ms < reload_at_) return;
    reload_at_ = now_ms + kReloadMs;
    roster::PublicKey local{};
    if (!port_.local(local) || local == roster::PublicKey{}) return;
    if (!have_local_ || local != local_) {
        reset();
        reload_at_ = now_ms + kReloadMs;
        if (!port_.crypto().fingerprint(local, local_fingerprint_)) return;
        local_ = local;
        have_local_ = true;
    }
    if (!have_boot_) {
        have_boot_ = port_.random(boot_.data(), boot_.size()) && !zero(boot_);
        if (!have_boot_) return;
    }
    if (!index_) {
        auto& index = index_.emplace(port_.catalog(), local_fingerprint_);
        // No catalog yet means no group: nothing to pair.
        if (index.reopen() != persistence::GroupPairIndexError::none) {
            index_.reset();
            return;
        }
    }
    for (std::size_t slot = 0; slot < kGroups; ++slot) {
        roster::DurableRosterSlot found{};
        const bool member = roster::DurableGroupRoster::inspect_slot(port_.rosters(), slot, found) ==
                                RosterError::none &&
                            found.local == local_ && found.admin != local_ && found.group_id != 0;
        auto& held = groups_[slot];
        if (held && (!member || held->id != found.group_id || held->admin != found.admin)) drop_group(slot);
        if (!member) continue;
        if (!held) {
            open_group(slot, found, now_ms);
        } else if (held->active) {
            refresh_group(*held, now_ms);
        } else {
            // Not active when last read: try again from the start.
            drop_group(slot);
            open_group(slot, found, now_ms);
        }
    }
    if (calm_) {
        // A tap or a stored roster: every unanswered start goes back to the shortest gap.
        calm_ = false;
        for (auto& g : groups_)
            if (g)
                for (auto& peer : g->peers)
                    if (peer.used) calm(peer, now_ms);
    }
}

// ---- Keys ----

bool GroupIntroducedPairs::derive(Peer& peer, const roster::VerifiedPairBinding& proof, const Secret& secret) {
    const bool initiator = proof.local_role() == roster::PairRole::initiator;
    const auto& theirs = initiator ? proof.reply().responder_ephemeral : proof.start().initiator_ephemeral;
    std::array<std::uint8_t, roster::kBindingBytes> bytes{};
    std::array<std::uint8_t, 32> shared{}, prk{}, transcript{};
    std::array<std::uint8_t, 96> material{};
    bool ok = roster::binding_bytes(proof.start(), proof.reply(), bytes.data(), bytes.size()) == bytes.size() &&
              crypto_hash_sha256(transcript.data(), bytes.data(), bytes.size()) == 0 &&
              crypto_scalarmult_curve25519(shared.data(), secret.data(), theirs.data()) == 0 && !zero(shared) &&
              crypto_kdf_hkdf_sha256_extract(prk.data(), transcript.data(), transcript.size(), shared.data(),
                                             shared.size()) == 0 &&
              crypto_kdf_hkdf_sha256_expand(material.data(), material.size(), kKeysInfo, sizeof(kKeysInfo) - 1,
                                            prk.data()) == 0;
    Tag tag{};
    if (ok) {
        ok = crypto_kdf_hkdf_sha256_expand(tag.data(), tag.size(), kTagInfo, sizeof(kTagInfo) - 1,
                                           material.data() + 64) == 0;
    }
    if (ok) {
        peer.initiator = initiator;
        peer.binding = proof.id();
        peer.epoch = proof.epoch();
        std::copy(transcript.begin(), transcript.end(), peer.transcript.begin());
        std::copy_n(material.begin() + (initiator ? 0 : 32), 32, peer.transmit.begin());
        std::copy_n(material.begin() + (initiator ? 32 : 0), 32, peer.receive.begin());
        peer.tag = tag;
        peer.reply_signature = proof.reply().signature;
        peer.confirm_signature = proof.initiator_binding_signature();
        peer.lanes_started = false;
    }
    sodium_memzero(shared.data(), shared.size());
    sodium_memzero(prk.data(), prk.size());
    sodium_memzero(material.data(), material.size());
    sodium_memzero(tag.data(), tag.size());
    return ok;
}

bool GroupIntroducedPairs::commit(Group& group, Peer& peer) {
    if (group.state->pair_commit(peer.key, peer.binding) != roster::PairOutcome::ok ||
        peer.records->commit() != RecordsError::none) {
        ++counters_.storage_errors;
        forget_binding(peer);
        return false;
    }
    peer.stage = Stage::committed;
    peer.gap = kStartGapMs;
    ++counters_.committed;
    return true;
}

// ---- Frames ----

std::size_t GroupIntroducedPairs::header(std::uint8_t* out, wire::Kind kind, const Group& group, const Peer& peer,
                                         std::uint32_t epoch) const {
    auto* at = put(out, wire::kMagic);
    *at++ = wire::kVersion;
    *at++ = static_cast<std::uint8_t>(kind);
    put_be(at, 8, group.id);
    at += 8;
    at = put(at, prefix(local_fingerprint_));
    at = put(at, prefix(peer.fingerprint));
    put_be(at, 4, epoch);
    return wire::kHeaderBytes;
}

void GroupIntroducedPairs::queue(const std::uint8_t* bytes, std::size_t size) {
    if (size == 0 || size > wire::kMaximumFrameBytes) return;
    // The same frame already waiting is not queued twice.
    for (const auto& out : outbox_)
        if (out.used && out.size == size && std::equal(bytes, bytes + size, out.bytes.begin())) return;
    auto free = std::find_if(outbox_.begin(), outbox_.end(), [](const Outgoing& o) { return !o.used; });
    if (free == outbox_.end()) {
        // Full: the oldest waiting frame goes (each is repeated anyway).
        std::rotate(outbox_.begin(), outbox_.begin() + 1, outbox_.end());
        free = outbox_.end() - 1;
        ++counters_.frames_dropped;
    }
    free->used = true;
    free->size = static_cast<std::uint8_t>(size);
    std::copy_n(bytes, size, free->bytes.begin());
}

void GroupIntroducedPairs::pump(std::uint64_t now_ms) {
    auto& head = outbox_.front();
    if (!head.used) return;
    if (!radio_.send({head.bytes.data(), head.size}, now_ms).accepted()) return;
    ++counters_.frames_sent;
    std::rotate(outbox_.begin(), outbox_.begin() + 1, outbox_.end());
    outbox_.back() = {};
}

void GroupIntroducedPairs::send_reply(const Group& group, const Peer& peer, std::uint32_t epoch,
                                      const roster::PairReply& reply) {
    std::array<std::uint8_t, wire::kReplyBytes> frame{};
    auto* at = frame.data() + header(frame.data(), wire::Kind::reply, group, peer, epoch);
    at = put(at, reply.responder_ephemeral);
    at = put(at, reply.responder_challenge);
    at = put(at, reply.responder_boot);
    put(at, reply.signature);
    queue(frame.data(), frame.size());
}

void GroupIntroducedPairs::send_confirm(const Group& group, const Peer& peer) {
    std::array<std::uint8_t, wire::kConfirmBytes> frame{};
    put(frame.data() + header(frame.data(), wire::Kind::confirm, group, peer, peer.epoch), peer.confirm_signature);
    queue(frame.data(), frame.size());
}

void GroupIntroducedPairs::send_activated(const Group& group, const Peer& peer) {
    std::array<std::uint8_t, wire::kActivatedBytes> frame{};
    put(frame.data() + header(frame.data(), wire::Kind::activated, group, peer, peer.epoch), peer.tag);
    queue(frame.data(), frame.size());
}

bool GroupIntroducedPairs::on_receive(const std::uint8_t* frame, std::size_t size, std::uint64_t now_ms) {
    if (!frame || size < wire::kHeaderBytes || !std::equal(wire::kMagic.begin(), wire::kMagic.end(), frame))
        return false;
    sync(now_ms);
    Header h{};
    const auto kind = frame[5];
    if (frame[4] != wire::kVersion || kind < 1 || kind > 4) return true;
    h.kind = static_cast<wire::Kind>(kind);
    h.group = get_be(frame + 6, 8);
    std::copy_n(frame + 14, wire::kPrefixBytes, h.sender.begin());
    std::copy_n(frame + 22, wire::kPrefixBytes, h.recipient.begin());
    h.epoch = static_cast<std::uint32_t>(get_be(frame + 30, 4));
    const std::size_t expected = h.kind == wire::Kind::start ? wire::kStartBytes
                               : h.kind == wire::Kind::reply ? wire::kReplyBytes
                               : h.kind == wire::Kind::confirm ? wire::kConfirmBytes
                                                               : wire::kActivatedBytes;
    if (size != expected || !have_local_ || h.recipient != prefix(local_fingerprint_)) return true;
    auto* group = group_for(h.group);
    std::size_t index = 0;
    auto* peer = group ? peer_for(*group, h.sender, index) : nullptr;
    // Heard from this member: an unanswered start of ours goes back to the shortest gap.
    if (peer) calm(*peer, now_ms);
    // Only a member of this board's roster, with its records in place.
    if (!peer || !peer->hydrated || !group->state) {
        ++counters_.refused;
        return true;
    }
    const auto* body = frame + wire::kHeaderBytes;
    switch (h.kind) {
    case wire::Kind::start: on_start(*group, *peer, h, body, now_ms); break;
    case wire::Kind::reply: on_reply(*group, *peer, h, body, now_ms); break;
    case wire::Kind::confirm: on_confirm(*group, *peer, h, body, now_ms); break;
    case wire::Kind::activated: on_activated(*group, *peer, h, body); break;
    }
    return true;
}

void GroupIntroducedPairs::on_start(Group& group, Peer& peer, const Header& h, const std::uint8_t* body,
                                    std::uint64_t now_ms) {
    const auto* signer = port_.signer();
    if (!signer || signer->public_key() != local_) return;
    roster::PairStart start{};
    const auto purpose = body[0];
    if (purpose != static_cast<std::uint8_t>(roster::PairPurpose::introduce) &&
        purpose != static_cast<std::uint8_t>(roster::PairPurpose::rekey)) {
        ++counters_.refused;
        return;
    }
    start.purpose = static_cast<roster::PairPurpose>(purpose);
    start.group = {group.admin_fingerprint, group.id};
    start.roster_version = static_cast<std::uint32_t>(get_be(body + 1, 4));
    const auto* at = take(body + 5, start.roster_digest);
    start.lifetime_ms = static_cast<std::uint32_t>(get_be(at, 4));
    at += 4;
    at = take(at, start.initiator_ephemeral);
    at = take(at, start.initiator_challenge);
    at = take(at, start.initiator_boot);
    take(at, start.signature);
    start.epoch = h.epoch;
    start.initiator = peer.fingerprint;
    start.responder = local_fingerprint_;

    Secret secret{};
    roster::Ephemeral mine{};
    if (!ephemeral(port_, secret, mine)) {
        sodium_memzero(secret.data(), secret.size());
        return;
    }
    roster::PairReply reply{};
    // A start answered under a committed binding needs a new records owner;
    // the old link keeps working until the new binding verifies, unless the
    // owner swap would end it now (then the peer is restarting anyway).
    auto* records = peer.records;
    persistence::GroupPairRecords* staged = nullptr;
    if (peer.stage != Stage::none) {
        // The records owner of a live binding cannot stage another one: a
        // repeat of an answered start is answered by GroupState from memory.
        // Answer through a second owner of the same records; the committed
        // owner keeps the lanes of the current binding until the new one
        // verifies (design: the board that did not restart keeps its pair).
        records = staged = hold(group, peer);
        if (!records) return;
    }
    const auto result = records->answer(start, mine, boot_, now_ms, port_.crypto(), *signer, random_, reply);
    release(staged);
    if (result != RecordsError::none) {
        sodium_memzero(secret.data(), secret.size());
        ++counters_.refused;
        return;
    }
    if (reply.responder_ephemeral == mine) {
        // A new answer: keep its secret for the confirm (one per pending slot).
        auto slot = std::find_if(peer.answers.begin(), peer.answers.end(), [](const Answer& a) { return !a.live; });
        if (slot == peer.answers.end())
            slot = std::min_element(peer.answers.begin(), peer.answers.end(),
                                    [](const Answer& a, const Answer& b) { return a.at < b.at; });
        sodium_memzero(&*slot, sizeof *slot);
        slot->live = true;
        slot->ephemeral = mine;
        slot->secret = secret;
        slot->at = now_ms;
        ++counters_.replies;
    }
    sodium_memzero(secret.data(), secret.size());
    // Answering a start drops this board's own unanswered start (GroupState).
    const auto status = group.state->pair_status(peer.key);
    if (!status || status->step != roster::PairStep::awaiting_reply) peer.own = false;
    send_reply(group, peer, h.epoch, reply);
}

void GroupIntroducedPairs::on_reply(Group& group, Peer& peer, const Header& h, const std::uint8_t* body,
                                    std::uint64_t now_ms) {
    roster::PairReply reply{};
    auto* at = take(body, reply.responder_ephemeral);
    at = take(at, reply.responder_challenge);
    at = take(at, reply.responder_boot);
    take(at, reply.signature);
    if (!peer.own) {
        // The confirm was lost: the peer repeats its reply.
        if (peer.stage != Stage::none && peer.initiator && h.epoch == peer.epoch &&
            reply.signature == peer.reply_signature)
            send_confirm(group, peer);
        return;
    }
    const auto* signer = port_.signer();
    if (!signer || signer->public_key() != local_) return;
    roster::PairConfirm confirm{};
    std::optional<roster::VerifiedPairBinding> proof;
    // Checked in a spare owner: a forged or stale reply leaves a committed
    // link and its owner as they are.
    auto* records = hold(group, peer);
    if (!records) return;
    const auto result = records->finish_reply(reply, now_ms, port_.crypto(), *signer, confirm, proof);
    if (result == RecordsError::none && proof) {
        adopt(group, peer, records);
    } else if (result == RecordsError::storage_failure) {
        adopt(group, peer, records);  // the stored records moved on: the old owner no longer matches
    } else {
        release(records);
    }
    if (result != RecordsError::none || !proof) {
        if (result == RecordsError::storage_failure) ++counters_.storage_errors;
        ++counters_.refused;
        // Refused replies (forged, stale) leave the own start running.
        const auto status = group.state->pair_status(peer.key);
        if (!status || status->step != roster::PairStep::awaiting_reply) peer.own = false;
        return;
    }
    peer.own = false;
    const bool keyed = derive(peer, *proof, peer.own_secret);
    sodium_memzero(peer.own_secret.data(), peer.own_secret.size());
    if (!keyed || group.state->pair_activation_possible(peer.key, proof->id()) != roster::PairOutcome::ok ||
        records->mark_activation_possible() != RecordsError::none) {
        ++counters_.storage_errors;
        forget_binding(peer);
        return;
    }
    peer.stage = Stage::activating;
    peer.activate_until = now_ms + roster::kPairLifetimeMs;
    peer.resend_at = now_ms + kResendMs;
    ++counters_.confirms;
    send_confirm(group, peer);
}

void GroupIntroducedPairs::on_confirm(Group& group, Peer& peer, const Header& h, const std::uint8_t* body,
                                      std::uint64_t now_ms) {
    roster::PairConfirm confirm{};
    take(body, confirm.signature);
    if (peer.stage == Stage::committed && !peer.initiator && h.epoch == peer.epoch &&
        confirm.signature == peer.confirm_signature) {
        // The tag was lost: the initiator repeats its confirm.
        send_activated(group, peer);
        return;
    }
    if (!std::any_of(peer.answers.begin(), peer.answers.end(), [](const Answer& a) { return a.live; })) return;
    std::optional<roster::VerifiedPairBinding> proof;
    // The signature is checked in a spare owner first: the board keeps its
    // committed pair (and its owner) until the new binding verifies.
    auto* records = hold(group, peer);
    if (!records) return;
    const auto result = records->finish_confirm(confirm, now_ms, port_.crypto(), proof);
    if (result == RecordsError::none && proof) {
        adopt(group, peer, records);
    } else if (result == RecordsError::storage_failure) {
        adopt(group, peer, records);  // the stored records moved on: the old owner no longer matches
    } else {
        release(records);
    }
    if (result != RecordsError::none || !proof) {
        if (result == RecordsError::storage_failure) ++counters_.storage_errors;
        ++counters_.refused;
        return;
    }
    const auto answer = std::find_if(peer.answers.begin(), peer.answers.end(), [&](const Answer& a) {
        return a.live && a.ephemeral == proof->reply().responder_ephemeral;
    });
    const bool keyed = answer != peer.answers.end() && derive(peer, *proof, answer->secret);
    for (auto& a : peer.answers) sodium_memzero(&a, sizeof a);
    // The confirm is the initiator's signature over the whole binding, this
    // board's fresh challenge included: authenticated peer activation.
    if (!keyed || group.state->pair_activation_possible(peer.key, proof->id()) != roster::PairOutcome::ok ||
        records->mark_activation_possible() != RecordsError::none) {
        ++counters_.storage_errors;
        forget_binding(peer);
        return;
    }
    if (!commit(group, peer)) return;
    send_activated(group, peer);
}

void GroupIntroducedPairs::on_activated(Group& group, Peer& peer, const Header& h, const std::uint8_t* body) {
    if (peer.stage != Stage::activating || !peer.initiator || h.epoch != peer.epoch) return;
    Tag tag{};
    take(body, tag);
    if (sodium_memcmp(tag.data(), peer.tag.data(), tag.size()) != 0) {
        ++counters_.refused;
        return;
    }
    ++counters_.activations;
    (void)commit(group, peer);
}

// ---- Poll ----

void GroupIntroducedPairs::begin_start(Group& group, Peer& peer, std::uint64_t now_ms) {
    const auto* signer = port_.signer();
    if (!signer || signer->public_key() != local_) return;
    roster::PairStart start{};
    if (!ephemeral(port_, peer.own_secret, peer.own_ephemeral)) return;
    const auto outcome = group.state->pair_start(peer.key, peer.own_ephemeral, boot_, now_ms, *signer, random_, start);
    if (outcome != roster::PairOutcome::ok) {
        sodium_memzero(peer.own_secret.data(), peer.own_secret.size());
        if (outcome == roster::PairOutcome::epoch_exhausted || outcome == roster::PairOutcome::crypto_failure)
            ++counters_.refused;
        peer.next_start = now_ms + kStartGapMs;
        return;
    }
    auto* at = peer.start_frame.data() + header(peer.start_frame.data(), wire::Kind::start, group, peer, start.epoch);
    *at++ = static_cast<std::uint8_t>(start.purpose);
    put_be(at, 4, start.roster_version);
    at = put(at + 4, start.roster_digest);
    put_be(at, 4, start.lifetime_ms);
    at = put(at + 4, start.initiator_ephemeral);
    at = put(at, start.initiator_challenge);
    at = put(at, start.initiator_boot);
    put(at, start.signature);
    peer.own = true;
    peer.own_started = peer.own_sent = now_ms;
    // Unanswered, the next start waits `gap`; the one after that twice as long.
    peer.next_start = now_ms + start.lifetime_ms + peer.gap;
    peer.gap = std::min(peer.gap * 2, kMaximumStartGapMs);
    ++counters_.starts;
    queue(peer.start_frame.data(), peer.start_frame.size());
}

void GroupIntroducedPairs::serve_peer(Group& group, std::size_t index, std::uint64_t now_ms) {
    auto& peer = group.peers[index];
    if (!peer.used || !peer.hydrated) return;
    const auto status = group.state->pair_status(peer.key);
    if (!status) return;
    if (peer.stage == Stage::committed) {
        // Still the binding this board committed (a roster change or a newer
        // binding ends it).
        if (status->binding != roster::PairStep::committed || status->binding_id != peer.binding) end_link(group, index);
        else return;
    }
    if (peer.stage == Stage::activating) {
        if (status->binding != roster::PairStep::activation_possible || status->binding_id != peer.binding ||
            now_ms >= peer.activate_until) {
            // No tag in time: never resumed; the next start is a rekey.
            forget_binding(peer);
            peer.next_start = now_ms;
        } else {
            if (now_ms >= peer.resend_at) {
                peer.resend_at = now_ms + kResendMs;
                send_confirm(group, peer);
            }
            return;
        }
    }
    for (auto& answer : peer.answers)
        if (answer.live && now_ms >= answer.at + roster::kPairLifetimeMs) sodium_memzero(&answer, sizeof answer);
    if (peer.own) {
        if (status->step != roster::PairStep::awaiting_reply || now_ms >= peer.own_started + roster::kPairLifetimeMs) {
            peer.own = false;
            sodium_memzero(peer.own_secret.data(), peer.own_secret.size());
        } else {
            if (now_ms >= peer.own_sent + kResendMs) {
                peer.own_sent = now_ms;
                queue(peer.start_frame.data(), peer.start_frame.size());
            }
            return;
        }
    }
    // The newer member starts the first handshake; after that either side
    // rekeys (D-059).
    if (status->next_purpose == roster::PairPurpose::introduce && peer.peer_newer) return;
    if (now_ms < peer.next_start) return;
    begin_start(group, peer, now_ms);
}

void GroupIntroducedPairs::service(std::uint64_t now_ms) {
    sync(now_ms);
    for (auto& held : groups_) {
        if (!held || !held->active || !held->state) continue;
        for (std::size_t i = 0; i < kPeers; ++i) {
            // A roster change in an earlier peer's step may end the group.
            if (!held || !held->active) break;
            serve_peer(*held, i, now_ms);
        }
    }
    pump(now_ms);
}

// ---- Messenger and app ----

bool GroupIntroducedPairs::link(std::size_t index, Link& out, bool lanes) {
    if (index >= kLinks) return false;
    auto& held = groups_[index / kPeers];
    if (!held || !held->active) return false;
    auto& peer = held->peers[index % kPeers];
    if (!peer.used || peer.stage != Stage::committed || !peer.records) return false;
    out = {};
    if (lanes) {
        using Lane = persistence::GroupPairLane;
        out.lanes = {peer.records->storage(Lane::data_tx), peer.records->storage(Lane::ack_tx),
                     peer.records->storage(Lane::data_rx), peer.records->storage(Lane::ack_rx),
                     !peer.lanes_started, !peer.lanes_started};
        if (!out.lanes.data_tx || !out.lanes.ack_tx || !out.lanes.data_rx || !out.lanes.ack_rx) return false;
    }
    out.group = held->id;
    out.peer = peer.key;
    out.admin = held->admin;
    out.epoch = peer.epoch;
    out.transaction = peer.transcript;
    out.transmit = peer.transmit;
    out.receive = peer.receive;
    out.local_is_initiator = peer.initiator;
    return true;
}

void GroupIntroducedPairs::link_opened(std::size_t index, const roster::Digest& transaction) {
    if (index >= kLinks) return;
    auto& held = groups_[index / kPeers];
    if (!held) return;
    auto& peer = held->peers[index % kPeers];
    if (peer.used && peer.stage == Stage::committed && peer.transcript == transaction) peer.lanes_started = true;
}

IntroducedPairState GroupIntroducedPairs::state(std::uint64_t group, const roster::PublicKey& member) {
    auto* held = group_for(group);
    if (!held || !held->state) return IntroducedPairState::none;
    for (auto& peer : held->peers) {
        if (!peer.used || peer.key != member) continue;
        if (peer.stage == Stage::committed) return IntroducedPairState::connected;
        if (peer.failed) return IntroducedPairState::failed;
        const auto status = held->state->pair_status(peer.key);
        const bool history = status && status->history;
        if (peer.peer_newer && !history && !held->state->roster().accepted(peer.key))
            return IntroducedPairState::needs_your_ok;
        if (peer.own || peer.stage == Stage::activating ||
            std::any_of(peer.answers.begin(), peer.answers.end(), [](const Answer& a) { return a.live; }))
            return IntroducedPairState::connecting;
        return IntroducedPairState::waiting;
    }
    return IntroducedPairState::none;
}

}  // namespace opentrail::companion
