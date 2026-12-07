#include "opentrail/f12_cut_point.hpp"

#include <algorithm>

#include "opentrail/outbound_counter_lease_store.hpp"

namespace opentrail::persistence {
namespace {

std::uint64_t read_le(const std::uint8_t* bytes, unsigned count) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < count; ++i) value |= std::uint64_t(bytes[i]) << (i * 8U);
    return value;
}

bool starts(const std::uint8_t (&bytes)[kPersistentSlotBytes], char a, char b, char c, char d) {
    return bytes[0] == static_cast<std::uint8_t>(a) && bytes[1] == static_cast<std::uint8_t>(b) &&
           bytes[2] == static_cast<std::uint8_t>(c) && bytes[3] == static_cast<std::uint8_t>(d);
}

// Record layouts (read only here):
// send counter lease, outbound_counter_lease_store.cpp: "OTCN", reserved
//   through at 36 (u64 LE), marker 0xC0171EA5 (u32 LE) at 60.
// receive floor, evaluation_replay_store.hpp: "EVRP", accepted counter at 44
//   (u64 LE), marker 0xE7C04D19 (u32 LE) at 60. The host test pins both
//   layouts against the real stores.
constexpr std::uint32_t kReplayMarker = 0xE7C04D19U;
static_assert(kOutboundCounterCommitOffset == 60 && kPersistentSlotBytes == 64);

}  // namespace

bool classify_cut_slot(const std::uint8_t (&bytes)[kPersistentSlotBytes], CutKind& kind, CutStep& step,
                       std::uint64_t& value) noexcept {
    const auto marker = static_cast<std::uint32_t>(read_le(bytes + kOutboundCounterCommitOffset, 4));
    const bool no_marker = marker == 0xFFFFFFFFU;
    if (starts(bytes, 'O', 'T', 'C', 'N')) {
        if (!no_marker && marker != kOutboundCounterCommitMarker) return false;
        kind = CutKind::send_counter;
        value = read_le(bytes + 36, 8);
    } else if (starts(bytes, 'E', 'V', 'R', 'P')) {
        if (!no_marker && marker != kReplayMarker) return false;
        kind = CutKind::receive_floor;
        value = read_le(bytes + 44, 8);
    } else {
        return false;
    }
    step = no_marker ? CutStep::body : CutStep::committed;
    return true;
}

#if defined(OPENTRAIL_F12_CUT_TEST) && OPENTRAIL_F12_CUT_TEST
namespace {
CutHandler g_handler = nullptr;
}  // namespace

void set_f12_cut_handler(CutHandler handler) noexcept { g_handler = handler; }

void f12_cut_point(PersistentStorage& storage, StorageDomain domain, CutPath path, unsigned lane,
                   std::size_t slot, unsigned owner) noexcept {
    const auto handler = g_handler;
    if (!handler || domain != StorageDomain::outbound_counter_state) return;
    std::uint8_t bytes[kPersistentSlotBytes]{};
    const auto read = storage.read_slot(domain, slot, {bytes, sizeof bytes});
    if (!read.read() || read.bytes_read != sizeof bytes) return;
    CutPoint point{};
    point.path = path;
    point.lane = lane;
    point.slot = slot;
    point.owner = owner;
    if (!classify_cut_slot(bytes, point.kind, point.step, point.value)) return;
    handler(point);
}
#endif

}  // namespace opentrail::persistence
