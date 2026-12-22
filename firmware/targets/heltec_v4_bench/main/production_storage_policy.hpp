#pragma once

// A11 step 2 (docs/firmware/PRODUCTION_SECURITY_PLAN.md, owner D-372): NVS
// encryption, HMAC scheme, in V1 production builds only.
//
// A production image opens both NVS partitions encrypted:
//  - `nvs` (Bluetooth bond, owner record, names, region, direct chats,
//    location choices): nvs_flash_init(), which ESP-IDF runs as a secure
//    init when CONFIG_NVS_ENCRYPTION is set;
//  - `ot_state` (pairing, groups, packet counters; our type 0x40):
//    nvs_flash_secure_init_partition() with the keys of the default scheme
//    (pairing_nvs_storage.cpp).
// The XTS keys are derived on the chip from an HMAC key in eFuse block KEY5
// (CONFIG_NVS_SEC_HMAC_EFUSE_KEY_ID). If that block is empty, ESP-IDF makes
// the key on the chip and BURNS it at the first nvs_flash_init(): permanent.
// That is why every other build refuses NVS encryption at configure time
// (CMakeLists.txt) and never carries these settings: bench boards stay open
// (D-309). KEY5 is the last block, so the bootloader's own key placement
// (flash encryption, secure boot digests) takes the lower ones first.
//
// Neither NVS partition carries the partition table's `encrypted` flag:
// NVS encryption covers their contents, and NVS partitions must not be
// flash-encrypted. The only raw access to `ot_state` is the factory reset's
// whole-partition erase and its erased check, which need no alignment.
//
// Header only and free of ESP-IDF, so the host tests read the same values.

#ifndef OPENTRAIL_V1_PRODUCTION
#define OPENTRAIL_V1_PRODUCTION 0
#endif

namespace opentrail::target::heltec_v4_bench {

inline constexpr bool kNvsEncrypted = OPENTRAIL_V1_PRODUCTION != 0;
inline constexpr int kNvsHmacEfuseKeyId = 5;

}  // namespace opentrail::target::heltec_v4_bench
