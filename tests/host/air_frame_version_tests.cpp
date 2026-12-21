// V1 version check, board to board: the air frame families and their
// versions (protocol/air_frame_version.hpp), against the real encoders where
// the host has them.
#include "opentrail/air_frame_version.hpp"
#include "opentrail/discovery_frame.hpp"
#include "opentrail/pairing_frame.hpp"

#include <array>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace air = opentrail::protocol::air;

namespace {
int failures = 0;
void check(bool ok, const char* what, int line) {
    if (ok) return;
    std::cerr << "FAIL " << line << ": " << what << '\n';
    ++failures;
}
#define CHECK(x) check(static_cast<bool>(x), #x, __LINE__)

std::vector<std::uint8_t> ascii(const char* magic, std::uint8_t version, std::size_t size = 21) {
    std::vector<std::uint8_t> f(size, 0);
    for (std::size_t i = 0; i < 4 && i < size; ++i) f[i] = static_cast<std::uint8_t>(magic[i]);
    if (size > 4) f[4] = version;
    return f;
}

void families_and_versions() {
    struct Case {
        const char* magic;
        air::Family family;
        std::uint8_t spoken;
    } cases[] = {
        {"OTLT", air::Family::link_test, 1}, {"OTGJ", air::Family::qr_join, 1},
        {"OTGN", air::Family::qr_noise, 1},  {"OTGP", air::Family::introduced_pairs, 1},
        {"OTF5", air::Family::f5_rekey, 2},
    };
    for (const auto& c : cases) {
        auto f = ascii(c.magic, c.spoken);
        auto v = air::classify(f.data(), f.size());
        CHECK(v.family == c.family && v.version == c.spoken && !v.newer());
        f[4] = static_cast<std::uint8_t>(c.spoken + 1);
        v = air::classify(f.data(), f.size());
        CHECK(v.family == c.family && v.newer());
        f[4] = static_cast<std::uint8_t>(c.spoken - 1);  // older: known family, not newer
        CHECK(!air::classify(f.data(), f.size()).newer());
    }
    // Packet-v1: binary version at [2], header length 44 at [5].
    std::vector<std::uint8_t> packet(60, 0);
    packet[0] = 'O'; packet[1] = 'T'; packet[2] = 1; packet[3] = 1; packet[5] = 44;
    auto v = air::classify(packet.data(), packet.size());
    CHECK(v.family == air::Family::pair_packet && !v.newer());
    packet[2] = 2;
    CHECK(air::classify(packet.data(), packet.size()).newer());
    packet[5] = 43;  // not a Packet-v1 header
    CHECK(air::classify(packet.data(), packet.size()).family == air::Family::unknown);

    // Discovery and F5 pairing from their real encoders.
    namespace d = opentrail::protocol::discovery;
    std::array<std::uint8_t, 3> probe{d::kMagic0, d::kMagic1, d::kVersion};
    v = air::classify(probe.data(), probe.size());
    CHECK(v.family == air::Family::discovery && !v.newer());
    probe[2] = d::kVersion + 1;
    CHECK(air::classify(probe.data(), probe.size()).newer());
    std::array<std::uint8_t, 3> pairing{'O', 'P', static_cast<std::uint8_t>((3u << 4) | 1u)};
    v = air::classify(pairing.data(), pairing.size());
    CHECK(v.family == air::Family::pairing && v.version == 3 && !v.newer());
    pairing[2] = static_cast<std::uint8_t>((4u << 4) | 1u);
    CHECK(air::classify(pairing.data(), pairing.size()).newer());

    // Unknown families are not "newer": they are simply not ours.
    for (const char* other : {"OTZZ", "OXYZ", "XTGJ"}) {
        auto f = ascii(other, 9);
        CHECK(air::classify(f.data(), f.size()).family == air::Family::unknown);
    }
    CHECK(air::classify(nullptr, 10).family == air::Family::unknown);
    std::array<std::uint8_t, 2> tiny{'O', 'D'};
    CHECK(air::classify(tiny.data(), tiny.size()).family == air::Family::unknown);
    auto short_ascii = ascii("OTGJ", 1, 4);
    CHECK(air::classify(short_ascii.data(), short_ascii.size()).family == air::Family::unknown);
}

void counter_counts_only_newer() {
    air::NewerFrameCounter counter;
    auto current = ascii("OTGP", 1), newer = ascii("OTGP", 2), unknown = ascii("OTQQ", 7);
    CHECK(!counter.observe(current.data(), current.size()));
    CHECK(counter.observe(newer.data(), newer.size()));
    CHECK(!counter.observe(unknown.data(), unknown.size()));
    CHECK(counter.total == 1 && counter.by_family[static_cast<std::size_t>(air::Family::introduced_pairs)] == 1);
}
}  // namespace

int main() {
    families_and_versions();
    counter_counts_only_newer();
    if (failures) return EXIT_FAILURE;
    std::cout << "PASS: 2 air frame version groups (9 families, newer-partner counter)\n";
    return EXIT_SUCCESS;
}
