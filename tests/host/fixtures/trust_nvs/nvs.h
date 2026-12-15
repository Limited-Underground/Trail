#pragma once
// I-373: the default-NVS calls the board's trust storage makes, for a host
// fake with the space rules of ESP-IDF NVS (direct_trust_storage_tests.cpp).
#include <cstddef>
#include <cstdint>
using nvs_handle_t = std::uint32_t;
using esp_err_t = int;
inline constexpr int ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_NVS_NOT_FOUND = 1, ESP_ERR_NVS_TYPE_MISMATCH = 2,
                     ESP_ERR_NVS_INVALID_LENGTH = 3, ESP_ERR_NVS_NOT_ENOUGH_SPACE = 4, NVS_READONLY = 0,
                     NVS_READWRITE = 1;
esp_err_t nvs_open(const char*, int, nvs_handle_t*);
void nvs_close(nvs_handle_t);
esp_err_t nvs_get_blob(nvs_handle_t, const char*, void*, std::size_t*);
esp_err_t nvs_set_blob(nvs_handle_t, const char*, const void*, std::size_t);
esp_err_t nvs_erase_key(nvs_handle_t, const char*);
esp_err_t nvs_commit(nvs_handle_t);
