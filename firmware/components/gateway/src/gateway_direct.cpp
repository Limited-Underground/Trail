#include "opentrail/gateway_direct.hpp"

#include <algorithm>

#include "json_writer.hpp"

namespace opentrail::gateway {
namespace {

using companion::ServerDirect;
using Kind = DirectOutbox::Kind;
using Answer = DirectOutbox::Answer;
using TextState = ServerDirect::Text::State;

static_assert(kSendBytes == delivery::server_direct::kTextBytes);

DirectState state_name(ServerDirect::AnswerState answer) {
    using State = ServerDirect::AnswerState;
    switch (answer) {
    case State::ready:
    case State::no_room: return DirectState::ready;  // texts then wait
    case State::off: return DirectState::off;
    case State::app_cannot: return DirectState::app;
    case State::unknown: break;
    }
    return DirectState::unknown;
}

DirectReason reason_of(ServerDirect::Reason reason) {
    using Reason = ServerDirect::Reason;
    switch (reason) {
    case Reason::expired: return DirectReason::expired;
    case Reason::off: return DirectReason::off;
    case Reason::removed: return DirectReason::removed;
    case Reason::ended: return DirectReason::ended;
    case Reason::cancelled: return DirectReason::cancelled;
    case Reason::restarted: return DirectReason::restarted;
    case Reason::none: break;
    }
    return DirectReason::none;
}

DirectDelivery delivery_of(const ServerDirect::Text& text) {
    using State = DirectDelivery::State;
    return {text.state == TextState::waiting ? State::waiting
            : text.state == TextState::delivered ? State::delivered : State::failed,
            reason_of(text.reason)};
}

Code code_of(ServerDirect::Status status) {
    using Status = ServerDirect::Status;
    switch (status) {
    case Status::ok: return Code::ok;
    case Status::full: return Code::full;
    case Status::busy: return Code::busy;
    case Status::uncertain: return Code::uncertain;
    case Status::refused:
    case Status::missing: return Code::refused;  // no chat with that member now
    case Status::unavailable: break;
    }
    return Code::unavailable;
}

}  // namespace

// ---- DirectOutbox ----

DirectOutbox::Entry* DirectOutbox::due(std::uint64_t now_ms) {
    Entry* best = nullptr;
    for (auto& e : entries_) {
        if (!e.used || e.answer != Answer::none) continue;
        if (e.sent && now_ms >= e.sent_at && now_ms - e.sent_at < Outbox::kResendMs) continue;
        if (!best || e.order < best->order) best = &e;
    }
    return best;
}

void DirectOutbox::mark_sent(Entry& entry, std::uint64_t now_ms) {
    entry.sent = true;
    entry.sent_at = now_ms;
}

bool DirectOutbox::answered(std::string_view id, bool error) {
    for (auto& e : entries_)
        if (e.used && e.id_view() == id) {
            if (!error) e.answer = Answer::ack;
            else if (e.answer == Answer::none) e.answer = Answer::error;
            return true;
        }
    return false;
}

void DirectOutbox::link_lost() {
    for (auto& e : entries_) e.sent = false;
}

DirectOutbox::Entry* DirectOutbox::room(Kind kind) {
    std::size_t same = 0;
    Entry* free = nullptr;
    for (auto& e : entries_) {
        if (!e.used) free = free ? free : &e;
        else if ((e.kind == Kind::text) == (kind == Kind::text)) ++same;
    }
    return same < (kind == Kind::text ? kTexts : kEvents) ? free : nullptr;
}

void DirectOutbox::keep(Entry& place, const Entry& entry) {
    place = entry;
    place.used = true;
    place.order = next_order_++;
}

void DirectOutbox::drop_unanswered() {
    for (auto& e : entries_)
        if (e.answer == Answer::none) e = {};
}

// ---- DirectService: the link ----

void DirectService::welcomed(bool direct) {
    on_ = direct;
    unsaved_ = true;
    refused_ = {};
    if (!on_) told_ = {};
}

ServerDirect* DirectService::open() {
    auto* direct = messenger_ ? messenger_->direct(now_ms_) : nullptr;
    if (!direct || (unsaved_ && !direct->set_server(on_))) return nullptr;
    unsaved_ = false;
    return direct;
}

void DirectService::service(DirectOutbox& outbox) {
    if (!on_) outbox.drop_unanswered();
    auto* direct = open();
    if (!direct || !settle(*direct, outbox) || !on_) return;
    offer_texts(*direct, outbox);
    offer_deliveries(*direct, outbox);
    if (looked_at_ != 0 && now_ms_ - looked_at_ < kLookMs) return;
    looked_at_ = now_ms_ == 0 ? 1 : now_ms_;
    offer_changes(*direct, outbox);
}

// An entry leaves only once the board's record says the same. False after a
// failed write: the entry stays and is settled when the records are back.
bool DirectService::settle(Direct& direct, DirectOutbox& outbox) {
    for (auto& e : outbox.entries()) {
        if (!e.used || e.answer == Answer::none) continue;
        if (e.kind == Kind::text && e.answer == Answer::ack) {
            if (!direct.taken(e.chat, e.serial, e.tag, e.number)) return false;
        } else if (e.kind == Kind::text) {
            // Only an ack takes it off the board. One place per text: room.
            for (auto& r : refused_)
                if (r.until == 0 || now_ms_ >= r.until) {
                    r = {e.chat, now_ms_ + kRefusedMs};
                    break;
                }
        } else if (e.kind == Kind::delivery) {
            // An error is the last word on an event too.
            if (!direct.reported(e.chat, e.tag, e.number) && !direct.ready()) return false;
        }
        e = {};
    }
    return true;
}

// One text at a time for each chat, so they reach the server in order.
void DirectService::offer_texts(Direct& direct, DirectOutbox& outbox) {
    std::array<const Chat*, DirectOutbox::kTexts> behind{};
    std::size_t chats = 0;
    std::uint32_t after = 0;
    while (const auto* text = direct.next_received(after)) {
        after = text->serial;
        const auto& chat = text->chat;
        if (std::any_of(behind.begin(), behind.begin() + chats, [&](const Chat* c) { return *c == chat; })) continue;
        behind[chats++] = &chat;
        if (std::any_of(refused_.begin(), refused_.end(),
                        [&](const Refused& r) { return now_ms_ < r.until && r.chat == chat; }))
            continue;
        DirectOutbox::Entry entry{};
        entry.id_size = static_cast<std::uint8_t>(direct_text_id(entry.id.data(), entry.id.size(), text->tag, text->number));
        const auto& waiting = outbox.entries();
        // The same id for another member: its ack would be taken for both.
        if (std::any_of(waiting.begin(), waiting.end(), [&](const DirectOutbox::Entry& e) {
                return e.used && ((e.kind == Kind::text && e.chat == chat) || e.id_view() == entry.id_view());
            }))
            continue;
        auto* place = outbox.room(Kind::text);
        if (!place) return;
        std::array<char, kNameBytes> name{};
        const auto name_size = names_.shown(chat.group, chat.peer, now_ms_, name);
        if (name_size == 0) continue;
        entry.kind = Kind::text;
        entry.chat = chat;
        entry.serial = text->serial;
        entry.tag = text->tag;
        entry.number = text->number;
        entry.size = static_cast<std::uint16_t>(encode_direct_text(
            entry.json.data(), entry.json.size(),
            {chat.group, chat.peer, {name.data(), name_size}, text->tag, text->number, text->skipped, text->text.data(),
             text->size}));
        if (entry.size != 0) outbox.keep(*place, entry);
    }
}

std::size_t DirectService::event_id(std::array<char, kIdBytes>& out) {
    Writer w(out.data(), out.size());
    const std::uint8_t boot[] = {static_cast<std::uint8_t>(boot_ >> 24), static_cast<std::uint8_t>(boot_ >> 16),
                                 static_cast<std::uint8_t>(boot_ >> 8), static_cast<std::uint8_t>(boot_)};
    w.raw("de-");
    w.hex(boot, sizeof boot);
    w.ch('-');
    w.unsigned_number(++events_);
    return w.done();
}

void DirectService::offer_deliveries(Direct& direct, DirectOutbox& outbox) {
    for (std::size_t i = 0; i < Direct::Store::kTexts; ++i) {
        const auto& text = direct.store().sent(i);
        if ((text.state != TextState::delivered && text.state != TextState::failed) || text.reported) continue;
        const auto& waiting = outbox.entries();
        if (std::any_of(waiting.begin(), waiting.end(), [&](const DirectOutbox::Entry& e) {
                return e.used && e.kind == Kind::delivery && e.chat == text.chat && e.tag == text.tag &&
                       e.number == text.number;
            }))
            continue;
        auto* place = outbox.room(Kind::delivery);
        if (!place) return;
        DirectOutbox::Entry entry{};
        entry.kind = Kind::delivery;
        entry.chat = text.chat;
        entry.tag = text.tag;
        entry.number = text.number;
        entry.id_size = static_cast<std::uint8_t>(event_id(entry.id));
        entry.size = static_cast<std::uint16_t>(encode_direct_delivery(entry.json.data(), entry.json.size(),
                                                                       entry.id_view(), text.chat.group, text.chat.peer,
                                                                       text.tag, text.number, delivery_of(text)));
        if (entry.size != 0) outbox.keep(*place, entry);
    }
}

// The first look at a member only remembers it: the server reads the states
// after every welcome. One event at a time for each member, so the last one it
// gets is the present state.
void DirectService::offer_changes(Direct& direct, DirectOutbox& outbox) {
    std::array<bool, Direct::kPlaces> seen{};
    for (std::size_t i = 0; i < Direct::kPlaces; ++i) {
        const auto chat = messenger_->direct_member_at(i);
        if (!chat) continue;
        const auto info = direct.info(*chat);
        const auto state = info ? state_name(info->answer) : DirectState::unknown;
        auto told = std::find_if(told_.begin(), told_.end(), [&](const Told& t) {
            return t.used && t.group == chat->group && t.member == chat->peer;
        });
        if (told == told_.end()) {
            told = std::find_if(told_.begin(), told_.end(), [](const Told& t) { return !t.used; });
            if (told == told_.end()) continue;  // a place comes free below
            *told = {true, chat->group, chat->peer, state};
        }
        seen[static_cast<std::size_t>(told - told_.begin())] = true;
        if (told->state == state) continue;
        const auto& waiting = outbox.entries();
        if (std::any_of(waiting.begin(), waiting.end(), [&](const DirectOutbox::Entry& e) {
                return e.used && e.kind == Kind::changed && e.chat.group == chat->group && e.chat.peer == chat->peer;
            }))
            continue;
        auto* place = outbox.room(Kind::changed);
        if (!place) continue;
        DirectOutbox::Entry entry{};
        entry.kind = Kind::changed;
        entry.chat = *chat;
        entry.id_size = static_cast<std::uint8_t>(event_id(entry.id));
        entry.size = static_cast<std::uint16_t>(encode_direct_changed(entry.json.data(), entry.json.size(),
                                                                      entry.id_view(), chat->group, chat->peer, state));
        if (entry.size == 0) continue;
        outbox.keep(*place, entry);
        told->state = state;
    }
    for (std::size_t i = 0; i < told_.size(); ++i)
        if (!seen[i]) told_[i] = {};
}

// ---- DirectService: the commands ----

std::optional<DirectState> DirectService::state_of(std::uint64_t group, const MemberKey& member) {
    if (!on_) return std::nullopt;
    auto* direct = open();
    const auto chat = direct ? messenger_->direct_with(group, &member) : std::nullopt;
    const auto info = chat ? direct->info(*chat) : std::nullopt;
    return info ? state_name(info->answer) : DirectState::unknown;
}

Code DirectService::may_forget(std::uint64_t group) {
    auto* direct = open();
    if (!direct) return Code::unavailable;
    // The last word of a server counts, also after a restart and while its link
    // is away: it will come for them.
    return direct->store().board().server_on && direct->holds_received(group) ? Code::busy : Code::ok;
}

Code DirectService::send(std::uint64_t group, const MemberKey& member, std::uint32_t chat, std::string_view text,
                         std::uint32_t& number) {
    auto* direct = open();
    if (!direct) return Code::unavailable;
    const auto with = messenger_->direct_with(group, &member);
    if (!with || chat == 0) return Code::refused;
    const auto sent = direct->send(*with, chat, reinterpret_cast<const std::uint8_t*>(text.data()), text.size(), now_ms_);
    number = sent.number;
    return code_of(sent.status);
}

Code DirectService::delivery(std::uint64_t group, const MemberKey& member, std::uint32_t chat, std::uint32_t number,
                             DirectDelivery& out) {
    auto* direct = open();
    if (!direct) return Code::unavailable;
    const auto* text = direct->sent_to(group, member, chat, number);
    if (!text) return Code::not_found;
    out = delivery_of(*text);
    return Code::ok;
}

Code DirectService::cancel(std::uint64_t group, const MemberKey& member, std::uint32_t chat, std::uint32_t number,
                           DirectDelivery& out) {
    auto* direct = open();
    if (!direct) return Code::unavailable;
    const auto* text = direct->sent_to(group, member, chat, number);
    if (!text) return Code::not_found;
    const Chat with = text->chat;
    if (const auto status = direct->cancel(with, chat, number); status != Direct::Status::ok) return code_of(status);
    text = direct->sent_to(group, member, chat, number);
    if (!text) return Code::uncertain;
    out = delivery_of(*text);
    return Code::ok;
}

Code DirectService::status(std::uint64_t group, const MemberKey& member, DirectStatus& out) {
    out = {};
    auto* direct = open();
    if (!direct) return Code::unavailable;
    const auto chat = messenger_->direct_with(group, &member);
    const auto info = chat ? direct->info(*chat) : std::nullopt;
    if (info) out = {state_name(info->answer), info->tag, info->last_sent, info->waiting};
    return Code::ok;
}

Code DirectService::check(std::uint64_t group, const MemberKey& member, DirectState& out) {
    out = DirectState::unknown;
    auto* direct = open();
    if (!direct) return Code::unavailable;
    const auto chat = messenger_->direct_with(group, &member);
    if (!chat) return Code::unavailable;  // the two boards have no keys yet
    const auto status = direct->check(*chat, now_ms_);
    if (status == Direct::Status::missing) return Code::unavailable;
    if (const auto info = direct->info(*chat)) out = state_name(info->answer);
    return code_of(status);
}

}  // namespace opentrail::gateway
