// Gateway build (D-374, D-385): the dev-0 link's JSON, WebSocket framing and
// outbox, host-tested against Trail-Server docs/contracts/gateway-link-dev.md.

#include "opentrail/gateway_link_dev0.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using namespace opentrail::gateway;

namespace {

unsigned groups = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", what);
        std::exit(1);
    }
}

std::string text_of(const char* buf, std::size_t n) { return std::string(buf, n); }

MemberKey key_of(std::uint8_t seed) {
    MemberKey k{};
    for (std::size_t i = 0; i < k.size(); ++i) k[i] = static_cast<std::uint8_t>(seed + i);
    return k;
}

void test_messages() {
    char buf[kMessageBytes];
    auto n = encode_hello(buf, sizeof buf, "TS gateway A", "meshtrail 0.1 \"dev\"");
    expect(text_of(buf, n) == R"({"type":"hello","gateway":"TS gateway A","firmware":"meshtrail 0.1 \"dev\""})", "hello");
    n = encode_hello(buf, sizeof buf, "g", "f", "0000000a", true, true);
    expect(text_of(buf, n).find(R"("positionGroups":true,"directMessages":true})") != std::string::npos, "hello offers them");
    n = encode_hello(buf, sizeof buf, "g", "f", "0000000a", true);
    expect(text_of(buf, n).find("directMessages") == std::string::npos, "or says nothing about them");
    expect(encode_hello(buf, sizeof buf, "", "x") == 0, "a gateway name is required");
    expect(encode_hello(buf, sizeof buf, std::string(33, 'g'), "") == 0, "gateway name at most 32 bytes");
    n = encode_hello(buf, sizeof buf, "g", std::string(80, 'f'));
    expect(text_of(buf, n) == "{\"type\":\"hello\",\"gateway\":\"g\",\"firmware\":\"" + std::string(64, 'f') + "\"}",
           "firmware cut to 64 bytes");
    n = encode_ping(buf, sizeof buf);
    expect(text_of(buf, n) == R"({"type":"ping"})", "ping");
    expect(!ping_due(1000, 1000) && !ping_due(1000, 30999) && ping_due(1000, 31000), "ping after 30 s of silence");
    expect(!ping_due(5000, 4000), "no ping when the last send is ahead of the clock read");

    const auto member = key_of(0x10);
    char name[kNameBytes];
    const auto name_size = member_name(member, name, sizeof name);
    expect(text_of(name, name_size) == "Member 10111213", "default member name");
    char id[kIdBytes];
    auto id_size = text_id(id, sizeof id, 18446744073709551615ULL, member, 4294967295U);
    expect(text_of(id, id_size) == "t-18446744073709551615-10111213-4294967295", "the longest text id fits");
    expect(text_id(id, 10, 1, member, 1) == 0, "too small a buffer gives no id");
    n = encode_position(buf, sizeof buf, "p-1", member, {name, name_size}, 363000, -847005, 42);
    expect(text_of(buf, n) ==
               "{\"type\":\"position\",\"id\":\"p-1\",\"member\":\"101112131415161718191a1b1c1d1e1f"
               "202122232425262728292a2b2c2d2e2f\",\"name\":\"Member 10111213\",\"lat\":36.3000,\"lon\":-84.7005,\"group\":\"42\"}",
           "position");
    n = encode_position(buf, sizeof buf, "p-2", member, "n", -5, 7, 1);
    expect(text_of(buf, n).find("\"lat\":-0.0005,\"lon\":0.0007,\"group\":\"1\"}") != std::string::npos, "small coordinates");
    expect(encode_position(buf, sizeof buf, "p-3", member, "n", 900001, 0, 1) == 0, "latitude range");
    expect(encode_position(buf, sizeof buf, "p-3", member, "n", 0, -1800001, 1) == 0, "longitude range");
    expect(encode_position(buf, sizeof buf, "", member, "n", 0, 0, 1) == 0, "an id is required");
    expect(encode_position(buf, sizeof buf, "a\"b", member, "n", 0, 0, 1) == 0, "an id never needs escaping");
    expect(encode_position(buf, sizeof buf, "p-3", member, "n", 0, 0, 0) == 0, "a position needs its group");
    n = encode_position_gone(buf, sizeof buf, "p-4", member, 18446744073709551615ULL);
    expect(text_of(buf, n) ==
               "{\"type\":\"position_gone\",\"id\":\"p-4\",\"member\":\"101112131415161718191a1b1c1d1e1f"
               "202122232425262728292a2b2c2d2e2f\",\"group\":\"18446744073709551615\"}",
           "position gone");
    expect(encode_position_gone(buf, sizeof buf, "p-4", member, 0) == 0, "a stop needs its group");
    expect(encode_position_gone(buf, sizeof buf, "", member, 1) == 0, "a stop needs an id");

    const std::uint8_t hello[] = {'h', 'i', ' ', '"', '\\', '\n', 0xc3, 0xa9};
    n = encode_group_text(buf, sizeof buf, "t-7", 12345678901234567890ULL, member, "Bench B", hello, sizeof hello);
    expect(text_of(buf, n).find(R"("name":"Bench B","group":"12345678901234567890","text":"hi \"\\?)"
                                "\xc3\xa9\"}") != std::string::npos,
           "group text: decimal group, escaped text, UTF-8 kept");
    const std::uint8_t broken[] = {'a', 0xc3, 'b', 0xff, 0xed, 0xa0, 0x80, 0xf0, 0x9f, 0x98, 0x80};
    n = encode_group_text(buf, sizeof buf, "t-8", 1, member, "n", broken, sizeof broken);
    expect(text_of(buf, n).find("\"text\":\"a?b????\xf0\x9f\x98\x80\"}") != std::string::npos,
           "invalid UTF-8 and surrogates become ?");
    const std::string ninety(90, 'x'), ninety_one(91, 'x');
    expect(encode_group_text(buf, sizeof buf, "t-9", 1, member, "n",
                             reinterpret_cast<const std::uint8_t*>(ninety.data()), ninety.size()) != 0,
           "90 bytes of text");
    expect(encode_group_text(buf, sizeof buf, "t-9", 1, member, "n",
                             reinterpret_cast<const std::uint8_t*>(ninety_one.data()), ninety_one.size()) == 0,
           "at most 90 bytes");
    expect(encode_group_text(buf, sizeof buf, "t-9", 0, member, "n", hello, 2) == 0, "a group is required");
    expect(encode_group_text(buf, 20, "t-9", 1, member, "n", hello, 2) == 0, "too small a buffer gives nothing");
    // The largest message fits the outbox entry: 90 bytes all escaped.
    const std::string quotes(90, '"');
    n = encode_group_text(buf, sizeof buf, "t-18446744073709551615-10111213-4294967295", 18446744073709551615ULL, member, std::string(32, 'n'),
                          reinterpret_cast<const std::uint8_t*>(quotes.data()), quotes.size());
    expect(n != 0 && n <= kMessageBytes, "the largest group text fits");
    ++groups;
}

void test_server_messages() {
    ServerMessage m{};
    const std::string welcome = R"({"type":"welcome","server":"TS-002","protocol":"dev-0"})";
    expect(decode_server(welcome.data(), welcome.size(), m) && m.type == ServerType::welcome && m.id_size == 0,
           "welcome");
    // Direct messages: only a dev-1 welcome that says exactly true.
    const auto direct = [&](const std::string& rest) {
        const std::string json = R"({"type":"welcome","server":"TS",)" + rest + "}";
        expect(decode_server(json.data(), json.size(), m) && m.type == ServerType::welcome, "a welcome");
        return m.direct;
    };
    expect(direct(R"("protocol":"dev-1","directMessages":true)") && direct(R"("directMessages" : true ,"protocol":"dev-1")"),
           "the server takes direct messages");
    for (const char* no : {R"("protocol":"dev-1")", R"("protocol":"dev-0","directMessages":true)", R"("directMessages":true)",
                           R"("protocol":"dev-1","directMessages":false)", R"("protocol":"dev-1","directMessages":"true")",
                           R"("protocol":"dev-1","directMessages":trueish)", R"("protocol":"dev-1","directMessages":1)",
                           R"("protocol":"dev-1","note":"directMessages")"})
        expect(!direct(no), no);
    const std::string ack = R"( {"type" : "ack", "id":"t-12"})";
    expect(decode_server(ack.data(), ack.size(), m) && m.type == ServerType::ack && m.id_view() == "t-12", "ack");
    const std::string error = R"({"type":"error","id":"p-3","code":"invalid_member"})";
    expect(decode_server(error.data(), error.size(), m) && m.type == ServerType::error && m.id_view() == "p-3",
           "error");
    const std::string other = R"({"gateway_id":"x","type":"later"})";
    expect(decode_server(other.data(), other.size(), m) && m.type == ServerType::unknown && m.id_size == 0,
           "unknown type, no id");
    const std::string pong = R"({"type":"pong"})";
    expect(decode_server(pong.data(), pong.size(), m) && m.type == ServerType::pong, "pong");
    const std::string array = R"(["type","ack"])";
    expect(!decode_server(array.data(), array.size(), m), "not an object");
    const std::string untyped = R"({"id":"t-1"})";
    expect(!decode_server(untyped.data(), untyped.size(), m), "no type");
    const std::string cut = R"({"type":"ack","id":"t-)";
    expect(decode_server(cut.data(), cut.size(), m) && m.type == ServerType::ack && m.id_size == 0,
           "an unterminated id is not read");
    const std::string longer = "{\"type\":\"ack\",\"id\":\"" + std::string(65, 'x') + "\"}";
    expect(decode_server(longer.data(), longer.size(), m) && m.id_size == 0, "an id over 64 bytes is not read");
    ++groups;
}

void test_websocket() {
    char req[256];
    const std::array<std::uint8_t, 16> key{0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
                                           0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10};
    auto n = websocket_request(req, sizeof req, "ts-002.lan", 80, "/api/gateway/link", key);
    expect(text_of(req, n) ==
               "GET /api/gateway/link HTTP/1.1\r\nHost: ts-002.lan\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
               "Sec-WebSocket-Key: AQIDBAUGBwgJCgsMDQ4PEA==\r\nSec-WebSocket-Version: 13\r\n\r\n",
           "opening request (RFC 6455 key in base64)");
    n = websocket_request(req, sizeof req, "10.0.0.5", 8080, "/x", key);
    expect(text_of(req, n).find("Host: 10.0.0.5:8080\r\n") != std::string::npos, "a port other than 80 is named");
    expect(websocket_request(req, sizeof req, "h", 80, "nope", key) == 0, "a path starts with /");
    const std::string ok = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n\r\n";
    expect(websocket_accepted(ok.data(), ok.size()), "101 accepted");
    const std::string partial = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n";
    expect(!websocket_accepted(partial.data(), partial.size()), "head not complete");
    const std::string refused = "HTTP/1.1 404 Not Found\r\n\r\n";
    expect(!websocket_accepted(refused.data(), refused.size()), "404 refused");

    std::uint8_t frame[300];
    const std::array<std::uint8_t, 4> mask{0x37, 0xfa, 0x21, 0x3d};
    const std::uint8_t hello[] = {'H', 'e', 'l', 'l', 'o'};
    n = websocket_frame(frame, sizeof frame, kOpText, hello, sizeof hello, mask);
    // RFC 6455 section 5.7, a masked "Hello".
    const std::uint8_t expected[] = {0x81, 0x85, 0x37, 0xfa, 0x21, 0x3d, 0x7f, 0x9f, 0x4d, 0x51, 0x58};
    expect(n == sizeof expected && std::memcmp(frame, expected, n) == 0, "RFC 6455 masked text frame");
    std::uint8_t big[200];
    std::memset(big, 'a', sizeof big);
    n = websocket_frame(frame, sizeof frame, kOpText, big, sizeof big, mask);
    expect(n == 2 + 2 + 4 + 200 && frame[1] == (0x80 | 126) && frame[2] == 0 && frame[3] == 200, "16-bit length");
    expect(websocket_frame(frame, sizeof frame, kOpPing, big, 126, mask) == 0, "control frames at most 125 bytes");
    expect(websocket_frame(frame, 100, kOpText, big, sizeof big, mask) == 0, "too small a buffer");

    FrameHeader h{};
    const std::uint8_t server_text[] = {0x81, 0x05, 'H', 'e', 'l', 'l', 'o'};
    expect(websocket_parse(server_text, 1, 8192, h) == FrameParse::need_more, "one byte is not a header");
    expect(websocket_parse(server_text, sizeof server_text, 8192, h) == FrameParse::ok && h.fin &&
               h.opcode == kOpText && h.length == 5 && h.header_bytes == 2,
           "unmasked server text frame");
    const std::uint8_t medium[] = {0x81, 126, 0x01, 0x00};
    expect(websocket_parse(medium, 3, 8192, h) == FrameParse::need_more, "16-bit length needs 4 bytes");
    expect(websocket_parse(medium, sizeof medium, 8192, h) == FrameParse::ok && h.length == 256 && h.header_bytes == 4,
           "16-bit length");
    const std::uint8_t huge[] = {0x81, 127, 0, 0, 0, 0, 0, 1, 0, 0};
    expect(websocket_parse(huge, sizeof huge, 8192, h) == FrameParse::invalid, "over the limit");
    const std::uint8_t masked[] = {0x81, 0x85, 1, 2, 3, 4};
    expect(websocket_parse(masked, sizeof masked, 8192, h) == FrameParse::invalid, "a masked server frame");
    const std::uint8_t reserved[] = {0xc1, 0x00};
    expect(websocket_parse(reserved, sizeof reserved, 8192, h) == FrameParse::invalid, "reserved bits");
    const std::uint8_t long_ping[] = {0x89, 126, 0, 126};
    expect(websocket_parse(long_ping, sizeof long_ping, 8192, h) == FrameParse::invalid, "long control frame");
    const std::uint8_t split_ping[] = {0x09, 0x00};
    expect(websocket_parse(split_ping, sizeof split_ping, 8192, h) == FrameParse::invalid, "fragmented control");
    ++groups;
}

void test_outbox() {
    Outbox box;
    const auto a = key_of(1), b = key_of(2);
    expect(box.push(Outbox::Kind::text, 5, a, "t-5", "{5}", 3), "text 5");
    expect(box.push(Outbox::Kind::position, 0, a, "p-1", "{p1}", 4), "position of a");
    expect(box.push(Outbox::Kind::text, 6, b, "t-6", "{6}", 3), "text 6");
    expect(box.used() == 3 && box.lowest_text_serial() == std::optional<std::uint32_t>{5}, "three waiting");
    // Oldest first; a sent entry waits kResendMs before it goes again.
    auto* e = box.due(1000);
    expect(e && e->id_view() == "t-5", "oldest first");
    box.mark_sent(*e, 1000);
    e = box.due(1000);
    expect(e && e->id_view() == "p-1", "then the next");
    box.mark_sent(*e, 1000);
    e = box.due(1000);
    expect(e && e->id_view() == "t-6", "then the last");
    box.mark_sent(*e, 1000);
    expect(!box.due(1000 + Outbox::kResendMs - 1), "nothing due before the resend time");
    e = box.due(1000 + Outbox::kResendMs);
    expect(e && e->id_view() == "t-5", "not acknowledged: it goes again");
    // A newer position of the same member replaces the waiting one.
    expect(box.push(Outbox::Kind::position, 0, a, "p-2", "{p2}", 4) && box.used() == 3, "position replaced");
    expect(!box.ack("p-1"), "the replaced id is gone");
    expect(box.ack("t-5") && box.lowest_text_serial() == std::optional<std::uint32_t>{6}, "text 5 acknowledged");
    expect(!box.ack("t-5"), "a second ack finds nothing");
    // A lost link sends everything again at once.
    box.link_lost();
    e = box.due(1001);
    expect(e && e->id_view() == "t-6", "after a lost link, the oldest goes again");
    expect(box.ack("t-6") && box.ack("p-2") && box.used() == 0 && !box.lowest_text_serial(), "all acknowledged");
    for (std::size_t i = 0; i < Outbox::kTexts; ++i)
        expect(box.push(Outbox::Kind::text, static_cast<std::uint32_t>(i + 1), a, "t-" + std::to_string(i + 1), "{}", 2),
               "fill");
    expect(!box.text_room() && !box.push(Outbox::Kind::text, 99, a, "t-99", "{}", 2), "no more texts");
    // However many texts wait, every member and group has room for its last word.
    for (std::size_t i = 0; i < Outbox::kPositions; ++i)
        expect(box.push(Outbox::Kind::position, 0, key_of(static_cast<std::uint8_t>(i)), "p-" + std::to_string(i + 1),
                        "{}", 2, i % 4 + 1),
               "positions beside the texts");
    expect(!box.full() && box.ack("t-1") && box.text_room(), "a text's place is free again");
    while (!box.full())
        expect(box.push(Outbox::Kind::event, 0, a, "e-" + std::to_string(box.used()), "{}", 2), "events fill the rest");
    expect(!box.text_room() && !box.push(Outbox::Kind::event, 0, a, "e-x", "{}", 2), "full refuses");
    expect(!box.push(Outbox::Kind::text, 1, a, "", "{}", 2), "an id is required");
    ++groups;
}

std::string sent(const Outbox::Entry* entry, std::uint64_t now) {
    char buf[kMessageBytes];
    return entry ? text_of(buf, Outbox::write(*entry, now, buf, sizeof buf)) : std::string();
}

// D-414: positions and stops per member and group, with their age at each send.
void test_position_groups() {
    Outbox box;
    const auto a = key_of(1), b = key_of(2);
    char buf[kMessageBytes];
    const auto put = [&](std::string_view id, const MemberKey& m, std::uint64_t group, std::uint64_t heard) {
        const auto n = encode_position(buf, sizeof buf, id, m, "Ana", 100100, 200100, group);
        return box.push(Outbox::Kind::position, 0, m, id, buf, n, group, heard);
    };
    const auto stop = [&](std::string_view id, const MemberKey& m, std::uint64_t group, std::uint64_t heard) {
        const auto n = encode_position_gone(buf, sizeof buf, id, m, group);
        return box.push(Outbox::Kind::position, 0, m, id, buf, n, group, heard);
    };
    // The contract's examples.
    const std::string hex = "0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20";
    expect(put("p-0a1b2c3d-1", a, 4611686018427387905ULL, 5000), "a position");
    auto* e = box.due(40999);
    expect(sent(e, 40999) == "{\"type\":\"position\",\"id\":\"p-0a1b2c3d-1\",\"member\":\"" + hex +
                                 "\",\"name\":\"Ana\",\"lat\":10.0100,\"lon\":20.0100,"
                                 "\"group\":\"4611686018427387905\",\"heardAgo\":35}",
           "position with its age in whole seconds");
    // The age is worked out at each send, with the same id.
    box.mark_sent(*e, 40999);
    box.link_lost();
    e = box.due(7205000);
    expect(sent(e, 7205000).find("\"id\":\"p-0a1b2c3d-1\"") != std::string::npos &&
               sent(e, 7205000).find("\"heardAgo\":7200}") != std::string::npos,
           "after a long outage the same id has its true age");
    expect(sent(e, 4000).find("\"heardAgo\":0}") != std::string::npos, "never a negative age");
    char small[40];
    expect(Outbox::write(*e, 7205000, small, sizeof small) == 0, "too small a buffer gives nothing");
    // The same member in another group, and another member, stand beside it.
    expect(put("p-2", a, 7, 6000) && put("p-3", b, 7, 6000) && box.used() == 3, "one per member and group");
    // A stop takes the place of the waiting position of that group only.
    expect(stop("p-0a1b2c3d-2", a, 4611686018427387905ULL, 8000) && box.used() == 3, "the stop replaces it");
    expect(!box.ack("p-0a1b2c3d-1"), "the replaced position is gone");
    expect(box.ack("p-2") && box.ack("p-3"), "the other two were kept");
    expect(sent(box.due(10000), 10000) == "{\"type\":\"position_gone\",\"id\":\"p-0a1b2c3d-2\",\"member\":\"" + hex +
                                              "\",\"group\":\"4611686018427387905\",\"heardAgo\":2}",
           "stop with its age");
    // And a newer position the place of a waiting stop.
    expect(put("p-4", a, 4611686018427387905ULL, 9000) && box.used() == 1 && !box.ack("p-0a1b2c3d-2") && box.ack("p-4"),
           "sharing again replaces the stop");
    // Texts go out as they are.
    expect(box.push(Outbox::Kind::text, 1, a, "t-1", "{5}", 3) && sent(box.due(1), 1) == "{5}", "a text has no age");
    expect(!box.push(Outbox::Kind::position, 0, a, "p-5", "{5", 2), "a position is a whole object");
    ++groups;
}

void test_position_book() {
    PositionBook book;
    const auto a = key_of(1);
    expect(book.position_due(1, a, 10, 20, 1000, 1000), "the first one is due");
    book.position_given(1, a, 10, 20, 1000, 1000);
    expect(!book.position_due(1, a, 10, 20, 1000, 1000 + PositionBook::kRepeatMs - 1), "not again at once");
    expect(book.position_due(1, a, 10, 20, 1000, 1000 + PositionBook::kRepeatMs), "again after a minute");
    expect(book.position_due(1, a, 11, 20, 2000, 2000) && book.position_due(1, a, 10, 21, 2000, 2000), "at once when moved");
    expect(book.position_due(2, a, 10, 20, 1000, 1000), "the other group is on its own");
    book.position_given(2, a, 30, 40, 1000, 1000);
    expect(!book.position_due(1, a, 10, 20, 1000, 2000) && !book.position_due(2, a, 30, 40, 1000, 2000),
           "two groups do not push each other out");
    // A stop goes once, and again for a later stop.
    expect(book.stop_due(1, a, 3000), "a stop is due");
    book.stop_given(1, a, 3000, 3000);
    expect(!book.stop_due(1, a, 3000) && book.stop_due(1, a, 4000), "once for each time it was heard");
    expect(!book.position_due(1, a, 10, 20, 1000, 90000), "a position from before the stop is not due");
    expect(book.position_due(1, a, 10, 20, 5000, 5000), "sharing again is due at once, at the same place too");
    book.position_given(1, a, 10, 20, 5000, 5000);
    expect(!book.stop_due(1, a, 3000) && book.stop_due(1, a, 6000), "nor is a stop from before the position");
    // After a welcome the server gets every last word again.
    book.stop_given(1, a, 6000, 6000);
    book.welcomed();
    expect(book.stop_due(1, a, 6000) && book.position_due(2, a, 30, 40, 1000, 6000), "all due after a welcome");
    // Every pair the board can hold keeps its row; one more takes the oldest.
    for (std::size_t i = 0; i < Outbox::kPositions; ++i)
        book.position_given(i + 1, a, 1, 1, 1000, 1000 + i);
    for (std::size_t i = 0; i < Outbox::kPositions; ++i)
        expect(!book.position_due(i + 1, a, 1, 1, 1000, 2000), "every row kept");
    book.position_given(99, a, 1, 1, 1000, 2000);
    expect(book.position_due(1, a, 1, 1, 1000, 2000) && !book.position_due(2, a, 1, 1, 1000, 2000) &&
               !book.position_due(99, a, 1, 1, 1000, 2000),
           "the oldest row makes room");
    ++groups;
}

}  // namespace

int main() {
    test_messages();
    test_server_messages();
    test_websocket();
    test_outbox();
    test_position_groups();
    test_position_book();
    std::printf("PASS: %u gateway link dev-0 groups\n", groups);
    return 0;
}
