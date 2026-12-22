#include "opentrail/usb_update.hpp"

#include <cstdio>
#include <cstring>

namespace opentrail::update::usb {
namespace {

std::uint32_t le32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

// Splits off the next space-separated field.
bool next_field(std::string_view& rest, std::string_view& field) {
    if (rest.empty()) return false;
    const auto space = rest.find(' ');
    field = rest.substr(0, space);
    rest = space == std::string_view::npos ? std::string_view{} : rest.substr(space + 1);
    return !field.empty();
}

bool parse_u32(std::string_view text, std::uint32_t& out) {
    if (text.empty() || text.size() > 10) return false;
    std::uint64_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        value = value * 10U + static_cast<unsigned>(c - '0');
    }
    if (value > 0xFFFFFFFFULL || (text.size() > 1 && text[0] == '0')) return false;
    out = static_cast<std::uint32_t>(value);
    return true;
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;  // lower-case only: one spelling per value
}

bool parse_hex(std::string_view text, std::uint8_t* out, std::size_t bytes) {
    if (text.size() != bytes * 2) return false;
    for (std::size_t i = 0; i < bytes; ++i) {
        const int high = hex_digit(text[2 * i]);
        const int low = hex_digit(text[2 * i + 1]);
        if (high < 0 || low < 0) return false;
        out[i] = static_cast<std::uint8_t>((high << 4) | low);
    }
    return true;
}

int base64_value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

// Standard alphabet, padded, canonical (unused bits of the last group zero).
bool decode_base64(std::string_view text, std::uint8_t* out, std::size_t capacity, std::size_t& written) {
    written = 0;
    if (text.empty() || text.size() % 4 != 0) return false;
    for (std::size_t i = 0; i < text.size(); i += 4) {
        const bool last = i + 4 == text.size();
        int v[4];
        unsigned pad = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = text[i + static_cast<std::size_t>(k)];
            if (c == '=' && last && k >= 2) {
                v[k] = 0;
                ++pad;
                continue;
            }
            if (pad != 0) return false;  // data after padding
            v[k] = base64_value(c);
            if (v[k] < 0) return false;
        }
        const std::uint32_t group = (static_cast<std::uint32_t>(v[0]) << 18) |
                                    (static_cast<std::uint32_t>(v[1]) << 12) |
                                    (static_cast<std::uint32_t>(v[2]) << 6) | static_cast<std::uint32_t>(v[3]);
        if ((pad == 1 && (group & 0xFFU) != 0) || (pad == 2 && (group & 0xFFFFU) != 0)) return false;
        const std::size_t bytes = 3U - pad;
        if (written + bytes > capacity) return false;
        out[written++] = static_cast<std::uint8_t>(group >> 16);
        if (bytes > 1) out[written++] = static_cast<std::uint8_t>(group >> 8);
        if (bytes > 2) out[written++] = static_cast<std::uint8_t>(group);
    }
    return true;
}

}  // namespace

std::array<std::uint8_t, kGenerationDescBytes> encode_generation(const ImageGeneration& value) {
    std::array<std::uint8_t, kGenerationDescBytes> out{};
    std::memcpy(out.data(), kGenerationMagic.data(), kGenerationMagic.size());
    out[4] = kGenerationFormat;
    out[5] = value.board;
    for (unsigned i = 0; i < 4; ++i) out[8 + i] = static_cast<std::uint8_t>(value.generation >> (8 * i));
    return out;
}

bool parse_image_generation(const std::uint8_t* head, std::size_t size, ImageGeneration& out) {
    out = {};
    if (head == nullptr || size < kImageHeadBytes) return false;
    if (head[0] != 0xE9 || head[1] == 0) return false;  // image header magic, segment count
    if (le32(head + kAppDescOffset) != kAppDescMagic) return false;
    const std::uint8_t* d = head + kGenerationDescOffset;
    if (std::memcmp(d, kGenerationMagic.data(), kGenerationMagic.size()) != 0 || d[4] != kGenerationFormat ||
        d[6] != 0 || d[7] != 0 || d[12] != 0 || d[13] != 0 || d[14] != 0 || d[15] != 0) {
        return false;
    }
    if (d[5] != 2 && d[5] != 3) return false;
    out.board = d[5];
    out.generation = le32(d + 8);
    return out.generation != 0;
}

std::uint32_t crc32(const std::uint8_t* data, std::size_t size) {
    std::uint32_t crc = 0xFFFFFFFFU;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
    }
    return ~crc;
}

ParseResult parse_line(std::string_view line, Command& out) {
    out = {};
    if (line.size() < kPrefix.size() || line.substr(0, kPrefix.size()) != kPrefix) return ParseResult::not_update;
    if (line.size() > kMaxLineBytes) return ParseResult::malformed;
    std::string_view rest = line.substr(kPrefix.size());
    std::string_view verb;
    if (!next_field(rest, verb)) return ParseResult::malformed;
    std::string_view a, b, c;
    if (verb == "BEGIN") {
        if (!next_field(rest, a) || !next_field(rest, b) || !next_field(rest, c) || !rest.empty() ||
            !parse_u32(a, out.size) || !parse_hex(b, out.sha256.data(), out.sha256.size()) ||
            !parse_u32(c, out.generation)) {
            return ParseResult::malformed;
        }
        out.kind = CommandKind::begin;
        return ParseResult::command;
    }
    if (verb == "DATA") {
        std::uint8_t crc_bytes[4]{};
        if (!next_field(rest, a) || !next_field(rest, b) || !next_field(rest, c) || !rest.empty() ||
            !parse_u32(a, out.offset) || !parse_hex(c, crc_bytes, 4) ||
            !decode_base64(b, out.data.data(), out.data.size(), out.data_bytes) || out.data_bytes == 0) {
            out = {};
            return ParseResult::malformed;
        }
        const std::uint32_t declared = (static_cast<std::uint32_t>(crc_bytes[0]) << 24) |
                                       (static_cast<std::uint32_t>(crc_bytes[1]) << 16) |
                                       (static_cast<std::uint32_t>(crc_bytes[2]) << 8) | crc_bytes[3];
        // The CRC is checked by the session (a checksum error, not a malformed line).
        out.size = declared;
        out.kind = CommandKind::data;
        return ParseResult::command;
    }
    if (!rest.empty()) return ParseResult::malformed;
    if (verb == "END") out.kind = CommandKind::end;
    else if (verb == "ABORT") out.kind = CommandKind::abort;
    else if (verb == "STATUS") out.kind = CommandKind::status;
    else return ParseResult::malformed;
    return ParseResult::command;
}

const char* update_error_text(UpdateError error) {
    switch (error) {
    case UpdateError::none: return "none";
    case UpdateError::malformed: return "malformed";
    case UpdateError::busy: return "busy";
    case UpdateError::no_session: return "no-session";
    case UpdateError::too_large: return "size";
    case UpdateError::not_newer: return "not-newer";
    case UpdateError::out_of_order: return "out-of-order";
    case UpdateError::checksum: return "checksum";
    case UpdateError::overrun: return "overrun";
    case UpdateError::wrong_board: return "wrong-board";
    case UpdateError::descriptor: return "descriptor";
    case UpdateError::incomplete: return "incomplete";
    case UpdateError::slot_failed: return "slot";
    case UpdateError::rejected: return "rejected";
    case UpdateError::hash_mismatch: return "hash";
    case UpdateError::timed_out: return "timed-out";
    }
    return "unknown";
}

namespace {
const char* kind_text(CommandKind kind) {
    switch (kind) {
    case CommandKind::begin: return "BEGIN";
    case CommandKind::data: return "DATA";
    case CommandKind::end: return "END";
    case CommandKind::abort: return "ABORT";
    case CommandKind::status: return "STATUS";
    case CommandKind::none: break;
    }
    return "LINE";
}
}  // namespace

std::size_t format_reply(const Reply& reply, char* out, std::size_t size) {
    if (out == nullptr || size == 0) return 0;
    int written = 0;
    if (!reply.ok) {
        written = std::snprintf(out, size, "LUUP1 ERR %s %s", kind_text(reply.kind), update_error_text(reply.error));
    } else if (reply.reboot) {
        written = std::snprintf(out, size, "LUUP1 OK END %lu REBOOT", static_cast<unsigned long>(reply.value));
    } else {
        written = std::snprintf(out, size, "LUUP1 OK %s %lu", kind_text(reply.kind),
                                static_cast<unsigned long>(reply.value));
    }
    if (written < 0) return 0;
    return static_cast<std::size_t>(written) < size ? static_cast<std::size_t>(written) : size - 1;
}

Reply UpdateSession::fail(CommandKind kind, UpdateError error) {
    if (state_ == SessionState::receiving) slot_.abort();
    state_ = state_ == SessionState::activated ? SessionState::activated : SessionState::failed;
    received_ = 0;
    descriptor_checked_ = false;
    return {false, error, kind, 0, false};
}

Reply UpdateSession::handle(const Command& command, std::uint64_t now_ms) {
    last_command_ms_ = now_ms;
    switch (command.kind) {
    case CommandKind::begin: return on_begin(command);
    case CommandKind::data: return on_data(command);
    case CommandKind::end: return on_end();
    case CommandKind::abort:
        if (state_ == SessionState::receiving) slot_.abort();
        if (state_ != SessionState::activated) state_ = SessionState::idle;
        received_ = 0;
        descriptor_checked_ = false;
        return {true, UpdateError::none, CommandKind::abort, 0, false};
    case CommandKind::status:
        return {true, UpdateError::none, CommandKind::status, received_, false};
    case CommandKind::none: break;
    }
    return fail(CommandKind::none, UpdateError::malformed);
}

Reply UpdateSession::on_begin(const Command& command) {
    if (state_ == SessionState::receiving || state_ == SessionState::activated) {
        // A second BEGIN never disturbs the open session or an activated slot.
        return {false, UpdateError::busy, CommandKind::begin, 0, false};
    }
    const std::uint32_t capacity = slot_.capacity();
    if (command.size < kImageHeadBytes || capacity == 0 || command.size > capacity) {
        return fail(CommandKind::begin, UpdateError::too_large);
    }
    const std::uint32_t floor = policy_.running_generation > policy_.floor_generation
                                    ? policy_.running_generation
                                    : policy_.floor_generation;
    if (command.generation <= floor) return fail(CommandKind::begin, UpdateError::not_newer);
    if (!slot_.begin(command.size)) {
        state_ = SessionState::failed;
        return {false, UpdateError::slot_failed, CommandKind::begin, 0, false};
    }
    state_ = SessionState::receiving;
    size_ = command.size;
    generation_ = command.generation;
    sha256_ = command.sha256;
    received_ = 0;
    descriptor_checked_ = false;
    return {true, UpdateError::none, CommandKind::begin, generation_, false};
}

Reply UpdateSession::on_data(const Command& command) {
    if (state_ != SessionState::receiving) return {false, UpdateError::no_session, CommandKind::data, 0, false};
    if (command.offset != received_) return fail(CommandKind::data, UpdateError::out_of_order);
    if (crc32(command.data.data(), command.data_bytes) != command.size) {
        // A damaged line: the session stays open and the host resends it.
        return {false, UpdateError::checksum, CommandKind::data, received_, false};
    }
    if (command.data_bytes > size_ - received_) return fail(CommandKind::data, UpdateError::overrun);
    // Keep the head until the descriptor can be read.
    if (received_ < kImageHeadBytes) {
        const std::size_t room = kImageHeadBytes - received_;
        const std::size_t copy = command.data_bytes < room ? command.data_bytes : room;
        std::memcpy(head_.data() + received_, command.data.data(), copy);
    }
    if (!slot_.write(command.data.data(), command.data_bytes)) return fail(CommandKind::data, UpdateError::slot_failed);
    received_ += static_cast<std::uint32_t>(command.data_bytes);
    if (!descriptor_checked_ && received_ >= kImageHeadBytes) {
        ImageGeneration image{};
        if (!parse_image_generation(head_.data(), head_.size(), image)) {
            return fail(CommandKind::data, UpdateError::descriptor);
        }
        if (image.board != policy_.board) return fail(CommandKind::data, UpdateError::wrong_board);
        if (image.generation != generation_) return fail(CommandKind::data, UpdateError::descriptor);
        descriptor_checked_ = true;
    }
    return {true, UpdateError::none, CommandKind::data, received_, false};
}

Reply UpdateSession::on_end() {
    if (state_ != SessionState::receiving) return {false, UpdateError::no_session, CommandKind::end, 0, false};
    if (received_ != size_ || !descriptor_checked_) return fail(CommandKind::end, UpdateError::incomplete);
    if (!slot_.finish()) {
        // The slot is closed (and refused) inside finish(); nothing to abort.
        state_ = SessionState::failed;
        received_ = 0;
        return {false, UpdateError::rejected, CommandKind::end, 0, false};
    }
    std::array<std::uint8_t, 32> actual{};
    if (!slot_.slot_sha256(size_, actual) || actual != sha256_) {
        state_ = SessionState::failed;
        received_ = 0;
        return {false, UpdateError::hash_mismatch, CommandKind::end, 0, false};
    }
    if (!slot_.activate()) {
        state_ = SessionState::failed;
        received_ = 0;
        return {false, UpdateError::slot_failed, CommandKind::end, 0, false};
    }
    state_ = SessionState::activated;
    return {true, UpdateError::none, CommandKind::end, generation_, true};
}

bool UpdateSession::tick(std::uint64_t now_ms) {
    if (state_ != SessionState::receiving || now_ms < last_command_ms_ ||
        now_ms - last_command_ms_ < policy_.idle_timeout_ms) {
        return false;
    }
    (void)fail(CommandKind::none, UpdateError::timed_out);
    return true;
}

void TrialBoot::self_check(bool passed) {
    if (passed) self_check_passed_ = true;
    else self_check_failed_ = true;
}

void TrialBoot::runtime_started() { runtime_started_ = true; }

TrialOutcome TrialBoot::tick(std::uint64_t uptime_ms) {
    if (state_ != BootImageState::pending_verify || outcome_ == TrialOutcome::confirmed ||
        outcome_ == TrialOutcome::rolled_back || outcome_ == TrialOutcome::confirm_failed) {
        return outcome_;
    }
    if (self_check_failed_) {
        outcome_ = TrialOutcome::rolled_back;
        port_.rollback_and_restart();
        return outcome_;
    }
    if (!self_check_passed_ || !runtime_started_ || uptime_ms < kTrialHealthyMs) {
        outcome_ = TrialOutcome::waiting;
        return outcome_;
    }
    // Confirm first, then raise the floor: a floor raised for an image that
    // was never confirmed would lock out the image the board falls back to.
    if (!port_.mark_valid()) {
        outcome_ = TrialOutcome::confirm_failed;
        return outcome_;
    }
    (void)port_.raise_floor(generation_);
    outcome_ = TrialOutcome::confirmed;
    return outcome_;
}

}  // namespace opentrail::update::usb
