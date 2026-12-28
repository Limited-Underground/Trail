#include "opentrail/companion_direct_configuration.hpp"
#include "opentrail/companion_enrollment_role.hpp"

#include <algorithm>

namespace opentrail::companion {
namespace {

using Op = DirectConfigurationOperation;
using Status = DirectConfigurationStatus;
using State = DirectConfigurationState;
using Identity = std::array<std::uint8_t, kDirectConfigurationIdentityBytes>;

constexpr std::size_t kHeader = kDirectConfigurationHeaderBytes;
constexpr std::size_t kId = kDirectConfigurationIdentityBytes;
constexpr std::size_t kBeginBytes = kHeader + 5;
constexpr std::size_t kSlotBytes = kHeader + 1;
constexpr std::size_t kPeerBytes = kHeader + kId;
constexpr std::size_t kBindingBytes = kHeader + 2 * kId;
constexpr std::size_t kTextHeaderBytes = kHeader + 16;  // slot, 3 reserved, generation, message id
constexpr std::size_t kReadResultBytes = kHeader + 12 + 2 * kId;
constexpr std::size_t kBlockedResultBytes = kHeader + 4 + kId;
constexpr std::size_t kDeliveryBytes = kTextHeaderBytes;
// I-213: received ok adds the sender's message id before the text.
constexpr std::size_t kReceivedHeaderBytes = kTextHeaderBytes + 4;
constexpr std::size_t kLocationResultBytes = kHeader + 24;
constexpr std::size_t kAttempt = kDirectConfigurationAttemptBytes;
constexpr std::size_t kRejectBytes = kHeader + kAttempt;
constexpr std::size_t kApproveBytes = kHeader + kAttempt + 4 + 2 * kId;
constexpr std::size_t kApprovalResultBytes = kHeader + kAttempt + 8 + 3 * kId;
// D-271 checkpoint 2.
constexpr std::size_t kSearchBytes = kHeader + 4;
constexpr std::size_t kAskBytes = kHeader + 24;
constexpr std::size_t kAnswerBytes = kHeader + 8;
constexpr std::size_t kHeardResultBytes = kHeader + 48;
constexpr std::size_t kOutgoingResultBytes = kHeader + 4;
constexpr std::size_t kRequestResultBytes = kHeader + 28;
constexpr std::size_t kStartResultBytes = kHeader + 32;
// D-295.
constexpr std::size_t kContactsOnlyBytes = kHeader + 4;
constexpr std::uint32_t kRequestWindowMs = 300000;   // D-110: the human wait
constexpr std::uint32_t kPairingWindowMs = 120000;   // OD-6: the machine exchange
static_assert(kApprovalResultBytes == kConfigurationPayloadBytes);
// D-288: a pin is current to 2.5 sharing intervals (12.5 min), gone at 4 (20 min).
constexpr std::uint32_t kLocationStaleSeconds = 750;
constexpr std::uint32_t kLocationRemoveSeconds = 1200;
static_assert(kLocationResultBytes == 32);
static_assert(kReceivedHeaderBytes + kDirectConfigurationMaxTextBytes <= kConfigurationPayloadBytes);
static_assert(kReadResultBytes <= kConfigurationPayloadBytes);
// D-287: the read's name fills the rest of the payload exactly.
static_assert(kReadResultBytes + kDirectConfigurationPeerNameBytes == kConfigurationPayloadBytes);
constexpr std::size_t kReadNameOffset = 12 + 2 * kId;

template<class T> void put(std::uint8_t* out, T value) {
    for (std::size_t i = 0; i < sizeof(T); ++i) out[i] = static_cast<std::uint8_t>(value >> (8 * i));
}
template<class T> T get(const std::uint8_t* in) {
    T value = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i) value |= static_cast<T>(static_cast<T>(in[i]) << (8 * i));
    return value;
}

bool nonzero(const Identity& value) { return value != Identity{}; }
bool binding_valid(const DirectConfigurationBinding& b) { return nonzero(b.peer) && nonzero(b.scope); }
bool zero(const std::uint8_t* in, std::size_t size) {
    return std::all_of(in, in + size, [](std::uint8_t v) { return v == 0; });
}
bool known_op(std::uint8_t value) { return value >= 1 && value <= static_cast<std::uint8_t>(Op::send_first); }

// A claimed name: 1..max bytes of well-formed UTF-8 without controls, zero
// padded to its field. The board applies the stricter discovery name rules.
bool name_valid(const std::uint8_t* bytes, std::size_t size, std::size_t max, std::size_t field) {
    if (size == 0 || size > max || !zero(bytes + size, field - size)) return false;
    std::size_t i = 0;
    while (i < size) {
        const auto first = bytes[i++];
        std::size_t more = 0;
        std::uint32_t c = 0, minimum = 0;
        if (first < 0x80) { c = first; }
        else if (first >= 0xc2 && first <= 0xdf) { c = first & 0x1fU; more = 1; minimum = 0x80; }
        else if (first >= 0xe0 && first <= 0xef) { c = first & 0x0fU; more = 2; minimum = 0x800; }
        else if (first >= 0xf0 && first <= 0xf4) { c = first & 0x07U; more = 3; minimum = 0x10000; }
        else return false;
        if (more > size - i) return false;
        for (std::size_t k = 0; k < more; ++k) {
            const auto next = bytes[i++];
            if ((next & 0xc0U) != 0x80U) return false;
            c = (c << 6U) | (next & 0x3fU);
        }
        if (c < minimum || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff) || c < 0x20 || (c >= 0x7f && c <= 0x9f))
            return false;
    }
    return true;
}
bool any(const std::uint8_t* in, std::size_t size) { return !zero(in, size); }
bool discovery_name_valid(const DirectConfigurationDiscovery& d, std::size_t max) {
    return name_valid(d.name.data(), d.name_size, max, d.name.size());
}
void write_commitment(std::uint8_t* out, const DirectConfigurationDiscovery& d) {
    std::copy(d.probe.begin(), d.probe.end(), out);
    std::copy(d.salt.begin(), d.salt.end(), out + 4);
    std::copy(d.token.begin(), d.token.end(), out + 12);
}
void read_commitment(const std::uint8_t* in, DirectConfigurationDiscovery& d) {
    std::copy_n(in, 4, d.probe.begin());
    std::copy_n(in + 4, 8, d.salt.begin());
    std::copy_n(in + 12, 10, d.token.begin());
}
bool attempt_valid(const DirectConfigurationApproval& a) {
    return std::any_of(a.attempt.begin(), a.attempt.end(), [](std::uint8_t v) { return v != 0; });
}
bool kind_valid(std::uint8_t kind) { return kind >= 1 && kind <= kDirectConfigurationApprovalKindMax; }
// approve names an open slot exactly: attempt, kind and a peer (value may be zero).
bool approve_valid(const DirectConfigurationApproval& a) {
    return attempt_valid(a) && kind_valid(a.kind) && nonzero(a.peer) && a.remaining_ms == 0 && !nonzero(a.local);
}
bool reject_valid(const DirectConfigurationApproval& a) {
    return attempt_valid(a) && a.kind == 0 && a.remaining_ms == 0 && !nonzero(a.local) && !nonzero(a.peer) &&
           !nonzero(a.value);
}
bool view_valid(const DirectConfigurationApproval& a) {
    return attempt_valid(a) && kind_valid(a.kind) && nonzero(a.local) && nonzero(a.peer) && a.local != a.peer &&
           a.remaining_ms != 0 && a.remaining_ms <= kDirectConfigurationApprovalWindowMs;
}
void write_approval(std::uint8_t* out, const DirectConfigurationApproval& a, bool view) {
    std::copy(a.attempt.begin(), a.attempt.end(), out);
    out[kAttempt] = a.kind;
    auto* keys = out + kAttempt + 4;
    if (view) {
        put(keys, a.remaining_ms);
        keys += 4;
        std::copy(a.local.begin(), a.local.end(), keys);
        keys += kId;
    }
    std::copy(a.peer.begin(), a.peer.end(), keys);
    std::copy(a.value.begin(), a.value.end(), keys + kId);
}
DirectConfigurationApproval read_approval(const std::uint8_t* in, bool view) {
    DirectConfigurationApproval a{};
    std::copy_n(in, kAttempt, a.attempt.begin());
    a.kind = in[kAttempt];
    const auto* keys = in + kAttempt + 4;
    if (view) {
        a.remaining_ms = get<std::uint32_t>(keys);
        keys += 4;
        std::copy_n(keys, kId, a.local.begin());
        keys += kId;
    }
    std::copy_n(keys, kId, a.peer.begin());
    std::copy_n(keys + kId, kId, a.value.begin());
    return a;
}
bool binding_op(Op op) {
    return op == Op::accept || op == Op::finish || op == Op::end || op == Op::block || op == Op::end_chat ||
           op == Op::reopen;
}
bool event_op(Op op) { return op == Op::received || op == Op::delivery || op == Op::location; }
// The phone's text message ids (the board's own frames use the top bit).
bool text_id(std::uint32_t id) { return id != 0 && id < kDirectConfigurationTextIdLimit; }

// A held position: a current conversation, a valid E4 coordinate, an age below
// removal and a pin state that matches the age.
bool location_valid(const DirectConfigurationLocation& l) {
    return l.slot < kDirectConfigurationConversations && l.generation != 0 &&
           l.age_seconds < kLocationRemoveSeconds && l.current == (l.age_seconds < kLocationStaleSeconds) &&
           l.latitude_e4 >= -900000 && l.latitude_e4 <= 900000 &&
           l.longitude_e4 >= -1800000 && l.longitude_e4 <= 1800000;
}

void write_binding(std::uint8_t* out, const DirectConfigurationBinding& b) {
    std::copy(b.peer.begin(), b.peer.end(), out);
    std::copy(b.scope.begin(), b.scope.end(), out + kId);
}
DirectConfigurationBinding read_binding(const std::uint8_t* in) {
    DirectConfigurationBinding b{};
    std::copy_n(in, kId, b.peer.begin());
    std::copy_n(in + kId, kId, b.scope.begin());
    return b;
}

bool header_valid(const std::uint8_t* b, std::size_t size) {
    return b != nullptr && size >= kHeader && size <= kConfigurationPayloadBytes &&
           b[0] == 'O' && b[1] == 'T' && b[2] == 'D' && b[3] == 'C' && b[4] == 1 &&
           known_op(b[5]) && b[7] == 0;
}

bool text_valid(const DirectConfigurationText& t) {
    return t.slot < kDirectConfigurationConversations && t.generation != 0 &&
           t.size >= 1 && t.size <= kDirectConfigurationMaxTextBytes &&
           std::all_of(t.bytes.begin() + t.size, t.bytes.end(), [](std::uint8_t v) { return v == 0; });
}

// I-213: a received text names the sender's message id.
bool received_valid(const DirectConfigurationText& t) { return text_valid(t) && text_id(t.sender_id); }

// A poll names a conversation and its generation and carries no text.
bool poll_valid(const DirectConfigurationText& t) {
    return t.slot < kDirectConfigurationConversations && t.generation != 0 && t.size == 0 &&
           std::all_of(t.bytes.begin(), t.bytes.end(), [](std::uint8_t v) { return v == 0; });
}

void write_text_header(std::uint8_t* out, const DirectConfigurationText& t) {
    out[0] = t.slot;
    put(out + 4, t.generation);
    put(out + 12, t.message_id);
}

DirectConfigurationText read_text(const std::uint8_t* in, std::size_t size) {
    DirectConfigurationText t{};
    t.slot = in[0];
    t.generation = get<std::uint64_t>(in + 4);
    t.message_id = get<std::uint32_t>(in + 12);
    t.size = static_cast<std::uint8_t>(size);
    std::copy_n(in + 16, size, t.bytes.begin());
    return t;
}

std::size_t command_size(const DirectConfigurationCommand& c) {
    switch (c.operation) {
    case Op::begin:
        // Roles 1 start, 2 join; 3 and 4 the same for a people-nearby start (D-271).
        return c.role >= 1 && c.role <= 4 && c.code >= kCompanionPairingCodeMin &&
               c.code <= kCompanionPairingCodeMax ? kBeginBytes : 0;
    case Op::review: case Op::decline: return kHeader;
    case Op::accept: case Op::finish: case Op::end: case Op::block: case Op::end_chat: case Op::reopen:
        return binding_valid(c.binding) ? kBindingBytes : 0;
    case Op::unblock: case Op::forget: case Op::again: case Op::block_key:
        return nonzero(c.binding.peer) && !nonzero(c.binding.scope) ? kPeerBytes : 0;
    case Op::contacts_only: return c.contacts_only <= 2 ? kContactsOnlyBytes : 0;
    case Op::read: return c.slot < kDirectConfigurationConversations ? kSlotBytes : 0;
    case Op::read_blocked: return c.slot < kDirectConfigurationBlocked ? kSlotBytes : 0;
    case Op::send: case Op::send_first: return text_valid(c.text) ? kTextHeaderBytes + c.text.size : 0;
    case Op::received:
        return poll_valid(c.text) ? kTextHeaderBytes : 0;
    case Op::delivery:
        return poll_valid(c.text) && c.text.message_id != 0 ? kTextHeaderBytes : 0;
    case Op::location:
        return poll_valid(c.text) && c.text.message_id == 0 ? kTextHeaderBytes : 0;
    case Op::collected:
        return poll_valid(c.text) && text_id(c.text.message_id) ? kTextHeaderBytes : 0;
    case Op::approval: return kHeader;
    case Op::approve: return approve_valid(c.approval) ? kApproveBytes : 0;
    case Op::reject: return reject_valid(c.approval) ? kRejectBytes : 0;
    case Op::search: return c.discovery.action == 1 || c.discovery.action == 2 ? kSearchBytes : 0;
    case Op::heard: return c.discovery.index < kDirectConfigurationHeard ? kSlotBytes : 0;
    case Op::requests: return c.discovery.index < kDirectConfigurationRequests ? kSlotBytes : 0;
    case Op::ask:
        return any(c.discovery.token.data(), c.discovery.token.size()) ? kAskBytes : 0;
    case Op::answer:
        return c.discovery.id != 0 && c.discovery.action >= 1 && c.discovery.action <= 3 ? kAnswerBytes : 0;
    case Op::outgoing: case Op::start: return kHeader;
    }
    return 0;
}

// D-287: no name, or a name (UTF-8 without controls, zero padded; the board
// applied the public-name rules when it took it) on an accepted, ready or ended chat.
bool read_name_valid(const DirectConfigurationResult& r) {
    const auto& n = r.peer_name;
    if (n.size == 0) return zero(n.bytes.data(), n.bytes.size());
    return (r.state == State::accepted || r.state == State::ready || r.state == State::ended) &&
           name_valid(n.bytes.data(), n.size, kDirectConfigurationPeerNameBytes, n.bytes.size());
}

bool read_result_valid(const DirectConfigurationResult& r) {
    if (r.slot >= kDirectConfigurationConversations || !read_name_valid(r)) return false;
    switch (r.state) {
    case State::empty: return r.generation == 0 && r.binding == DirectConfigurationBinding{};
    case State::waiting_for_peer: case State::accepted: case State::ending:
        return r.generation == 0 && binding_valid(r.binding);
    case State::ready: return r.generation != 0 && binding_valid(r.binding);
    case State::ended: return binding_valid(r.binding);
    }
    return false;
}

// I-539: the statuses of a chat by code belong to its own operations.
bool status_valid(Op operation, Status status) {
    switch (status) {
    case Status::wrong_code: return operation == Op::review || operation == Op::accept || operation == Op::finish;
    case Status::other_needs_update: return operation == Op::review;
    case Status::try_later: return operation == Op::begin;
    default: return static_cast<std::uint8_t>(status) <= static_cast<std::uint8_t>(Status::declined);
    }
}

std::size_t result_size(const DirectConfigurationResult& r) {
    if (!status_valid(r.operation, r.status)) return 0;
    if (event_op(r.operation)) {
        if (r.status != Status::ok) return kHeader;
        if (r.operation == Op::received) return received_valid(r.text) ? kReceivedHeaderBytes + r.text.size : 0;
        if (r.operation == Op::location) return location_valid(r.location) ? kLocationResultBytes : 0;
        const auto phase = static_cast<std::uint8_t>(r.phase);
        return r.text.slot < kDirectConfigurationConversations && r.text.generation != 0 &&
               r.text.size == 0 && phase >= 1 && phase <= 5 ? kDeliveryBytes : 0;
    }
    if (r.status != Status::ok) return kHeader;
    switch (r.operation) {
    case Op::review: return binding_valid(r.binding) ? kBindingBytes : 0;
    case Op::read: return read_result_valid(r) ? kReadResultBytes + r.peer_name.size : 0;
    case Op::read_blocked:
        return r.slot < kDirectConfigurationBlocked && !nonzero(r.binding.scope) ? kBlockedResultBytes : 0;
    case Op::approval: return view_valid(r.approval) ? kApprovalResultBytes : 0;
    case Op::heard:
        return r.discovery.index < kDirectConfigurationHeard && any(r.discovery.token.data(), r.discovery.token.size()) &&
               discovery_name_valid(r.discovery, kDirectConfigurationDiscoveryNameBytes) ? kHeardResultBytes : 0;
    case Op::outgoing: return r.discovery.state >= 1 && r.discovery.state <= 3 ? kOutgoingResultBytes : 0;
    case Op::contacts_only: return r.contacts_only <= 1 ? kContactsOnlyBytes : 0;
    case Op::requests:
        return r.discovery.index < kDirectConfigurationRequests && r.discovery.id != 0 &&
               r.discovery.remaining_ms <= kRequestWindowMs &&
               discovery_name_valid(r.discovery, kDirectConfigurationRequestNameBytes) ? kRequestResultBytes : 0;
    case Op::start:
        return (r.discovery.role == 1 || r.discovery.role == 2) && r.discovery.again <= 1 && r.discovery.code >= 1 &&
               r.discovery.code <= 999999 && r.discovery.remaining_ms <= kPairingWindowMs &&
               (discovery_name_valid(r.discovery, kDirectConfigurationDiscoveryNameBytes) ||
                // D-296: starting again from Contacts, the phone has the name already.
                (r.discovery.again == 1 && r.discovery.name_size == 0 &&
                 zero(r.discovery.name.data(), r.discovery.name.size()))) ? kStartResultBytes : 0;
    default: return kHeader;
    }
}

ConfigurationEncodeResult emit(const std::uint8_t* bytes, std::size_t size, std::uint8_t* out, std::size_t capacity) {
    if (out == nullptr) return {ConfigurationCodecError::invalid_argument, 0};
    if (capacity < size) return {ConfigurationCodecError::output_too_small, 0};
    std::copy_n(bytes, size, out);
    return {ConfigurationCodecError::none, size};
}

std::array<std::uint8_t, kConfigurationPayloadBytes> header(Op op, Status status) {
    return {'O', 'T', 'D', 'C', 1, static_cast<std::uint8_t>(op), static_cast<std::uint8_t>(status), 0};
}

}  // namespace

ConfigurationEncodeResult encode_direct_configuration_command(const DirectConfigurationCommand& c,
    std::uint8_t* out, std::size_t capacity) {
    const auto size = command_size(c);
    if (size == 0) return {ConfigurationCodecError::malformed, 0};
    auto bytes = header(c.operation, Status::ok);
    auto* body = bytes.data() + kHeader;
    switch (c.operation) {
    case Op::begin: body[0] = c.role; put(body + 1, c.code); break;
    case Op::unblock: case Op::forget: case Op::again: case Op::block_key: std::copy(c.binding.peer.begin(), c.binding.peer.end(), body); break;
    case Op::contacts_only: body[0] = c.contacts_only; break;
    case Op::read: case Op::read_blocked: body[0] = c.slot; break;
    case Op::send: case Op::send_first:
        write_text_header(body, c.text);
        std::copy_n(c.text.bytes.begin(), c.text.size, body + 16);
        break;
    case Op::received: case Op::delivery: case Op::location: case Op::collected:
        write_text_header(body, c.text);
        break;
    case Op::approve: write_approval(body, c.approval, false); break;
    case Op::reject: std::copy(c.approval.attempt.begin(), c.approval.attempt.end(), body); break;
    case Op::search: body[0] = c.discovery.action; break;
    case Op::heard: case Op::requests: body[0] = c.discovery.index; break;
    case Op::ask: write_commitment(body, c.discovery); break;
    case Op::answer: put(body, c.discovery.id); body[4] = c.discovery.action; break;
    default:
        if (binding_op(c.operation)) write_binding(body, c.binding);
        break;
    }
    return emit(bytes.data(), size, out, capacity);
}

ConfigurationDecodeResult<DirectConfigurationCommand> decode_direct_configuration_command(
    const std::uint8_t* b, std::size_t size) {
    if (!header_valid(b, size) || b[6] != 0) return {ConfigurationCodecError::malformed, {}};
    DirectConfigurationCommand c{static_cast<Op>(b[5])};
    const auto* body = b + kHeader;
    const auto body_size = size - kHeader;
    switch (c.operation) {
    case Op::begin:
        if (size != kBeginBytes) return {ConfigurationCodecError::malformed, {}};
        c.role = body[0];
        c.code = get<std::uint32_t>(body + 1);
        break;
    case Op::unblock: case Op::forget: case Op::again: case Op::block_key:
        if (size != kPeerBytes) return {ConfigurationCodecError::malformed, {}};
        std::copy_n(body, kId, c.binding.peer.begin());
        break;
    case Op::contacts_only:
        if (size != kContactsOnlyBytes || !zero(body + 1, 3)) return {ConfigurationCodecError::malformed, {}};
        c.contacts_only = body[0];
        break;
    case Op::read: case Op::read_blocked:
        if (size != kSlotBytes) return {ConfigurationCodecError::malformed, {}};
        c.slot = body[0];
        break;
    case Op::send: case Op::send_first:
        if (size <= kTextHeaderBytes || size > kTextHeaderBytes + kDirectConfigurationMaxTextBytes ||
            !zero(body + 1, 3)) return {ConfigurationCodecError::malformed, {}};
        c.text = read_text(body, body_size - 16);
        break;
    case Op::received: case Op::delivery: case Op::location: case Op::collected:
        if (size != kTextHeaderBytes || !zero(body + 1, 3)) return {ConfigurationCodecError::malformed, {}};
        c.text = read_text(body, 0);
        break;
    case Op::approve:
        if (size != kApproveBytes || !zero(body + kAttempt + 1, 3)) return {ConfigurationCodecError::malformed, {}};
        c.approval = read_approval(body, false);
        break;
    case Op::reject:
        if (size != kRejectBytes) return {ConfigurationCodecError::malformed, {}};
        std::copy_n(body, kAttempt, c.approval.attempt.begin());
        break;
    case Op::search:
        if (size != kSearchBytes || !zero(body + 1, 3)) return {ConfigurationCodecError::malformed, {}};
        c.discovery.action = body[0];
        break;
    case Op::heard: case Op::requests:
        if (size != kSlotBytes) return {ConfigurationCodecError::malformed, {}};
        c.discovery.index = body[0];
        break;
    case Op::ask:
        if (size != kAskBytes || !zero(body + 22, 2)) return {ConfigurationCodecError::malformed, {}};
        read_commitment(body, c.discovery);
        break;
    case Op::answer:
        if (size != kAnswerBytes || !zero(body + 5, 3)) return {ConfigurationCodecError::malformed, {}};
        c.discovery.id = get<std::uint32_t>(body);
        c.discovery.action = body[4];
        break;
    default:
        if (binding_op(c.operation)) {
            if (size != kBindingBytes) return {ConfigurationCodecError::malformed, {}};
            c.binding = read_binding(body);
        }
        break;
    }
    if (command_size(c) != size) return {ConfigurationCodecError::malformed, {}};
    return {ConfigurationCodecError::none, c};
}

ConfigurationEncodeResult encode_direct_configuration_result(const DirectConfigurationResult& r,
    std::uint8_t* out, std::size_t capacity) {
    const auto size = result_size(r);
    if (size == 0) return {ConfigurationCodecError::malformed, 0};
    auto bytes = header(r.operation, r.status);
    auto* body = bytes.data() + kHeader;
    if (size > kHeader) {
        switch (r.operation) {
        case Op::review: write_binding(body, r.binding); break;
        case Op::read:
            body[0] = r.slot;
            body[1] = static_cast<std::uint8_t>(r.state);
            body[2] = r.peer_name.size;
            put(body + 4, r.generation);
            write_binding(body + 12, r.binding);
            std::copy_n(r.peer_name.bytes.begin(), r.peer_name.size, body + kReadNameOffset);
            break;
        case Op::read_blocked:
            body[0] = r.slot;
            std::copy(r.binding.peer.begin(), r.binding.peer.end(), body + 4);
            break;
        case Op::received:
            write_text_header(body, r.text);
            put(body + 16, r.text.sender_id);
            std::copy_n(r.text.bytes.begin(), r.text.size, body + 20);
            break;
        case Op::delivery:
            write_text_header(body, r.text);
            body[1] = static_cast<std::uint8_t>(r.phase);
            break;
        case Op::location:
            body[0] = r.location.slot;
            body[1] = static_cast<std::uint8_t>(r.location.current ? 1 : 2);
            put(body + 4, r.location.generation);
            put(body + 12, r.location.age_seconds);
            put(body + 16, static_cast<std::uint32_t>(r.location.latitude_e4));
            put(body + 20, static_cast<std::uint32_t>(r.location.longitude_e4));
            break;
        case Op::approval: write_approval(body, r.approval, true); break;
        case Op::heard:
            body[0] = r.discovery.index;
            body[1] = r.discovery.flags;
            body[2] = r.discovery.name_size;
            write_commitment(body + 4, r.discovery);
            std::copy(r.discovery.name.begin(), r.discovery.name.end(), body + 28);
            break;
        case Op::outgoing: body[0] = r.discovery.state; break;
        case Op::contacts_only: body[0] = r.contacts_only; break;
        case Op::requests:
            body[0] = r.discovery.index;
            body[1] = r.discovery.name_size;
            put(body + 4, r.discovery.id);
            put(body + 8, r.discovery.remaining_ms);
            std::copy_n(r.discovery.name.begin(), kDirectConfigurationRequestNameBytes, body + 12);
            break;
        case Op::start:
            body[0] = r.discovery.role;
            body[1] = r.discovery.name_size;
            body[2] = r.discovery.again;
            put(body + 4, r.discovery.code);
            put(body + 8, r.discovery.remaining_ms);
            std::copy(r.discovery.name.begin(), r.discovery.name.end(), body + 12);
            break;
        default: break;
        }
    }
    return emit(bytes.data(), size, out, capacity);
}

ConfigurationDecodeResult<DirectConfigurationResult> decode_direct_configuration_result(
    const std::uint8_t* b, std::size_t size) {
    if (!header_valid(b, size)) return {ConfigurationCodecError::malformed, {}};
    DirectConfigurationResult r{static_cast<Op>(b[5]), static_cast<Status>(b[6])};
    const auto* body = b + kHeader;
    if (size > kHeader) {
        switch (r.operation) {
        case Op::review:
            if (size != kBindingBytes) return {ConfigurationCodecError::malformed, {}};
            r.binding = read_binding(body);
            break;
        case Op::read:
            // D-287: a name of body[2] bytes may follow the binding.
            if (size < kReadResultBytes || body[2] > kDirectConfigurationPeerNameBytes ||
                size != kReadResultBytes + body[2] || body[3] != 0 ||
                body[1] > static_cast<std::uint8_t>(State::ended)) return {ConfigurationCodecError::malformed, {}};
            r.slot = body[0];
            r.state = static_cast<State>(body[1]);
            r.generation = get<std::uint64_t>(body + 4);
            r.binding = read_binding(body + 12);
            r.peer_name.size = body[2];
            std::copy_n(body + kReadNameOffset, r.peer_name.size, r.peer_name.bytes.begin());
            break;
        case Op::read_blocked:
            if (size != kBlockedResultBytes || !zero(body + 1, 3)) return {ConfigurationCodecError::malformed, {}};
            r.slot = body[0];
            std::copy_n(body + 4, kId, r.binding.peer.begin());
            break;
        case Op::received:
            if (size <= kReceivedHeaderBytes || size > kReceivedHeaderBytes + kDirectConfigurationMaxTextBytes ||
                !zero(body + 1, 3)) return {ConfigurationCodecError::malformed, {}};
            r.text = read_text(body, 0);
            r.text.sender_id = get<std::uint32_t>(body + 16);
            r.text.size = static_cast<std::uint8_t>(size - kReceivedHeaderBytes);
            std::copy_n(body + 20, r.text.size, r.text.bytes.begin());
            break;
        case Op::delivery:
            if (size != kDeliveryBytes || !zero(body + 2, 2)) return {ConfigurationCodecError::malformed, {}};
            r.phase = static_cast<DirectConfigurationDelivery>(body[1]);
            r.text = read_text(body, 0);
            break;
        case Op::location:
            if (size != kLocationResultBytes || !zero(body + 2, 2) || (body[1] != 1 && body[1] != 2))
                return {ConfigurationCodecError::malformed, {}};
            r.location.slot = body[0];
            r.location.current = body[1] == 1;
            r.location.generation = get<std::uint64_t>(body + 4);
            r.location.age_seconds = get<std::uint32_t>(body + 12);
            r.location.latitude_e4 = static_cast<std::int32_t>(get<std::uint32_t>(body + 16));
            r.location.longitude_e4 = static_cast<std::int32_t>(get<std::uint32_t>(body + 20));
            break;
        case Op::approval:
            if (size != kApprovalResultBytes || !zero(body + kAttempt + 1, 3))
                return {ConfigurationCodecError::malformed, {}};
            r.approval = read_approval(body, true);
            break;
        case Op::heard:
            if (size != kHeardResultBytes || body[3] != 0 || !zero(body + 26, 2))
                return {ConfigurationCodecError::malformed, {}};
            r.discovery.index = body[0];
            r.discovery.flags = body[1];
            r.discovery.name_size = body[2];
            read_commitment(body + 4, r.discovery);
            std::copy_n(body + 28, kDirectConfigurationDiscoveryNameBytes, r.discovery.name.begin());
            break;
        case Op::outgoing:
            if (size != kOutgoingResultBytes || !zero(body + 1, 3)) return {ConfigurationCodecError::malformed, {}};
            r.discovery.state = body[0];
            break;
        case Op::contacts_only:
            if (size != kContactsOnlyBytes || !zero(body + 1, 3)) return {ConfigurationCodecError::malformed, {}};
            r.contacts_only = body[0];
            break;
        case Op::requests:
            if (size != kRequestResultBytes || !zero(body + 2, 2) || !zero(body + 25, 3))
                return {ConfigurationCodecError::malformed, {}};
            r.discovery.index = body[0];
            r.discovery.name_size = body[1];
            r.discovery.id = get<std::uint32_t>(body + 4);
            r.discovery.remaining_ms = get<std::uint32_t>(body + 8);
            std::copy_n(body + 12, kDirectConfigurationRequestNameBytes, r.discovery.name.begin());
            break;
        case Op::start:
            if (size != kStartResultBytes || body[3] != 0) return {ConfigurationCodecError::malformed, {}};
            r.discovery.role = body[0];
            r.discovery.name_size = body[1];
            r.discovery.again = body[2];
            r.discovery.code = get<std::uint32_t>(body + 4);
            r.discovery.remaining_ms = get<std::uint32_t>(body + 8);
            std::copy_n(body + 12, kDirectConfigurationDiscoveryNameBytes, r.discovery.name.begin());
            break;
        default: return {ConfigurationCodecError::malformed, {}};
        }
    }
    if (result_size(r) != size) return {ConfigurationCodecError::malformed, {}};
    return {ConfigurationCodecError::none, r};
}

}  // namespace opentrail::companion
