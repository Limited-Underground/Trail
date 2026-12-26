#pragma once
// The region of a board without a phone (OT-0665): the ThinkNode G3 gateway
// takes it from the build's settings file at a start that finds none stored.
// It goes through the same record a phone writes.
#include <cstdint>

#include "opentrail/companion_region_owner.hpp"

namespace opentrail::targets::heltec_v4_bench {

enum class FirstRegion {
    not_run,
    not_set,      // none stored and none in the settings file: transmit stays held
    kept,         // one is stored: never replaced
    stored,       // saved now and read back
    no_identity,  // the board has no identity yet; nothing written
    unreadable,   // read failure, damaged or unknown record; nothing written
    failed,       // the save did not read back
};

[[nodiscard]] const char* first_region_name(FirstRegion value);

// `selection` is the catalog ID from the settings file, 0 without the line.
// Before the identity, a stored region would make the board look used, and a
// used board never makes its first identity. So the region comes second.
FirstRegion ensure_first_region(companion::RegionPersistence& storage, std::uint16_t selection, bool has_identity);

}  // namespace opentrail::targets::heltec_v4_bench
