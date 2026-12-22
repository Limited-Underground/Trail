// Host tests for the signed USB update path (A11 step 3,
// firmware/components/update/src/usb_update.cpp): the image descriptor, the
// line protocol, the update session against a fake OTA slot, and the trial
// boot confirm or rollback.

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "opentrail/usb_update.hpp"

using namespace opentrail::update::usb;

namespace {
int failures = 0;
#define EXPECT(condition)                                                  \
    do {                                                                   \
        if (!(condition)) {                                                \
            ++failures;                                                    \
            std::cerr << "FAIL line " << __LINE__ << ": " #condition "\n"; \
        }                                                                  \
    } while (false)

// A stand-in digest: the session only compares the slot's digest with the
// one BEGIN announced, so any fixed function of the bytes will do.
std::array<std::uint8_t, 32> fake_digest(const std::vector<std::uint8_t>& bytes) {
    std::array<std::uint8_t, 32> out{};
    std::uint64_t h = 1469598103934665603ULL;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        h = (h ^ bytes[i]) * 1099511628211ULL;
        out[i % 32] = static_cast<std::uint8_t>(out[i % 32] ^ static_cast<std::uint8_t>(h >> 24));
    }
    for (std::size_t i = 0; i < 32; ++i) out[i] = static_cast<std::uint8_t>(out[i] ^ (h >> (i % 8)));
    return out;
}

std::vector<std::uint8_t> make_image(std::size_t size, std::uint32_t generation, std::uint8_t board) {
    std::vector<std::uint8_t> image(size);
    for (std::size_t i = 0; i < size; ++i) image[i] = static_cast<std::uint8_t>(i * 7 + 3);
    image[0] = 0xE9;
    image[1] = 4;
    const std::uint32_t magic = kAppDescMagic;
    for (unsigned i = 0; i < 4; ++i) image[kAppDescOffset + i] = static_cast<std::uint8_t>(magic >> (8 * i));
    const auto desc = encode_generation({generation, board});
    std::memcpy(image.data() + kGenerationDescOffset, desc.data(), desc.size());
    return image;
}

class FakeSlot final : public UpdateSlotPort {
public:
    std::uint32_t slot_capacity{0x500000};
    std::vector<std::uint8_t> bytes;
    bool open{false}, finished{false}, activated{false}, aborted{false};
    bool fail_begin{false}, fail_write{false}, refuse_finish{false}, fail_activate{false};
    unsigned begins{0};

    std::uint32_t capacity() override { return slot_capacity; }
    bool begin(std::uint32_t) override {
        ++begins;
        if (fail_begin) return false;
        bytes.clear();
        open = true;
        finished = activated = aborted = false;
        return true;
    }
    bool write(const std::uint8_t* data, std::size_t size) override {
        if (!open || fail_write) return false;
        bytes.insert(bytes.end(), data, data + size);
        return true;
    }
    bool finish() override {
        if (!open) return false;
        open = false;
        finished = !refuse_finish;
        return finished;
    }
    bool slot_sha256(std::uint32_t size, std::array<std::uint8_t, 32>& out) override {
        if (!finished || size != bytes.size()) return false;
        out = fake_digest(bytes);
        return true;
    }
    bool activate() override {
        if (!finished || fail_activate) return false;
        activated = true;
        return true;
    }
    void abort() override {
        open = false;
        aborted = true;
    }
};

std::string hex(const std::uint8_t* data, std::size_t size) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    for (std::size_t i = 0; i < size; ++i) {
        out += digits[data[i] >> 4];
        out += digits[data[i] & 15];
    }
    return out;
}

std::string base64(const std::uint8_t* data, std::size_t size) {
    static const char* alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (std::size_t i = 0; i < size; i += 3) {
        const std::uint32_t a = data[i];
        const std::uint32_t b = i + 1 < size ? data[i + 1] : 0;
        const std::uint32_t c = i + 2 < size ? data[i + 2] : 0;
        const std::uint32_t group = (a << 16) | (b << 8) | c;
        out += alphabet[(group >> 18) & 63];
        out += alphabet[(group >> 12) & 63];
        out += i + 1 < size ? alphabet[(group >> 6) & 63] : '=';
        out += i + 2 < size ? alphabet[group & 63] : '=';
    }
    return out;
}

std::string begin_line(const std::vector<std::uint8_t>& image, std::uint32_t generation) {
    const auto digest = fake_digest(image);
    return "LUUP1 BEGIN " + std::to_string(image.size()) + " " + hex(digest.data(), digest.size()) + " " +
           std::to_string(generation);
}

std::string data_line(const std::vector<std::uint8_t>& image, std::size_t offset, std::size_t size) {
    const std::uint32_t crc = crc32(image.data() + offset, size);
    const std::uint8_t c[4] = {static_cast<std::uint8_t>(crc >> 24), static_cast<std::uint8_t>(crc >> 16),
                               static_cast<std::uint8_t>(crc >> 8), static_cast<std::uint8_t>(crc)};
    return "LUUP1 DATA " + std::to_string(offset) + " " + base64(image.data() + offset, size) + " " + hex(c, 4);
}

Reply send(UpdateSession& session, const std::string& line, std::uint64_t now = 0) {
    Command command{};
    const auto parsed = parse_line(line, command);
    if (parsed != ParseResult::command) return {false, UpdateError::malformed, CommandKind::none, 0, false};
    return session.handle(command, now);
}

// Sends a whole image in kMaxChunkBytes pieces; returns the END reply.
Reply send_image(UpdateSession& session, const std::vector<std::uint8_t>& image, std::uint32_t generation) {
    auto reply = send(session, begin_line(image, generation));
    if (!reply.ok) return reply;
    for (std::size_t offset = 0; offset < image.size(); offset += kMaxChunkBytes) {
        const std::size_t n = std::min(kMaxChunkBytes, image.size() - offset);
        reply = send(session, data_line(image, offset, n));
        if (!reply.ok) return reply;
    }
    return send(session, "LUUP1 END");
}

SessionPolicy policy() { return {7, 5, 2, 30'000}; }

// ---------------------------------------------------------------------------

void test_descriptor() {
    const auto image = make_image(1000, 9, 3);
    ImageGeneration out{};
    EXPECT(parse_image_generation(image.data(), image.size(), out) && out.generation == 9 && out.board == 3);
    EXPECT(!parse_image_generation(image.data(), kImageHeadBytes - 1, out));
    for (const std::size_t at : {std::size_t{0}, kAppDescOffset, kGenerationDescOffset, kGenerationDescOffset + 4,
                                 kGenerationDescOffset + 6, kGenerationDescOffset + 13}) {
        auto bad = image;
        bad[at] ^= 0x40;
        EXPECT(!parse_image_generation(bad.data(), bad.size(), out));
    }
    auto board = image;
    board[kGenerationDescOffset + 5] = 4;  // no such board
    EXPECT(!parse_image_generation(board.data(), board.size(), out));
    EXPECT(!parse_image_generation(make_image(1000, 0, 2).data(), 1000, out));  // generation 0 is development
}

void test_line_parsing() {
    Command c{};
    EXPECT(parse_line("I (123) ot_bench: heartbeat", c) == ParseResult::not_update);
    EXPECT(parse_line("LUUP1 END", c) == ParseResult::command && c.kind == CommandKind::end);
    EXPECT(parse_line("LUUP1 ABORT", c) == ParseResult::command && c.kind == CommandKind::abort);
    EXPECT(parse_line("LUUP1 END now", c) == ParseResult::malformed);
    EXPECT(parse_line("LUUP1 FLASH 0", c) == ParseResult::malformed);
    const std::string digest(64, 'a');
    EXPECT(parse_line("LUUP1 BEGIN 4096 " + digest + " 12", c) == ParseResult::command &&
           c.kind == CommandKind::begin && c.size == 4096 && c.generation == 12 && c.sha256[0] == 0xaa);
    EXPECT(parse_line("LUUP1 BEGIN 4096 " + std::string(64, 'A') + " 12", c) == ParseResult::malformed);
    EXPECT(parse_line("LUUP1 BEGIN 04096 " + digest + " 12", c) == ParseResult::malformed);
    EXPECT(parse_line("LUUP1 BEGIN 4294967296 " + digest + " 12", c) == ParseResult::malformed);
    EXPECT(parse_line("LUUP1 BEGIN 4096 " + digest, c) == ParseResult::malformed);
    const std::vector<std::uint8_t> bytes{1, 2, 3, 4, 5};
    EXPECT(parse_line(data_line(bytes, 0, 5), c) == ParseResult::command && c.kind == CommandKind::data &&
           c.data_bytes == 5 && c.data[4] == 5 && c.size == crc32(bytes.data(), 5));
    EXPECT(parse_line("LUUP1 DATA 0 AQID= 00000000", c) == ParseResult::malformed);   // bad length
    EXPECT(parse_line("LUUP1 DATA 0 AQIDBB== 00000000", c) == ParseResult::malformed);  // non-canonical bits
    EXPECT(parse_line("LUUP1 DATA 0 A=ID 00000000", c) == ParseResult::malformed);   // padding inside
    EXPECT(parse_line("LUUP1 DATA 0 AQ=A 00000000", c) == ParseResult::malformed);   // data after padding
    const std::string big(260, 'A');
    EXPECT(parse_line("LUUP1 DATA 0 " + big + " 00000000", c) == ParseResult::malformed);  // over 192 bytes
    EXPECT(parse_line("LUUP1 STATUS " + std::string(400, 'x'), c) == ParseResult::malformed);
    // CRC-32 check value (IEEE): "123456789" -> cbf43926.
    const char* check = "123456789";
    EXPECT(crc32(reinterpret_cast<const std::uint8_t*>(check), 9) == 0xCBF43926U);
}

void test_full_update() {
    FakeSlot slot;
    UpdateSession session{slot, policy()};
    const auto image = make_image(5000, 8, 2);
    const auto end = send_image(session, image, 8);
    EXPECT(end.ok && end.reboot && end.value == 8);
    EXPECT(slot.bytes == image && slot.finished && slot.activated && !slot.aborted);
    EXPECT(session.state() == SessionState::activated);
    // Nothing more is accepted until the board restarts.
    EXPECT(!send(session, begin_line(make_image(5000, 9, 2), 9)).ok && slot.begins == 1);
    char line[80];
    EXPECT(std::string(line, format_reply(end, line, sizeof line)) == "LUUP1 OK END 8 REBOOT");
}

void test_refusals_before_any_write() {
    // Not newer than the running image (7) or the floor.
    for (const std::uint32_t generation : {1U, 5U, 7U}) {
        FakeSlot slot;
        UpdateSession session{slot, policy()};
        const auto r = send(session, begin_line(make_image(1000, generation, 2), generation));
        EXPECT(!r.ok && r.error == UpdateError::not_newer && slot.begins == 0);
    }
    {
        FakeSlot slot;
        UpdateSession session{slot, {3, 10, 2, 30'000}};  // floor above the running image
        EXPECT(send(session, begin_line(make_image(1000, 10, 2), 10)).error == UpdateError::not_newer);
        EXPECT(send(session, begin_line(make_image(1000, 11, 2), 11)).ok);
    }
    {
        FakeSlot slot;
        slot.slot_capacity = 4000;
        UpdateSession session{slot, policy()};
        EXPECT(send(session, begin_line(make_image(4001, 8, 2), 8)).error == UpdateError::too_large);
        EXPECT(send(session, begin_line(make_image(kImageHeadBytes - 1, 8, 2), 8)).error == UpdateError::too_large);
        EXPECT(slot.begins == 0);
    }
    {
        FakeSlot slot;
        slot.fail_begin = true;
        UpdateSession session{slot, policy()};
        EXPECT(send(session, begin_line(make_image(1000, 8, 2), 8)).error == UpdateError::slot_failed);
    }
}

void test_descriptor_mismatch_aborts() {
    struct Case { std::uint32_t declared, inside; std::uint8_t board; UpdateError error; };
    for (const auto& k : {Case{8, 8, 3, UpdateError::wrong_board}, Case{9, 8, 2, UpdateError::descriptor}}) {
        FakeSlot slot;
        UpdateSession session{slot, policy()};
        const auto end = send_image(session, make_image(1000, k.inside, k.board), k.declared);
        EXPECT(!end.ok && end.error == k.error && slot.aborted && !slot.activated);
    }
    FakeSlot slot;
    UpdateSession session{slot, policy()};
    auto broken = make_image(1000, 8, 2);
    broken[kAppDescOffset] ^= 1;
    EXPECT(send_image(session, broken, 8).error == UpdateError::descriptor && slot.aborted);
}

void test_transfer_errors() {
    const auto image = make_image(1000, 8, 2);
    {
        FakeSlot slot;
        UpdateSession session{slot, policy()};
        EXPECT(send(session, begin_line(image, 8)).ok);
        EXPECT(send(session, data_line(image, 0, 100)).ok);
        // A damaged line keeps the session; the host sends it again.
        auto line = data_line(image, 100, 100);
        line[line.size() - 1] = line[line.size() - 1] == '0' ? '1' : '0';
        const auto r = send(session, line);
        EXPECT(!r.ok && r.error == UpdateError::checksum && r.value == 100 &&
               session.state() == SessionState::receiving);
        EXPECT(send(session, data_line(image, 100, 100)).ok && session.received() == 200);
        // A gap or a repeat ends it.
        EXPECT(send(session, data_line(image, 300, 100)).error == UpdateError::out_of_order && slot.aborted);
        EXPECT(session.state() == SessionState::failed);
        EXPECT(send(session, data_line(image, 200, 100)).error == UpdateError::no_session);
    }
    {
        FakeSlot slot;
        UpdateSession session{slot, policy()};
        const auto small = make_image(400, 8, 2);
        EXPECT(send(session, begin_line(small, 8)).ok);
        EXPECT(send(session, data_line(small, 0, 192)).ok && send(session, data_line(small, 192, 192)).ok);
        auto longer = small;
        longer.resize(600, 0x55);
        EXPECT(send(session, data_line(longer, 384, 100)).error == UpdateError::overrun && slot.aborted);
    }
    {
        FakeSlot slot;
        UpdateSession session{slot, policy()};
        EXPECT(send(session, begin_line(image, 8)).ok && send(session, data_line(image, 0, 192)).ok);
        EXPECT(send(session, "LUUP1 END").error == UpdateError::incomplete && slot.aborted && !slot.activated);
    }
    {
        FakeSlot slot;
        slot.fail_write = true;
        UpdateSession session{slot, policy()};
        EXPECT(send(session, begin_line(image, 8)).ok);
        EXPECT(send(session, data_line(image, 0, 100)).error == UpdateError::slot_failed && slot.aborted);
    }
    {
        FakeSlot slot;
        UpdateSession session{slot, policy()};
        EXPECT(send(session, data_line(image, 0, 100)).error == UpdateError::no_session);
        EXPECT(send(session, "LUUP1 END").error == UpdateError::no_session);
        EXPECT(send(session, begin_line(image, 8)).ok);
        EXPECT(send(session, begin_line(image, 8)).error == UpdateError::busy && session.state() == SessionState::receiving);
        EXPECT(send(session, "LUUP1 ABORT").ok && slot.aborted && session.state() == SessionState::idle);
        EXPECT(send_image(session, image, 8).ok);  // a fresh attempt after an abort
    }
}

void test_signature_and_hash_gate_activation() {
    const auto image = make_image(1000, 8, 2);
    {
        // ESP-IDF refuses the image when the slot closes (signature or format).
        FakeSlot slot;
        slot.refuse_finish = true;
        UpdateSession session{slot, policy()};
        const auto end = send_image(session, image, 8);
        EXPECT(!end.ok && end.error == UpdateError::rejected && !slot.activated && !end.reboot);
    }
    {
        // The bytes in the slot are not the ones BEGIN announced.
        FakeSlot slot;
        UpdateSession session{slot, policy()};
        auto other = image;
        other[900] ^= 1;
        EXPECT(send(session, begin_line(other, 8)).ok);
        for (std::size_t offset = 0; offset < image.size(); offset += kMaxChunkBytes) {
            EXPECT(send(session, data_line(image, offset, std::min(kMaxChunkBytes, image.size() - offset))).ok);
        }
        const auto end = send(session, "LUUP1 END");
        EXPECT(!end.ok && end.error == UpdateError::hash_mismatch && !slot.activated);
    }
    {
        FakeSlot slot;
        slot.fail_activate = true;
        UpdateSession session{slot, policy()};
        const auto end = send_image(session, image, 8);
        EXPECT(!end.ok && end.error == UpdateError::slot_failed && !end.reboot);
    }
}

void test_idle_timeout() {
    FakeSlot slot;
    UpdateSession session{slot, policy()};
    const auto image = make_image(1000, 8, 2);
    EXPECT(send(session, begin_line(image, 8), 1000).ok);
    EXPECT(!session.tick(30'999) && session.state() == SessionState::receiving);
    EXPECT(session.tick(31'000) && slot.aborted && session.state() == SessionState::failed);
    EXPECT(!session.tick(90'000));
}

class FakeTrialPort final : public TrialBootPort {
public:
    std::vector<std::string> calls;
    bool valid_ok{true};
    std::uint32_t floor{0};
    bool mark_valid() override { calls.push_back("valid"); return valid_ok; }
    bool raise_floor(std::uint32_t generation) override { calls.push_back("floor"); floor = generation; return true; }
    void rollback_and_restart() override { calls.push_back("rollback"); }
};

void test_trial_boot() {
    {
        FakeTrialPort port;
        TrialBoot trial{port, BootImageState::pending_verify, 8};
        EXPECT(trial.tick(70'000) == TrialOutcome::waiting && port.calls.empty());
        trial.self_check(true);
        EXPECT(trial.tick(70'000) == TrialOutcome::waiting);
        trial.runtime_started();
        EXPECT(trial.tick(59'999) == TrialOutcome::waiting && port.calls.empty());
        EXPECT(trial.tick(60'000) == TrialOutcome::confirmed);
        EXPECT((port.calls == std::vector<std::string>{"valid", "floor"}) && port.floor == 8);
        EXPECT(trial.tick(90'000) == TrialOutcome::confirmed && port.calls.size() == 2);
    }
    {
        FakeTrialPort port;
        TrialBoot trial{port, BootImageState::pending_verify, 8};
        trial.self_check(false);
        trial.runtime_started();
        EXPECT(trial.tick(1'000) == TrialOutcome::rolled_back && (port.calls == std::vector<std::string>{"rollback"}));
        EXPECT(trial.tick(80'000) == TrialOutcome::rolled_back && port.calls.size() == 1 && port.floor == 0);
    }
    {
        // The floor never rises for an image that was not confirmed.
        FakeTrialPort port;
        port.valid_ok = false;
        TrialBoot trial{port, BootImageState::pending_verify, 8};
        trial.self_check(true);
        trial.runtime_started();
        EXPECT(trial.tick(60'000) == TrialOutcome::confirm_failed && port.floor == 0);
    }
    {
        FakeTrialPort port;
        TrialBoot trial{port, BootImageState::confirmed, 8};
        trial.self_check(false);
        EXPECT(trial.tick(100'000) == TrialOutcome::nothing && port.calls.empty());
    }
}

}  // namespace

int main() {
    test_descriptor();
    test_line_parsing();
    test_full_update();
    test_refusals_before_any_write();
    test_descriptor_mismatch_aborts();
    test_transfer_errors();
    test_signature_and_hash_gate_activation();
    test_idle_timeout();
    test_trial_boot();
    if (failures != 0) {
        std::cerr << failures << " USB update assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "PASS: 9 USB update scenario groups\n";
    return EXIT_SUCCESS;
}
