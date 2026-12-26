// The factory-reset storage on each board's own partition table (OT-0695).
// factory_reset_state_partition_tests.py compiles this once per board and
// passes the address and size of `ot_state` from that board's CSV.
#define OPENTRAIL_IDENTITY_NVS_FIXTURE_ONLY
#include "enrollment_identity_nvs_tests.cpp"

#include "board_kind.hpp"

namespace {
namespace board = target::heltec_v4_bench;
using companion::DeviceFactoryResetError;
using companion::DeviceFactoryResetPhase;

// The start check that stopped the first ThinkNode G3 start: security stage 7,
// the reset executor's restore() (detail 3 = initial_state_unavailable).
companion::DeviceFactoryResetResult restore_at_start() {
    HeltecV4FactoryResetMarkerStorage marker;
    HeltecV4FactoryResetUserDomainStorage user;
    HeltecV4FactoryResetNimbleBondStorage bonds;
    bonds.set_store_access_ready(true);
    companion::DeviceFactoryResetExecutor executor{marker, user, bonds, !board::board_has_display(board::kBuiltBoard)};
    return executor.restore();
}
bool erase_succeeds() { return HeltecV4FactoryResetUserDomainStorage{}.erase_all_and_verify_absent().verified_absent; }
}  // namespace

#define EXPECT(condition)                                                                        \
    do {                                                                                         \
        if (!(condition)) {                                                                      \
            std::cerr << board::board_name(board::kBuiltBoard) << " line " << __LINE__ << ": " #condition "\n"; \
            return 1;                                                                            \
        }                                                                                        \
    } while (false)

int main() {
    const esp_partition_t own{OT_STATE_ADDRESS, OT_STATE_BYTES, false, "ot_state"};
    EXPECT(board::state_partition(board::kBuiltBoard).address == OT_STATE_ADDRESS);
    EXPECT(board::state_partition(board::kBuiltBoard).bytes == OT_STATE_BYTES);

    // An erased board starts.
    reset();
    partition = own;
    const auto blank = restore_at_start();
    EXPECT(blank.error == DeviceFactoryResetError::none && blank.phase == DeviceFactoryResetPhase::idle_unowned);

    // The confirmed factory reset finds and erases the same partition.
    raw_erased = false;
    EXPECT(!HeltecV4FactoryResetUserDomainStorage{}.inspect_absence().verified_absent);
    EXPECT(erase_succeeds() && raw_erased);

    // Any other place, size or an encrypted partition is refused and not erased.
    for (int wrong = 0; wrong < 3; ++wrong) {
        reset();
        partition = own;
        if (wrong == 0) partition.address = own.address == 0xf00000 ? 0x700000 : 0xf00000;
        if (wrong == 1) partition.size = own.size / 2;
        if (wrong == 2) partition.encrypted = true;
        EXPECT(restore_at_start().error == DeviceFactoryResetError::initial_state_unavailable);
        raw_erased = false;
        EXPECT(!erase_succeeds() && !raw_erased);
    }
    std::cout << "PASS " << board::board_name(board::kBuiltBoard) << "\n";
}
