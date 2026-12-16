// I-100: the factory-reset storage shared with the bench target calls
// retire_pairing_storage_for_reset() before it erases `ot_state`. This
// evaluation image never opens `ot_state` (its candidate store has its own
// `ot238_nvs` partition) and links none of the bench target's pairing,
// group or direct-conversation owners, so there is nothing to close and no
// mount to wait for.
#include "pairing_nvs_reset.hpp"

namespace opentrail::target::heltec_v4_bench {

bool retire_pairing_storage_for_reset() { return true; }

}  // namespace opentrail::target::heltec_v4_bench
