// Host tests: MeshTrail Repeater relay envelope v1 and protected relay admission
// (docs/protocol/REPEATER_RELAY_ENVELOPE_V1.md). Frames are built with the real
// Packet-v1 codec; the signature is a deterministic test stand-in (no crypto
// claim). Nothing here touches a radio.
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <vector>

#include "opentrail/packet_v1.hpp"
#include "opentrail/protected_relay_adapter.hpp"
#include "opentrail/relay_envelope.hpp"
#include "opentrail/single_repeater_forwarder.hpp"

namespace {

using namespace opentrail::delivery;
namespace pv1 = opentrail::protocol::v1;

int failures = 0;

void expect(bool condition, const char* expression, int line) {
    if (!condition) {
        std::cerr << "FAIL line " << line << ": " << expression << '\n';
        ++failures;
    }
}

#define EXPECT(expression) expect((expression), #expression, __LINE__)

constexpr std::uint64_t kGroup = 0x6A11C0DE00000001ULL;
constexpr std::uint32_t kEpoch = 3;
constexpr std::size_t kF8FrameMtu = 163;  // GroupPairChannel::kFrameMtu

relay::PublicKey key(std::uint8_t seed) {
    relay::PublicKey k{};
    for (std::size_t i = 0; i < k.size(); ++i) k[i] = static_cast<std::uint8_t>(seed * 17 + i + 1);
    return k;
}

const relay::PublicKey kAdmin = key(1);
const relay::PublicKey kMember = key(2);
const relay::PublicKey kOther = key(3);
const relay::PublicKey kOutsider = key(4);
const relay::PublicKey kRepeaterKey = key(5);

// Deterministic stand-in: only a holder of `identity` can produce the bytes the
// verifier recomputes for that identity. Not a signature scheme.
relay::Signature fake_signature(const relay::PublicKey& identity, opentrail::radio::ByteView message) {
    relay::Signature out{};
    for (std::size_t block = 0; block < 8; ++block) {
        std::uint64_t h = 0xCBF29CE484222325ULL ^ block;
        for (auto b : identity) h = (h ^ b) * 0x100000001B3ULL;
        for (std::size_t i = 0; i < message.size; ++i) h = (h ^ message.data[i]) * 0x100000001B3ULL;
        for (std::size_t i = 0; i < 8; ++i) out[block * 8 + i] = static_cast<std::uint8_t>(h >> (8 * i));
    }
    return out;
}

class FakeSigner final : public relay::EnvelopeSigner {
public:
    explicit FakeSigner(const relay::PublicKey& identity) : identity_(identity) {}
    bool sign(opentrail::radio::ByteView input, relay::Signature& out) noexcept override {
        if (fail) return false;
        out = fake_signature(identity_, input);
        return true;
    }
    bool fail{false};

private:
    relay::PublicKey identity_;
};

class FakeVerifier final : public RelaySignatureVerifier {
public:
    bool verify(const relay::PublicKey& k, opentrail::radio::ByteView message,
                opentrail::radio::ByteView signature) noexcept override {
        ++calls;
        if (signature.size != relay::kSignatureBytes) return false;
        const auto expected = fake_signature(k, message);
        return std::memcmp(expected.data(), signature.data, relay::kSignatureBytes) == 0;
    }
    int calls{0};
};

VerifiedRelayRoster roster(bool member_may_relay = true) {
    VerifiedRelayRoster r{};
    r.group = kGroup;
    r.epoch = kEpoch;
    r.roster_version = 4;
    r.repeater_alias = relay::alias_of(kRepeaterKey);
    r.member_count = 3;
    r.members[0] = {kAdmin, true};
    r.members[1] = {kMember, member_may_relay};
    r.members[2] = {kOther, true};
    return r;
}

struct Inner {
    std::array<std::uint8_t, 255> bytes{};
    std::size_t size{0};
};

pv1::Context context(const relay::PublicKey& from, const relay::PublicKey& to, std::uint32_t epoch) {
    pv1::Context c{};
    c.sender = from;
    c.recipient = to;
    c.transcript.fill(0x5A);
    c.sender_alias = relay::alias_of(from);
    c.recipient_alias = relay::alias_of(to);
    c.group = kGroup;
    c.epoch = epoch;
    c.direction = 0;
    return c;
}

Inner packet(const relay::PublicKey& from, const relay::PublicKey& to, std::uint32_t message_id,
             std::uint64_t counter, pv1::Type type = pv1::Type::data,
             std::uint16_t ciphertext = 103, std::uint8_t index = 0, std::uint8_t count = 1,
             std::uint32_t epoch = kEpoch, std::uint8_t tag_seed = 0x77) {
    pv1::Header h{};
    h.type = type;
    h.epoch = epoch;
    h.sender_alias = relay::alias_of(from);
    h.recipient_alias = relay::alias_of(to);
    h.message_id = message_id;
    h.counter = counter;
    h.fragment_index = index;
    h.fragment_count = count;
    h.ciphertext_bytes = ciphertext;
    std::vector<std::uint8_t> ct(ciphertext, 0xC3);
    std::array<std::uint8_t, 16> tag{};
    for (std::size_t i = 0; i < tag.size(); ++i) tag[i] = static_cast<std::uint8_t>(tag_seed + i * 3 + counter);
    Inner out{};
    const auto r = pv1::assemble_frame(h, context(from, to, epoch), {ct.data(), ct.size()},
                                       {tag.data(), tag.size()}, {out.bytes.data(), out.bytes.size()},
                                       60U + ciphertext);
    EXPECT(r.error == pv1::Error::none);
    out.size = r.encoded_bytes;
    return out;
}

struct Envelope {
    std::array<std::uint8_t, 255> bytes{};
    std::size_t size{0};
    opentrail::radio::ByteView view() const { return {bytes.data(), size}; }
};

Envelope wrap(const Inner& inner, const relay::PublicKey& signer_key, std::uint64_t group = kGroup) {
    FakeSigner signer{signer_key};
    Envelope e{};
    const auto built = relay::build_envelope(group, {inner.bytes.data(), inner.size}, signer,
                                             e.bytes.data(), e.bytes.size());
    EXPECT(built.error == relay::EnvelopeError::none);
    e.size = built.size;
    return e;
}

void test_keyless_header_matches_the_packet_v1_codec() {
    const auto inner = packet(kAdmin, kMember, 41, 9, pv1::Type::data, 103, 0, 1);
    relay::PublicPacketHeader h{};
    EXPECT(relay::parse_public_packet_header({inner.bytes.data(), inner.size}, h) == relay::EnvelopeError::none);
    const auto decoded = pv1::decode_frame({inner.bytes.data(), inner.size}, context(kAdmin, kMember, kEpoch), kF8FrameMtu);
    EXPECT(decoded.error == pv1::Error::none);
    EXPECT(h.epoch == decoded.header.epoch);
    EXPECT(h.sender_alias == decoded.header.sender_alias);
    EXPECT(h.recipient_alias == decoded.header.recipient_alias);
    EXPECT(h.message_id == decoded.header.message_id);
    EXPECT(h.counter == decoded.header.counter);
    EXPECT(h.fragment_index == decoded.header.fragment_index);
    EXPECT(h.fragment_count == decoded.header.fragment_count);
    EXPECT(h.ciphertext_bytes == decoded.header.ciphertext_bytes);
    EXPECT(static_cast<std::uint8_t>(h.type) == static_cast<std::uint8_t>(decoded.header.type));
    const auto ack = packet(kMember, kAdmin, 41, 2, pv1::Type::ack, 8);
    EXPECT(relay::parse_public_packet_header({ack.bytes.data(), ack.size}, h) == relay::EnvelopeError::none);
    EXPECT(h.type == relay::PacketType::ack);
}

void test_sizes_fit_one_lora_frame() {
    const auto inner = packet(kAdmin, kMember, 1, 1);  // full F8 DATA frame
    EXPECT(inner.size == kF8FrameMtu);
    const auto e = wrap(inner, kAdmin);
    EXPECT(e.size == 232);
    const auto ack = packet(kMember, kAdmin, 1, 1, pv1::Type::ack, 8);
    EXPECT(wrap(ack, kMember).size == 137);
    const auto largest = packet(kAdmin, kMember, 1, 1, pv1::Type::data, 126);  // 186-byte inner
    EXPECT(largest.size == relay::kMaximumInnerBytes);
    EXPECT(wrap(largest, kAdmin).size == 255);
    const auto too_big = packet(kAdmin, kMember, 1, 1, pv1::Type::data, 127);
    FakeSigner signer{kAdmin};
    std::array<std::uint8_t, 300> out{};
    EXPECT(relay::build_envelope(kGroup, {too_big.bytes.data(), too_big.size}, signer, out.data(), out.size()).error ==
           relay::EnvelopeError::bounds);
    EXPECT(relay::build_envelope(kGroup, {inner.bytes.data(), inner.size}, signer, out.data(), 231).error ==
           relay::EnvelopeError::bounds);
    signer.fail = true;
    const auto failed = relay::build_envelope(kGroup, {inner.bytes.data(), inner.size}, signer, out.data(), out.size());
    EXPECT(failed.error != relay::EnvelopeError::none && failed.size == 0);
}

void test_valid_data_and_ack_are_eligible_with_exact_bytes() {
    FakeVerifier verifier;
    ProtectedRelayAdapter adapter{roster(), verifier};
    EXPECT(adapter.valid());
    const auto e = wrap(packet(kAdmin, kMember, 7, 11), kAdmin);
    const auto r = adapter.admit(e.view());
    EXPECT(r.admission == RelayAdmission::eligible);
    EXPECT(r.exact_frame.data == e.bytes.data() && r.exact_frame.size == e.size);
    EXPECT(r.metadata.group_context_id == kGroup);
    EXPECT(r.metadata.source_alias == relay::alias_of(kAdmin));
    EXPECT(r.metadata.destination_alias == relay::alias_of(kMember));
    EXPECT(r.metadata.group_epoch == kEpoch);
    EXPECT(r.metadata.message_id != 0);
    EXPECT(r.metadata.source_authenticated && r.metadata.source_authorized && r.metadata.forwarding_permitted);
    const auto ack = wrap(packet(kMember, kAdmin, 7, 11, pv1::Type::ack, 8), kMember);
    EXPECT(adapter.admit(ack.view()).admission == RelayAdmission::eligible);
    EXPECT(adapter.status().eligible == 2 && verifier.calls == 2);
}

void test_every_single_byte_change_is_refused() {
    FakeVerifier verifier;
    ProtectedRelayAdapter adapter{roster(), verifier};
    const auto e = wrap(packet(kAdmin, kMember, 7, 11), kAdmin);
    for (std::size_t i = 0; i < e.size; ++i) {
        for (std::uint8_t flip : {0x01, 0x80}) {
            auto changed = e;
            changed.bytes[i] ^= flip;
            EXPECT(adapter.admit(changed.view()).admission != RelayAdmission::eligible);
        }
    }
    EXPECT(adapter.status().eligible == 0);
}

void test_signature_must_come_from_the_claimed_sender_and_group() {
    FakeVerifier verifier;
    ProtectedRelayAdapter adapter{roster(), verifier};
    const auto inner = packet(kAdmin, kMember, 7, 11);
    EXPECT(adapter.admit(wrap(inner, kOther).view()).admission == RelayAdmission::signature_invalid);
    EXPECT(adapter.admit(wrap(inner, kOutsider).view()).admission == RelayAdmission::signature_invalid);
    EXPECT(adapter.admit(wrap(inner, kAdmin, kGroup + 1).view()).admission == RelayAdmission::signature_invalid);
    EXPECT(adapter.status().signature_refused == 3);
}

void test_context_and_membership_refuse_before_the_signature() {
    FakeVerifier verifier;
    ProtectedRelayAdapter adapter{roster(), verifier};
    EXPECT(adapter.admit(wrap(packet(kAdmin, kMember, 7, 11, pv1::Type::data, 103, 0, 1, kEpoch + 1), kAdmin).view())
               .admission == RelayAdmission::wrong_epoch);
    EXPECT(adapter.admit(wrap(packet(kAdmin, kMember, 7, 11, pv1::Type::data, 103, 0, 1, kEpoch - 1), kAdmin).view())
               .admission == RelayAdmission::wrong_epoch);
    EXPECT(adapter.admit(wrap(packet(kOutsider, kMember, 7, 11), kOutsider).view()).admission ==
           RelayAdmission::unknown_source);
    EXPECT(adapter.admit(wrap(packet(kAdmin, kOutsider, 7, 11), kAdmin).view()).admission ==
           RelayAdmission::unknown_destination);
    EXPECT(adapter.admit(wrap(packet(kRepeaterKey, kMember, 7, 11), kRepeaterKey).view()).admission ==
           RelayAdmission::self_source);
    EXPECT(adapter.admit(wrap(packet(kAdmin, kRepeaterKey, 7, 11), kAdmin).view()).admission ==
           RelayAdmission::destination_is_repeater);
    EXPECT(verifier.calls == 0);

    FakeVerifier second;
    ProtectedRelayAdapter no_relay{roster(false), second};
    EXPECT(no_relay.admit(wrap(packet(kAdmin, kMember, 7, 11), kAdmin).view()).admission == RelayAdmission::not_permitted);
    EXPECT(no_relay.admit(wrap(packet(kMember, kAdmin, 7, 11), kMember).view()).admission == RelayAdmission::not_permitted);
    EXPECT(no_relay.admit(wrap(packet(kAdmin, kOther, 7, 11), kAdmin).view()).admission == RelayAdmission::eligible);
    EXPECT(second.calls == 1 && no_relay.status().permission_refused == 2);
}

void test_other_traffic_is_never_relayed() {
    FakeVerifier verifier;
    ProtectedRelayAdapter adapter{roster(), verifier};
    const auto raw = packet(kAdmin, kMember, 7, 11);  // direct Packet-v1, no envelope
    EXPECT(adapter.admit({raw.bytes.data(), raw.size}).admission == RelayAdmission::not_envelope);
    // F5 OP v1 pairing frames start with 'O' 'P'.
    std::array<std::uint8_t, 194> pairing{};
    pairing[0] = 0x4F;
    pairing[1] = 0x50;
    EXPECT(adapter.admit({pairing.data(), pairing.size()}).admission == RelayAdmission::not_envelope);
    const std::uint8_t one = 0x4F;
    EXPECT(adapter.admit({&one, 1}).admission == RelayAdmission::not_envelope);
    EXPECT(adapter.admit({nullptr, 0}).admission == RelayAdmission::invalid_argument);
    std::array<std::uint8_t, 256> oversize{};
    oversize[0] = 0x4F;
    oversize[1] = 0x52;
    EXPECT(adapter.admit({oversize.data(), oversize.size()}).admission == RelayAdmission::malformed);

    auto e = wrap(packet(kAdmin, kMember, 7, 11), kAdmin);
    auto version = e;
    version.bytes[2] = 2;
    EXPECT(adapter.admit(version.view()).admission == RelayAdmission::unsupported);
    auto proof = e;
    proof.bytes[3] = 2;
    EXPECT(adapter.admit(proof.view()).admission == RelayAdmission::unsupported);
    auto length = e;
    length.bytes[4] = static_cast<std::uint8_t>(length.bytes[4] - 1);
    EXPECT(adapter.admit(length.view()).admission == RelayAdmission::malformed);
    auto trailing = e;
    trailing.size = e.size - 1;
    EXPECT(adapter.admit(trailing.view()).admission == RelayAdmission::malformed);
    auto inner_version = e;
    inner_version.bytes[relay::kEnvelopeHeaderBytes + 2] = 2;
    EXPECT(adapter.admit(inner_version.view()).admission == RelayAdmission::unsupported);
    // An ACK claiming fragments, and a zero counter: refused by shape.
    auto bad_ack = wrap(packet(kMember, kAdmin, 7, 11, pv1::Type::ack, 8), kMember);
    bad_ack.bytes[relay::kEnvelopeHeaderBytes + 9] = 2;
    EXPECT(adapter.admit(bad_ack.view()).admission == RelayAdmission::malformed);
    auto zero_counter = e;
    for (std::size_t i = 34; i < 42; ++i) zero_counter.bytes[relay::kEnvelopeHeaderBytes + i] = 0;
    EXPECT(adapter.admit(zero_counter.view()).admission == RelayAdmission::malformed);
    EXPECT(verifier.calls == 0 && adapter.status().eligible == 0);
}

void test_invalid_roster_refuses_everything() {
    FakeVerifier verifier;
    auto zero_group = roster();
    zero_group.group = 0;
    auto one_member = roster();
    one_member.member_count = 1;
    auto too_many = roster();
    too_many.member_count = kRelayRosterCapacity + 1;
    auto duplicate = roster();
    duplicate.members[2] = duplicate.members[0];
    auto repeater_member = roster();
    repeater_member.members[2] = {kRepeaterKey, true};
    auto zero_key = roster();
    zero_key.members[1].identity_public_key = {};
    auto zero_alias = roster();
    for (std::size_t i = 0; i < 8; ++i) zero_alias.members[1].identity_public_key[i] = 0;
    for (const auto& bad : {zero_group, one_member, too_many, duplicate, repeater_member, zero_key, zero_alias}) {
        ProtectedRelayAdapter adapter{bad, verifier};
        EXPECT(!adapter.valid());
        EXPECT(adapter.admit(wrap(packet(kAdmin, kMember, 7, 11), kAdmin).view()).admission ==
               RelayAdmission::invalid_roster);
    }
    EXPECT(verifier.calls == 0);
}

SingleRepeaterPolicy forwarding_policy(std::uint32_t age_ms = 5000) {
    return {1, true, 8, 32, 60000, age_ms};
}

void test_forwarder_releases_the_identical_envelope() {
    FakeVerifier verifier;
    ProtectedRelayAdapter adapter{roster(), verifier};
    DuplicateWindow duplicates{2000};
    SingleRepeaterForwarder forwarder{relay::alias_of(kRepeaterKey), kGroup, kEpoch, forwarding_policy(), duplicates};
    const auto e = wrap(packet(kAdmin, kMember, 7, 11), kAdmin);
    const auto r = adapter.admit(e.view());
    EXPECT(r.admission == RelayAdmission::eligible);
    EXPECT(forwarder.process(r.metadata, r.exact_frame, 100).queued);
    const auto out = forwarder.next_forward(150);
    EXPECT(out.has_frame);
    EXPECT(out.frame.size == e.size);
    EXPECT(std::memcmp(out.frame.bytes.data(), e.bytes.data(), e.size) == 0);
    // The relayed bytes are again a valid envelope for the same roster.
    EXPECT(adapter.admit({out.frame.bytes.data(), out.frame.size}).admission == RelayAdmission::eligible);
}

void test_fragments_and_exchanges_are_not_collapsed() {
    FakeVerifier verifier;
    ProtectedRelayAdapter adapter{roster(), verifier};
    DuplicateWindow duplicates{2000};
    SingleRepeaterForwarder forwarder{relay::alias_of(kRepeaterKey), kGroup, kEpoch, forwarding_policy(), duplicates};
    // Three fragments of one message share message ID 9 but are three frames.
    const auto f0 = wrap(packet(kAdmin, kMember, 9, 20, pv1::Type::data, 103, 0, 3), kAdmin);
    const auto f1 = wrap(packet(kAdmin, kMember, 9, 21, pv1::Type::data, 103, 1, 3), kAdmin);
    const auto f2 = wrap(packet(kAdmin, kMember, 9, 22, pv1::Type::data, 40, 2, 3), kAdmin);
    // The same sender, message ID and counter to a different recipient.
    const auto other = wrap(packet(kAdmin, kOther, 9, 20, pv1::Type::data, 103, 0, 3), kAdmin);
    std::vector<std::uint32_t> ids;
    for (const auto* e : {&f0, &f1, &f2, &other}) {
        const auto r = adapter.admit(e->view());
        EXPECT(r.admission == RelayAdmission::eligible);
        ids.push_back(r.metadata.message_id);
        EXPECT(forwarder.process(r.metadata, r.exact_frame, 100).queued);
    }
    for (std::size_t i = 0; i < ids.size(); ++i) {
        for (std::size_t j = 0; j < i; ++j) EXPECT(ids[i] != ids[j]);
    }
    EXPECT(forwarder.status().queue_depth == 4);
    // Same header values, different tag (another scope between the same pair).
    const auto same_header = wrap(packet(kAdmin, kMember, 9, 20, pv1::Type::data, 103, 0, 3, kEpoch, 0x11), kAdmin);
    const auto r = adapter.admit(same_header.view());
    EXPECT(r.admission == RelayAdmission::eligible && r.metadata.message_id != ids[0]);
}

void test_exact_retry_is_relayed_again_only_after_retention() {
    FakeVerifier verifier;
    ProtectedRelayAdapter adapter{roster(), verifier};
    // Retention shorter than the endpoint retry (F8: 5 s, up to 4 attempts):
    // a lost relay is repaired by the sender's exact retry.
    DuplicateWindow duplicates{2000};
    SingleRepeaterForwarder forwarder{relay::alias_of(kRepeaterKey), kGroup, kEpoch, forwarding_policy(), duplicates};
    const auto e = wrap(packet(kAdmin, kMember, 7, 11), kAdmin);
    const auto first = adapter.admit(e.view());
    const auto again = adapter.admit(e.view());
    EXPECT(first.metadata.message_id == again.metadata.message_id);
    EXPECT(forwarder.process(first.metadata, first.exact_frame, 1000).queued);
    const auto echo = forwarder.process(again.metadata, again.exact_frame, 1500);
    EXPECT(!echo.queued && echo.disposition == SingleRepeaterDisposition::duplicate);
    EXPECT(forwarder.next_forward(1600).has_frame);
    EXPECT(forwarder.process(again.metadata, again.exact_frame, 6000).queued);
}

void test_new_epoch_roster_refuses_old_frames() {
    FakeVerifier verifier;
    auto next = roster();
    next.epoch = kEpoch + 1;
    next.roster_version = 5;
    next.member_count = 2;  // kOther removed
    ProtectedRelayAdapter adapter{next, verifier};
    EXPECT(adapter.admit(wrap(packet(kAdmin, kMember, 7, 11), kAdmin).view()).admission == RelayAdmission::wrong_epoch);
    EXPECT(adapter.admit(wrap(packet(kAdmin, kOther, 7, 11, pv1::Type::data, 103, 0, 1, kEpoch + 1), kAdmin).view())
               .admission == RelayAdmission::unknown_destination);
    EXPECT(adapter.admit(wrap(packet(kAdmin, kMember, 7, 11, pv1::Type::data, 103, 0, 1, kEpoch + 1), kAdmin).view())
               .admission == RelayAdmission::eligible);
}

void test_signing_input_layout() {
    const auto e = wrap(packet(kAdmin, kMember, 7, 11), kAdmin);
    std::array<std::uint8_t, relay::kSigningInputCapacity> input{};
    const auto parsed = relay::parse_envelope(e.view());
    EXPECT(parsed.error == relay::EnvelopeError::none);
    const auto n = relay::signing_input(kGroup, parsed.view.signed_part, input.data(), input.size());
    EXPECT(n == relay::kSignatureDomainBytes + 8 + e.size - relay::kSignatureBytes);
    EXPECT(std::memcmp(input.data(), "MeshTrail relay envelope v1", relay::kSignatureDomainBytes) == 0);
    EXPECT(input[relay::kSignatureDomainBytes - 1] == 0);
    EXPECT(input[relay::kSignatureDomainBytes] == 0x6A && input[relay::kSignatureDomainBytes + 7] == 0x01);
    EXPECT(std::memcmp(input.data() + relay::kSignatureDomainBytes + 8, e.bytes.data(), e.size - relay::kSignatureBytes) == 0);
    EXPECT(relay::signing_input(0, parsed.view.signed_part, input.data(), input.size()) == 0);
    EXPECT(relay::signing_input(kGroup, parsed.view.signed_part, input.data(), n - 1) == 0);
    EXPECT(relay::signing_input(kGroup, parsed.view.signed_part, input.data() + 0, input.size()) == n);
}

}  // namespace

int main() {
    test_keyless_header_matches_the_packet_v1_codec();
    test_sizes_fit_one_lora_frame();
    test_valid_data_and_ack_are_eligible_with_exact_bytes();
    test_every_single_byte_change_is_refused();
    test_signature_must_come_from_the_claimed_sender_and_group();
    test_context_and_membership_refuse_before_the_signature();
    test_other_traffic_is_never_relayed();
    test_invalid_roster_refuses_everything();
    test_forwarder_releases_the_identical_envelope();
    test_fragments_and_exchanges_are_not_collapsed();
    test_exact_retry_is_relayed_again_only_after_retention();
    test_new_epoch_roster_refuses_old_frames();
    test_signing_input_layout();
    if (failures) {
        std::cerr << failures << " protected relay check(s) failed\n";
        return 1;
    }
    std::cout << "protected relay adapter: 13 groups passed\n";
    return 0;
}
