#include "opentrail/companion_location_owner.hpp"

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

using namespace opentrail::companion;
using Rule = opentrail::location::v1::GroupRule;
using Kind = ConfigurationLocationKind;
using Operation = ConfigurationLocationOperation;
using Status = ConfigurationLocationStatus;

void check(bool ok, const char* expression, int line) {
    if (!ok) {
        std::fprintf(stderr, "FAIL at line %d: %s\n", line, expression);
        std::exit(EXIT_FAILURE);
    }
}

#define CHECK(condition) check(static_cast<bool>(condition), #condition, __LINE__)

constexpr DeviceNameContext kContext{17, 23, 31, 1, 41, 47, 53};
constexpr ConfigurationLocationScope kGroup{Kind::group, 0, 101, 2, {5}, {6}};
constexpr ConfigurationLocationScope kDirect{Kind::direct, 0xff, 102, 4};

class Authority final : public DeviceNameAuthoritySource {
public:
    DeviceNameAuthority current() noexcept override { return active; }
    DeviceNameAuthority active{DeviceNamePhase::ready, kContext, 100};
};

class Audiences final : public ConfigurationLocationAudienceSource {
public:
    explicit Audiences(Authority& authority) : authority_(authority) {}

    std::optional<Rule> verified_rule(const ConfigurationLocationScope& scope) noexcept override {
        ++reads;
        authority_.active.now_ms += delay;
        if (lose_ready) authority_.active.phase = DeviceNamePhase::disconnected;
        if (replace_session) ++authority_.active.context.session_nonce;
        if (scope == group && group_active) return group_rule;
        if (scope == kDirect && direct_active) return Rule::off;
        return std::nullopt;
    }
    LocationAudienceState direct_audience(std::uint64_t id) noexcept override {
        return id == kDirect.id ? direct_state : LocationAudienceState::unknown;
    }
    LocationAudienceState group_audience(std::uint64_t id) noexcept override {
        return id == kGroup.id ? group_state : LocationAudienceState::unknown;
    }
    LocationAudienceState direct_state = LocationAudienceState::unknown;
    LocationAudienceState group_state = LocationAudienceState::unknown;

    ConfigurationLocationScope group = kGroup;
    Rule group_rule = Rule::required;
    std::uint64_t delay{};
    unsigned reads{};
    bool group_active = true, direct_active = false, lose_ready = false, replace_session = false;

private:
    Authority& authority_;
};

// D-291 item 1: the kept choices as flash would hold them.
class Storage final : public ConfigurationLocationSharingStorage {
public:
    Load load(std::uint8_t* out, std::size_t size) noexcept override {
        ++loads;
        if (fail_load) return Load::failed;
        if (bytes.empty()) return Load::absent;
        if (size != bytes.size()) return Load::failed;
        std::copy(bytes.begin(), bytes.end(), out);
        return Load::present;
    }
    bool save(const std::uint8_t* data, std::size_t size) noexcept override {
        ++saves;
        if (fail_save) return false;
        bytes.assign(data, data + size);
        return true;
    }
    bool clear() noexcept override {
        ++clears;
        if (fail_clear) return false;
        bytes.clear();
        return true;
    }
    std::vector<std::uint8_t> bytes;
    unsigned loads{}, saves{}, clears{};
    bool fail_load{false}, fail_save{false}, fail_clear{false};
};

// The board's own GNSS fix (D-287).
class Board final : public opentrail::location::v1::BoardFixSource {
public:
    std::optional<opentrail::location::v1::TimedFix> board_fix(std::uint64_t) override { return fix; }
    std::optional<opentrail::location::v1::TimedFix> fix;
};

struct Fixture {
    Authority authority;
    Audiences audiences{authority};
    ConfigurationLocationOwner owner{authority, audiences};
    Storage storage;
    Board board;

    ConfigurationLocationResult submit(Operation operation, std::uint64_t lease = 0,
        const ConfigurationLocationScope& scope = kGroup, std::uint64_t sample = 0,
        std::uint32_t age = 0) {
        const std::int32_t latitude = sample != 0 ? 1001 : 0;
        const std::int32_t longitude = sample != 0 ? -2002 : 0;
        const auto ready = authority.active;
        const auto reply = owner.execute(ready.context, {scope, operation, lease, sample, age, latitude, longitude},
                                         ready.now_ms);
        CHECK(reply.operation == operation);
        CHECK(reply.id == scope.id && reply.generation == scope.generation);
        if (reply.status != Status::ok || (operation != Operation::start && operation != Operation::renew)) {
            CHECK(reply.lease == 0);
        }
        return reply;
    }

    std::uint64_t start(const ConfigurationLocationScope& scope = kGroup) {
        CHECK(submit(Operation::consent, 0, scope).status == Status::ok);
        const auto reply = submit(Operation::start, 0, scope, 1);
        CHECK(reply.status == Status::ok && reply.lease != 0);
        return reply.lease;
    }
};

void ready_and_consent_are_separate_gates() {
    Fixture f;
    f.authority.active.phase = DeviceNamePhase::connected;
    CHECK(f.submit(Operation::consent).status == Status::denied);
    CHECK(f.audiences.reads == 0);
    f.authority.active.phase = DeviceNamePhase::ready;
    CHECK(f.submit(Operation::start, 0, kGroup, 1).status == Status::denied);
    f.audiences.group_rule = Rule::off;
    CHECK(f.submit(Operation::consent).status == Status::denied);
    CHECK(f.submit(Operation::start, 0, kGroup, 1).status == Status::denied);
    f.audiences.group_rule = Rule::required;
    const auto lease = f.start();
    CHECK(f.submit(Operation::start, 0, kGroup, 2).status == Status::denied);
    CHECK(f.submit(Operation::renew, lease + 1).status == Status::denied);
    CHECK(f.submit(Operation::stop, lease + 1).status == Status::denied);
    CHECK(f.submit(Operation::stop, lease).status == Status::ok);
    CHECK(f.submit(Operation::renew, lease).status == Status::denied);
    CHECK(f.submit(Operation::start, 0, kGroup, 1).status == Status::denied);
    const auto resumed = f.submit(Operation::start, 0, kGroup, 2);
    CHECK(resumed.status == Status::ok && resumed.lease != lease);
    CHECK(f.submit(Operation::withdraw).status == Status::ok);
    CHECK(f.submit(Operation::renew, resumed.lease).status == Status::denied);
    CHECK(f.submit(Operation::start, 0, kGroup, 3).status == Status::denied);
}

void delayed_roster_read_cannot_save_expired_admission_or_stale_fix() {
    Fixture f;
    CHECK(f.submit(Operation::consent).status == Status::ok);

    f.audiences.delay = 5000;
    CHECK(f.submit(Operation::start, 0, kGroup, 1).status == Status::denied);
    f.audiences.delay = 200;
    CHECK(f.submit(Operation::start, 0, kGroup, 1, 14800).status == Status::denied);

    const auto accepted = f.submit(Operation::start, 0, kGroup, 1, 14799);
    CHECK(accepted.status == Status::ok);
    f.audiences.delay = 1;
    CHECK(f.submit(Operation::renew, accepted.lease).status == Status::denied);
}

void renewed_lease_cannot_extend_a_missing_or_duplicate_fix() {
    Fixture f;
    const auto lease = f.start();
    for (const auto now : {5100u, 10100u}) {
        f.authority.active.now_ms = now;
        CHECK(f.submit(Operation::renew, lease, kGroup, 1, 0).status == Status::denied);
        CHECK(f.submit(Operation::renew, lease).status == Status::ok);
    }
    f.authority.active.now_ms = 15100;
    CHECK(f.submit(Operation::renew, lease, kGroup, 2).status == Status::denied);

    CHECK(f.submit(Operation::start, 0, kGroup, 1).status == Status::denied);
    const auto after_expiry = f.submit(Operation::start, 0, kGroup, 3);
    CHECK(after_expiry.status == Status::ok && after_expiry.lease != lease);
    f.authority.active.now_ms = 20100;
    CHECK(f.submit(Operation::renew, after_expiry.lease, kGroup, 4).status == Status::ok);
    f.authority.active.now_ms = 25100;
    CHECK(f.submit(Operation::renew, after_expiry.lease, kGroup, 3, 10000).status == Status::denied);
    f.authority.active.now_ms = 35100;
    CHECK(f.submit(Operation::renew, after_expiry.lease).status == Status::denied);
    CHECK(f.submit(Operation::start, 0, kGroup, 4).status == Status::denied);
    CHECK(f.submit(Operation::start, 0, kGroup, 5).status == Status::ok);
}

void authority_is_checked_after_the_roster_read_and_loss_retires_the_old_attachment() {
    for (const bool disconnect : {false, true}) {
        Fixture f;
        const auto lease = f.start();
        f.audiences.replace_session = !disconnect;
        f.audiences.lose_ready = disconnect;
        CHECK(f.submit(Operation::renew, lease).status == Status::denied);
        f.audiences.replace_session = false;
        f.audiences.lose_ready = false;
        f.authority.active.phase = DeviceNamePhase::ready;
        ++f.authority.active.context.transport_generation;
        CHECK(f.submit(Operation::start, 0, kGroup, 2).status == Status::denied);
        const auto replacement = f.start();
        CHECK(lease != replacement);
        CHECK(f.submit(Operation::renew, lease).status == Status::denied);

        f.owner.observe(nullptr, f.authority.active.now_ms);
        CHECK(f.submit(Operation::renew, replacement).status == Status::denied);
        CHECK(f.submit(Operation::start, 0, kGroup, 3).status == Status::denied);
    }
}

void exact_scope_changes_require_fresh_consent() {
    Fixture f;
    const auto lease = f.start();
    auto wrong = kGroup;
    ++wrong.admin.back();
    CHECK(f.submit(Operation::renew, lease, wrong).status == Status::unavailable);
    wrong = kGroup;
    ++wrong.digest.back();
    CHECK(f.submit(Operation::renew, lease, wrong).status == Status::unavailable);
    CHECK(f.submit(Operation::renew, lease).status == Status::ok);

    auto new_scope = kGroup;
    ++new_scope.generation;
    ++new_scope.digest.back();
    f.audiences.group = new_scope;
    CHECK(f.submit(Operation::renew, lease).status == Status::unavailable);
    CHECK(f.submit(Operation::start, 0, new_scope, 2).status == Status::denied);
    CHECK(f.start(new_scope) != lease);
    CHECK(f.submit(Operation::renew, lease, new_scope).status == Status::denied);
}

void direct_without_authority_refuses_and_scopes_never_share_wire_leases() {
    Fixture f;
    CHECK(f.submit(Operation::consent, 0, kDirect).status == Status::unavailable);
    const auto group_lease = f.start();
    f.audiences.direct_active = true;
    auto invalid_slot = kDirect;
    invalid_slot.slot = 0;
    CHECK(f.submit(Operation::consent, 0, invalid_slot).status == Status::denied);
    const auto direct_lease = f.start(kDirect);
    CHECK(group_lease != direct_lease);
    CHECK(f.submit(Operation::renew, group_lease, kDirect).status == Status::denied);
    CHECK(f.submit(Operation::renew, direct_lease, kGroup).status == Status::denied);
    CHECK(f.submit(Operation::renew, direct_lease, kDirect).status == Status::ok);
    auto changed = kDirect;
    ++changed.generation;
    CHECK(f.submit(Operation::consent, 0, changed).status == Status::unavailable);
}

// I-212: the radio reads the board's own position only while the lease is
// current, as a group frame naming the consented roster.
void group_position_follows_the_lease() {
    Fixture f;
    CHECK(!f.owner.group_share(kGroup.id, f.authority.active.now_ms).frame);
    const auto lease = f.start();
    auto frame = f.owner.group_share(kGroup.id, f.authority.active.now_ms).frame;
    CHECK(frame && frame->event == opentrail::location::v1::Event::position &&
          frame->scope.kind == opentrail::location::v1::ScopeKind::group && frame->scope.id == kGroup.id &&
          frame->scope.roster_version == kGroup.generation && frame->scope.roster_digest == kGroup.digest &&
          frame->position.latitude_e4 == 1001 && frame->position.longitude_e4 == -2002 && frame->fix_age_ms < 15000);
    CHECK(!f.owner.group_share(kGroup.id + 1, f.authority.active.now_ms).frame);
    // The radio loop's clock may trail a renewal handled in the same pass:
    // that read must not end the lease.
    CHECK(f.owner.group_share(kGroup.id, f.authority.active.now_ms - 3).frame);
    CHECK(f.owner.group_share(kGroup.id, f.authority.active.now_ms).frame);
    // Renewed every 5 s, it stays; a stop ends it at once.
    f.authority.active.now_ms += 5000;
    CHECK(f.submit(Operation::renew, lease, kGroup, 2).status == Status::ok);
    CHECK(f.owner.group_share(kGroup.id, f.authority.active.now_ms).frame);
    CHECK(f.submit(Operation::stop, lease).status == Status::ok);
    CHECK(!f.owner.group_share(kGroup.id, f.authority.active.now_ms).frame);
    // Not renewed: gone once the lease lapses.
    const auto again = f.submit(Operation::start, 0, kGroup, 3);
    CHECK(again.status == Status::ok);
    CHECK(f.owner.group_share(kGroup.id, f.authority.active.now_ms).frame);
    CHECK(!f.owner.group_share(kGroup.id, f.authority.active.now_ms + 15000).frame);
}

// Requirement 7: the same for one direct conversation, named by its location
// scope ID and the traffic generation the phone consented under.
void direct_position_follows_the_lease_and_generation() {
    Fixture f;
    f.audiences.direct_active = true;
    const auto now = [&] { return f.authority.active.now_ms; };
    CHECK(!f.owner.direct_share(kDirect.id, kDirect.generation, now()).frame);
    const auto lease = f.start(kDirect);
    auto frame = f.owner.direct_share(kDirect.id, kDirect.generation, now()).frame;
    CHECK(frame && frame->event == opentrail::location::v1::Event::position &&
          frame->scope.kind == opentrail::location::v1::ScopeKind::direct && frame->scope.id == kDirect.id &&
          frame->scope.roster_version == 0 && frame->position.latitude_e4 == 1001 &&
          frame->position.longitude_e4 == -2002 && frame->fix_age_ms < 15000);
    // Another conversation, another generation (a rekey) or a group ID: nothing.
    CHECK(!f.owner.direct_share(kDirect.id + 1, kDirect.generation, now()).frame);
    CHECK(!f.owner.direct_share(kDirect.id, kDirect.generation + 1, now()).frame);
    CHECK(!f.owner.direct_share(kDirect.id, 0, now()).frame);
    CHECK(!f.owner.group_share(kDirect.id, now()).frame);
    CHECK(f.owner.direct_share(kDirect.id, kDirect.generation, now()).frame);
    // A rekey's new generation is not verified until the phone consents again.
    auto rekeyed = kDirect;
    ++rekeyed.generation;
    CHECK(f.submit(Operation::start, 0, rekeyed, 2).status == Status::unavailable);
    CHECK(f.submit(Operation::stop, lease, kDirect).status == Status::ok);
    CHECK(!f.owner.direct_share(kDirect.id, kDirect.generation, now()).frame);
    // Lapsed without renewal: gone.
    const auto again = f.submit(Operation::start, 0, kDirect, 3);
    CHECK(again.status == Status::ok);
    CHECK(f.owner.direct_share(kDirect.id, kDirect.generation, now()).frame);
    CHECK(!f.owner.direct_share(kDirect.id, kDirect.generation, now() + 15000).frame);
    // The audience no longer verifies the scope (End, Block, new generation):
    // the next command clears it.
    const auto third = f.submit(Operation::start, 0, kDirect, 4);
    CHECK(third.status == Status::ok);
    f.audiences.direct_active = false;
    CHECK(f.submit(Operation::renew, third.lease, kDirect).status == Status::unavailable);
    CHECK(!f.owner.direct_share(kDirect.id, kDirect.generation, now()).frame);
}

namespace loc = opentrail::location::v1;
constexpr ConfigurationLocationScope kNamedDirect{Kind::direct, 0xff, kDirect.id};
constexpr ConfigurationLocationScope kNamedGroup{Kind::group, kGroup.slot, kGroup.id};

ConfigurationLocationResult stays_on(Fixture& f, Operation operation, const ConfigurationLocationScope& scope,
                                     std::uint64_t sample = 0, std::uint32_t age = 0,
                                     std::int32_t latitude = 0, std::int32_t longitude = 0) {
    const auto ready = f.authority.active;
    const auto reply = f.owner.execute(ready.context, {scope, operation, 0, sample, age, latitude, longitude},
                                       ready.now_ms);
    CHECK(reply.operation == operation && reply.lease == 0);
    return reply;
}

void bind(Fixture& f) {
    f.authority.active.now_ms = 1'000'000;  // board uptime well past the first fixes
    f.owner.bind_sharing(&f.storage, &f.board);
    f.owner.maintain(f.authority.active.now_ms);
}

// D-286: sharing stays on with no lease, with the phone gone and across new
// keys; the board's own fix is the source.
void sharing_stays_on_without_lease_or_phone() {
    Fixture f;
    bind(f);
    f.audiences.direct_active = true;
    const auto now = [&] { return f.authority.active.now_ms; };
    auto reply = stays_on(f, Operation::share_on, kDirect);
    CHECK(reply.status == Status::ok && (reply.flags & kConfigurationLocationSharing) != 0);
    // No fix anywhere: sharing is on, nothing to send.
    auto share = f.owner.direct_share(kDirect.id, kDirect.generation, now());
    CHECK(share.sharing && !share.frame);
    // The board's GNSS has a fix (1 s old).
    f.board.fix = loc::TimedFix{{334512, -1120740}, now() - 1000};
    CHECK(stays_on(f, Operation::state, kNamedDirect).flags ==
          (kConfigurationLocationSharing | kConfigurationLocationBoardFix));
    // The phone goes away: no attachment, no lease, nothing renewed.
    f.authority.active.phase = DeviceNamePhase::disconnected;
    f.owner.observe(nullptr, now());
    share = f.owner.direct_share(kDirect.id, kDirect.generation, now());
    CHECK(share.sharing && share.frame && share.source == loc::Source::board);
    CHECK(share.frame->event == loc::Event::position && share.frame->scope.kind == loc::ScopeKind::direct &&
          share.frame->scope.id == kDirect.id && share.frame->position.latitude_e4 == 334512 &&
          share.frame->position.longitude_e4 == -1120740 && share.frame->fix_age_ms == 1000);
    // Hours later, after new keys (another generation): still on.
    f.authority.active.now_ms += 6ULL * 60 * 60 * 1000;
    share = f.owner.direct_share(kDirect.id, kDirect.generation + 5, now());
    CHECK(share.sharing && !share.frame);  // that fix is old now
    f.board.fix = loc::TimedFix{{334600, -1120700}, now() - 200};
    share = f.owner.direct_share(kDirect.id, kDirect.generation + 5, now());
    CHECK(share.frame && share.frame->position.latitude_e4 == 334600);
    // A board fix 5 s old is not used.
    f.board.fix = loc::TimedFix{{334600, -1120700}, now() - loc::kBoardFixFreshMs};
    CHECK(!f.owner.direct_share(kDirect.id, kDirect.generation, now()).frame);
    // A group kept choice names no roster: the messenger names its own.
    f.authority.active.phase = DeviceNamePhase::ready;
    CHECK(stays_on(f, Operation::share_on, kGroup).status == Status::ok);
    f.board.fix = loc::TimedFix{{1, 2}, now()};
    const auto group = f.owner.group_share(kGroup.id, now());
    CHECK(group.sharing && group.frame && group.frame->scope.kind == loc::ScopeKind::group &&
          group.frame->scope.roster_version == 0);
}

// D-291 item 1: the choices survive a restart, and only scope IDs are stored.
void choices_are_kept_across_a_restart() {
    Fixture f;
    bind(f);
    f.audiences.direct_active = true;
    CHECK(stays_on(f, Operation::share_on, kDirect).status == Status::ok);
    CHECK(stays_on(f, Operation::share_on, kGroup).status == Status::ok);
    CHECK(f.storage.bytes.size() == loc::kSharingRecordBytes);
    loc::SharingChoices stored;
    CHECK(stored.decode(f.storage.bytes.data(), f.storage.bytes.size()));
    CHECK(stored.on(loc::ScopeKind::direct, kDirect.id) && stored.on(loc::ScopeKind::group, kGroup.id));
    // A new owner after a restart, the phone not connected.
    Fixture after;
    after.storage.bytes = f.storage.bytes;
    bind(after);
    after.board.fix = loc::TimedFix{{10, 20}, after.authority.active.now_ms};
    auto share = after.owner.direct_share(kDirect.id, 1, after.authority.active.now_ms);
    CHECK(share.sharing && share.frame);
    CHECK(after.owner.group_share(kGroup.id, after.authority.active.now_ms).sharing);
    // An unreadable record: every choice is off, and an empty record replaces it.
    Fixture broken;
    broken.storage.bytes = f.storage.bytes;
    broken.storage.bytes[8] = 0x7f;  // the first entry's kind: unknown
    bind(broken);
    CHECK(!broken.owner.direct_share(kDirect.id, 1, broken.authority.active.now_ms).sharing);
    CHECK(broken.owner.diagnostics().load_failures == 1 && broken.storage.saves == 1);
    loc::SharingChoices empty;
    CHECK(empty.decode(broken.storage.bytes.data(), broken.storage.bytes.size()) &&
          empty.entries() == loc::SharingChoices{}.entries());
}

// D-287 item 1, D-286 (d): the phone sends positions with no lease; the board
// uses one only while it is under 15 s old and the board has no fix.
void phone_positions_need_no_lease() {
    Fixture f;
    bind(f);
    f.audiences.direct_active = true;
    const auto now = [&] { return f.authority.active.now_ms; };
    CHECK(stays_on(f, Operation::share_on, kDirect).status == Status::ok);
    auto reply = stays_on(f, Operation::phone_position, {}, 1, 2000, 515074, -1278);
    CHECK(reply.status == Status::ok && reply.id == 0 && reply.flags == kConfigurationLocationPhoneFix);
    auto share = f.owner.direct_share(kDirect.id, kDirect.generation, now());
    CHECK(share.frame && share.source == loc::Source::phone && share.frame->fix_age_ms == 2000 &&
          share.frame->position.latitude_e4 == 515074);
    // A board fix wins over the phone's.
    f.board.fix = loc::TimedFix{{7, 8}, now()};
    share = f.owner.direct_share(kDirect.id, kDirect.generation, now());
    CHECK(share.source == loc::Source::board && share.frame->position.latitude_e4 == 7);
    f.board.fix.reset();
    // A repeat or older sample on the same attachment is refused.
    CHECK(stays_on(f, Operation::phone_position, {}, 1, 0, 1, 1).status == Status::denied);
    // Stale at 15 s: sharing stays on, nothing to send.
    f.authority.active.now_ms += 13000;
    CHECK(!f.owner.direct_share(kDirect.id, kDirect.generation, now()).frame);
    CHECK(f.owner.direct_share(kDirect.id, kDirect.generation, now()).sharing);
    // A new Bluetooth attachment starts its own samples.
    ++f.authority.active.context.transport_generation;
    CHECK(stays_on(f, Operation::phone_position, {}, 1, 0, 3, 4).status == Status::ok);
    CHECK(f.owner.direct_share(kDirect.id, kDirect.generation, now()).frame);
    // A phone position without any choice on sends nothing anywhere.
    CHECK(!f.owner.group_share(kGroup.id, now()).sharing);
}

// D-286: any off wins at once, from either command version, and needs no
// roster, generation or verified audience.
void off_always_wins() {
    Fixture f;
    bind(f);
    f.audiences.direct_active = true;
    const auto now = [&] { return f.authority.active.now_ms; };
    f.board.fix = loc::TimedFix{{1, 1}, now()};
    CHECK(stays_on(f, Operation::share_on, kDirect).status == Status::ok);
    f.audiences.direct_active = false;  // whatever happened to the chat
    auto reply = stays_on(f, Operation::share_off, kNamedDirect);
    CHECK(reply.status == Status::ok && (reply.flags & kConfigurationLocationSharing) == 0);
    CHECK(!f.owner.direct_share(kDirect.id, kDirect.generation, now()).sharing);
    loc::SharingChoices stored;
    CHECK(stored.decode(f.storage.bytes.data(), f.storage.bytes.size()) &&
          !stored.on(loc::ScopeKind::direct, kDirect.id));
    // A version 1 withdraw or stop ends a kept choice too.
    f.audiences.direct_active = true;
    CHECK(stays_on(f, Operation::share_on, kDirect).status == Status::ok);
    // (Denied here: there is no lease to withdraw; the kept choice ends anyway.)
    CHECK(f.submit(Operation::withdraw, 0, kDirect).status == Status::denied);
    CHECK(!f.owner.direct_share(kDirect.id, kDirect.generation, now()).sharing);
    CHECK(stays_on(f, Operation::share_on, kGroup).status == Status::ok);
    const auto lease = f.start();
    CHECK(f.submit(Operation::stop, lease).status == Status::ok);
    CHECK(!f.owner.group_share(kGroup.id, now()).sharing);
    // A share_off ends today's app lease for that scope as well.
    const auto lease2 = f.submit(Operation::start, 0, kGroup, 9).lease;
    CHECK(lease2 != 0 && f.owner.group_share(kGroup.id, now()).frame);
    CHECK(stays_on(f, Operation::share_off, kNamedGroup).status == Status::ok);
    CHECK(!f.owner.group_share(kGroup.id, now()).sharing);
    CHECK(f.submit(Operation::renew, lease2).status == Status::denied);
    // A failed write: off at once in RAM, unavailable to the phone, written later.
    CHECK(stays_on(f, Operation::share_on, kGroup).status == Status::ok);
    f.storage.fail_save = true;
    f.storage.fail_clear = true;
    CHECK(stays_on(f, Operation::share_off, kNamedGroup).status == Status::unavailable);
    CHECK(!f.owner.group_share(kGroup.id, now()).sharing);
    f.storage.fail_save = false;
    f.storage.fail_clear = false;
    f.authority.active.now_ms += ConfigurationLocationOwner::kMaintainMs;
    f.owner.maintain(now());
    CHECK(stored.decode(f.storage.bytes.data(), f.storage.bytes.size()) &&
          !stored.on(loc::ScopeKind::group, kGroup.id));
    // An off that cannot be written removes the record instead: after a
    // restart every choice is off, never this one back on.
    CHECK(stays_on(f, Operation::share_on, kGroup).status == Status::ok);
    CHECK(stays_on(f, Operation::share_on, kDirect).status == Status::ok);
    f.storage.fail_save = true;
    CHECK(stays_on(f, Operation::share_off, kNamedGroup).status == Status::ok);
    CHECK(f.storage.bytes.empty() && f.owner.diagnostics().cleared == 1);
    CHECK(f.owner.shares(loc::ScopeKind::direct, kDirect.id));  // the other choice holds until a restart
    f.storage.fail_save = false;
    f.authority.active.now_ms += ConfigurationLocationOwner::kMaintainMs;
    f.owner.maintain(now());  // the full record is written again
    CHECK(stored.decode(f.storage.bytes.data(), f.storage.bytes.size()) &&
          stored.on(loc::ScopeKind::direct, kDirect.id) && !stored.on(loc::ScopeKind::group, kGroup.id));
    CHECK(stays_on(f, Operation::share_off, kNamedDirect).status == Status::ok);
    // A failed write on share_on leaves it off.
    f.storage.fail_save = true;
    CHECK(stays_on(f, Operation::share_on, kGroup).status == Status::unavailable);
    CHECK(!f.owner.group_share(kGroup.id, now()).sharing);
}

// A store that cannot be read now never loses the choices: nothing is written
// over it, everything stays off meanwhile, and an off asked for meanwhile wins
// once the record is read.
void unreadable_store_keeps_its_choices() {
    Fixture before;
    bind(before);
    before.audiences.direct_active = true;
    CHECK(stays_on(before, Operation::share_on, kDirect).status == Status::ok);
    CHECK(stays_on(before, Operation::share_on, kGroup).status == Status::ok);
    const auto record = before.storage.bytes;

    Fixture f;  // after a restart, the store not readable for a while
    f.storage.bytes = record;
    f.storage.fail_load = true;
    bind(f);
    f.audiences.direct_active = true;
    const auto now = [&] { return f.authority.active.now_ms; };
    CHECK(!f.owner.direct_share(kDirect.id, kDirect.generation, now()).sharing);
    // I-537: not sharing because nothing could be read is not an off.
    CHECK(!f.owner.direct_share(kDirect.id, kDirect.generation, now()).known);
    CHECK(!f.owner.group_share(kGroup.id, now()).known);
    CHECK(stays_on(f, Operation::share_on, kDirect).status == Status::unavailable);
    CHECK(stays_on(f, Operation::share_off, kNamedGroup).status == Status::unavailable);
    f.authority.active.now_ms += ConfigurationLocationOwner::kMaintainMs;
    f.owner.maintain(now());
    CHECK(f.storage.saves == 0 && f.storage.bytes == record && f.owner.diagnostics().load_failures >= 2);
    // Readable again: the kept chat comes back, the group's off wins.
    f.storage.fail_load = false;
    f.authority.active.now_ms += ConfigurationLocationOwner::kMaintainMs;
    f.owner.maintain(now());
    CHECK(f.owner.shares(loc::ScopeKind::direct, kDirect.id) && !f.owner.shares(loc::ScopeKind::group, kGroup.id));
    CHECK(f.owner.direct_share(kDirect.id, kDirect.generation, now()).known);
    const auto off = f.owner.group_share(kGroup.id, now());
    CHECK(off.known && !off.sharing);
    loc::SharingChoices stored;
    CHECK(stored.decode(f.storage.bytes.data(), f.storage.bytes.size()) &&
          stored.on(loc::ScopeKind::direct, kDirect.id) && !stored.on(loc::ScopeKind::group, kGroup.id));
}

// D-288, D-291 item 3: Request location goes to the chat radio for the exact
// verified chat only, never turns sharing on, and its answers map to statuses.
class Requests final : public ConfigurationLocationRequests {
public:
    LocationRequestResult request_location(std::uint64_t scope_id, std::uint64_t) override {
        ++asked;
        asked_scope = scope_id;
        return result;
    }
    std::uint8_t peer_flags(std::uint64_t scope_id, std::uint64_t) override {
        return scope_id == kDirect.id ? flags : 0;
    }
    LocationRequestResult result{LocationRequestResult::sent};
    std::uint8_t flags{0};
    std::uint64_t asked_scope{0};
    unsigned asked{0};
};

void request_location_goes_to_the_chat_radio() {
    Fixture f;
    bind(f);
    Requests requests;
    f.audiences.direct_active = true;
    // No chat radio bound: unavailable.
    CHECK(stays_on(f, Operation::request, kDirect).status == Status::unavailable);
    f.owner.bind_requests(&requests);
    auto reply = stays_on(f, Operation::request, kDirect);
    CHECK(reply.status == Status::ok && requests.asked == 1 && requests.asked_scope == kDirect.id);
    CHECK((reply.flags & kConfigurationLocationSharing) == 0);  // asking shares nothing
    CHECK(!f.owner.direct_share(kDirect.id, kDirect.generation, f.authority.active.now_ms).sharing);
    requests.result = LocationRequestResult::not_sharing;
    CHECK(stays_on(f, Operation::request, kDirect).status == Status::denied);
    requests.result = LocationRequestResult::too_soon;
    CHECK(stays_on(f, Operation::request, kDirect).status == Status::denied);
    requests.result = LocationRequestResult::unavailable;
    CHECK(stays_on(f, Operation::request, kDirect).status == Status::unavailable);
    // Only the exact verified chat: another generation, or no verified chat.
    auto rekeyed = kDirect;
    ++rekeyed.generation;
    const auto asked = requests.asked;
    CHECK(stays_on(f, Operation::request, rekeyed).status == Status::unavailable);
    f.audiences.direct_active = false;
    CHECK(stays_on(f, Operation::request, kDirect).status == Status::unavailable);
    CHECK(requests.asked == asked);
    // A group is refused before anything is asked (chats only for now).
    CHECK(stays_on(f, Operation::request, kGroup).status == Status::denied && requests.asked == asked);
    // The flags tell the phone when to offer it.
    requests.flags = kConfigurationLocationPeerShares | kConfigurationLocationRequestOut;
    reply = stays_on(f, Operation::state, kNamedDirect);
    CHECK(reply.status == Status::ok &&
          reply.flags == (kConfigurationLocationPeerShares | kConfigurationLocationRequestOut));
    CHECK((stays_on(f, Operation::state, kNamedGroup).flags & kConfigurationLocationPeerShares) == 0);
    // I-412: "no position right now" reaches the phone with the other flags.
    requests.flags = kConfigurationLocationPeerShares | kConfigurationLocationRequestOut |
                     kConfigurationLocationPeerNoFix;
    reply = stays_on(f, Operation::state, kNamedDirect);
    CHECK(reply.status == Status::ok && reply.flags == requests.flags);
    CHECK((stays_on(f, Operation::state, kNamedGroup).flags & kConfigurationLocationPeerNoFix) == 0);
}

// D-291 item 2 and End/Block: a choice ends with its chat or group, or when
// the group's rule goes Off. Unknown (storage not read yet) keeps it.
void choices_end_with_their_chat_or_group() {
    Fixture f;
    bind(f);
    f.audiences.direct_active = true;
    const auto now = [&] { return f.authority.active.now_ms; };
    CHECK(stays_on(f, Operation::share_on, kDirect).status == Status::ok);
    CHECK(stays_on(f, Operation::share_on, kGroup).status == Status::ok);
    f.authority.active.now_ms += ConfigurationLocationOwner::kMaintainMs;
    f.owner.maintain(now());
    CHECK(f.owner.shares(loc::ScopeKind::direct, kDirect.id) && f.owner.shares(loc::ScopeKind::group, kGroup.id));
    // The admin set the group's rule to Off (or this board left): gone.
    f.audiences.group_state = LocationAudienceState::gone;
    f.authority.active.now_ms += ConfigurationLocationOwner::kMaintainMs;
    f.owner.maintain(now());
    CHECK(!f.owner.shares(loc::ScopeKind::group, kGroup.id) && f.owner.shares(loc::ScopeKind::direct, kDirect.id));
    // A roster store makes the owner look at once, not 10 s later: a rule
    // set Off and back On between two looks still clears the choice.
    f.audiences.group_state = LocationAudienceState::live;
    CHECK(stays_on(f, Operation::share_on, kGroup).status == Status::ok);
    f.owner.maintain(now() + 1);  // inside the 10 s
    f.audiences.group_state = LocationAudienceState::gone;
    f.owner.group_roster_changed(kGroup.id);
    f.owner.maintain(now() + 2);
    CHECK(!f.owner.shares(loc::ScopeKind::group, kGroup.id));
    // Allowed again: it does not come back by itself.
    f.audiences.group_state = LocationAudienceState::live;
    f.owner.maintain(now() + ConfigurationLocationOwner::kMaintainMs);
    CHECK(!f.owner.group_share(kGroup.id, now()).sharing);
    // D-335 / D-346 (I-431): End or Block leaves the kept choice as it is;
    // with the chat gone it lapses at the next upkeep.
    const bool kept_before = f.owner.shares(loc::ScopeKind::direct, kDirect.id);
    f.owner.conversation_ended(kDirect.id);
    CHECK(f.owner.shares(loc::ScopeKind::direct, kDirect.id) == kept_before);
    f.audiences.direct_state = LocationAudienceState::gone;
    f.owner.maintain(now() + 2 * ConfigurationLocationOwner::kMaintainMs);
    CHECK(!f.owner.shares(loc::ScopeKind::direct, kDirect.id));
    loc::SharingChoices stored;
    CHECK(stored.decode(f.storage.bytes.data(), f.storage.bytes.size()) &&
          stored.entries() == loc::SharingChoices{}.entries());
    // Group rule Off refuses a new share_on.
    f.audiences.group_rule = Rule::off;
    CHECK(stays_on(f, Operation::share_on, kGroup).status == Status::denied);
    // Limits: 8 chats and 4 groups.
    loc::SharingChoices choices;
    for (std::uint64_t id = 1; id <= 8; ++id) CHECK(choices.turn_on(loc::ScopeKind::direct, id));
    CHECK(!choices.turn_on(loc::ScopeKind::direct, 9));
    for (std::uint64_t id = 1; id <= 4; ++id) CHECK(choices.turn_on(loc::ScopeKind::group, id));
    CHECK(!choices.turn_on(loc::ScopeKind::group, 5) && !choices.turn_on(loc::ScopeKind::group, 0));
}

// I-413 (bench 2026-12-17 step 13): after a chat was started again with the
// same device, board B's sharing choice was off. Starting again replaces the
// chat (a new scope ID) and the old chat's End turned its choice off; nothing
// carried it to the new chat. The choice now goes on with the new chat,
// before the old one ends, and survives a restart.
void sharing_survives_a_chat_started_again() {
    Fixture f;
    bind(f);
    f.audiences.direct_active = true;
    CHECK(stays_on(f, Operation::share_on, kDirect).status == Status::ok);
    const std::uint64_t fresh = kDirect.id + 77;
    f.owner.conversation_replaced(kDirect.id, fresh);
    f.owner.conversation_ended(kDirect.id);  // the old chat's End, as the board does after the swap
    const auto now = f.authority.active.now_ms;
    // D-346: the old chat's choice is left; it lapses with the old chat.
    CHECK(f.owner.shares(loc::ScopeKind::direct, fresh) && f.owner.shares(loc::ScopeKind::direct, kDirect.id));
    CHECK(f.owner.diagnostics().carried == 1);
    f.audiences.direct_state = LocationAudienceState::gone;  // the old chat is gone
    f.owner.maintain(now + ConfigurationLocationOwner::kMaintainMs);  // the new chat is live
    CHECK(f.owner.shares(loc::ScopeKind::direct, fresh) && !f.owner.shares(loc::ScopeKind::direct, kDirect.id));
    // After a restart the new chat still shares.
    Fixture after;
    after.storage.bytes = f.storage.bytes;
    bind(after);
    after.audiences.direct_active = true;
    after.board.fix = loc::TimedFix{{10, 20}, after.authority.active.now_ms};
    CHECK(after.owner.direct_share(fresh, 1, after.authority.active.now_ms).sharing);
    CHECK(!after.owner.direct_share(kDirect.id, 1, after.authority.active.now_ms).sharing);
    // A chat that was not shared stays off; a choice is never invented.
    Fixture off;
    bind(off);
    off.owner.conversation_replaced(kDirect.id, fresh);
    CHECK(!off.owner.shares(loc::ScopeKind::direct, fresh) && off.owner.diagnostics().carried == 0);
}

}  // namespace

int main() {
    ready_and_consent_are_separate_gates();
    delayed_roster_read_cannot_save_expired_admission_or_stale_fix();
    renewed_lease_cannot_extend_a_missing_or_duplicate_fix();
    authority_is_checked_after_the_roster_read_and_loss_retires_the_old_attachment();
    exact_scope_changes_require_fresh_consent();
    direct_without_authority_refuses_and_scopes_never_share_wire_leases();
    group_position_follows_the_lease();
    direct_position_follows_the_lease_and_generation();
    sharing_stays_on_without_lease_or_phone();
    choices_are_kept_across_a_restart();
    phone_positions_need_no_lease();
    off_always_wins();
    choices_end_with_their_chat_or_group();
    unreadable_store_keeps_its_choices();
    request_location_goes_to_the_chat_radio();
    sharing_survives_a_chat_started_again();
    std::puts("PASS: 16 protected location owner scenario groups");
}
