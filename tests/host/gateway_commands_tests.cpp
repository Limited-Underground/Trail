// Gateway build (D-374), dev-1: the server's commands, their results, repeats
// and the roster events, against docs/firmware/GATEWAY_LINK_COMMANDS.md. The
// groups behind them are a stand-in; gateway_group_port_tests.cpp uses the real
// group owner.

#include "opentrail/gateway_commands.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace opentrail::gateway;

namespace {
void check(bool ok, const char* what, int line) {
    if (ok) return;
    std::fprintf(stderr, "FAIL %d: %s\n", line, what);
    std::exit(1);
}
#define CHECK(x) check(static_cast<bool>(x), #x, __LINE__)

const std::string kMember(64, 'a');
MemberKey key(std::uint8_t b) {
    MemberKey k{};
    k.fill(b);
    return k;
}
MemberInfo person(std::uint8_t b, std::string_view name) {
    MemberInfo m{};
    m.key = key(b);
    m.name_size = static_cast<std::uint8_t>(name.size());
    std::copy(name.begin(), name.end(), m.name.begin());
    return m;
}

struct Port final : GroupPort {
    Code next{Code::ok};
    std::vector<GroupInfo> held;
    std::string text;
    MemberKey member{};
    LocationRule rule{};
    unsigned calls{0};
    Code groups(std::array<std::uint64_t, kGroups>& out, std::size_t& count) override {
        count = 0;
        for (const auto& g : held) out[count++] = g.group;
        return next;
    }
    Code info(std::uint64_t group, GroupInfo& out) override {
        for (const auto& g : held)
            if (g.group == group) {
                out = g;
                return next;
            }
        out = {};
        return Code::not_found;
    }
    Code create(std::string_view name, LocationRule r, std::uint64_t& group) override {
        ++calls;
        text = name;
        rule = r;
        group = 18446744073709551615ULL;
        return next;
    }
    Code invite(std::uint64_t, std::string_view label, InviteInfo& out) override {
        ++calls;
        text = label;
        out.size = kInviteBytes;
        out.bytes.fill(0xff);
        out.expires_in_s = 180;
        return next;
    }
    Code remove(std::uint64_t, const MemberKey& m) override {
        ++calls;
        member = m;
        return next;
    }
    Code send(std::uint64_t, std::string_view t, DeliveryInfo& out) override {
        text = t;
        out = {++calls, 3, 0, 0, 1};
        return next;
    }
    Code delivery(std::uint64_t, std::uint32_t number, DeliveryInfo& out) override {
        ++calls;
        out = {number, 3, 2, 1, 0};
        return next;
    }
    Code end(std::uint64_t) override {
        ++calls;
        return next;
    }
    Code forget(std::uint64_t) override {
        ++calls;
        return next;
    }
};

GroupInfo group(std::uint64_t id) {
    GroupInfo g{};
    g.group = id;
    g.name = {'T', 'r', '"', 'x'};
    g.name_size = 4;
    g.rule = LocationRule::required;
    g.admin = true;
    g.version = 7;
    g.members[0] = person(1, "Server");
    g.members[0].admin = g.members[0].self = true;
    g.members[1] = person(2, "Ana");
    g.members[1].connected = true;
    g.members[1].heard_ago_s = 42;
    g.members[1].signal = Signal{-97, -37, 43};
    g.members[2] = person(3, "Bo");
    g.member_count = 3;
    return g;
}

bool decode(const std::string& json, Command& out) { return decode_command(json.data(), json.size(), out); }
std::string command(const std::string& name, const std::string& fields = "", const std::string& id = "c1") {
    return R"({"type":"command","id":")" + id + R"(","command":")" + name + '"' + fields + '}';
}
std::string run(CommandDesk& desk, Port& port, const std::string& json) {
    Command c{};
    CHECK(decode(json, c));
    std::array<char, kResultBytes> out{};
    return {out.data(), desk.run(c, port, out.data(), out.size())};
}
std::string failed(const std::string& code, const std::string& id = "c1") {
    return R"({"type":"result","id":")" + id + R"(","ok":false,"code":")" + code + "\"}";
}

void decoding() {
    Command c{};
    CHECK(decode(command("group.send", R"(,"group":"18446744073709551615","text":"a\u00e9\ud83d\ude00\"\\\n")"), c));
    CHECK(c.kind == CommandKind::send && c.valid && c.id_view() == "c1" && c.group == 18446744073709551615ULL);
    CHECK(c.text_view() == "a\xc3\xa9\xf0\x9f\x98\x80\"\\\n");
    CHECK(decode(" { \"command\" : \"group.list\" , \"id\":\"x\",\"type\":\"command\"} \n", c) && c.valid);
    // Unknown fields are ignored, plain or text.
    CHECK(decode(command("group.list", R"(,"later":12.5,"b":true,"n":null,"s":"x")"), c) && c.valid);
    // Text that looks like fields stays text.
    CHECK(decode(command("group.send", R"(,"group":"1","text":"\"id\":\"c9\",\"type\":\"ack\"")"), c) && c.valid &&
          c.id_view() == "c1");
    // Not a command with a usable id: no result.
    for (const char* bad : {
             "", "{", "[]", "{}", R"({"type":"ack","id":"c1"})", R"({"type":"command","command":"group.list"})",
             R"({"type":"command","id":"","command":"group.list"})", R"({"type":"command","id":"a b","command":"group.list"})",
             R"({"type":"command","id":7,"command":"group.list"})", R"({"type":"command","id":"c1","command":"group.list"} x)",
             R"({"type":"command","id":"c1","id":"c2","command":"group.list"})",
             R"({"type":"command","id":"c1","command":"group.list","o":{}})",
             R"({"type":"command","id":"c1","command":"group.list",})", R"({"type":"command","id":"c1","x":"\ud83d"})",
             R"({"type":"command","id":"c1","x":"\u0000"})", "{\"type\":\"command\",\"id\":\"c1\",\"x\":\"\xc0\x80\"}",
             "{\"type\":\"command\",\"id\":\"c1\",\"x\":\"\n\"}"})
        CHECK(!decode(bad, c));
    CHECK(!decode(command("group.list", "", std::string(65, 'i')), c));
    CHECK(decode(command("group.list", "", std::string(64, 'i')), c));
    CHECK(!decode(command("group.list", ",\"x\":\"" + std::string(1000, 'y') + '"'), c));
    // Cut short anywhere: never a command, never a read past the end.
    const auto whole = command("group.send", R"(,"group":"1","text":"\ud83d\ude00é")");
    for (std::size_t n = 0; n < whole.size(); ++n) {
        const std::vector<char> part(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n));
        CHECK(!decode_command(part.data(), part.size(), c));
    }
}

void fields() {
    const auto valid = [](const std::string& name, const std::string& f) {
        Command c{};
        CHECK(decode(command(name, f), c) && c.kind != CommandKind::unsupported);
        return c.valid;
    };
    const std::string g = R"(,"group":"5")";
    CHECK(valid("group.create", R"(,"name":"Trip","rule":"off")") && valid("group.create", R"(,"name":"T","rule":"optional")"));
    CHECK(!valid("group.create", R"(,"name":"Trip")") && !valid("group.create", R"(,"rule":"off")"));
    CHECK(!valid("group.create", R"(,"name":"Trip","rule":"preferred")") && !valid("group.create", R"(,"name":"","rule":"off")"));
    CHECK(valid("group.create", ",\"name\":\"" + std::string(47, 'n') + R"(","rule":"off")"));
    CHECK(!valid("group.create", ",\"name\":\"" + std::string(48, 'n') + R"(","rule":"off")"));
    CHECK(valid("group.invite", g) && valid("group.invite", g + R"(,"label":"Ana")") && !valid("group.invite", ""));
    CHECK(!valid("group.invite", g + R"(,"label":"")") && !valid("group.invite", g + ",\"label\":\"" + std::string(48, 'l') + '"'));
    CHECK(!valid("group.invite", g + R"(,"text":"not a label")"));
    for (const char* bad : {"0", "05", "-1", "1 ", "", "18446744073709551616", "99999999999999999999", "x"})
        CHECK(!valid("group.roster", std::string(R"(,"group":")") + bad + '"'));
    CHECK(!valid("group.roster", R"(,"group":5)"));
    CHECK(valid("group.remove", g + ",\"member\":\"" + kMember + '"') && !valid("group.remove", g));
    CHECK(!valid("group.remove", g + ",\"member\":\"" + kMember + "a\"") && !valid("group.remove", g + ",\"member\":\"" + std::string(64, 'A') + '"'));
    CHECK(valid("group.send", g + ",\"text\":\"" + std::string(80, 't') + '"'));
    CHECK(!valid("group.send", g + ",\"text\":\"" + std::string(81, 't') + '"') && !valid("group.send", g + R"(,"text":"")"));
    CHECK(!valid("group.send", g + ",\"text\":\"" + std::string(200, 't') + '"'));
    CHECK(valid("group.delivery", g + R"(,"number":"0")") && valid("group.delivery", g + R"(,"number":"4294967295")"));
    CHECK(!valid("group.delivery", g + R"(,"number":"4294967296")") && !valid("group.delivery", g) &&
          !valid("group.delivery", g + R"(,"number":1)"));
    CHECK(valid("group.end", g) && !valid("group.end", "") && valid("group.forget", g) && !valid("group.forget", ""));
}

void results() {
    CommandDesk desk;
    Port port;
    port.held = {group(5), group(6)};
    port.held[1].state = GroupState::left;
    const std::string g = R"(,"group":"5")";
    unsigned n = 0;
    const auto next = [&] { return "r" + std::to_string(++n); };
    CHECK(run(desk, port, command("group.list")) ==
          R"({"type":"result","id":"c1","ok":true,"groups":[{"group":"5","name":"Tr\"x","rule":"required","state":"active","admin":true,"version":7,"members":3},{"group":"6","state":"left"}]})");
    CHECK(run(desk, port, command("group.roster", g)) ==
          R"({"type":"result","id":"c1","ok":true,"group":"5","name":"Tr\"x","rule":"required","state":"active","admin":true,"version":7,"members":[{"member":")" +
              std::string("01010101010101010101010101010101") + "01010101010101010101010101010101" +
              R"(","name":"Server","role":"admin"},{"member":")" + "02020202020202020202020202020202" +
              "02020202020202020202020202020202" + R"(","name":"Ana","role":"member","connected":true,"heardAgo":42,"rssi":-97,"snr":-9.25,"signalAgo":43},{"member":")" +
              "03030303030303030303030303030303" + "03030303030303030303030303030303" +
              R"(","name":"Bo","role":"member","connected":false}]})");
    CHECK(run(desk, port, command("group.roster", R"(,"group":"6")")) == failed("refused"));
    CHECK(run(desk, port, command("group.roster", R"(,"group":"9")")) == failed("not_found"));
    CHECK(run(desk, port, command("group.create", R"(,"name":"Trip","rule":"optional")", next())) ==
          R"({"type":"result","id":"r1","ok":true,"group":"18446744073709551615","version":1})");
    CHECK(port.text == "Trip" && port.rule == LocationRule::optional);
    // 287 bytes of 0xff: 382 '_' and the last two bytes as "__8".
    CHECK(run(desk, port, command("group.invite", g)) ==
          R"({"type":"result","id":"c1","ok":true,"group":"5","code":"MESHTRAIL-INVITE-1:)" + std::string(382, '_') +
              R"(8","expiresIn":180})");
    CHECK(port.text.empty());
    CHECK(run(desk, port, command("group.remove", g + ",\"member\":\"" + kMember + '"', next())) ==
          R"({"type":"result","id":"r2","ok":true,"group":"5","version":7})");
    CHECK(port.member == key(0xaa));
    port.calls = 16;
    CHECK(run(desk, port, command("group.send", g + R"(,"text":"Hi")", next())) ==
          R"({"type":"result","id":"r3","ok":true,"group":"5","number":"17","sentTo":3,"noPair":1})");
    CHECK(run(desk, port, command("group.delivery", g + R"(,"number":"17")")) ==
          R"({"type":"result","id":"c1","ok":true,"group":"5","number":"17","delivered":2,"total":3,"failed":1,"noPair":0})");
    CHECK(run(desk, port, command("group.end", g, next())) == R"({"type":"result","id":"r4","ok":true,"group":"5","version":7})");
    CHECK(run(desk, port, command("group.forget", g, next())) == R"({"type":"result","id":"r5","ok":true,"group":"5"})");
    // Unknown commands and bad fields never reach the groups.
    const auto calls = port.calls;
    CHECK(run(desk, port, command("group.rename", g)) == failed("unsupported"));
    CHECK(run(desk, port, R"({"type":"command","id":"c1"})") == failed("unsupported"));
    CHECK(run(desk, port, R"({"type":"command","id":"c1","command":5})") == failed("unsupported"));
    CHECK(run(desk, port, command("group.end")) == failed("invalid") && port.calls == calls);
    // Every failure of every command that reaches the groups.
    const std::pair<Code, const char*> codes[] = {
        {Code::invalid, "invalid"}, {Code::not_found, "not_found"}, {Code::not_admin, "not_admin"},
        {Code::refused, "refused"}, {Code::full, "full"}, {Code::busy, "busy"},
        {Code::unavailable, "unavailable"}, {Code::uncertain, "uncertain"}};
    const std::string all[] = {
        "", R"(,"name":"T","rule":"off")", g, g, g + ",\"member\":\"" + kMember + '"', g + R"(,"text":"x")",
        g + R"(,"number":"1")", g, g};
    const char* names[] = {"group.list", "group.create", "group.invite", "group.roster", "group.remove",
                           "group.send", "group.delivery", "group.end", "group.forget"};
    for (const auto& code : codes)
        for (std::size_t i = 0; i < 9; ++i) {
            port.next = code.first;
            const auto id = next();
            CHECK(run(desk, port, command(names[i], all[i], id)) == failed(code.second, id));
        }
}

void largest() {
    // Six members and four groups with names that all need escaping still fit.
    CommandDesk desk;
    Port port;
    auto g = group(18446744073709551615ULL);
    g.name.fill('"');
    g.name_size = kGroupNameBytes;
    g.version = 4294967295U;
    g.member_count = kMembers;
    for (std::size_t i = 0; i < kMembers; ++i) {
        g.members[i] = person(static_cast<std::uint8_t>(i), std::string(kNameBytes, '\\'));
        g.members[i].heard_ago_s = 4294967295U;
        g.members[i].signal = Signal{-200, -159, 4294967295U};
    }
    for (std::uint64_t i = 0; i < kGroups; ++i) {
        g.group = 18446744073709551615ULL - i;
        port.held.push_back(g);
    }
    const std::string id(64, 'i'), at = R"(,"group":"18446744073709551615")";
    CHECK(run(desk, port, command("group.list", "", id)).find("\"ok\":true") != std::string::npos);
    CHECK(run(desk, port, command("group.roster", at, id)).find("\"ok\":true") != std::string::npos);
    // The changing commands' results are small enough to be remembered.
    for (const char* f : {R"(,"text":"x")"}) {
        const auto first = run(desk, port, command("group.send", at + f, id));
        CHECK(first.size() <= CommandDesk::kRememberedBytes && run(desk, port, command("group.send", at + f, id)) == first);
    }
}

void repeats() {
    CommandDesk desk;
    Port port;
    port.held = {group(5)};
    const auto send = [&](const std::string& id) { return run(desk, port, command("group.send", R"(,"group":"5","text":"Hi")", id)); };
    const auto first = send("s0");
    CHECK(port.calls == 1 && send("s0") == first && port.calls == 1);
    // A failure is remembered too: the contract asks for a new id.
    port.next = Code::busy;
    CHECK(send("s1") == failed("busy", "s1"));
    port.next = Code::ok;
    CHECK(send("s1") == failed("busy", "s1") && port.calls == 2);
    for (int i = 2; i < 8; ++i) send("s" + std::to_string(i));
    CHECK(port.calls == 8 && send("s0") == first && port.calls == 8);  // the eighth back
    send("s8");
    CHECK(send("s0") != first && port.calls == 10);                    // the ninth is gone
    // An invite is asked again: its time left must be right.
    run(desk, port, command("group.invite", R"(,"group":"5")", "i"));
    run(desk, port, command("group.invite", R"(,"group":"5")", "i"));
    CHECK(port.calls == 12);
}

struct Sink final : RosterWatch::Sink {
    std::vector<std::string> events;
    std::size_t room{100};
    bool take(const GroupEvent& e) override {
        if (events.size() == room) return false;
        std::array<char, kMessageBytes> out{};
        const auto n = encode_event(out.data(), out.size(), "e", e);
        CHECK(n != 0);
        events.emplace_back(out.data(), n);
        return true;
    }
};

// A new boot starts with an empty memory: the contract's reason for `boot`.
void new_boot() {
    Port port;
    const auto create = command("group.create", R"(,"name":"Trip","rule":"off")", "c9");
    CommandDesk before, after;
    const auto first = run(before, port, create);
    const auto calls = port.calls;
    CHECK(run(before, port, create) == first && port.calls == calls);
    static_cast<void>(run(after, port, create));
    CHECK(port.calls > calls);
}

void queue() {
    CommandQueue q;
    const auto offer = [&q](const std::string& id, bool dev1 = true) {
        Command c{};
        CHECK(decode(command("group.list", "", id), c));
        return q.offer(c, dev1);
    };
    using Offer = CommandQueue::Offer;
    // Without a dev-1 welcome nothing is kept, not even with room.
    CHECK(offer("x", false) == Offer::ignored && !q.next());
    for (const char* id : {"1", "2", "3", "4"}) CHECK(offer(id) == Offer::kept);
    CHECK(offer("5") == Offer::busy && offer("5", false) == Offer::ignored);
    CHECK(q.next()->id_view() == "1" && !q.finish("2") && q.finish("1") && q.next()->id_view() == "2");
    CHECK(offer("5") == Offer::kept && offer("6") == Offer::busy);
    for (const char* id : {"2", "3", "4", "5"}) CHECK(q.finish(id));
    CHECK(!q.next() && !q.finish("5"));
    // The link is lost while a command runs: its result goes nowhere.
    CHECK(offer("7") == Offer::kept);
    q.clear();
    CHECK(!q.finish("7") && offer("7") == Offer::kept);
}

// Planned additions to dev-1 (docs/security/GROUPS_NEARBY_V1.md), not built.
void not_built_yet() {
    CommandDesk desk;
    Port port;
    for (const char* name : {"group.discoverable", "join.list", "join.approve", "join.deny"})
        CHECK(run(desk, port, command(name, R"(,"request":"1")", "n")) == failed("unsupported", "n"));
    CHECK(port.calls == 0);
}

void signals() {
    SignalBook book;
    CHECK(!book.find(key(1), 0));
    book.note(key(1), -97, -37, 1000);
    auto s = book.find(key(1), 6999);
    CHECK(s && s->rssi_dbm == -97 && s->snr_quarter_db == -37 && s->ago_s == 5 && !book.find(key(2), 6999));
    // The newest frame wins, also without an SNR; no value is carried over.
    book.note(key(1), -100, std::nullopt, 7000);
    s = book.find(key(1), 7000);
    CHECK(s && s->rssi_dbm == -100 && !s->snr_quarter_db && s->ago_s == 0);
    // Outside the contract: no RSSI keeps nothing new, a wrong SNR is left out.
    book.note(key(1), 1, 0, 8000);
    book.note(key(1), -201, 0, 8000);
    CHECK(book.find(key(1), 8000)->rssi_dbm == -100);
    book.note(key(1), 0, 161, 8000);
    CHECK(book.find(key(1), 8000)->rssi_dbm == 0 && !book.find(key(1), 8000)->snr_quarter_db);
    // Full: the one heard longest ago makes room.
    for (std::uint8_t i = 2; i <= SignalBook::kPlaces + 1; ++i) book.note(key(i), -50, 4, 9000U + i);
    CHECK(!book.find(key(1), 10000) && book.find(key(2), 10000) && book.find(key(SignalBook::kPlaces + 1), 10000));

    // Whole, quarter, half and missing SNR as JSON; nothing at all without a signal.
    CommandDesk desk;
    Port port;
    port.held = {group(5)};
    const auto shown = [&](std::optional<Signal> signal) {
        port.held[0].members[1].signal = signal;
        const auto json = run(desk, port, command("group.roster", R"(,"group":"5")"));
        const auto from = json.find("\"heardAgo\":42") + 13;
        return json.substr(from, json.find('}', from) - from);
    };
    CHECK(shown(Signal{-80, 28, 1}) == R"(,"rssi":-80,"snr":7,"signalAgo":1)");
    CHECK(shown(Signal{0, -1, 0}) == R"(,"rssi":0,"snr":-0.25,"signalAgo":0)");
    CHECK(shown(Signal{-80, 26, 1}) == R"(,"rssi":-80,"snr":6.5,"signalAgo":1)");
    CHECK(shown(Signal{-80, std::nullopt, 1}) == R"(,"rssi":-80,"signalAgo":1)");
    CHECK(shown(std::nullopt).empty());
}

void events() {
    Port port;
    port.held = {group(5)};
    RosterWatch watch;
    Sink sink;
    CHECK(watch.look(port, sink) && watch.look(port, sink) && sink.events.empty());
    // Bo leaves and Cy joins in one step, with room for one event at a time.
    auto& g = port.held[0];
    g.members[2] = person(4, "Cy");
    g.version = 9;
    sink.room = 1;
    CHECK(!watch.look(port, sink) && sink.events.size() == 1);
    CHECK(sink.events[0] == R"({"type":"event","id":"e","event":"member.left","group":"5","version":9,"member":")" +
                                std::string("03030303030303030303030303030303") + "03030303030303030303030303030303" +
                                R"(","name":"Bo"})");
    sink.room = 2;
    CHECK(watch.look(port, sink) && sink.events.size() == 2);
    CHECK(sink.events[1].find(R"("event":"member.joined")") != std::string::npos &&
          sink.events[1].find(R"("name":"Cy")") != std::string::npos);
    CHECK(watch.look(port, sink) && sink.events.size() == 2);
    g.state = GroupState::ended;
    g.version = 10;
    CHECK(!watch.look(port, sink));  // no room yet
    sink.room = 100;
    CHECK(watch.look(port, sink) && watch.look(port, sink) && sink.events.size() == 3);
    CHECK(sink.events[2] == R"({"type":"event","id":"e","event":"group.ended","group":"5","version":10})");
    // A new group is only remembered; a cleared one is forgotten.
    port.held = {group(6)};
    CHECK(watch.look(port, sink) && sink.events.size() == 3);
    port.next = Code::unavailable;
    CHECK(!watch.look(port, sink) && sink.events.size() == 3);
    GroupEvent none{};
    std::array<char, 64> small{};
    CHECK(encode_event(small.data(), small.size(), "e", none) == 0);
}

// I-522: a forwarded text and position carry the member's roster name.
void names() {
    Port port;
    port.held = {group(5)};
    RosterWatch watch;
    Sink sink;
    CHECK(watch.name_of(5, key(3)).empty());  // not read yet
    CHECK(watch.look(port, sink) && watch.name_of(5, key(3)) == "Bo");
    CHECK(watch.name_of(6, key(3)).empty() && watch.name_of(0, key(3)).empty() && watch.name_of(5, key(9)).empty());
    char json[kMessageBytes];
    const std::uint8_t text[] = {'h', 'i'};
    auto n = encode_group_text(json, sizeof json, "t-1", 5, key(3), watch.name_of(5, key(3)), text, sizeof text);
    CHECK(std::string(json, n).find(R"("name":"Bo","group":"5","text":"hi"})") != std::string::npos);
    n = encode_position(json, sizeof json, "p-1", key(3), watch.name_of(5, key(3)), 363000, -847005, 5);
    CHECK(std::string(json, n).find(R"("name":"Bo","lat":36.3000)") != std::string::npos);
    // A member that stays gets its new name, without an event.
    port.held[0].members[2] = person(3, "Bob");
    CHECK(watch.look(port, sink) && watch.name_of(5, key(3)) == "Bob" && sink.events.empty());
    // One without a name has none: the caller sends the ID form.
    port.held[0].members[2] = person(3, "");
    CHECK(watch.look(port, sink) && watch.name_of(5, key(3)).empty());
    // An ended group's roster still names its members; a forgotten group's not.
    port.held[0].members[2] = person(3, "Bo");
    port.held[0].state = GroupState::ended;
    CHECK(watch.look(port, sink) && watch.name_of(5, key(3)) == "Bo");
    port.held.clear();
    CHECK(watch.look(port, sink) && watch.name_of(5, key(3)).empty());
}

void hello() {
    char buf[kMessageBytes];
    const auto n = encode_hello(buf, sizeof buf, "g", "f", "00c0ffee");
    CHECK(std::string(buf, n) == R"({"type":"hello","gateway":"g","firmware":"f","protocol":"dev-1","boot":"00c0ffee"})");
    const auto with_groups = encode_hello(buf, sizeof buf, "Barn", "x", "0a1b2c3d", true);
    CHECK(std::string(buf, with_groups) ==
          R"({"type":"hello","gateway":"Barn","firmware":"x","protocol":"dev-1","boot":"0a1b2c3d","positionGroups":true})");
    ServerMessage m{};
    const auto dev1 = [&](const std::string& s) { return decode_server(s.data(), s.size(), m) && m.dev1; };
    CHECK(dev1(R"({"type":"welcome","server":"TS","protocol":"dev-1"})"));
    CHECK(!dev1(R"({"type":"welcome","server":"TS","protocol":"dev-0"})") && !dev1(R"({"type":"welcome"})"));
}
}  // namespace

int main() {
    decoding();
    fields();
    results();
    largest();
    repeats();
    new_boot();
    queue();
    not_built_yet();
    signals();
    events();
    names();
    hello();
    std::printf("gateway commands: 12 groups passed\n");
}
