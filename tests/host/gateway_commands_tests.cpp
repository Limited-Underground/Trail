// Gateway build (D-374), dev-1: the server's commands, their results, repeats
// and the roster events, against docs/firmware/GATEWAY_LINK_COMMANDS.md. The
// groups behind them are a stand-in; gateway_group_port_tests.cpp uses the real
// group owner.

#include "opentrail/gateway_commands.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>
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
#if OPENTRAIL_SERVER_DIRECT
        g.members[i].direct = DirectState::unknown;
#endif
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

// Asking to join (docs/security/GROUPS_NEARBY_V1.md): not in this build, or not
// offered on this link.
void joins_not_offered() {
    CommandDesk desk;
    Port port;
    for (const char* name : {"group.discoverable", "join.list", "join.approve", "join.deny"})
        CHECK(run(desk, port, command(name, R"(,"request":"1")", "n")) == failed("unsupported", "n"));
    CHECK(port.calls == 0);
}

#if OPENTRAIL_GROUPS_NEARBY
struct Joins final : JoinPort {
    Code next{Code::ok};
    std::vector<JoinRequest> cards;
    std::map<std::uint64_t, JoinState> over;
    std::string name{"-"};
    bool on{false}, lives{true};
    std::optional<bool> known{false};
    unsigned calls{0}, reads{0};
    Code discoverable(std::uint64_t, bool value) override {
        ++calls;
        on = value;
        return next;
    }
    Code requests(std::array<JoinRequest, kJoinRequests>& out, std::size_t& count) override {
        ++reads;
        count = cards.size();
        std::copy(cards.begin(), cards.end(), out.begin());
        return next;
    }
    Code approve(std::uint64_t, std::string_view as, std::uint64_t& group) override {
        ++calls;
        name = as;
        group = 5;
        return next;
    }
    Code deny(std::uint64_t, std::uint64_t& group) override {
        ++calls;
        group = 5;
        return next;
    }
    std::optional<bool> is_discoverable(std::uint64_t) override { return known; }
    std::uint64_t waiting(std::size_t i) override { return i < cards.size() ? cards[i].request : 0; }
    JoinState state(std::uint64_t request) override {
        const auto at = over.find(request);
        return at == over.end() ? JoinState::open : at->second;
    }
    bool invite_lives(const InviteInfo&) override { return lives; }
};
JoinRequest card(std::uint64_t request, std::string_view name = "Ana") {
    JoinRequest r{};
    r.request = request;
    r.group = 5;
    r.name_size = static_cast<std::uint8_t>(name.size());
    std::copy(name.begin(), name.end(), r.name.begin());
    r.code = {'K', '7', '4', '2'};
    r.expires_in_s = 290;
    return r;
}
std::string run_on(bool secure, CommandDesk& desk, Port& port, const std::string& json) {
    Command c{};
    CHECK(decode(json, c) && !c.secure);  // never from the message itself
    c.secure = secure;
    std::array<char, kResultBytes> out{};
    return {out.data(), desk.run(c, port, out.data(), out.size())};
}

void join_commands() {
    CommandDesk desk;
    Port port;
    Joins joins;
    port.held = {group(5)};
    const auto ask = [&](const std::string& name, const std::string& fields, const std::string& id, bool secure = true) {
        return run_on(secure, desk, port, command(name, fields, id));
    };
    const std::string on = R"(,"group":"5","on":"true")", request = R"(,"request":"18446744073709551615")";
    // Without groups nearby running, and on a link that is not secure: nothing.
    CHECK(ask("join.approve", request, "1") == failed("unsupported", "1"));
    desk.serve_joins(&joins);
    for (const auto& c : {std::pair<std::string, std::string>{"group.discoverable", on}, {"join.list", ""},
                          {"join.approve", request}, {"join.deny", request}})
        CHECK(ask(c.first, c.second, "1", false) == failed("unsupported", "1"));
    CHECK(ask("join.approve", request + R"(,"secure":"true")", "1", false) == failed("unsupported", "1"));
    CHECK(joins.calls == 0 && joins.reads == 0);
    CHECK(ask("group.list", "", "1", false).find("discoverable") == std::string::npos);

    CHECK(ask("group.discoverable", on, "2") ==
          R"({"type":"result","id":"2","ok":true,"group":"5","on":true})" && joins.on && joins.calls == 1);
    // Remembered, but not for whoever asks on another kind of link.
    CHECK(ask("group.discoverable", on, "2") ==
          R"({"type":"result","id":"2","ok":true,"group":"5","on":true})" && joins.calls == 1);
    CHECK(ask("group.discoverable", on, "2", false) == failed("unsupported", "2"));
    CHECK(ask("group.discoverable", R"(,"group":"5","on":"false")", "3").find(R"("on":false)") != std::string::npos && !joins.on);
    for (const char* bad : {R"(,"group":"5")", R"(,"group":"5","on":true)", R"(,"group":"5","on":"yes")", R"(,"on":"true")"})
        CHECK(ask("group.discoverable", bad, "b") == failed("invalid", "b"));
    CHECK(ask("group.discoverable", R"(,"group":"6","on":"true")", "4") == failed("not_found", "4"));
    port.held[0].state = GroupState::ended;
    CHECK(ask("group.discoverable", on, "5") == failed("refused", "5"));
    port.held[0].admin = false;
    CHECK(ask("group.discoverable", on, "6") == failed("not_admin", "6") && joins.calls == 2);

    // The group's switch, for this board's own active groups.
    joins.known = true;
    CHECK(ask("group.list", "", "7").find("discoverable") == std::string::npos);
    port.held[0] = group(5);
    CHECK(ask("group.list", "", "7").find(R"("version":7,"discoverable":true,"members":3)") != std::string::npos);
    CHECK(ask("group.roster", R"(,"group":"5")", "7").find(R"("discoverable":true,"members":[)") != std::string::npos);
    joins.known.reset();
    CHECK(ask("group.list", "", "7").find("discoverable") == std::string::npos);

    CHECK(ask("join.list", "", "8") == R"({"type":"result","id":"8","ok":true,"requests":[]})");
    joins.cards = {card(18446744073709551615ULL, "A\"a"), card(7)};
    joins.cards[1].removed_before = true;
    CHECK(ask("join.list", "", "8") ==
          R"({"type":"result","id":"8","ok":true,"requests":[{"request":"18446744073709551615","group":"5","name":"A\"a",)"
          R"("code":"K742","expiresIn":290,"removedBefore":false},{"request":"7","group":"5","name":"Ana","code":"K742",)"
          R"("expiresIn":290,"removedBefore":true}]})");
    joins.cards = {card(1, std::string(kNameBytes, '"')), card(2, std::string(kNameBytes, '"')), card(3, std::string(kNameBytes, '"'))};
    CHECK(ask("join.list", "", std::string(64, 'i')).find("\"ok\":true") != std::string::npos);

    CHECK(ask("join.approve", request, "9") ==
          R"({"type":"result","id":"9","ok":true,"request":"18446744073709551615","group":"5"})" && joins.name.empty());
    CHECK(ask("join.approve", request + R"(,"name":"Dad")", "10").find("\"ok\":true") != std::string::npos && joins.name == "Dad");
    const auto calls = joins.calls;
    CHECK(ask("join.approve", request + R"(,"name":")" + std::string(32, 'n') + '"', "11").find("\"ok\":true") != std::string::npos);
    CHECK(ask("join.approve", request + R"(,"name":")" + std::string(33, 'n') + '"', "12") == failed("invalid", "12"));
    for (const char* bad : {"", R"(,"request":"0")", R"(,"request":"01")", R"(,"request":7)", R"(,"request":"18446744073709551616")",
                            R"(,"request":"7","name":"")"})
        CHECK(ask("join.approve", bad, "b") == failed("invalid", "b"));
    CHECK(joins.calls == calls + 1);
    // A failure is remembered: Approve again needs a new id.
    joins.next = Code::busy;
    CHECK(ask("join.approve", request, "13") == failed("busy", "13"));
    joins.next = Code::ok;
    CHECK(ask("join.approve", request, "13") == failed("busy", "13") && joins.calls == calls + 2);
    const std::string longest(64, 'i');
    const auto denied = ask("join.deny", request, longest);
    CHECK(denied.find("\"ok\":true") != std::string::npos && ask("join.deny", request, longest) == denied &&
          joins.calls == calls + 3);

    // The largest list and roster still fit with the new field.
    port.held.clear();
    joins.known = false;
    auto g = group(18446744073709551615ULL);
    g.name.fill('"');
    g.name_size = kGroupNameBytes;
    g.version = 4294967295U;
    g.member_count = kMembers;
    for (std::size_t i = 0; i < kMembers; ++i) {
        g.members[i] = person(static_cast<std::uint8_t>(i), std::string(kNameBytes, '\\'));
        g.members[i].heard_ago_s = 4294967295U;
        g.members[i].signal = Signal{-200, -159, 4294967295U};
#if OPENTRAIL_SERVER_DIRECT
        g.members[i].direct = DirectState::unknown;
#endif
    }
    for (std::uint64_t i = 0; i < kGroups; ++i) {
        g.group = 18446744073709551615ULL - i;
        port.held.push_back(g);
    }
    CHECK(ask("group.list", "", std::string(64, 'l')).find(R"("discoverable":false)") != std::string::npos);
    CHECK(ask("group.roster", R"(,"group":"18446744073709551615")", std::string(64, 'l')).find(R"("discoverable":false)") != std::string::npos);
}

struct JoinSink final : JoinWatch::Sink {
    std::map<std::string, std::string> waiting;  // the outbox
    std::vector<std::string> pushed;
    bool room{true};
    void drop(std::string_view id) override { waiting.erase(std::string(id)); }
    bool push(std::string_view id, const char* json, std::size_t size) override {
        if (!room) return false;
        CHECK(waiting.emplace(id, std::string(json, size)).second);
        pushed.emplace_back(json, size);
        return true;
    }
};

void join_events() {
    JoinWatch watch;
    Joins joins;
    JoinSink sink;
    CHECK(watch.look(joins, sink, 0) && joins.reads == 0 && sink.pushed.empty());
    // No room: offered again. Told once, and names are not read again.
    joins.cards = {card(255, "A\"a")};
    sink.room = false;
    CHECK(!watch.look(joins, sink, 0));
    sink.room = true;
    CHECK(watch.look(joins, sink, 0) && joins.reads == 2 && watch.look(joins, sink, 0) && joins.reads == 2);
    CHECK(sink.pushed.size() == 1 && sink.pushed[0] ==
          R"({"type":"event","id":"jr-00000000000000ff","event":"join.requested","group":"5","request":"255",)"
          R"("name":"A\"a","code":"K742","expiresIn":290,"removedBefore":false})");
    // Approved: off the list, but not over.
    joins.cards.clear();
    CHECK(watch.look(joins, sink, 0) && sink.pushed.size() == 1);
    // Over: a request the server did not get yet leaves, also with no room for more.
    joins.over[255] = JoinState::joined;
    sink.room = false;
    CHECK(!watch.look(joins, sink, 0) && sink.waiting.empty());
    sink.room = true;
    CHECK(watch.look(joins, sink, 0) && watch.look(joins, sink, 0) && sink.pushed.size() == 2 && sink.pushed[1] ==
          R"({"type":"event","id":"je-00000000000000ff","event":"join.ended","group":"5","request":"255","reason":"joined"})");
    // It ended before it was ever told: nothing is said.
    joins.cards = {card(3)};
    sink.room = false;
    CHECK(!watch.look(joins, sink, 0));
    joins.cards.clear();
    joins.over[3] = JoinState::expired;
    sink.room = true;
    CHECK(watch.look(joins, sink, 0) && sink.pushed.size() == 2);
    std::uint64_t request = 10;
    for (const auto& r : {std::pair<JoinState, const char*>{JoinState::denied, "denied"}, {JoinState::expired, "expired"},
                          {JoinState::replaced, "replaced"}, {JoinState::failed, "failed"}}) {
        joins.cards = {card(++request)};
        CHECK(watch.look(joins, sink, 0));
        joins.cards.clear();
        joins.over[request] = r.first;
        CHECK(watch.look(joins, sink, 0));
        CHECK(sink.pushed.back().find(std::string(R"("reason":")") + r.second + '"') != std::string::npos);
    }

    // An invite the server was given.
    const auto count = sink.pushed.size();
    InviteInfo first{};
    first.size = kInviteBytes;
    first.expires_in_s = 180;
    first.bytes[kInviteBytes - 24] = 0xab;
    auto second = first;
    second.bytes[kInviteBytes - 24] = 0xcd;
    watch.invited(5, first, 1000, sink);
    CHECK(watch.look(joins, sink, 2000) && sink.pushed.size() == count);
    joins.lives = false;
    CHECK(watch.look(joins, sink, 3000) && watch.look(joins, sink, 4000) && sink.pushed.size() == count + 1);
    CHECK(sink.pushed.back() == R"({"type":"event","id":"iv-ab00000000000000","event":"invite.ended","group":"5"})");
    // The next code: a late word about the first would take it off the page.
    CHECK(sink.waiting.count("iv-ab00000000000000") == 1);
    watch.invited(5, second, 5000, sink);
    CHECK(sink.waiting.count("iv-ab00000000000000") == 0);
    // Run out in its own time: the server knew.
    joins.lives = true;
    CHECK(watch.look(joins, sink, 184999));
    joins.lives = false;
    CHECK(watch.look(joins, sink, 185000) && sink.pushed.size() == count + 1);
}
#endif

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

#if OPENTRAIL_SERVER_DIRECT
struct Direct final : DirectPort {
    bool on{true};
    Code next{Code::ok};
    unsigned calls{0};
    std::uint64_t group{0};
    MemberKey member{};
    std::uint32_t chat{0}, number{0};
    std::string text;
    DirectDelivery is{};
    DirectStatus status_is{};
    bool available() const override { return on; }
    Code note(std::uint64_t g, const MemberKey& m, std::uint32_t c = 0, std::uint32_t n = 0) {
        ++calls;
        group = g, member = m, chat = c, number = n;
        return next;
    }
    Code send(std::uint64_t g, const MemberKey& m, std::uint32_t c, std::string_view t, std::uint32_t& n) override {
        text = t;
        const auto code = note(g, m, c);
        n = calls;
        return code;
    }
    Code delivery(std::uint64_t g, const MemberKey& m, std::uint32_t c, std::uint32_t n, DirectDelivery& out) override {
        out = is;
        return note(g, m, c, n);
    }
    Code cancel(std::uint64_t g, const MemberKey& m, std::uint32_t c, std::uint32_t n, DirectDelivery& out) override {
        out = is;
        return note(g, m, c, n);
    }
    Code status(std::uint64_t g, const MemberKey& m, DirectStatus& out) override {
        out = status_is;
        return note(g, m);
    }
    Code check(std::uint64_t g, const MemberKey& m, DirectState& out) override {
        out = DirectState::app;
        return note(g, m);
    }
};

std::string hex_key(const char* byte) {
    std::string s;
    for (int i = 0; i < 32; ++i) s += byte;
    return s;
}

void direct_messages() {
    CommandDesk desk;
    Port port;
    Direct direct;
    desk.serve_direct(&direct);
    port.held = {group(5), group(6), group(7), group(8)};
    port.held[1].state = GroupState::ended;
    port.held[2].admin = false;
    port.held[3].state = GroupState::left;
    const auto to = [](const std::string& g, const char* m = "02") {
        return R"(,"group":")" + g + R"(","member":")" + hex_key(m) + '"';
    };
    const std::string chat = R"(,"chat":"0a2b3c4d")", number = R"(,"number":"3")", text = R"(,"text":"Hi")";
    const std::string ana = R"("ok":true,"group":"5","member":")" + hex_key("02") + '"';
    const auto good = [&](const std::string& id, const std::string& rest) {
        return R"({"type":"result","id":")" + id + "\"," + ana + rest + "}";
    };
    // What each says, and what reaches the board.
    CHECK(run(desk, port, command("direct.send", to("5") + chat + text, "s")) ==
          good("s", R"(,"chat":"0a2b3c4d","number":"1")"));
    CHECK(direct.group == 5 && direct.member == key(2) && direct.chat == 0x0a2b3c4d && direct.text == "Hi");
    CHECK(run(desk, port, command("direct.delivery", to("5") + chat + number)) ==
          good("c1", R"(,"chat":"0a2b3c4d","number":"3","state":"waiting")"));
    CHECK(direct.chat == 0x0a2b3c4d && direct.number == 3);
    direct.is.state = DirectDelivery::State::delivered;
    CHECK(run(desk, port, command("direct.cancel", to("5") + chat + number, "x")) ==
          good("x", R"(,"chat":"0a2b3c4d","number":"3","state":"delivered")"));
    direct.is.state = DirectDelivery::State::failed;
    const std::pair<DirectReason, const char*> reasons[] = {
        {DirectReason::expired, "expired"}, {DirectReason::off, "off"}, {DirectReason::removed, "removed"},
        {DirectReason::ended, "ended"}, {DirectReason::cancelled, "cancelled"}, {DirectReason::restarted, "restarted"}};
    for (const auto& reason : reasons) {
        direct.is.reason = reason.first;
        CHECK(run(desk, port, command("direct.delivery", to("5") + chat + number)) ==
              good("c1", std::string(R"(,"chat":"0a2b3c4d","number":"3","state":"failed","reason":")") + reason.second + '"'));
    }
    CHECK(run(desk, port, command("direct.status", to("5"))) == good("c1", R"(,"direct":"unknown","lastSent":"0","waiting":0)"));
    direct.status_is = {DirectState::ready, 0xffffffff, 4294967295U, 4};
    CHECK(run(desk, port, command("direct.status", to("5"))) ==
          good("c1", R"(,"direct":"ready","chat":"ffffffff","lastSent":"4294967295","waiting":4)"));
    CHECK(run(desk, port, command("direct.check", to("5"))) == good("c1", R"(,"direct":"app")"));
    // Who can be asked about, before the board's records are.
    const char* all[] = {"direct.send", "direct.delivery", "direct.cancel", "direct.status", "direct.check"};
    const std::string rest[] = {chat + text, chat + number, chat + number, "", ""};
    unsigned n = 0;
    const auto ask = [&](std::size_t i, const std::string& whom) {
        const auto id = "n" + std::to_string(++n), result = run(desk, port, command(all[i], whom + rest[i], id));
        const auto at = result.find("\"code\":\"");
        return at == std::string::npos ? std::string("ok") : result.substr(at + 8, result.size() - at - 10);
    };
    for (std::size_t i = 0; i < 5; ++i) {
        const auto calls = direct.calls;
        const bool kept = i == 1 || i == 2;  // a text's record outlives the member and the group
        CHECK(ask(i, to("9")) == "not_found" && ask(i, to("7")) == "not_admin" && ask(i, to("8")) == "not_admin");
        CHECK(ask(i, to("5", "01")) == "refused" && direct.calls == calls);
        CHECK(ask(i, to("5", "09")) == (kept ? "ok" : "not_found") && ask(i, to("6")) == (kept ? "ok" : "refused"));
        CHECK(direct.calls == calls + (kept ? 2 : 0));
        for (const auto code : {Code::invalid, Code::not_found, Code::refused, Code::full, Code::busy, Code::unavailable,
                                Code::uncertain}) {
            direct.next = code;
            CHECK(ask(i, to("5")) != "ok");
        }
        direct.next = Code::ok;
    }
    // Fields.
    const auto valid = [](const std::string& name, const std::string& f) {
        Command c{};
        CHECK(decode(command(name, f), c) && c.kind != CommandKind::unsupported);
        return c.valid;
    };
    for (std::size_t i = 0; i < 5; ++i) {
        CHECK(valid(all[i], to("5") + rest[i]) && !valid(all[i], R"(,"group":"5")" + rest[i]));
        CHECK(!valid(all[i], R"(,"member":")" + hex_key("02") + '"' + rest[i]));
    }
    CHECK(!valid("direct.send", to("5") + text) && !valid("direct.send", to("5") + chat));
    CHECK(!valid("direct.delivery", to("5") + chat) && !valid("direct.cancel", to("5") + number));
    for (const char* bad : {"00000000", "0A2B3C4D", "a2b3c4d", "00a2b3c4d", "0a2b3c4g", ""})
        CHECK(!valid("direct.send", to("5") + R"(,"chat":")" + bad + '"' + text));
    CHECK(valid("direct.send", to("5") + chat + ",\"text\":\"" + std::string(80, 't') + '"') &&
          !valid("direct.send", to("5") + chat + ",\"text\":\"" + std::string(81, 't') + '"'));
    // The same id sends once and cancels once, also with the longest result.
    port.held[0].group = 18446744073709551615ULL;
    const std::string id(64, 'i'), id2(64, 'k');
    direct.is = {DirectDelivery::State::failed, DirectReason::restarted};
    const std::string most = to("18446744073709551615") + R"(,"chat":"ffffffff")";
    for (const auto& changing : {command("direct.send", most + text, id),
                                 command("direct.cancel", most + R"(,"number":"4294967295")", id2)}) {
        const auto first = run(desk, port, changing);
        const auto calls = direct.calls;
        CHECK(first.find("\"ok\":true") != std::string::npos && run(desk, port, changing) == first && direct.calls == calls);
        // Not even a remembered result goes over a link without direct messages.
        direct.on = false;
        CHECK(run(desk, port, changing).find("unsupported") != std::string::npos && direct.calls == calls);
        direct.on = true;
    }
    // A link without them, and a desk without them.
    CommandDesk plain;
    for (std::size_t i = 0; i < 5; ++i) {
        direct.on = false;
        CHECK(ask(i, to("6")) == "unsupported");
        CHECK(run(plain, port, command(all[i], to("6") + rest[i])) == failed("unsupported"));
    }
    // The roster: only while there are direct messages.
    direct.on = true;
    port.held[1].members[1].direct = DirectState::off;
    const auto roster = run(desk, port, command("group.roster", R"(,"group":"6")"));
    CHECK(roster.find(R"("signalAgo":43,"direct":"off"})") != std::string::npos);
    CHECK(roster.find("\"direct\"") == roster.rfind("\"direct\""));
}

void direct_records() {
    std::array<char, kMessageBytes> out{};
    const std::string words = "At the \"gate\"";
    DirectText t{18446744073709551615ULL, key(2), "Ana", 0x1a2b3c4d, 5, 2,
                 reinterpret_cast<const std::uint8_t*>(words.data()), words.size()};
    const auto made = [&] { return std::string(out.data(), encode_direct_text(out.data(), out.size(), t)); };
    CHECK(made() == R"({"type":"direct_text","id":"d-1a2b3c4d-5","group":"18446744073709551615","member":")" + hex_key("02") +
                        R"(","name":"Ana","chat":"1a2b3c4d","number":"5","missing":2,"text":"At the \"gate\""})");
    // The longest text, every byte escaped, still fits.
    const std::string quotes(kSendBytes, '"'), longer(kSendBytes + 1, 'x'), name(kNameBytes, '"');
    const auto was = t;
    t = {18446744073709551615ULL, key(2), name, 0xffffffff, 4294967295U, 255,
         reinterpret_cast<const std::uint8_t*>(quotes.data()), quotes.size()};
    CHECK(!made().empty());
    t.text = reinterpret_cast<const std::uint8_t*>(longer.data());
    t.size = longer.size();
    CHECK(made().empty());
    for (int i = 0; i < 5; ++i) {
        t = was;
        if (i == 0) t.group = 0;
        if (i == 1) t.name = {};
        if (i == 2) t.chat = 0;
        if (i == 3) t.number = 0;
        if (i == 4) t.size = 0;
        CHECK(made().empty());
    }
    const std::string start = R"({"type":"event","id":"de-1","event":")", who = R"(","group":"5","member":")" + hex_key("02") + '"';
    CHECK(std::string(out.data(), encode_direct_delivery(out.data(), out.size(), "de-1", 5, key(2), 0x1a2b3c4d, 7,
                                                         {DirectDelivery::State::failed, DirectReason::expired})) ==
          start + "direct.delivery" + who + R"(,"chat":"1a2b3c4d","number":"7","state":"failed","reason":"expired"})");
    CHECK(std::string(out.data(), encode_direct_delivery(out.data(), out.size(), "de-1", 5, key(2), 0x1a2b3c4d, 7,
                                                         {DirectDelivery::State::delivered, DirectReason::none})) ==
          start + "direct.delivery" + who + R"(,"chat":"1a2b3c4d","number":"7","state":"delivered"})");
    CHECK(std::string(out.data(), encode_direct_changed(out.data(), out.size(), "de-1", 5, key(2), DirectState::ready)) ==
          start + "direct.changed" + who + R"(,"direct":"ready"})");
    CHECK(encode_direct_changed(out.data(), out.size(), "", 5, key(2), DirectState::ready) == 0);
}
#else
void not_in_this_build() {
    CommandDesk desk;
    Port port;
    port.held = {group(5)};
    CHECK(run(desk, port, command("direct.send", R"(,"group":"5")")) == failed("unsupported") && port.calls == 0);
}
#endif
}  // namespace

int main() {
#if OPENTRAIL_GROUPS_NEARBY
    join_commands();
    join_events();
    std::printf("2 groups nearby groups, ");
#endif
#if OPENTRAIL_SERVER_DIRECT
    direct_messages();
    direct_records();
    std::printf("2 direct message groups, ");
#else
    not_in_this_build();
#endif
    decoding();
    fields();
    results();
    largest();
    repeats();
    new_boot();
    queue();
    joins_not_offered();
    signals();
    events();
    names();
    hello();
    std::printf("gateway commands: 12 groups passed\n");
}
