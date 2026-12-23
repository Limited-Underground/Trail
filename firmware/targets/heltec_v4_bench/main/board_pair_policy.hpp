#pragma once

// D-383 (owner, 2026-12-22): "Pair two boards" (the retained board pair, F5,
// with its 120-second RF arm, D-212) does not exist in MeshTrail V1
// production firmware. A production board refuses the phone's board-pair
// request (unsupported action) and never starts the paired link, so a
// board pair can never block direct chats there (D-232 no longer applies
// to production). Bench and Link Test builds keep it for the existing F5,
// F6, F7 and F12 Part R tests until F12 Part R is done; whether it goes
// entirely is decided after V1.
//
// Direct chats (code and people nearby) still run their own pairing through
// the board pairing runtime; only its phone "Pair two boards" path and the
// retained link are left out.

#ifndef OPENTRAIL_V1_PRODUCTION
#define OPENTRAIL_V1_PRODUCTION 0
#endif

namespace opentrail::target::heltec_v4_bench {

inline constexpr bool kBoardPairAvailable = OPENTRAIL_V1_PRODUCTION == 0;

// D-388 (owner, 2026-12-22): V1 production firmware keeps the pairing process
// off the board's screen. The Bluetooth "PAIR" page (the passkey the person
// types into the phone) stays. The enrollment review pages (group join, direct
// chat by code, people nearby) are drawn nowhere: since D-271 nobody compares
// or approves them on the board, the session checks the match and the route
// or the phone approves. The "PAIRING... / PAIRED - THIS BOARD / PAIRING
// FAILED" row is off; the app shows all progress. Bench builds show both.
inline constexpr bool kQuietPairingScreens = OPENTRAIL_V1_PRODUCTION != 0;

}  // namespace opentrail::target::heltec_v4_bench
