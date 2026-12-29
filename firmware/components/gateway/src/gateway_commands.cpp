#include "opentrail/gateway_commands.hpp"

#include <algorithm>
#include <utility>

#include "json_writer.hpp"

namespace opentrail::gateway {
namespace {

// Reads one flat JSON object: string values are unescaped; other plain values
// are skipped (and count as malformed where a string is expected).
class Reader {
public:
    Reader(const char* s, std::size_t n) : at_(s), end_(s + n) {}
    void space() {
        while (at_ < end_ && (*at_ == ' ' || *at_ == '\t' || *at_ == '\r' || *at_ == '\n')) ++at_;
    }
    bool take(char c) {
        space();
        if (at_ >= end_ || *at_ != c) return false;
        ++at_;
        return true;
    }
    bool at(char c) {
        space();
        return at_ < end_ && *at_ == c;
    }
    bool done() {
        space();
        return at_ == end_;
    }
    // A string into `out`. False: not valid JSON text. `fits` is false when it
    // is longer than `capacity` (the rest is still read).
    bool string(char* out, std::size_t capacity, std::size_t& size, bool& fits) {
        size = 0;
        fits = true;
        if (!take('"')) return false;
        while (at_ < end_) {
            const auto c = static_cast<unsigned char>(*at_);
            if (c == '"') {
                ++at_;
                return true;
            }
            if (c < 0x20) return false;
            char bytes[4];
            std::size_t n = 0;
            if (c == '\\') {
                ++at_;
                if (!escape(bytes, n)) return false;
            } else if (!utf8(bytes, n)) {
                return false;
            }
            if (fits && n <= capacity - size) {
                std::copy_n(bytes, n, out + size);
                size += n;
            } else {
                fits = false;
            }
        }
        return false;
    }
    // A number, true, false or null.
    bool scalar() {
        space();
        const auto* from = at_;
        while (at_ < end_ && ((*at_ >= '0' && *at_ <= '9') || (*at_ >= 'a' && *at_ <= 'z') || *at_ == 'E' ||
                              *at_ == '+' || *at_ == '-' || *at_ == '.'))
            ++at_;
        return at_ != from;
    }

private:
    bool hex4(std::uint32_t& out) {
        if (end_ - at_ < 4) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = *at_++;
            const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                        : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (v < 0) return false;
            out = out << 4 | static_cast<std::uint32_t>(v);
        }
        return true;
    }
    bool escape(char* out, std::size_t& n) {
        if (at_ >= end_) return false;
        n = 1;
        switch (*at_++) {
        case '"': out[0] = '"'; return true;
        case '\\': out[0] = '\\'; return true;
        case '/': out[0] = '/'; return true;
        case 'b': out[0] = '\b'; return true;
        case 'f': out[0] = '\f'; return true;
        case 'n': out[0] = '\n'; return true;
        case 'r': out[0] = '\r'; return true;
        case 't': out[0] = '\t'; return true;
        case 'u': break;
        default: return false;
        }
        std::uint32_t v = 0;
        if (!hex4(v) || v == 0 || (v >= 0xdc00 && v < 0xe000)) return false;
        if (v >= 0xd800 && v < 0xdc00) {
            std::uint32_t low = 0;
            if (end_ - at_ < 6 || at_[0] != '\\' || at_[1] != 'u') return false;
            at_ += 2;
            if (!hex4(low) || low < 0xdc00 || low >= 0xe000) return false;
            v = 0x10000 + ((v - 0xd800) << 10) + (low - 0xdc00);
        }
        const auto tail = [](std::uint32_t x) { return static_cast<char>(0x80 | (x & 0x3f)); };
        if (v < 0x80) {
            out[0] = static_cast<char>(v);
        } else if (v < 0x800) {
            out[0] = static_cast<char>(0xc0 | v >> 6);
            out[1] = tail(v);
            n = 2;
        } else if (v < 0x10000) {
            out[0] = static_cast<char>(0xe0 | v >> 12);
            out[1] = tail(v >> 6);
            out[2] = tail(v);
            n = 3;
        } else {
            out[0] = static_cast<char>(0xf0 | v >> 18);
            out[1] = tail(v >> 12);
            out[2] = tail(v >> 6);
            out[3] = tail(v);
            n = 4;
        }
        return true;
    }
    // One plain character, checked as UTF-8.
    bool utf8(char* out, std::size_t& n) {
        const auto byte = [this](std::size_t i) { return static_cast<unsigned char>(at_[i]); };
        const auto c = byte(0);
        n = c < 0x80 ? 1 : c >= 0xc2 && c < 0xe0 ? 2 : c >= 0xe0 && c < 0xf0 ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 0;
        if (n == 0 || static_cast<std::size_t>(end_ - at_) < n) return false;
        for (std::size_t i = 1; i < n; ++i)
            if ((byte(i) & 0xc0) != 0x80) return false;
        if ((c == 0xe0 && byte(1) < 0xa0) || (c == 0xed && byte(1) >= 0xa0) || (c == 0xf0 && byte(1) < 0x90) ||
            (c == 0xf4 && byte(1) >= 0x90))
            return false;
        std::copy_n(at_, n, out);
        at_ += n;
        return true;
    }

    const char* at_;
    const char* end_;
};

bool decimal(std::string_view s, std::uint64_t most, std::uint64_t& out) {
    if (s.empty() || (s.size() > 1 && s[0] == '0')) return false;
    out = 0;
    for (const char c : s) {
        if (c < '0' || c > '9') return false;
        const auto digit = static_cast<std::uint64_t>(c - '0');
        if (out > (most - digit) / 10) return false;
        out = out * 10 + digit;
    }
    return true;
}

bool member_key(std::string_view s, MemberKey& out) {
    if (s.size() != 2 * out.size()) return false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v < 0) return false;
        out[i / 2] = static_cast<std::uint8_t>(i % 2 ? out[i / 2] | v : v << 4);
    }
    return true;
}

bool usable_id(std::string_view id) {
    return !id.empty() && id.size() <= kServerIdBytes &&
           std::all_of(id.begin(), id.end(), [](char c) { return c > 0x20 && c < 0x7f && c != '"' && c != '\\'; });
}

enum Field : unsigned {
    kType = 1, kId = 2, kCommand = 4, kGroup = 8, kMember = 16, kName = 32, kLabel = 64, kText = 128, kRule = 256,
    kNumber = 512, kChat = 1024, kRequest = 2048, kOn = 4096
};
constexpr std::pair<std::string_view, unsigned> kFields[] = {
    {"type", kType}, {"id", kId}, {"command", kCommand}, {"group", kGroup}, {"member", kMember},
    {"name", kName}, {"label", kLabel}, {"text", kText}, {"rule", kRule}, {"number", kNumber},
#if OPENTRAIL_SERVER_DIRECT
    {"chat", kChat},
#endif
#if OPENTRAIL_GROUPS_NEARBY
    {"request", kRequest}, {"on", kOn},
#endif
};
struct Shape {
    std::string_view name;
    CommandKind kind;
    unsigned needs, may;
};
constexpr Shape kShapes[] = {
    {"group.list", CommandKind::list, 0, 0},
    {"group.create", CommandKind::create, kName | kRule, 0},
    {"group.invite", CommandKind::invite, kGroup, kLabel},
    {"group.roster", CommandKind::roster, kGroup, 0},
    {"group.remove", CommandKind::remove, kGroup | kMember, 0},
    {"group.send", CommandKind::send, kGroup | kText, 0},
    {"group.delivery", CommandKind::delivery, kGroup | kNumber, 0},
    {"group.end", CommandKind::end, kGroup, 0},
    {"group.forget", CommandKind::forget, kGroup, 0},
#if OPENTRAIL_GROUPS_NEARBY
    {"group.discoverable", CommandKind::discoverable, kGroup | kOn, 0},
    {"join.list", CommandKind::join_list, 0, 0},
    {"join.approve", CommandKind::join_approve, kRequest, kName},
    {"join.deny", CommandKind::join_deny, kRequest, 0},
#endif
#if OPENTRAIL_SERVER_DIRECT
    {"direct.send", CommandKind::direct_send, kGroup | kMember | kChat | kText, 0},
    {"direct.delivery", CommandKind::direct_delivery, kGroup | kMember | kChat | kNumber, 0},
    {"direct.cancel", CommandKind::direct_cancel, kGroup | kMember | kChat | kNumber, 0},
    {"direct.status", CommandKind::direct_status, kGroup | kMember, 0},
    {"direct.check", CommandKind::direct_check, kGroup | kMember, 0},
#endif
};

std::string_view code_name(Code code) {
    switch (code) {
    case Code::ok: break;
    case Code::unsupported: return "unsupported";
    case Code::invalid: return "invalid";
    case Code::not_found: return "not_found";
    case Code::not_admin: return "not_admin";
    case Code::refused: return "refused";
    case Code::full: return "full";
    case Code::busy: return "busy";
    case Code::unavailable: return "unavailable";
    case Code::uncertain: return "uncertain";
    }
    return "uncertain";
}
std::string_view rule_name(LocationRule rule) {
    return rule == LocationRule::required ? "required" : rule == LocationRule::optional ? "optional" : "off";
}
std::string_view state_name(GroupState state) {
    return state == GroupState::ended ? "ended" : state == GroupState::left ? "left" : "active";
}

void number_field(Writer& w, std::string_view name, std::uint64_t value) {
    w.raw(",\"");
    w.raw(name);
    w.raw("\":");
    w.unsigned_number(value);
}
void string_field(Writer& w, std::string_view name, std::string_view value) {
    w.ch(',');
    w.field(name, value);
}
// 64-bit ids go as strings: a JSON number would lose digits.
void decimal_field(Writer& w, std::string_view name, std::uint64_t value) {
    w.raw(",\"");
    w.raw(name);
    w.raw("\":\"");
    w.unsigned_number(value);
    w.ch('"');
}
void bool_field(Writer& w, std::string_view name, bool value) {
    w.raw(",\"");
    w.raw(name);
    w.raw(value ? "\":true" : "\":false");
}
void result_start(Writer& w, std::string_view id, bool ok) {
    w.raw("{\"type\":\"result\",");
    w.field("id", id);
    bool_field(w, "ok", ok);
}
void group_fields(Writer& w, const GroupInfo& info) {
    if (info.name_size) string_field(w, "name", info.name_view());
    string_field(w, "rule", rule_name(info.rule));
    string_field(w, "state", state_name(info.state));
    bool_field(w, "admin", info.admin);
    number_field(w, "version", info.version);
#if OPENTRAIL_GROUPS_NEARBY
    if (info.discoverable) bool_field(w, "discoverable", *info.discoverable);
#endif
}
void delivery_fields(Writer& w, const DeliveryInfo& d) {
    number_field(w, "delivered", d.delivered);
    number_field(w, "total", d.total);
    number_field(w, "failed", d.failed);
    number_field(w, "noPair", d.no_pair);
}

void member_field(Writer& w, const MemberKey& member) {
    w.raw(",\"member\":\"");
    w.hex(member.data(), member.size());
    w.ch('"');
}

#if OPENTRAIL_GROUPS_NEARBY
bool is_join(CommandKind kind) {
    return kind == CommandKind::discoverable || kind == CommandKind::join_list || kind == CommandKind::join_approve ||
           kind == CommandKind::join_deny;
}
void join_fields(Writer& w, const JoinRequest& r) {
    string_field(w, "name", r.name_view());
    string_field(w, "code", {r.code.data(), r.code.size()});
    number_field(w, "expiresIn", r.expires_in_s);
    bool_field(w, "removedBefore", r.removed_before);
}
std::string_view join_reason(JoinState state) {
    switch (state) {
    case JoinState::joined: return "joined";
    case JoinState::denied: return "denied";
    case JoinState::expired: return "expired";
    case JoinState::replaced: return "replaced";
    case JoinState::open:
    case JoinState::failed: break;
    }
    return "failed";
}
#endif

#if OPENTRAIL_SERVER_DIRECT
bool is_direct(CommandKind kind) { return kind >= CommandKind::direct_send; }
bool chat_tag(std::string_view s, std::uint32_t& out) {
    if (s.size() != 8) return false;
    out = 0;
    for (const char c : s) {
        const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v < 0) return false;
        out = out << 4 | static_cast<std::uint32_t>(v);
    }
    return out != 0;  // no chat has the tag 0
}
void tag_hex(Writer& w, std::uint32_t tag) {
    const std::uint8_t bytes[] = {static_cast<std::uint8_t>(tag >> 24), static_cast<std::uint8_t>(tag >> 16),
                                  static_cast<std::uint8_t>(tag >> 8), static_cast<std::uint8_t>(tag)};
    w.hex(bytes, sizeof bytes);
}
void chat_field(Writer& w, std::uint32_t tag) {
    w.raw(",\"chat\":\"");
    tag_hex(w, tag);
    w.ch('"');
}
std::string_view direct_name(DirectState state) {
    switch (state) {
    case DirectState::ready: return "ready";
    case DirectState::off: return "off";
    case DirectState::app: return "app";
    case DirectState::unknown: break;
    }
    return "unknown";
}
std::string_view reason_name(DirectReason reason) {
    switch (reason) {
    case DirectReason::expired: return "expired";
    case DirectReason::off: return "off";
    case DirectReason::removed: return "removed";
    case DirectReason::ended: return "ended";
    case DirectReason::cancelled: return "cancelled";
    case DirectReason::restarted: return "restarted";
    case DirectReason::none: break;
    }
    return {};
}
void direct_delivery_fields(Writer& w, const DirectDelivery& d) {
    string_field(w, "state", d.state == DirectDelivery::State::waiting     ? "waiting"
                             : d.state == DirectDelivery::State::delivered ? "delivered" : "failed");
    if (d.state == DirectDelivery::State::failed && d.reason != DirectReason::none)
        string_field(w, "reason", reason_name(d.reason));
}

// A longer result would silently not be remembered, and a repeated id run again.
constexpr std::size_t kLongestDirectSend =
    sizeof(R"({"type":"result","id":"","ok":true,"group":"","member":"","chat":"","number":""})") - 1 +
    kServerIdBytes + 20 + 64 + 8 + 10;
constexpr std::size_t kLongestDirectCancel =
    kLongestDirectSend + sizeof(R"(,"state":"failed","reason":"restarted")") - 1;
static_assert(kLongestDirectSend <= CommandDesk::kRememberedBytes &&
              kLongestDirectCancel <= CommandDesk::kRememberedBytes);
#endif

bool changes(CommandKind kind) {
#if OPENTRAIL_SERVER_DIRECT
    if (kind == CommandKind::direct_send || kind == CommandKind::direct_cancel) return true;
#endif
#if OPENTRAIL_GROUPS_NEARBY
    if (is_join(kind)) return kind != CommandKind::join_list;
#endif
    return kind == CommandKind::create || kind == CommandKind::remove || kind == CommandKind::send ||
           kind == CommandKind::end || kind == CommandKind::forget;
}

}  // namespace

bool decode_command(const char* json, std::size_t size, Command& out) {
    out = {};
    if (!json || size > kCommandBytes) return false;
    Reader in(json, size);
    if (!in.take('{')) return false;
    unsigned seen = 0, bad = 0;
    bool is_command = false;
    // The payload fields share out.text; one command has at most one of them.
    std::array<char, 100> value{};
    CommandKind kind = CommandKind::unsupported;
    const Shape* shape = nullptr;
    if (!in.at('}')) {
        do {
            std::size_t n = 0;
            bool fits = true;
            in.space();
            if (!in.string(value.data(), value.size(), n, fits) || !in.take(':')) return false;
            unsigned field = 0;
            for (const auto& f : kFields)
                if (fits && f.first == std::string_view(value.data(), n)) field = f.second;
            if (field & seen) return false;  // a repeated key has no one meaning
            seen |= field;
            if (!in.at('"')) {
                if (!in.scalar()) return false;  // nested, or not JSON
                bad |= field;
                continue;
            }
            if (!in.string(value.data(), value.size(), n, fits)) return false;
            const std::string_view text(value.data(), n);
            if (!fits) {
                bad |= field;
                continue;
            }
            switch (field) {
            case kType: is_command = text == "command"; break;
            case kId:
                if (!usable_id(text)) return false;
                std::copy(text.begin(), text.end(), out.id.begin());
                out.id_size = static_cast<std::uint8_t>(n);
                break;
            case kCommand:
                for (const auto& s : kShapes)
                    if (s.name == text) shape = &s;
                if (shape) kind = shape->kind;
                break;
            case kGroup:
                if (!decimal(text, UINT64_MAX, out.group) || out.group == 0) bad |= field;
                break;
            case kNumber: {
                std::uint64_t v = 0;
                if (!decimal(text, UINT32_MAX, v)) bad |= field;
                out.number = static_cast<std::uint32_t>(v);
                break;
            }
            case kMember:
                if (!member_key(text, out.member)) bad |= field;
                break;
#if OPENTRAIL_SERVER_DIRECT
            case kChat:
                if (!chat_tag(text, out.chat)) bad |= field;
                break;
#endif
#if OPENTRAIL_GROUPS_NEARBY
            case kRequest:
                if (!decimal(text, UINT64_MAX, out.request) || out.request == 0) bad |= field;
                break;
            case kOn:
                out.on = text == "true";
                if (!out.on && text != "false") bad |= field;
                break;
#endif
            case kRule:
                if (text == "off") out.rule = LocationRule::off;
                else if (text == "optional") out.rule = LocationRule::optional;
                else if (text == "required") out.rule = LocationRule::required;
                else bad |= field;
                break;
            case kName:
            case kLabel:
            case kText:
                if (n == 0 || n > (field == kText ? kSendBytes : kGroupNameBytes) || out.text_size) {
                    bad |= field;
                    break;
                }
                std::copy(text.begin(), text.end(), out.text.begin());
                out.text_size = static_cast<std::uint8_t>(n);
                break;
            default: break;
            }
        } while (in.take(','));
    }
    if (!in.take('}') || !in.done() || !is_command || out.id_size == 0) return false;
    out.kind = kind;
    if (!(seen & kCommand) || (bad & kCommand)) {
        out.kind = CommandKind::unsupported;
        return true;
    }
    if (!shape) return true;
    // A field this command does not use is ignored, but text for one field is
    // never taken as another's.
    const unsigned payload = kName | kLabel | kText, used = shape->needs | shape->may;
    out.valid = (seen & shape->needs) == shape->needs && (bad & used) == 0 &&
                ((seen & payload & ~used) == 0 || (used & payload) == 0);
#if OPENTRAIL_GROUPS_NEARBY
    // A person's name is shorter than a group's.
    if (kind == CommandKind::join_approve && out.text_size > kNameBytes) out.valid = false;
#endif
    return true;
}

std::size_t encode_failure(char* out, std::size_t capacity, std::string_view id, Code code) {
    Writer w(out, capacity);
    result_start(w, id, false);
    string_field(w, "code", code_name(code));
    w.ch('}');
    return w.done();
}

std::size_t invite_code(char* out, std::size_t capacity, const std::uint8_t* invite, std::size_t size) {
    static constexpr char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    if (!invite || size == 0 || size > kInviteBytes) return 0;
    Writer w(out, capacity);
    w.raw("MESHTRAIL-INVITE-1:");
    for (std::size_t i = 0; i < size; i += 3) {
        const auto left = size - i;
        const std::uint32_t v = static_cast<std::uint32_t>(invite[i]) << 16 |
                                (left > 1 ? static_cast<std::uint32_t>(invite[i + 1]) << 8 : 0U) |
                                (left > 2 ? static_cast<std::uint32_t>(invite[i + 2]) : 0U);
        w.ch(digits[v >> 18 & 63]);
        w.ch(digits[v >> 12 & 63]);
        if (left > 1) w.ch(digits[v >> 6 & 63]);
        if (left > 2) w.ch(digits[v & 63]);
    }
    return w.done();
}

void SignalBook::note(const MemberKey& member, std::int16_t rssi_dbm, std::optional<std::int16_t> snr_quarter_db,
                      std::uint64_t now_ms) {
    if (rssi_dbm < -200 || rssi_dbm > 0) return;
    if (snr_quarter_db && (*snr_quarter_db < -160 || *snr_quarter_db > 160)) snr_quarter_db.reset();
    Place* place = nullptr;
    for (auto& p : places_)
        if (p.used && p.member == member) place = &p;
    if (!place)
        for (auto& p : places_)
            if (!place || (place->used && (!p.used || p.at < place->at))) place = &p;
    *place = {true, member, rssi_dbm, snr_quarter_db, now_ms};
}

std::optional<Signal> SignalBook::find(const MemberKey& member, std::uint64_t now_ms) const {
    for (const auto& p : places_)
        if (p.used && p.member == member)
            return Signal{p.rssi_dbm, p.snr_quarter_db,
                          static_cast<std::uint32_t>(now_ms > p.at ? (now_ms - p.at) / 1000 : 0)};
    return std::nullopt;
}

CommandQueue::Offer CommandQueue::offer(const Command& command, bool dev1) {
    if (!dev1) return Offer::ignored;
    if (count_ == kWaiting) return Offer::busy;
    waiting_[count_++] = command;
    return Offer::kept;
}

bool CommandQueue::finish(std::string_view id) {
    if (!count_ || waiting_[0].id_view() != id) return false;
    std::move(waiting_.begin() + 1, waiting_.end(), waiting_.begin());
    --count_;
    return true;
}

std::size_t CommandDesk::run(const Command& command, GroupPort& port, char* out, std::size_t capacity) {
    const auto id = command.id_view();
    if (id.empty()) return 0;
#if OPENTRAIL_SERVER_DIRECT
    // Before the remembered results: nothing of them goes over a plain link.
    if (is_direct(command.kind) && (!direct_ || !direct_->available()))
        return encode_failure(out, capacity, id, Code::unsupported);
#endif
#if OPENTRAIL_GROUPS_NEARBY
    // The same: whoever only answers as the server lets nobody into a group,
    // and learns nobody's name.
    if (is_join(command.kind) && (!command.secure || !joins_))
        return encode_failure(out, capacity, id, Code::unsupported);
    const auto mark = [&] {
        if (joins_ && command.secure && info_.admin && info_.state == GroupState::active)
            info_.discoverable = joins_->is_discoverable(info_.group);
    };
#else
    const auto mark = [] {};
#endif
    for (const auto& k : kept_)
        if (k.id_size && std::string_view(k.id.data(), k.id_size) == id) {
            if (k.size > capacity) return 0;
            std::copy_n(k.json.begin(), k.size, out);
            return k.size;
        }
    if (command.kind == CommandKind::unsupported) return encode_failure(out, capacity, id, Code::unsupported);
    if (!command.valid) return encode_failure(out, capacity, id, Code::invalid);

    Writer w(out, capacity);
    result_start(w, id, true);
    Code code = Code::uncertain;
    const auto version = [&] {
        // The change is made; a roster that cannot be read back now only
        // leaves the version out.
        if (port.info(command.group, info_) == Code::ok) number_field(w, "version", info_.version);
    };
    switch (command.kind) {
    case CommandKind::list: {
        std::array<std::uint64_t, kGroups> groups{};
        std::size_t count = 0;
        code = port.groups(groups, count);
        w.raw(",\"groups\":[");
        for (std::size_t i = 0; code == Code::ok && i < count; ++i) {
            code = port.info(groups[i], info_);
            if (code != Code::ok) break;
            mark();
            w.raw(i ? ",{\"group\":\"" : "{\"group\":\"");
            w.unsigned_number(info_.group);
            w.ch('"');
            if (info_.state == GroupState::left) {
                string_field(w, "state", "left");
            } else {
                group_fields(w, info_);
                number_field(w, "members", info_.member_count);
            }
            w.ch('}');
        }
        w.ch(']');
        break;
    }
    case CommandKind::create: {
        std::uint64_t group = 0;
        code = port.create(command.text_view(), command.rule, group);
        decimal_field(w, "group", group);
        number_field(w, "version", 1);
        break;
    }
    case CommandKind::invite: {
        code = port.invite(command.group, command.text_view(), invite_);
        std::array<char, 408> text{};
        const auto size = code == Code::ok ? invite_code(text.data(), text.size(), invite_.bytes.data(), invite_.size) : 0;
        if (code == Code::ok && size == 0) code = Code::uncertain;
        decimal_field(w, "group", command.group);
        string_field(w, "code", {text.data(), size});
        number_field(w, "expiresIn", invite_.expires_in_s);
        break;
    }
    case CommandKind::roster: {
        code = port.info(command.group, info_);
        if (code == Code::ok && info_.state == GroupState::left) code = Code::refused;
        if (code == Code::ok) mark();
        decimal_field(w, "group", command.group);
        group_fields(w, info_);
        w.raw(",\"members\":[");
        for (std::size_t i = 0; i < info_.member_count; ++i) {
            const auto& m = info_.members[i];
            w.raw(i ? ",{\"member\":\"" : "{\"member\":\"");
            w.hex(m.key.data(), m.key.size());
            w.ch('"');
            string_field(w, "name", m.name_view());
            string_field(w, "role", m.admin ? "admin" : "member");
            if (!m.self) {
                bool_field(w, "connected", m.connected);
                if (m.heard_ago_s) number_field(w, "heardAgo", *m.heard_ago_s);
                if (m.signal) {
                    w.raw(",\"rssi\":");
                    w.quarters(m.signal->rssi_dbm * 4);
                    if (m.signal->snr_quarter_db) {
                        w.raw(",\"snr\":");
                        w.quarters(*m.signal->snr_quarter_db);
                    }
                    number_field(w, "signalAgo", m.signal->ago_s);
                }
#if OPENTRAIL_SERVER_DIRECT
                if (m.direct) string_field(w, "direct", direct_name(*m.direct));
#endif
            }
            w.ch('}');
        }
        w.ch(']');
        break;
    }
    case CommandKind::remove:
        code = port.remove(command.group, command.member);
        decimal_field(w, "group", command.group);
        if (code == Code::ok) version();
        break;
    case CommandKind::send:
    case CommandKind::delivery: {
        DeliveryInfo d{};
        const bool send = command.kind == CommandKind::send;
        code = send ? port.send(command.group, command.text_view(), d) : port.delivery(command.group, command.number, d);
        decimal_field(w, "group", command.group);
        decimal_field(w, "number", d.number);
        if (send) {
            number_field(w, "sentTo", d.total);
            number_field(w, "noPair", d.no_pair);
        } else {
            delivery_fields(w, d);
        }
        break;
    }
    case CommandKind::end:
        code = port.end(command.group);
        decimal_field(w, "group", command.group);
        if (code == Code::ok) version();
        break;
    case CommandKind::forget:
        code = port.forget(command.group);
        decimal_field(w, "group", command.group);
        break;
#if OPENTRAIL_GROUPS_NEARBY
    case CommandKind::discoverable:
    case CommandKind::join_list:
    case CommandKind::join_approve:
    case CommandKind::join_deny: code = run_join(command, port, w); break;
#endif
#if OPENTRAIL_SERVER_DIRECT
    case CommandKind::direct_send:
    case CommandKind::direct_delivery:
    case CommandKind::direct_cancel:
    case CommandKind::direct_status:
    case CommandKind::direct_check: code = run_direct(command, port, w); break;
#endif
    case CommandKind::unsupported: break;
    }
    w.ch('}');
    auto size = code == Code::ok ? w.done() : encode_failure(out, capacity, id, code);
    if (size == 0) size = encode_failure(out, capacity, id, Code::uncertain);
    if (changes(command.kind) && size <= kRememberedBytes) {
        auto& k = kept_[next_];
        next_ = (next_ + 1) % kRemembered;
        std::copy(id.begin(), id.end(), k.id.begin());
        k.id_size = command.id_size;
        std::copy_n(out, size, k.json.begin());
        k.size = static_cast<std::uint16_t>(size);
    }
    return size;
}

#if OPENTRAIL_GROUPS_NEARBY
Code CommandDesk::run_join(const Command& command, GroupPort& port, Writer& w) {
    if (command.kind == CommandKind::join_list) {
        std::size_t count = 0;
        const auto code = joins_->requests(requests_, count);
        w.raw(",\"requests\":[");
        for (std::size_t i = 0; i < count; ++i) {
            w.raw(i ? ",{\"request\":\"" : "{\"request\":\"");
            w.unsigned_number(requests_[i].request);
            w.ch('"');
            decimal_field(w, "group", requests_[i].group);
            join_fields(w, requests_[i]);
            w.ch('}');
        }
        w.ch(']');
        return code;
    }
    if (command.kind == CommandKind::discoverable) {
        if (const auto code = port.info(command.group, info_); code != Code::ok) return code;
        if (info_.state == GroupState::left || !info_.admin) return Code::not_admin;
        if (info_.state != GroupState::active) return Code::refused;
        const auto code = joins_->discoverable(command.group, command.on);
        decimal_field(w, "group", command.group);
        bool_field(w, "on", command.on);
        return code;
    }
    std::uint64_t group = 0;
    const auto code = command.kind == CommandKind::join_approve
                          ? joins_->approve(command.request, command.text_view(), group)
                          : joins_->deny(command.request, group);
    decimal_field(w, "request", command.request);
    decimal_field(w, "group", group);
    return code;
}

namespace {
struct EventId {
    std::array<char, kIdBytes> text{};
    std::size_t size{0};
    // Unique across restarts: requests and invites are random numbers.
    EventId(std::string_view kind, const std::uint8_t (&bytes)[8]) {
        Writer w(text.data(), text.size());
        w.raw(kind);
        w.hex(bytes, sizeof bytes);
        size = w.done();
    }
    [[nodiscard]] std::string_view view() const { return {text.data(), size}; }
};
EventId request_event(std::string_view kind, std::uint64_t request) {
    std::uint8_t bytes[8];
    for (std::size_t i = 0; i < sizeof bytes; ++i) bytes[i] = static_cast<std::uint8_t>(request >> (56 - 8 * i));
    return {kind, bytes};
}
EventId invite_event(const InviteInfo& invite) {
    std::uint8_t bytes[8]{};
    // Of its signature, which no two invites share.
    if (invite.size >= 24) std::copy_n(invite.bytes.begin() + invite.size - 24, sizeof bytes, bytes);
    return {"iv-", bytes};
}
void join_event(Writer& w, std::string_view id, std::string_view event, std::uint64_t group) {
    w.raw("{\"type\":\"event\",");
    w.field("id", id);
    string_field(w, "event", event);
    decimal_field(w, "group", group);
}
bool finish_event(Writer& w, std::string_view id, const std::array<char, kMessageBytes>& json, JoinWatch::Sink& sink) {
    w.ch('}');
    const auto size = w.done();
    return size == 0 || sink.push(id, json.data(), size);  // 0: it never fits, so it is not offered again
}
}  // namespace

void JoinWatch::invited(std::uint64_t group, const InviteInfo& invite, std::uint64_t now_ms, Sink& sink) {
    Invite* place = nullptr;
    for (auto& i : invites_)
        if (i.group == group) place = &i;
    if (!place)
        for (auto& i : invites_)
            if (!place || (place->group != 0 && (i.group == 0 || i.until_ms < place->until_ms))) place = &i;
    // A late word about an older invite would take the new code off the page.
    if (place->group == group) sink.drop(invite_event(place->info).view());
    *place = {group, invite, now_ms + std::uint64_t{invite.expires_in_s} * 1000};
}

bool JoinWatch::look(JoinPort& port, Sink& sink, std::uint64_t now_ms) {
    std::array<char, kMessageBytes> json{};
    bool all = true;
    for (auto& t : told_) {
        if (t.request == 0) continue;
        const auto state = port.state(t.request);
        if (state == JoinState::open) continue;
        // The server may have it already, so the end is told all the same.
        sink.drop(request_event("jr-", t.request).view());
        const auto id = request_event("je-", t.request);
        Writer w(json.data(), json.size());
        join_event(w, id.view(), "join.ended", t.group);
        decimal_field(w, "request", t.request);
        string_field(w, "reason", join_reason(state));
        if (finish_event(w, id.view(), json, sink)) t = {};
        else all = false;
    }
    std::size_t cards = 0;
    bool read = false;
    for (std::size_t i = 0; i < kJoinRequests; ++i) {
        const auto request = port.waiting(i);
        if (request == 0) break;
        const auto has = [&](std::uint64_t id) {
            return std::find_if(told_.begin(), told_.end(), [&](const Told& t) { return t.request == id; });
        };
        if (has(request) != told_.end()) continue;
        const auto place = has(0);
        // Names and codes are read only when there is a new one.
        if (!read && port.requests(cards_, cards) != Code::ok) cards = 0;
        read = true;
        const auto card = std::find_if(cards_.begin(), cards_.begin() + cards,
                                       [&](const JoinRequest& r) { return r.request == request; });
        if (place == told_.end() || card == cards_.begin() + cards) {
            all = false;
            continue;
        }
        const auto id = request_event("jr-", request);
        Writer w(json.data(), json.size());
        join_event(w, id.view(), "join.requested", card->group);
        decimal_field(w, "request", request);
        join_fields(w, *card);
        if (finish_event(w, id.view(), json, sink)) *place = {request, card->group};
        else all = false;
    }
    for (auto& i : invites_) {
        if (i.group == 0) continue;
        if (now_ms < i.until_ms) {
            if (port.invite_lives(i.info)) continue;
            const auto id = invite_event(i.info);
            Writer w(json.data(), json.size());
            join_event(w, id.view(), "invite.ended", i.group);
            if (!finish_event(w, id.view(), json, sink)) {
                all = false;
                continue;
            }
        }
        // Still kept: a message about it may wait for the server until it is
        // replaced by a newer invite.
        i.until_ms = 0;
    }
    return all;
}
#endif

#if OPENTRAIL_SERVER_DIRECT
Code CommandDesk::run_direct(const Command& command, GroupPort& port, Writer& w) {
    if (const auto code = port.info(command.group, info_); code != Code::ok) return code;
    if (info_.state == GroupState::left || !info_.admin) return Code::not_admin;
    const auto end = info_.members.begin() + info_.member_count;
    const auto member = std::find_if(info_.members.begin(), end,
                                     [&](const MemberInfo& m) { return m.key == command.member; });
    if (member != end && (member->self || member->admin)) return Code::refused;
    decimal_field(w, "group", command.group);
    member_field(w, command.member);
    // What became of a text can be asked, and a waiting one taken back, also
    // after the group ended or the member went.
    if (command.kind == CommandKind::direct_delivery || command.kind == CommandKind::direct_cancel) {
        DirectDelivery d{};
        const auto code = command.kind == CommandKind::direct_cancel
                              ? direct_->cancel(command.group, command.member, command.chat, command.number, d)
                              : direct_->delivery(command.group, command.member, command.chat, command.number, d);
        chat_field(w, command.chat);
        decimal_field(w, "number", command.number);
        direct_delivery_fields(w, d);
        return code;
    }
    if (info_.state != GroupState::active) return Code::refused;
    if (member == end) return Code::not_found;
    if (command.kind == CommandKind::direct_send) {
        std::uint32_t number = 0;
        const auto code = direct_->send(command.group, command.member, command.chat, command.text_view(), number);
        chat_field(w, command.chat);
        decimal_field(w, "number", number);
        return code;
    }
    if (command.kind == CommandKind::direct_check) {
        DirectState state{};
        const auto code = direct_->check(command.group, command.member, state);
        string_field(w, "direct", direct_name(state));
        return code;
    }
    DirectStatus status{};
    const auto code = direct_->status(command.group, command.member, status);
    string_field(w, "direct", direct_name(status.direct));
    if (status.chat) chat_field(w, status.chat);
    decimal_field(w, "lastSent", status.last_sent);
    number_field(w, "waiting", status.waiting);
    return code;
}

std::size_t direct_text_id(char* out, std::size_t capacity, std::uint32_t chat, std::uint32_t number) {
    Writer w(out, capacity);
    w.raw("d-");
    tag_hex(w, chat);
    w.ch('-');
    w.unsigned_number(number);
    return w.done();
}

std::size_t encode_direct_text(char* out, std::size_t capacity, const DirectText& text) {
    if (text.group == 0 || text.name.empty() || text.name.size() > kNameBytes || text.chat == 0 || text.number == 0 ||
        !text.text || text.size == 0 || text.size > kSendBytes)
        return 0;
    std::array<char, kIdBytes> id{};
    const auto id_size = direct_text_id(id.data(), id.size(), text.chat, text.number);
    Writer w(out, capacity);
    w.raw("{\"type\":\"direct_text\",");
    w.field("id", {id.data(), id_size});
    decimal_field(w, "group", text.group);
    member_field(w, text.member);
    string_field(w, "name", text.name);
    chat_field(w, text.chat);
    decimal_field(w, "number", text.number);
    number_field(w, "missing", text.missing);
    w.raw(",\"text\":\"");
    w.escaped(text.text, text.size);
    w.raw("\"}");
    return w.done();
}

namespace {
void direct_event(Writer& w, std::string_view id, std::string_view event, std::uint64_t group,
                  const MemberKey& member) {
    w.raw("{\"type\":\"event\",");
    w.field("id", id);
    string_field(w, "event", event);
    decimal_field(w, "group", group);
    member_field(w, member);
}
}  // namespace

std::size_t encode_direct_delivery(char* out, std::size_t capacity, std::string_view id, std::uint64_t group,
                                   const MemberKey& member, std::uint32_t chat, std::uint32_t number,
                                   const DirectDelivery& delivery) {
    if (!usable_id(id) || group == 0 || chat == 0 || number == 0) return 0;
    Writer w(out, capacity);
    direct_event(w, id, "direct.delivery", group, member);
    chat_field(w, chat);
    decimal_field(w, "number", number);
    direct_delivery_fields(w, delivery);
    w.ch('}');
    return w.done();
}

std::size_t encode_direct_changed(char* out, std::size_t capacity, std::string_view id, std::uint64_t group,
                                  const MemberKey& member, DirectState direct) {
    if (!usable_id(id) || group == 0) return 0;
    Writer w(out, capacity);
    direct_event(w, id, "direct.changed", group, member);
    string_field(w, "direct", direct_name(direct));
    w.ch('}');
    return w.done();
}
#endif

std::size_t encode_event(char* out, std::size_t capacity, std::string_view id, const GroupEvent& event) {
    const bool about_member = event.kind != EventKind::ended;
    if (!usable_id(id) || event.group == 0 || (about_member && !event.member)) return 0;
    Writer w(out, capacity);
    w.raw("{\"type\":\"event\",");
    w.field("id", id);
    string_field(w, "event", event.kind == EventKind::joined ? "member.joined"
                             : event.kind == EventKind::left ? "member.left" : "group.ended");
    decimal_field(w, "group", event.group);
    number_field(w, "version", event.version);
    if (about_member) {
        member_field(w, event.member->key);
        string_field(w, "name", event.member->name_view());
    }
    w.ch('}');
    return w.done();
}

std::string_view RosterWatch::name_of(std::uint64_t group, const MemberKey& member) const {
    for (const auto& known : known_) {
        if (group == 0 || known.group != group) continue;
        for (std::size_t i = 0; i < known.member_count; ++i)
            if (known.members[i].key == member) return known.members[i].name_view();
    }
    return {};
}

bool RosterWatch::look(GroupPort& port, Sink& sink) {
    std::array<std::uint64_t, kGroups> groups{};
    std::size_t count = 0;
    if (port.groups(groups, count) != Code::ok) return false;
    for (auto& k : known_)
        if (k.group && std::find(groups.begin(), groups.begin() + count, k.group) == groups.begin() + count) k = {};
    bool all = true;
    for (std::size_t i = 0; i < count; ++i) {
        if (port.info(groups[i], info_) != Code::ok) {
            all = false;
            continue;
        }
        if (info_.state == GroupState::left) continue;
        auto known = std::find_if(known_.begin(), known_.end(), [&](const Known& k) { return k.group == groups[i]; });
        if (known == known_.end()) {
            known = std::find_if(known_.begin(), known_.end(), [](const Known& k) { return k.group == 0; });
            if (known == known_.end()) continue;
            known->group = groups[i];
            known->ended = info_.state == GroupState::ended;
            known->members = info_.members;
            known->member_count = info_.member_count;
            continue;
        }
        const auto listed = [](const auto& members, std::size_t n, const MemberKey& key) {
            return std::any_of(members.begin(), members.begin() + n, [&](const MemberInfo& m) { return m.key == key; });
        };
        // A member that stays may have a new name.
        for (std::size_t m = 0; m < known->member_count; ++m)
            for (std::size_t n = 0; n < info_.member_count; ++n)
                if (info_.members[n].key == known->members[m].key) known->members[m] = info_.members[n];
        bool taken = true;
        // Each change is remembered as it is taken, so none goes twice.
        for (std::size_t m = 0; taken && m < known->member_count;) {
            if (listed(info_.members, info_.member_count, known->members[m].key)) {
                ++m;
                continue;
            }
            taken = sink.take({EventKind::left, groups[i], info_.version, &known->members[m]});
            if (!taken) break;
            std::copy(known->members.begin() + m + 1, known->members.begin() + known->member_count,
                      known->members.begin() + m);
            --known->member_count;
        }
        for (std::size_t m = 0; taken && m < info_.member_count; ++m) {
            if (listed(known->members, known->member_count, info_.members[m].key)) continue;
            taken = sink.take({EventKind::joined, groups[i], info_.version, &info_.members[m]});
            if (taken) known->members[known->member_count++] = info_.members[m];
        }
        if (taken && info_.state == GroupState::ended && !known->ended) {
            taken = sink.take({EventKind::ended, groups[i], info_.version, nullptr});
            if (taken) known->ended = true;
        }
        all = all && taken;
    }
    return all;
}

}  // namespace opentrail::gateway
