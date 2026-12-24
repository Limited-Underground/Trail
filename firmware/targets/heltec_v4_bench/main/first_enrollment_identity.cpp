#include "first_enrollment_identity.hpp"
#include "heltec_enrollment_identity_owner.hpp"

namespace opentrail::targets::heltec_v4_bench {
namespace {
FirstIdentity result = FirstIdentity::not_run;

FirstIdentity ensure(security::SecureRandomSource& random, bool board_blank) {
    {
        HeltecEnrollmentIdentityOwner stored;
        const auto state = stored.load();
        if (state == HeltecEnrollmentIdentityOwner::State::ready) return FirstIdentity::kept;
        if (state != HeltecEnrollmentIdentityOwner::State::absent) return FirstIdentity::unreadable;
    }
    if (!board_blank || !EnrollmentIdentityNvsStorage::never_used()) return FirstIdentity::missing;
    // initialize() marks the record before it asks for the seed, and a marked
    // record is never completed later: do not start without a random source.
    if (random.state() != security::EntropyState::ready) return FirstIdentity::failed;
    EnrollmentIdentityNvsStorage storage;
    security_evaluation::EnrollmentIdentityStore identity{storage, random};
    return identity.initialize() ? FirstIdentity::created : FirstIdentity::failed;
}
}  // namespace

const char* first_identity_name(FirstIdentity value) {
    switch (value) {
        case FirstIdentity::not_run: return "not-run";
        case FirstIdentity::kept: return "kept";
        case FirstIdentity::created: return "created";
        case FirstIdentity::unreadable: return "unreadable";
        case FirstIdentity::missing: return "missing";
        case FirstIdentity::failed: return "failed";
    }
    return "unknown";
}

FirstIdentity ensure_first_enrollment_identity(security::SecureRandomSource& random, bool board_blank) {
    result = ensure(random, board_blank);
    return result;
}

FirstIdentity first_enrollment_identity_result() { return result; }
}  // namespace opentrail::targets::heltec_v4_bench
