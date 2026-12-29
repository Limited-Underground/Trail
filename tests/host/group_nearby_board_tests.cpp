// Groups nearby and request to join on whole boards
// (docs/security/GROUPS_NEARBY_V1.md): the phone commands (encoded, as over
// Bluetooth), GroupNearbyBoard, the real group owner over its records, and the
// real group join run with the invite an approval sends. Real pinned libsodium.
#include "group_nearby_test_support.hpp"

#include "opentrail/companion_group_owner.hpp"
#include "opentrail/gateway_group_port.hpp"
#include "opentrail/gateway_join_port.hpp"
#include "opentrail/group_nearby_board.hpp"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>

namespace {
using namespace opentrail::companion;
namespace p = opentrail::persistence;
using KvError = p::PersistentKvBackendError;
using Op = GroupNearbyOperation;
using NearbyStatus = GroupNearbyStatus;
using Ask = GroupAskState;
using Shown = GroupNearbyShown;
using Bytes = std::vector<std::uint8_t>;

class MemoryStore final : public p::PersistentKvBackend {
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
        key_ = key;
        pending_.assign(bytes, bytes + size);
        erase_ = false;
        return KvError::none;
    }
    KvError erase_key(const char*, const char*, const char* key) override {
        key_ = key;
        erase_ = true;
        return KvError::none;
    }
    KvError commit(const char*, const char*) override {
        if (erase_) records.erase(key_);
        else records[key_] = pending_;
        return KvError::none;
    }
    std::map<std::string, Bytes> records;

private:
    std::string key_;
    Bytes pending_;
    bool erase_{false};
};

struct Authority final : DeviceNameAuthoritySource {
    DeviceNameAuthority state{DeviceNamePhase::connected, {1, 2, 3, 4, 5, 6, 7}, 1000};
    DeviceNameAuthority current() noexcept override { return state; }
};

struct Platform final : GroupConfigurationPlatform {
    Identity& id;
    Random& random;
    std::function<void()> stored;
    std::uint64_t admin_join{0};
    bool any_join{false}, ready{true};
    GroupRecordsRoom room{GroupRecordsRoom::room};
    Platform(Identity& i, Random& rnd) : id(i), random(rnd) {}
    const r::RosterSigner* prepare() noexcept override { return ready ? &id : nullptr; }
    bool random_group_id(std::uint64_t& out) noexcept override {
        std::array<std::uint8_t, 8> b{};
        (void)random.fill(b.data(), b.size());
        std::copy(b.begin(), b.end(), reinterpret_cast<std::uint8_t*>(&out));
        return true;
    }
    bool random_invite_id(qr::Nonce& out) noexcept override { return random.fill(out.data(), out.size()).ok(); }
    const r::RosterSigner* invite_signer(const qr::Descriptor&) noexcept override { return &id; }
    const r::RosterSigner* successor_signer(const r::Roster&, const r::Roster&) noexcept override { return &id; }
    void roster_stored(std::uint64_t) noexcept override { if (stored) stored(); }
    bool qr_join_running(std::uint64_t group) noexcept override { return group != 0 && group == admin_join; }
    bool any_join_running() noexcept override { return any_join; }
    GroupRecordsRoom group_records_room(const r::GroupName*, std::size_t, const r::Fingerprint&) noexcept override {
        return room;
    }
};

struct Board final : GroupNearbyPorts {
    Identity id;
    Random random;
    Policy policy;
    MemoryStore rosters, catalog, joins;
    Authority phone;
    opentrail::gateway::ServerAuthority authority{phone};  // the phone's, but for a server command
    Platform platform{id, random};
    std::unique_ptr<ConfigurationGroupOwner> owner;
    std::unique_ptr<GroupNearbyBoard> nearby;
    std::string name;
    std::optional<DiscoverableRecord> record;
    bool load_fails{false}, save_fails{false};
    unsigned saves{0};
    std::map<std::size_t, std::vector<std::uint8_t>> removed;  // as in flash
    bool removed_load_fails{false}, removed_save_fails{false};
    unsigned removed_saves{0};
    bool other_rule{false};  // as after a roster with another location rule

    Board(std::uint8_t tag, std::string own) : id(tag), random(tag), name(std::move(own)) { start(); }
    // Again after a restart: only what is stored remains.
    void start() {
        nearby.reset();
        platform.admin_join = 0;
        platform.any_join = false;
        owner = std::make_unique<ConfigurationGroupOwner>(authority, rosters, catalog, joins, crypto, platform);
        nearby = std::make_unique<GroupNearbyBoard>(random, id.key, policy, crypto, *this);
        platform.stored = [this] { nearby->groups_changed(); };
        nearby->service(phone.state);
    }

    // GroupNearbyPorts, as board_group_nearby_runtime.cpp.
    GroupState group(GroupId g, Group& out) override {
        ConfigurationGroupOwner::NearbyGroup held{};
        using S = ConfigurationGroupOwner::NearbyGroupState;
        const auto state = owner->nearby_group(g, held);
        out.rule = static_cast<std::uint8_t>(other_rule ? r::LocationRule::off : held.rule);
        out.name = held.name;
        out.has_room = held.has_room();
        return state == S::active ? GroupState::active : state == S::not_ours ? GroupState::not_ours : GroupState::unavailable;
    }
    bool member_name(GroupId g, const qr::ApprovedJoiner& device, GroupNearbyName& out) override {
        GroupConfigurationLabel label{};
        if (!owner->nearby_member_name(g, device, label)) return false;
        out = {};
        out.size = label.size;
        std::copy_n(label.bytes.begin(), label.size, out.bytes.begin());
        return true;
    }
    ApproveStatus approve(GroupId g, const qr::ApprovedJoiner& device, std::string_view as,
                          qr::DescriptorBytes& out) override { return owner->approve_joiner(g, device, as, out); }
    void withdraw(GroupId g) override { owner->withdraw_approved(g); }
    bool join_running() override { return platform.any_join || owner->pending_join_now(); }
    GroupId admin_join() override { return platform.admin_join; }
    bool place_free() override {
        std::array<std::uint64_t, kConfigurationGroupSlots> held{};
        std::size_t count = 0;
        return !owner->messaging_held_groups(held, count) || count < held.size();
    }
    GroupConfigurationStatus join(const qr::DescriptorBytes& invite) override { return owner->join_approved(invite); }
    w::Name<w::kRequestNameMaxBytes> own_name() override {
        w::Name<w::kRequestNameMaxBytes> out{};
        out.size = static_cast<std::uint8_t>(name.size());
        std::copy(name.begin(), name.end(), out.bytes.begin());
        return out;
    }
    Load load(DiscoverableRecord& out) override {
        if (load_fails) return Load::failed;
        if (!record) return Load::absent;
        out = *record;
        return Load::kept;
    }
    bool save(const DiscoverableRecord& value) override {
        if (save_fails) return false;
        ++saves;
        record = value;
        return true;
    }

    Load load_removed(std::size_t place, RemovedRecord& out, std::size_t& size) override {
        CHECK(place < kRemovedGroups);
        if (removed_load_fails) return Load::failed;
        const auto at = removed.find(place);
        if (at == removed.end()) return Load::absent;
        std::copy(at->second.begin(), at->second.end(), out.begin());
        size = at->second.size();
        return Load::kept;
    }
    bool save_removed(std::size_t place, const RemovedRecord& value, std::size_t size) override {
        CHECK(place < kRemovedGroups && size <= value.size());
        if (removed_save_fails) return false;
        ++removed_saves;
        if (size == 0) removed.erase(place);
        else removed[place].assign(value.begin(), value.begin() + static_cast<std::ptrdiff_t>(size));
        return true;
    }
    // The gateway's group.remove, and a member's own Leave.
    void remove_as_admin(GroupId g, const IdentityKey& member) {
        CHECK(owner->messaging_remove_member(g, member));
        nearby->removed_by_admin(g, member);
    }
    void take_leave(GroupId g, const IdentityKey& member) { CHECK(owner->messaging_remove_member(g, member)); }

    // One phone command, encoded both ways as over Bluetooth.
    GroupNearbyResult phone_command(GroupNearbyCommand command) {
        std::array<std::uint8_t, kConfigurationPayloadBytes> b{};
        const auto sent = encode_group_nearby_command(command, b.data(), b.size());
        CHECK(sent.encoded() && is_group_nearby_payload(b.data(), sent.encoded_bytes));
        const auto heard = decode_group_nearby_command(b.data(), sent.encoded_bytes);
        CHECK(heard.decoded());
        CHECK(!decode_group_nearby_command(b.data(), sent.encoded_bytes - 1).decoded());
        CHECK(!decode_group_nearby_command(b.data(), sent.encoded_bytes + 1).decoded());
        const auto result = nearby->execute(phone.state.context, heard.value);
        CHECK(group_nearby_result_matches(heard.value, result));
        const auto answer = encode_group_nearby_result(result, b.data(), b.size());
        CHECK(answer.encoded());
        const auto read = decode_group_nearby_result(b.data(), answer.encoded_bytes);
        CHECK(read.decoded() && read.value.status == result.status && read.value.operation == result.operation);
        CHECK(!decode_group_nearby_result(b.data(), answer.encoded_bytes - 1).decoded());
        CHECK(answer.encoded_bytes == b.size() ||
              !decode_group_nearby_result(b.data(), answer.encoded_bytes + 1).decoded());
        return read.value;
    }
    GroupNearbyResult discoverable(GroupId g, GroupNearbyAction action) {
        GroupNearbyCommand c{Op::discoverable};
        c.group = g;
        c.action = action;
        return phone_command(c);
    }
    GroupNearbyResult search(bool on = true) {
        GroupNearbyCommand c{Op::search};
        c.action = on ? GroupNearbyAction::on : GroupNearbyAction::off;
        return phone_command(c);
    }
    GroupNearbyResult found(std::uint8_t index = 0) {
        GroupNearbyCommand c{Op::read_found};
        c.index = index;
        return phone_command(c);
    }
    GroupNearbyResult ask(const w::Token& token) {
        GroupNearbyCommand c{Op::ask};
        c.token = token;
        return phone_command(c);
    }
    GroupNearbyResult asked() { return phone_command({Op::ask_status}); }
    GroupNearbyResult request(std::uint8_t index = 0) {
        GroupNearbyCommand c{Op::read_request};
        c.index = index;
        return phone_command(c);
    }
    GroupNearbyResult approve_as(std::uint64_t request, std::string_view as = {}) {
        GroupNearbyCommand c{Op::approve};
        c.request = request;
        c.name.size = static_cast<std::uint8_t>(as.size());
        std::copy(as.begin(), as.end(), c.name.bytes.begin());
        return phone_command(c);
    }
    GroupNearbyResult deny(std::uint64_t request) {
        GroupNearbyCommand c{Op::deny};
        c.request = request;
        return phone_command(c);
    }
    GroupConfigurationResult group_command(const GroupConfigurationCommand& command) {
        return owner->execute(phone.state.context, command, phone.state.now_ms);
    }
    GroupId create(std::string_view label = "Hike group") {
        GroupConfigurationCommand c{GroupConfigurationOperation::create,
                                    static_cast<std::uint8_t>(r::LocationRule::required)};
        c.label.size = static_cast<std::uint8_t>(label.size());
        std::copy(label.begin(), label.end(), c.label.bytes.begin());
        const auto made = group_command(c);
        CHECK(made.status == GroupConfigurationStatus::ok);
        return made.scope.group_id;
    }
};
std::string str(const GroupNearbyName& name) { return {name.bytes.begin(), name.bytes.begin() + name.size}; }

// The air: every frame one board sends reaches all the others.
struct Air {
    std::vector<Board*> boards;
    std::uint64_t now{1000};
    unsigned frames{0};
    void run(std::uint64_t ms) {
        for (const auto end = now + ms; now < end;) {
            now += 20;
            for (auto* b : boards) b->phone.state.now_ms = now;
            for (auto* b : boards) b->nearby->service(b->phone.state);
            for (auto* b : boards) {
                w::AnswerBuffer frame{};
                std::size_t size = 0;
                if (!b->nearby->next_frame(now, frame, size)) continue;
                CHECK(size != 0 && b->nearby->launch_allowed());
                ++frames;
                for (auto* other : boards) if (other != b) (void)other->nearby->on_frame(frame.data(), size, now);
            }
        }
    }
};

struct JoinPort final : qr::Authority {
    Board& board;
    qr::Side side;
    std::optional<qr::Retained> durable;
    JoinPort(Board& b, qr::Side s) : board(b), side(s) {}
    std::uint64_t now() const override { return board.phone.state.now_ms; }
    qr::LocalInvites issued_invites() const override { return board.owner->issued_invites(); }
    bool fresh_unclaimed(const qr::Nonce& id) const override { return !durable || durable->state.invite_id != id; }
    bool current(const qr::Descriptor&, const r::PublicKey&, std::uint32_t epoch) const override { return epoch == 7; }
    bool approve(qr::Review, qr::Side s, const qr::Descriptor&, const r::PublicKey&, const r::Digest&) const override {
        return s == side;
    }
    bool verified_handshake(const r::Digest&, const r::Digest&, const r::Digest&, r::Digest&) const override {
        return false;
    }
    bool persist(const qr::Retained& value, std::uint64_t) override { durable = value; return true; }
    bool readback(const qr::Retained& value) const override {
        return durable && durable->decision.transaction == value.decision.transaction &&
               durable->decision.kind == value.decision.kind;
    }
    bool successor_readback(const std::uint8_t*, std::size_t) const override { return true; }
    std::size_t local_name(qr::MemberName& out) const override {
        out = {};
        std::copy(board.name.begin(), board.name.end(), out.begin());
        return board.name.size();
    }
};

// The group join both boards run after an approval, then roster N+1 exactly as
// BoardGroupJoinRuntime::add_member makes it.
r::Roster finish_join(Air& air, Board& a, Board& j) {
    const auto* pending = j.owner->pending_join(air.now);
    CHECK(pending && pending->descriptor.route == qr::Route::approved);
    JoinPort ap{a, qr::Side::admin}, jp{j, qr::Side::joiner};
    GroupQrJoinConversation admin{qr::Side::admin, crypto, a.id, ap, a.id, a.random, boot(3)};
    GroupQrJoinConversation joiner{qr::Side::joiner, crypto, j.id, jp, j.id, j.random, boot(4)};
    const auto at = pending->deadline_ms - qr::kRequestMs;
    CHECK(joiner.open(pending->wire, {at, at}, 7, qr::expected_route(pending->descriptor.route)));
    using Phase = GroupQrJoinConversation::Phase;
    for (unsigned i = 0; i < 1200 && !(admin.phase() == Phase::committed && joiner.phase() == Phase::committed); ++i) {
        for (auto* from : {&joiner, &admin}) {
            from->service();
            qr::RadioFrame f{};
            if (!from->next(f)) continue;
            from->sent(true);
            CHECK((from == &joiner ? admin : joiner).receive(f.bytes.data(), f.size));
        }
        j.platform.any_join = joiner.phase() != Phase::idle;
        a.platform.any_join = admin.phase() != Phase::idle;
        a.platform.admin_join = a.platform.any_join ? pending->descriptor.group : 0;
        air.run(100);
    }
    CHECK(admin.phase() == Phase::committed && joiner.phase() == Phase::committed);
    CHECK(admin.peer_name() == j.name);

    qr::Descriptor d{};
    r::Roster current{}, next{}, stored{};
    std::array<char, r::kMaximumAliasBytes> alias{};
    std::size_t alias_size = 0, size = 0;
    std::array<std::uint8_t, r::kMaximumRosterBytes> out{};
    CHECK(qr::verify_descriptor(admin.invite(), crypto, d, admin.route()) && a.owner->qr_join_roster(d, current));
    CHECK(a.owner->join_member_alias(d, current, admin.peer_name(), alias, alias_size));
    const std::string_view name{alias.data(), alias_size};
    CHECK(admin.successor(current, name, next));
    CHECK(a.owner->add_qr_join_member(d, admin.peer(), name, out.data(), out.size(), size) ==
          GroupConfigurationStatus::ok);
    CHECK(admin.membership(current, name, out.data(), size));
    CHECK(a.owner->revoke_qr_join_invite(d));
    j.owner->join_ended(d.invite_id);
    a.platform.any_join = j.platform.any_join = false;
    a.platform.admin_join = 0;
    CHECK(!j.owner->pending_join_now());
    CHECK(r::decode(out.data(), size, stored) == r::FormatError::none);
    return stored;
}
std::string member(const r::Roster& roster, const r::PublicKey& key) {
    for (std::size_t i = 0; i < roster.member_count; ++i)
        if (roster.members[i].key == key)
            return {roster.members[i].alias.begin(), roster.members[i].alias.begin() + roster.members[i].alias_bytes};
    return "?";
}

// Search, ask and wait until the admin's phone shows the request.
GroupNearbyResult ask_first_group(Air& air, Board& a, Board& j) {
    // A group answers at most one new search every 15 seconds.
    for (unsigned i = 0; i < 3 && !j.found().present; ++i) {
        CHECK(j.search().searching);
        for (unsigned s = 0; s < 10 && !j.found().present; ++s) air.run(1000);
    }
    const auto group = j.found();
    CHECK(group.present && j.ask(group.token).status == NearbyStatus::ok);
    CHECK(j.asked().ask == Ask::asking && j.asked().seconds_left > 0);
    air.run(5000);
    CHECK(j.asked().ask == Ask::code_ready);
    for (std::uint8_t i = 0; i < 3; ++i) {
        const auto card = a.request(i);
        if (card.present && card.code == j.asked().code) return card;
    }
    CHECK(!"no card with the joiner's code");
    return {};
}

void approved_name_is_the_name_that_joins() {
    scenario = "the approved name is the name that joins";
    Board a{21, "Admin"}, j{81, "Eve"};
    Air air{{&a, &j}};
    const auto group = a.create();
    CHECK(a.discoverable(group, GroupNearbyAction::on).shown == Shown::yes);
    auto card = ask_first_group(air, a, j);
    CHECK(card.group == group && str(card.name) == "Eve" && !card.already_member && !card.removed_before);
    CHECK(card.count == 1 && card.seconds_left > 280 && card.seconds_left <= 300);
    // The admin lets this device in as Dad; its board still says Eve.
    CHECK(a.approve_as(card.request, "Dad").group == group);
    CHECK(!a.request().present && a.approve_as(card.request, "Dad").status == NearbyStatus::missing);
    air.run(5000);
    const auto joining = j.asked();
    CHECK(joining.ask == Ask::joining && joining.group == group && joining.admin == a.id.key);
    CHECK(j.ask(joining.token).status == NearbyStatus::busy);
    const auto roster = finish_join(air, a, j);
    CHECK(roster.member_count == 2 && member(roster, j.id.key) == "Dad");

    // The joiner's board lost the group and asks again: the card says who it
    // is in the group, and it can only come back under that name.
    j.rosters.records.clear();
    j.catalog.records.clear();
    j.start();
    card = ask_first_group(air, a, j);
    CHECK(card.already_member && str(card.name) == "Dad");
    CHECK(a.approve_as(card.request, "Eve").status == NearbyStatus::invalid_name && a.request().present);
    CHECK(a.approve_as(card.request).status == NearbyStatus::ok);
    air.run(5000);
    const auto back = finish_join(air, a, j);
    CHECK(back.member_count == 2 && back.version == roster.version + 1 && member(back, j.id.key) == "Dad");
    ++groups_passed;
}

void names_on_approval() {
    scenario = "names on approval";
    Board a{22, "Admin"}, j{82, "Eve"}, k{83, "Eve"};
    Air air{{&a, &j, &k}};
    const auto group = a.create();
    CHECK(a.discoverable(group, GroupNearbyAction::on).status == NearbyStatus::ok);
    auto card = ask_first_group(air, a, j);
    for (const auto* bad : {" Eve", "Eve ", "a\x01", "\xff"})
        CHECK(a.approve_as(card.request, bad).status == NearbyStatus::invalid_name);
    CHECK(a.approve_as(card.request).status == NearbyStatus::ok);  // the name shown
    air.run(5000);
    // Its board's name changed while it waited: the approved one stands.
    j.name = "Dad";
    CHECK(member(finish_join(air, a, j), j.id.key) == "Eve");
    // Another device that also calls itself Eve needs another name.
    card = ask_first_group(air, a, k);
    CHECK(str(card.name) == "Eve" && !card.already_member);
    CHECK(a.approve_as(card.request).status == NearbyStatus::invalid_name);
    CHECK(a.approve_as(card.request, "Eve 2").status == NearbyStatus::ok);
    air.run(5000);
    const auto roster = finish_join(air, a, k);
    CHECK(roster.member_count == 3 && member(roster, k.id.key) == "Eve 2" && member(roster, j.id.key) == "Eve");
    ++groups_passed;
}

void a_join_settled_later() {
    scenario = "a join settled later keeps the approved name";
    // The committed join is settled from its kept receipt, which has no name.
    for (const bool restarted : {false, true}) {
        Board a{23, "Admin"}, j{84, "Eve"};
        Air air{{&a, &j}};
        const auto group = a.create();
        CHECK(a.discoverable(group, GroupNearbyAction::on).status == NearbyStatus::ok);
        const auto card = ask_first_group(air, a, j);
        CHECK(a.approve_as(card.request, "Dad").status == NearbyStatus::ok);
        qr::Descriptor d{};
        const auto invites = a.owner->issued_invites();
        const auto live = std::find_if(invites.begin(), invites.end(), [](const auto& i) { return i.issued != nullptr; });
        CHECK(live != invites.end() && live->joiner != nullptr);
        CHECK(qr::verify_descriptor(*live->issued, crypto, d, qr::Route::approved));
        if (restarted) a.start();
        std::array<std::uint8_t, r::kMaximumRosterBytes> out{};
        std::size_t size = 0;
        CHECK(a.owner->add_qr_join_member(d, j.id.key, {}, out.data(), out.size(), size) == GroupConfigurationStatus::ok);
        r::Roster roster{};
        CHECK(r::decode(out.data(), size, roster) == r::FormatError::none);
        // The name is in RAM only: after a restart the default stands.
        CHECK(member(roster, j.id.key) == (restarted ? "Member 2" : "Dad"));
    }
    ++groups_passed;
}

void end_group(Board& a, GroupId group) {
    for (std::uint8_t index = 0; index < kConfigurationGroupSlots; ++index) {
        GroupConfigurationCommand c{GroupConfigurationOperation::read_roster};
        c.read.slot = index;
        const auto found = a.group_command(c);
        if (found.status != GroupConfigurationStatus::ok || found.scope.group_id != group) continue;
        GroupConfigurationCommand end{GroupConfigurationOperation::end_group};
        end.scope = found.scope;
        CHECK(a.group_command(end).status == GroupConfigurationStatus::ok);
        return;
    }
    CHECK(false);
}

// D-400: a device the admin removed asks again; one that left does not count.
bool marked(Air& all, Board& a, Board& j) {
    a.start();
    j.start();
    Air air{{&a, &j}, all.now};
    air.run(100);
    const auto card = ask_first_group(air, a, j);
    CHECK(card.present && !card.already_member);
    all.now = air.now;
    return card.removed_before;
}
void removed_devices() {
    scenario = "a device the admin removed is marked, one that left is not";
    Board a{35, "Admin"}, j{101, "Eve"}, k{102, "Kim"};
    Air air{{&a, &j, &k}};
    const auto group = a.create();
    CHECK(a.discoverable(group, GroupNearbyAction::on).status == NearbyStatus::ok);
    for (auto* who : {&j, &k}) {
        const auto card = ask_first_group(air, a, *who);
        CHECK(!card.removed_before && a.approve_as(card.request).status == NearbyStatus::ok);
        air.run(5000);
        CHECK(!member(finish_join(air, a, *who), who->id.key).empty());
        air.run(20000);
    }
    a.take_leave(group, k.id.key);
    // Storage has no room: it still counts, and is written once there is some.
    a.removed_save_fails = true;
    a.remove_as_admin(group, j.id.key);
    air.run(100);
    CHECK(a.removed.empty());
    a.removed_save_fails = false;
    air.run(50000);
    CHECK(a.removed.empty());
    air.run(11000);
    CHECK(a.removed.size() == 1 && a.removed_saves == 1 && a.removed[0].size() == 52);
    // Both devices lost the group. Only what is in flash remains.
    for (auto* who : {&j, &k}) {
        who->rosters = MemoryStore{};
        who->catalog = MemoryStore{};
        who->joins = MemoryStore{};
    }
    CHECK(marked(air, a, j) && !marked(air, a, k));
    // The list could not be read at first; a removal meanwhile counts too.
    const auto kept = a.removed;
    a.removed_load_fails = true;
    a.start();
    air.run(100);
    a.nearby->removed_by_admin(group, k.id.key);
    air.run(100);
    CHECK(a.removed == kept);
    a.removed_load_fails = false;
    air.run(6000);
    CHECK(a.removed[0].size() == 84 && marked(air, a, k) && marked(air, a, j));
    // Any changed byte of the record: no list, and nothing else is wrong.
    const auto two = a.removed;
    for (std::size_t i = 0; i < two.at(0).size(); i += 7) {
        a.removed = two;
        a.removed[0][i] ^= 1;
        CHECK(!marked(air, a, j));
    }
    a.removed = two;
    a.removed[0].resize(80);
    CHECK(!marked(air, a, j));
    // The last eight; one removed again is the newest.
    a.removed = two;
    a.start();
    air.run(100);
    const auto stranger = [](std::uint8_t n) { IdentityKey key{}; key.fill(n); return key; };
    for (std::uint8_t n = 1; n <= 6; ++n) a.nearby->removed_by_admin(group, stranger(n));
    a.nearby->removed_by_admin(group, j.id.key);
    air.run(100);
    CHECK(a.removed[0].size() == kRemovedRecordMaxBytes);
    a.nearby->removed_by_admin(group, stranger(7));
    air.run(100);
    CHECK(a.removed[0].size() == kRemovedRecordMaxBytes && !marked(air, a, k) && marked(air, a, j));
    // Another group is not concerned, and keeps its own list.
    a.start();
    air.run(100);
    const auto other = a.create("Ride");
    a.nearby->removed_by_admin(other, k.id.key);
    air.run(100);
    CHECK(a.removed.size() == 2 && !marked(air, a, k));
    // Discoverable off keeps the list. The group's end erases it.
    CHECK(a.discoverable(group, GroupNearbyAction::off).status == NearbyStatus::ok);
    air.run(100);
    CHECK(a.removed.size() == 2);
    a.platform.ready = false;
    a.nearby->groups_changed();
    air.run(100);
    CHECK(a.removed.size() == 2);
    a.platform.ready = true;
    end_group(a, group);
    a.nearby->groups_changed();
    air.run(6000);
    CHECK(a.removed.size() == 1 && a.removed.count(0) == 0);
    a.start();
    air.run(100);
    CHECK(a.removed.size() == 1);
    // Ended while the feature was not in the build: noticed at the next start.
    end_group(a, other);
    a.start();
    air.run(100);
    CHECK(a.removed.empty());
    ++groups_passed;
}

// Two approvals before the first join is settled: each keeps its own name.
void two_joins_settled_later() {
    scenario = "each approval keeps its own name";
    Board a{33, "Admin"}, j{97, "Eve"}, k{98, "Kim"};
    Air air{{&a, &j, &k}};
    const auto group = a.create();
    CHECK(a.discoverable(group, GroupNearbyAction::on).status == NearbyStatus::ok);
    const auto approved = [&](Board& who, std::string_view as) {
        CHECK(a.approve_as(ask_first_group(air, a, who).request, as).status == NearbyStatus::ok);
        qr::Descriptor d{};
        for (const auto& i : a.owner->issued_invites())
            if (i.issued != nullptr) CHECK(qr::verify_descriptor(*i.issued, crypto, d, qr::Route::approved));
        // The join starts and ends; its roster N+1 is not stored yet.
        a.platform.admin_join = group;
        air.run(100);
        a.platform.admin_join = 0;
        CHECK(a.owner->revoke_qr_join_invite(d));
        return d;
    };
    const auto first = approved(j, "Dad");
    (void)approved(k, "Mom");
    std::array<std::uint8_t, r::kMaximumRosterBytes> out{};
    std::size_t size = 0;
    r::Roster roster{};
    CHECK(a.owner->add_qr_join_member(first, j.id.key, {}, out.data(), out.size(), size) == GroupConfigurationStatus::ok);
    CHECK(r::decode(out.data(), size, roster) == r::FormatError::none && member(roster, j.id.key) == "Dad");
    ++groups_passed;
}

// A pairing holds this board's identity for a moment.
void not_readable_for_a_moment() {
    scenario = "a waiting request survives a moment of unreadable identity";
    Board a{34, "Admin"}, j{99, "Eve"}, k{100, "Kim"};
    Air air{{&a, &j, &k}};
    const auto group = a.create();
    CHECK(a.discoverable(group, GroupNearbyAction::on).status == NearbyStatus::ok);
    const auto card = ask_first_group(air, a, j);
    air.run(20000);  // the group may answer a new search again
    a.platform.ready = false;
    a.nearby->groups_changed();
    air.run(100);
    CHECK(a.request().present && a.request().code == j.asked().code);
    CHECK(a.discoverable(group, GroupNearbyAction::read).shown == Shown::no);
    CHECK(k.search().searching);
    air.run(3000);
    CHECK(k.found().count == 0);
    CHECK(a.approve_as(card.request).status == NearbyStatus::unavailable && a.request().present);
    a.platform.ready = true;
    air.run(6000);
    CHECK(a.discoverable(group, GroupNearbyAction::read).shown == Shown::yes);
    CHECK(a.approve_as(card.request).status == NearbyStatus::ok);
    // An approval on its way survives it too.
    a.platform.ready = false;
    a.nearby->groups_changed();
    air.run(5000);
    CHECK(j.asked().ask == Ask::joining);
    a.platform.ready = true;
    CHECK(member(finish_join(air, a, j), j.id.key) == "Eve");
    ++groups_passed;
}

void one_join_at_a_time() {
    scenario = "one approved join at a time";
    Board a{24, "Admin"}, j{85, "Eve"}, k{86, "Kim"};
    Air air{{&a, &j, &k}};
    const auto group = a.create();
    CHECK(a.discoverable(group, GroupNearbyAction::on).status == NearbyStatus::ok);
    // An unused QR invite of the group makes way for the approval.
    GroupConfigurationCommand invite{GroupConfigurationOperation::invite};
    {
        const auto listed = a.group_command({GroupConfigurationOperation::read_roster});
        CHECK(listed.status == GroupConfigurationStatus::ok);
        invite.scope = listed.scope;
        invite.label.size = 4;
        std::copy_n("Hike", 4, invite.label.bytes.begin());
    }
    CHECK(a.group_command(invite).status == GroupConfigurationStatus::ok);
    const auto first = ask_first_group(air, a, j);
    const auto second = ask_first_group(air, a, k);
    CHECK(a.request().count == 2 && first.request != second.request);
    a.platform.any_join = true;  // a join of any group runs
    CHECK(a.approve_as(first.request).status == NearbyStatus::busy && a.request().count == 2);
    a.platform.any_join = false;
    CHECK(a.approve_as(first.request).status == NearbyStatus::ok);
    std::size_t live = 0;
    qr::DescriptorBytes wire{};
    qr::Nonce invite_id{};
    for (const auto& i : a.owner->issued_invites()) {
        if (i.issued == nullptr) continue;
        ++live;
        CHECK(i.joiner != nullptr);
        wire = *i.issued;
        qr::Descriptor d{};
        CHECK(qr::verify_descriptor(wire, crypto, d, qr::Route::approved));
        invite_id = d.invite_id;
    }
    CHECK(live == 1);
    CHECK(a.approve_as(second.request).status == NearbyStatus::busy && a.request().present);
    // While that device is on its way, no QR code for the group, and its
    // invite is never read out to the phone or taken as a code.
    CHECK(a.group_command(invite).status == GroupConfigurationStatus::refused);
    GroupConfigurationCommand read{GroupConfigurationOperation::read_invite};
    read.invite.invite_id = invite_id;
    CHECK(a.group_command(read).status == GroupConfigurationStatus::stale);
    GroupConfigurationResult pasted{};
    for (std::size_t offset = 0; offset < wire.size;) {
        GroupConfigurationCommand part{GroupConfigurationOperation::join};
        part.invite.offset = static_cast<std::uint16_t>(offset);
        part.invite.total_bytes = static_cast<std::uint16_t>(wire.size);
        part.invite.size = static_cast<std::uint8_t>(std::min(part.invite.bytes.size(), wire.size - offset));
        std::copy_n(wire.bytes.begin() + offset, part.invite.size, part.invite.bytes.begin());
        offset += part.invite.size;
        pasted = k.group_command(part);
    }
    CHECK(pasted.status == GroupConfigurationStatus::refused && !k.owner->pending_join_now());

    // Discoverable off takes the approval back, unless its join has started.
    CHECK(!a.discoverable(group, GroupNearbyAction::off).on);
    for (const auto& i : a.owner->issued_invites()) CHECK(i.issued == nullptr);
    CHECK(!a.request().present);
    ++groups_passed;
}

void full_and_no_place() {
    scenario = "full group and no place";
    Board a{25, "Admin"}, j{87, "Eve"};
    Air air{{&a, &j}};
    const auto group = a.create();
    CHECK(a.discoverable(group, GroupNearbyAction::on).shown == Shown::yes);
    // Four groups already on the joiner's board.
    std::vector<GroupId> own;
    for (const auto* label : {"One", "Two", "Three", "Four"}) own.push_back(j.create(label));
    CHECK(j.search().searching);
    air.run(3000);
    CHECK(j.ask(j.found().token).status == NearbyStatus::full);
    // The group fills up while the device waits.
    Board k{88, "Kim"};
    air.boards = {&a, &k};
    const auto card = ask_first_group(air, a, k);
    p::GroupPairIndex index(a.catalog, a.id.key);
    CHECK(index.reopen() == p::GroupPairIndexError::none);
    r::DurableGroupRoster roster(a.rosters, index, crypto, a.id.key, group, a.id.key);
    CHECK(roster.reopen() == r::DurableRosterError::none);
    std::array<std::uint8_t, r::kMaximumRosterBytes> bytes{};
    r::DurableRosterSnapshot snapshot{};
    CHECK(roster.snapshot(snapshot, bytes.data(), bytes.size()) == r::DurableRosterError::none);
    r::Roster now{};
    CHECK(r::decode(bytes.data(), snapshot.bytes, now) == r::FormatError::none);
    while (now.member_count < r::kMaximumMembers) {
        const Identity extra{static_cast<std::uint8_t>(100 + now.member_count)};
        r::Roster next{};
        CHECK(r::add_member(now, crypto, extra.key, "Extra " + std::to_string(now.member_count), next) &&
              r::sign(next, a.id));
        const auto size = r::encode(next, bytes.data(), bytes.size());
        CHECK(size != 0 && roster.offer(bytes.data(), size).outcome == r::Outcome::accepted);
        now = next;
    }
    CHECK(a.approve_as(card.request).status == NearbyStatus::full);
    a.nearby->groups_changed();
    air.run(100);
    const auto shown = a.discoverable(group, GroupNearbyAction::read);
    CHECK(shown.on && shown.shown == Shown::group_full && !a.request().present);
    CHECK(k.search().searching);
    air.run(12000);
    CHECK(k.found().count == 0 && !k.found().searching);
    ++groups_passed;
}

void discoverable_is_kept() {
    scenario = "discoverable is kept";
    Board a{26, "Admin"}, j{89, "Eve"};
    Air air{{&a, &j}};
    const auto unnamed = a.create("");
    CHECK(a.discoverable(77, GroupNearbyAction::on).status == NearbyStatus::missing && !a.record);
    CHECK(!a.discoverable(77, GroupNearbyAction::read).on);
    CHECK(a.discoverable(unnamed, GroupNearbyAction::on).status == NearbyStatus::invalid_name && !a.record);
    const auto group = a.create();
    CHECK(!a.discoverable(group, GroupNearbyAction::read).on);
    a.save_fails = true;
    CHECK(a.discoverable(group, GroupNearbyAction::on).status == NearbyStatus::uncertain);
    CHECK(!a.discoverable(group, GroupNearbyAction::read).on);
    a.save_fails = false;
    CHECK(a.discoverable(group, GroupNearbyAction::on).shown == Shown::yes && a.saves == 1);
    CHECK(a.discoverable(group, GroupNearbyAction::on).shown == Shown::yes && a.saves == 1);  // not written again
    a.start();
    air.run(100);
    CHECK(a.discoverable(group, GroupNearbyAction::read).shown == Shown::yes);
    // Not readable at the start: read again later, never taken as none.
    a.load_fails = true;
    a.start();
    CHECK(a.discoverable(group, GroupNearbyAction::read).status == NearbyStatus::uncertain);
    a.load_fails = false;
    air.run(6000);
    CHECK(a.discoverable(group, GroupNearbyAction::read).shown == Shown::yes);
    // Identity or records not readable for a while: silent, but not forgotten.
    a.platform.ready = false;
    a.nearby->groups_changed();
    air.run(100);
    CHECK(a.discoverable(group, GroupNearbyAction::read).shown == Shown::no);
    CHECK(j.search().searching);
    air.run(3000);
    CHECK(j.found().count == 0);
    a.platform.ready = true;
    air.run(6000);
    CHECK(a.discoverable(group, GroupNearbyAction::read).shown == Shown::yes);
    // Any other record reads as none.
    for (std::size_t i = 0; i < kDiscoverableRecordBytes; ++i) {
        auto kept = *a.record;
        (*a.record)[i] ^= 0x10;
        a.start();
        CHECK(!a.discoverable(group, GroupNearbyAction::read).on);
        *a.record = kept;
    }
    a.start();
    // Off is off at once, also when it cannot be kept.
    a.save_fails = true;
    CHECK(a.discoverable(group, GroupNearbyAction::off).status == NearbyStatus::uncertain);
    CHECK(!a.discoverable(group, GroupNearbyAction::read).on);
    // Off again must not say it is done while flash still says On.
    CHECK(a.discoverable(group, GroupNearbyAction::off).status == NearbyStatus::uncertain);
    a.save_fails = false;
    const auto saves = a.saves;
    CHECK(a.discoverable(group, GroupNearbyAction::off).status == NearbyStatus::ok && a.saves == saves + 1);
    CHECK(a.discoverable(group, GroupNearbyAction::off).status == NearbyStatus::ok && a.saves == saves + 1);
    a.start();
    air.run(100);
    CHECK(!a.discoverable(group, GroupNearbyAction::read).on);
    CHECK(a.discoverable(group, GroupNearbyAction::on).on);
    // Stop Trust ends it, in the record too.
    auto listed = a.group_command({GroupConfigurationOperation::read_roster});
    if (listed.scope.group_id != group) {
        GroupConfigurationCommand other{GroupConfigurationOperation::read_roster};
        other.read.slot = 1;
        listed = a.group_command(other);
    }
    CHECK(listed.scope.group_id == group);
    CHECK(a.group_command({GroupConfigurationOperation::stop_trust, 0, listed.scope}).status ==
          GroupConfigurationStatus::ok);
    a.nearby->groups_changed();
    air.run(100);
    CHECK(!a.discoverable(group, GroupNearbyAction::read).on);
    a.start();
    CHECK(!a.discoverable(group, GroupNearbyAction::read).on);
    CHECK(std::all_of(a.record->begin() + 8, a.record->begin() + 40, [](std::uint8_t b) { return b == 0; }));
    ++groups_passed;
}

void deny_and_cancel() {
    scenario = "deny, cancel and expiry";
    Board a{27, "Admin"}, j{90, "Eve"};
    Air air{{&a, &j}};
    const auto group = a.create();
    CHECK(a.discoverable(group, GroupNearbyAction::on).status == NearbyStatus::ok);
    CHECK(j.asked().ask == Ask::none);
    CHECK(j.ask({1}).status == NearbyStatus::stale);
    const auto card = ask_first_group(air, a, j);
    CHECK(a.deny(card.request ^ 1).status == NearbyStatus::missing);
    CHECK(a.deny(card.request).group == group && !a.request().present);
    air.run(5000);
    CHECK(j.asked().ask == Ask::not_approved);
    j.name.clear();  // a board without a name cannot ask
    air.run(16000);
    CHECK(j.search().searching);
    air.run(5000);
    CHECK(j.found().present && j.ask(j.found().token).status == NearbyStatus::invalid_name);
    j.name = "Eve";
    air.run(16000);
    (void)ask_first_group(air, a, j);
    CHECK(j.phone_command({Op::cancel_ask}).status == NearbyStatus::ok && j.asked().ask == Ask::none);
    air.run(300000);
    CHECK(!a.request().present);
    ++groups_passed;
}

void phone_gone() {
    scenario = "the phone goes away";
    Board a{28, "Admin"}, j{91, "Eve"};
    Air air{{&a, &j}};
    const auto group = a.create();
    CHECK(a.discoverable(group, GroupNearbyAction::on).status == NearbyStatus::ok);
    auto card = ask_first_group(air, a, j);
    const auto context = j.phone.state.context;
    const auto drop = [&](Board& b) { b.phone.state.phase = DeviceNamePhase::disconnected; };
    const auto back = [&](Board& b) {
        b.phone.state.phase = DeviceNamePhase::connected;
        ++b.phone.state.context.transport_generation;
        ++b.phone.state.context.session_nonce;
    };
    // A short drop: the request goes on, and an approval in it still joins.
    drop(j);
    air.run(60000);
    CHECK(j.nearby->execute(context, {Op::ask_status}).status == NearbyStatus::unavailable);
    CHECK(a.request().present && a.approve_as(card.request).status == NearbyStatus::ok);
    air.run(5000);
    back(j);
    air.run(20);
    CHECK(j.asked().ask == Ask::joining && j.owner->pending_join_now());
    CHECK(member(finish_join(air, a, j), j.id.key) == "Eve");
    // A long one ends the request.
    Board k{92, "Kim"};
    air.boards = {&a, &k};
    card = ask_first_group(air, a, k);
    drop(k);
    air.run(125000);
    back(k);
    air.run(20);
    CHECK(k.asked().ask == Ask::none && k.found().count == 0);
    CHECK(a.approve_as(card.request).status == NearbyStatus::ok);
    air.run(5000);
    CHECK(!k.owner->pending_join_now());
    CHECK(!a.discoverable(group, GroupNearbyAction::off).on);
    air.run(180000);
    CHECK(a.discoverable(group, GroupNearbyAction::on).on);
    // Another owner of the board sees nothing of the last one's requests, but
    // the group stays discoverable: that belongs to the board.
    Board m{93, "Mia"};
    air.boards = {&a, &m};
    card = ask_first_group(air, a, m);
    ++m.phone.state.context.owner_generation;
    CHECK(m.nearby->execute(m.phone.state.context, {Op::ask_status}).status == NearbyStatus::unavailable);
    ++a.phone.state.context.owner_generation;
    air.run(100);
    CHECK(m.asked().ask == Ask::none && !a.request().present);
    CHECK(a.discoverable(group, GroupNearbyAction::read).shown == Shown::yes);
    ++groups_passed;
}

void stale_frames_do_not_go() {
    scenario = "a frame whose reason ended does not go";
    Board a{29, "Admin"}, j{94, "Eve"};
    const auto group = a.create();
    CHECK(a.discoverable(group, GroupNearbyAction::on).status == NearbyStatus::ok);
    CHECK(j.search().searching);
    w::AnswerBuffer frame{};
    std::size_t size = 0;
    CHECK(j.nearby->next_frame(1100, frame, size) && size != 0 && j.nearby->launch_allowed());
    CHECK(a.nearby->on_frame(frame.data(), size, 1100));
    CHECK(!j.search(false).searching && !j.nearby->launch_allowed());
    for (std::uint64_t at = 1100; !a.nearby->next_frame(at, frame, size); at += 20) CHECK(at < 5000);
    CHECK(a.nearby->launch_allowed());
    CHECK(!a.discoverable(group, GroupNearbyAction::off).on && !a.nearby->launch_allowed());
    CHECK(!a.nearby->next_frame(9000, frame, size));
    // While the radio is held, one copy of an answer waits, and not for long.
    CHECK(a.discoverable(group, GroupNearbyAction::on).on && j.search().searching);
    std::uint64_t at = 30000;
    a.phone.state.now_ms = j.phone.state.now_ms = at;
    j.nearby->service(j.phone.state);
    a.nearby->service(a.phone.state);
    CHECK(j.search().searching && j.nearby->next_frame(at, frame, size));
    CHECK(a.nearby->on_frame(frame.data(), size, at));
    CHECK(!a.nearby->next_frame(at + 7000, frame, size));
    // People nearby's own frames are not taken.
    w::Probe people{};
    people.ask = w::kAskPeople;
    people.id.fill(1);
    std::array<std::uint8_t, w::kMaxFrameBytes> b{};
    size = w::encode(people, b.data(), b.size());
    CHECK(size != 0 && !a.nearby->on_frame(b.data(), size, 9000));
    ++groups_passed;
}

// A gateway board: MeshTrail Server is the administrator and no phone is there.
namespace gw = opentrail::gateway;
struct Gateway final : gw::MemberLinks, gw::JoinWatch::Sink {
    Board& board;
    std::unique_ptr<gw::OwnerGroupPort> groups;
    std::unique_ptr<gw::OwnerJoinPort> joins;
    gw::CommandDesk desk;
    gw::JoinWatch watch;
    std::vector<std::string> events;
    unsigned next{0};
    explicit Gateway(Board& b) : board(b) { use(); }
    void use() {
        groups = std::make_unique<gw::OwnerGroupPort>(*board.owner, *board.owner, board.authority, *this, "Gate");
        joins = std::make_unique<gw::OwnerJoinPort>(*board.owner);
        joins->use(board.nearby.get());
        desk = {};
        desk.serve_joins(joins.get());
        watch = {};
    }
    bool local(gw::MemberKey& out) override { out = board.id.key; return true; }
    bool connected(std::uint64_t, const gw::MemberKey&) override { return false; }
    std::optional<std::uint32_t> heard_ago_s(std::uint64_t, const gw::MemberKey&) override { return std::nullopt; }
    std::optional<gw::Signal> signal(const gw::MemberKey&) override { return std::nullopt; }
    void removed_by_admin(std::uint64_t g, const gw::MemberKey& m) override { board.nearby->removed_by_admin(g, m); }
    void drop(std::string_view) override {}
    bool push(std::string_view, const char* json, std::size_t size) override {
        events.emplace_back(json, size);
        return true;
    }
    std::string run(const std::string& name, const std::string& fields = "", bool secure = true) {
        const auto json = R"({"type":"command","id":"c)" + std::to_string(++next) + R"(","command":")" + name + '"' + fields + '}';
        gw::Command c{};
        CHECK(gw::decode_command(json.data(), json.size(), c));
        c.secure = secure;
        std::array<char, gw::kResultBytes> out{};
        const std::string result{out.data(), desk.run(c, *groups, out.data(), out.size())};
        if (c.kind == gw::CommandKind::invite && ok(result))
            watch.invited(c.group, desk.last_invite(), board.phone.state.now_ms, *this);
        return result;
    }
    static bool ok(const std::string& result) { return result.find("\"ok\":true") != std::string::npos; }
    static bool failed(const std::string& result, const std::string& code) {
        return result.find("\"ok\":false,\"code\":\"" + code + '"') != std::string::npos;
    }
    std::string last() {
        CHECK(watch.look(*joins, *this, board.phone.state.now_ms));
        return events.empty() ? "" : events.back();
    }
};
std::string field(const std::string& json, const std::string& name) {
    const auto at = json.find('"' + name + "\":\"");
    if (at == std::string::npos) return "";
    const auto from = at + name.size() + 4;
    return json.substr(from, json.find('"', from) - from);
}

void the_server_is_the_administrator() {
    scenario = "the server is the administrator";
    Board a{30, "Gate"}, j{95, "Eve"};
    a.phone.state.phase = DeviceNamePhase::disconnected;
    a.phone.state.context = {};
    a.start();
    Air air{{&a, &j}};
    Gateway server{a};
    const auto id = field(server.run("group.create", R"(,"name":"Hike group","rule":"required")"), "group");
    const GroupId group = std::stoull(id);
    const auto at = R"(,"group":")" + id + '"', on = at + R"(,"on":"true")";
    CHECK(server.run("group.list").find(R"("discoverable":false)") != std::string::npos);
    // Only over a secure link, and nothing changes on any other.
    CHECK(Gateway::failed(server.run("group.discoverable", on, false), "unsupported") && a.saves == 0);
    CHECK(Gateway::ok(server.run("group.discoverable", on)) && a.saves == 1);
    CHECK(server.run("group.list").find(R"("discoverable":true)") != std::string::npos);
    CHECK(server.run("group.roster", at).find(R"("discoverable":true)") != std::string::npos);

    // The person asks; the server hears of it once, with the code they see.
    const auto ask = [&](Board& who) {
        for (unsigned i = 0; i < 3 && !who.found().present; ++i) {
            CHECK(who.search().searching);
            for (unsigned s = 0; s < 10 && !who.found().present; ++s) air.run(1000);
        }
        const auto before = server.events.size();
        CHECK(who.found().present && who.ask(who.found().token).status == NearbyStatus::ok);
        air.run(5000);
        CHECK(who.asked().ask == Ask::code_ready);
        const auto event = server.last();
        CHECK(server.events.size() == before + 1 && field(event, "event") == "join.requested");
        const auto code = who.asked().code;
        CHECK(field(event, "code") == std::string(code.begin(), code.end()) && field(event, "group") == id);
        CHECK(field(event, "name") == who.name);
        const auto list = server.run("join.list");
        CHECK(field(list, "request") == field(event, "request") && field(list, "code") == field(event, "code"));
        return R"(,"request":")" + field(event, "request") + '"';
    };
    const auto ended = [&](const std::string& request, const std::string& reason) {
        const auto event = server.last();
        return field(event, "event") == "join.ended" && field(event, "reason") == reason &&
               R"(,"request":")" + field(event, "request") + '"' == request;
    };

    auto request = ask(j);
    CHECK(Gateway::failed(server.run("join.list", "", false), "unsupported"));
    CHECK(Gateway::failed(server.run("join.approve", request, false), "unsupported"));
    CHECK(Gateway::failed(server.run("join.deny", request, false), "unsupported"));
    // The first phone that connects takes nothing away.
    a.phone.state.phase = DeviceNamePhase::connected;
    a.phone.state.context = {1, 2, 3, 4, 5, 6, 7};
    air.run(100);
    a.phone.state.phase = DeviceNamePhase::disconnected;
    air.run(130000);
    CHECK(server.run("join.list").find(R"("name":"Eve")") != std::string::npos);
    CHECK(server.run("group.list").find(R"("discoverable":true)") != std::string::npos);

    // Approve under another name. The unused QR code goes, and the server is told.
    CHECK(Gateway::ok(server.run("group.invite", at)));
    const auto before = server.events.size();
    (void)server.last();
    CHECK(server.events.size() == before);
    const auto listed = server.run("group.roster", at);
    const auto taken = field(listed.substr(listed.find("\"members\"")), "name");  // the administrator's own
    CHECK(!taken.empty() && Gateway::failed(server.run("join.approve", request + ",\"name\":\"" + taken + '"'), "invalid"));
    CHECK(Gateway::ok(server.run("join.approve", request + R"(,"name":"Dad")")));
    CHECK(field(server.last(), "event") == "invite.ended" && server.events.size() == before + 1);
    CHECK(Gateway::failed(server.run("join.approve", request), "not_found"));
    CHECK(Gateway::failed(server.run("join.deny", request), "not_found"));
    CHECK(server.run("join.list").find(R"("requests":[])") != std::string::npos);
    air.run(5000);
    (void)server.last();
    CHECK(server.events.size() == before + 1);  // on its way: not over
    const auto roster = finish_join(air, a, j);
    CHECK(member(roster, j.id.key) == "Dad" && ended(request, "joined"));

    // Denied, and not answered in time.
    Board k{96, "Kim"};
    air.boards = {&a, &k};
    request = ask(k);
    CHECK(Gateway::ok(server.run("join.deny", request)) && ended(request, "denied"));
    air.run(20000);
    CHECK(k.asked().ask == Ask::not_approved);
    Board l{97, "Lea"};
    air.boards = {&a, &l};
    request = ask(l);
    air.run(300000);
    CHECK(ended(request, "expired") && Gateway::failed(server.run("join.approve", request), "not_found"));
    // Approved, but the device never came; then one whose join broke off.
    air.run(600000);
    Board m{98, "Mia"};
    air.boards = {&a, &m};
    request = ask(m);
    air.boards = {&a};
    CHECK(Gateway::ok(server.run("join.approve", request)));
    air.run(181000);
    CHECK(ended(request, "expired"));
    Board n{99, "Noa"};
    air.boards = {&a, &n};
    request = ask(n);
    CHECK(Gateway::ok(server.run("join.approve", request)));
    const auto told = server.events.size();
    a.platform.admin_join = group;
    air.run(100);
    (void)server.last();
    CHECK(server.events.size() == told);
    a.platform.admin_join = 0;
    air.run(100);
    CHECK(ended(request, "failed"));
    // Switched off while someone waits.
    air.run(600000);
    Board o{100, "Ola"};
    air.boards = {&a, &o};
    request = ask(o);
    CHECK(Gateway::ok(server.run("group.discoverable", at + R"(,"on":"false")")) && ended(request, "failed"));
    CHECK(server.run("group.list").find(R"("discoverable":false)") != std::string::npos);
    CHECK(Gateway::ok(server.run("group.discoverable", on)));

    // A restart: the choice stays, the requests go, and a late Approve lets nobody in.
    air.run(20000);
    Board q{101, "Pia"};
    air.boards = {&a, &q};
    request = ask(q);
    a.start();
    server.use();
    air.run(100);
    CHECK(Gateway::failed(server.run("join.approve", request), "not_found"));
    CHECK(server.run("group.list").find(R"("discoverable":true)") != std::string::npos);

    // The server's way in is these four; a phone's own requests are not among them.
    GroupNearbyCommand search{Op::search};
    search.action = GroupNearbyAction::on;
    for (const auto op : {Op::search, Op::read_found, Op::ask, Op::ask_status, Op::cancel_ask}) {
        search.operation = op;
        CHECK(a.nearby->serve(search).status == NearbyStatus::refused);
    }
    // Before the board has its identity nothing is available, and nobody is told of an end.
    server.joins->use(nullptr);
    CHECK(Gateway::failed(server.run("join.list"), "unavailable") &&
          Gateway::failed(server.run("group.discoverable", on), "unavailable"));
    CHECK(server.run("group.list").find("discoverable") == std::string::npos);
    CHECK(server.joins->state(7) == gw::JoinState::open && server.joins->waiting(0) == 0);
    ++groups_passed;
}

void a_new_rule_replaces_requests() {
    scenario = "a new location rule replaces the requests";
    Board a{31, "Admin"}, j{102, "Eve"};
    Air air{{&a, &j}};
    const auto group = a.create();
    CHECK(a.discoverable(group, GroupNearbyAction::on).shown == Shown::yes);
    const auto card = ask_first_group(air, a, j);
    using State = GroupNearbyBoard::JoinState;
    CHECK(a.nearby->join_state(card.request) == State::open && a.nearby->waiting_request(0) == card.request);
    a.other_rule = true;
    a.nearby->groups_changed();
    air.run(100);
    CHECK(a.nearby->join_state(card.request) == State::replaced && a.nearby->waiting_request(0) == 0);
    CHECK(a.nearby->join_state(card.request + 1) == State::failed);
    ++groups_passed;
}

void odd_commands() {
    scenario = "odd commands";
    std::array<std::uint8_t, kConfigurationPayloadBytes> b{};
    GroupNearbyCommand none{Op::discoverable};
    CHECK(!encode_group_nearby_command(none, b.data(), b.size()).encoded());  // no group
    CHECK(!encode_group_nearby_command({Op::ask}, b.data(), b.size()).encoded());
    CHECK(!encode_group_nearby_command({Op::deny}, b.data(), b.size()).encoded());
    CHECK(!encode_group_nearby_command({Op::ask_status}, b.data(), 7).encoded());
    CHECK(!encode_group_nearby_command({Op::ask_status}, nullptr, 8).encoded());
    CHECK(encode_group_nearby_command({Op::ask_status}, b.data(), b.size()).encoded_bytes == 8);
    for (std::size_t i = 0; i < 8; ++i) {
        auto odd = b;
        odd[i] ^= 0x40;
        CHECK(!decode_group_nearby_command(odd.data(), 8).decoded());
    }
    const std::array<std::uint8_t, 9> search{'O', 'T', 'G', 'C', 1, 21, 0, 0, 2};
    CHECK(!decode_group_nearby_command(search.data(), search.size()).decoded());
    std::array<std::uint8_t, 17> long_name{'O', 'T', 'G', 'C', 1, 27, 0, 0, 1};
    long_name[16] = 33;
    CHECK(!decode_group_nearby_command(long_name.data(), long_name.size()).decoded());
    // Operations next to these belong to the other group commands.
    for (const std::uint8_t op : {19, 29}) {
        const std::array<std::uint8_t, 8> other{'O', 'T', 'G', 'C', 1, op, 0, 0};
        CHECK(!is_group_nearby_payload(other.data(), other.size()));
    }
    // A code only with a running request; a joined group only with its admin.
    GroupNearbyResult r{Op::ask_status, NearbyStatus::ok};
    CHECK(encode_group_nearby_result(r, b.data(), b.size()).encoded());
    r.code = {'K', '7', '4', '2'};
    CHECK(!encode_group_nearby_result(r, b.data(), b.size()).encoded());
    r.ask = Ask::code_ready;
    CHECK(encode_group_nearby_result(r, b.data(), b.size()).encoded());
    r.code[1] = ' ';
    CHECK(!encode_group_nearby_result(r, b.data(), b.size()).encoded());
    r.code = {};
    r.ask = Ask::joining;
    CHECK(!encode_group_nearby_result(r, b.data(), b.size()).encoded());
    ++groups_passed;
}
}  // namespace

int main() {
    approved_name_is_the_name_that_joins();
    names_on_approval();
    a_join_settled_later();
    two_joins_settled_later();
    removed_devices();
    not_readable_for_a_moment();
    one_join_at_a_time();
    full_and_no_place();
    discoverable_is_kept();
    deny_and_cancel();
    phone_gone();
    stale_frames_do_not_go();
    the_server_is_the_administrator();
    a_new_rule_replaces_requests();
    odd_commands();
    std::cout << "PASS " << groups_passed << " groups nearby board scenario groups\n";
}
