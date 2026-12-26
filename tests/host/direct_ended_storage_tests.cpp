// I-538: the ended chats' record in default NVS (direct_ended_storage.cpp).
#include "direct_ended_storage.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <optional>
#include <vector>

#include "nvs.h"
#include "opentrail/direct_ended_chats.hpp"

using namespace opentrail;
using companion::DirectEndedChats;
using Load = companion::DirectEndedChatsStorage::Load;

namespace {
void check(bool ok, const char* what, int line) {
    if (ok) return;
    std::cerr << "FAIL line " << line << ": " << what << '\n';
    std::exit(1);
}
#define CHECK(x) check(static_cast<bool>(x), #x, __LINE__)

std::optional<std::vector<std::uint8_t>> blob;
bool space_exists = false;
int open_error = ESP_OK, get_error = ESP_OK, set_error = ESP_OK, commit_error = ESP_OK;
int open_handles = 0;
unsigned sets = 0;

DirectEndedChats::Scope scope(std::uint8_t n) {
    DirectEndedChats::Scope s{};
    s.fill(n);
    return s;
}
auto& storage() { return targets::heltec_v4_bench::direct_ended_storage(); }
}  // namespace

esp_err_t nvs_open(const char* space, int mode, nvs_handle_t* handle) {
    CHECK(std::strcmp(space, targets::heltec_v4_bench::kDirectEndedNvsNamespace) == 0);
    if (open_error != ESP_OK) return open_error;
    if (mode == NVS_READONLY && !space_exists) return ESP_ERR_NVS_NOT_FOUND;
    space_exists = true;
    ++open_handles;
    *handle = 7;
    return ESP_OK;
}
void nvs_close(nvs_handle_t handle) {
    CHECK(handle == 7);
    --open_handles;
}
esp_err_t nvs_get_blob(nvs_handle_t, const char*, void* out, std::size_t* size) {
    if (get_error != ESP_OK) return get_error;
    if (!blob) return ESP_ERR_NVS_NOT_FOUND;
    if (*size < blob->size()) return ESP_ERR_NVS_INVALID_LENGTH;
    std::memcpy(out, blob->data(), blob->size());
    *size = blob->size();
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t, const char*, const void* data, std::size_t size) {
    ++sets;
    if (set_error != ESP_OK) return set_error;
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    blob = std::vector<std::uint8_t>(bytes, bytes + size);
    return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t, const char*) { return ESP_FAIL; }
esp_err_t nvs_commit(nvs_handle_t) { return commit_error; }

int main() {
    std::vector<std::uint8_t> out(DirectEndedChats::kRecordBytes);
    CHECK(storage().load(out.data(), out.size()) == Load::absent);  // no namespace yet
    CHECK(storage().load(nullptr, out.size()) == Load::failed && storage().load(out.data(), 5) == Load::failed);
    CHECK(!storage().save(nullptr, out.size()) && !storage().save(out.data(), 5));
    {
        DirectEndedChats chats{storage()};
        CHECK(chats.load() && !chats.ended(2, scope(1)));
        CHECK(chats.set_ended(2, scope(1)));
        chats.set_peer_shares(2, scope(1), true);
    }
    DirectEndedChats again{storage()};
    CHECK(again.load() && again.ended(2, scope(1)) && again.peer_shares(2, scope(1)));
    CHECK(!again.ended(2, scope(2)) && !again.ended(1, scope(1)));
    // A save that fails says so, and the mark is not taken as set.
    for (int* error : {&open_error, &set_error, &commit_error}) {
        *error = ESP_ERR_NVS_NOT_ENOUGH_SPACE;
        CHECK(!again.set_ended(3, scope(3)) && !again.ended(3, scope(3)));
        *error = ESP_OK;
    }
    // A failed read is not an empty record, and nothing is written over it.
    open_error = ESP_FAIL;
    CHECK(storage().load(out.data(), out.size()) == Load::failed);
    open_error = ESP_OK;
    get_error = ESP_FAIL;
    sets = 0;
    DirectEndedChats unread{storage()};
    CHECK(!unread.load() && !unread.set_ended(4, scope(4)) && sets == 0);
    get_error = ESP_OK;
    CHECK(unread.set_ended(4, scope(4)) && unread.ended(2, scope(1)));
    // Another length or type was not written by this board.
    get_error = ESP_ERR_NVS_TYPE_MISMATCH;
    CHECK(storage().load(out.data(), out.size()) == Load::corrupt);
    get_error = ESP_OK;
    for (const std::size_t size : {out.size() - 1, out.size() + 1}) {
        blob = std::vector<std::uint8_t>(size, 1);
        CHECK(storage().load(out.data(), out.size()) == Load::corrupt);
    }
    CHECK(open_handles == 0);
    std::cout << "PASS ended-chat storage\n";
    return 0;
}
