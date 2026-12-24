#include "first_enrollment_identity.hpp"
#include "heltec_enrollment_identity_owner.hpp"
#include "direct_trust_storage.hpp"
#include "nvs.h"

#include <cstring>

namespace opentrail::targets::heltec_v4_bench {
namespace {
FirstIdentity result = FirstIdentity::not_run;

// kept, unreadable, or missing: the storage reads back empty.
FirstIdentity stored_identity() {
    HeltecEnrollmentIdentityOwner stored;
    const auto state = stored.load();
    return state == HeltecEnrollmentIdentityOwner::State::ready    ? FirstIdentity::kept
           : state == HeltecEnrollmentIdentityOwner::State::absent ? FirstIdentity::missing
                                                                   : FirstIdentity::unreadable;
}

FirstIdentity create(security::SecureRandomSource& random) {
    // initialize() marks the record before it asks for the seed, and a marked
    // record is never completed later: do not start without a random source.
    if (random.state() != security::EntropyState::ready) return FirstIdentity::failed;
    EnrollmentIdentityNvsStorage storage;
    security_evaluation::EnrollmentIdentityStore identity{storage, random};
    return identity.initialize() ? FirstIdentity::created : FirstIdentity::failed;
}

enum class Records { none, some, unreadable };

// Any record in ot_state: groups, joins, paired boards, chats and their keys.
Records state_records() {
    nvs_iterator_t entry = nullptr;
    const auto found = nvs_entry_find("ot_state", nullptr, NVS_TYPE_ANY, &entry);
    nvs_release_iterator(entry);
    return found == ESP_OK ? Records::some : found == ESP_ERR_NVS_NOT_FOUND ? Records::none : Records::unreadable;
}

// Any contact. The header alone is the "contacts only" choice, not a contact.
Records contact_records() {
    nvs_handle_t handle = 0;
    const auto opened = nvs_open(kDirectTrustNvsNamespace, NVS_READONLY, &handle);
    if (opened == ESP_ERR_NVS_NOT_FOUND) return Records::none;
    if (opened != ESP_OK) return Records::unreadable;
    nvs_iterator_t entry = nullptr;
    auto result = Records::none;
    auto status = nvs_entry_find_in_handle(handle, NVS_TYPE_ANY, &entry);
    while (status == ESP_OK && result == Records::none) {
        nvs_entry_info_t info{};
        if (nvs_entry_info(entry, &info) != ESP_OK) {
            result = Records::unreadable;
        } else if (std::strcmp(info.key, "hdr") != 0) {
            result = Records::some;
        } else {
            status = nvs_entry_next(&entry);
        }
    }
    if (result == Records::none && status != ESP_ERR_NVS_NOT_FOUND) result = Records::unreadable;
    nvs_release_iterator(entry);
    nvs_close(handle);
    return result;
}

FirstIdentity ensure(security::SecureRandomSource& random, bool board_blank) {
    const auto stored = stored_identity();
    if (stored != FirstIdentity::missing) return stored;
    if (!board_blank || !EnrollmentIdentityNvsStorage::never_used()) return FirstIdentity::missing;
    return create(random);
}
}  // namespace

const char* first_identity_name(FirstIdentity value) {
    switch (value) {
        case FirstIdentity::not_run: return "not-run";
        case FirstIdentity::kept: return "kept";
        case FirstIdentity::created: return "created";
        case FirstIdentity::unreadable: return "unreadable";
        case FirstIdentity::missing: return "missing";
        case FirstIdentity::busy: return "busy";
        case FirstIdentity::failed: return "failed";
    }
    return "unknown";
}

FirstIdentity ensure_first_enrollment_identity(security::SecureRandomSource& random, bool board_blank) {
    result = ensure(random, board_blank);
    return result;
}

FirstIdentity first_enrollment_identity_result() { return result; }

FirstIdentity ensure_owned_enrollment_identity(security::SecureRandomSource& random, bool held) {
    if (held) return FirstIdentity::busy;
    // Loaded at this start and not ended by a factory reset or a contained stack.
    if (!retained_enrollment_identity_open()) return FirstIdentity::unreadable;
    const auto stored = stored_identity();
    if (stored != FirstIdentity::missing) return stored;
    const auto state = state_records();
    const auto contacts = contact_records();
    if (state == Records::unreadable || contacts == Records::unreadable) return FirstIdentity::unreadable;
    if (state != Records::none || contacts != Records::none) return FirstIdentity::missing;
    if (random.state() != security::EntropyState::ready) return FirstIdentity::failed;
    // The owner loaded at start remembers "absent"; later uses read the record.
    hand_off_retained_enrollment_identity();
    return create(random);
}
}  // namespace opentrail::targets::heltec_v4_bench
