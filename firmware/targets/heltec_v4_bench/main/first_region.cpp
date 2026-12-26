#include "first_region.hpp"

namespace opentrail::targets::heltec_v4_bench {

const char* first_region_name(FirstRegion value) {
    switch (value) {
        case FirstRegion::not_run: return "not-run";
        case FirstRegion::not_set: return "not-set";
        case FirstRegion::kept: return "kept";
        case FirstRegion::stored: return "stored";
        case FirstRegion::no_identity: return "no-identity";
        case FirstRegion::unreadable: return "unreadable";
        case FirstRegion::failed: return "failed";
    }
    return "unknown";
}

FirstRegion ensure_first_region(companion::RegionPersistence& storage, std::uint16_t selection, bool has_identity) {
    using companion::RegionLoadStatus;
    const auto found = storage.load();
    if (found.status == RegionLoadStatus::present) return FirstRegion::kept;
    if (found.status != RegionLoadStatus::absent) return FirstRegion::unreadable;
    if (selection == 0) return FirstRegion::not_set;
    if (!has_identity) return FirstRegion::no_identity;
    // The record a phone's first choice makes.
    const companion::ConfigurationRegionPayload chosen{0x81, 0, 1, selection};
    if (storage.commit(chosen) != companion::RegionCommitStatus::committed) return FirstRegion::failed;
    const auto readback = storage.load();
    return readback.status == RegionLoadStatus::present && readback.value.revision == chosen.revision &&
                   readback.value.selection_id == chosen.selection_id
               ? FirstRegion::stored
               : FirstRegion::failed;
}

}  // namespace opentrail::targets::heltec_v4_bench
