#include "opentrail/server_direct_phone.hpp"

#include <algorithm>

namespace opentrail::companion {
namespace {

ServerDirectStatus status_of(ServerDirect::Status status) {
    switch (status) {
    case ServerDirect::Status::ok: return ServerDirectStatus::ok;
    case ServerDirect::Status::uncertain: return ServerDirectStatus::uncertain;
    case ServerDirect::Status::missing: return ServerDirectStatus::missing;
    case ServerDirect::Status::refused: return ServerDirectStatus::refused;
    case ServerDirect::Status::full: return ServerDirectStatus::full;
    case ServerDirect::Status::busy:
    case ServerDirect::Status::unavailable: break;
    }
    return ServerDirectStatus::unavailable;
}

ServerDirectReason reason_of(ServerDirect::Reason reason) {
    using Reason = ServerDirect::Reason;
    switch (reason) {
    case Reason::none: return ServerDirectReason::none;
    case Reason::expired: return ServerDirectReason::expired;
    case Reason::off: return ServerDirectReason::off;
    case Reason::removed: return ServerDirectReason::removed;
    case Reason::ended: return ServerDirectReason::ended;
    case Reason::cancelled: return ServerDirectReason::cancelled;
    case Reason::restarted: return ServerDirectReason::restarted;
    }
    return ServerDirectReason::none;
}

}  // namespace

void ServerDirectPhone::service(GroupMemberMessenger* messenger, std::uint64_t now_ms) {
    if (!app_ || gateway_ || messenger == nullptr) return;
    auto* direct = messenger->direct(now_ms);
    if (direct != nullptr && direct->set_app(*app_)) app_.reset();
}

ServerDirectResult ServerDirectPhone::execute(GroupMemberMessenger* messenger, const ServerDirectCommand& command,
                                              std::uint32_t boot, std::uint64_t now_ms) {
    using Op = ServerDirectOperation;
    ServerDirectResult result{command.operation, ServerDirectStatus::refused};
    if (gateway_) return result;
    result.status = ServerDirectStatus::unavailable;
    if (messenger == nullptr) return result;
    service(messenger, now_ms);
    auto* direct = messenger->direct(now_ms);
    if (direct == nullptr) return result;

    if (command.operation == Op::read) {
        if (boot == 0) return result;
        const auto after = command.boot == boot ? command.after : 0;
        if (after >= direct->store().next_serial()) {
            result.status = ServerDirectStatus::stale;
            return result;
        }
        // The phone holds every text up to `after`; those leave the board.
        if (!direct->collect(after)) return result;
        const auto* text = direct->next_received(after);
        result.status = text ? ServerDirectStatus::ok : ServerDirectStatus::missing;
        if (!text) return result;
        result.boot = boot;
        result.serial = text->serial;
        result.group = text->chat.group;
        result.tag = text->tag;
        result.number = text->number;
        result.skipped = text->skipped;
        result.text.size = text->size;
        std::copy_n(text->text.begin(), text->size, result.text.bytes.begin());
        return result;
    }
    result.group = command.group;
    if (command.operation == Op::delivery) {
        // Also after the chat ended, so not by the pair.
        const auto* text = direct->sent_in(command.group, command.tag, command.number);
        result.status = text ? ServerDirectStatus::ok : ServerDirectStatus::missing;
        if (!text) return result;
        result.tag = command.tag;
        result.number = command.number;
        result.reason = reason_of(text->reason);
        result.delivery = text->state == ServerDirect::Text::State::waiting     ? ServerDirectDelivery::waiting
                          : text->state == ServerDirect::Text::State::delivered ? ServerDirectDelivery::delivered
                                                                                : ServerDirectDelivery::failed;
        // Its place may be used again now. A failed save only keeps it longer.
        if (text->state != ServerDirect::Text::State::waiting)
            (void)direct->reported(text->chat, command.tag, command.number);
        return result;
    }

    const auto chat = messenger->direct_with(command.group, nullptr);
    const auto info = chat ? direct->info(*chat) : std::nullopt;
    result.status = info ? ServerDirectStatus::ok : ServerDirectStatus::missing;
    if (!info) return result;
    result.tag = info->tag;
    if (command.operation == Op::state) {
        result.server = info->server;
        result.on = info->on;
        result.turned_off = info->off;
        result.can_send = info->can_send;
        result.waiting = info->waiting;
        result.number = info->last_sent;
    } else if (command.operation == Op::turn) {
        result.status = status_of(direct->turn(*chat, !command.on));
        result.on = command.on;
    } else if (command.tag != info->tag) {
        result.status = ServerDirectStatus::stale;
    } else {
        const auto sent = direct->send(*chat, command.tag, command.text.bytes.data(), command.text.size, now_ms);
        result.status = status_of(sent.status);
        result.number = sent.number;
    }
    return result;
}

}  // namespace opentrail::companion
