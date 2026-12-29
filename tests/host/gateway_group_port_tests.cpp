// Gateway build (D-374), dev-1: every server command on the real
// ConfigurationGroupOwner, the one the phone uses, over memory storage.

#include "opentrail/gateway_group_port.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

using namespace opentrail::gateway;
namespace companion = opentrail::companion;
namespace roster = opentrail::identity::roster;
using KvError = opentrail::persistence::PersistentKvBackendError;

namespace {
void check(bool ok, const char* what, int line) {
    if (ok) return;
    std::fprintf(stderr, "FAIL %d: %s\n", line, what);
    std::exit(1);
}
#define CHECK(x) check(static_cast<bool>(x), #x, __LINE__)

class Store final : public opentrail::persistence::PersistentKvBackend {
public:
    KvError read_blob(const char*, const char*, const char* key, std::uint8_t* bytes, std::size_t capacity,
                      std::size_t& size) override {
        const auto at = records.find(key);
        if (at == records.end()) return KvError::not_found;
        size = at->second.size();
        if (size > capacity) return KvError::invalid_argument;
        std::copy(at->second.begin(), at->second.end(), bytes);
        return KvError::none;
    }
    KvError write_blob(const char*, const char*, const char* key, const std::uint8_t* bytes, std::size_t size) override {
        staged[key].assign(bytes, bytes + size);
        return KvError::none;
    }
    KvError erase_key(const char*, const char*, const char* key) override {
        erased.push_back(key);
        return KvError::none;
    }
    KvError commit(const char*, const char*) override {
        if (fail) {
            staged.clear();
            erased.clear();
            return KvError::io_failure;
        }
        for (auto& s : staged) records[s.first] = s.second;
        for (auto& e : erased) records.erase(e);
        staged.clear();
        erased.clear();
        return KvError::none;
    }
    std::map<std::string, std::vector<std::uint8_t>> records, staged;
    std::vector<std::string> erased;
    bool fail{false};
};

// Deterministic stand-in, as in companion_group_owner_tests.cpp.
roster::Signature mark(const roster::PublicKey& key, const std::uint8_t* bytes, std::size_t size) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const auto b : key) hash = (hash ^ b) * 1099511628211ULL;
    for (std::size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 1099511628211ULL;
    roster::Signature out{};
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = static_cast<std::uint8_t>(hash >> (8 * (i % 8)));
    return out;
}
class Crypto final : public roster::RosterCrypto {
public:
    bool verify(const roster::Signature& s, const std::uint8_t* b, std::size_t n, const roster::PublicKey& k) const override {
        return s == mark(k, b, n);
    }
    bool digest(const std::uint8_t* b, std::size_t n, roster::Digest& out) const override {
        const auto m = mark({}, b, n);
        std::copy_n(m.begin(), out.size(), out.begin());
        return true;
    }
    bool fingerprint(const roster::PublicKey& k, roster::Fingerprint& out) const override {
        out = k;
        return true;
    }
};
class Signer final : public roster::RosterSigner {
public:
    const roster::PublicKey& public_key() const override { return key; }
    bool sign(const std::uint8_t* b, std::size_t n, roster::Signature& out) const override {
        out = mark(key, b, n);
        return true;
    }
    roster::PublicKey key{1, 2, 3};
};

class Platform final : public companion::GroupConfigurationPlatform {
public:
    const roster::RosterSigner* prepare() noexcept override { return ready ? &signer : nullptr; }
    bool random_group_id(std::uint64_t& out) noexcept override {
        out = ++ids;
        return true;
    }
    bool random_invite_id(roster::qr::Nonce& out) noexcept override {
        out = {};
        out[0] = 9;
        out[1] = ++invites;
        return true;
    }
    const roster::RosterSigner* invite_signer(const roster::qr::Descriptor&) noexcept override { return &signer; }
    const roster::RosterSigner* successor_signer(const roster::Roster&, const roster::Roster&) noexcept override {
        return &signer;
    }
    bool qr_join_running(std::uint64_t g) noexcept override { return g == joining; }
    bool wipe_group_pair_keys(std::uint64_t) noexcept override {
        ++wiped;
        return true;
    }
    companion::GroupRecordsRoom group_records_room(const roster::GroupName*, std::size_t,
                                                   const roster::Fingerprint&) noexcept override {
        return room;
    }
    companion::GroupConfigurationResult group_messages(const companion::GroupConfigurationCommand& c) noexcept override {
        last = c;
        if (c.operation == companion::GroupConfigurationOperation::send_group_text) ++sent;
        companion::GroupConfigurationResult r{c.operation, messages};
        r.delivery = {c.text.group_id, c.text.number ? c.text.number : 17, 2, 1, 0, 1};
        return r;
    }
    Signer signer;
    bool ready{true};
    std::uint64_t ids{100}, joining{0};
    std::uint8_t invites{0};
    unsigned wiped{0}, sent{0};
    companion::GroupRecordsRoom room{companion::GroupRecordsRoom::room};
    companion::GroupConfigurationStatus messages{companion::GroupConfigurationStatus::ok};
    companion::GroupConfigurationCommand last{};
};

struct Phone final : companion::DeviceNameAuthoritySource {
    companion::DeviceNameAuthority current() noexcept override { return state; }
    // No phone connected: the gateway works all the same.
    companion::DeviceNameAuthority state{companion::DeviceNamePhase::disconnected, {}, 1000};
};
struct Links final : MemberLinks {
    bool local(MemberKey& out) override {
        out = {1, 2, 3};
        return true;
    }
    bool connected(std::uint64_t, const MemberKey& m) override { return m[0] == 50; }
    std::optional<std::uint32_t> heard_ago_s(std::uint64_t, const MemberKey& m) override {
        return m[0] == 50 ? std::optional<std::uint32_t>(4) : std::nullopt;
    }
    std::optional<Signal> signal(const MemberKey& m) override {
        return m[0] == 50 ? std::optional<Signal>(Signal{-90, 12, 4}) : std::nullopt;
    }
#if OPENTRAIL_SERVER_DIRECT
    std::optional<DirectState> direct(std::uint64_t, const MemberKey&) override { return state; }
    Code may_forget(std::uint64_t) override {
        ++asked;
        return forget;
    }
    std::optional<DirectState> state;
    Code forget{Code::ok};
    unsigned asked{0};
#endif
#if OPENTRAIL_GROUPS_NEARBY
    void removed_by_admin(std::uint64_t group, const MemberKey& m) override { removed.push_back({group, m}); }
#endif
    std::vector<std::pair<std::uint64_t, MemberKey>> removed;
};

struct Bench {
    Phone phone;
    ServerAuthority authority{phone};
    Store rosters, catalog, joins;
    Crypto crypto;
    Platform platform;
    companion::ConfigurationGroupOwner owner{authority, rosters, catalog, joins, crypto, platform};
    Links links;
    OwnerGroupPort port{owner, owner, authority, links, "Bench gateway"};

    std::uint64_t create(const char* name = "Trip") {
        std::uint64_t g = 0;
        CHECK(port.create(name, LocationRule::required, g) == Code::ok && g != 0);
        return g;
    }
    // A phone's board joins with the live invite, as the QR join does it.
    MemberKey join(std::uint64_t group, std::uint8_t who) {
        InviteInfo invite{};
        CHECK(port.invite(group, "", invite) == Code::ok);
        roster::qr::DescriptorBytes wire{};
        wire.size = invite.size;
        std::copy_n(invite.bytes.begin(), invite.size, wire.bytes.begin());
        roster::qr::Descriptor d{};
        CHECK(roster::qr::verify_descriptor(wire, crypto, d) && d.group == group);
        MemberKey member{};
        member[0] = who;
        std::array<std::uint8_t, roster::kMaximumRosterBytes> out{};
        std::size_t size = 0;
        CHECK(owner.add_qr_join_member(d, member, "Ana" + std::to_string(who), out.data(), out.size(), size) ==
              companion::GroupConfigurationStatus::ok);
        CHECK(owner.revoke_qr_join_invite(d));
        return member;
    }
};

void create_and_read() {
    Bench b;
    std::array<std::uint64_t, kGroups> held{};
    std::size_t count = 9;
    CHECK(b.port.groups(held, count) == Code::ok && count == 0);
    const auto g = b.create();
    GroupInfo info{};
    CHECK(b.port.info(g, info) == Code::ok && info.name_view() == "Trip" && info.rule == LocationRule::required);
    CHECK(info.admin && info.version == 1 && info.member_count == 1 && info.members[0].self && info.members[0].admin);
    const auto ana = b.join(g, 50), bo = b.join(g, 51);
    CHECK(b.port.info(g, info) == Code::ok && info.version == 3 && info.member_count == 3);
    CHECK(info.members[1].key == ana && info.members[1].name_view() == "Ana50" && info.members[1].connected &&
          info.members[1].heard_ago_s == 4U && info.members[1].signal && info.members[1].signal->rssi_dbm == -90 && !info.members[1].self && !info.members[1].admin);
    CHECK(info.members[2].key == bo && !info.members[2].connected && !info.members[2].heard_ago_s &&
          !info.members[2].signal && !info.members[0].signal);
    CHECK(b.port.info(999, info) == Code::not_found);
    std::uint64_t other = 0;
    CHECK(b.port.create("bad\nname", LocationRule::off, other) == Code::invalid);
    b.platform.room = companion::GroupRecordsRoom::full;
    CHECK(b.port.create("x", LocationRule::off, other) == Code::full);
    b.platform.room = companion::GroupRecordsRoom::room;
    for (int i = 0; i < 3; ++i) b.create();
    CHECK(b.port.create("fifth", LocationRule::off, other) == Code::full);
    b.platform.ready = false;
    CHECK(b.port.create("x", LocationRule::off, other) == Code::unavailable);
    CHECK(b.port.info(g, info) != Code::ok);
}

void storage_failure_is_uncertain() {
    Bench b;
    b.create();
    b.rosters.fail = true;
    std::uint64_t g = 0;
    CHECK(b.port.create("x", LocationRule::off, g) == Code::uncertain);
}

void invites() {
    Bench b;
    const auto g = b.create();
    InviteInfo first{}, again{};
    CHECK(b.port.invite(g, "", first) == Code::ok && first.expires_in_s == 180);
    b.phone.state.now_ms += 60'000;
    CHECK(b.port.invite(g, "Someone else", again) == Code::ok && again.expires_in_s == 120);
    CHECK(again.size == first.size && again.bytes == first.bytes);
    roster::qr::DescriptorBytes wire{};
    wire.size = first.size;
    std::copy_n(first.bytes.begin(), first.size, wire.bytes.begin());
    roster::qr::Descriptor d{};
    CHECK(roster::qr::verify_descriptor(wire, b.crypto, d));
    CHECK(std::string(reinterpret_cast<const char*>(d.label.data()), d.label_bytes) == "Bench gateway");
    CHECK(b.port.invite(g, "a\tb", again) == Code::invalid && b.port.invite(999, "", again) == Code::not_found);
    b.phone.state.now_ms += 120'000;
    CHECK(b.port.invite(g, "Ana", again) == Code::ok && again.expires_in_s == 180 && again.bytes != first.bytes);
    b.phone.state.now_ms += 180'000;
    b.platform.joining = g;
    CHECK(b.port.invite(g, "", again) == Code::busy);
    b.platform.joining = 0;
    // The same while the invite they scanned is still live.
    CHECK(b.port.invite(g, "", again) == Code::ok);
    b.platform.joining = g;
    CHECK(b.port.invite(g, "", again) == Code::busy);
    b.platform.joining = 0;
    CHECK(b.port.invite(g, "", again) == Code::ok);
    // The roster moves on while an invite is out: busy until it ends.
    const auto ana = b.join(g, 50);
    CHECK(b.port.invite(g, "", again) == Code::ok && b.port.remove(g, ana) == Code::ok);
    CHECK(b.port.invite(g, "", again) == Code::busy);
    b.phone.state.now_ms += 180'000;
    for (std::uint8_t i = 0; i < 5; ++i) b.join(g, static_cast<std::uint8_t>(60 + i));
    CHECK(b.port.invite(g, "", again) == Code::full);
}

void remove_member() {
    Bench b;
    const auto g = b.create();
    const auto ana = b.join(g, 50), bo = b.join(g, 51);
    GroupInfo info{};
    CHECK(b.port.remove(g, ana) == Code::ok && b.port.info(g, info) == Code::ok);
    CHECK(info.version == 4 && info.member_count == 2 && info.members[1].key == bo);
    CHECK(b.port.remove(g, ana) == Code::ok && b.port.info(g, info) == Code::ok && info.version == 4);
    CHECK(b.port.remove(g, {1, 2, 3}) == Code::refused && b.port.remove(999, bo) == Code::not_found);
    b.rosters.fail = true;
    CHECK(b.port.remove(g, bo) == Code::uncertain);
#if OPENTRAIL_GROUPS_NEARBY
    // D-400: told once, for the removal that was stored. Not for the repeat,
    // the refusals or the failure; and not for a member's own Leave.
    CHECK(b.links.removed.size() == 1 && b.links.removed[0].first == g && b.links.removed[0].second == ana);
    b.rosters.fail = false;
    Bench c;
    const auto h = c.create();
    const auto cy = c.join(h, 52);
    CHECK(c.owner.messaging_remove_member(h, cy) && c.links.removed.empty());
    CHECK(c.port.remove(h, cy) == Code::ok && c.links.removed.empty());
#endif
}

// A member the gateway has no connection with and has not heard is removed all
// the same: the new roster is signed and stored here.
void remove_out_of_range() {
    Bench b;
    const auto g = b.create();
    const auto bo = b.join(g, 51);
    GroupInfo info{};
    CHECK(b.port.info(g, info) == Code::ok && !info.members[1].connected && !info.members[1].heard_ago_s);
    CHECK(b.port.remove(g, bo) == Code::ok);
    CHECK(b.port.info(g, info) == Code::ok && info.version == 3 && info.member_count == 1);
}

// The same id again, as the server sends it after a lost result: run once.
void repeated_ids() {
    Bench b;
    CommandDesk desk;
    const auto run = [&](const std::string& json) {
        Command c{};
        CHECK(decode_command(json.data(), json.size(), c));
        std::array<char, kResultBytes> out{};
        return std::string(out.data(), desk.run(c, b.port, out.data(), out.size()));
    };
    const std::string create = R"({"type":"command","id":"c-1","command":"group.create","name":"Trip","rule":"off"})";
    const auto made = run(create);
    CHECK(made.find("\"ok\":true") != std::string::npos && run(create) == made);
    std::array<std::uint64_t, kGroups> held{};
    std::size_t count = 0;
    CHECK(b.port.groups(held, count) == Code::ok && count == 1);
    const std::string send = R"({"type":"command","id":"c-2","command":"group.send","group":")" + std::to_string(held[0]) +
                             R"(","text":"Hello"})";
    const auto sent = run(send);
    CHECK(sent.find("\"ok\":true") != std::string::npos && run(send) == sent && b.platform.sent == 1);
}

void send_and_delivery() {
    Bench b;
    const auto g = b.create();
    DeliveryInfo d{};
    CHECK(b.port.send(g, "Hello", d) == Code::ok && d.number == 17 && d.total == 2 && d.no_pair == 1);
    CHECK(b.platform.last.text.group_id == g && b.platform.last.text.size == 5 && b.platform.last.text.bytes[4] == 'o');
    CHECK(b.port.delivery(g, 17, d) == Code::ok && d.number == 17 && d.delivered == 1 && d.total == 2);
    CHECK(b.port.delivery(g, 0, d) == Code::refused && b.port.send(999, "x", d) == Code::not_found);
    b.platform.messages = companion::GroupConfigurationStatus::missing;
    CHECK(b.port.send(g, "x", d) == Code::busy && b.port.delivery(g, 18, d) == Code::not_found);
    b.platform.messages = companion::GroupConfigurationStatus::unavailable;
    CHECK(b.port.send(g, "x", d) == Code::unavailable);
    // I-564: a text the board did not take may be sent again; an unsure one may not.
    b.platform.messages = companion::GroupConfigurationStatus::stale;
    CHECK(b.port.send(g, "x", d) == Code::busy);
    b.platform.messages = companion::GroupConfigurationStatus::uncertain;
    CHECK(b.port.send(g, "x", d) == Code::uncertain);
}

void end_and_forget() {
    Bench b;
    const auto g = b.create();
    const auto ana = b.join(g, 50);
    CHECK(b.port.forget(g) == Code::refused && b.port.end(999) == Code::not_found);
    CHECK(b.port.end(g) == Code::ok && b.port.end(g) == Code::ok);
    GroupInfo info{};
    CHECK(b.port.info(g, info) == Code::ok && info.state == GroupState::ended && info.version == 3);
    DeliveryInfo d{};
    InviteInfo invite{};
    CHECK(b.port.send(g, "x", d) == Code::refused && b.port.invite(g, "", invite) == Code::refused);
    CHECK(b.port.remove(g, ana) == Code::refused && b.port.delivery(g, 0, d) == Code::ok && d.delivered == 1);
#if OPENTRAIL_SERVER_DIRECT
    // Its members' private texts first; an active group never gets that far.
    CHECK(b.links.asked == 0);
    for (const auto code : {Code::busy, Code::unavailable}) {
        b.links.forget = code;
        CHECK(b.port.forget(g) == code && b.platform.wiped == 0 && b.port.info(g, info) == Code::ok);
    }
    b.links.forget = Code::ok;
    // The roster has the state for each member but not for the gateway itself.
    CHECK(!info.members[0].direct && !info.members[1].direct);
    b.links.state = DirectState::app;
    CHECK(b.port.info(g, info) == Code::ok && !info.members[0].direct && info.members[1].direct == DirectState::app);
#endif
    CHECK(b.port.forget(g) == Code::ok && b.platform.wiped == 1 && b.port.forget(g) == Code::not_found);
    std::array<std::uint64_t, kGroups> held{};
    std::size_t count = 9;
    CHECK(b.port.groups(held, count) == Code::ok && count == 0);
}

// A group someone else administers: read it, never run it.
void not_the_admin() {
    Bench b;
    Signer other;
    other.key = {7, 7};
    roster::Roster first{}, second{};
    CHECK(roster::create_first(77, other.key, "Boss", roster::LocationRule::off, "Theirs", first) && roster::sign(first, other));
    CHECK(roster::add_member(first, b.crypto, {1, 2, 3}, "Gate", second) && roster::sign(second, other));
    std::array<std::uint8_t, roster::kMaximumRosterBytes> bytes{};
    auto size = roster::encode(second, bytes.data(), bytes.size());
    CHECK(size && b.owner.offer_member_roster(77, other.key, bytes.data(), size));
    GroupInfo info{};
#if OPENTRAIL_SERVER_DIRECT
    b.links.state = DirectState::ready;
#endif
    CHECK(b.port.info(77, info) == Code::ok && !info.admin && info.member_count == 2 && info.members[1].self);
#if OPENTRAIL_SERVER_DIRECT
    CHECK(!info.members[0].direct && !info.members[1].direct);
#endif
    DeliveryInfo d{};
    InviteInfo invite{};
    CHECK(b.port.invite(77, "", invite) == Code::not_admin && b.port.remove(77, other.key) == Code::not_admin);
    CHECK(b.port.send(77, "x", d) == Code::not_admin && b.port.end(77) == Code::not_admin);
    CHECK(b.port.delivery(77, 0, d) == Code::not_admin);
#if OPENTRAIL_SERVER_DIRECT
    // Another member of it: its private texts are with that group's own server.
    roster::Roster more{};
    CHECK(roster::add_member(second, b.crypto, {4, 5, 6}, "Eve", more) && roster::sign(more, other));
    size = roster::encode(more, bytes.data(), bytes.size());
    CHECK(size && b.owner.offer_member_roster(77, other.key, bytes.data(), size));
    CHECK(b.port.info(77, info) == Code::ok && info.member_count == 3 && !info.members[0].direct && !info.members[1].direct &&
          !info.members[2].direct);
    second = more;
#endif
    // Its admin takes this board off: listed as left, and it can be cleared.
    roster::Roster third{};
    CHECK(roster::remove_member(second, b.crypto, {1, 2, 3}, third) && roster::sign(third, other));
    size = roster::encode(third, bytes.data(), bytes.size());
    CHECK(size && b.owner.offer_member_roster(77, other.key, bytes.data(), size));
    CHECK(b.port.info(77, info) == Code::ok && info.state == GroupState::left && b.port.forget(77) == Code::ok);
}

// The server's session exists only while one of its commands runs.
void authority() {
    Bench b;
    CHECK(b.authority.current().phase == companion::DeviceNamePhase::disconnected);
    b.create();
    CHECK(b.authority.current().phase == companion::DeviceNamePhase::disconnected);
    companion::DeviceNameContext served{};
    {
        const ServerAuthority::Serving serving(b.authority);
        served = b.authority.current().context;
        CHECK(b.authority.current().phase == companion::DeviceNamePhase::ready && b.authority.current().now_ms == 1000);
    }
    companion::GroupConfigurationCommand c{};
    c.operation = companion::GroupConfigurationOperation::create;
    CHECK(b.owner.execute(served, c, 1000).status == companion::GroupConfigurationStatus::refused);
    // A connected phone keeps working as before.
    b.phone.state = {companion::DeviceNamePhase::connected, {1, 2, 3, 4, 5, 6, 7}, 2000};
    CHECK(b.owner.execute(b.phone.state.context, c, 2000).status == companion::GroupConfigurationStatus::ok);
}
}  // namespace

int main() {
    create_and_read();
    storage_failure_is_uncertain();
    invites();
    remove_member();
    remove_out_of_range();
    repeated_ids();
    send_and_delivery();
    end_and_forget();
    not_the_admin();
    authority();
    std::printf("gateway group port: 10 groups passed\n");
}
