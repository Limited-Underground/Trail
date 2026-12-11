#pragma once
#include "opentrail/companion_public_profile_owner.hpp"
#include <cstdint>
namespace opentrail::targets::heltec_v4_bench {
inline constexpr char kCompanionPublicProfileNvsNamespace[]="ot_public_v1";
inline constexpr char kCompanionPublicProfileNvsKey[]="profile_v1";
companion::PublicProfilePersistence& companion_public_profile_storage() noexcept;
// Counts profile writes (each commit attempt), so readers reload only after one.
std::uint32_t companion_public_profile_generation() noexcept;
}
