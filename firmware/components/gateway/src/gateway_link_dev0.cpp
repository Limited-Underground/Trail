#include "opentrail/gateway_link_dev0.hpp"

#include <algorithm>
#include <cstring>

#include "json_writer.hpp"

namespace opentrail::gateway {
namespace {

bool id_valid(std::string_view id) {
    return !id.empty() && id.size() <= kIdBytes &&
           std::all_of(id.begin(), id.end(), [](char c) { return c > 0x20 && c < 0x7f && c != '"' && c != '\\'; });
}
bool key_valid(std::string_view key) {
    return key.size() == 64 &&
           std::all_of(key.begin(), key.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}
bool name_valid(std::string_view name) { return !name.empty() && name.size() <= kNameBytes; }

void member_fields(Writer& w, std::string_view type, std::string_view id, const MemberKey& member,
                   std::string_view name) {
    w.ch('{');
    w.field("type", type);
    w.ch(',');
    w.field("id", id);
    w.raw(",\"member\":\"");
    w.hex(member.data(), member.size());
    w.raw("\",");
    w.field("name", name);
}

constexpr char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// Where the value of field `name` starts in a flat JSON object, or npos.
std::size_t value_at(std::string_view json, std::string_view name) {
    std::size_t from = 0;
    while (true) {
        const auto at = json.find(name, from);
        if (at == std::string_view::npos) return at;
        from = at + name.size();
        if (at == 0 || json[at - 1] != '"' || from >= json.size() || json[from] != '"') continue;
        auto i = from + 1;
        while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i;
        if (i >= json.size() || json[i] != ':') continue;
        ++i;
        while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i;
        return i;
    }
}

// The value of string field `name`: the bytes between its quotes (no
// unescaping; ids and types never need it). False if absent.
bool string_field(std::string_view json, std::string_view name, std::string_view& out) {
    const auto i = value_at(json, name);
    if (i >= json.size() || json[i] != '"') return false;
    const auto start = i + 1;
    auto end = start;
    while (end < json.size() && json[end] != '"') {
        if (json[end] == '\\') ++end;
        ++end;
    }
    if (end >= json.size()) return false;
    out = json.substr(start, end - start);
    return true;
}

// Exactly `true`, as the whole value.
bool true_field(std::string_view json, std::string_view name) {
    const auto i = value_at(json, name);
    if (i >= json.size() || json.substr(i, 4) != "true") return false;
    const auto end = json.find_first_not_of(" \t\r\n", i + 4);
    return end != std::string_view::npos && (json[end] == ',' || json[end] == '}');
}

}  // namespace

std::size_t encode_hello(char* out, std::size_t capacity, std::string_view gateway, std::string_view firmware,
                         std::string_view boot, bool position_groups, bool direct_messages, std::string_view key) {
    if (!name_valid(gateway) || !(key.empty() || key_valid(key))) return 0;
    Writer w(out, capacity);
    w.ch('{');
    w.field("type", "hello");
    w.ch(',');
    w.field("gateway", gateway);
    if (!firmware.empty()) {
        w.ch(',');
        w.field("firmware", firmware.substr(0, 64));
    }
    if (!boot.empty()) {
        w.raw(",\"protocol\":\"dev-1\",");
        w.field("boot", boot);
    }
    if (position_groups) w.raw(",\"positionGroups\":true");
    if (direct_messages) w.raw(",\"directMessages\":true");
    if (!key.empty()) {
        w.ch(',');
        w.field("key", key);
    }
    w.ch('}');
    return w.done();
}

std::size_t encode_ping(char* out, std::size_t capacity) {
    Writer w(out, capacity);
    w.raw("{\"type\":\"ping\"}");
    return w.done();
}

std::size_t encode_position(char* out, std::size_t capacity, std::string_view id, const MemberKey& member,
                            std::string_view name, std::int32_t latitude_e4, std::int32_t longitude_e4,
                            std::uint64_t group) {
    if (!id_valid(id) || !name_valid(name) || group == 0 || latitude_e4 < -900000 || latitude_e4 > 900000 ||
        longitude_e4 < -1800000 || longitude_e4 > 1800000)
        return 0;
    Writer w(out, capacity);
    member_fields(w, "position", id, member, name);
    w.raw(",\"lat\":");
    w.degrees(latitude_e4);
    w.raw(",\"lon\":");
    w.degrees(longitude_e4);
    w.raw(",\"group\":\"");
    w.unsigned_number(group);
    w.raw("\"}");
    return w.done();
}

std::size_t encode_position_gone(char* out, std::size_t capacity, std::string_view id, const MemberKey& member,
                                 std::uint64_t group) {
    if (!id_valid(id) || group == 0) return 0;
    Writer w(out, capacity);
    w.ch('{');
    w.field("type", "position_gone");
    w.ch(',');
    w.field("id", id);
    w.raw(",\"member\":\"");
    w.hex(member.data(), member.size());
    w.raw("\",\"group\":\"");
    w.unsigned_number(group);
    w.raw("\"}");
    return w.done();
}

std::size_t encode_group_text(char* out, std::size_t capacity, std::string_view id, std::uint64_t group,
                              const MemberKey& member, std::string_view name, const std::uint8_t* text,
                              std::size_t size) {
    if (!id_valid(id) || !name_valid(name) || group == 0 || !text || size == 0 || size > kTextBytes) return 0;
    Writer w(out, capacity);
    member_fields(w, "group_text", id, member, name);
    w.raw(",\"group\":\"");
    w.unsigned_number(group);
    w.raw("\",\"text\":\"");
    w.escaped(text, size);
    w.raw("\"}");
    return w.done();
}

std::size_t text_id(char* out, std::size_t capacity, std::uint64_t group, const MemberKey& sender,
                    std::uint32_t number) {
    Writer w(out, capacity);
    w.raw("t-");
    w.unsigned_number(group);
    w.ch('-');
    w.hex(sender.data(), 4);
    w.ch('-');
    w.unsigned_number(number);
    return w.done();
}

std::size_t member_name(const MemberKey& member, char* out, std::size_t capacity) {
    Writer w(out, capacity);
    w.raw("Member ");
    w.hex(member.data(), 4);
    return w.done();
}

bool decode_server(const char* json, std::size_t size, ServerMessage& out) {
    out = {};
    if (!json || size < 2) return false;
    const std::string_view text(json, size);
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos || text[first] != '{') return false;
    std::string_view type;
    if (!string_field(text, "type", type)) return false;
    if (type == "welcome") out.type = ServerType::welcome;
    else if (type == "pong") out.type = ServerType::pong;
    else if (type == "ack") out.type = ServerType::ack;
    else if (type == "error") out.type = ServerType::error;
    else if (type == "command") out.type = ServerType::command;
    std::string_view id;
    if (string_field(text, "id", id) && id.size() <= out.id.size()) {
        std::copy(id.begin(), id.end(), out.id.begin());
        out.id_size = id.size();
    }
    std::string_view protocol;
    out.dev1 = out.type == ServerType::welcome && string_field(text, "protocol", protocol) && protocol == "dev-1";
    out.direct = out.dev1 && true_field(text, "directMessages");
    std::string_view code;
    out.key_refused = out.type == ServerType::error && out.id_size == 0 && string_field(text, "code", code) &&
                      code == "key_refused";
    return true;
}

std::size_t websocket_request(char* out, std::size_t capacity, std::string_view host, std::uint16_t port,
                              std::string_view path, const std::array<std::uint8_t, 16>& key) {
    if (host.empty() || path.empty() || path.front() != '/') return 0;
    Writer w(out, capacity);
    w.raw("GET ");
    w.raw(path);
    w.raw(" HTTP/1.1\r\nHost: ");
    w.raw(host);
    if (port != 80) {
        w.ch(':');
        w.unsigned_number(port);
    }
    w.raw("\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: ");
    for (std::size_t i = 0; i < key.size(); i += 3) {
        const std::uint32_t a = key[i], b = i + 1 < key.size() ? key[i + 1] : 0, c = i + 2 < key.size() ? key[i + 2] : 0;
        const std::uint32_t v = (a << 16) | (b << 8) | c;
        w.ch(kBase64[(v >> 18) & 63]);
        w.ch(kBase64[(v >> 12) & 63]);
        w.ch(i + 1 < key.size() ? kBase64[(v >> 6) & 63] : '=');
        w.ch(i + 2 < key.size() ? kBase64[v & 63] : '=');
    }
    w.raw("\r\nSec-WebSocket-Version: 13\r\n\r\n");
    return w.done();
}

bool websocket_accepted(const char* response, std::size_t size) {
    if (!response) return false;
    const std::string_view text(response, size);
    return text.find("\r\n\r\n") != std::string_view::npos && text.size() >= 12 && text.substr(0, 9) == "HTTP/1.1 " &&
           text.substr(9, 3) == "101";
}

std::size_t websocket_frame(std::uint8_t* out, std::size_t capacity, std::uint8_t opcode, const std::uint8_t* payload,
                            std::size_t size, const std::array<std::uint8_t, 4>& mask) {
    if (!out || (size && !payload) || opcode > 0xf || (opcode >= 0x8 && size > 125)) return 0;
    std::size_t header = 2 + (size > 125 ? (size > 0xffff ? 8 : 2) : 0) + 4;
    if (header + size > capacity) return 0;
    out[0] = static_cast<std::uint8_t>(0x80 | opcode);
    std::size_t at = 2;
    if (size <= 125) {
        out[1] = static_cast<std::uint8_t>(0x80 | size);
    } else if (size <= 0xffff) {
        out[1] = 0x80 | 126;
        out[2] = static_cast<std::uint8_t>(size >> 8);
        out[3] = static_cast<std::uint8_t>(size);
        at = 4;
    } else {
        out[1] = 0x80 | 127;
        for (int k = 0; k < 8; ++k) out[2 + k] = static_cast<std::uint8_t>(static_cast<std::uint64_t>(size) >> (56 - 8 * k));
        at = 10;
    }
    std::copy(mask.begin(), mask.end(), out + at);
    at += 4;
    for (std::size_t i = 0; i < size; ++i) out[at + i] = payload[i] ^ mask[i % 4];
    return at + size;
}

FrameParse websocket_parse(const std::uint8_t* data, std::size_t size, std::uint64_t limit, FrameHeader& out) {
    out = {};
    if (!data || size < 2) return FrameParse::need_more;
    if (data[0] & 0x70) return FrameParse::invalid;  // reserved bits (no extensions agreed)
    if (data[1] & 0x80) return FrameParse::invalid;  // a server frame is never masked
    out.fin = (data[0] & 0x80) != 0;
    out.opcode = data[0] & 0x0f;
    std::uint64_t length = data[1] & 0x7f;
    std::size_t header = 2;
    if (length == 126) {
        if (size < 4) return FrameParse::need_more;
        length = (static_cast<std::uint64_t>(data[2]) << 8) | data[3];
        header = 4;
    } else if (length == 127) {
        if (size < 10) return FrameParse::need_more;
        length = 0;
        for (int k = 0; k < 8; ++k) length = (length << 8) | data[2 + k];
        header = 10;
    }
    if (out.opcode >= 0x8 && (length > 125 || !out.fin)) return FrameParse::invalid;
    if (length > limit) return FrameParse::invalid;
    out.length = length;
    out.header_bytes = header;
    return FrameParse::ok;
}

bool Outbox::push(Kind kind, std::uint32_t serial, const MemberKey& member, std::string_view id, const char* json,
                  std::size_t size, std::uint64_t group, std::uint64_t heard_at) {
    if (!json || size == 0 || size > kMessageBytes || id.empty() || id.size() > kIdBytes) return false;
    if (kind == Kind::position && json[size - 1] != '}') return false;  // write() adds to it
    if (kind == Kind::text && !text_room()) return false;
    Entry* slot = nullptr;
    if (kind == Kind::position)
        for (auto& e : slots_)
            if (e.used && e.kind == Kind::position && e.member == member && e.group == group) slot = &e;
    if (!slot)
        for (auto& e : slots_)
            if (!e.used) {
                slot = &e;
                break;
            }
    if (!slot) return false;
    *slot = {};
    slot->used = true;
    slot->kind = kind;
    slot->serial = serial;
    slot->member = member;
    slot->group = group;
    slot->heard_at = heard_at;
    std::copy(id.begin(), id.end(), slot->id.begin());
    slot->id_size = static_cast<std::uint8_t>(id.size());
    std::copy_n(json, size, slot->json.begin());
    slot->size = static_cast<std::uint16_t>(size);
    slot->order = next_order_++;
    return true;
}

std::size_t Outbox::write(const Entry& entry, std::uint64_t now_ms, char* out, std::size_t capacity) {
    if (!entry.used) return 0;
    Writer w(out, capacity);
    if (entry.kind != Kind::position) {
        w.raw({entry.json.data(), entry.size});
        return w.done();
    }
    w.raw({entry.json.data(), static_cast<std::size_t>(entry.size - 1)});
    w.raw(",\"heardAgo\":");
    w.unsigned_number(now_ms > entry.heard_at ? (now_ms - entry.heard_at) / 1000 : 0);
    w.ch('}');
    return w.done();
}

Outbox::Entry* Outbox::due(std::uint64_t now_ms) {
    Entry* best = nullptr;
    for (auto& e : slots_) {
        if (!e.used) continue;
        if (e.sent && now_ms >= e.sent_at && now_ms - e.sent_at < kResendMs) continue;
        if (!best || e.order < best->order) best = &e;
    }
    return best;
}

void Outbox::mark_sent(Entry& entry, std::uint64_t now_ms) {
    entry.sent = true;
    entry.sent_at = now_ms;
}

bool Outbox::ack(std::string_view id) {
    for (auto& e : slots_)
        if (e.used && e.id_view() == id) {
            e = {};
            return true;
        }
    return false;
}

void Outbox::link_lost() {
    for (auto& e : slots_) e.sent = false;
}

std::optional<std::uint32_t> Outbox::lowest_text_serial() const {
    std::optional<std::uint32_t> lowest;
    for (const auto& e : slots_)
        if (e.used && e.kind == Kind::text && (!lowest || e.serial < *lowest)) lowest = e.serial;
    return lowest;
}

bool Outbox::text_room() const {
    const auto texts = std::count_if(slots_.begin(), slots_.end(),
                                     [](const Entry& e) { return e.used && e.kind == Kind::text; });
    return static_cast<std::size_t>(texts) < kTexts && !full();
}

std::size_t Outbox::used() const {
    return static_cast<std::size_t>(std::count_if(slots_.begin(), slots_.end(), [](const Entry& e) { return e.used; }));
}

const PositionBook::Row* PositionBook::find(std::uint64_t group, const MemberKey& member) const {
    for (const auto& row : rows_)
        if (row.used && row.group == group && row.member == member) return &row;
    return nullptr;
}

// Something heard before what was given last is never due: it is not the last
// word any more.
bool PositionBook::position_due(std::uint64_t group, const MemberKey& member, std::int32_t latitude_e4,
                                std::int32_t longitude_e4, std::uint64_t heard_at, std::uint64_t now_ms) const {
    const auto* row = find(group, member);
    if (!row) return true;
    if (heard_at < row->heard_at) return false;
    return row->stop || row->latitude_e4 != latitude_e4 || row->longitude_e4 != longitude_e4 ||
           now_ms - row->given_at >= kRepeatMs;
}

bool PositionBook::stop_due(std::uint64_t group, const MemberKey& member, std::uint64_t heard_at) const {
    const auto* row = find(group, member);
    if (!row) return true;
    return row->stop ? heard_at > row->heard_at : heard_at >= row->heard_at;
}

void PositionBook::position_given(std::uint64_t group, const MemberKey& member, std::int32_t latitude_e4,
                                  std::int32_t longitude_e4, std::uint64_t heard_at, std::uint64_t now_ms) {
    keep({true, false, group, member, latitude_e4, longitude_e4, heard_at, now_ms});
}

void PositionBook::stop_given(std::uint64_t group, const MemberKey& member, std::uint64_t heard_at,
                              std::uint64_t now_ms) {
    keep({true, true, group, member, 0, 0, heard_at, now_ms});
}

void PositionBook::keep(const Row& row) {
    // Its own row, else a free one, else the one given longest ago.
    auto* slot = const_cast<Row*>(find(row.group, row.member));
    if (!slot)
        slot = &*std::min_element(rows_.begin(), rows_.end(), [](const Row& a, const Row& b) {
            return a.used != b.used ? !a.used : a.given_at < b.given_at;
        });
    *slot = row;
}

}  // namespace opentrail::gateway
