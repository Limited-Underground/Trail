#pragma once

// F12 B12 bench image only (OPENTRAIL_F12_CUT_TEST, requires Link Test).
// After every send counter or receive floor write the board logs one line
//   F12CUT HOLD n=<seq> path=<path> owner=<o> lane=<l> slot=<s> kind=<kind>
//          step=<body|committed> value=<counter> hold_ms=<ms>
// and pauses the writing task for kF12CutHoldMs, so the operator can cut the
// power with the flash in exactly that state. Then it logs "F12CUT GO n=<seq>"
// and carries on. Nothing secret is logged: counters are sent in clear in
// every packet header.
// OPENTRAIL_F12_CUT_INTRODUCED_ONLY (off by default): only group_introduced
// pauses. The other paths log both lines with hold_ms=0 and carry on. See Portfolio playbooks/F12-B12-POWER-CUT-SESSION.md.
namespace opentrail::target::heltec_v4_bench {

// OPENTRAIL_F12_CUT_HOLD_MS: 8000 unless the build sets it.
inline constexpr unsigned kF12CutHoldMs = OPENTRAIL_F12_CUT_HOLD_MS;

// Call once at boot, before any storage is opened.
#if defined(OPENTRAIL_F12_CUT_TEST) && OPENTRAIL_F12_CUT_TEST
void install_f12_cut_hold();
#else
inline void install_f12_cut_hold() {}
#endif

}  // namespace opentrail::target::heltec_v4_bench
