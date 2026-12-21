#pragma once
// D-337 (I-425): a member's signed request to leave its group, sent to the
// group's admin over their QR pair (GroupMemberMessenger). Kept apart so the
// board identity's signing check can name the exact input without the
// messenger's dependencies.
#include <cstddef>
#include <cstdint>

namespace opentrail::companion::group_member_wire {
// Plaintext: kind, group ID, the roster version it leaves, the member's
// Ed25519 signature over kLeaveDomain | group | admin | member | version.
inline constexpr std::uint8_t kLeave = 7;
inline constexpr std::size_t kLeaveSignatureBytes = 64;
inline constexpr std::size_t kLeavePlaintext = 1 + 8 + 4 + kLeaveSignatureBytes;
inline constexpr char kLeaveDomain[] = "OpenTrail Group Leave v1";
inline constexpr std::size_t kLeaveBodyBytes = sizeof(kLeaveDomain) - 1 + 8 + 32 + 32 + 4;
static_assert(kLeavePlaintext == 77);
// The board identity signs only exact, domain-separated inputs: this is the
// leave body's shape (its fields are checked by the admin, not here).
inline bool leave_signing_input(const std::uint8_t* bytes, std::size_t size) {
    constexpr std::size_t domain = sizeof(kLeaveDomain) - 1;
    if (bytes == nullptr || size != kLeaveBodyBytes) return false;
    for (std::size_t i = 0; i < domain; ++i)
        if (bytes[i] != static_cast<std::uint8_t>(kLeaveDomain[i])) return false;
    return true;
}
}  // namespace opentrail::companion::group_member_wire
