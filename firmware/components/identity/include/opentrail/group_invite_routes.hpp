#pragma once
// Which invites the group join code of this build takes
// (docs/security/GROUPS_NEARBY_V1.md). A build without groups nearby asks for
// QR invites only, everywhere, as before; with it, the caller's own route is
// asked for. Never "either": an approved invite that is scanned or pasted, or
// a QR invite in an approved join, is refused.

#include "opentrail/group_qr_invite.hpp"

#ifndef OPENTRAIL_GROUPS_NEARBY
#define OPENTRAIL_GROUPS_NEARBY 0
#endif

namespace opentrail::identity::roster::qr {

[[nodiscard]] inline constexpr Route expected_route([[maybe_unused]] Route route) {
#if OPENTRAIL_GROUPS_NEARBY
    return route;
#else
    return Route::qr;
#endif
}

}  // namespace opentrail::identity::roster::qr
