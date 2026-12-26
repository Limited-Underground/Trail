#pragma once

#include <cstddef>
#include <cstdint>

#include "opentrail/persistent_storage.hpp"

// F12 B12 bench hook: power cut at the exact counter or receive-floor write.
//
// Compiled in only when OPENTRAIL_F12_CUT_TEST is 1. The Heltec bench target
// allows that only together with OPENTRAIL_LORA_LINK_TEST, and a V1 production
// build refuses it. In every other build f12_cut_point() is an empty inline
// function and the image does not change.
//
// Every send counter lease (outbound_counter_lease_store.cpp) and every receive
// floor (evaluation_replay_store.hpp) is written to one 64-byte slot in two
// syncs: first the body (60 bytes), then the 4-byte commit marker. The slot
// stores call f12_cut_point() after each successful sync of a counter-state
// slot, outside any storage lock, so a handler can report the exact state now
// on flash and hold the board there while the operator cuts the power:
//   body      - the new record's body is on flash, its marker is not. A cut
//               here must leave the previous record in force.
//   committed - the new record is complete. A cut here must keep it.
namespace opentrail::persistence {

enum class CutPath : std::uint8_t {
    // ot_pair packet lanes: the F5/F7 paired-device link and each F9 direct
    // chat hold one packet claim each; `owner` is the claim slot.
    packet_lane = 1,
    direct_chat = 2,      // F9 direct chat scope stores (ot_direct)
    group_qr_pair = 3,    // F8 QR-joined group pair lanes (ot_group_lane)
    group_introduced = 4, // I-159 introduced pair lanes (ot_group_ipl)
};

enum class CutKind : std::uint8_t { send_counter = 1, receive_floor = 2 };
enum class CutStep : std::uint8_t { body = 1, committed = 2 };

struct CutPoint {
    CutPath path{CutPath::packet_lane};
    unsigned lane{0};  // the store's own lane index or store number
    std::size_t slot{0};
    // Which lane set: packet_lane the packet claim slot; group_qr_pair
    // group slot * 16 + peer slot; group_introduced
    // pair slot * 100000 + pair epoch;
    // direct_chat scope slot * 1000 + generation.
    // Introduced pairs: pair slots stay below 20, so 32 bits hold every slot
    // with epochs up to 99999. An epoch rises by one or two when the pair makes
    // new keys. From epoch 100000 on, a pair's owner equals that of the next
    // slot at epoch - 100000. The cut check then reads two links as one: it may
    // report a fault that is not there, but it does not hide one.
    unsigned owner{0};
    CutKind kind{CutKind::send_counter};
    CutStep step{CutStep::body};
    // Send counter: the highest counter the record reserves. Receive floor:
    // the highest accepted counter the record keeps. Never secret.
    std::uint64_t value{0};
};

// Reads a 64-byte counter-state slot and says what it holds. False for a blank
// slot and for anything that is not a send counter lease or a receive floor.
[[nodiscard]] bool classify_cut_slot(const std::uint8_t (&bytes)[kPersistentSlotBytes], CutKind& kind,
                                     CutStep& step, std::uint64_t& value) noexcept;

#if defined(OPENTRAIL_F12_CUT_TEST) && OPENTRAIL_F12_CUT_TEST
using CutHandler = void (*)(const CutPoint&);
// One handler for the whole image; null turns reporting off.
void set_f12_cut_handler(CutHandler handler) noexcept;
// Call after a successful sync_slot, outside any storage lock. Reads the slot
// back through `storage`; reports only counter leases and receive floors.
void f12_cut_point(PersistentStorage& storage, StorageDomain domain, CutPath path, unsigned lane,
                   std::size_t slot, unsigned owner = 0) noexcept;
#else
inline void f12_cut_point(PersistentStorage&, StorageDomain, CutPath, unsigned, std::size_t,
                          unsigned = 0) noexcept {}
#endif

}  // namespace opentrail::persistence
