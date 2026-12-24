// A11 step 4 rehearsal only (OPENTRAIL_EFUSE_REHEARSAL, docs/firmware/EFUSE_REHEARSAL.md).
//
// NVS encryption derives its keys with the chip's HMAC unit, which reads the key
// straight from the real eFuse block. In the rehearsal that block stays empty: the
// key exists only in the virtual eFuses, so the unit refuses it and `nvs` would
// never open. The linker sends esp_hmac_calculate() here instead (--wrap): the same
// HMAC-SHA256 in software, over the key in the virtual eFuse block. The HMAC unit
// itself is therefore first used in step 5.

#include "sdkconfig.h"

#if !defined(CONFIG_EFUSE_VIRTUAL) || !defined(CONFIG_EFUSE_VIRTUAL_KEEP_IN_FLASH)
#error "The eFuse rehearsal needs CONFIG_EFUSE_VIRTUAL and CONFIG_EFUSE_VIRTUAL_KEEP_IN_FLASH"
#endif

#include <array>
#include <cstddef>
#include <cstdint>

#include "esp_efuse.h"
#include "esp_err.h"
#include "esp_hmac.h"
#include "sodium.h"

extern "C" esp_err_t __wrap_esp_hmac_calculate(hmac_key_id_t key_id, const void* message, std::size_t message_len,
                                               std::uint8_t* hmac) {
    if (message == nullptr || hmac == nullptr || key_id >= HMAC_KEY_MAX) return ESP_ERR_INVALID_ARG;
    const auto block = static_cast<esp_efuse_block_t>(EFUSE_BLK_KEY0 + static_cast<int>(key_id));
    if (esp_efuse_get_key_purpose(block) != ESP_EFUSE_KEY_PURPOSE_HMAC_UP) return ESP_FAIL;
    std::array<std::uint8_t, crypto_auth_hmacsha256_KEYBYTES> key{};
    static_assert(crypto_auth_hmacsha256_KEYBYTES == 32 && crypto_auth_hmacsha256_BYTES == 32);
    esp_err_t status = esp_efuse_read_block(block, key.data(), 0, key.size() * 8);
    if (status == ESP_OK &&
        crypto_auth_hmacsha256(hmac, static_cast<const unsigned char*>(message), message_len, key.data()) != 0) {
        status = ESP_FAIL;
    }
    sodium_memzero(key.data(), key.size());
    return status;
}
