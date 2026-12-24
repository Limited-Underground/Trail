#pragma once
#include "opentrail/secure_random.hpp"

namespace opentrail::targets::heltec_v4_bench {
// The board identity of a board that has not paired with another board yet.
// Same record, creation code and random source as a pairing uses; a pairing
// that comes later keeps it. Two boards, two moments:
// - with a screen (I-515): when its owner's phone first asks about groups;
// - without one (D-396, ThinkNode G3, gateway build only): at its first start,
//   since no phone can ever pair with it.
enum class FirstIdentity {
    not_run,     // not reached yet
    kept,        // a stored identity was found; nothing was written
    created,     // none had ever been stored; made and read back now
    unreadable,  // something is stored but cannot be read or is damaged
    missing,     // none is stored, but the board or its identity store was used before
    busy,        // a pairing, messaging or a chat holds the identity now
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

// App task, under the factory-reset lock, for the owner's authenticated phone
// only: before a phone owns the board, an identity would make the start check
// stop it. `held`: a pairing, messaging or chat session holds the identity now;
// it cannot be read then, which is not the same as having none, so nothing is
// done. The caller keeps the ot_state partition mounted. An identity is made only when its storage
// reads back empty and nothing stored could belong to an earlier one: no record
// in ot_state (groups, paired boards, chats) and no contact. A factory reset
// leaves the emptied identity storage behind, so "never used" is not required.
FirstIdentity ensure_owned_enrollment_identity(security::SecureRandomSource& random, bool held);
}
