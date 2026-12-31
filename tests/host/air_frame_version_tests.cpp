// V1 version check, board to board: the air frame families and their
// versions (protocol/air_frame_version.hpp), against the real encoders where
// the host has them.
#include "opentrail/air_frame_version.hpp"
#include "opentrail/discovery_frame.hpp"
#include "opentrail/pairing_frame.hpp"

#include <array>
#include <cstdlib>
#include <cstring>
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

    // #584 review: people nearby and F5 pairing from their real encoders.
    // People nearby keeps its type in the low nibble of [2] (0x11-0x15 in V1):
    // all four types are the current version, never "newer".
    namespace d = opentrail::protocol::discovery;
    std::array<std::uint8_t, d::kMaxFrameBytes> out{};
    d::Probe probe{};
    d::PersonReply reply{};
    reply.name.size = 1;
    reply.name.bytes[0] = 'A';
    d::Request request{};
    request.name.size = 1;
    request.name.bytes[0] = 'B';
    d::Answer answer{};
    for (int type = 0; type < 4; ++type) {
        std::size_t size = 0;
        out.fill(0);
        if (type == 0) size = d::encode(probe, out.data(), out.size());
        if (type == 1) size = d::encode(reply, out.data(), out.size());
        if (type == 2) size = d::encode(request, out.data(), out.size());
        if (type == 3) size = d::encode(answer, out.data(), out.size());
        CHECK(size != 0);
        v = air::classify(out.data(), size);
        CHECK(v.family == air::Family::discovery && v.version == d::kVersion && !v.newer());
        out[2] = static_cast<std::uint8_t>(((d::kVersion + 1) << 4) | (out[2] & 0x0f));
        CHECK(air::classify(out.data(), size).newer());
    }
    namespace pf = opentrail::protocol::pairing;
    const std::array<std::uint8_t, 40> candidate{};
    for (const std::uint8_t version : {pf::kVersion, pf::kCompletionVersion, pf::kDirectCompletionVersion,
                                       pf::kCodeProofVersion}) {
        pf::FrameBuffer frame{};
        std::size_t size = 0;
        CHECK(pf::encode(pf::FrameType::candidate, 123456, candidate.data(), candidate.size(), frame, size, version));
        v = air::classify(frame.data(), size);
        CHECK(v.family == air::Family::pairing && v.version == version && !v.newer());
    }
    std::array<std::uint8_t, 3> pairing{'O', 'P', static_cast<std::uint8_t>((5u << 4) | 1u)};
    CHECK(air::classify(pairing.data(), pairing.size()).newer());

    // The repeater's frames: version at [2], kind at [3].
    std::array<std::uint8_t, 4> relay{'O', 'R', 1, 2};
    v = air::classify(relay.data(), relay.size());
    CHECK(v.family == air::Family::relay && !v.newer() && air::frame_type(relay.data(), relay.size()) == 2);
    CHECK(air::frame_type(relay.data(), 3) == 0);
    relay[2] = 2;
    CHECK(air::classify(relay.data(), relay.size()).newer());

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

// I-512: the bench line for each received frame names its family and type.
void names_and_types() {
    CHECK(std::strcmp(air::name(air::Family::unknown), "unknown") == 0);
    CHECK(std::strcmp(air::name(air::Family::f5_rekey), "f5_rekey") == 0);
    CHECK(std::strcmp(air::name(air::Family::pair_packet), "pair_packet") == 0);
    CHECK(std::strcmp(air::name(static_cast<air::Family>(air::kFamilyCount)), "unknown") == 0);
    const std::array<std::uint8_t, 3> pairing{'O', 'P', (3u << 4) | 1u}, nearby{'O', 'D', (1u << 4) | 2u};
    CHECK(air::frame_type(pairing.data(), pairing.size()) == 1);
    CHECK(air::frame_type(nearby.data(), nearby.size()) == 2);
    const std::array<std::uint8_t, 6> packet{'O', 'T', 1, 2, 0, 44};
    CHECK(air::frame_type(packet.data(), packet.size()) == 2);
    CHECK(air::frame_type(packet.data(), 5) == 0 && air::frame_type(nullptr, 9) == 0);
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
    names_and_types();
    counter_counts_only_newer();
    if (failures) return EXIT_FAILURE;
    std::cout << "PASS: 3 air frame version groups (9 families, newer-partner counter)\n";
    return EXIT_SUCCESS;
}
