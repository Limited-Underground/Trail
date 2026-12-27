#include "opentrail/group_pair_channel.hpp"

#include <algorithm>
#include <cstring>

#include <sodium/crypto_aead_chacha20poly1305.h>
#include <sodium/crypto_kdf_hkdf_sha256.h>
#include <sodium/utils.h>

namespace opentrail::companion {
namespace {

using Type = protocol::v1::Type;

void put_be(unsigned char* out, std::uint64_t value, unsigned size) {
    for (unsigned i = 0; i < size; ++i) out[size - 1 - i] = static_cast<unsigned char>(value >> (8 * i));
}

std::uint64_t alias(const identity::roster::PublicKey& key) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i) value = (value << 8) | key[i];
    return value;
}

template <std::size_t Size>
bool nonzero(const std::array<std::uint8_t, Size>& value) {
    return std::any_of(value.begin(), value.end(), [](std::uint8_t b) { return b != 0; });
}

// Group pairs get their own label, so a group pair key can never produce an
// F5 or direct-conversation binding even from equal inputs.
constexpr char kLabel[] = "OpenTrail Packet-v1 QR group pair binding HKDF-SHA256 v1";
// I-159: introduced pairs (two members, keys from their signed binding).
constexpr char kIntroducedLabel[] = "OpenTrail Packet-v1 introduced group pair binding HKDF-SHA256 v1";
constexpr std::size_t kLongestLabel = sizeof(kIntroducedLabel) > sizeof(kLabel) ? sizeof(kIntroducedLabel) - 1
                                                                                : sizeof(kLabel) - 1;
// From the admin to the member, and back.
constexpr std::uint8_t kFromAdmin = 0, kFromMember = 1;
// Group texts are rare: allow a few attempts and up to 40 seconds.
// I-550 (bench 2026-12-26): a frame the radio could not take in one poll waited
// the whole 5 s of an unanswered one; the first roster after a join did.
constexpr delivery::DeliveryPolicy kPolicy{true, 4, 5000, 40000, 250};

}  // namespace

GroupPairChannel::GroupPairChannel(const Keys& keys, const Lanes& lanes, radio::RadioTransport& radio,
                                   Admission admit, void* admission_context)
    : keys_(keys), lanes_(lanes), radio_(radio), admit_(admit), admission_context_(admission_context) {}

GroupPairChannel::~GroupPairChannel() {
    close();
    sodium_memzero(keys_.transmit.data(), keys_.transmit.size());
    sodium_memzero(keys_.receive.data(), keys_.receive.size());
}

bool GroupPairChannel::valid(void* context, std::uint64_t, std::uint64_t) {
    return context && static_cast<GroupPairChannel*>(context)->open_;
}

void GroupPairChannel::closed(void* context, std::uint64_t) {
    if (context) static_cast<GroupPairChannel*>(context)->open_ = false;
}

bool GroupPairChannel::derive_keys(const Keys& keys, Binding& out, const Key& split, bool from_local,
                                   Type purpose) {
    const auto& sender = from_local ? keys.local : keys.peer;
    const auto& recipient = from_local ? keys.peer : keys.local;
    const bool from_admin = from_local == keys.local_is_admin;
    const std::uint8_t direction = from_admin ? kFromAdmin : kFromMember;

    std::array<unsigned char, kLongestLabel + 32 + 32 + 8 + 4 + 1 + 1> info{};
    std::size_t at = 0;
    const char* label = keys.introduced ? kIntroducedLabel : kLabel;
    const std::size_t label_size = keys.introduced ? sizeof(kIntroducedLabel) - 1 : sizeof(kLabel) - 1;
    std::memcpy(info.data(), label, label_size);
    at += label_size;
    std::memcpy(info.data() + at, sender.data(), 32);
    at += 32;
    std::memcpy(info.data() + at, recipient.data(), 32);
    at += 32;
    put_be(info.data() + at, keys.group, 8);
    at += 8;
    put_be(info.data() + at, keys.epoch, 4);
    at += 4;
    info[at++] = direction;
    info[at++] = static_cast<unsigned char>(purpose);

    std::array<unsigned char, 32> prk{};
    std::array<unsigned char, 52> material{};
    const bool ok =
        crypto_kdf_hkdf_sha256_extract(prk.data(), keys.transaction.data(), keys.transaction.size(), split.data(),
                                       split.size()) == 0 &&
        crypto_kdf_hkdf_sha256_expand(material.data(), material.size(), reinterpret_cast<const char*>(info.data()),
                                      at, prk.data()) == 0;
    if (ok) {
        out = {};
        out.purpose = purpose;
        std::copy_n(material.begin(), 32, out.key.begin());
        std::copy_n(material.begin() + 32, out.domain.size(), out.domain.begin());
        std::copy_n(material.begin() + 48, out.prefix.size(), out.prefix.begin());
        out.lease_domain = out.domain;
        auto& c = out.context;
        c.sender = sender;
        c.recipient = recipient;
        c.transcript = keys.transaction;
        c.sender_alias = alias(sender);
        c.recipient_alias = alias(recipient);
        c.group = keys.group;
        c.epoch = keys.epoch;
        c.direction = direction;
    }
    sodium_memzero(prk.data(), prk.size());
    sodium_memzero(material.data(), material.size());
    return ok;
}

bool GroupPairChannel::derive(Binding& out, const Key& split, bool from_local, Type purpose) {
    if (!derive_keys(keys_, out, split, from_local, purpose)) return false;
    out.lease_id = 1;
    out.validity = &GroupPairChannel::valid;
    out.validity_context = this;
    out.close_owner = &GroupPairChannel::closed;
    out.active = true;
    return true;
}

bool GroupPairChannel::authentic(const Keys& keys, View frame) {
    if (!frame.data || frame.size < protocol::v1::header_bytes) return false;
    const auto type = static_cast<Type>(frame.data[3]);
    if (type != Type::data && type != Type::ack) return false;
    Binding binding{};
    bool ok = derive_keys(keys, binding, keys.receive, false, type);
    if (ok) {
        // The same checks, in the same order, as Node::receive() in
        // packet_v1_selected_core.hpp, up to the decryption: change both.
        const auto parsed = protocol::v1::decode_frame(frame, binding.context, kFrameMtu);
        ok = parsed.error == protocol::v1::Error::none && parsed.header.type == type &&
             parsed.header.fragment_count == 1;
        std::array<unsigned char, protocol::v1::aad_bytes> aad{};
        std::array<unsigned char, kFrameMtu> plain{};
        unsigned long long size = 0;
        if (ok) {
            const auto nonce = security::compose_aead_nonce(
                {binding.lease_domain, binding.domain, binding.prefix, parsed.header.counter});
            ok = nonce.composed() &&
                 protocol::v1::aad(parsed.header, binding.context, aad) == protocol::v1::Error::none &&
                 crypto_aead_chacha20poly1305_ietf_decrypt(plain.data(), &size, nullptr, parsed.ciphertext.data,
                                                           parsed.ciphertext.size + 16, aad.data(), aad.size(),
                                                           nonce.bytes.data(), binding.key.data()) == 0;
        }
        sodium_memzero(plain.data(), plain.size());
    }
    sodium_memzero(binding.key.data(), binding.key.size());
    return ok;
}

bool GroupPairChannel::start_replay(security_eval::EvaluationReplayStore& store, const Binding& binding,
                                    bool blank) {
    security_eval::EvaluationReplayStore::Context context{};
    std::copy(binding.domain.begin(), binding.domain.end(), context.begin());
    std::copy(binding.prefix.begin(), binding.prefix.end(), context.begin() + binding.domain.size());
    // Only a lane with no record of these keys may start fresh.
    return store.start(context, blank) == security_eval::ReplayError::none;
}

bool GroupPairChannel::open(Clock clock, OpenTimes* times) {
    // One open per instance: a closed link is rebuilt as a new instance, so
    // the counter and replay owners always start from the kept records.
    if (used_) return false;
    used_ = true;
    const auto& l = lanes_;
    const std::array<persistence::PersistentStorage*, 4> stores{l.data_tx, l.ack_tx, l.data_rx, l.ack_rx};
    for (std::size_t i = 0; i < stores.size(); ++i) {
        if (!stores[i]) return false;
        for (std::size_t j = 0; j < i; ++j)
            if (stores[i] == stores[j]) return false;
    }
    if (keys_.group == 0 || keys_.epoch == 0 || !nonzero(keys_.local) || !nonzero(keys_.peer) ||
        keys_.local == keys_.peer || alias(keys_.local) == alias(keys_.peer) || !nonzero(keys_.transaction) ||
        !nonzero(keys_.transmit) || !nonzero(keys_.receive))
        return false;
    open_ = true;
    if (!derive(data_tx_, keys_.transmit, true, Type::data) || !derive(ack_tx_, keys_.transmit, true, Type::ack) ||
        !derive(data_rx_, keys_.receive, false, Type::data) || !derive(ack_rx_, keys_.receive, false, Type::ack)) {
        close();
        return false;
    }
    auto& owners = owners_.emplace(lanes_);
    using CounterError = persistence::OutboundCounterError;
    const auto began = clock.us();
    const bool counting =
        owners.data_counter.start({data_tx_.domain, keys_.epoch, kLeaseSize}) == CounterError::none &&
        owners.ack_counter.start({ack_tx_.domain, keys_.epoch, kLeaseSize}) == CounterError::none;
    const auto counted = clock.us();
    const bool started = counting && start_replay(owners.data_replay, data_rx_, l.data_rx_blank) &&
                         start_replay(owners.ack_replay, ack_rx_, l.ack_rx_blank);
    if (times) {
        times->counters += counted - began;
        times->floors += clock.us() - counted;
    }
    if (!started) {
        close();
        return false;
    }
    auto& delivery = delivery_.emplace(radio_);
    node_.emplace(data_tx_, ack_tx_, data_rx_, ack_rx_, owners.data_counter, owners.ack_counter, owners.data_replay,
                  owners.ack_replay, delivery, nullptr, nullptr, kPolicy, admit_, admission_context_);
    return true;
}

bool GroupPairChannel::send(std::uint32_t id, View plain, std::uint64_t now_ms) {
    if (!usable() || in_flight_ != 0 || id == 0 || !plain.data || plain.size == 0 || plain.size > kPlaintextBytes)
        return false;
    if (!node_->send(id, plain, now_ms)) return false;
    in_flight_ = id;
    return true;
}

GroupPairChannel::Received GroupPairChannel::receive(View frame, std::uint64_t now_ms) {
    if (!usable() || !frame.data || frame.size < protocol::v1::header_bytes) return Received::not_mine;
    const auto type = static_cast<Type>(frame.data[3]);
    if (type != Type::data && type != Type::ack) return Received::not_mine;
    Frame ack{};
    const auto outcome = node_->receive(frame, type, ack, now_ms);
    using Outcome = protocol::v1::selected_packet_detail::Outcome;
    switch (outcome) {
    case Outcome::delivered:
    case Outcome::duplicate:
        if (ack.size != 0) pending_ack_ = ack;
        return outcome == Outcome::delivered ? Received::delivered : Received::duplicate;
    case Outcome::acknowledged:
        in_flight_ = 0;
        return Received::acknowledged;
    case Outcome::storage_failure:
        if (in_flight_ != 0) failure_ = in_flight_;
        in_flight_ = 0;
        close();
        return Received::failed;
    case Outcome::rejected:
        break;
    }
    if (!open_) {  // the engine closed itself
        if (in_flight_ != 0) failure_ = in_flight_;
        in_flight_ = 0;
        close();
    }
    return Received::not_mine;
}

GroupPairChannel::View GroupPairChannel::last_plain() const {
    return usable() ? node_->last_plain() : View{};
}

void GroupPairChannel::service(std::uint64_t now_ms) {
    if (!usable()) return;
    if (pending_ack_.size != 0) {
        const auto sent = radio_.send({pending_ack_.bytes.data(), pending_ack_.size}, now_ms);
        // A busy radio keeps the ACK for the next poll; any other answer drops
        // it, and the peer's retry gets the cached ACK again.
        if (sent.error != radio::RadioError::busy && sent.error != radio::RadioError::queue_full)
            pending_ack_ = {};
    }
    node_->service(now_ms);
    // The engine closes itself when a delivery fails; its sent identity then
    // reads as empty.
    if (in_flight_ != 0 && (!open_ || !node_->sent_identity())) {
        failure_ = in_flight_;
        in_flight_ = 0;
        close();
    }
}

std::optional<std::uint32_t> GroupPairChannel::take_failure() {
    const auto failed = failure_;
    failure_.reset();
    return failed;
}

void GroupPairChannel::wipe() {
    sodium_memzero(data_tx_.key.data(), data_tx_.key.size());
    sodium_memzero(ack_tx_.key.data(), ack_tx_.key.size());
    sodium_memzero(data_rx_.key.data(), data_rx_.key.size());
    sodium_memzero(ack_rx_.key.data(), ack_rx_.key.size());
    sodium_memzero(&pending_ack_, sizeof pending_ack_);
}

void GroupPairChannel::close() {
    if (in_flight_ != 0) {
        failure_ = in_flight_;
        in_flight_ = 0;
    }
    open_ = false;
    // The engine wipes its own copies; the lanes are never retired here.
    node_.reset();
    delivery_.reset();
    owners_.reset();
    wipe();
}

}  // namespace opentrail::companion
