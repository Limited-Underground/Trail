#pragma once
// MeshTrail discovery v1 frames (D-271 checkpoint 2, DESIGN.md 4.2, 4.3, 8.1).
//
// Framing only. A probe asks "who is nearby?"; a discoverable board answers
// with a person reply carrying a one-time reply token and its public name; a
// request asks one of those tokens to chat; an answer accepts it. Nothing here
// is authenticated: names are claims and tokens are one-time commitments to an
// identity key (DESIGN.md 4.4). The pairing that follows proves the key.
//
// Layout: 'O' 'D' | version (high nibble) and type (low nibble) | fields.
// A family of its own, separate from the pairing family 'O' 'P', so existing
// parsers ignore it. Every frame is at most 54 bytes, so it is never split on
// the US hopping profile (DESIGN.md 8.1).
//
//   1 probe         probe ID 4, ask 1, heard filter 16, listening 4        28
//                   + D-295: asker token 10, asker salt 8                   46
//   2 person reply  probe ID 4, salt 8, token 10, flags 1, name len 1,
//                   name <= 20                                           <= 47
//   4 request       kind 1 (chat, QR, join, again), target token (or QR
//                   proof) 10, own token 10,
//                   own salt 8, nonce 8, name len 1, name <= 13          <= 54
//   5 answer        request token 10, answer token 10, request nonce 8,
//                   answer nonce 8, answer 1                               40
//
// Types 3 (group reply) and 8-10 (PIN join) belong to checkpoint 3 and are
// refused as unknown until then.
//
// D-295 (quiet Block): a probe may carry the searcher's own one-time token
// (as a request does, under the probe's ID and its own salt), so a board that
// blocked the searcher can stay silent to it. Only boards that already hold
// the searcher's key can tell whose it is. A probe without it (28 bytes, an
// older board) is still valid.

#include <array>
#include <cstddef>
#include <cstdint>

namespace opentrail::protocol::discovery {

inline constexpr std::uint8_t kMagic0 = 'O';
inline constexpr std::uint8_t kMagic1 = 'D';
inline constexpr std::uint8_t kVersion = 1;
inline constexpr std::size_t kHeaderBytes = 3;
inline constexpr std::size_t kMaxFrameBytes = 54;

inline constexpr std::size_t kProbeIdBytes = 4;
inline constexpr std::size_t kSaltBytes = 8;
inline constexpr std::size_t kTokenBytes = 10;
inline constexpr std::size_t kNonceBytes = 8;
inline constexpr std::size_t kFilterBytes = 16;
inline constexpr std::size_t kListeningBytes = 4;
inline constexpr std::size_t kReplyNameMaxBytes = 20;
inline constexpr std::size_t kRequestNameMaxBytes = 13;

using ProbeId = std::array<std::uint8_t, kProbeIdBytes>;
using Salt = std::array<std::uint8_t, kSaltBytes>;
using Token = std::array<std::uint8_t, kTokenBytes>;
using Nonce = std::array<std::uint8_t, kNonceBytes>;
using Filter = std::array<std::uint8_t, kFilterBytes>;
using FrameBuffer = std::array<std::uint8_t, kMaxFrameBytes>;

enum class FrameType : std::uint8_t {
    probe = 1,
    person_reply = 2,
    request = 4,
    answer = 5,
};

// What a probe asks for. Groups are answered from checkpoint 3 on.
inline constexpr std::uint8_t kAskPeople = 0x01;
inline constexpr std::uint8_t kAskGroups = 0x02;
inline constexpr std::uint8_t kAskKnown = kAskPeople | kAskGroups;

// again (D-295): starting a chat again with a contact. The target answers it
// by itself, only for a device it trusts; the pairing must reach that key.
enum class RequestKind : std::uint8_t { chat = 1, qr = 2, join = 3, again = 4 };
// Only "accepted" goes over the air: no "declined" from an unauthenticated
// frame (DESIGN.md 4.3 step 4, SR-6).
enum class AnswerKind : std::uint8_t { accepted = 1 };

// A public name as it travels: UTF-8, checked by valid_name().
template <std::size_t Max>
struct Name {
    std::uint8_t size{0};
    std::array<std::uint8_t, Max> bytes{};
};
template <std::size_t Max>
bool operator==(const Name<Max>& a, const Name<Max>& b) {
    if (a.size != b.size) return false;
    for (std::size_t i = 0; i < a.size; ++i) if (a.bytes[i] != b.bytes[i]) return false;
    return true;
}

struct Probe {
    ProbeId id{};
    std::uint8_t ask{kAskPeople};
    Filter heard{};
    std::array<std::uint8_t, kListeningBytes> listening{};  // hopping profile only; zero on the bench profile
    bool has_asker{false};  // D-295: the searcher's one-time token follows
    Token asker{};
    Salt asker_salt{};
};
struct PersonReply {
    ProbeId probe{};
    Salt salt{};
    Token token{};
    std::uint8_t flags{0};  // none defined in v1; carried as received
    Name<kReplyNameMaxBytes> name{};
};
struct Request {
    RequestKind kind{RequestKind::chat};
    Token target{};  // the target's reply token, or the QR proof for kind qr
    Token own{};
    Salt own_salt{};
    Nonce nonce{};
    Name<kRequestNameMaxBytes> name{};
};
struct Answer {
    Token request_token{};
    Token answer_token{};
    Nonce request_nonce{};
    Nonce answer_nonce{};
    AnswerKind answer{AnswerKind::accepted};
};

struct Frame {
    FrameType type{FrameType::probe};
    Probe probe{};
    PersonReply reply{};
    Request request{};
    Answer answer{};
};

enum class DecodeResult : std::uint8_t {
    ok,
    not_discovery,  // other magic: some other family's frame, ignore quietly
    bad_version,
    unknown_type,
    bad_length,
    bad_field,      // an ask, kind or answer value v1 does not know
    bad_name,
};

namespace detail {

// One UTF-8 scalar starting at bytes[offset]; false on any malformed form.
inline bool next_scalar(const std::uint8_t* bytes, std::size_t size, std::size_t& offset, std::uint32_t& out) {
    const auto first = bytes[offset++];
    std::size_t continuation = 0;
    std::uint32_t minimum = 0;
    if (first <= 0x7f) { out = first; return true; }
    if (first >= 0xc2 && first <= 0xdf) { out = first & 0x1fU; continuation = 1; minimum = 0x80; }
    else if (first >= 0xe0 && first <= 0xef) { out = first & 0x0fU; continuation = 2; minimum = 0x800; }
    else if (first >= 0xf0 && first <= 0xf4) { out = first & 0x07U; continuation = 3; minimum = 0x10000; }
    else return false;
    if (continuation > size - offset) return false;
    for (std::size_t i = 0; i < continuation; ++i) {
        const auto next = bytes[offset++];
        if ((next & 0xc0U) != 0x80U) return false;
        out = (out << 6U) | (next & 0x3fU);
    }
    return out >= minimum && out <= 0x10ffff && !(out >= 0xd800 && out <= 0xdfff);
}

// Characters a name may not contain (DESIGN.md 5.1, SR-14): controls, line and
// paragraph separators, noncharacters, and every format (Cf) or
// default-ignorable code point, so nothing invisible can make two names look
// alike. Unicode 15.1 ranges.
inline bool forbidden(std::uint32_t c) {
    if (c <= 0x1f || (c >= 0x7f && c <= 0x9f)) return true;
    if (c == 0x2028 || c == 0x2029) return true;
    if ((c >= 0xfdd0 && c <= 0xfdef) || (c & 0xfffeU) == 0xfffeU) return true;
    struct Range { std::uint32_t first, last; };
    static constexpr Range kHidden[] = {
        {0x00ad, 0x00ad}, {0x034f, 0x034f}, {0x0600, 0x0605}, {0x061c, 0x061c},
        {0x06dd, 0x06dd}, {0x070f, 0x070f}, {0x0890, 0x0891}, {0x08e2, 0x08e2},
        {0x115f, 0x1160}, {0x17b4, 0x17b5}, {0x180b, 0x180f}, {0x200b, 0x200f},
        {0x202a, 0x202e}, {0x2060, 0x206f}, {0x3164, 0x3164}, {0xfe00, 0xfe0f},
        {0xfeff, 0xfeff}, {0xffa0, 0xffa0}, {0xfff0, 0xfffb}, {0x110bd, 0x110bd},
        {0x110cd, 0x110cd}, {0x13430, 0x1343f}, {0x1bca0, 0x1bca3}, {0x1d173, 0x1d17a},
        {0xe0000, 0xe0fff},
    };
    for (const auto& r : kHidden) if (c >= r.first && c <= r.last) return true;
    return false;
}

}  // namespace detail

// A name that may travel in a discovery frame: 1..max bytes of well-formed
// UTF-8, no forbidden character, no leading or trailing space.
inline bool valid_name(const std::uint8_t* bytes, std::size_t size, std::size_t max) {
    if (bytes == nullptr || size == 0 || size > max || bytes[0] == 0x20 || bytes[size - 1] == 0x20) return false;
    std::size_t offset = 0;
    while (offset < size) {
        std::uint32_t c = 0;
        if (!detail::next_scalar(bytes, size, offset, c) || detail::forbidden(c)) return false;
    }
    return true;
}

// The longest prefix of a stored name (already valid) that fits in max bytes,
// cut at a character boundary, without trailing spaces. 0 if nothing fits.
inline std::size_t fitted_name_size(const std::uint8_t* bytes, std::size_t size, std::size_t max) {
    if (bytes == nullptr) return 0;
    std::size_t fit = 0, offset = 0;
    while (offset < size) {
        std::uint32_t c = 0;
        if (!detail::next_scalar(bytes, size, offset, c) || offset > max) break;
        fit = offset;
    }
    while (fit > 0 && bytes[fit - 1] == 0x20) --fit;
    return fit;
}

namespace detail {
template <std::size_t N>
inline void put(std::uint8_t* out, std::size_t& at, const std::array<std::uint8_t, N>& a) {
    for (std::size_t i = 0; i < N; ++i) out[at++] = a[i];
}
template <std::size_t N>
inline void get(const std::uint8_t* in, std::size_t& at, std::array<std::uint8_t, N>& a) {
    for (std::size_t i = 0; i < N; ++i) a[i] = in[at++];
}
inline void header(std::uint8_t* out, FrameType type) {
    out[0] = kMagic0; out[1] = kMagic1;
    out[2] = static_cast<std::uint8_t>((kVersion << 4U) | static_cast<std::uint8_t>(type));
}
template <std::size_t Max>
inline bool put_name(std::uint8_t* out, std::size_t& at, const Name<Max>& n) {
    if (!valid_name(n.bytes.data(), n.size, Max)) return false;
    out[at++] = n.size;
    for (std::size_t i = 0; i < n.size; ++i) out[at++] = n.bytes[i];
    return true;
}
// The name is the rest of the frame: its length byte must say exactly that.
template <std::size_t Max>
inline DecodeResult get_name(const std::uint8_t* in, std::size_t size, std::size_t& at, Name<Max>& n) {
    if (at >= size) return DecodeResult::bad_length;
    const auto length = in[at++];
    if (length == 0 || length > Max || at + length != size) return DecodeResult::bad_length;
    if (!valid_name(in + at, length, Max)) return DecodeResult::bad_name;
    n.size = length;
    for (std::size_t i = 0; i < length; ++i) n.bytes[i] = in[at++];
    return DecodeResult::ok;
}
inline bool known_ask(std::uint8_t ask) { return ask != 0 && (ask & ~kAskKnown) == 0; }
inline bool known_kind(std::uint8_t kind) { return kind >= 1 && kind <= 4; }
}  // namespace detail

inline constexpr std::size_t kProbeBytes = kHeaderBytes + kProbeIdBytes + 1 + kFilterBytes + kListeningBytes;
inline constexpr std::size_t kProbeAskerBytes = kProbeBytes + kTokenBytes + kSaltBytes;
static_assert(kProbeAskerBytes == 46 && kProbeAskerBytes <= kMaxFrameBytes, "D-295 probe with its asker token");
inline constexpr std::size_t kAnswerBytes = kHeaderBytes + 2 * kTokenBytes + 2 * kNonceBytes + 1;
inline constexpr std::size_t kReplyFixedBytes = kHeaderBytes + kProbeIdBytes + kSaltBytes + kTokenBytes + 1 + 1;
inline constexpr std::size_t kRequestFixedBytes = kHeaderBytes + 1 + 2 * kTokenBytes + kSaltBytes + kNonceBytes + 1;
static_assert(kProbeBytes == 28 && kAnswerBytes == 40, "DESIGN.md 8.1 frame sizes");
static_assert(kReplyFixedBytes + kReplyNameMaxBytes == 47 && kRequestFixedBytes + kRequestNameMaxBytes == 54,
              "DESIGN.md 8.1 frame sizes");

// Each encoder returns the frame size, or 0 for an invalid field or too
// little room. Output is written only on success.
inline std::size_t encode(const Probe& p, std::uint8_t* out, std::size_t capacity) {
    const auto size = p.has_asker ? kProbeAskerBytes : kProbeBytes;
    if (out == nullptr || capacity < size || !detail::known_ask(p.ask)) return 0;
    std::size_t at = kHeaderBytes;
    detail::header(out, FrameType::probe);
    detail::put(out, at, p.id);
    out[at++] = p.ask;
    detail::put(out, at, p.heard);
    detail::put(out, at, p.listening);
    if (p.has_asker) {
        detail::put(out, at, p.asker);
        detail::put(out, at, p.asker_salt);
    }
    return at;
}
inline std::size_t encode(const PersonReply& r, std::uint8_t* out, std::size_t capacity) {
    const auto size = kReplyFixedBytes + r.name.size;
    if (out == nullptr || capacity < size || !valid_name(r.name.bytes.data(), r.name.size, kReplyNameMaxBytes)) return 0;
    std::size_t at = kHeaderBytes;
    detail::header(out, FrameType::person_reply);
    detail::put(out, at, r.probe);
    detail::put(out, at, r.salt);
    detail::put(out, at, r.token);
    out[at++] = r.flags;
    (void)detail::put_name(out, at, r.name);
    return at;
}
inline std::size_t encode(const Request& r, std::uint8_t* out, std::size_t capacity) {
    const auto size = kRequestFixedBytes + r.name.size;
    if (out == nullptr || capacity < size || !detail::known_kind(static_cast<std::uint8_t>(r.kind)) ||
        !valid_name(r.name.bytes.data(), r.name.size, kRequestNameMaxBytes)) return 0;
    std::size_t at = kHeaderBytes;
    detail::header(out, FrameType::request);
    out[at++] = static_cast<std::uint8_t>(r.kind);
    detail::put(out, at, r.target);
    detail::put(out, at, r.own);
    detail::put(out, at, r.own_salt);
    detail::put(out, at, r.nonce);
    (void)detail::put_name(out, at, r.name);
    return at;
}
inline std::size_t encode(const Answer& a, std::uint8_t* out, std::size_t capacity) {
    if (out == nullptr || capacity < kAnswerBytes || a.answer != AnswerKind::accepted) return 0;
    std::size_t at = kHeaderBytes;
    detail::header(out, FrameType::answer);
    detail::put(out, at, a.request_token);
    detail::put(out, at, a.answer_token);
    detail::put(out, at, a.request_nonce);
    detail::put(out, at, a.answer_nonce);
    out[at++] = static_cast<std::uint8_t>(a.answer);
    return at;
}

// Strict: exact sizes, known values, valid names. out changes only on ok.
inline DecodeResult decode(const std::uint8_t* in, std::size_t size, Frame& out) {
    if (in == nullptr || size < kHeaderBytes || in[0] != kMagic0 || in[1] != kMagic1) return DecodeResult::not_discovery;
    if ((in[2] >> 4U) != kVersion) return DecodeResult::bad_version;
    if (size > kMaxFrameBytes) return DecodeResult::bad_length;
    Frame f{};
    std::size_t at = kHeaderBytes;
    switch (in[2] & 0x0fU) {
        case static_cast<std::uint8_t>(FrameType::probe):
            if (size != kProbeBytes && size != kProbeAskerBytes) return DecodeResult::bad_length;
            f.type = FrameType::probe;
            detail::get(in, at, f.probe.id);
            f.probe.ask = in[at++];
            if (!detail::known_ask(f.probe.ask)) return DecodeResult::bad_field;
            detail::get(in, at, f.probe.heard);
            detail::get(in, at, f.probe.listening);
            if (size == kProbeAskerBytes) {
                f.probe.has_asker = true;
                detail::get(in, at, f.probe.asker);
                detail::get(in, at, f.probe.asker_salt);
            }
            break;
        case static_cast<std::uint8_t>(FrameType::person_reply): {
            if (size <= kReplyFixedBytes) return DecodeResult::bad_length;
            f.type = FrameType::person_reply;
            detail::get(in, at, f.reply.probe);
            detail::get(in, at, f.reply.salt);
            detail::get(in, at, f.reply.token);
            f.reply.flags = in[at++];
            const auto r = detail::get_name(in, size, at, f.reply.name);
            if (r != DecodeResult::ok) return r;
            break;
        }
        case static_cast<std::uint8_t>(FrameType::request): {
            if (size <= kRequestFixedBytes) return DecodeResult::bad_length;
            f.type = FrameType::request;
            const auto kind = in[at++];
            if (!detail::known_kind(kind)) return DecodeResult::bad_field;
            f.request.kind = static_cast<RequestKind>(kind);
            detail::get(in, at, f.request.target);
            detail::get(in, at, f.request.own);
            detail::get(in, at, f.request.own_salt);
            detail::get(in, at, f.request.nonce);
            const auto r = detail::get_name(in, size, at, f.request.name);
            if (r != DecodeResult::ok) return r;
            break;
        }
        case static_cast<std::uint8_t>(FrameType::answer):
            if (size != kAnswerBytes) return DecodeResult::bad_length;
            f.type = FrameType::answer;
            detail::get(in, at, f.answer.request_token);
            detail::get(in, at, f.answer.answer_token);
            detail::get(in, at, f.answer.request_nonce);
            detail::get(in, at, f.answer.answer_nonce);
            if (in[at] != static_cast<std::uint8_t>(AnswerKind::accepted)) return DecodeResult::bad_field;
            f.answer.answer = AnswerKind::accepted;
            break;
        default:
            return DecodeResult::unknown_type;
    }
    out = f;
    return DecodeResult::ok;
}

}  // namespace opentrail::protocol::discovery
