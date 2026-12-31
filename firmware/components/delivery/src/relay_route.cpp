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
    const unsigned earlier = tag_of(packet, tag) && tag == out_ ? copies_ : 0;
    if (earlier == 0) return 0;
    return earlier == 1 || find(contact) ? repeater : 0;
}

bool RelayRoute::answer_waits(radio::ByteView packet, std::uint64_t now_ms) const {
    relay::PacketFacts facts{};
    return relay::parse_packet(packet, facts) && facts.ack && answer_relayed_ && facts.message_id == answers_id_ &&
           now_ms < answer_from_ms_;
}

void RelayRoute::sent(radio::ByteView packet) {
    relay::PacketFacts facts{};
    Tag tag{};
    if (!relay::parse_packet(packet, facts) || facts.ack || !tag_of(packet, tag)) return;
    if (tag != out_) {
        out_ = tag;
        copies_ = 0;
    }
    if (copies_ != UINT8_MAX) ++copies_;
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
    if (!fresh) return;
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

}  // namespace opentrail::delivery
