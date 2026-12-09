#pragma once
// D-271 (design: D:\LimitedUnderground\Build\trl-d271-design\DESIGN.md, part 3.1):
// the board never waits for a button. A step that needs the person's consent
// opens an approval slot here; only the board's own phone, over the protected
// link, can approve it, and only by naming the slot exactly.
//
// A slot is made by the board, never by the phone. It holds a fresh random
// 16-byte attempt, what is being approved (kind), the board's own identity, the
// expected peer, an optional value (a transcript digest; zero before a
// handshake) and a deadline. It is bound to the phone owner that was current
// when it opened (owner and owner generation, not the Bluetooth connection), so
// a phone that reconnects can still answer; another owner can neither read nor
// answer it, and a change of owner closes it.
//
// The phone answers APPROVE(attempt, kind, peer, value) or REJECT(attempt):
// - an attempt that names no open slot is ignored (stale);
// - a matching APPROVE before the deadline approves the slot, once;
// - an APPROVE naming an open slot with any field different closes that slot
//   as refused; so does REJECT.
// Serialized app-task owner. RAM only: a restart closes every slot.
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "opentrail/secure_random.hpp"

namespace opentrail::companion {

inline constexpr std::size_t kApprovalAttemptBytes = 16;
inline constexpr std::size_t kApprovalKeyBytes = 32;
using ApprovalAttempt = std::array<std::uint8_t, kApprovalAttemptBytes>;
using ApprovalKey = std::array<std::uint8_t, kApprovalKeyBytes>;

// Wire values (OTDC approval operations). Only board_pair is opened today.
enum class ApprovalKind : std::uint8_t {
    chat_out = 1, chat_in = 2, qr_share = 3, group_qr = 4, group_pin = 5,
    group_approval = 6, board_pair = 7, post_check = 8,
};
[[nodiscard]] bool valid_approval_kind(std::uint8_t);

// The phone owner a slot belongs to (from the protected link's context).
struct ApprovalOwner {
    std::uint64_t owner{0}, owner_generation{0};
    [[nodiscard]] bool valid() const { return owner != 0 && owner_generation != 0; }
    bool operator==(const ApprovalOwner& b) const {
        return owner == b.owner && owner_generation == b.owner_generation;
    }
};

enum class ApprovalAnswer : std::uint8_t {
    approved,   // this answer approved the slot
    rejected,   // REJECT closed the slot
    stale,      // no open slot with that attempt for this owner: ignored
    refused,    // an open slot was named with a wrong field: it is closed
    expired,    // the slot's deadline passed: it is closed
};

struct ApprovalRequest {
    ApprovalAttempt attempt{};
    ApprovalKind kind{ApprovalKind::board_pair};
    ApprovalKey peer{}, value{};
};

// What the phone shows for the oldest open slot.
struct ApprovalView {
    ApprovalAttempt attempt{};
    ApprovalKind kind{ApprovalKind::board_pair};
    ApprovalKey local{}, peer{}, value{};
    std::uint32_t remaining_ms{0};
};

class PhoneApprovalAuthority final {
public:
    static constexpr std::size_t kSlots = 4;
    // D-110: a person's step waits at most 5 minutes.
    static constexpr std::uint64_t kMaximumWindowMs = 300000;

    explicit PhoneApprovalAuthority(security::SecureRandomSource& random) : random_(random) {}
    PhoneApprovalAuthority(const PhoneApprovalAuthority&) = delete;
    PhoneApprovalAuthority& operator=(const PhoneApprovalAuthority&) = delete;

    // Board side. Opens a slot for this owner until deadline_ms (at most
    // kMaximumWindowMs ahead). Refused with no secure random bytes, a zero
    // local or peer key, the same key on both sides, an invalid owner or kind,
    // or no free slot (an expired or closed slot is reused).
    [[nodiscard]] std::optional<ApprovalAttempt> open(const ApprovalOwner&, ApprovalKind,
        const ApprovalKey& local, const ApprovalKey& peer, const ApprovalKey& value,
        std::uint64_t now_ms, std::uint64_t deadline_ms);
    // True only for an approved slot of this owner, before its deadline.
    [[nodiscard]] bool approved(const ApprovalAttempt&, const ApprovalOwner&, std::uint64_t now_ms) const;
    // True while the slot of this owner is open or approved, before its
    // deadline; false once it was rejected, refused, closed or expired.
    [[nodiscard]] bool alive(const ApprovalAttempt&, const ApprovalOwner&, std::uint64_t now_ms) const;
    // The board no longer needs the slot (its step ended either way).
    void close(const ApprovalAttempt&);
    // Factory reset, owner change, restart of the owning runtime.
    void close_all();

    // Phone side: the caller has already checked that the command came over
    // the protected link of this owner (as every OTDC command).
    [[nodiscard]] ApprovalAnswer approve(const ApprovalOwner&, const ApprovalRequest&, std::uint64_t now_ms);
    [[nodiscard]] ApprovalAnswer reject(const ApprovalOwner&, const ApprovalAttempt&, std::uint64_t now_ms);
    // The oldest open, unanswered slot of this owner, if any.
    [[nodiscard]] std::optional<ApprovalView> pending(const ApprovalOwner&, std::uint64_t now_ms) const;

private:
    enum class State : std::uint8_t { empty, open, approved };
    struct Slot {
        State state{State::empty};
        ApprovalOwner owner{};
        ApprovalAttempt attempt{};
        ApprovalKind kind{ApprovalKind::board_pair};
        ApprovalKey local{}, peer{}, value{};
        std::uint64_t opened_ms{0}, deadline_ms{0}, order{0};
    };
    Slot* find(const ApprovalAttempt&);
    const Slot* find(const ApprovalAttempt&) const;
    // Closes every slot that belongs to another generation of the same owner.
    void retire_other_generations(const ApprovalOwner&);

    security::SecureRandomSource& random_;
    std::array<Slot, kSlots> slots_{};
    std::uint64_t order_{0};
};

}  // namespace opentrail::companion
