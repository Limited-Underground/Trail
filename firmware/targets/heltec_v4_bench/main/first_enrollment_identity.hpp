#pragma once
#include "opentrail/secure_random.hpp"

namespace opentrail::targets::heltec_v4_bench {
// D-396: the board identity of a board without a screen (ThinkNode G3, gateway
// build only). Every other board gets its identity at its first pairing, which
// needs a phone; this board can never pair with one, so it makes its own at its
// first start. Same record, creation code and random source as a pairing uses.
enum class FirstIdentity {
    not_run,     // not reached yet
    kept,        // a stored identity was found; nothing was written
    created,     // none had ever been stored; made and read back now
    unreadable,  // something is stored but cannot be read or is damaged
    missing,     // none is stored, but the board or its identity store was used before
    failed,      // the random source was not ready, or the save did not read back
};
const char* first_identity_name(FirstIdentity result);

// Once per start, after reset restoration and before the retained identity is
// loaded, with no other identity owner alive. `board_blank`: every user storage
// area and the Bluetooth bonds were read back empty in this start. An identity
// is made only then, and only if its storage was never used. Nothing stored is
// ever changed; after `unreadable`, `missing` or a save cut short, only erasing
// the board gives it a new identity.
FirstIdentity ensure_first_enrollment_identity(security::SecureRandomSource& random, bool board_blank);
// The result of this start, for the log (app task).
FirstIdentity first_enrollment_identity_result();
}
