#include "opentrail/relay_route.hpp"

#include <algorithm>
#include <cstring>

namespace opentrail::delivery {
namespace {
bool within(std::uint64_t at, std::uint64_t now, std::uint64_t window) { return now >= at && now - at < window; }
}  // namespace

bool RelayRoute::tag_of(radio::ByteView packet, Tag& out) {
    if (!packet.data || packet.size < relay::kPacketMinimumBytes) return false;
    std::memcpy(out.data(), packet.data + packet.size - out.size(), out.size());
    return true;
}

bool RelayRoute::on_announcement(radio::ByteView frame, std::uint64_t now_ms) {
    relay::View view{};
    if (relay::parse(frame, view) != relay::Error::none || view.kind != relay::Kind::announcement) return false;
    if (own_ == relay::PublicKey{}) return true;
    if (!relay::names(view, own_)) {
        // The repeater in use no longer serves this board.
        relay::View kept{};
        if (announcement_bytes_ && relay::parse({announcement_.data(), announcement_bytes_}, kept) == relay::Error::none &&
            kept.repeater == view.repeater && view.number > kept.number) announcement_bytes_ = 0;
        return true;
    }
    relay::View kept{};
    if (announcement_bytes_ && within(announced_ms_, now_ms, kPresentMs) &&
        relay::parse({announcement_.data(), announcement_bytes_}, kept) == relay::Error::none) {
        // An old announcement of the same repeater, sent again by someone.
        if (kept.repeater == view.repeater && view.number <= kept.number) return true;
    }
    std::copy_n(frame.data, frame.size, announcement_.begin());
    announcement_bytes_ = frame.size;
    announced_ms_ = now_ms;
    return true;
}

std::uint32_t RelayRoute::repeater_for(const relay::PublicKey& contact, std::uint64_t now_ms) const {
    relay::View view{};
    if (!announcement_bytes_ || !within(announced_ms_, now_ms, kPresentMs) ||
        relay::parse({announcement_.data(), announcement_bytes_}, view) != relay::Error::none ||
        !relay::names(view, contact)) return 0;
    return view.repeater;
}

const RelayRoute::Contact* RelayRoute::find(const relay::PublicKey& key) const {
    for (const auto& c : contacts_) if (c.used && c.key == key) return &c;
    return nullptr;
}

RelayRoute::Contact& RelayRoute::place(const relay::PublicKey& key) {
    auto* oldest = &contacts_[0];
    for (auto& c : contacts_) {
        if (c.used && c.key == key) return c;
        if (oldest->used && (!c.used || c.at_ms < oldest->at_ms)) oldest = &c;
    }
    *oldest = {};
    oldest->key = key;
    oldest->used = true;
    return *oldest;
}

bool RelayRoute::via_repeater(const relay::PublicKey& contact, std::uint64_t now_ms) const {
    const auto* c = find(contact);
    return c && now_ms < c->via_until_ms;
}

std::uint32_t RelayRoute::choose(const relay::PublicKey& contact, radio::ByteView packet,
                                 std::uint64_t now_ms) const {
    relay::PacketFacts facts{};
    if (!relay::parse_packet(packet, facts)) return 0;
    const auto repeater = repeater_for(contact, now_ms);
    if (!repeater) return 0;
    if (facts.ack) return answer_relayed_ && facts.message_id == answers_id_ ? repeater : 0;
    if (via_repeater(contact, now_ms)) return repeater;
    Tag tag{};
    const unsigned earlier = tag_of(packet, tag) && data_.any && tag == data_.tag ? data_.count : 0;
    if (earlier == 0) return 0;
    return earlier == 1 || find(contact) ? repeater : 0;
}

bool RelayRoute::answer_waits(radio::ByteView packet, std::uint64_t now_ms) const {
    relay::PacketFacts facts{};
    return relay::parse_packet(packet, facts) && facts.ack && answer_relayed_ && facts.message_id == answers_id_ &&
           now_ms < answer_from_ms_;
}

bool RelayRoute::copy_waits(const relay::PublicKey& contact, radio::ByteView packet, std::uint64_t now_ms) const {
    Tag tag{};
    return data_.any && data_.relayed && within(data_.relayed_ms, now_ms, kRelayedGapMs) && tag_of(packet, tag) &&
           tag == data_.tag && choose(contact, packet, now_ms) != 0;
}

RelayRoute::Copies& RelayRoute::begin_copy(Copies& of, const Tag& tag, bool relayed) {
    last_ = &of;
    before_ = of;
    last_relayed_ = relayed;
    if (!of.any || tag != of.tag) {
        of = {};
        of.tag = tag;
        of.any = true;
    }
    return of;
}

void RelayRoute::sent(radio::ByteView packet, bool relayed, std::uint64_t now_ms) {
    last_ = nullptr;
    relay::PacketFacts facts{};
    Tag tag{};
    if (!relay::parse_packet(packet, facts) || facts.ack || !tag_of(packet, tag)) return;
    auto& copies = begin_copy(data_, tag, relayed);
    if (copies.count != UINT8_MAX) ++copies.count;
    if (!relayed) return;
    copies.relayed = true;
    copies.relayed_ms = now_ms;
}

void RelayRoute::leaves(std::uint64_t now_ms) {
    if (last_ && last_relayed_) last_->relayed_ms = now_ms;
}

void RelayRoute::not_sent() {
    if (last_) *last_ = before_;
    last_ = nullptr;
}

bool RelayRoute::is_copy(radio::ByteView packet, std::uint64_t now_ms) const {
    Tag tag{};
    return in_any_ && tag_of(packet, tag) && tag == in_ && within(in_ms_, now_ms, kCopyMs);
}

void RelayRoute::taken(const relay::PublicKey& contact, radio::ByteView packet, Came came, bool fresh,
                       std::uint64_t now_ms) {
    relay::PacketFacts facts{};
    Tag tag{};
    if (!relay::parse_packet(packet, facts) || !tag_of(packet, tag)) return;
    in_ = tag;
    in_ms_ = now_ms;
    in_any_ = true;
    if (!facts.ack) {
        answers_id_ = facts.message_id;
        answer_relayed_ = came != Came::direct;
        answer_from_ms_ = now_ms + (came == Came::relay_form ? kAnswerWaitMs : 0);
    }
    if (fresh) reached(contact, came, now_ms);
}

// A new frame of this contact proves which way it is reached.
void RelayRoute::reached(const relay::PublicKey& contact, Came came, std::uint64_t now_ms) {
    if (came == Came::direct) {
        for (auto& c : contacts_) if (c.used && c.key == contact) c.via_until_ms = 0;
        return;
    }
    auto& c = place(contact);  // it reads the relay form
    c.at_ms = now_ms;
    if (came == Came::relay_form) c.via_until_ms = 0;  // heard from the contact itself
    // Not longer with every frame: direct has its turn again.
    else if (now_ms >= c.via_until_ms) c.via_until_ms = now_ms + kViaRepeaterMs;
}

// A renewal frame ends in its sender's signature.
bool RelayRoute::renewal_tag(radio::ByteView frame, Tag& out) {
    if (!frame.data || frame.size < relay::kSignatureBytes) return false;
    std::memcpy(out.data(), frame.data + frame.size - relay::kSignatureBytes, out.size());
    return true;
}

RelayRoute::Way RelayRoute::choose_renewal(const relay::PublicKey& contact, radio::ByteView frame,
                                           std::uint64_t now_ms) const {
    Tag tag{};
    const auto repeater = repeater_for(contact, now_ms);
    if (!repeater || !renewal_tag(frame, tag)) return {};
    if (now_ms < renewal_from_ms_) return {true, 0};
    const bool again = renewal_.any && tag == renewal_.tag;
    const bool soon = again && renewal_.relayed && within(renewal_.relayed_ms, now_ms, kRelayedGapMs);
    if (via_repeater(contact, now_ms)) {
        if (again && renewal_.count >= kRelayedRenewals) return {};
        return soon ? Way{true, 0} : Way{false, repeater};
    }
    if (!again || renewal_.count || soon) return {};
    return {false, repeater};
}

void RelayRoute::renewal_sent(radio::ByteView frame, bool relayed, std::uint64_t now_ms) {
    last_ = nullptr;
    Tag tag{};
    if (!renewal_tag(frame, tag)) return;
    auto& copies = begin_copy(renewal_, tag, relayed);
    if (!relayed) {
        copies.count = 0;
        return;
    }
    if (copies.count != UINT8_MAX) ++copies.count;
    copies.relayed = true;
    copies.relayed_ms = now_ms;
}

bool RelayRoute::is_renewal_copy(radio::ByteView frame, Came came, std::uint64_t now_ms) const {
    Tag tag{};
    return came == Came::through_repeater && renewal_heard_any_ && renewal_tag(frame, tag) &&
           tag == renewal_heard_ && within(renewal_heard_ms_, now_ms, kCopyMs);
}

void RelayRoute::renewal_taken(const relay::PublicKey& contact, radio::ByteView frame, Came came,
                               std::uint64_t now_ms) {
    Tag tag{};
    if (!renewal_tag(frame, tag)) return;
    if (came == Came::relay_form) {
        renewal_heard_ = tag;
        renewal_heard_ms_ = now_ms;
        renewal_heard_any_ = true;
        renewal_from_ms_ = now_ms + kAnswerWaitMs;
    }
    if (tag == renewal_in_) return;  // a repeat proves nothing
    renewal_in_ = tag;
    reached(contact, came, now_ms);
}

}  // namespace opentrail::delivery
