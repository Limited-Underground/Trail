#include "board_storage_budget.hpp"

#include <cstdio>
#include <limits>

namespace budget = opentrail::target::heltec_v4_bench::board_storage_budget;

namespace {

constexpr auto kMax = std::numeric_limits<std::size_t>::max();
constexpr auto kRoomAtPlanningLimit = budget::kLimit - 1 - budget::kPlanningEntries;

static_assert(budget::blob_entries(1) == 4);
static_assert(budget::blob_entries(32) == 4);
static_assert(budget::blob_entries(33) == 5);
static_assert(budget::blob_entries(64) == 5);
static_assert(budget::blob_entries(kMax) == 4 + kMax / 32);

static_assert(budget::kRosterEntries == 156);  // I-158 roster format 2
static_assert(budget::kCatalogEntries == 48);
static_assert(budget::kGroupPairEntries == 1'402);  // I-159: two namespaces
static_assert(budget::kDirectEntries == 5'466);
static_assert(budget::kReceiptEntries == 360);
static_assert(budget::kStagingEntries == 512);
static_assert(budget::kJoinClaimEntries == 19);
// F8 member messages: QR pair lanes inside the group pair reserve (namespace
// only), sender numbers and receive histories now counted (+327).
// I-199 (D-307): 8 number records and 40 receive histories (+324).
// D-377 (I-465): 16 kept received texts (+129). D-377 part 2: 24 kept sent texts (+217).
static_assert(budget::kQrLaneEntries == 880 && budget::kMessagingEntries == 1'382);
// I-158: roster format 2 records (+20).
// I-159: introduced pair records fill the group pair reserve; the QR pair keys
// and lanes are counted on their own (+986).
static_assert(budget::kQrPairEntries == 1'011);  // #546: the pair key stage record
// OT-0712: the direct message areas in every build (+385).
static_assert(budget::kServerDirectEntries == 385);
static_assert(budget::kResidentEntries == 13'983 && budget::kPlanningEntries == 14'855);
static_assert(kRoomAtPlanningLimit == 1'272);

static_assert(budget::can_write(budget::kPlanningEntries, kRoomAtPlanningLimit,
                                0, kRoomAtPlanningLimit, kRoomAtPlanningLimit));
static_assert(!budget::can_write(budget::kPlanningEntries, kRoomAtPlanningLimit + 1,
                                 0, kRoomAtPlanningLimit + 1, kRoomAtPlanningLimit + 1));
static_assert(budget::can_write(16'127, 5, 0, 0, 5));
static_assert(!budget::can_write(16'128, 5, 0, 0, 5));
static_assert(!budget::can_write(16'127, 5, 0, 1, 5));

static_assert(budget::can_write(16'126, 6, 1, 0, 5));
static_assert(!budget::can_write(16'126, 5, 1, 0, 5));
static_assert(!budget::can_write(16'127, 6, 1, 0, 5));
static_assert(!budget::can_write(0, 0, 1, 0, 0));
static_assert(!budget::can_write(1, 4, 0, 0, 5));

static_assert(!budget::can_write(kMax, kMax, 0, 0, 0));
static_assert(!budget::can_write(0, kMax, kMax, 0, 0));
static_assert(!budget::can_write(0, kMax, 0, kMax, 0));
static_assert(!budget::can_write(0, kMax, 1, 0, kMax));

}  // namespace

int main() {
    std::puts("PASS board storage budget model and admission boundary checks");
}
