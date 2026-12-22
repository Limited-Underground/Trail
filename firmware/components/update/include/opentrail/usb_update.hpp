#pragma once

// Signed firmware update over USB serial (A11 step 3,
// docs/firmware/PRODUCTION_SECURITY_PLAN.md; owner D-372). Free of ESP-IDF:
// the board adapter supplies the flash, verification and boot ports, and the
// host tests drive the same code with fakes.
//
// What it does:
//  - The Firmware Loader sends one image as text lines on the USB console
//    (`LUUP1 BEGIN`, `LUUP1 DATA`, `LUUP1 END`); the board answers each with
//    one `LUUP1 OK ...` or `LUUP1 ERR ...` line.
//  - The image goes to the other OTA slot, never over the running one.
//  - It is refused unless it is newer than both the running image and the
//    stored floor, built for this board, complete, and its hash matches.
//    Its signature is checked by ESP-IDF when the slot is closed
//    (`esp_ota_end`, CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT: signed by
//    the same key as the running image).
//  - Only then does the board boot it, once, on trial. The trial image
//    confirms itself after it has run healthy; otherwise the bootloader
//    returns to the previous image. The floor rises only on confirmation.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace opentrail::update::usb {

// ---------------------------------------------------------------------------
// Image generation descriptor
// ---------------------------------------------------------------------------

// A fixed 16-byte record every MeshTrail image carries in the
// `.rodata_custom_desc` section, which ESP-IDF places right after the
// 256-byte esp_app_desc_t at the start of the first image segment: image
// header (24 bytes) + segment header (8) + app description (256) = offset 288.
inline constexpr std::size_t kAppDescOffset = 32;
inline constexpr std::uint32_t kAppDescMagic = 0xABCD5432U;
inline constexpr std::size_t kGenerationDescOffset = kAppDescOffset + 256;
inline constexpr std::size_t kGenerationDescBytes = 16;
inline constexpr std::size_t kImageHeadBytes = kGenerationDescOffset + kGenerationDescBytes;
inline constexpr std::array<std::uint8_t, 4> kGenerationMagic{'L', 'U', 'G', 'N'};
inline constexpr std::uint8_t kGenerationFormat = 1;

struct ImageGeneration {
    std::uint32_t generation{0};
    std::uint8_t board{0};  // 2 = Heltec V4.2, 3 = Heltec V4.3
};

// Layout: magic "LUGN", format 1, board, two zero bytes, generation (u32
// little-endian), four zero bytes.
[[nodiscard]] std::array<std::uint8_t, kGenerationDescBytes> encode_generation(const ImageGeneration& value);
// Reads the descriptor from the first kImageHeadBytes of an image. False if
// the image header, the app description or the descriptor is not exact.
[[nodiscard]] bool parse_image_generation(const std::uint8_t* head, std::size_t size, ImageGeneration& out);

// ---------------------------------------------------------------------------
// Line protocol
// ---------------------------------------------------------------------------

inline constexpr std::string_view kPrefix = "LUUP1 ";
inline constexpr std::size_t kMaxChunkBytes = 192;      // 256 base64 characters
inline constexpr std::size_t kMaxLineBytes = 320;

enum class CommandKind : std::uint8_t { none, begin, data, end, abort, status };

struct Command {
    CommandKind kind{CommandKind::none};
    std::uint32_t size{0};            // BEGIN
    std::array<std::uint8_t, 32> sha256{};  // BEGIN
    std::uint32_t generation{0};      // BEGIN
    std::uint32_t offset{0};          // DATA
    std::array<std::uint8_t, kMaxChunkBytes> data{};
    std::size_t data_bytes{0};
};

enum class ParseResult : std::uint8_t {
    not_update,  // not an LUUP1 line: ignore (console noise)
    command,
    malformed,
};

// Parses one line without its line ending. DATA carries base64 (standard
// alphabet, padded) and the CRC-32 (IEEE, hex) of the decoded bytes.
[[nodiscard]] ParseResult parse_line(std::string_view line, Command& out);

[[nodiscard]] std::uint32_t crc32(const std::uint8_t* data, std::size_t size);

// ---------------------------------------------------------------------------
// Session
// ---------------------------------------------------------------------------

// The other OTA slot and the checks ESP-IDF makes when it closes.
class UpdateSlotPort {
public:
    virtual ~UpdateSlotPort() = default;
    // The other slot's size in bytes (0 if there is none).
    [[nodiscard]] virtual std::uint32_t capacity() = 0;
    // Erases and opens the other slot for an image of this size.
    [[nodiscard]] virtual bool begin(std::uint32_t size) = 0;
    // Appends bytes at the next offset.
    [[nodiscard]] virtual bool write(const std::uint8_t* data, std::size_t size) = 0;
    // Closes the slot; ESP-IDF validates the image and its signature here.
    [[nodiscard]] virtual bool finish() = 0;
    // SHA-256 of the first `size` bytes written to the slot.
    [[nodiscard]] virtual bool slot_sha256(std::uint32_t size, std::array<std::uint8_t, 32>& out) = 0;
    // Makes the slot the next boot, on trial (rollback armed).
    [[nodiscard]] virtual bool activate() = 0;
    // Abandons an open slot; the running image stays the boot image.
    virtual void abort() = 0;
};

struct SessionPolicy {
    std::uint32_t running_generation{0};
    std::uint32_t floor_generation{0};  // highest confirmed generation stored on the board
    std::uint8_t board{0};
    std::uint64_t idle_timeout_ms{30'000};
};

enum class UpdateError : std::uint8_t {
    none,
    malformed,          // a line that is not a valid command
    busy,               // BEGIN while a session is open
    no_session,         // DATA or END without BEGIN
    too_large,          // larger than the other slot, or too small to be an image
    not_newer,          // generation not above the running image and the floor
    out_of_order,       // DATA offset not the next byte
    checksum,           // DATA CRC mismatch
    overrun,            // more bytes than BEGIN announced
    wrong_board,        // descriptor names another board
    descriptor,         // no valid descriptor, or its generation differs from BEGIN
    incomplete,         // END before all bytes arrived
    slot_failed,        // the slot could not be opened, written or activated
    rejected,           // ESP-IDF refused the image (format or signature)
    hash_mismatch,      // slot SHA-256 differs from BEGIN
    timed_out,          // no command for idle_timeout_ms
};

[[nodiscard]] const char* update_error_text(UpdateError error);

enum class SessionState : std::uint8_t { idle, receiving, activated, failed };

struct Reply {
    bool ok{false};
    UpdateError error{UpdateError::none};
    CommandKind kind{CommandKind::none};
    std::uint32_t value{0};  // bytes received (DATA), generation (BEGIN, END)
    bool reboot{false};      // END accepted: the caller restarts into the trial image
};

// Formats a reply line (no line ending) into `out`; returns its length.
std::size_t format_reply(const Reply& reply, char* out, std::size_t size);

class UpdateSession {
public:
    UpdateSession(UpdateSlotPort& slot, SessionPolicy policy) : slot_(slot), policy_(policy) {}
    UpdateSession(const UpdateSession&) = delete;
    UpdateSession& operator=(const UpdateSession&) = delete;

    Reply handle(const Command& command, std::uint64_t now_ms);
    // Ends an open session after idle_timeout_ms without a command.
    [[nodiscard]] bool tick(std::uint64_t now_ms);

    [[nodiscard]] SessionState state() const { return state_; }
    [[nodiscard]] std::uint32_t received() const { return received_; }

private:
    Reply fail(CommandKind kind, UpdateError error);
    Reply on_begin(const Command& command);
    Reply on_data(const Command& command);
    Reply on_end();

    UpdateSlotPort& slot_;
    SessionPolicy policy_;
    SessionState state_{SessionState::idle};
    std::uint32_t size_{0};
    std::uint32_t generation_{0};
    std::array<std::uint8_t, 32> sha256_{};
    std::uint32_t received_{0};
    std::array<std::uint8_t, kImageHeadBytes> head_{};
    bool descriptor_checked_{false};
    std::uint64_t last_command_ms_{0};
};

// ---------------------------------------------------------------------------
// Trial boot
// ---------------------------------------------------------------------------

enum class BootImageState : std::uint8_t {
    confirmed,       // a normal boot: nothing to decide
    pending_verify,  // first boot of an updated image: confirm or roll back
};

class TrialBootPort {
public:
    virtual ~TrialBootPort() = default;
    virtual bool mark_valid() = 0;          // cancels the rollback
    virtual bool raise_floor(std::uint32_t generation) = 0;
    virtual void rollback_and_restart() = 0;
};

// The trial image confirms itself once it has passed the boot self-check,
// started its Bluetooth and radio runtime, and run for kTrialHealthyMs.
// A failed self-check rolls back at once.
inline constexpr std::uint64_t kTrialHealthyMs = 60'000;

enum class TrialOutcome : std::uint8_t { nothing, waiting, confirmed, rolled_back, confirm_failed };

class TrialBoot {
public:
    TrialBoot(TrialBootPort& port, BootImageState state, std::uint32_t generation)
        : port_(port), state_(state), generation_(generation) {}

    void self_check(bool passed);
    void runtime_started();
    TrialOutcome tick(std::uint64_t uptime_ms);
    [[nodiscard]] TrialOutcome outcome() const { return outcome_; }

private:
    TrialBootPort& port_;
    BootImageState state_;
    std::uint32_t generation_;
    bool self_check_passed_{false};
    bool self_check_failed_{false};
    bool runtime_started_{false};
    TrialOutcome outcome_{TrialOutcome::nothing};
};

}  // namespace opentrail::update::usb
