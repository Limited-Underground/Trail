// D-271: the board-pairing review pages approved by the board's own phone
// (PhoneReviewApprover over the real PhoneApprovalAuthority).
#include "opentrail/phone_review_approver.hpp"

#include <cstdlib>
#include <iostream>
#include <vector>

#include "fake_secure_random.hpp"

namespace {
using namespace opentrail::companion;
namespace se = opentrail::security_evaluation;
using opentrail::security::EntropyState;
using opentrail::security::test_support::FakeSecureRandomSource;

const char* scenario = "setup";
void check(bool condition, const char* expression, int line) {
    if (condition) return;
    std::cerr << "FAIL " << scenario << " at line " << line << ": " << expression << '\n';
    std::exit(EXIT_FAILURE);
}
#define CHECK(value) check(static_cast<bool>(value), #value, __LINE__)

struct Owner final : DeviceNameAuthoritySource {
    DeviceNameAuthority value{DeviceNamePhase::connected, {1, 2, 11, 3, 5, 6, 7}, 1000};
    DeviceNameAuthority current() noexcept override { return value; }
    ApprovalOwner id() const { return {value.context.owner, value.context.owner_generation}; }
};

ApprovalKey key(std::uint8_t fill) {
    ApprovalKey k{};
    k.fill(fill);
    return k;
}
const ApprovalKey kLocal = key(0x11), kPeer = key(0x22), kTranscript = key(0x33);

se::FingerprintReviewFrame page(std::uint64_t revision, bool peer, const ApprovalKey& subject,
                                se::EnrollmentDisplayPurpose purpose = se::EnrollmentDisplayPurpose::identity_review) {
    se::FingerprintReviewFrame frame{};
    frame.purpose = purpose;
    frame.peer_page = peer;
    frame.revision = revision;
    frame.group = 9;
    frame.subject = subject;
    return frame;
}
se::FingerprintReviewFrame code(std::uint64_t revision) {
    return page(revision, true, kTranscript, se::EnrollmentDisplayPurpose::transcript_confirmation);
}

struct Fixture {
    FakeSecureRandomSource random;
    PhoneApprovalAuthority authority{random};
    Owner owner;
    std::optional<PhoneReviewApprover> approver;
    Fixture() {
        std::vector<std::uint8_t> bytes(FakeSecureRandomSource::kScriptCapacity);
        for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<std::uint8_t>(0x40 + i);
        CHECK(random.load_bytes(bytes.data(), bytes.size()));
        random.set_state(EntropyState::ready);
        approver.emplace(authority, owner);
    }
    std::uint64_t now() const { return owner.value.now_ms; }
    // MY ID (revision 1), then PEER ID (revision 2): returns the open slot.
    ApprovalView to_peer_page() {
        CHECK(approver->shown(page(1, false, kLocal)));
        CHECK(approver->shown(page(2, true, kPeer)));
        const auto view = authority.pending(owner.id(), now());
        CHECK(view);
        return *view;
    }
    ApprovalAnswer phone_approves(const ApprovalView& view, const ApprovalKey& peer = kPeer) {
        return authority.approve(owner.id(), {view.attempt, view.kind, peer, view.value}, now() + 1);
    }
};

void my_id_page_is_approved_once_visible() {
    scenario = "MY ID page is approved once visible";
    Fixture f;
    CHECK(!f.approver->approved(1, f.now()));  // nothing shown yet
    CHECK(!f.approver->shown(page(0, false, kLocal)));  // a page that is not visible
    CHECK(f.approver->shown(page(1, false, kLocal)));
    CHECK(f.approver->approved(1, f.now()) && !f.approver->approved(2, f.now()) && !f.approver->approved(0, f.now()));
    CHECK(!f.approver->refused(1, f.now()) && !f.approver->waiting_for_phone());
    CHECK(!f.authority.pending(f.owner.id(), f.now()));  // no slot for MY ID
}

void peer_page_opens_a_slot_naming_the_full_keys() {
    scenario = "PEER page opens a slot naming the full keys";
    Fixture f;
    const auto view = f.to_peer_page();
    CHECK(view.kind == ApprovalKind::board_pair && view.local == kLocal && view.peer == kPeer &&
          view.value == ApprovalKey{} && view.remaining_ms == PhoneApprovalAuthority::kMaximumWindowMs);
    CHECK(!f.approver->approved(2, f.now()) && f.approver->waiting_for_phone() && !f.approver->refused(2, f.now()));
    // Only the slot's own owner sees it.
    CHECK(!f.authority.pending({11, 4}, f.now()) && !f.authority.pending({12, 3}, f.now()));
    // A custom kind is what the slot names.
    Fixture g;
    g.approver.emplace(g.authority, g.owner, ApprovalKind::chat_in);
    CHECK(g.to_peer_page().kind == ApprovalKind::chat_in);
}

void peer_page_needs_exactly_that_slot_approved() {
    scenario = "PEER page needs exactly that slot approved";
    {
        Fixture f;
        const auto view = f.to_peer_page();
        CHECK(f.phone_approves(view) == ApprovalAnswer::approved);
        f.owner.value.now_ms += 2;
        CHECK(f.approver->approved(2, f.now()) && !f.approver->waiting_for_phone());
        CHECK(!f.approver->approved(1, f.now()) && !f.approver->approved(3, f.now()));  // only that page
        CHECK(!f.approver->refused(2, f.now()));  // an approved page is never refused
    }
    {
        // An approval naming another peer refuses and closes the slot.
        Fixture f;
        const auto view = f.to_peer_page();
        CHECK(f.phone_approves(view, key(0x23)) == ApprovalAnswer::refused);
        f.owner.value.now_ms += 2;
        CHECK(!f.approver->approved(2, f.now()) && f.approver->refused(2, f.now()));
        CHECK(!f.approver->refused(1, f.now()) && !f.approver->refused(0, f.now()));  // only the page on screen
    }
    {
        // Another slot approved does not approve this page.
        Fixture f;
        const auto view = f.to_peer_page();
        const auto other = f.authority.open(f.owner.id(), ApprovalKind::board_pair, kLocal, key(0x44), ApprovalKey{},
                                            f.now(), f.now() + 1000);
        CHECK(other && f.authority.approve(f.owner.id(), {*other, ApprovalKind::board_pair, key(0x44), {}},
                                           f.now() + 1) == ApprovalAnswer::approved);
        CHECK(!f.approver->approved(2, f.now() + 1) && f.authority.alive(view.attempt, f.owner.id(), f.now() + 1));
    }
}

void phone_reject_refuses_the_page() {
    scenario = "phone reject refuses the page";
    Fixture f;
    const auto view = f.to_peer_page();
    CHECK(f.authority.reject(f.owner.id(), view.attempt, f.now() + 1) == ApprovalAnswer::rejected);
    f.owner.value.now_ms += 2;
    CHECK(f.approver->refused(2, f.now()) && !f.approver->approved(2, f.now()));
    // A slot that expires is refused too.
    Fixture g;
    g.to_peer_page();
    CHECK(!g.approver->refused(2, g.now() + 1));
    g.owner.value.now_ms += PhoneApprovalAuthority::kMaximumWindowMs;
    CHECK(g.approver->refused(2, g.now()) && !g.approver->approved(2, g.now()));
    // So is a slot closed because a new owner generation answered.
    Fixture h;
    const auto other = h.to_peer_page();
    CHECK(h.authority.reject({11, 4}, other.attempt, h.now() + 1) == ApprovalAnswer::stale);
    CHECK(h.approver->refused(2, h.now() + 1));
}

void code_page_follows_the_approved_peer_page() {
    scenario = "COMPARE CODE page follows the approved PEER page";
    {
        // PEER page never approved: the code page is refused.
        Fixture f;
        f.to_peer_page();
        CHECK(!f.approver->shown(code(1)));
        CHECK(!f.approver->approved(1, f.now()));
    }
    {
        // Approved in the authority but never observed approved by the review:
        // the code page is still refused.
        Fixture f;
        const auto view = f.to_peer_page();
        CHECK(f.phone_approves(view) == ApprovalAnswer::approved);
        CHECK(!f.approver->shown(code(1)));
    }
    {
        Fixture f;
        const auto view = f.to_peer_page();
        CHECK(f.phone_approves(view) == ApprovalAnswer::approved);
        f.owner.value.now_ms += 2;
        CHECK(f.approver->approved(2, f.now()));
        CHECK(f.approver->shown(code(1)));  // a new lease: revisions start again
        CHECK(f.approver->approved(1, f.now()) && !f.approver->approved(2, f.now()) && !f.approver->refused(1, f.now()));
        CHECK(!f.authority.alive(view.attempt, f.owner.id(), f.now()));  // the PEER slot is closed
        CHECK(!f.authority.pending(f.owner.id(), f.now()));  // and the code page asks the phone nothing
    }
    {
        // A new MY ID page starts a new review: the earlier PEER approval no
        // longer counts for its code page.
        Fixture f;
        const auto view = f.to_peer_page();
        CHECK(f.phone_approves(view) == ApprovalAnswer::approved);
        f.owner.value.now_ms += 2;
        CHECK(f.approver->approved(2, f.now()));
        CHECK(f.approver->shown(page(1, false, kLocal)));
        CHECK(!f.approver->shown(code(2)));
    }
    {
        // ended() forgets the PEER approval too.
        Fixture f;
        const auto view = f.to_peer_page();
        CHECK(f.phone_approves(view) == ApprovalAnswer::approved);
        f.owner.value.now_ms += 2;
        CHECK(f.approver->approved(2, f.now()));
        f.approver->ended();
        CHECK(!f.approver->shown(code(1)));
    }
}

void ended_and_redraw_close_the_slot() {
    scenario = "ended and redraw close the slot";
    {
        Fixture f;
        const auto view = f.to_peer_page();
        f.approver->ended();
        CHECK(!f.authority.alive(view.attempt, f.owner.id(), f.now()) && !f.authority.pending(f.owner.id(), f.now()));
        CHECK(!f.approver->approved(2, f.now()) && !f.approver->refused(2, f.now()) && !f.approver->waiting_for_phone());
        CHECK(f.phone_approves(view) == ApprovalAnswer::stale);
    }
    {
        // Drawing the PEER page again opens a new slot and closes the old one.
        Fixture f;
        const auto first = f.to_peer_page();
        CHECK(f.approver->shown(page(3, true, kPeer)));
        const auto second = f.authority.pending(f.owner.id(), f.now());
        CHECK(second && second->attempt != first.attempt && !f.authority.alive(first.attempt, f.owner.id(), f.now()));
        CHECK(f.phone_approves(first) == ApprovalAnswer::stale);
        CHECK(!f.approver->approved(2, f.now() + 1) && !f.approver->approved(3, f.now() + 1));
    }
    {
        // Destroying the approver closes its slot.
        Fixture f;
        const auto view = f.to_peer_page();
        f.approver.reset();
        CHECK(!f.authority.alive(view.attempt, f.owner.id(), f.now()));
    }
}

void peer_page_needs_a_connected_owner() {
    scenario = "PEER page needs a connected owner";
    for (unsigned variant = 0; variant < 6; ++variant) {
        Fixture f;
        CHECK(f.approver->shown(page(1, false, kLocal)));
        if (variant == 0) f.owner.value.phase = DeviceNamePhase::disconnected;
        if (variant == 1) f.owner.value.phase = DeviceNamePhase::unavailable;
        if (variant == 2) f.owner.value.phase = DeviceNamePhase::revoked;
        if (variant == 3) f.owner.value.context.owner = 0;
        if (variant == 4) f.owner.value.context.owner_generation = 0;
        if (variant == 5) f.random.set_state(EntropyState::not_ready);
        CHECK(!f.approver->shown(page(2, true, kPeer)));
        CHECK(!f.approver->approved(2, f.now()) && !f.approver->refused(2, f.now()) && !f.approver->waiting_for_phone());
        f.owner.value = Owner{}.value;
        f.random.set_state(EntropyState::ready);
        CHECK(!f.authority.pending(f.owner.id(), f.now()));
    }
    {
        // A Ready attachment counts as connected.
        Fixture f;
        f.owner.value.phase = DeviceNamePhase::ready;
        f.to_peer_page();
    }
    {
        // The PEER page needs the MY ID page first (the slot names both keys).
        Fixture f;
        CHECK(!f.approver->shown(page(2, true, kPeer)));
        // And never the same key on both sides.
        CHECK(f.approver->shown(page(3, false, kPeer)));
        CHECK(!f.approver->shown(page(4, true, kPeer)));
    }
    {
        // The owner that approves must be the one the slot was opened for.
        Fixture f;
        const auto view = f.to_peer_page();
        f.owner.value.context.owner_generation = 4;
        CHECK(f.authority.approve(f.owner.id(), {view.attempt, view.kind, kPeer, view.value}, f.now() + 1) ==
              ApprovalAnswer::stale);
        CHECK(!f.approver->approved(2, f.now() + 1) && f.approver->refused(2, f.now() + 1));
    }
}
}  // namespace

void a_new_peer_page_forgets_the_earlier_peer_approval() {
    scenario = "a second PEER page in the same binding needs its own approval before COMPARE";
    Fixture f;
    const auto first = f.to_peer_page();  // LOCAL (1), PEER X (2)
    CHECK(f.phone_approves(first) == ApprovalAnswer::approved);
    f.owner.value.now_ms += 2;
    CHECK(f.approver->approved(2, f.now()));
    // PEER Y shown in the same binding: a new slot, not approved.
    const ApprovalKey other = key(0x44);
    CHECK(f.approver->shown(page(3, true, other)));
    CHECK(!f.approver->approved(3, f.now()));
    const auto second = f.authority.pending(f.owner.id(), f.now());
    CHECK(second && second->peer == other);
    // COMPARE CODE must be refused: X's approval does not carry to it.
    CHECK(!f.approver->shown(code(4)));
    CHECK(!f.approver->approved(4, f.now()));
}

int main() {
    void (*const tests[])() = {
        my_id_page_is_approved_once_visible,
        peer_page_opens_a_slot_naming_the_full_keys,
        peer_page_needs_exactly_that_slot_approved,
        phone_reject_refuses_the_page,
        code_page_follows_the_approved_peer_page,
        ended_and_redraw_close_the_slot,
        peer_page_needs_a_connected_owner,
        a_new_peer_page_forgets_the_earlier_peer_approval,
    };
    for (const auto test : tests) test();
    std::cout << "PASS " << std::size(tests) << " phone review approver groups\n";
    return 0;
}
