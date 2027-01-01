#include "opentrail/repeater_relay.hpp"

#include <algorithm>
#include <cstring>

namespace opentrail::delivery {

const char* RepeaterRelay::name(Result result) {
    static constexpr const char* kNames[kResults] = {
        "passed_on", "not_relay", "other_version", "malformed", "already_passed", "other_repeater",
        "unknown_sender", "unknown_recipient", "copy", "too_often", "sender_limit", "total_limit", "check_limit", "queue_full",
        "bad_signature"};
    const auto i = static_cast<std::size_t>(result);
    return i < kResults ? kNames[i] : "?";
}

bool RepeaterRelay::serve(const relay::PublicKey& device) {
    if (served_count_ == served_.size() || relay::alias4(device) == 0) return false;
    for (std::size_t i = 0; i < served_count_; ++i)
        if (relay::alias4(served_[i].key) == relay::alias4(device)) return false;
    served_[served_count_++].key = device;
    return true;
}

RepeaterRelay::Device* RepeaterRelay::find(const relay::View& view, bool sender) {
    const auto wanted = sender ? view.sender : view.recipient;
    for (std::size_t i = 0; i < served_count_; ++i) {
        const auto& key = served_[i].key;
        if (relay::alias4(key) != wanted) continue;
        // A message names eight bytes of each key.
        if (view.kind == relay::Kind::message &&
            relay::alias8(key) != (sender ? view.packet.sender : view.packet.recipient)) return nullptr;
        return &served_[i];
    }
    return nullptr;
}

RepeaterRelay::Result RepeaterRelay::on_frame(radio::ByteView frame, std::uint64_t now_ms) {
    latest_ms_ = std::max(latest_ms_, now_ms);
    const auto result = decide(frame, latest_ms_);
    ++counters_.heard;
    ++counters_.by_result[static_cast<std::size_t>(result)];
    return result;
}

RepeaterRelay::Result RepeaterRelay::decide(radio::ByteView frame, std::uint64_t now) {
    relay::View view{};
    switch (relay::parse(frame, view)) {
    case relay::Error::none: break;
    case relay::Error::not_relay: return Result::not_relay;
    case relay::Error::other_version: return Result::other_version;
    case relay::Error::malformed: return Result::malformed;
    }
    if (view.passed_on) return Result::already_passed;
    if (view.kind == relay::Kind::announcement || view.repeater != id_) return Result::other_repeater;
    auto* sender = find(view, true);
    if (!sender) return Result::unknown_sender;
    if (!find(view, false)) return Result::unknown_recipient;

    std::uint64_t mark = 0;
    std::memcpy(&mark, view.signature.data, sizeof(mark));
    Seen* seen = nullptr;
    for (auto& s : seen_)
        if (s.passes && s.mark == mark) { seen = &s; break; }
    if (seen && now - seen->at_ms < kCopyMs) return Result::copy;
    const auto passes = view.kind == relay::Kind::renewal ? kMaximumRenewalPasses : kMaximumPasses;
    if (seen && seen->passes >= passes) return Result::too_often;
    if (!sender->allowance.room(now, kSenderBurst, kSenderEveryMs)) return Result::sender_limit;
    if (!total_.room(now, kTotalBurst, kTotalEveryMs)) return Result::total_limit;
    if (queued_ == queue_.size()) return Result::queue_full;
    if (!checks_.room(now, kCheckBurst, kCheckEveryMs)) return Result::check_limit;

    checks_.spend(now, kCheckEveryMs);
    const auto started = clock_ ? clock_() : 0;
    const bool valid = relay::signature_valid(view, sender->key);
    ++counters_.signature_checks;
    if (clock_) {
        counters_.check_last_us = static_cast<std::uint32_t>(std::max<std::int64_t>(0, clock_() - started));
        counters_.check_most_us = std::max(counters_.check_most_us, counters_.check_last_us);
    }
    if (!valid) return Result::bad_signature;

    sender->allowance.spend(now, kSenderEveryMs);
    total_.spend(now, kTotalEveryMs);
    if (!seen) {
        seen = &seen_[next_seen_];
        next_seen_ = (next_seen_ + 1) % seen_.size();
        *seen = {mark, now, 0, false};
    }
    seen->at_ms = now;
    ++seen->passes;
    auto& place = queue_[queued_++];
    std::memcpy(place.bytes.data(), frame.data, frame.size);
    place.bytes[3] |= relay::kPassedOn;
    place.size = frame.size;
    place.at_ms = now;
    place.message = view.kind == relay::Kind::message && !view.packet.ack ? mark : 0;
    return Result::passed_on;
}

void RepeaterRelay::drop_front() {
    if (!queued_) return;
    std::move(queue_.begin() + 1, queue_.begin() + static_cast<std::ptrdiff_t>(queued_), queue_.begin());
    --queued_;
}

radio::ByteView RepeaterRelay::next(std::uint64_t now_ms) {
    latest_ms_ = std::max(latest_ms_, now_ms);
    const auto now = latest_ms_;
    if (offered_ == Offered::frame) return {queue_[0].bytes.data(), queue_[0].size};
    while (queued_ && now - queue_[0].at_ms >= kQueueAgeMs) {
        drop_front();
        ++counters_.expired;
    }
    if (queued_) {
        offered_ = Offered::frame;
        return {queue_[0].bytes.data(), queue_[0].size};
    }
    offered_ = Offered::none;
    if (now < next_announcement_ms_ || announced_ == UINT32_MAX) return {};
    std::array<relay::PublicKey, relay::kMaximumServed> keys{};
    for (std::size_t i = 0; i < served_count_; ++i) keys[i] = served_[i].key;
    const auto size = relay::build_announcement(id_, announced_ + 1, keys.data(), served_count_,
                                                announcement_.data(), announcement_.size());
    if (!size) return {};
    offered_ = Offered::announcement;
    return {announcement_.data(), size};
}

void RepeaterRelay::sent(std::uint64_t now_ms) {
    latest_ms_ = std::max(latest_ms_, now_ms);
    if (offered_ == Offered::frame) {
        for (auto& s : seen_) {
            if (!queue_[0].message || !s.passes || s.mark != queue_[0].message) continue;
            if (!s.counted) ++counters_.messages;
            s.counted = true;
            break;
        }
        drop_front();
        ++counters_.sent;
    } else if (offered_ == Offered::announcement) {
        ++announced_;
        next_announcement_ms_ = latest_ms_ + (announced_ < 3 ? kAnnounceSoonMs : kAnnounceMs);
    }
    offered_ = Offered::none;
}

void RepeaterRelay::not_sent() {
    if (offered_ == Offered::frame) {
        drop_front();  // never tried again here: its sender does that
        ++counters_.not_sent;
    } else if (offered_ == Offered::announcement) {
        next_announcement_ms_ = latest_ms_ + kAnnounceSoonMs;
    }
    offered_ = Offered::none;
}

}  // namespace opentrail::delivery
