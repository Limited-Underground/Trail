// F9/A6: the board's OTDC backend over the direct-conversation owner.
// Synthetic pairing evidence stands in for the radio exchange; the owner and
// the wire codec are the real ones.
#include "opentrail/companion_direct_owner.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "fake_secure_random.hpp"

namespace {
using namespace opentrail::companion;
using namespace opentrail::persistence;
using Op = DirectConfigurationOperation;
using Status = DirectConfigurationStatus;
using State = DirectConfigurationState;

const char* scenario = "setup";

void check(bool condition, const char* expression, int line) {
    if (condition) return;
    std::cerr << scenario << " at line " << line << ": " << expression << '\n';
    std::exit(EXIT_FAILURE);
}

#define CHECK(value) check(static_cast<bool>(value), #value, __LINE__)

struct Kv final : PersistentKvBackend {
    using Blob = std::array<std::uint8_t, DirectConversationOwner::kCatalogBytes>;
    std::optional<Blob> durable, staged;
    bool fail_read{false};
    unsigned commits{0};

    PersistentKvBackendError read_blob(const char*, const char*, const char*, std::uint8_t* out,
                                       std::size_t capacity, std::size_t& size) override {
        size = 0;
        if (fail_read) return PersistentKvBackendError::io_failure;
        if (!durable) return PersistentKvBackendError::not_found;
        CHECK(capacity >= durable->size());
        size = durable->size();
        std::copy(durable->begin(), durable->end(), out);
        return PersistentKvBackendError::none;
    }
    PersistentKvBackendError write_blob(const char*, const char*, const char*, const std::uint8_t* data,
                                        std::size_t size) override {
        CHECK(!staged && size == Blob{}.size());
        staged.emplace();
        std::copy_n(data, size, staged->begin());
        return PersistentKvBackendError::none;
    }
    PersistentKvBackendError erase_key(const char*, const char*, const char*) override {
        return PersistentKvBackendError::invalid_argument;
    }
    PersistentKvBackendError commit(const char*, const char*) override {
        CHECK(staged);
        ++commits;
        durable = staged;
        staged.reset();
        return PersistentKvBackendError::none;
    }
};

struct Pairing final : DirectPairingPort {
    SelectedEnrollmentRequest pending{};
    std::optional<DirectBinding> review;
    std::map<DirectIdentity, std::uint64_t> sessions;
    bool peer_vote{false};
    unsigned begins{0}, votes{0}, cancellations{0};
    std::optional<std::size_t> retired_slot;

    bool matches(const SelectedEnrollmentRequest& r) const {
        return pending.exchange_id != 0 && pending.exchange_id == r.exchange_id &&
            pending.delivery_token == r.delivery_token && pending.connection_handle == r.connection_handle &&
            pending.role == r.role && pending.pairing_code == r.pairing_code;
    }
    std::optional<std::size_t> slot;
    bool begin(const SelectedEnrollmentRequest& r, std::size_t reserved) override {
        ++begins;
        slot = reserved;
        pending = r;
        return true;
    }
    std::optional<DirectBinding> reviewed(const SelectedEnrollmentRequest& r) override {
        return matches(r) ? review : std::nullopt;
    }
    bool commit_local_vote(const SelectedEnrollmentRequest& r, const DirectBinding& b) override {
        if (!matches(r) || !review || !(*review == b)) return false;
        ++votes;
        return true;
    }
    bool peer_committed(const SelectedEnrollmentRequest& r, const DirectBinding& b) override {
        return matches(r) && review && *review == b && peer_vote;
    }
    bool ended{false}, attempt_allowed{true};
    DirectCodeOutcome outcome{DirectCodeOutcome::none};
    bool failed(const SelectedEnrollmentRequest& r) override { return ended && matches(r); }
    DirectCodeOutcome code_outcome(const SelectedEnrollmentRequest& r) override {
        return matches(r) ? outcome : DirectCodeOutcome::none;
    }
    bool code_attempt_allowed() override { return attempt_allowed; }
    void cancel(const SelectedEnrollmentRequest& r) override {
        if (!matches(r)) return;
        ++cancellations;
        pending = {};
    }
    bool retire_scope(std::size_t slot, const DirectBinding& b) override {
        retired_slot = slot;
        sessions.erase(b.scope);
        return true;
    }
    std::uint64_t ready_session(const DirectBinding& b) const override {
        const auto found = sessions.find(b.scope);
        return found == sessions.end() ? 0 : found->second;
    }
};

struct Packets final : DirectPacketPort {
    std::map<DirectIdentity, std::uint64_t> claims;
    bool claim(const DirectIdentity& scope, std::uint64_t generation) override {
        return generation != 0 && claims.emplace(scope, generation).second;
    }
    bool quiesce_and_retire(const DirectIdentity& scope, std::uint64_t generation) override {
        const auto found = claims.find(scope);
        if (found == claims.end()) return true;
        if (found->second != generation) return false;
        claims.erase(found);
        return true;
    }
};

struct Authority final : DeviceNameAuthoritySource {
    DeviceNameAuthority value{DeviceNamePhase::connected, {1, 2, 3, 4, 5, 6, 7}, 1000};
    DeviceNameAuthority current() noexcept override { return value; }
};

struct Link final : DirectLinkPort {
    std::uint16_t handle{9};
    std::uint16_t connection_handle() noexcept override { return handle; }
};

DirectBinding contact(std::uint8_t peer) {
    DirectBinding binding{};
    binding.peer[0] = peer;
    binding.scope[0] = peer;
    binding.scope[1] = 0x5c;
    return binding;
}

DirectConfigurationBinding wire(const DirectBinding& b) { return {b.peer, b.scope}; }

struct Fixture {
    Kv storage;
    Pairing pairing;
    Packets packets;
    Authority authority;
    Link link;
    DirectConversationOwner owner{storage, pairing, packets};
    ConfigurationDirectOwner backend{authority, owner, link};

    // Every result the backend returns must be one the OTDC encoder accepts.
    DirectConfigurationResult run(DirectConfigurationCommand command,
                                  std::optional<std::uint64_t> admitted = std::nullopt) {
        ++authority.value.now_ms;
        const auto result = backend.execute(authority.value.context, command,
                                            admitted ? *admitted : authority.value.now_ms);
        CHECK(result.operation == command.operation);
        std::array<std::uint8_t, kConfigurationPayloadBytes> bytes{};
        CHECK(encode_direct_configuration_result(result, bytes.data(), bytes.size()).encoded());
        return result;
    }
    DirectConfigurationResult begin(std::uint8_t role = 1, std::uint32_t code = 123456) {
        DirectConfigurationCommand c{Op::begin};
        c.role = role;
        c.code = code;
        return run(c);
    }
    DirectConfigurationResult with_binding(Op op, const DirectBinding& b) {
        DirectConfigurationCommand c{op};
        c.binding = wire(b);
        return run(c);
    }
    DirectConfigurationResult read(std::uint8_t slot, Op op = Op::read) {
        DirectConfigurationCommand c{op};
        c.slot = slot;
        return run(c);
    }
    void accepted(const DirectBinding& b) {
        CHECK(begin().status == Status::ok);
        pairing.review = b;
        CHECK(with_binding(Op::accept, b).status == Status::ok);
        pairing.peer_vote = true;
        CHECK(with_binding(Op::finish, b).status == Status::ok);
        pairing.peer_vote = false;
    }
};

void attachment_and_storage_gate_every_command() {
    scenario = "attachment and storage gate every command";
    Fixture f;
    const auto stale_admission = f.authority.value.now_ms;
    f.authority.value.now_ms += DeviceNameOwner::admission_lifetime_ms + 10;
    CHECK(f.run({Op::review}, stale_admission).status == Status::refused);
    auto other = f.authority.value.context;
    ++other.session_nonce;
    CHECK(f.backend.execute(other, {Op::review}, f.authority.value.now_ms).status == Status::refused);
    f.authority.value.phase = DeviceNamePhase::disconnected;
    CHECK(f.begin().status == Status::refused);
    CHECK(f.pairing.begins == 0 && f.storage.commits == 0);

    Fixture broken;
    broken.storage.fail_read = true;
    CHECK(broken.begin().status == Status::unavailable);
    CHECK(broken.read(0).status == Status::unavailable);
    CHECK(broken.pairing.begins == 0);
}

void begin_routes_only_a_valid_role_and_code() {
    scenario = "begin routes only a valid role and code";
    Fixture f;
    CHECK(f.begin(0).status == Status::refused);
    f.link.handle = 0xffff;
    CHECK(f.begin().status == Status::unavailable);
    f.link.handle = 9;
    CHECK(f.pairing.begins == 0);
    // A Ready attachment counts as connected for the invitation request.
    f.authority.value.phase = DeviceNamePhase::ready;
    CHECK(f.begin(2, 654321).status == Status::ok);
    CHECK(f.pairing.begins == 1 && f.pairing.pending.role == CompanionEnrollmentRole::responder &&
          f.pairing.pending.pairing_code == 654321 && f.pairing.pending.connection_handle == 9);
    CHECK(f.begin().status == Status::busy);
    CHECK(f.storage.commits == 0);
}

void review_and_accept_name_exactly_the_reviewed_peer() {
    scenario = "review and accept name exactly the reviewed peer";
    Fixture f;
    const auto b = contact(0x21);
    CHECK(f.run({Op::review}).status == Status::stale);  // no invitation yet
    CHECK(f.begin().status == Status::ok);
    CHECK(f.run({Op::review}).status == Status::busy);  // exchange still running
    CHECK(f.with_binding(Op::accept, b).status == Status::busy);
    f.pairing.review = b;
    const auto review = f.run({Op::review});
    CHECK(review.status == Status::ok && review.binding == wire(b));
    auto wrong = b;
    wrong.scope[5] ^= 1;
    CHECK(f.with_binding(Op::accept, wrong).status == Status::stale);
    CHECK(f.pairing.votes == 0 && f.storage.commits == 0);
    CHECK(f.with_binding(Op::accept, b).status == Status::ok);
    CHECK(f.pairing.votes == 1 && f.storage.commits == 1);
    const auto waiting = f.read(0);
    CHECK(waiting.status == Status::ok && waiting.state == State::waiting_for_peer &&
          waiting.binding == wire(b) && waiting.generation == 0);
    CHECK(f.with_binding(Op::finish, wrong).status == Status::stale);
    CHECK(f.with_binding(Op::finish, b).status == Status::busy);  // peer not committed
    f.pairing.peer_vote = true;
    CHECK(f.with_binding(Op::finish, b).status == Status::ok);
    const auto accepted = f.read(0);
    CHECK(accepted.status == Status::ok && accepted.state == State::accepted && accepted.generation == 0);
    CHECK(f.with_binding(Op::finish, b).status == Status::stale);  // request already finished
}

void read_reports_ready_only_with_a_live_traffic_grant() {
    scenario = "read reports ready only with a live traffic grant";
    Fixture f;
    const auto b = contact(0x31);
    f.accepted(b);
    CHECK(f.read(0).state == State::accepted);
    f.pairing.sessions[b.scope] = 4;
    CHECK(f.read(0).state == State::accepted);  // a session alone is not a grant
    CHECK(f.owner.activate(b) == DirectResult::ok);
    const auto ready = f.read(0);
    CHECK(ready.state == State::ready && ready.generation != 0 && ready.binding == wire(b));
    f.pairing.sessions.erase(b.scope);  // rekey lost, or the radio moved to another chat
    // I-333 (D-365): the chat stays Ready under its generation; texts wait.
    const auto quiet = f.read(0);
    CHECK(quiet.state == State::ready && quiet.generation == ready.generation);
    const auto empty = f.read(1);
    CHECK(empty.status == Status::ok && empty.state == State::empty && empty.binding == DirectConfigurationBinding{});
    CHECK(f.read(8).status == Status::refused);
}

// D-287: the read carries the name the radio route holds for exactly that
// slot and binding, on an accepted or ready chat only. Without a route, or with
// nothing held (an older peer sends none), the read has no name.
void read_carries_the_other_devices_own_name() {
    scenario = "read carries the other device's own name";
    struct Names final : DirectTrafficPort {
        std::size_t slot{99};
        DirectBinding binding{};
        std::uint8_t size{0};
        mutable unsigned asked{0};
        DirectResult send(std::size_t, std::uint64_t, std::uint32_t, const std::uint8_t*, std::size_t) override {
            return DirectResult::unavailable;
        }
        DirectResult received(std::size_t, std::uint64_t, std::uint32_t, DirectReceivedText&) override {
            return DirectResult::busy;
        }
        DirectResult delivery(std::size_t, std::uint64_t, std::uint32_t, DirectConfigurationDelivery&) override {
            return DirectResult::refused;
        }
        DirectResult location(std::size_t, std::uint64_t, DirectLocationPin&) override { return DirectResult::busy; }
        DirectResult collected(std::size_t, std::uint64_t, std::uint32_t) override { return DirectResult::busy; }
        bool peer_name(std::size_t s, const DirectBinding& b, DirectConfigurationPeerName& out) const override {
            ++asked;
            if (s != slot || !(b == binding) || size == 0) return false;
            out = {};
            out.size = size;
            for (std::uint8_t i = 0; i < size; ++i) out.bytes[i] = static_cast<std::uint8_t>("Ana R."[i]);
            return true;
        }
    } names;
    Fixture f;
    ConfigurationDirectOwner routed{f.authority, f.owner, f.link, &names};
    const auto read = [&](std::uint8_t slot) {
        ++f.authority.value.now_ms;
        DirectConfigurationCommand c{Op::read};
        c.slot = slot;
        const auto result = routed.execute(f.authority.value.context, c, f.authority.value.now_ms);
        std::array<std::uint8_t, kConfigurationPayloadBytes> bytes{};
        const auto encoded = encode_direct_configuration_result(result, bytes.data(), bytes.size());
        CHECK(encoded.encoded() && encoded.encoded_bytes == std::size_t{84} + result.peer_name.size);
        return result;
    };
    const auto b = contact(0x41);
    CHECK(f.begin().status == Status::ok);
    f.pairing.review = b;
    CHECK(f.with_binding(Op::accept, b).status == Status::ok);
    // Waiting for the other board: never a name, the route is not even asked.
    names.slot = 0;
    names.binding = b;
    names.size = 3;
    CHECK(read(0).state == State::waiting_for_peer && read(0).peer_name.size == 0 && names.asked == 0);
    f.pairing.peer_vote = true;
    CHECK(f.with_binding(Op::finish, b).status == Status::ok);
    const auto accepted = read(0);
    CHECK(accepted.state == State::accepted && accepted.peer_name.size == 3 && accepted.peer_name.bytes[0] == 'A' &&
          accepted.peer_name.bytes[3] == 0);
    f.pairing.sessions[b.scope] = 4;
    CHECK(f.owner.activate(b) == DirectResult::ok);
    names.size = 6;
    const auto ready = read(0);
    CHECK(ready.state == State::ready && ready.peer_name.size == 6 && ready.peer_name.bytes[5] == '.');
    // Held for another binding (or slot): not this chat's name.
    names.binding.peer[0] ^= 1;
    CHECK(read(0).peer_name.size == 0);
    names.binding = b;
    names.slot = 1;
    CHECK(read(0).peer_name.size == 0);
    // An older peer: nothing held, the read is as before.
    names.slot = 0;
    names.size = 0;
    CHECK(read(0).state == State::ready && read(0).peer_name.size == 0);
    // Without a radio route there is no name.
    names.size = 3;
    CHECK(f.read(0).state == State::ready && f.read(0).peer_name.size == 0);
    // An empty slot never has one.
    CHECK(read(1).state == State::empty && read(1).peer_name.size == 0);
}

void decline_ends_the_attempt_without_storage() {
    scenario = "decline ends the attempt without storage";
    Fixture f;
    CHECK(f.run({Op::decline}).status == Status::stale);
    CHECK(f.begin().status == Status::ok);
    f.pairing.review = contact(0x41);
    CHECK(f.run({Op::decline}).status == Status::ok);
    CHECK(f.pairing.cancellations == 1 && f.storage.commits == 0);
    CHECK(f.run({Op::review}).status == Status::stale);
    CHECK(f.read(0).state == State::empty);
}

void block_from_invitation_then_unblock() {
    scenario = "block from invitation then unblock";
    Fixture f;
    const auto b = contact(0x51);
    CHECK(f.begin().status == Status::ok);
    f.pairing.review = b;
    CHECK(f.with_binding(Op::block, b).status == Status::ok);  // I-105, before any consent
    const auto row = f.read(0, Op::read_blocked);
    CHECK(row.status == Status::ok && row.slot == 0 && row.binding.peer == b.peer &&
          row.binding.scope == DirectIdentity{});
    CHECK(f.read(0).state == State::empty);
    // A fresh invitation that reaches the blocked person ends without a prompt.
    CHECK(f.begin().status == Status::ok);
    CHECK(f.run({Op::review}).status == Status::blocked);
    CHECK(f.run({Op::review}).status == Status::stale);
    DirectConfigurationCommand unblock{Op::unblock};
    unblock.binding.peer = b.peer;
    CHECK(f.run(unblock).status == Status::ok);
    CHECK(f.read(0, Op::read_blocked).binding.peer == DirectIdentity{});
    CHECK(f.run(unblock).status == Status::stale);
    CHECK(f.read(16, Op::read_blocked).status == Status::refused);
}

void end_and_block_retire_an_accepted_conversation() {
    scenario = "end and block retire an accepted conversation";
    Fixture f;
    const auto first = contact(0x61), second = contact(0x62);
    f.accepted(first);
    f.accepted(second);
    CHECK(f.read(1).binding == wire(second));
    auto wrong = first;
    wrong.scope[3] ^= 1;
    CHECK(f.with_binding(Op::end, wrong).status == Status::stale);
    CHECK(f.with_binding(Op::end, first).status == Status::ok);
    CHECK(f.pairing.retired_slot && *f.pairing.retired_slot == 0 && f.read(0).state == State::empty);
    CHECK(f.read(0, Op::read_blocked).binding.peer == DirectIdentity{});
    CHECK(f.with_binding(Op::block, second).status == Status::ok);
    CHECK(f.read(1).state == State::empty && f.read(0, Op::read_blocked).binding.peer == second.peer);
}

// D-295: Remove from contacts (26) and contacts-only (27); D-296: starting
// again (28) belongs to people nearby, through the real owner and codec.
struct TrustStore final : DirectTrustStorage {
    std::optional<std::array<std::uint8_t, DirectTrust::kRecordBytes>> durable;
    bool fail{false};
    Load load(std::uint8_t* out, std::size_t) override {
        if (!durable) return Load::absent;
        std::copy(durable->begin(), durable->end(), out);
        return Load::present;
    }
    bool save(const std::uint8_t* bytes, std::size_t size) override {
        if (fail) return false;
        durable.emplace();
        std::copy_n(bytes, size, durable->begin());
        return true;
    }
};

void remove_contacts_only_and_start_again() {
    scenario = "D-295 forget, contacts-only, again";
    Fixture f;
    DirectConfigurationCommand only{Op::contacts_only};
    CHECK(f.run(only).status == Status::unavailable);  // no trust list on this board
    TrustStore store;
    DirectTrust trust{store};
    f.owner.bind_trust(&trust);
    const auto chat = contact(0x61);
    f.accepted(chat);
    DirectConfigurationCommand forget{Op::forget};
    forget.binding.peer = chat.peer;
    CHECK(f.run(forget).status == Status::refused);  // the chat is still here
    // Starting again goes to people nearby; without it here, unavailable.
    DirectConfigurationCommand again{Op::again};
    again.binding.peer = chat.peer;
    CHECK(f.run(again).status == Status::unavailable);
    CHECK(f.read(0).state == State::accepted);
    CHECK(f.with_binding(Op::end, chat).status == Status::ok && f.read(0).state == State::empty);
    CHECK(trust.contains(chat.peer));
    CHECK(f.run(forget).status == Status::ok && !trust.contains(chat.peer));
    // D-309 (I-340): Block by key through the codec: refused once removed (unknown), ok for a contact.
    DirectConfigurationCommand block_key{Op::block_key};
    block_key.binding.peer = chat.peer;
    CHECK(f.run(block_key).status == Status::refused);
    CHECK(trust.add(chat.peer));
    CHECK(f.run(block_key).status == Status::ok && f.owner.blocked(chat.peer));
    // Read, on, off; an unsaved change is unavailable.
    CHECK(f.run(only).status == Status::ok && f.run(only).contacts_only == 0);
    only.contacts_only = 2;
    auto result = f.run(only);
    CHECK(result.status == Status::ok && result.contacts_only == 1 && trust.contacts_only());
    only.contacts_only = 1;
    store.fail = true;
    CHECK(f.run(only).status == Status::unavailable);
    store.fail = false;
    result = f.run(only);
    CHECK(result.status == Status::ok && result.contacts_only == 0 && !trust.contacts_only());
}

void send_waits_for_the_radio_route() {
    scenario = "send waits for the radio route";
    Fixture f;
    const auto b = contact(0x71);
    f.accepted(b);
    f.pairing.sessions[b.scope] = 2;
    CHECK(f.owner.activate(b) == DirectResult::ok);
    DirectConfigurationCommand send{Op::send};
    send.text.slot = 0;
    send.text.generation = f.read(0).generation;
    send.text.message_id = 1;
    send.text.size = 2;
    send.text.bytes[0] = 'h';
    send.text.bytes[1] = 'i';
    CHECK(f.run(send).status == Status::unavailable);
    DirectConfigurationCommand where{Op::location};
    where.text.slot = 0;
    where.text.generation = send.text.generation;
    CHECK(f.run(where).status == Status::unavailable);
    DirectConfigurationCommand stored{Op::collected};
    stored.text.slot = 0;
    stored.text.generation = send.text.generation;
    stored.text.message_id = 4;
    CHECK(f.run(stored).status == Status::unavailable);
}

void send_and_polls_reach_the_radio_route() {
    scenario = "send and polls reach the radio route";
    // The board's radio route, as the owner sees it: it records each call and
    // answers what the test sets.
    struct Traffic final : DirectTrafficPort {
        DirectResult answer{DirectResult::ok};
        std::size_t slot{99};
        std::uint64_t generation{};
        std::uint32_t id{};
        std::size_t size{};
        DirectResult send(std::size_t s, std::uint64_t g, std::uint32_t i, const std::uint8_t*,
                          std::size_t n) override {
            slot = s; generation = g; id = i; size = n;
            return answer;
        }
        unsigned urgent{0};
        DirectResult send_first(std::size_t s, std::uint64_t g, std::uint32_t i, const std::uint8_t* bytes,
                                std::size_t n) override {
            ++urgent;
            return send(s, g, i, bytes, n);
        }
        DirectResult received(std::size_t s, std::uint64_t g, std::uint32_t after,
                              DirectReceivedText& out) override {
            slot = s; generation = g; id = after;
            if (answer != DirectResult::ok) return answer;
            out = {};
            out.slot = static_cast<std::uint8_t>(s);
            out.generation = g;
            out.message_id = after + 1;
            out.sender_id = 0x1234;
            out.size = 1;
            out.bytes[0] = 'x';
            return answer;
        }
        DirectResult delivery(std::size_t s, std::uint64_t g, std::uint32_t i,
                              DirectConfigurationDelivery& out) override {
            slot = s; generation = g; id = i;
            out = DirectConfigurationDelivery::delivered;
            return answer;
        }
        // Requirement 7: the slot it reports (wrong_slot names another one).
        bool wrong_slot{false};
        DirectResult location(std::size_t s, std::uint64_t g, DirectLocationPin& out) override {
            slot = s; generation = g; id = 0;
            if (answer != DirectResult::ok) return answer;
            out = {};
            out.slot = static_cast<std::uint8_t>(wrong_slot ? s + 1 : s);
            out.generation = g;
            out.current = false;
            out.age_seconds = 751;  // just past current (D-288: 750 s)
            out.latitude_e4 = -337000;
            out.longitude_e4 = 1512000;
            return answer;
        }
        // I-213: the receipt the phone asks the board to hold.
        DirectResult collected(std::size_t s, std::uint64_t g, std::uint32_t i) override {
            slot = s; generation = g; id = i;
            return answer;
        }
    } traffic;
    Fixture f;
    ConfigurationDirectOwner routed{f.authority, f.owner, f.link, &traffic};
    const auto run = [&](const DirectConfigurationCommand& c) {
        ++f.authority.value.now_ms;
        const auto result = routed.execute(f.authority.value.context, c, f.authority.value.now_ms);
        std::array<std::uint8_t, kConfigurationPayloadBytes> bytes{};
        CHECK(result.operation == c.operation);
        CHECK(encode_direct_configuration_result(result, bytes.data(), bytes.size()).encoded());
        return result;
    };
    DirectConfigurationCommand send{Op::send};
    send.text.slot = 2;
    send.text.generation = 9;
    send.text.message_id = 5;
    send.text.size = 2;
    send.text.bytes[0] = 'h';
    send.text.bytes[1] = 'i';
    CHECK(run(send).status == Status::ok);
    CHECK(traffic.slot == 2 && traffic.generation == 9 && traffic.id == 5 && traffic.size == 2);
    traffic.answer = DirectResult::busy;
    CHECK(run(send).status == Status::busy);
    // I-563: an urgent text (32) takes its own way, with the same answers.
    CHECK(traffic.urgent == 0);
    send.operation = Op::send_first;
    send.text.message_id = 6;
    CHECK(run(send).status == Status::busy && traffic.urgent == 1 && traffic.id == 6 && traffic.size == 2);
    traffic.answer = DirectResult::ok;
    CHECK(run(send).status == Status::ok && traffic.urgent == 2);
    traffic.answer = DirectResult::busy;

    DirectConfigurationCommand poll{Op::received};
    poll.text.slot = 3;
    poll.text.generation = 7;
    poll.text.message_id = 4;
    CHECK(run(poll).status == Status::busy && traffic.id == 4);  // nothing new: a bare status
    traffic.answer = DirectResult::ok;
    const auto got = run(poll);
    CHECK(got.status == Status::ok && got.text.slot == 3 && got.text.generation == 7 &&
          got.text.message_id == 5 && got.text.sender_id == 0x1234 && got.text.size == 1);

    DirectConfigurationCommand delivery{Op::delivery};
    delivery.text.slot = 3;
    delivery.text.generation = 7;
    delivery.text.message_id = 11;
    const auto phase = run(delivery);
    CHECK(phase.status == Status::ok && phase.phase == DirectConfigurationDelivery::delivered &&
          phase.text.message_id == 11 && phase.text.generation == 7);
    traffic.answer = DirectResult::stale;
    CHECK(run(delivery).status == Status::stale);

    // Requirement 7: the location poll reaches the route and returns only the
    // exact conversation the phone named.
    DirectConfigurationCommand where{Op::location};
    where.text.slot = 4;
    where.text.generation = 6;
    traffic.answer = DirectResult::busy;
    CHECK(run(where).status == Status::busy && traffic.slot == 4 && traffic.generation == 6);
    traffic.answer = DirectResult::ok;
    const auto pin = run(where);
    CHECK(pin.status == Status::ok && pin.location.slot == 4 && pin.location.generation == 6 &&
          !pin.location.current && pin.location.age_seconds == 751 && pin.location.latitude_e4 == -337000 &&
          pin.location.longitude_e4 == 1512000);
    traffic.wrong_slot = true;
    const auto other = run(where);
    CHECK(other.status == Status::stale && other.location.latitude_e4 == 0);
    traffic.wrong_slot = false;

    // I-213: collected reaches the route with the sender id; a plain answer.
    DirectConfigurationCommand stored{Op::collected};
    stored.text.slot = 1;
    stored.text.generation = 8;
    stored.text.message_id = 0x7fffffff;
    const auto held = run(stored);
    CHECK(held.status == Status::ok && traffic.slot == 1 && traffic.generation == 8 && traffic.id == 0x7fffffff);
    traffic.answer = DirectResult::busy;
    CHECK(run(stored).status == Status::busy);
    traffic.answer = DirectResult::stale;
    // A storage failure gates the route like every other command.
    Fixture broken;
    broken.storage.fail_read = true;
    ConfigurationDirectOwner gated{broken.authority, broken.owner, broken.link, &traffic};
    ++broken.authority.value.now_ms;
    traffic.slot = 99;
    CHECK(gated.execute(broken.authority.value.context, send, broken.authority.value.now_ms).status ==
          Status::unavailable && traffic.slot == 99);
}

void catalog_survives_a_restart() {
    scenario = "catalog survives a restart";
    Fixture f;
    const auto b = contact(0x81);
    f.accepted(b);
    DirectConversationOwner restarted{f.storage, f.pairing, f.packets};
    ConfigurationDirectOwner backend{f.authority, restarted, f.link};
    ++f.authority.value.now_ms;
    DirectConfigurationCommand read{Op::read};
    const auto result = backend.execute(f.authority.value.context, read, f.authority.value.now_ms);
    CHECK(result.status == Status::ok && result.state == State::accepted && result.binding == wire(b));
}

// D-271: the approval operations answer the board's approval slots.
struct ApprovalFixture {
    opentrail::security::test_support::FakeSecureRandomSource random;
    PhoneApprovalAuthority approvals{random};
    Kv storage;
    Pairing pairing;
    Packets packets;
    Authority authority;
    Link link;
    DirectConversationOwner owner{storage, pairing, packets};
    ConfigurationDirectOwner backend{authority, owner, link, nullptr, &approvals};
    ApprovalKey local{}, peer{}, value{};

    ApprovalFixture() {
        std::vector<std::uint8_t> bytes(opentrail::security::test_support::FakeSecureRandomSource::kScriptCapacity);
        for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<std::uint8_t>(0x30 + i);
        CHECK(random.load_bytes(bytes.data(), bytes.size()));
        random.set_state(opentrail::security::EntropyState::ready);
        local.fill(0x11);
        peer.fill(0x22);
        value.fill(0x33);
    }
    ApprovalOwner who() const {
        return {authority.value.context.owner, authority.value.context.owner_generation};
    }
    ApprovalAttempt open(std::uint64_t window = 60000) {
        const auto attempt = approvals.open(who(), ApprovalKind::board_pair, local, peer, value,
                                            authority.value.now_ms, authority.value.now_ms + window);
        CHECK(attempt);
        return *attempt;
    }
    DirectConfigurationResult run(const DirectConfigurationCommand& command,
                                  std::optional<std::uint64_t> admitted = std::nullopt) {
        ++authority.value.now_ms;
        const auto result = backend.execute(authority.value.context, command,
                                            admitted ? *admitted : authority.value.now_ms);
        CHECK(result.operation == command.operation);
        std::array<std::uint8_t, kConfigurationPayloadBytes> bytes{};
        CHECK(encode_direct_configuration_result(result, bytes.data(), bytes.size()).encoded());
        return result;
    }
    DirectConfigurationResult approve(const ApprovalAttempt& attempt, std::uint8_t kind = 7,
                                      std::optional<ApprovalKey> named_peer = std::nullopt) {
        DirectConfigurationCommand c{Op::approve};
        c.approval.attempt = attempt;
        c.approval.kind = kind;
        c.approval.peer = named_peer ? *named_peer : peer;
        c.approval.value = value;
        return run(c);
    }
    DirectConfigurationResult reject(const ApprovalAttempt& attempt) {
        DirectConfigurationCommand c{Op::reject};
        c.approval.attempt = attempt;
        return run(c);
    }
};

void approval_ops_without_an_authority_are_unavailable() {
    scenario = "approval ops without an authority are unavailable";
    Fixture f;
    DirectConfigurationCommand approve{Op::approve}, reject{Op::reject};
    approve.approval.attempt.fill(1);
    approve.approval.kind = 7;
    approve.approval.peer.fill(2);
    reject.approval.attempt.fill(1);
    CHECK(f.run({Op::approval}).status == Status::unavailable);
    CHECK(f.run(approve).status == Status::unavailable);
    CHECK(f.run(reject).status == Status::unavailable);
    CHECK(f.pairing.begins == 0 && f.storage.commits == 0);
}

void approval_reads_the_oldest_open_slot() {
    scenario = "approval reads the oldest open slot";
    ApprovalFixture f;
    CHECK(f.run({Op::approval}).status == Status::busy);  // no slot open
    const auto attempt = f.open();
    const auto shown = f.run({Op::approval});
    CHECK(shown.status == Status::ok && shown.approval.attempt == attempt && shown.approval.kind == 7 &&
          shown.approval.local == f.local && shown.approval.peer == f.peer && shown.approval.value == f.value &&
          shown.approval.remaining_ms == 59999);
    CHECK(f.approve(attempt).status == Status::ok);
    CHECK(f.run({Op::approval}).status == Status::busy);  // answered
    // The chat catalog is not needed for the board's slots.
    f.storage.fail_read = true;
    CHECK(f.run({Op::approval}).status == Status::busy);
}

void approve_answers_exactly() {
    scenario = "approve answers exactly";
    ApprovalFixture f;
    auto unknown = f.open();
    const auto attempt = unknown;
    unknown[0] ^= 1;
    CHECK(f.approve(unknown).status == Status::stale);
    CHECK(f.run({Op::approval}).status == Status::ok);  // the real slot stays open
    CHECK(f.approve(attempt, 9).status == Status::refused);  // not a kind: refused before the slots
    CHECK(f.run({Op::approval}).status == Status::ok);
    CHECK(f.approve(attempt).status == Status::ok);
    CHECK(f.approvals.approved(attempt, f.who(), f.authority.value.now_ms));
    CHECK(f.approve(attempt).status == Status::stale);  // once only

    ApprovalKey other = f.peer;
    other[31] ^= 1;
    const auto wrong = f.open();
    CHECK(f.approve(wrong, 7, other).status == Status::refused);
    CHECK(f.run({Op::approval}).status == Status::busy && f.approve(wrong).status == Status::stale);
    const auto kind = f.open();
    CHECK(f.approve(kind, 1).status == Status::refused);
    CHECK(!f.approvals.alive(kind, f.who(), f.authority.value.now_ms));

    const auto late = f.open(10);
    f.authority.value.now_ms += 10;
    CHECK(f.approve(late).status == Status::expired);
    CHECK(f.approve(late).status == Status::stale);
}

void reject_closes_the_slot() {
    scenario = "reject closes the slot";
    ApprovalFixture f;
    const auto attempt = f.open();
    CHECK(f.reject(attempt).status == Status::ok);
    CHECK(f.run({Op::approval}).status == Status::busy && f.reject(attempt).status == Status::stale);
    CHECK(f.approve(attempt).status == Status::stale);
    const auto late = f.open(10);
    f.authority.value.now_ms += 10;
    CHECK(f.reject(late).status == Status::expired);
}

void approval_ops_only_for_the_current_protected_context() {
    scenario = "approval ops only for the current protected context";
    ApprovalFixture f;
    const auto attempt = f.open();
    DirectConfigurationCommand approve{Op::approve};
    approve.approval.attempt = attempt;
    approve.approval.kind = 7;
    approve.approval.peer = f.peer;
    approve.approval.value = f.value;
    // A stale admission, another context, or a disconnected link: refused,
    // and the slot is untouched.
    const auto stale_admission = f.authority.value.now_ms;
    f.authority.value.now_ms += DeviceNameOwner::admission_lifetime_ms + 10;
    CHECK(f.run(approve, stale_admission).status == Status::refused);
    CHECK(f.run({Op::approval}, stale_admission).status == Status::refused);
    auto other = f.authority.value.context;
    ++other.session_nonce;
    CHECK(f.backend.execute(other, approve, f.authority.value.now_ms).status == Status::refused);
    f.authority.value.phase = DeviceNamePhase::disconnected;
    CHECK(f.run(approve).status == Status::refused);
    f.authority.value.phase = DeviceNamePhase::ready;  // Ready is connected too
    CHECK(f.approvals.alive(attempt, f.who(), f.authority.value.now_ms));
    CHECK(f.run(approve).status == Status::ok);
}

void another_owner_generation_cannot_read_or_answer() {
    scenario = "another owner generation cannot read or answer";
    ApprovalFixture f;
    const auto opened_for = f.who();
    const auto attempt = f.open();
    ++f.authority.value.context.owner_generation;  // the phone owner changed
    CHECK(f.run({Op::approval}).status == Status::busy);
    CHECK(f.approve(attempt).status == Status::stale);
    CHECK(!f.approvals.alive(attempt, opened_for, f.authority.value.now_ms));  // and the slot is closed
    // An owner context with no owner answers unavailable.
    ApprovalFixture g;
    g.authority.value.context.owner = 0;
    CHECK(g.run({Op::approval}).status == Status::unavailable);
}

}  // namespace

// D-271 checkpoint 2: OTDC 19-25 go to the board's discovery port, only for
// the current protected context, and answer unavailable without one.
struct RecordingDiscovery final : DirectDiscoveryPort {
    unsigned calls{0};
    DirectConfigurationOperation last{Op::review};
    DirectConfigurationResult discovery(const DirectConfigurationCommand& c, std::uint64_t) override {
        ++calls;
        last = c.operation;
        return {c.operation, Status::busy};
    }
    // A waiting start: role (initiator) and code.
    std::optional<std::pair<bool, std::uint32_t>> waiting;
    unsigned asked{0};
    bool start_waiting(bool initiator, std::uint32_t code, std::uint64_t) override {
        ++asked;
        return waiting && waiting->first == initiator && waiting->second == code;
    }
};

// D-271 review of #419: a begin for a people-nearby start (role 3 or 4) never
// falls back to a plain code pairing. Without a discovery port, or without
// that start waiting now, it is refused before the pairing hears of it; with
// one it reaches the pairing marked as people nearby, with the plain role.
void a_people_nearby_begin_needs_its_start() {
    scenario = "a people-nearby begin needs its start";
    Fixture f;
    DirectConfigurationCommand c{Op::begin};
    c.role = 3;
    c.code = 481207;
    CHECK(f.run(c).status == Status::unavailable);  // no discovery port
    RecordingDiscovery port;
    ConfigurationDirectOwner backend{f.authority, f.owner, f.link, nullptr, nullptr, &port};
    const auto run = [&](const DirectConfigurationCommand& command) {
        ++f.authority.value.now_ms;
        return backend.execute(f.authority.value.context, command, f.authority.value.now_ms);
    };
    CHECK(run(c).status == Status::refused);  // nothing waiting
    port.waiting = std::pair<bool, std::uint32_t>{false, 481207};
    CHECK(run(c).status == Status::refused);  // the other role
    port.waiting = std::pair<bool, std::uint32_t>{true, 481208};
    CHECK(run(c).status == Status::refused);  // another code
    CHECK(f.pairing.begins == 0 && port.asked == 3);
    port.waiting = std::pair<bool, std::uint32_t>{true, 481207};
    CHECK(run(c).status == Status::ok);
    CHECK(f.pairing.begins == 1 && f.pairing.pending.people_nearby &&
          f.pairing.pending.role == CompanionEnrollmentRole::initiator && f.pairing.pending.pairing_code == 481207);
    // A plain begin never asks for a start and is never marked.
    Fixture plain;
    RecordingDiscovery other;
    ConfigurationDirectOwner plain_backend{plain.authority, plain.owner, plain.link, nullptr, nullptr, &other};
    DirectConfigurationCommand join{Op::begin};
    join.role = 2;
    join.code = 654321;
    ++plain.authority.value.now_ms;
    CHECK(plain_backend.execute(plain.authority.value.context, join, plain.authority.value.now_ms).status == Status::ok);
    CHECK(other.asked == 0 && plain.pairing.begins == 1 && !plain.pairing.pending.people_nearby);
    // Role 4 is the join side; role 5 is not a role.
    Fixture joiner;
    RecordingDiscovery waiting_join;
    waiting_join.waiting = std::pair<bool, std::uint32_t>{false, 999999};
    ConfigurationDirectOwner join_backend{joiner.authority, joiner.owner, joiner.link, nullptr, nullptr, &waiting_join};
    DirectConfigurationCommand four{Op::begin};
    four.role = 5;
    four.code = 999999;
    ++joiner.authority.value.now_ms;
    CHECK(join_backend.execute(joiner.authority.value.context, four, joiner.authority.value.now_ms).status == Status::refused);
    four.role = 4;
    ++joiner.authority.value.now_ms;
    CHECK(join_backend.execute(joiner.authority.value.context, four, joiner.authority.value.now_ms).status == Status::ok);
    CHECK(joiner.pairing.pending.people_nearby && joiner.pairing.pending.role == CompanionEnrollmentRole::responder);
}

void discovery_ops_reach_the_discovery_port() {
    scenario = "discovery ops reach the discovery port";
    Fixture f;
    for (std::uint8_t op = 19; op <= 25; ++op) {
        DirectConfigurationCommand c{static_cast<Op>(op)};
        CHECK(f.run(c).status == Status::unavailable);  // no port
    }
    RecordingDiscovery port;
    ConfigurationDirectOwner backend{f.authority, f.owner, f.link, nullptr, nullptr, &port};
    for (std::uint8_t op = 19; op <= 25; ++op) {
        DirectConfigurationCommand c{static_cast<Op>(op)};
        ++f.authority.value.now_ms;
        const auto r = backend.execute(f.authority.value.context, c, f.authority.value.now_ms);
        CHECK(r.status == Status::busy && port.last == c.operation);
    }
    CHECK(port.calls == 7);
    // A command admitted under another context never reaches it.
    auto other = f.authority.value.context;
    ++other.session_nonce;
    CHECK(backend.execute(other, {Op::search}, f.authority.value.now_ms).status == Status::refused);
    CHECK(port.calls == 7 && f.pairing.begins == 0 && f.storage.commits == 0);
}

// I-538: End chat while someone shares: the read says ended only to an app
// that knows it; an older app sees an open chat, and its text opens it again.
void an_ended_chat_reads_as_the_app_understands() {
    scenario = "an ended chat reads as the app understands";
    struct Store final : DirectEndedChatsStorage {
        Load load(std::uint8_t*, std::size_t) override { return Load::absent; }
        bool save(const std::uint8_t*, std::size_t) override { return true; }
    } store;
    struct Shares final : DirectSharePort {
        bool needed{true};
        bool link_needed(std::size_t, const DirectBinding&) override { return needed; }
        bool known_to_share(std::size_t, const DirectBinding&) override { return needed; }
        void chat_ended(std::size_t, const DirectBinding&) override {}
    } shares;
    struct Traffic final : DirectTrafficPort {
        unsigned sent{0};
        DirectResult send(std::size_t, std::uint64_t, std::uint32_t, const std::uint8_t*, std::size_t) override {
            ++sent;
            return DirectResult::ok;
        }
        DirectResult received(std::size_t, std::uint64_t, std::uint32_t, DirectReceivedText&) override {
            return DirectResult::busy;
        }
        DirectResult delivery(std::size_t, std::uint64_t, std::uint32_t, DirectConfigurationDelivery&) override {
            return DirectResult::refused;
        }
        DirectResult location(std::size_t, std::uint64_t, DirectLocationPin&) override { return DirectResult::busy; }
        DirectResult collected(std::size_t, std::uint64_t, std::uint32_t) override { return DirectResult::busy; }
    } traffic;
    Fixture f;
    DirectEndedChats ended{store};
    f.owner.bind_ended(&ended, &shares);
    ConfigurationDirectOwner routed{f.authority, f.owner, f.link, &traffic};
    const auto run = [&](const DirectConfigurationCommand& c) {
        ++f.authority.value.now_ms;
        const auto result = routed.execute(f.authority.value.context, c, f.authority.value.now_ms);
        std::array<std::uint8_t, kConfigurationPayloadBytes> bytes{};
        CHECK(encode_direct_configuration_result(result, bytes.data(), bytes.size()).encoded());
        return result;
    };
    const auto b = contact(0x51);
    const auto named = [&](Op op) {
        DirectConfigurationCommand c{op};
        c.binding = wire(b);
        return run(c).status;
    };
    const auto state = [&] { return run({Op::read}).state; };
    f.accepted(b);
    constexpr auto knows = feature_bit(Feature::location_after_end);
    routed.app_features(knows);
    CHECK(named(Op::reopen) == Status::stale);
    CHECK(named(Op::end_chat) == Status::ok && named(Op::end_chat) == Status::ok);
    CHECK(state() == State::ended);  // no keys yet: generation 0
    routed.app_features(0);
    CHECK(state() == State::accepted);
    f.pairing.sessions[b.scope] = 1;
    CHECK(f.owner.activate(b) == DirectResult::ok);
    CHECK(state() == State::ready);
    routed.app_features(knows);
    const auto read = run({Op::read});
    CHECK(read.state == State::ended && read.generation != 0 && read.binding == wire(b));
    CHECK(named(Op::reopen) == Status::ok && state() == State::ready);
    CHECK(named(Op::end_chat) == Status::ok && state() == State::ended);
    DirectConfigurationCommand send{Op::send};
    send.text.generation = read.generation + 1;
    send.text.message_id = 1;
    send.text.size = 1;
    send.text.bytes[0] = 'x';
    routed.app_features(0);
    (void)run(send);
    CHECK(f.owner.ended(0));  // another generation is not this chat
    send.text.generation = read.generation;
    CHECK(run(send).status == Status::ok && traffic.sent == 2 && !f.owner.ended(0));
    routed.app_features(knows);
    shares.needed = false;
    CHECK(named(Op::end_chat) == Status::ok && state() == State::empty);
}

// I-539: the statuses of a code that was not proven, and what an app without
// feature bit 20 reads instead.
void a_code_not_proven_as_the_app_understands() {
    scenario = "a code not proven as the app understands";
    for (const bool knows : {false, true}) {
        Fixture f;
        f.backend.app_features(knows ? feature_bit(Feature::chat_code_proof) : ~feature_bit(Feature::chat_code_proof));
        const auto b = contact(0x31);
        const auto start = [&] {
            f.pairing.ended = false;
            f.pairing.outcome = DirectCodeOutcome::none;
            f.pairing.review.reset();
            CHECK(f.begin().status == Status::ok);
        };
        const auto end = [&](DirectCodeOutcome outcome) {
            f.pairing.outcome = outcome;
            f.pairing.ended = true;
        };
        start();
        end(DirectCodeOutcome::wrong_code);
        CHECK(f.run({Op::review}).status == (knows ? Status::wrong_code : Status::refused));
        CHECK(f.run({Op::review}).status == Status::stale);
        start();
        f.pairing.review = b;
        CHECK(f.with_binding(Op::accept, b).status == Status::ok);
        end(DirectCodeOutcome::wrong_code);
        CHECK(f.with_binding(Op::finish, b).status == (knows ? Status::wrong_code : Status::refused));
        start();
        end(DirectCodeOutcome::other_needs_update);
        CHECK(f.run({Op::review}).status == (knows ? Status::other_needs_update : Status::refused));
        // Only review carries it (every result here must encode).
        start();
        end(DirectCodeOutcome::other_needs_update);
        CHECK(f.with_binding(Op::accept, b).status == (knows ? Status::expired : Status::refused));
        f.pairing.attempt_allowed = false;
        CHECK(f.begin().status == (knows ? Status::try_later : Status::busy));
    }
}

int main() {
    void (*const tests[])() = {
        attachment_and_storage_gate_every_command,
        begin_routes_only_a_valid_role_and_code,
        review_and_accept_name_exactly_the_reviewed_peer,
        read_reports_ready_only_with_a_live_traffic_grant,
        read_carries_the_other_devices_own_name,
        decline_ends_the_attempt_without_storage,
        block_from_invitation_then_unblock,
        end_and_block_retire_an_accepted_conversation,
        send_waits_for_the_radio_route,
        send_and_polls_reach_the_radio_route,
        catalog_survives_a_restart,
        approval_ops_without_an_authority_are_unavailable,
        approval_reads_the_oldest_open_slot,
        approve_answers_exactly,
        reject_closes_the_slot,
        approval_ops_only_for_the_current_protected_context,
        another_owner_generation_cannot_read_or_answer,
        discovery_ops_reach_the_discovery_port,
        a_people_nearby_begin_needs_its_start,
        remove_contacts_only_and_start_again,
        an_ended_chat_reads_as_the_app_understands,
        a_code_not_proven_as_the_app_understands,
    };
    for (const auto test : tests) test();
    std::cout << "PASS " << std::size(tests) << " direct configuration backend groups\n";
    return 0;
}
