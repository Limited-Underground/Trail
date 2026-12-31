#include "opentrail/companion_group_owner.hpp"
#include "opentrail/group_qr_member_recovery.hpp"
#include "opentrail/group_message_numbers.hpp"
#include "opentrail/remembered_roster_crypto.hpp"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace opentrail::companion;
namespace roster = opentrail::identity::roster;
using opentrail::persistence::PersistentKvBackend;
using KvError = opentrail::persistence::PersistentKvBackendError;
using Operation = GroupConfigurationOperation;
using Status = GroupConfigurationStatus;
using ReadState = GroupConfigurationRosterState;
using Bytes = std::vector<std::uint8_t>;

void check(bool value, const char* expression, int line) {
    if (value) return;
    std::cerr << "FAIL " << line << ": " << expression << '\n';
    std::exit(EXIT_FAILURE);
}

#define CHECK(expression) check(static_cast<bool>(expression), #expression, __LINE__)

class MemoryStore final : public PersistentKvBackend {
public:
    enum class Cut { none, before_commit, after_commit };

    explicit MemoryStore(const char* name) : name_(name) {}

    KvError read_blob(const char* partition, const char* name, const char* key,
        std::uint8_t* bytes, std::size_t capacity, std::size_t& size) override {
        CHECK(std::string(partition) == "ot_state" && name_ == name);
        const auto stored = records.find(key);
        if (stored == records.end()) return KvError::not_found;
        size = stored->second.size();
        if (size > capacity) return KvError::invalid_argument;
        std::copy(stored->second.begin(), stored->second.end(), bytes);
        return KvError::none;
    }

    KvError write_blob(const char* partition, const char* name, const char* key,
        const std::uint8_t* bytes, std::size_t size) override {
        CHECK(std::string(partition) == "ot_state" && name_ == name && pending_.empty());
        key_ = key;
        pending_.assign(bytes, bytes + size);
        return KvError::none;
    }

    // I-199: only Forget erases, and only a roster record.
    KvError erase_key(const char* partition, const char* name, const char* key) override {
        CHECK(std::string(partition) == "ot_state" && name_ == name && name_ == "ot_group_rost" &&
              pending_.empty() && !erasing_);
        key_ = key;
        erasing_ = true;
        ++erases;
        return KvError::none;
    }

    KvError commit(const char* partition, const char* name) override {
        CHECK(std::string(partition) == "ot_state" && name_ == name && (!pending_.empty() || erasing_));
        ++commit_attempts;
        const auto fault = commit_attempts == cut_at ? cut : Cut::none;
        if (fault == Cut::before_commit) {
            erasing_ = false;
            return KvError::io_failure;
        }
        if (erasing_) records.erase(key_);
        else records[key_] = std::move(pending_);
        erasing_ = false;
        pending_.clear();
        if (on_commit) on_commit();
        return fault == Cut::after_commit ? KvError::io_failure : KvError::none;
    }

    void reboot() {
        pending_.clear();
        erasing_ = false;
        cut = Cut::none;
        on_commit = {};
    }

    std::map<std::string, Bytes> records;
    std::size_t commit_attempts{};
    std::size_t cut_at{1};
    Cut cut{Cut::none};
    std::function<void()> on_commit;
    unsigned erases{};

private:
    const std::string name_;
    std::string key_;
    Bytes pending_;
    bool erasing_{false};
};

// Deterministic stand-in. The real roster parser and signature/digest contract
// are exercised here; Ed25519 is covered by the focused signer suite.
roster::Signature test_signature(const roster::PublicKey& key,
    const std::uint8_t* bytes, std::size_t size) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const auto byte : key) hash = (hash ^ byte) * 1099511628211ULL;
    for (std::size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 1099511628211ULL;
    roster::Signature result{};
    for (std::size_t i = 0; i < result.size(); ++i)
        result[i] = static_cast<std::uint8_t>(hash >> (8 * (i % sizeof(hash))));
    return result;
}

class TestCrypto final : public roster::RosterCrypto {
public:
    bool verify(const roster::Signature& signature, const std::uint8_t* bytes,
        std::size_t size, const roster::PublicKey& sender) const override {
        ++verifies;
        return signature == test_signature(sender, bytes, size);
    }

    bool digest(const std::uint8_t* bytes, std::size_t size, roster::Digest& out) const override {
        const auto hash = test_signature({}, bytes, size);
        std::copy_n(hash.begin(), out.size(), out.begin());
        return true;
    }

    bool fingerprint(const roster::PublicKey& key, roster::Fingerprint& out) const override {
        ++fingerprints;
        if (key == refused) return false;
        out = key;
        return true;
    }
    mutable unsigned verifies{}, fingerprints{};
    roster::PublicKey refused{0xee};
};

class TestSigner final : public roster::RosterSigner {
public:
    const roster::PublicKey& public_key() const override { return key; }

    bool sign(const std::uint8_t* bytes, std::size_t size, roster::Signature& out) const override {
        if (on_sign) on_sign();
        out = test_signature(key, bytes, size);
        return true;
    }

    roster::PublicKey key{1, 2, 3};
    std::function<void()> on_sign;
};

class TestPlatform final : public GroupConfigurationPlatform {
public:
    const roster::RosterSigner* prepare() noexcept override { return ready ? &signer : nullptr; }

    bool random_group_id(std::uint64_t& out) noexcept override {
        if (next_id == ids.size()) return false;
        out = ids[next_id++];
        return true;
    }

    bool random_invite_id(roster::qr::Nonce& out) noexcept override {
        if (!invites_ready) return false;
        out = {};
        out[0] = 0x5a;
        out[1] = static_cast<std::uint8_t>(++next_invite);
        out[15] = static_cast<std::uint8_t>(signer.key[0]);
        return true;
    }

    const roster::RosterSigner* invite_signer(const roster::qr::Descriptor& d) noexcept override {
        last_descriptor = d;
        return invites_ready ? &signer : nullptr;
    }

    const roster::RosterSigner* successor_signer(const roster::Roster& previous,
                                                 const roster::Roster& next) noexcept override {
        ++successor_requests;
        last_previous = previous;
        last_next = next;
        return successors_ready ? &signer : nullptr;
    }
    GroupJoinProgress join_progress() noexcept override { return progress; }
    GroupJoinProgress progress{};
    GroupConfigurationResult group_messages(const GroupConfigurationCommand& command) noexcept override {
        last_message_command = command;
        ++message_commands;
        return message_result;
    }
    GroupConfigurationCommand last_message_command{};
    unsigned message_commands{};
    // I-159: taps the owner stored.
    void member_accepted(std::uint64_t group) noexcept override { accepted_groups.push_back(group); }
    std::vector<std::uint64_t> accepted_groups;
    // I-158: rosters the owner stored for messaging (the views go stale).
    void roster_stored(std::uint64_t) noexcept override { ++stored; }
    // D-337: the messenger takes a Leave when it can.
    bool leave_ok{true};
    std::vector<std::uint64_t> leaves;
    bool request_leave(std::uint64_t group) noexcept override {
        leaves.push_back(group);
        return leave_ok;
    }
    // #579 review: the group whose started QR join is still running.
    std::uint64_t join_running{0};
    bool qr_join_running(std::uint64_t group) noexcept override { return group == join_running; }
    unsigned stored{0};
    // I-160: the cleared groups whose message records were freed, and whether
    // their sender-number record went too.
    bool forget_group_records(const roster::GroupName& group, const roster::Fingerprint& local,
                              bool numbers) noexcept override {
        freed.push_back({group.group_id, numbers});
        return local != roster::Fingerprint{} && group.admin != roster::Fingerprint{};
    }
    std::vector<std::pair<std::uint64_t, bool>> freed;
    GroupConfigurationResult message_result{Operation::send_group_text, Status::unavailable};

    // I-158: the board's public name, as the platform cuts it for the roster.
    bool local_alias(std::array<char, roster::kMaximumAliasBytes>& out, std::size_t& size) noexcept override {
        const auto length = roster::alias_prefix(alias_name);
        if (length == 0) return false;
        std::copy_n(alias_name.begin(), length, out.begin());
        size = length;
        return true;
    }
    std::string alias_name;

    bool wipe_group_pair_keys(std::uint64_t group) noexcept override {
        wiped.push_back(group);
        return wipe_ok;
    }
    std::vector<std::uint64_t> wiped;
    bool wipe_ok{true};
    // I-199: the board's message records have room for one more group.
    GroupRecordsRoom group_records_room(const roster::GroupName* groups, std::size_t count,
                                        const roster::Fingerprint& local) noexcept override {
        room_asks.assign(groups, groups + count);
        room_local = local;
        return room;
    }
    GroupRecordsRoom room{GroupRecordsRoom::room};
    std::vector<roster::GroupName> room_asks;
    roster::Fingerprint room_local{};
    bool successors_ready{true};
    unsigned successor_requests{};
    roster::Roster last_previous{}, last_next{};

    TestSigner signer;
    bool ready{true};
    std::size_t next_id{};
    std::vector<std::uint64_t> ids{11, 22, 33, 44};
    bool invites_ready{true};
    unsigned next_invite{};
    roster::qr::Descriptor last_descriptor{};
};

class TestAuthority final : public DeviceNameAuthoritySource {
public:
    DeviceNameAuthority current() noexcept override { return state; }
    DeviceNameAuthority state{DeviceNamePhase::connected, {1, 2, 3, 4, 5, 6, 7}, 100};
};

struct Fixture {
    TestAuthority authority;
    MemoryStore rosters{"ot_group_rost"};
    MemoryStore catalog{"ot_group_idx"};
    MemoryStore joins{"ot_group_join"};
    TestCrypto checks;
    roster::RememberedRosterCrypto crypto{checks};  // as on the board (I-550)
    TestPlatform platform;
    DeviceNameContext session{authority.state.context};
    ConfigurationGroupOwner owner{authority, rosters, catalog, joins, crypto, platform};

    GroupConfigurationResult execute(ConfigurationGroupOwner& current,
        const GroupConfigurationCommand& command) {
        return current.execute(session, command, authority.state.now_ms);
    }

    GroupConfigurationResult create(ConfigurationGroupOwner& current) {
        return execute(current,
            {Operation::create, static_cast<std::uint8_t>(roster::LocationRule::required)});
    }
};

GroupConfigurationCommand read_roster(std::uint8_t slot, std::uint16_t offset = 0,
    ReadState state = ReadState::none, const GroupConfigurationScope& scope = {}) {
    GroupConfigurationCommand command{Operation::read_roster, 0, scope};
    command.read = {slot, state, offset};
    return command;
}

Bytes reassemble(Fixture& fixture, ConfigurationGroupOwner& owner,
    std::uint8_t slot, const GroupConfigurationScope& scope, ReadState state) {
    Bytes assembled;
    std::size_t total = 0;
    do {
        const auto offset = static_cast<std::uint16_t>(assembled.size());
        const auto command = offset == 0 ? read_roster(slot) : read_roster(slot, offset, state, scope);
        const auto result = fixture.execute(owner, command);
        CHECK(result.status == Status::ok && result.scope == scope);
        const auto& chunk = result.fragment;
        CHECK(chunk.slot == slot && chunk.state == state && chunk.offset == offset);
        if (total == 0) total = chunk.total_bytes;
        CHECK(chunk.total_bytes == total && total <= kConfigurationGroupRosterBytes);
        CHECK(assembled.size() < total && chunk.size != 0 && chunk.size <= chunk.bytes.size());
        CHECK(chunk.size == std::min(chunk.bytes.size(), total - assembled.size()));
        assembled.insert(assembled.end(), chunk.bytes.begin(), chunk.bytes.begin() + chunk.size);
    } while (assembled.size() < total);
    CHECK(assembled.size() == total);
    return assembled;
}

void discover_and_create_confirmed_signed_roster() {
    Fixture f;
    f.platform.ready = false;
    CHECK(!f.owner.available());
    CHECK(f.create(f.owner).status == Status::unavailable);
    f.platform.ready = true;
    CHECK(f.owner.available());
    CHECK(f.execute(f.owner, {Operation::discover}).status == Status::ok);
    CHECK(f.execute(f.owner, read_roster(0)).status == Status::missing);
    CHECK(f.catalog.records.empty() && f.rosters.records.empty());

    const auto created = f.create(f.owner);
    CHECK(created.status == Status::ok && created.scope.group_id == 11);
    CHECK(created.scope.admin == f.platform.signer.public_key());
    CHECK(f.catalog.records.at("catalog").size() ==
        opentrail::persistence::GroupPairIndex::kMaximumSerializedBytes);
    CHECK(f.rosters.records.at("g0").size() == roster::DurableGroupRoster::kStorageRecordBytes);
    CHECK(f.catalog.commit_attempts == 2 && f.rosters.commit_attempts == 1);

    const auto bytes = reassemble(f, f.owner, 0, created.scope, ReadState::active);
    roster::Roster decoded{};
    CHECK(roster::decode(bytes.data(), bytes.size(), decoded) == roster::FormatError::none);
    CHECK(decoded.version == 1 && decoded.group_id == created.scope.group_id && decoded.member_count == 1);
    CHECK(decoded.location_rule == roster::LocationRule::required);
    CHECK(roster::verify_signature(decoded, f.platform.signer.public_key(), f.crypto));
    roster::Digest digest{};
    CHECK(roster::roster_digest(decoded, f.crypto, digest) && digest == created.scope.roster_digest);
    CHECK(f.catalog.commit_attempts == 2 && f.rosters.commit_attempts == 1);
}

void bounded_randomness_and_collision() {
    Fixture f;
    f.platform.ids = {0, 0, 0, 0, 5};
    CHECK(f.create(f.owner).status == Status::refused && f.platform.next_id == 4);
    CHECK(f.catalog.records.empty() && f.rosters.records.empty());

    const auto first = f.create(f.owner);
    CHECK(first.status == Status::ok && first.scope.group_id == 5);
    CHECK(f.create(f.owner).status == Status::unavailable);
    f.platform.ids.insert(f.platform.ids.end(), {5, 0, 6});
    const auto second = f.create(f.owner);
    CHECK(second.status == Status::ok && second.scope.group_id == 6);
    CHECK(f.rosters.records.size() == 2 && f.rosters.commit_attempts == 2);
}

void distrust_rejects_old_scope_and_keeps_other_group() {
    Fixture f;
    const auto first = f.create(f.owner);
    const auto second = f.create(f.owner);
    CHECK(first.status == Status::ok && second.status == Status::ok);
    const auto first_bytes = reassemble(f, f.owner, 0, first.scope, ReadState::active);
    const auto second_bytes = reassemble(f, f.owner, 1, second.scope, ReadState::active);

    auto wrong_scope = first.scope;
    wrong_scope.roster_digest.front() ^= 1;
    CHECK(f.execute(f.owner, read_roster(0, 42, ReadState::active, wrong_scope)).status == Status::stale);
    CHECK(f.execute(f.owner, {Operation::stop_trust, 0, wrong_scope}).status == Status::stale);
    wrong_scope = first.scope;
    wrong_scope.admin.front() ^= 1;
    CHECK(f.execute(f.owner, {Operation::stop_trust, 0, wrong_scope}).status == Status::stale);
    CHECK(f.rosters.commit_attempts == 2);

    const auto stopped = f.execute(f.owner, {Operation::stop_trust, 0, first.scope});
    CHECK(stopped.status == Status::ok && stopped.scope == first.scope);
    CHECK(f.execute(f.owner, read_roster(0, 42, ReadState::active, first.scope)).status == Status::stale);
    CHECK(f.execute(f.owner, {Operation::stop_trust, 0, first.scope}).status == Status::ok);
    CHECK(f.rosters.commit_attempts == 3);

    ConfigurationGroupOwner reopened{f.authority, f.rosters, f.catalog, f.crypto, f.platform};
    CHECK(reassemble(f, reopened, 0, first.scope, ReadState::distrusted) == first_bytes);
    CHECK(reassemble(f, reopened, 1, second.scope, ReadState::active) == second_bytes);
    CHECK(f.rosters.commit_attempts == 3);
}

void roster_commit_interruption_requires_readback() {
    for (const auto cut : {MemoryStore::Cut::before_commit, MemoryStore::Cut::after_commit}) {
        Fixture f;
        f.rosters.cut = cut;
        const auto created = f.create(f.owner);
        CHECK(created.status == Status::uncertain && created.scope == GroupConfigurationScope{});
        f.rosters.reboot();
        f.catalog.reboot();

        ConfigurationGroupOwner reopened{f.authority, f.rosters, f.catalog, f.crypto, f.platform};
        const auto retained = f.execute(reopened, read_roster(0));
        if (cut == MemoryStore::Cut::before_commit) {
            CHECK(retained.status == Status::missing && f.rosters.records.empty());
        } else {
            CHECK(retained.status == Status::ok && retained.scope.group_id == 11);
            CHECK(retained.fragment.state == ReadState::active && f.catalog.commit_attempts == 2);
        }
    }
}

void catalog_commit_interruption_requires_reconciliation() {
    for (const auto cut : {MemoryStore::Cut::before_commit, MemoryStore::Cut::after_commit}) {
        Fixture f;
        // First commit commissions the empty catalog; second records the signed roster watermark.
        f.catalog.cut_at = 2;
        f.catalog.cut = cut;
        const auto created = f.create(f.owner);
        CHECK(created.status == Status::uncertain && created.scope == GroupConfigurationScope{});
        CHECK(f.rosters.records.size() == 1);
        f.rosters.reboot();
        f.catalog.reboot();

        ConfigurationGroupOwner reopened{f.authority, f.rosters, f.catalog, f.crypto, f.platform};
        const auto retained = f.execute(reopened, read_roster(0));
        CHECK(retained.status == Status::ok && retained.scope.group_id == 11);
        CHECK(retained.fragment.state == ReadState::active);
        CHECK(f.catalog.commit_attempts == (cut == MemoryStore::Cut::before_commit ? 3U : 2U));
    }
}

// I-149: a create stopped at any storage step (crash or power loss) leaves either
// no group or the group with exactly the requested location rule. The rule is part
// of the signed roster record, which is written in one step.
void interrupted_create_keeps_requested_location_rule() {
    struct Point {
        bool catalog;
        std::size_t at;
    };
    const Point points[] = {{true, 1}, {false, 1}, {true, 2}};
    for (const auto point : points) {
        for (const auto cut : {MemoryStore::Cut::before_commit, MemoryStore::Cut::after_commit}) {
            Fixture f;
            auto& store = point.catalog ? f.catalog : f.rosters;
            store.cut_at = point.at;
            store.cut = cut;
            const auto created = f.execute(f.owner,
                {Operation::create, static_cast<std::uint8_t>(roster::LocationRule::preferred)});
            CHECK(created.status == Status::uncertain && created.scope == GroupConfigurationScope{});
            f.rosters.reboot();
            f.catalog.reboot();

            ConfigurationGroupOwner reopened{f.authority, f.rosters, f.catalog, f.crypto, f.platform};
            const auto first = f.execute(reopened, read_roster(0));
            if (first.status == Status::missing) {
                CHECK(f.rosters.records.empty());
                continue;
            }
            CHECK(first.status == Status::ok && first.scope.group_id == 11);
            const auto bytes = reassemble(f, reopened, 0, first.scope, ReadState::active);
            roster::Roster decoded{};
            CHECK(roster::decode(bytes.data(), bytes.size(), decoded) == roster::FormatError::none);
            CHECK(decoded.location_rule == roster::LocationRule::preferred);
            CHECK(roster::verify_signature(decoded, f.platform.signer.public_key(), f.crypto));
        }
    }
    // A crash right after the roster record is kept, before any reply: the
    // group comes back after restart with the requested rule.
    Fixture f;
    bool kept = false;
    f.rosters.on_commit = [&] { kept = true; };
    CHECK(f.execute(f.owner, {Operation::create, static_cast<std::uint8_t>(roster::LocationRule::preferred)})
              .status == Status::ok && kept);
    f.rosters.reboot();
    f.catalog.reboot();
    ConfigurationGroupOwner reopened{f.authority, f.rosters, f.catalog, f.crypto, f.platform};
    const auto first = f.execute(reopened, read_roster(0));
    CHECK(first.status == Status::ok);
    const auto bytes = reassemble(f, reopened, 0, first.scope, ReadState::active);
    roster::Roster decoded{};
    CHECK(roster::decode(bytes.data(), bytes.size(), decoded) == roster::FormatError::none);
    CHECK(decoded.location_rule == roster::LocationRule::preferred);
}

void uncertain_stop_trust_recovers_distrusted_state() {
    Fixture f;
    const auto first = f.create(f.owner);
    const auto second = f.create(f.owner);
    CHECK(first.status == Status::ok && second.status == Status::ok);
    f.rosters.cut_at = 3;
    f.rosters.cut = MemoryStore::Cut::after_commit;

    const auto stopped = f.execute(f.owner, {Operation::stop_trust, 0, first.scope});
    CHECK(stopped.status == Status::uncertain && stopped.scope == GroupConfigurationScope{});
    f.rosters.reboot();
    ConfigurationGroupOwner reopened{f.authority, f.rosters, f.catalog, f.crypto, f.platform};
    const auto distrusted = f.execute(reopened, read_roster(0));
    const auto untouched = f.execute(reopened, read_roster(1));
    CHECK(distrusted.status == Status::ok && distrusted.scope == first.scope);
    CHECK(distrusted.fragment.state == ReadState::distrusted);
    CHECK(untouched.status == Status::ok && untouched.scope == second.scope);
    CHECK(untouched.fragment.state == ReadState::active);
    CHECK(f.execute(reopened, {Operation::stop_trust, 0, first.scope}).status == Status::ok);
    CHECK(f.rosters.commit_attempts == 3);
}

void disconnect_before_mutation_refuses() {
    Fixture f;
    f.platform.signer.on_sign = [&] { f.authority.state.phase = DeviceNamePhase::disconnected; };
    CHECK(f.create(f.owner).status == Status::refused);
    CHECK(f.catalog.commit_attempts == 0 && f.rosters.commit_attempts == 0);

    f.authority.state.phase = DeviceNamePhase::connected;
    f.platform.signer.on_sign = {};
    f.catalog.on_commit = [&] { ++f.authority.state.context.session_nonce; };
    CHECK(f.create(f.owner).status == Status::refused);
    CHECK(f.catalog.commit_attempts == 1 && f.rosters.commit_attempts == 0);
    CHECK(f.create(f.owner).status == Status::refused);
    CHECK(f.catalog.commit_attempts == 1 && f.rosters.commit_attempts == 0);
}
void deadline_expiry_before_roster_write_refuses() {
    Fixture f;
    f.platform.signer.on_sign = [&] { f.authority.state.now_ms += 5001; };
    CHECK(f.create(f.owner).status == Status::refused);
    CHECK(f.catalog.commit_attempts == 0 && f.rosters.commit_attempts == 0);

    f.platform.signer.on_sign = {};
    f.catalog.on_commit = [&] { f.authority.state.now_ms += 5001; };
    CHECK(f.create(f.owner).status == Status::refused);
    CHECK(f.catalog.commit_attempts == 1 && f.rosters.commit_attempts == 0);
    CHECK(f.rosters.records.empty());
}

// ---- F8 live Invite and Join (QR route) ----

GroupConfigurationLabel label_of(const std::string& text) {
    GroupConfigurationLabel label{};
    label.size = static_cast<std::uint8_t>(text.size());
    std::copy(text.begin(), text.end(), label.bytes.begin());
    return label;
}

GroupConfigurationCommand invite_command(const GroupConfigurationScope& scope, const std::string& label = "Trail crew") {
    GroupConfigurationCommand command{Operation::invite, 0, scope};
    command.label = label_of(label);
    return command;
}

GroupConfigurationCommand read_invite_command(const std::array<std::uint8_t, 16>& id, std::uint16_t offset) {
    GroupConfigurationCommand command{Operation::read_invite};
    command.invite.invite_id = id;
    command.invite.offset = offset;
    return command;
}

GroupConfigurationCommand join_command(const Bytes& wire, std::size_t offset) {
    GroupConfigurationCommand command{Operation::join};
    command.invite.offset = static_cast<std::uint16_t>(offset);
    command.invite.total_bytes = static_cast<std::uint16_t>(wire.size());
    command.invite.size = static_cast<std::uint8_t>(
        std::min(kConfigurationInviteFragmentBytes, wire.size() - offset));
    std::copy_n(wire.begin() + offset, command.invite.size, command.invite.bytes.begin());
    return command;
}

Bytes read_invite(Fixture& f, const GroupConfigurationResult& issued) {
    Bytes wire;
    while (wire.size() < issued.invite.total_bytes) {
        const auto page = f.execute(f.owner, read_invite_command(issued.invite.invite_id,
            static_cast<std::uint16_t>(wire.size())));
        CHECK(page.status == Status::ok && page.invite.invite_id == issued.invite.invite_id);
        CHECK(page.invite.offset == wire.size() && page.invite.total_bytes == issued.invite.total_bytes);
        CHECK(page.invite.size == std::min(kConfigurationInviteFragmentBytes, issued.invite.total_bytes - wire.size()));
        wire.insert(wire.end(), page.invite.bytes.begin(), page.invite.bytes.begin() + page.invite.size);
    }
    return wire;
}

GroupConfigurationResult upload(Fixture& f, ConfigurationGroupOwner& owner, const Bytes& wire) {
    GroupConfigurationResult last{};
    for (std::size_t offset = 0; offset < wire.size(); offset += kConfigurationInviteFragmentBytes) {
        last = f.execute(owner, join_command(wire, offset));
        if (last.status != Status::ok) return last;
        CHECK(last.invite.offset == offset && last.invite.total_bytes == wire.size());
    }
    return last;
}

GroupConfigurationScope current_scope(Fixture& f, std::uint8_t slot = 0) {
    const auto first = f.execute(f.owner, read_roster(slot));
    CHECK(first.status == Status::ok);
    return first.scope;
}

// Grow the admin's group through the durable roster owner, as accepted
// rosters would after real joins. Returns the new current scope.
GroupConfigurationScope grow_group(Fixture& f, std::size_t members) {
    const auto start = current_scope(f);
    opentrail::persistence::GroupPairIndex index(f.catalog, f.platform.signer.key);
    CHECK(index.reopen() == opentrail::persistence::GroupPairIndexError::none);
    roster::DurableGroupRoster owner(f.rosters, index, f.crypto, f.platform.signer.key, start.group_id,
        f.platform.signer.key);
    CHECK(owner.reopen() == roster::DurableRosterError::none);
    std::array<std::uint8_t, roster::kMaximumRosterBytes> bytes{};
    roster::Roster current{};
    roster::DurableRosterSnapshot snapshot{};
    CHECK(owner.snapshot(snapshot, bytes.data(), bytes.size()) == roster::DurableRosterError::none);
    CHECK(roster::decode(bytes.data(), snapshot.bytes, current) == roster::FormatError::none);
    while (current.member_count < members) {
        roster::Roster next{};
        roster::PublicKey key{0x70, static_cast<std::uint8_t>(current.member_count)};
        const std::string alias = "Member " + std::to_string(current.member_count);
        CHECK(roster::add_member(current, f.crypto, key, alias, next) && roster::sign(next, f.platform.signer));
        const auto size = roster::encode(next, bytes.data(), bytes.size());
        CHECK(size != 0);
        const auto offered = owner.offer(bytes.data(), size);
        CHECK(offered.error == roster::DurableRosterError::none && offered.outcome == roster::Outcome::accepted);
        current = next;
    }
    return current_scope(f);
}

void invite_issues_signed_descriptor_for_current_roster() {
    Fixture f;
    const auto created = f.create(f.owner);
    CHECK(created.status == Status::ok);
    const auto rosters = f.rosters.commit_attempts;
    const auto issued = f.execute(f.owner, invite_command(created.scope));
    CHECK(issued.status == Status::ok && issued.scope == created.scope);
    CHECK(issued.invite.total_bytes == kConfigurationInviteMinimumBytes + 10);
    // Issuing an invite writes nothing durable on the admin board.
    CHECK(f.rosters.commit_attempts == rosters && f.joins.records.empty());

    const auto wire = read_invite(f, issued);
    roster::qr::DescriptorBytes encoded{};
    std::copy(wire.begin(), wire.end(), encoded.bytes.begin());
    encoded.size = wire.size();
    roster::qr::Descriptor descriptor{};
    CHECK(roster::qr::verify_descriptor(encoded, f.crypto, descriptor));
    CHECK(descriptor.admin == f.platform.signer.key && descriptor.group == created.scope.group_id);
    CHECK(descriptor.roster_version == 1 && descriptor.roster_digest == created.scope.roster_digest);
    CHECK(descriptor.rule == roster::LocationRule::required && descriptor.invite_id == issued.invite.invite_id);
    CHECK(std::string(descriptor.label.begin(), descriptor.label.begin() + descriptor.label_bytes) == "Trail crew");

    // The same Invite again returns the same live invite.
    const auto again = f.execute(f.owner, invite_command(created.scope));
    CHECK(again.status == Status::ok && again.invite.invite_id == issued.invite.invite_id);
    CHECK(f.platform.next_invite == 1);

    // Unknown ID, past-the-end offset, and expiry after 180 s are stale.
    auto unknown = issued.invite.invite_id;
    unknown[3] ^= 1;
    CHECK(f.execute(f.owner, read_invite_command(unknown, 0)).status == Status::stale);
    CHECK(f.execute(f.owner, read_invite_command(issued.invite.invite_id, 288)).status == Status::stale);
    f.authority.state.now_ms += roster::qr::kInviteMs;
    f.session = f.authority.state.context;
    CHECK(f.execute(f.owner, read_invite_command(issued.invite.invite_id, 0)).status == Status::stale);
    const auto renewed = f.execute(f.owner, invite_command(created.scope));
    CHECK(renewed.status == Status::ok && renewed.invite.invite_id != issued.invite.invite_id);

    // A restart forgets every outstanding invite.
    ConfigurationGroupOwner rebooted{f.authority, f.rosters, f.catalog, f.joins, f.crypto, f.platform};
    CHECK(f.execute(rebooted, read_invite_command(renewed.invite.invite_id, 0)).status == Status::stale);
}

void invite_refusals() {
    Fixture f;
    const auto created = f.create(f.owner);
    CHECK(created.status == Status::ok);
    auto wrong = created.scope;
    wrong.roster_digest.back() ^= 1;
    CHECK(f.execute(f.owner, invite_command(wrong)).status == Status::stale);
    wrong = created.scope;
    wrong.group_id ^= 1;
    CHECK(f.execute(f.owner, invite_command(wrong)).status == Status::stale);
    // Label must be valid UTF-8 without edge spaces.
    CHECK(f.execute(f.owner, invite_command(created.scope, " padded")).status == Status::refused);
    CHECK(f.execute(f.owner, invite_command(created.scope, std::string("\xff\xfe", 2))).status == Status::refused);
    f.platform.invites_ready = false;
    CHECK(f.execute(f.owner, invite_command(created.scope)).status == Status::unavailable);
    f.platform.invites_ready = true;
    CHECK(f.joins.records.empty() && f.rosters.commit_attempts == 1);

    const auto four = grow_group(f, 4);
    CHECK(f.execute(f.owner, invite_command(created.scope)).status == Status::stale);
    CHECK(f.execute(f.owner, invite_command(four)).status == Status::ok);
    // The roster moved while that invite is live: no second invite until it expires.
    const auto five = grow_group(f, 5);
    CHECK(f.execute(f.owner, invite_command(five)).status == Status::refused);
    f.authority.state.now_ms += roster::qr::kInviteMs;
    CHECK(f.execute(f.owner, invite_command(five)).status == Status::ok);
    // #579 review: a started join outlived its invite; while it runs, no new
    // invite for that group (it would take the old invite's place and end the
    // join); once it has finished, invites work again.
    f.authority.state.now_ms += roster::qr::kInviteMs;
    f.platform.join_running = five.group_id;
    CHECK(f.execute(f.owner, invite_command(five)).status == Status::refused);
    f.platform.join_running = five.group_id ^ 1;  // another group's join
    CHECK(f.execute(f.owner, invite_command(five)).status == Status::ok);
    f.platform.join_running = 0;
    // D-057: six members is full, so a seventh is never invited.
    const auto six = grow_group(f, 6);
    f.authority.state.now_ms += roster::qr::kInviteMs;
    CHECK(f.execute(f.owner, invite_command(six)).status == Status::refused);

    // Distrusted groups do not invite.
    Fixture g;
    const auto other = g.create(g.owner);
    CHECK(g.execute(g.owner, {Operation::stop_trust, 0, other.scope}).status == Status::ok);
    CHECK(g.execute(g.owner, invite_command(other.scope)).status == Status::refused);
}

struct JoinPair {
    Fixture admin, joiner;
    GroupConfigurationScope scope{};
    Bytes wire;
    JoinPair() {
        joiner.platform.signer.key = {9, 9, 9};
        scope = admin.create(admin.owner).scope;
        const auto issued = admin.execute(admin.owner, invite_command(scope));
        CHECK(issued.status == Status::ok);
        wire = read_invite(admin, issued);
    }
};

void join_verifies_and_claims_once() {
    JoinPair p;
    auto& j = p.joiner;
    const auto joined = upload(j, j.owner, p.wire);
    CHECK(joined.status == Status::ok && joined.scope == p.scope);
    CHECK(j.joins.records.at("claims").size() == opentrail::persistence::GroupJoinClaims::kRecordBytes);
    CHECK(j.joins.commit_attempts == 1 && j.rosters.records.empty() && j.catalog.records.empty());
    const auto* pending = j.owner.pending_join(j.authority.state.now_ms);
    CHECK(pending && pending->descriptor.group == p.scope.group_id && pending->wire.size == p.wire.size());
    CHECK(!j.owner.pending_join(j.authority.state.now_ms + roster::qr::kRequestMs));

    // The same invite again is a replay, now and after a restart.
    CHECK(upload(j, j.owner, p.wire).status == Status::stale);
    ConfigurationGroupOwner rebooted{j.authority, j.rosters, j.catalog, j.joins, j.crypto, j.platform};
    CHECK(!rebooted.pending_join(j.authority.state.now_ms));
    CHECK(upload(j, rebooted, p.wire).status == Status::stale);
    CHECK(j.joins.commit_attempts == 1);

    // A fresh invite from the same admin is accepted and replaces the pending join.
    p.admin.authority.state.now_ms += roster::qr::kInviteMs;
    p.admin.session = p.admin.authority.state.context;
    const auto second = p.admin.execute(p.admin.owner, invite_command(p.scope));
    CHECK(second.status == Status::ok);
    const auto second_wire = read_invite(p.admin, second);
    CHECK(upload(j, rebooted, second_wire).status == Status::ok && j.joins.commit_attempts == 2);
    const auto* replaced = rebooted.pending_join(j.authority.state.now_ms);
    CHECK(replaced && replaced->descriptor.invite_id == second.invite.invite_id);
}

void join_refusals_write_nothing() {
    JoinPair p;
    auto& j = p.joiner;
    auto tampered = p.wire;
    tampered[110] ^= 1;  // label byte under the admin signature
    CHECK(upload(j, j.owner, tampered).status == Status::refused);
    tampered = p.wire;
    tampered[60] ^= 1;   // roster digest
    CHECK(upload(j, j.owner, tampered).status == Status::refused);
    // The admin's own invite is refused on the admin board.
    CHECK(upload(p.admin, p.admin.owner, p.wire).status == Status::refused);
    // Pages out of order, a changed total, or another attachment restart the upload.
    CHECK(j.execute(j.owner, join_command(p.wire, 96)).status == Status::stale);
    CHECK(j.execute(j.owner, join_command(p.wire, 0)).status == Status::ok);
    auto other_total = join_command(p.wire, 96);
    other_total.invite.total_bytes = static_cast<std::uint16_t>(p.wire.size() + 1);
    other_total.invite.size = static_cast<std::uint8_t>(std::min<std::size_t>(96, p.wire.size() + 1 - 96));
    CHECK(j.execute(j.owner, other_total).status == Status::stale);
    CHECK(j.execute(j.owner, join_command(p.wire, 0)).status == Status::ok);
    auto other_session = j.session;
    ++other_session.session_nonce;
    j.authority.state.context = other_session;
    CHECK(j.owner.execute(other_session, join_command(p.wire, 96), j.authority.state.now_ms).status == Status::stale);
    j.authority.state.context = j.session;
    CHECK(j.joins.commit_attempts == 0 && j.joins.records.empty());

    // D-059: a board holding four groups refuses a fifth.
    for (int i = 0; i < 4; ++i) CHECK(j.create(j.owner).status == Status::ok);
    CHECK(upload(j, j.owner, p.wire).status == Status::refused);
    CHECK(j.joins.commit_attempts == 0);

    // Expired attachment admission refuses before the claim is written.
    JoinPair q;
    auto& k = q.joiner;
    for (std::size_t offset = 0; offset + kConfigurationInviteFragmentBytes < q.wire.size();
         offset += kConfigurationInviteFragmentBytes)
        CHECK(k.execute(k.owner, join_command(q.wire, offset)).status == Status::ok);
    const auto last = (q.wire.size() - 1) / kConfigurationInviteFragmentBytes * kConfigurationInviteFragmentBytes;
    CHECK(k.owner.execute(k.session, join_command(q.wire, last), k.authority.state.now_ms - 5001).status ==
          Status::refused);
    CHECK(k.joins.commit_attempts == 0);
}

void interrupted_claim_spends_invite_only_if_applied() {
    for (const auto cut : {MemoryStore::Cut::before_commit, MemoryStore::Cut::after_commit}) {
        JoinPair p;
        auto& j = p.joiner;
        // A write refused before it applies stands for the D-163 storage guard
        // refusing the record: nothing is claimed and the invite stays usable.
        j.joins.cut = cut;
        CHECK(upload(j, j.owner, p.wire).status == Status::uncertain);
        CHECK(!j.owner.pending_join(j.authority.state.now_ms));
        j.joins.reboot();
        ConfigurationGroupOwner rebooted{j.authority, j.rosters, j.catalog, j.joins, j.crypto, j.platform};
        const auto retry = upload(j, rebooted, p.wire);
        if (cut == MemoryStore::Cut::before_commit) {
            CHECK(retry.status == Status::ok && rebooted.pending_join(j.authority.state.now_ms));
        } else {
            CHECK(retry.status == Status::stale && !rebooted.pending_join(j.authority.state.now_ms));
        }
    }
}

void claim_ring_keeps_newest_eight_and_rejects_foreign_record() {
    namespace persistence = opentrail::persistence;
    MemoryStore store{"ot_group_join"};
    const roster::Fingerprint local{4, 4, 4}, admin{1, 2, 3};
    using Id = persistence::GroupJoinClaims::InviteId;
    const auto id = [](std::uint8_t n) { Id value{}; value[0] = n; value[15] = 1; return value; };
    {
        persistence::GroupJoinClaims claims(store, local);
        CHECK(claims.claimed(admin, 1, id(1)));  // unloaded fails closed
        CHECK(claims.reopen() == persistence::GroupJoinClaimError::missing);
        CHECK(claims.claim(admin, 0, id(1)) == persistence::GroupJoinClaimError::invalid);
        CHECK(claims.claim(admin, 1, Id{}) == persistence::GroupJoinClaimError::invalid);
        for (std::uint8_t n = 1; n <= 9; ++n) CHECK(claims.claim(admin, 1, id(n)) == persistence::GroupJoinClaimError::none);
        CHECK(claims.claim(admin, 1, id(9)) == persistence::GroupJoinClaimError::replayed);
    }
    persistence::GroupJoinClaims reopened(store, local);
    CHECK(reopened.reopen() == persistence::GroupJoinClaimError::none);
    CHECK(!reopened.claimed(admin, 1, id(1)));  // the oldest of nine left the ring
    for (std::uint8_t n = 2; n <= 9; ++n) CHECK(reopened.claimed(admin, 1, id(n)));
    // Any signer presenting a consumed ID is refused.
    CHECK(reopened.claimed(roster::Fingerprint{7}, 2, id(5)));

    persistence::GroupJoinClaims foreign(store, roster::Fingerprint{5, 5, 5});
    CHECK(foreign.reopen() == persistence::GroupJoinClaimError::invalid_record);
    auto& bytes = store.records.at("claims");
    bytes[60] ^= 1;
    persistence::GroupJoinClaims corrupt(store, local);
    CHECK(corrupt.reopen() == persistence::GroupJoinClaimError::invalid_record);
    CHECK(corrupt.claimed(admin, 1, id(20)));
}

// F8 2d-2: roster N+1 for a committed QR join, on the admin board.
roster::qr::Descriptor issued_descriptor(Fixture& f, const GroupConfigurationScope& scope) {
    const auto issued = f.execute(f.owner, invite_command(scope));
    CHECK(issued.status == Status::ok);
    const auto wire = read_invite(f, issued);
    roster::qr::DescriptorBytes encoded{};
    std::copy(wire.begin(), wire.end(), encoded.bytes.begin());
    encoded.size = wire.size();
    roster::qr::Descriptor d{};
    CHECK(roster::qr::verify_descriptor(encoded, f.crypto, d));
    return d;
}

void qr_join_adds_signed_roster_successor() {
    Fixture f;
    const auto created = f.create(f.owner);
    CHECK(created.status == Status::ok);
    const auto d = issued_descriptor(f, created.scope);
    roster::Roster current{};
    CHECK(f.owner.qr_join_roster(d, current) && current.version == 1 && current.member_count == 1);
    std::array<char, roster::kMaximumAliasBytes> alias{};
    std::size_t alias_size = 0;
    CHECK(ConfigurationGroupOwner::qr_join_member_alias(current, alias, alias_size));
    CHECK(std::string(alias.data(), alias_size) == "Member 2");

    const roster::PublicKey joiner{9, 9, 9};
    std::array<std::uint8_t, roster::kMaximumRosterBytes> out{};
    std::size_t size = 0;
    const auto commits = f.rosters.commit_attempts;
    CHECK(f.owner.add_qr_join_member(d, joiner, {alias.data(), alias_size}, out.data(), out.size(), size) ==
          Status::ok);
    CHECK(f.rosters.commit_attempts == commits + 1 && size != 0);
    CHECK(f.platform.last_previous.version == 1 && f.platform.last_next.version == 2);
    roster::Roster next{};
    CHECK(roster::decode(out.data(), size, next) == roster::FormatError::none);
    CHECK(next.version == 2 && next.member_count == 2 && next.members[1].key == joiner);
    CHECK(std::string(next.members[1].alias.begin(), next.members[1].alias.begin() + next.members[1].alias_bytes) ==
          "Member 2");
    CHECK(roster::verify_signature(next, f.platform.signer.key, f.crypto));
    CHECK(f.owner.qr_join_successor_readback(d, out.data(), size));
    auto changed = out;
    changed[size - 1] ^= 1;
    CHECK(!f.owner.qr_join_successor_readback(d, changed.data(), size));
    CHECK(!f.owner.qr_join_successor_readback(d, out.data(), size - 1));

    // The roster moved on: the same invite cannot add anyone else.
    std::size_t again = 0;
    CHECK(f.owner.add_qr_join_member(d, roster::PublicKey{8, 8}, "Member 3", out.data(), out.size(), again) ==
          Status::stale && again == 0);
    CHECK(!f.owner.qr_join_roster(d, current));
    // A fresh owner after restart reads the same roster N+1.
    ConfigurationGroupOwner rebooted{f.authority, f.rosters, f.catalog, f.joins, f.crypto, f.platform};
    CHECK(rebooted.qr_join_successor_readback(d, out.data(), size));

    // D-338 (I-427): the joiner's board lost the group, but this roster still
    // lists it. A new invite lets it back in: roster 3 keeps both members as
    // listed (its alias too), signed again.
    CHECK(f.owner.revoke_qr_join_invite(d));  // the first join used its invite
    const auto listed = f.execute(f.owner, read_roster(0));
    CHECK(listed.status == Status::ok);
    const auto d2 = issued_descriptor(f, listed.scope);
    std::size_t back = 0;
    CHECK(f.owner.add_qr_join_member(d2, joiner, "Other Name", out.data(), out.size(), back) == Status::ok);
    roster::Roster rejoined{};
    CHECK(roster::decode(out.data(), back, rejoined) == roster::FormatError::none);
    CHECK(rejoined.version == 3 && rejoined.member_count == 2 && rejoined.members[1].key == joiner &&
          rejoined.members[1].added_in == 2);
    CHECK(std::string(rejoined.members[1].alias.begin(),
                      rejoined.members[1].alias.begin() + rejoined.members[1].alias_bytes) == "Member 2");
    CHECK(roster::verify_signature(rejoined, f.platform.signer.key, f.crypto));
    CHECK(f.owner.qr_join_successor_readback(d2, out.data(), back));
}

void qr_join_successor_refusals() {
    const roster::PublicKey joiner{9, 9, 9};
    std::array<std::uint8_t, roster::kMaximumRosterBytes> out{};
    std::size_t size = 0;
    {
        // No successor signer: nothing is written.
        Fixture f;
        const auto created = f.create(f.owner);
        const auto d = issued_descriptor(f, created.scope);
        f.platform.successors_ready = false;
        const auto commits = f.rosters.commit_attempts;
        CHECK(f.owner.add_qr_join_member(d, joiner, "Member 2", out.data(), out.size(), size) ==
              Status::unavailable && size == 0 && f.rosters.commit_attempts == commits);
    }
    {
        // The admin itself or another group (D-338: a current member is let back in).
        Fixture f;
        const auto created = f.create(f.owner);
        const auto d = issued_descriptor(f, created.scope);
        CHECK(f.owner.add_qr_join_member(d, d.admin, "Member 2", out.data(), out.size(), size) == Status::refused);
        auto other = d;
        other.group += 1;
        CHECK(f.owner.add_qr_join_member(other, joiner, "Member 2", out.data(), out.size(), size) == Status::stale);
        auto old = d;
        old.roster_version = 7;
        CHECK(f.owner.add_qr_join_member(old, joiner, "Member 2", out.data(), out.size(), size) == Status::stale);
        auto foreign = d;
        foreign.admin = roster::PublicKey{4, 4};
        CHECK(f.owner.add_qr_join_member(foreign, joiner, "Member 2", out.data(), out.size(), size) ==
              Status::refused);
        CHECK(f.owner.add_qr_join_member(d, joiner, "Member 2", nullptr, 0, size) == Status::refused);
        CHECK(f.owner.add_qr_join_member(d, joiner, "Member 2", out.data(), 10, size) == Status::uncertain);
        CHECK(f.platform.successor_requests == 1);  // only the too-small buffer reached signing
    }
    {
        // An interrupted commit is uncertain; a restart reads what was kept.
        Fixture f;
        const auto created = f.create(f.owner);
        const auto d = issued_descriptor(f, created.scope);
        f.rosters.cut_at = f.rosters.commit_attempts + 1;
        f.rosters.cut = MemoryStore::Cut::before_commit;
        CHECK(f.owner.add_qr_join_member(d, joiner, "Member 2", out.data(), out.size(), size) == Status::uncertain);
        f.rosters.reboot();
        roster::Roster current{};
        CHECK(f.owner.qr_join_roster(d, current) && current.member_count == 1);
    }
    {
        // Revoking the spent invite frees the next Invite for roster N+1.
        Fixture f;
        const auto created = f.create(f.owner);
        const auto d = issued_descriptor(f, created.scope);
        CHECK(f.owner.add_qr_join_member(d, joiner, "Member 2", out.data(), out.size(), size) == Status::ok);
        CHECK(f.owner.revoke_qr_join_invite(d) && !f.owner.revoke_qr_join_invite(d));
        CHECK(f.execute(f.owner, read_invite_command(d.invite_id, 0)).status == Status::stale);
    }
    {
        // "Member N" skips names already used.
        roster::Roster r{};
        CHECK(roster::create_first(5, roster::PublicKey{1}, "Admin", roster::LocationRule::off, r));
        r.member_count = 3;
        r.members[1].key = roster::PublicKey{2};
        r.members[2].key = roster::PublicKey{3};
        const std::string used2 = "Member 2", used3 = "Member 4";
        std::copy(used2.begin(), used2.end(), r.members[1].alias.begin());
        r.members[1].alias_bytes = static_cast<std::uint8_t>(used2.size());
        std::copy(used3.begin(), used3.end(), r.members[2].alias.begin());
        r.members[2].alias_bytes = static_cast<std::uint8_t>(used3.size());
        std::array<char, roster::kMaximumAliasBytes> alias{};
        std::size_t n = 0;
        CHECK(ConfigurationGroupOwner::qr_join_member_alias(r, alias, n) && std::string(alias.data(), n) == "Member 3");
    }
}

// I-113: a committed join whose roster N+1 write failed is added from the
// durable admin receipt, after a retry or a restart, exactly once.
roster::qr::Retained committed_receipt(const roster::qr::Descriptor& d, const roster::PublicKey& joiner,
                                       roster::qr::Kind kind) {
    roster::qr::Retained r{};
    r.decision.scope.fill(0x51);
    r.decision.transaction.fill(0x52);
    r.decision.manifest.fill(0x53);
    r.decision.side = roster::qr::Side::admin;
    r.decision.kind = kind;
    r.state.joiner = joiner;
    r.state.admin = d.admin;
    r.state.roster_digest = d.roster_digest;
    r.state.transcript.fill(0x54);
    r.state.invite_id = d.invite_id;
    r.state.group = d.group;
    r.state.roster_version = d.roster_version;
    r.state.epoch = 1;
    r.state.rule = d.rule;
    r.local = d.admin;
    r.peer = joiner;
    return r;
}

void committed_join_member_is_recovered() {
    Fixture f;
    const auto created = f.create(f.owner);
    const auto d = issued_descriptor(f, created.scope);
    const roster::PublicKey joiner{9, 9, 9};
    MemoryStore qrr{"ot_group_qrr"};
    opentrail::persistence::GroupQrReceipts receipts{qrr, d.admin};
    CHECK(receipts.reopen() == opentrail::persistence::GroupQrReceiptError::missing);
    const auto deadline = f.authority.state.now_ms + 100000;
    CHECK(receipts.persist(committed_receipt(d, joiner, roster::qr::Kind::prepared), deadline,
                           f.authority.state.now_ms) == opentrail::persistence::GroupQrReceiptError::none);
    CHECK(receipts.persist(committed_receipt(d, joiner, roster::qr::Kind::committed), deadline,
                           f.authority.state.now_ms) == opentrail::persistence::GroupQrReceiptError::none);

    // The live join's own write failed (storage cut before the commit).
    f.rosters.cut_at = f.rosters.commit_attempts + 1;
    f.rosters.cut = MemoryStore::Cut::before_commit;
    GroupQrMemberRecovery recovery{f.owner};
    std::uint64_t now = 1000;
    CHECK(recovery.reconcile(receipts, now) == 0 && recovery.pending() && recovery.last() == Status::uncertain);
    f.rosters.reboot();
    roster::Roster current{};
    CHECK(f.owner.qr_join_roster(d, current) && current.member_count == 1);
    // Not before the retry time; then the joiner is added as "Member 2".
    const auto attempts = f.rosters.commit_attempts;
    CHECK(recovery.reconcile(receipts, now + 100) == 0 && f.rosters.commit_attempts == attempts);
    now += GroupQrMemberRecovery::kRetryMs;
    CHECK(recovery.reconcile(receipts, now) == 1 && !recovery.pending() && recovery.last() == Status::ok);
    CHECK(!f.owner.qr_join_roster(d, current));  // the roster moved on to N+1
    // Settled: further passes write nothing.
    const auto settled = f.rosters.commit_attempts;
    CHECK(recovery.reconcile(receipts, now + 60000) == 0 && f.rosters.commit_attempts == settled);

    // After a restart the kept receipt is checked once more and found done.
    ConfigurationGroupOwner rebooted{f.authority, f.rosters, f.catalog, f.joins, f.crypto, f.platform};
    GroupQrMemberRecovery again{rebooted};
    CHECK(again.reconcile(receipts, 0) == 0 && !again.pending() && again.last() == Status::stale);
    CHECK(f.rosters.commit_attempts == settled);

    // No signer yet: retried, not given up.
    Fixture g;
    const auto other = g.create(g.owner);
    const auto e = issued_descriptor(g, other.scope);
    MemoryStore qrr2{"ot_group_qrr"};
    opentrail::persistence::GroupQrReceipts receipts2{qrr2, e.admin};
    CHECK(receipts2.reopen() == opentrail::persistence::GroupQrReceiptError::missing);
    CHECK(receipts2.persist(committed_receipt(e, joiner, roster::qr::Kind::prepared), deadline, 100) ==
          opentrail::persistence::GroupQrReceiptError::none);
    // A prepared (not committed) receipt adds nobody.
    GroupQrMemberRecovery waiting{g.owner};
    CHECK(waiting.reconcile(receipts2, 0) == 0 && !waiting.pending());
    CHECK(receipts2.persist(committed_receipt(e, joiner, roster::qr::Kind::committed), deadline, 100) ==
          opentrail::persistence::GroupQrReceiptError::none);
    g.platform.successors_ready = false;
    CHECK(waiting.reconcile(receipts2, 0) == 0 && waiting.pending() && waiting.last() == Status::unavailable);
    g.platform.successors_ready = true;
    CHECK(waiting.reconcile(receipts2, GroupQrMemberRecovery::kRetryMs) == 1 && !waiting.pending());
}

// F8 step 2e: Join Progress. These byte vectors are shared with the app's
// protocol test (CompanionGroupJoinProgressTest).
void join_progress_reports_the_board_step() {
    const Bytes command{'O', 'T', 'G', 'C', 1, 8, 0, 0};
    const Bytes code_review{'O', 'T', 'G', 'C', 1, 8, 0, 0, 3, 1, 0, 0, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11};
    const Bytes nothing{'O', 'T', 'G', 'C', 1, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    const Bytes unavailable{'O', 'T', 'G', 'C', 1, 8, 1, 0};
    std::array<std::uint8_t, kConfigurationPayloadBytes> out{};

    const auto encoded = encode_group_configuration_command({Operation::join_progress}, out.data(), out.size());
    CHECK(encoded.encoded() && Bytes(out.begin(), out.begin() + encoded.encoded_bytes) == command);
    const auto decoded = decode_group_configuration_command(command.data(), command.size());
    CHECK(decoded.decoded() && decoded.value.operation == Operation::join_progress);
    auto longer = command;
    longer.push_back(0);
    CHECK(!decode_group_configuration_command(longer.data(), longer.size()).decoded());
    GroupConfigurationCommand dirty{Operation::join_progress};
    dirty.location_rule = 1;
    CHECK(!encode_group_configuration_command(dirty, out.data(), out.size()).encoded());

    GroupConfigurationResult result{Operation::join_progress, Status::ok};
    result.progress = {GroupJoinStep::review_code, GroupJoinSide::joiner, 0x1122334455667788ULL};
    auto r = encode_group_configuration_result(result, out.data(), out.size());
    CHECK(r.encoded() && Bytes(out.begin(), out.begin() + r.encoded_bytes) == code_review);
    auto back = decode_group_configuration_result(code_review.data(), code_review.size());
    CHECK(back.decoded() && back.value.progress == result.progress && back.value.status == Status::ok);
    result.progress = {};
    r = encode_group_configuration_result(result, out.data(), out.size());
    CHECK(r.encoded() && Bytes(out.begin(), out.begin() + r.encoded_bytes) == nothing);
    result.status = Status::unavailable;
    r = encode_group_configuration_result(result, out.data(), out.size());
    CHECK(r.encoded() && Bytes(out.begin(), out.begin() + r.encoded_bytes) == unavailable);
    back = decode_group_configuration_result(unavailable.data(), unavailable.size());
    CHECK(back.decoded() && back.value.status == Status::unavailable && back.value.progress == GroupJoinProgress{});

    // Malformed results are refused both ways.
    for (const auto& bad : std::vector<GroupJoinProgress>{
             {GroupJoinStep::waiting, GroupJoinSide::none, 5},
             {GroupJoinStep::waiting, GroupJoinSide::admin, 0},
             {GroupJoinStep::none, GroupJoinSide::admin, 0},
             {GroupJoinStep::none, GroupJoinSide::none, 5},
             {static_cast<GroupJoinStep>(11), GroupJoinSide::admin, 5},
             {GroupJoinStep::joined, static_cast<GroupJoinSide>(3), 5}}) {
        GroupConfigurationResult bad_result{Operation::join_progress, Status::ok};
        bad_result.progress = bad;
        CHECK(!encode_group_configuration_result(bad_result, out.data(), out.size()).encoded());
    }
    // D-353: a join ended because the boards are outside each other's window
    // names which board to update.
    for (const auto step : {GroupJoinStep::update_this_device, GroupJoinStep::update_other_device}) {
        GroupConfigurationResult ended{Operation::join_progress, Status::ok};
        ended.progress = {step, GroupJoinSide::joiner, 5};
        const auto e = encode_group_configuration_result(ended, out.data(), out.size());
        CHECK(e.encoded());
        const auto d = decode_group_configuration_result(out.data(), e.encoded_bytes);
        CHECK(d.decoded() && d.value.progress == ended.progress);
    }
    for (const std::size_t at : {8u, 9u, 10u, 11u}) {
        auto changed = code_review;
        changed[at] = at == 8 ? 11 : at == 9 ? 3 : 1;
        CHECK(!decode_group_configuration_result(changed.data(), changed.size()).decoded());
    }
    auto shorter = code_review;
    shorter.pop_back();
    CHECK(!decode_group_configuration_result(shorter.data(), shorter.size()).decoded());
    GroupConfigurationResult with_progress{Operation::join_progress, Status::refused};
    with_progress.progress = {GroupJoinStep::waiting, GroupJoinSide::admin, 5};
    CHECK(!encode_group_configuration_result(with_progress, out.data(), out.size()).encoded());

    // The owner answers from the board's join runtime, and writes nothing.
    Fixture f;
    f.platform.progress = {GroupJoinStep::waiting_peer, GroupJoinSide::admin, 42};
    const auto commits = f.rosters.commit_attempts;
    const auto answered = f.execute(f.owner, {Operation::join_progress});
    CHECK(answered.status == Status::ok && answered.progress == f.platform.progress);
    CHECK(f.rosters.commit_attempts == commits);
    f.platform.ready = false;
    CHECK(f.execute(f.owner, {Operation::join_progress}).status == Status::unavailable);
}

// D-179: Stop Trust wipes the group's pair keys after distrust is durable.
void stop_trust_wipes_group_pair_keys() {
    Fixture f;
    const auto created = f.create(f.owner);
    CHECK(created.status == Status::ok && f.platform.wiped.empty());
    GroupConfigurationCommand stop{Operation::stop_trust, 0, created.scope};
    CHECK(f.execute(f.owner, stop).status == Status::ok);
    CHECK(f.platform.wiped == std::vector<std::uint64_t>{created.scope.group_id});
    Fixture g;
    const auto other = g.create(g.owner);
    g.platform.wipe_ok = false;
    GroupConfigurationCommand stop_other{Operation::stop_trust, 0, other.scope};
    CHECK(g.execute(g.owner, stop_other).status == Status::uncertain);  // distrusted, keys not confirmed gone
    CHECK(g.platform.wiped.size() == 1);
}

void invite_codec_round_trips_and_rejects_bad_sizes() {
    std::array<std::uint8_t, kConfigurationPayloadBytes> out{};
    GroupConfigurationScope scope{};
    scope.admin = {1};
    scope.group_id = 3;
    scope.roster_digest = {4};
    const auto invite = invite_command(scope, std::string(kConfigurationInviteLabelBytes, 'a'));
    const auto encoded = encode_group_configuration_command(invite, out.data(), out.size());
    CHECK(encoded.encoded() && encoded.encoded_bytes == kConfigurationPayloadBytes);
    const auto decoded = decode_group_configuration_command(out.data(), encoded.encoded_bytes);
    CHECK(decoded.decoded() && decoded.value.scope == scope && decoded.value.label == invite.label);
    CHECK(!decode_group_configuration_command(out.data(), encoded.encoded_bytes - 1).decoded());
    CHECK(!encode_group_configuration_command(invite_command(scope, ""), out.data(), out.size()).encoded());
    CHECK(!encode_group_configuration_command(invite_command({}, "x"), out.data(), out.size()).encoded());

    std::array<std::uint8_t, 16> id{7};
    const auto read = encode_group_configuration_command(read_invite_command(id, 96), out.data(), out.size());
    CHECK(read.encoded() && read.encoded_bytes == 26);
    CHECK(decode_group_configuration_command(out.data(), 26).value.invite.offset == 96);
    CHECK(!encode_group_configuration_command(read_invite_command({}, 0), out.data(), out.size()).encoded());
    CHECK(!encode_group_configuration_command(read_invite_command(id, 42), out.data(), out.size()).encoded());

    Bytes wire(kConfigurationInviteBytes, 0x33);
    const auto last = join_command(wire, 192);
    const auto join = encode_group_configuration_command(last, out.data(), out.size());
    CHECK(join.encoded() && join.encoded_bytes == 12 + 95);
    const auto join_back = decode_group_configuration_command(out.data(), join.encoded_bytes);
    CHECK(join_back.decoded() && join_back.value.invite.size == 95 && join_back.value.invite.bytes[94] == 0x33);
    CHECK(!decode_group_configuration_command(out.data(), join.encoded_bytes + 1).decoded());
    Bytes small(kConfigurationInviteMinimumBytes - 1, 1);
    CHECK(!encode_group_configuration_command(join_command(small, 0), out.data(), out.size()).encoded());

    GroupConfigurationResult final_join{Operation::join, Status::ok, scope};
    final_join.invite.offset = 192;
    final_join.invite.total_bytes = kConfigurationInviteBytes;
    final_join.invite.invite_id = id;
    const auto result = encode_group_configuration_result(final_join, out.data(), out.size());
    CHECK(result.encoded() && result.encoded_bytes == 100);
    const auto result_back = decode_group_configuration_result(out.data(), result.encoded_bytes);
    CHECK(result_back.decoded() && result_back.value.scope == scope && result_back.value.invite.invite_id == id);
    GroupConfigurationResult middle{Operation::join, Status::ok};
    middle.invite.offset = 96;
    middle.invite.total_bytes = kConfigurationInviteBytes;
    CHECK(encode_group_configuration_result(middle, out.data(), out.size()).encoded_bytes == 12);
    middle.invite.invite_id = id;  // an ID before the last page is malformed
    CHECK(!encode_group_configuration_result(middle, out.data(), out.size()).encoded());
    GroupConfigurationResult failed{Operation::invite, Status::stale};
    CHECK(encode_group_configuration_result(failed, out.data(), out.size()).encoded_bytes == 8);
    failed.status = Status::missing;
    CHECK(!encode_group_configuration_result(failed, out.data(), out.size()).encoded());
    failed = {Operation::invite, Status::refused, scope};
    CHECK(!encode_group_configuration_result(failed, out.data(), out.size()).encoded());
}
} // namespace

// F8 member messages: the joiner board keeps the roster its admin sends.
void member_roster_from_admin() {
    Fixture admin;
    const auto created = admin.create(admin.owner);
    CHECK(created.status == Status::ok);
    const auto group = created.scope.group_id;
    std::array<std::uint8_t, roster::kMaximumRosterBytes> v1{};
    const auto v1_size = admin.owner.messaging_signed_roster(group, v1.data(), v1.size());
    CHECK(v1_size != 0 && admin.owner.messaging_owns_group(group));
    // I-424: the groups this board holds (any state).
    std::array<std::uint64_t, kConfigurationGroupSlots> held_ids{};
    std::size_t held_count = 9;
    CHECK(admin.owner.messaging_held_groups(held_ids, held_count) && held_count == 1 && held_ids[0] == group);

    const auto d = issued_descriptor(admin, created.scope);
    const roster::PublicKey joiner_key{9, 9, 9};
    std::array<std::uint8_t, roster::kMaximumRosterBytes> v2{};
    std::size_t v2_size = 0;
    CHECK(admin.owner.add_qr_join_member(d, joiner_key, "Member 2", v2.data(), v2.size(), v2_size) == Status::ok);
    std::array<std::uint8_t, roster::kMaximumRosterBytes> sent{};
    CHECK(admin.owner.messaging_signed_roster(group, sent.data(), sent.size()) == v2_size &&
          std::equal(v2.begin(), v2.begin() + v2_size, sent.begin()));

    Fixture joiner;
    joiner.platform.signer.key = joiner_key;
    const auto admin_key = admin.platform.signer.key;
    // Version 1 does not list the joiner: refused, and nothing is written.
    const auto writes = joiner.rosters.commit_attempts;
    CHECK(!joiner.owner.offer_member_roster(group, admin_key, v1.data(), v1_size));
    CHECK(joiner.rosters.commit_attempts == writes && !joiner.owner.messaging_owns_group(group));
    // A damaged roster or another admin's key: refused before any slot.
    auto damaged = v2;
    damaged[10] ^= 1;
    CHECK(!joiner.owner.offer_member_roster(group, admin_key, damaged.data(), v2_size));
    CHECK(!joiner.owner.offer_member_roster(group, roster::PublicKey{7, 7}, v2.data(), v2_size));
    CHECK(!joiner.owner.offer_member_roster(group + 1, admin_key, v2.data(), v2_size));
    CHECK(!joiner.owner.offer_member_roster(group, joiner_key, v2.data(), v2_size));
    CHECK(joiner.rosters.commit_attempts == writes);
    // No group index yet: not known, so the board frees no pair-key place.
    CHECK(!joiner.owner.messaging_held_groups(held_ids, held_count) && held_count == 0);

    CHECK(joiner.owner.offer_member_roster(group, admin_key, v2.data(), v2_size));
    CHECK(joiner.owner.messaging_held_groups(held_ids, held_count) && held_count == 1 && held_ids[0] == group);
    roster::Roster held{};
    roster::Digest digest{};
    bool owned = true;
    bool ended = false;
    CHECK(joiner.owner.messaging_roster(group, held, digest, owned, ended));
    CHECK(!owned && held.version == 2 && held.member_count == 2 && held.members[1].key == joiner_key);
    CHECK(!joiner.owner.messaging_owns_group(group));
    CHECK(joiner.owner.messaging_signed_roster(group, sent.data(), sent.size()) == 0);
    roster::Roster admin_view{};
    roster::Digest admin_digest{};
    CHECK(admin.owner.messaging_roster(group, admin_view, admin_digest, owned, ended) && owned &&
          admin_digest == digest && admin_view.version == 2);
    // The same roster again is a duplicate; an older one is refused.
    CHECK(joiner.owner.offer_member_roster(group, admin_key, v2.data(), v2_size));
    // The phone on the joiner reads the same roster through Read Roster.
    const auto first = joiner.execute(joiner.owner, read_roster(0));
    CHECK(first.status == Status::ok && first.scope.group_id == group && first.fragment.total_bytes == v2_size);
    // After a restart the joiner still holds it.
    ConfigurationGroupOwner rebooted{joiner.authority, joiner.rosters, joiner.catalog, joiner.joins, joiner.crypto,
                                     joiner.platform};
    CHECK(rebooted.messaging_roster(group, held, digest, owned, ended) && held.version == 2);
    // Stop Trust on the joiner: no roster for messaging, later offers refused.
    CHECK(joiner.execute(joiner.owner, {Operation::stop_trust, 0, first.scope}).status == Status::ok);
    CHECK(!joiner.owner.messaging_roster(group, held, digest, owned, ended));
    CHECK(!joiner.owner.offer_member_roster(group, admin_key, v2.data(), v2_size));
}

// Operations 10 to 12 go to the board's messenger, after the session check.
void member_message_operations_reach_the_platform() {
    Fixture f;
    GroupConfigurationCommand send{Operation::send_group_text};
    send.text.group_id = 11;
    send.text.size = 2;
    send.text.bytes[0] = 'h';
    send.text.bytes[1] = 'i';
    f.platform.message_result = {Operation::send_group_text, Status::ok};
    f.platform.message_result.delivery = {11, 1, 1, 0, 0, 0};
    const auto result = f.execute(f.owner, send);
    CHECK(result.status == Status::ok && result.delivery.number == 1 && f.platform.message_commands == 1);
    CHECK(f.platform.last_message_command.text == send.text);
    // A stale session never reaches the messenger.
    f.authority.state.now_ms += DeviceNameOwner::admission_lifetime_ms + 1;
    CHECK(f.owner.execute(f.session, send, 100).status == Status::refused && f.platform.message_commands == 1);
}

void member_message_codec_round_trips() {
    std::array<std::uint8_t, kConfigurationPayloadBytes> wire{};
    GroupConfigurationCommand send{Operation::send_group_text};
    send.text.group_id = 0x0102030405060708ULL;
    send.text.size = 80;
    send.text.bytes.fill('x');
    auto encoded = encode_group_configuration_command(send, wire.data(), wire.size());
    CHECK(encoded.error == ConfigurationCodecError::none && encoded.encoded_bytes == 8 + 9 + 80);
    auto decoded = decode_group_configuration_command(wire.data(), encoded.encoded_bytes);
    CHECK(decoded.error == ConfigurationCodecError::none && decoded.value.text == send.text);
    CHECK(decode_group_configuration_command(wire.data(), encoded.encoded_bytes - 1).error !=
          ConfigurationCodecError::none);
    auto empty = send;
    empty.text.size = 0;
    empty.text.bytes = {};
    CHECK(encode_group_configuration_command(empty, wire.data(), wire.size()).error != ConfigurationCodecError::none);
    auto no_group = send;
    no_group.text.group_id = 0;
    CHECK(encode_group_configuration_command(no_group, wire.data(), wire.size()).error !=
          ConfigurationCodecError::none);

    GroupConfigurationCommand read{Operation::read_group_messages};
    read.text.after = 77;
    encoded = encode_group_configuration_command(read, wire.data(), wire.size());
    CHECK(encoded.error == ConfigurationCodecError::none && encoded.encoded_bytes == 12);
    decoded = decode_group_configuration_command(wire.data(), encoded.encoded_bytes);
    CHECK(decoded.error == ConfigurationCodecError::none && decoded.value.text.after == 77);

    GroupConfigurationCommand delivery{Operation::group_delivery};
    delivery.text.group_id = 5;
    delivery.text.number = 9;
    encoded = encode_group_configuration_command(delivery, wire.data(), wire.size());
    CHECK(encoded.error == ConfigurationCodecError::none && encoded.encoded_bytes == 20);
    decoded = decode_group_configuration_command(wire.data(), encoded.encoded_bytes);
    CHECK(decoded.error == ConfigurationCodecError::none && decoded.value.text == delivery.text);
    // I-158: number 0 asks for an ended group's end progress.
    delivery.text.number = 0;
    encoded = encode_group_configuration_command(delivery, wire.data(), wire.size());
    CHECK(encoded.error == ConfigurationCodecError::none && encoded.encoded_bytes == 20);
    decoded = decode_group_configuration_command(wire.data(), encoded.encoded_bytes);
    CHECK(decoded.error == ConfigurationCodecError::none && decoded.value.text.number == 0);
    delivery.text.group_id = 0;
    CHECK(encode_group_configuration_command(delivery, wire.data(), wire.size()).error !=
          ConfigurationCodecError::none);
    delivery.text.group_id = 5;

    GroupConfigurationResult sent{Operation::send_group_text, Status::ok};
    sent.delivery = {5, 9, 2, 0, 0, 1};
    auto out = encode_group_configuration_result(sent, wire.data(), wire.size());
    CHECK(out.error == ConfigurationCodecError::none && out.encoded_bytes == 22);
    auto back = decode_group_configuration_result(wire.data(), out.encoded_bytes);
    CHECK(back.error == ConfigurationCodecError::none && back.value.delivery == sent.delivery);
    auto claimed = sent;
    claimed.delivery.delivered = 1;  // a send result reports no deliveries yet
    CHECK(encode_group_configuration_result(claimed, wire.data(), wire.size()).error !=
          ConfigurationCodecError::none);

    GroupConfigurationResult progress{Operation::group_delivery, Status::ok};
    progress.delivery = {5, 9, 2, 1, 1, 1};
    out = encode_group_configuration_result(progress, wire.data(), wire.size());
    CHECK(out.error == ConfigurationCodecError::none && out.encoded_bytes == 24);
    back = decode_group_configuration_result(wire.data(), out.encoded_bytes);
    CHECK(back.error == ConfigurationCodecError::none && back.value.delivery == progress.delivery);
    // I-158: an end progress answer (number 0): reached 1 of 2, one without a pair.
    GroupConfigurationResult ended{Operation::group_delivery, Status::ok};
    ended.delivery = {5, 0, 2, 1, 0, 1};
    out = encode_group_configuration_result(ended, wire.data(), wire.size());
    CHECK(out.error == ConfigurationCodecError::none && out.encoded_bytes == 24);
    back = decode_group_configuration_result(wire.data(), out.encoded_bytes);
    CHECK(back.error == ConfigurationCodecError::none && back.value.delivery == ended.delivery);
    auto unnumbered = sent;
    unnumbered.delivery.number = 0;  // a sent text always has a number
    CHECK(encode_group_configuration_result(unnumbered, wire.data(), wire.size()).error !=
          ConfigurationCodecError::none);
    auto over = progress;
    over.delivery.delivered = 2;  // delivered + failed above total
    CHECK(encode_group_configuration_result(over, wire.data(), wire.size()).error !=
          ConfigurationCodecError::none);

    GroupConfigurationResult message{Operation::read_group_messages, Status::ok};
    auto& m = message.message;
    m.boot = 0xa1b2c3d4;
    m.serial = 3;
    m.group_id = 5;
    m.sender = {1, 2, 3, 4, 5, 6, 7, 8};
    m.number = 33;
    m.conflict = true;
    m.missing_before = 2;
    m.size = 3;
    m.bytes[0] = 'a';
    m.bytes[1] = 'b';
    m.bytes[2] = 'c';
    out = encode_group_configuration_result(message, wire.data(), wire.size());
    CHECK(out.error == ConfigurationCodecError::none && out.encoded_bytes == 39 + 3);
    back = decode_group_configuration_result(wire.data(), out.encoded_bytes);
    CHECK(back.error == ConfigurationCodecError::none && back.value.message == message.message);
    wire[8 + 4 + 4 + 8 + 8 + 4] = 2;  // conflict flag must be 0 or 1
    CHECK(decode_group_configuration_result(wire.data(), out.encoded_bytes).error != ConfigurationCodecError::none);

    GroupConfigurationResult none{Operation::read_group_messages, Status::missing};
    out = encode_group_configuration_result(none, wire.data(), wire.size());
    CHECK(out.error == ConfigurationCodecError::none && out.encoded_bytes == 8);
    back = decode_group_configuration_result(wire.data(), out.encoded_bytes);
    CHECK(back.error == ConfigurationCodecError::none && back.value.status == Status::missing);
    // Other operations refuse message fields.
    GroupConfigurationCommand discover{Operation::discover};
    discover.text.after = 1;
    CHECK(encode_group_configuration_command(discover, wire.data(), wire.size()).error !=
          ConfigurationCodecError::none);
}

// I-158: Create keeps the group's name and the admin's public name in the signed
// roster; the old 9-byte Create (no name) still works.
GroupConfigurationCommand create_named(std::string_view name, std::uint8_t rule = 1) {
    GroupConfigurationCommand command{Operation::create, rule};
    command.label.size = static_cast<std::uint8_t>(name.size());
    std::copy(name.begin(), name.end(), command.label.bytes.begin());
    return command;
}

roster::Roster read_back(Fixture& f, std::uint8_t slot, const GroupConfigurationScope& scope) {
    const auto bytes = reassemble(f, f.owner, slot, scope, ReadState::active);
    roster::Roster decoded{};
    CHECK(roster::decode(bytes.data(), bytes.size(), decoded) == roster::FormatError::none);
    return decoded;
}

void create_keeps_group_name_and_public_names() {
    Fixture f;
    f.platform.alias_name = "Camp lead";
    const std::string_view name{"Lake trip \xE2\x9B\xBA"};
    const auto created = f.execute(f.owner, create_named(name));
    CHECK(created.status == Status::ok);
    auto decoded = read_back(f, 0, created.scope);
    CHECK(decoded.format == roster::kFormatVersion);
    CHECK(std::string_view(reinterpret_cast<const char*>(decoded.label.data()), decoded.label_bytes) == name);
    CHECK(std::string(decoded.members[0].alias.data(), decoded.members[0].alias.data() + decoded.members[0].alias_bytes) ==
          "Camp lead");

    // No public name set: "Admin". No group name: none.
    f.platform.alias_name.clear();
    const auto plain = f.create(f.owner);
    CHECK(plain.status == Status::ok);
    decoded = read_back(f, 1, plain.scope);
    CHECK(decoded.label_bytes == 0);
    CHECK(std::string(decoded.members[0].alias.data(), decoded.members[0].alias.data() + decoded.members[0].alias_bytes) ==
          "Admin");

    // A public name longer than the roster holds is cut at a whole character.
    f.platform.alias_name = std::string(31, 'n') + "\xC3\xAB and more";
    const auto long_name = f.execute(f.owner, create_named("Long"));
    CHECK(long_name.status == Status::ok);
    decoded = read_back(f, 2, long_name.scope);
    CHECK(decoded.members[0].alias_bytes == 31);

    // A group name that is not display text is refused and writes nothing.
    const auto commits = f.rosters.commit_attempts;
    CHECK(f.execute(f.owner, create_named(std::string_view("a\nb"))).status == Status::refused);
    CHECK(f.execute(f.owner, create_named("\xC3")).status == Status::refused);
    CHECK(f.rosters.commit_attempts == commits);

    // The phone command: an optional name after the rule, at most 47 bytes.
    std::array<std::uint8_t, kConfigurationPayloadBytes> wire{};
    const auto encoded = encode_group_configuration_command(create_named(name, 2), wire.data(), wire.size());
    CHECK(encoded.encoded() && encoded.encoded_bytes == 8 + 2 + name.size());
    CHECK(wire[8] == 2 && wire[9] == name.size());
    const auto back = decode_group_configuration_command(wire.data(), encoded.encoded_bytes);
    CHECK(back.decoded() && back.value.operation == Operation::create && back.value.location_rule == 2 &&
          back.value.label == create_named(name, 2).label);
    const auto old = encode_group_configuration_command({Operation::create, 1}, wire.data(), wire.size());
    CHECK(old.encoded() && old.encoded_bytes == 9);
    const auto old_back = decode_group_configuration_command(wire.data(), 9);
    CHECK(old_back.decoded() && old_back.value.label == GroupConfigurationLabel{});
    std::array<std::uint8_t, 11> zero_name{'O', 'T', 'G', 'C', 1, 2, 0, 0, 1, 0, 'x'};
    CHECK(!decode_group_configuration_command(zero_name.data(), zero_name.size()).decoded());
    std::array<std::uint8_t, 11> short_name{'O', 'T', 'G', 'C', 1, 2, 0, 0, 1, 2, 'x'};
    CHECK(!decode_group_configuration_command(short_name.data(), short_name.size()).decoded());
    auto too_long = create_named("x");
    too_long.label.size = kConfigurationInviteLabelBytes + 1;
    CHECK(!encode_group_configuration_command(too_long, wire.data(), wire.size()).encoded());
}

// I-158: a joiner's roster name is its own public name unless that is unusable or
// already taken in the group; then "Member N".
void qr_join_member_alias_prefers_public_name() {
    roster::Roster current{};
    CHECK(roster::create_first(7, roster::PublicKey{1}, "Camp lead", roster::LocationRule::off, current));
    std::array<char, roster::kMaximumAliasBytes> alias{};
    std::size_t size = 0;
    const auto named = [&](std::string_view preferred) {
        CHECK(ConfigurationGroupOwner::qr_join_member_alias(current, preferred, alias, size));
        return std::string(alias.data(), size);
    };
    CHECK(named("Robin") == "Robin");
    CHECK(named("") == "Member 2");
    CHECK(named("Camp lead") == "Member 2");               // taken
    CHECK(named(std::string_view("tab\there")) == "Member 2");  // not display text
    CHECK(named(std::string(40, 'r')) == std::string(32, 'r'));
}

// I-158 / D-231: End Group (op 9) on the admin board signs and keeps the "group
// ended" roster; Read Roster reports it as ended; Invite is refused; Stop trust
// (stop resending) still works and wipes the pair keys.
void end_group_keeps_the_ended_roster() {
    Fixture f;
    const auto created = f.execute(f.owner, create_named("Lake"));
    CHECK(created.status == Status::ok);
    GroupConfigurationCommand end{Operation::end_group, 0, created.scope};
    // Not the admin of a group it does not hold; a wrong scope is stale.
    GroupConfigurationCommand wrong = end;
    wrong.scope.roster_digest[0] ^= 1;
    CHECK(f.execute(f.owner, wrong).status == Status::stale);
    f.platform.successors_ready = false;
    CHECK(f.execute(f.owner, end).status == Status::unavailable);
    f.platform.successors_ready = true;
    const auto ended = f.execute(f.owner, end);
    CHECK(ended.status == Status::ok);
    CHECK(ended.scope.admin == created.scope.admin && ended.scope.group_id == created.scope.group_id &&
          ended.scope.roster_digest != created.scope.roster_digest);
    CHECK(roster::ended(f.platform.last_next) && f.platform.last_next.version == 2);
    // Repeating with the ended scope, or resending the same command after a lost
    // answer, gives the same answer; any other scope is stale.
    const auto again = f.execute(f.owner, {Operation::end_group, 0, ended.scope});
    CHECK(again.status == Status::ok && again.scope == ended.scope);
    const auto resent = f.execute(f.owner, end);
    CHECK(resent.status == Status::ok && resent.scope == ended.scope);
    CHECK(f.execute(f.owner, wrong).status == Status::stale);
    CHECK(f.platform.last_next.version == 2);
    // Read Roster shows the ended roster and state.
    const auto bytes = reassemble(f, f.owner, 0, ended.scope, ReadState::ended);
    roster::Roster decoded{};
    CHECK(roster::decode(bytes.data(), bytes.size(), decoded) == roster::FormatError::none);
    CHECK(roster::ended(decoded) && decoded.label_bytes == 4);
    // No invitations into an ended group; pair keys are kept for resending.
    GroupConfigurationCommand invite{Operation::invite, 0, ended.scope};
    invite.label.size = 4;
    std::copy_n("Lake", 4, invite.label.bytes.begin());
    CHECK(f.execute(f.owner, invite).status == Status::refused);
    CHECK(f.platform.wiped.empty());
    // Stop resending early: Stop trust on the ended group.
    const auto stopped = f.execute(f.owner, {Operation::stop_trust, 0, ended.scope});
    CHECK(stopped.status == Status::ok);
    CHECK(f.platform.wiped.size() == 1 && f.platform.wiped[0] == ended.scope.group_id);
    // The phone command and result codecs carry op 9 with a scope.
    std::array<std::uint8_t, kConfigurationPayloadBytes> wire{};
    const auto encoded = encode_group_configuration_command(end, wire.data(), wire.size());
    CHECK(encoded.encoded() && encoded.encoded_bytes == 8 + 72 && wire[5] == 9);
    const auto back = decode_group_configuration_command(wire.data(), encoded.encoded_bytes);
    CHECK(back.decoded() && back.value.operation == Operation::end_group && back.value.scope == end.scope);
    const auto result = encode_group_configuration_result(ended, wire.data(), wire.size());
    CHECK(result.encoded() && result.encoded_bytes == 8 + 72);
    const auto result_back = decode_group_configuration_result(wire.data(), result.encoded_bytes);
    CHECK(result_back.decoded() && result_back.value.scope == ended.scope);
}

// I-159 / D-059: a member's one tap accepting a newer member is stored in its
// durable roster record; anything else is refused and writes nothing.
void accept_member_stores_the_tap() {
    Fixture admin;
    const auto created = admin.create(admin.owner);
    CHECK(created.status == Status::ok);
    const auto group = created.scope.group_id;
    const roster::PublicKey bea{9, 9, 9}, cal{8, 8, 8};
    std::array<std::uint8_t, roster::kMaximumRosterBytes> v2{}, v3{};
    std::size_t v2_size = 0, v3_size = 0;
    const auto d2 = issued_descriptor(admin, created.scope);
    CHECK(admin.owner.add_qr_join_member(d2, bea, "Bea", v2.data(), v2.size(), v2_size) == Status::ok);
    CHECK(admin.owner.revoke_qr_join_invite(d2));
    roster::Roster held{};
    roster::Digest digest{};
    bool owned = false;
    bool ended = false;
    CHECK(admin.owner.messaging_roster(group, held, digest, owned, ended) && owned && held.version == 2);
    auto scope2 = created.scope;
    scope2.roster_digest = digest;
    const auto d3 = issued_descriptor(admin, scope2);
    CHECK(admin.owner.add_qr_join_member(d3, cal, "Cal", v3.data(), v3.size(), v3_size) == Status::ok);
    const auto admin_key = admin.platform.signer.key;

    const auto tap = [&](const roster::PublicKey& member, std::uint64_t in = 0) {
        GroupConfigurationCommand c{Operation::accept_member};
        c.text.group_id = in ? in : group;
        std::copy_n(member.begin(), c.text.member.size(), c.text.member.begin());
        return c;
    };

    // The admin board accepts nobody (its members join through it).
    CHECK(admin.execute(admin.owner, tap(cal)).status == Status::refused);

    Fixture b;
    b.platform.signer.key = bea;
    CHECK(b.owner.offer_member_roster(group, admin_key, v3.data(), v3_size));
    const auto before = b.rosters.commit_attempts;
    CHECK(b.execute(b.owner, tap(cal, group + 1)).status == Status::missing);
    CHECK(b.execute(b.owner, tap(admin_key)).status == Status::refused);   // the admin
    CHECK(b.execute(b.owner, tap(bea)).status == Status::refused);         // itself
    CHECK(b.execute(b.owner, tap(roster::PublicKey{7, 7})).status == Status::refused);  // not listed
    CHECK(b.rosters.commit_attempts == before && b.platform.accepted_groups.empty());
    // A stale session stores nothing.
    auto late = b.authority.state;
    b.authority.state.now_ms += DeviceNameOwner::admission_lifetime_ms + 1;
    CHECK(b.owner.execute(b.session, tap(cal), late.now_ms).status == Status::refused);
    b.authority.state = late;
    CHECK(b.rosters.commit_attempts == before);

    const auto accepted = b.execute(b.owner, tap(cal));
    CHECK(accepted.status == Status::ok && accepted.pairs.group_id == group && accepted.pairs.count == 1 &&
          std::equal(accepted.pairs.entries[0].member.begin(), accepted.pairs.entries[0].member.end(), cal.begin()));
    CHECK(b.platform.accepted_groups == std::vector<std::uint64_t>{group});
    // Kept in the record: a fresh roster owner reads it, and a repeat is idempotent.
    roster::DurableRosterSlot slot{};
    CHECK(roster::DurableGroupRoster::inspect_slot(b.rosters, 0, slot) == roster::DurableRosterError::none);
    opentrail::persistence::GroupPairIndex index(b.catalog, bea);
    CHECK(index.reopen() == opentrail::persistence::GroupPairIndexError::none);
    roster::DurableGroupRoster stored(b.rosters, index, b.crypto, slot.admin, slot.group_id, slot.local,
                                      slot.minimum_version);
    CHECK(stored.reopen() == roster::DurableRosterError::none);
    CHECK(stored.accepted(cal) && !stored.accepted(admin_key));
    CHECK(b.execute(b.owner, tap(cal)).status == Status::ok);

    // Cal (newer) cannot accept Bea (older): Bea's board answers Cal.
    Fixture c;
    c.platform.signer.key = cal;
    CHECK(c.owner.offer_member_roster(group, admin_key, v3.data(), v3_size));
    CHECK(c.execute(c.owner, tap(bea)).status == Status::refused);

    // Group Pairs goes to the board's messenger runtime.
    GroupConfigurationCommand pairs{Operation::group_pairs};
    pairs.text.group_id = group;
    c.platform.message_result = {Operation::group_pairs, Status::ok};
    c.platform.message_result.pairs.group_id = group;
    const auto listed = c.execute(c.owner, pairs);
    CHECK(listed.status == Status::ok && c.platform.last_message_command.operation == Operation::group_pairs);

    // I-618: the admin ends the group. Bea's board, which holds the tap for Cal,
    // still reads it (as ended), takes the resent roster, makes a new group and
    // clears the ended one.
    CHECK(admin.owner.messaging_roster(group, held, digest, owned, ended) && held.version == 3);
    auto scope3 = created.scope;
    scope3.roster_digest = digest;
    const auto over = admin.execute(admin.owner, {Operation::end_group, 0, scope3});
    CHECK(over.status == Status::ok);
    std::array<std::uint8_t, roster::kMaximumRosterBytes> last{};
    const auto last_size = admin.owner.messaging_signed_roster(group, last.data(), last.size());
    CHECK(last_size != 0);
    CHECK(b.owner.offer_member_roster(group, admin_key, last.data(), last_size));
    const auto shown = reassemble(b, b.owner, 0, over.scope, ReadState::ended);
    CHECK(shown.size() == last_size && std::equal(shown.begin(), shown.end(), last.begin()));
    CHECK(b.owner.offer_member_roster(group, admin_key, last.data(), last_size));
    CHECK(b.create(b.owner).status == Status::ok);
    CHECK(b.execute(b.owner, {Operation::forget_group, 0, over.scope}).status == Status::ok);
    CHECK(!b.owner.messaging_owns_group(group));
}

void pair_codec_round_trips() {
    std::array<std::uint8_t, kConfigurationPayloadBytes> wire{};
    GroupConfigurationCommand accept{Operation::accept_member};
    accept.text.group_id = 0x0102030405060708ULL;
    accept.text.member = {1, 2, 3, 4, 5, 6, 7, 8};
    auto encoded = encode_group_configuration_command(accept, wire.data(), wire.size());
    CHECK(encoded.error == ConfigurationCodecError::none && encoded.encoded_bytes == 24);
    auto decoded = decode_group_configuration_command(wire.data(), encoded.encoded_bytes);
    CHECK(decoded.error == ConfigurationCodecError::none && decoded.value.text == accept.text);
    CHECK(decode_group_configuration_command(wire.data(), 23).error != ConfigurationCodecError::none);
    auto nobody = accept;
    nobody.text.member = {};
    CHECK(encode_group_configuration_command(nobody, wire.data(), wire.size()).error != ConfigurationCodecError::none);

    GroupConfigurationCommand pairs{Operation::group_pairs};
    pairs.text.group_id = 5;
    encoded = encode_group_configuration_command(pairs, wire.data(), wire.size());
    CHECK(encoded.error == ConfigurationCodecError::none && encoded.encoded_bytes == 16);
    decoded = decode_group_configuration_command(wire.data(), encoded.encoded_bytes);
    CHECK(decoded.error == ConfigurationCodecError::none && decoded.value.text == pairs.text);
    auto with_member = pairs;
    with_member.text.member[0] = 1;
    CHECK(encode_group_configuration_command(with_member, wire.data(), wire.size()).error !=
          ConfigurationCodecError::none);
    // Older operations refuse a member tag.
    GroupConfigurationCommand delivery{Operation::group_delivery};
    delivery.text.group_id = 5;
    delivery.text.number = 9;
    delivery.text.member[0] = 1;
    CHECK(encode_group_configuration_command(delivery, wire.data(), wire.size()).error !=
          ConfigurationCodecError::none);

    GroupConfigurationResult stored{Operation::accept_member, Status::ok};
    stored.pairs.group_id = 5;
    stored.pairs.count = 1;
    stored.pairs.entries[0].member = {1, 2, 3, 4, 5, 6, 7, 8};
    auto out = encode_group_configuration_result(stored, wire.data(), wire.size());
    CHECK(out.error == ConfigurationCodecError::none && out.encoded_bytes == 24);
    auto back = decode_group_configuration_result(wire.data(), out.encoded_bytes);
    CHECK(back.error == ConfigurationCodecError::none && back.value.pairs == stored.pairs);

    GroupConfigurationResult listed{Operation::group_pairs, Status::ok};
    listed.pairs.group_id = 5;
    listed.pairs.count = 5;
    for (std::uint8_t i = 0; i < 5; ++i)
        listed.pairs.entries[i] = {{static_cast<std::uint8_t>(i + 1), 9, 9, 9, 9, 9, 9, 9},
                                   static_cast<GroupPairState>(i + 1)};
    out = encode_group_configuration_result(listed, wire.data(), wire.size());
    CHECK(out.error == ConfigurationCodecError::none && out.encoded_bytes == 8 + 9 + 5 * 9);
    back = decode_group_configuration_result(wire.data(), out.encoded_bytes);
    CHECK(back.error == ConfigurationCodecError::none && back.value.pairs == listed.pairs);
    wire[8 + 9 + 8] = 6;  // state above failed
    CHECK(decode_group_configuration_result(wire.data(), out.encoded_bytes).error != ConfigurationCodecError::none);
    auto six = listed;
    six.pairs.count = 6;
    CHECK(encode_group_configuration_result(six, wire.data(), wire.size()).error != ConfigurationCodecError::none);
    GroupConfigurationResult empty{Operation::group_pairs, Status::ok};
    empty.pairs.group_id = 5;
    out = encode_group_configuration_result(empty, wire.data(), wire.size());
    CHECK(out.error == ConfigurationCodecError::none && out.encoded_bytes == 17);
    // D-377 part 3: Group Coming, the same layout with a count per member.
    GroupConfigurationCommand coming_command{Operation::group_coming};
    coming_command.text.group_id = 5;
    encoded = encode_group_configuration_command(coming_command, wire.data(), wire.size());
    CHECK(encoded.error == ConfigurationCodecError::none && encoded.encoded_bytes == 16);
    decoded = decode_group_configuration_command(wire.data(), encoded.encoded_bytes);
    CHECK(decoded.error == ConfigurationCodecError::none && decoded.value.operation == Operation::group_coming &&
          decoded.value.text == coming_command.text);
    GroupConfigurationResult coming{Operation::group_coming, Status::ok};
    coming.pairs.group_id = 5;
    coming.pairs.count = 2;
    coming.pairs.entries[0].member = {1, 9, 9, 9, 9, 9, 9, 9};
    coming.pairs.entries[0].coming = 3;
    coming.pairs.entries[1].member = {2, 9, 9, 9, 9, 9, 9, 9};
    coming.pairs.entries[1].coming = 255;
    out = encode_group_configuration_result(coming, wire.data(), wire.size());
    CHECK(out.error == ConfigurationCodecError::none && out.encoded_bytes == 8 + 9 + 2 * 9 &&
          wire[8 + 9 + 8] == 3 && wire[8 + 9 + 9 + 8] == 255);
    back = decode_group_configuration_result(wire.data(), out.encoded_bytes);
    CHECK(back.error == ConfigurationCodecError::none && back.value.pairs == coming.pairs);
    auto coming_with_state = coming;
    coming_with_state.pairs.entries[0].state = GroupPairState::connected;
    CHECK(encode_group_configuration_result(coming_with_state, wire.data(), wire.size()).error !=
          ConfigurationCodecError::none);
    auto pairs_with_count = listed;
    pairs_with_count.pairs.entries[0].coming = 1;
    CHECK(encode_group_configuration_result(pairs_with_count, wire.data(), wire.size()).error !=
          ConfigurationCodecError::none);
    // I-501: Group Admin, the group and one byte.
    GroupConfigurationCommand admin_command{Operation::group_admin};
    admin_command.text.group_id = 5;
    encoded = encode_group_configuration_command(admin_command, wire.data(), wire.size());
    CHECK(encoded.error == ConfigurationCodecError::none && encoded.encoded_bytes == 16);
    decoded = decode_group_configuration_command(wire.data(), encoded.encoded_bytes);
    CHECK(decoded.error == ConfigurationCodecError::none && decoded.value.operation == Operation::group_admin &&
          decoded.value.text == admin_command.text);
    GroupConfigurationResult role{Operation::group_admin, Status::ok};
    role.pairs.group_id = 5;
    for (const bool is_admin : {false, true}) {
        role.pairs.admin = is_admin;
        out = encode_group_configuration_result(role, wire.data(), wire.size());
        CHECK(out.error == ConfigurationCodecError::none && out.encoded_bytes == 17 && wire[16] == (is_admin ? 1 : 0));
        back = decode_group_configuration_result(wire.data(), out.encoded_bytes);
        CHECK(back.error == ConfigurationCodecError::none && back.value.pairs == role.pairs);
    }
    wire[16] = 2;
    CHECK(decode_group_configuration_result(wire.data(), 17).error != ConfigurationCodecError::none);
    CHECK(decode_group_configuration_result(wire.data(), 16).error != ConfigurationCodecError::none);
    role.pairs.count = 1;
    CHECK(encode_group_configuration_result(role, wire.data(), wire.size()).error != ConfigurationCodecError::none);
    auto pairs_with_admin = listed;
    pairs_with_admin.pairs.admin = true;
    CHECK(encode_group_configuration_result(pairs_with_admin, wire.data(), wire.size()).error !=
          ConfigurationCodecError::none);
    // Pair fields on other results are refused.
    GroupConfigurationResult sent{Operation::send_group_text, Status::ok};
    sent.delivery = {5, 9, 2, 0, 0, 1};
    sent.pairs.group_id = 5;
    CHECK(encode_group_configuration_result(sent, wire.data(), wire.size()).error != ConfigurationCodecError::none);
}

// ---- I-199 / D-307: Forget a group gone from this board and free its place ----

GroupConfigurationCommand forget_command(const GroupConfigurationScope& scope) {
    return {Operation::forget_group, 0, scope};
}

void forget_frees_the_place_of_a_removed_group() {
    Fixture f;
    f.platform.ids = {11, 22, 33, 44, 55};
    std::vector<GroupConfigurationScope> scopes;
    for (int i = 0; i < 4; ++i) {
        const auto created = f.create(f.owner);
        CHECK(created.status == Status::ok);
        scopes.push_back(created.scope);
    }
    const auto ids_used = f.platform.next_id;
    CHECK(f.create(f.owner).status == Status::refused && f.platform.next_id == ids_used);  // four places, all held

    // Only a group gone from this board is forgotten, and only by its exact scope.
    const auto writes = f.rosters.commit_attempts + f.catalog.commit_attempts;
    CHECK(f.execute(f.owner, forget_command(scopes[0])).status == Status::refused);
    CHECK(f.execute(f.owner, {Operation::stop_trust, 0, scopes[0]}).status == Status::ok);
    auto wrong = scopes[0];
    wrong.roster_digest.front() ^= 1;
    CHECK(f.execute(f.owner, forget_command(wrong)).status == Status::stale);
    CHECK(f.rosters.erases == 0 && f.rosters.commit_attempts + f.catalog.commit_attempts == writes + 1);

    f.platform.wiped.clear();
    const auto forgotten = f.execute(f.owner, forget_command(scopes[0]));
    CHECK(forgotten.status == Status::ok && forgotten.scope == scopes[0]);
    CHECK(f.platform.wiped == std::vector<std::uint64_t>{11});
    // I-160: its message records go, the sender numbers too (this board was its administrator).
    CHECK((f.platform.freed == std::vector<std::pair<std::uint64_t, bool>>{{11, true}}));
    CHECK(f.rosters.erases == 1 && !f.rosters.records.count("g0") && f.rosters.records.size() == 3);
    CHECK(f.execute(f.owner, read_roster(0)).status == Status::missing);
    // A repeat after a lost answer is ok and writes nothing.
    const auto commits = f.rosters.commit_attempts + f.catalog.commit_attempts;
    CHECK(f.execute(f.owner, forget_command(scopes[0])).status == Status::ok);
    CHECK(f.rosters.commit_attempts + f.catalog.commit_attempts == commits && f.rosters.erases == 1);

    // The place is free again, in the roster records and in the pair index, also after a restart.
    ConfigurationGroupOwner rebooted{f.authority, f.rosters, f.catalog, f.joins, f.crypto, f.platform};
    const auto created = f.create(rebooted);
    CHECK(created.status == Status::ok && created.scope.group_id == 55);
    CHECK(f.execute(rebooted, read_roster(0)).status == Status::ok);
    for (std::uint8_t slot = 1; slot < 4; ++slot)
        CHECK(reassemble(f, rebooted, slot, scopes[slot], ReadState::active).size() != 0);
}

void forget_cut_after_the_erase_frees_the_place_later() {
    for (const auto cut : {MemoryStore::Cut::before_commit, MemoryStore::Cut::after_commit}) {
        Fixture f;
        f.platform.ids = {11, 22, 33, 44, 55};
        std::vector<GroupConfigurationScope> scopes;
        for (int i = 0; i < 4; ++i) scopes.push_back(f.create(f.owner).scope);
        CHECK(f.execute(f.owner, {Operation::stop_trust, 0, scopes[1]}).status == Status::ok);
        // The roster record is erased; the pair index save is cut.
        f.catalog.cut_at = f.catalog.commit_attempts + 1;
        f.catalog.cut = cut;
        CHECK(f.execute(f.owner, forget_command(scopes[1])).status == Status::uncertain);
        CHECK(!f.rosters.records.count("g1"));
        f.catalog.reboot();
        ConfigurationGroupOwner rebooted{f.authority, f.rosters, f.catalog, f.joins, f.crypto, f.platform};
        CHECK(f.execute(rebooted, read_roster(1)).status == Status::missing);
        // The next Create frees the place the cut left, then takes it.
        const auto created = f.create(rebooted);
        CHECK(created.status == Status::ok && created.scope.group_id == 55);
    }
}

void forget_keeps_message_numbers_and_a_rejoin_continues_them() {
    Fixture admin;
    const auto created = admin.create(admin.owner);
    const auto group = created.scope.group_id;
    const auto d = issued_descriptor(admin, created.scope);
    const roster::PublicKey joiner_key{9, 9, 9};
    std::array<std::uint8_t, roster::kMaximumRosterBytes> v2{};
    std::size_t v2_size = 0;
    CHECK(admin.owner.add_qr_join_member(d, joiner_key, "Member 2", v2.data(), v2.size(), v2_size) == Status::ok);

    Fixture joiner;
    joiner.platform.signer.key = joiner_key;
    const auto admin_key = admin.platform.signer.key;
    CHECK(joiner.owner.offer_member_roster(group, admin_key, v2.data(), v2_size));
    // The joiner sends three texts in the group: numbers 1 to 3, kept in their own store.
    MemoryStore numbers{"ot_group_num"};
    const roster::GroupName name{admin_key, group};
    {
        opentrail::delivery::GroupMessageNumbers sender(numbers, name, joiner_key);
        CHECK(sender.initialize() == opentrail::delivery::GroupMessageNumberError::none);
        for (std::uint32_t expected = 1; expected <= 3; ++expected) CHECK(sender.next().number == expected);
    }
    const auto kept = numbers.records;

    const auto scope = joiner.execute(joiner.owner, read_roster(0)).scope;
    CHECK(joiner.execute(joiner.owner, {Operation::stop_trust, 0, scope}).status == Status::ok);
    CHECK(joiner.execute(joiner.owner, forget_command(scope)).status == Status::ok);
    CHECK(joiner.rosters.records.empty());
    CHECK(numbers.records == kept);  // Forget never touches the message records.

    // Joining the same group again: the roster comes back, and the numbers go on from 4.
    CHECK(joiner.owner.offer_member_roster(group, admin_key, v2.data(), v2_size));
    roster::Roster held{};
    roster::Digest digest{};
    bool owned = true;
    bool ended = false;
    CHECK(joiner.owner.messaging_roster(group, held, digest, owned, ended) && held.version == 2);
    opentrail::delivery::GroupMessageNumbers after(numbers, name, joiner_key);
    CHECK(after.initialize() == opentrail::delivery::GroupMessageNumberError::none);
    CHECK(after.next().number == 4);
}

void a_group_this_board_was_removed_from_shows_removed_and_is_forgotten() {
    Fixture admin;
    const auto created = admin.create(admin.owner);
    const auto group = created.scope.group_id;
    const auto d = issued_descriptor(admin, created.scope);
    const roster::PublicKey joiner_key{9, 9, 9};
    std::array<std::uint8_t, roster::kMaximumRosterBytes> v2{};
    std::size_t v2_size = 0;
    CHECK(admin.owner.add_qr_join_member(d, joiner_key, "Member 2", v2.data(), v2.size(), v2_size) == Status::ok);
    Fixture joiner;
    joiner.platform.signer.key = joiner_key;
    CHECK(joiner.owner.offer_member_roster(group, admin.platform.signer.key, v2.data(), v2_size));

    // The admin removes the joiner: roster 3 without it.
    roster::Roster current{}, next{};
    CHECK(roster::decode(v2.data(), v2_size, current) == roster::FormatError::none);
    CHECK(roster::remove_member(current, admin.crypto, joiner_key, next) && roster::sign(next, admin.platform.signer));
    std::array<std::uint8_t, roster::kMaximumRosterBytes> v3{};
    const auto v3_size = roster::encode(next, v3.data(), v3.size());
    CHECK(v3_size != 0);
    // I-158: the admin's roster that leaves this board out is kept when it
    // arrives over the radio for a group this board holds.
    CHECK(joiner.owner.offer_member_roster(group, admin.platform.signer.key, v3.data(), v3_size));

    // Read Roster reports it removed (it used to refuse, which failed the phone's whole refresh).
    const auto first = joiner.execute(joiner.owner, read_roster(0));
    CHECK(first.status == Status::ok && first.fragment.state == ReadState::distrusted);
    CHECK(first.scope.group_id == group && first.fragment.total_bytes == v3_size);
    joiner.platform.wiped.clear();
    joiner.platform.freed.clear();
    CHECK(joiner.execute(joiner.owner, forget_command(first.scope)).status == Status::ok);
    // I-160: its receive histories go; a member may be invited back, so its sender numbers stay (I-199).
    CHECK((joiner.platform.freed == std::vector<std::pair<std::uint64_t, bool>>{{group, false}}));
    CHECK(joiner.platform.wiped == std::vector<std::uint64_t>{group});  // its pair keys go too
    CHECK(joiner.rosters.records.empty() && joiner.execute(joiner.owner, read_roster(0)).status == Status::missing);
}

// D-337 (I-425): Leave on a member board goes to the messenger (OK, or
// UNAVAILABLE when it cannot take it); the admin board is refused; a wrong
// scope is stale. On the admin, a member's leave signs roster N+1 without it
// (stored and read back, roster_stored told), once.
void member_leave_and_removal() {
    Fixture admin;
    const auto created = admin.create(admin.owner);
    const auto group = created.scope.group_id;
    const auto d = issued_descriptor(admin, created.scope);
    const roster::PublicKey joiner_key{9, 9, 9};
    std::array<std::uint8_t, roster::kMaximumRosterBytes> v2{};
    std::size_t v2_size = 0;
    CHECK(admin.owner.add_qr_join_member(d, joiner_key, "Member 2", v2.data(), v2.size(), v2_size) == Status::ok);
    Fixture joiner;
    joiner.platform.signer.key = joiner_key;
    CHECK(joiner.owner.offer_member_roster(group, admin.platform.signer.key, v2.data(), v2_size));
    const auto held = joiner.execute(joiner.owner, read_roster(0));
    CHECK(held.status == Status::ok && held.fragment.state == ReadState::active);

    // I-501: each board says whether it administers the group.
    GroupConfigurationCommand who{Operation::group_admin};
    who.text.group_id = group;
    const auto by_admin = admin.execute(admin.owner, who), by_member = joiner.execute(joiner.owner, who);
    CHECK(by_admin.status == Status::ok && by_admin.pairs.group_id == group && by_admin.pairs.admin);
    CHECK(by_member.status == Status::ok && by_member.pairs.group_id == group && !by_member.pairs.admin);
    who.text.group_id = group + 1;
    CHECK(admin.execute(admin.owner, who).status == Status::missing);
    who.text.group_id = group;

    const GroupConfigurationCommand leave{Operation::leave_group, 0, held.scope};
    const auto asked = joiner.execute(joiner.owner, leave);
    CHECK(asked.status == Status::ok && asked.scope == held.scope);
    CHECK(joiner.platform.leaves == std::vector<std::uint64_t>{group});
    joiner.platform.leave_ok = false;
    CHECK(joiner.execute(joiner.owner, leave).status == Status::unavailable);
    auto wrong = held.scope;
    wrong.roster_digest.front() ^= 1;
    CHECK(joiner.execute(joiner.owner, {Operation::leave_group, 0, wrong}).status == Status::stale);
    // The admin cannot leave its own group.
    const auto own = admin.execute(admin.owner, read_roster(0));
    CHECK(admin.execute(admin.owner, {Operation::leave_group, 0, own.scope}).status == Status::refused);
    CHECK(admin.platform.leaves.empty());

    // The admin takes the member off: roster 3, read back, roster_stored told.
    const auto stored_before = admin.platform.stored;
    CHECK(admin.owner.messaging_remove_member(group, joiner_key));
    CHECK(admin.platform.stored == stored_before + 1);
    std::array<std::uint8_t, roster::kMaximumRosterBytes> bytes{};
    const auto size = admin.owner.messaging_signed_roster(group, bytes.data(), bytes.size());
    roster::Roster after{};
    CHECK(size != 0 && roster::decode(bytes.data(), size, after) == roster::FormatError::none);
    CHECK(after.version == 3 && after.member_count == 1 && roster::verify_signature(after, admin.platform.signer.key, admin.crypto));
    // Again: nothing more (already off), no other roster stored.
    CHECK(admin.owner.messaging_remove_member(group, joiner_key) && admin.platform.stored == stored_before + 1);
    // The member board itself cannot remove anyone.
    CHECK(!joiner.owner.messaging_remove_member(group, admin.platform.signer.key));
    // Roster 3 reaches the member: it shows the group removed.
    CHECK(joiner.owner.offer_member_roster(group, admin.platform.signer.key, bytes.data(), size));
    CHECK(joiner.execute(joiner.owner, read_roster(0)).fragment.state == ReadState::distrusted);
    // I-501: also for a group no longer active.
    const auto removed = joiner.execute(joiner.owner, who);
    CHECK(removed.status == Status::ok && !removed.pairs.admin);
}

// I-158 (D-231): the admin ends the group; its board still hands the signed
// "group ended" roster to messaging, the member's board keeps it, both see
// the group as ended for messaging, and the member can clear it.
void end_group_reaches_the_member() {
    Fixture admin;
    const auto created = admin.create(admin.owner);
    const auto group = created.scope.group_id;
    const auto d = issued_descriptor(admin, created.scope);
    const roster::PublicKey joiner_key{9, 9, 9};
    std::array<std::uint8_t, roster::kMaximumRosterBytes> v2{};
    std::size_t v2_size = 0;
    CHECK(admin.owner.add_qr_join_member(d, joiner_key, "Member 2", v2.data(), v2.size(), v2_size) == Status::ok);
    CHECK(admin.owner.revoke_qr_join_invite(d));
    Fixture joiner;
    joiner.platform.signer.key = joiner_key;
    const auto admin_key = admin.platform.signer.key;
    CHECK(joiner.owner.offer_member_roster(group, admin_key, v2.data(), v2_size));

    roster::Roster held{};
    roster::Digest digest{};
    bool owned = false;
    bool ended = true;
    CHECK(admin.owner.messaging_roster(group, held, digest, owned, ended) && owned && !ended);
    auto scope = created.scope;
    scope.roster_digest = digest;
    const auto end = admin.execute(admin.owner, {Operation::end_group, 0, scope});
    CHECK(end.status == Status::ok);
    // The admin board still offers the ended roster to its members.
    CHECK(admin.owner.messaging_roster(group, held, digest, owned, ended) && owned && ended &&
          roster::ended(held) && held.version == 3);
    std::array<std::uint8_t, roster::kMaximumRosterBytes> v3{};
    const auto v3_size = admin.owner.messaging_signed_roster(group, v3.data(), v3.size());
    CHECK(v3_size != 0);

    // A board that never held the group does not take an ended roster as its first.
    Fixture stranger;
    stranger.platform.signer.key = joiner_key;
    const auto writes = stranger.rosters.commit_attempts;
    CHECK(!stranger.owner.offer_member_roster(group, admin_key, v3.data(), v3_size));
    CHECK(stranger.rosters.commit_attempts == writes);
    // Another admin key is refused; the member keeps the real one.
    CHECK(!joiner.owner.offer_member_roster(group, roster::PublicKey{7, 7}, v3.data(), v3_size));
    const auto stored_before = joiner.platform.stored;
    CHECK(joiner.owner.offer_member_roster(group, admin_key, v3.data(), v3_size));
    CHECK(joiner.platform.stored == stored_before + 1);
    CHECK(joiner.owner.offer_member_roster(group, admin_key, v3.data(), v3_size));  // duplicate
    CHECK(joiner.platform.stored == stored_before + 1);
    CHECK(joiner.owner.messaging_roster(group, held, digest, owned, ended) && !owned && ended);
    // The phone reads it as ended, and the member can clear it.
    const auto first = joiner.execute(joiner.owner, read_roster(0));
    CHECK(first.status == Status::ok && first.fragment.state == ReadState::ended);
    joiner.platform.wiped.clear();
    CHECK(joiner.execute(joiner.owner, forget_command(first.scope)).status == Status::ok);
    CHECK(joiner.platform.wiped == std::vector<std::uint64_t>{group});
    CHECK(joiner.execute(joiner.owner, read_roster(0)).status == Status::missing);
    // #485 review: the admin's board sends the ended roster again after the
    // member cleared it. As a first roster it is refused: nothing is written
    // and no place is taken.
    const auto commits = joiner.rosters.commit_attempts;
    const auto stored = joiner.platform.stored;
    CHECK(!joiner.owner.offer_member_roster(group, admin_key, v3.data(), v3_size));
    CHECK(!joiner.owner.offer_member_roster(group, admin_key, v3.data(), v3_size));
    CHECK(joiner.rosters.commit_attempts == commits && joiner.platform.stored == stored);
    CHECK(joiner.rosters.records.empty() && joiner.execute(joiner.owner, read_roster(0)).status == Status::missing);
}

void create_and_join_refuse_when_the_message_records_are_full() {
    Fixture f;
    f.platform.room = GroupRecordsRoom::full;
    const auto refused = f.create(f.owner);
    CHECK(refused.status == Status::records_full && refused.scope == GroupConfigurationScope{});
    CHECK(f.rosters.records.empty() && f.catalog.records.empty());
    CHECK(f.platform.room_asks.size() == 1 && f.platform.room_asks[0].group_id == 11 &&
          f.platform.room_asks[0].admin == f.platform.signer.key && f.platform.room_local == f.platform.signer.key);
    // Stores the board could not read: a storage fault of its own, nothing written.
    f.platform.room = GroupRecordsRoom::unavailable;
    CHECK(f.create(f.owner).status == Status::unavailable && f.rosters.records.empty());
    f.platform.room = GroupRecordsRoom::room;
    CHECK(f.create(f.owner).status == Status::ok);

    JoinPair p;
    p.joiner.platform.room = GroupRecordsRoom::full;
    const auto joined = upload(p.joiner, p.joiner.owner, p.wire);
    CHECK(joined.status == Status::records_full);
    CHECK(p.joiner.joins.records.empty() && !p.joiner.owner.pending_join(p.joiner.authority.state.now_ms));
    CHECK(p.joiner.platform.room_asks.size() == 1 && p.joiner.platform.room_asks[0].group_id == p.scope.group_id &&
          p.joiner.platform.room_asks[0].admin == p.admin.platform.signer.key &&
          p.joiner.platform.room_local == p.joiner.platform.signer.key);
    p.joiner.platform.room = GroupRecordsRoom::unavailable;
    CHECK(upload(p.joiner, p.joiner.owner, p.wire).status == Status::unavailable && p.joiner.joins.records.empty());
    p.joiner.platform.room = GroupRecordsRoom::room;
    CHECK(upload(p.joiner, p.joiner.owner, p.wire).status == Status::ok);
}

// I-199 review: records are claimed lazily (a group's first send, a member's
// pairing), so Create and Join ask for the board's live groups too, not only
// the new one. Groups gone from the board (removed, left, ended) are left out.
void the_records_check_counts_every_live_group() {
    Fixture f;
    f.platform.ids = {11, 22, 33, 44};
    const auto a = f.create(f.owner);
    const auto b = f.create(f.owner);
    const auto c = f.create(f.owner);
    CHECK(a.status == Status::ok && b.status == Status::ok && c.status == Status::ok);
    CHECK(f.execute(f.owner, {Operation::stop_trust, 0, b.scope}).status == Status::ok);
    CHECK(f.create(f.owner).status == Status::ok);
    const auto& asked = f.platform.room_asks;
    CHECK(asked.size() == 3);
    CHECK(asked[0].group_id == 11 && asked[1].group_id == 33 && asked[2].group_id == 44);  // 22 removed: left out
    for (const auto& name : asked) CHECK(name.admin == f.platform.signer.key);
}

void forget_and_records_full_codec() {
    std::array<std::uint8_t, kConfigurationPayloadBytes> out{};
    GroupConfigurationScope scope{};
    scope.admin = {1};
    scope.group_id = 3;
    scope.roster_digest = {4};
    const auto encoded = encode_group_configuration_command(forget_command(scope), out.data(), out.size());
    CHECK(encoded.encoded());
    const auto decoded = decode_group_configuration_command(out.data(), encoded.encoded_bytes);
    CHECK(decoded.decoded() && decoded.value.operation == Operation::forget_group && decoded.value.scope == scope);
    CHECK(!decode_group_configuration_command(out.data(), encoded.encoded_bytes - 1).decoded());
    CHECK(!encode_group_configuration_command(forget_command({}), out.data(), out.size()).encoded());

    const auto ok = encode_group_configuration_result({Operation::forget_group, Status::ok, scope}, out.data(), out.size());
    CHECK(ok.encoded() && decode_group_configuration_result(out.data(), ok.encoded_bytes).value.scope == scope);
    for (const auto operation : {Operation::create, Operation::join}) {
        const auto full = encode_group_configuration_result({operation, Status::records_full}, out.data(), out.size());
        CHECK(full.encoded() && full.encoded_bytes == 8);
        const auto back = decode_group_configuration_result(out.data(), full.encoded_bytes);
        CHECK(back.decoded() && back.value.operation == operation && back.value.status == Status::records_full);
    }
    for (const auto operation : {Operation::forget_group, Operation::stop_trust, Operation::invite})
        CHECK(!encode_group_configuration_result({operation, Status::records_full}, out.data(), out.size()).encoded());
}

// I-550: only the answer to a signature check is remembered, for exactly the
// same bytes, signature and key. A refusal is asked again.
void remembered_signature_answers() {
    TestCrypto checks;
    roster::RememberedRosterCrypto crypto{checks};
    const roster::PublicKey key{1, 2, 3}, other_key{1, 2, 4};
    Bytes message(100, 7);
    const auto good = test_signature(key, message.data(), message.size());
    for (int i = 0; i < 4; ++i) CHECK(crypto.verify(good, message.data(), message.size(), key));
    CHECK(checks.verifies == 1);
    auto bad = good;
    bad.back() ^= 1;
    for (int i = 0; i < 2; ++i) CHECK(!crypto.verify(bad, message.data(), message.size(), key));
    CHECK(!crypto.verify(good, message.data(), message.size(), other_key));
    CHECK(!crypto.verify(good, message.data(), message.size() - 1, key));
    message[50] ^= 1;
    CHECK(!crypto.verify(good, message.data(), message.size(), key));
    CHECK(checks.verifies == 6);
    message[50] ^= 1;
    // More signatures than places: the oldest is checked again, never mixed up.
    for (std::uint8_t i = 0; i < roster::RememberedRosterCrypto::kSignatures; ++i) {
        const Bytes next(20, i);
        CHECK(crypto.verify(test_signature(key, next.data(), next.size()), next.data(), next.size(), key));
    }
    const auto before = checks.verifies;
    CHECK(crypto.verify(good, message.data(), message.size(), key) && checks.verifies == before + 1);

    roster::Fingerprint out{};
    for (int i = 0; i < 3; ++i) CHECK(crypto.fingerprint(key, out) && out == key);
    CHECK(checks.fingerprints == 1);
    for (int i = 0; i < 2; ++i) CHECK(!crypto.fingerprint(checks.refused, out));
    CHECK(checks.fingerprints == 3);
}

// I-550: the pages of one read check the stored roster's signature once, and a
// roster that changed, ended or was damaged is never served from memory.
void roster_pages_check_the_signature_once() {
    Fixture f;
    const auto created = f.create(f.owner);
    CHECK(created.status == Status::ok);
    (void)reassemble(f, f.owner, 0, created.scope, ReadState::active);
    const auto before = f.checks.verifies;
    for (int i = 0; i < 3; ++i) (void)reassemble(f, f.owner, 0, created.scope, ReadState::active);
    CHECK(f.checks.verifies == before);

    // The stored record changed behind the owner: refused, then right again.
    auto& record = f.rosters.records.at("g0");
    const auto kept = record;
    for (const std::size_t at : {kept.size() / 4, kept.size() - 1}) {
        record = kept;
        record[at] ^= 1;
        CHECK(f.execute(f.owner, read_roster(0)).status != Status::ok);
        CHECK(f.execute(f.owner, read_roster(0, 42, ReadState::active, created.scope)).status != Status::ok);
    }
    record = kept;
    CHECK(f.execute(f.owner, read_roster(0)).status == Status::ok);

    // Ended between two pages: the next page of the old read is stale.
    GroupConfigurationCommand end{Operation::end_group, 0, created.scope};
    CHECK(f.execute(f.owner, end).status == Status::ok);
    CHECK(f.execute(f.owner, read_roster(0, 42, ReadState::active, created.scope)).status == Status::stale);
    const auto ended = f.execute(f.owner, read_roster(0));
    CHECK(ended.status == Status::ok && ended.fragment.state == ReadState::ended && ended.scope != created.scope);

    // Gone from storage: missing.
    f.rosters.records.erase("g0");
    CHECK(f.execute(f.owner, read_roster(0)).status == Status::missing);
}

int main() {
    discover_and_create_confirmed_signed_roster();
    bounded_randomness_and_collision();
    distrust_rejects_old_scope_and_keeps_other_group();
    roster_commit_interruption_requires_readback();
    catalog_commit_interruption_requires_reconciliation();
    interrupted_create_keeps_requested_location_rule();
    uncertain_stop_trust_recovers_distrusted_state();
    disconnect_before_mutation_refuses();
    deadline_expiry_before_roster_write_refuses();
    invite_issues_signed_descriptor_for_current_roster();
    invite_refusals();
    join_verifies_and_claims_once();
    join_refusals_write_nothing();
    interrupted_claim_spends_invite_only_if_applied();
    claim_ring_keeps_newest_eight_and_rejects_foreign_record();
    invite_codec_round_trips_and_rejects_bad_sizes();
    qr_join_adds_signed_roster_successor();
    qr_join_successor_refusals();
    stop_trust_wipes_group_pair_keys();
    committed_join_member_is_recovered();
    join_progress_reports_the_board_step();
    member_roster_from_admin();
    end_group_reaches_the_member();
    member_message_operations_reach_the_platform();
    member_message_codec_round_trips();
    create_keeps_group_name_and_public_names();
    qr_join_member_alias_prefers_public_name();
    end_group_keeps_the_ended_roster();
    accept_member_stores_the_tap();
    pair_codec_round_trips();
    forget_frees_the_place_of_a_removed_group();
    forget_cut_after_the_erase_frees_the_place_later();
    forget_keeps_message_numbers_and_a_rejoin_continues_them();
    a_group_this_board_was_removed_from_shows_removed_and_is_forgotten();
    member_leave_and_removal();
    create_and_join_refuse_when_the_message_records_are_full();
    the_records_check_counts_every_live_group();
    forget_and_records_full_codec();
    remembered_signature_answers();
    roster_pages_check_the_signature_once();
    std::cout << "PASS: 40 concrete companion group owner cases\n";
}
