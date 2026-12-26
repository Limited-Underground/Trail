#pragma once
// ThinkNode G3 only (OT-0693): one exact line on the USB serial console restarts
// the board into the ROM's download mode. The CH340's DTR and RTS lines do not
// reset this board, and BOOT and RESET are under its cover.
// Serial only: nothing on the gateway link, the radio or Bluetooth reaches it.
// This part is free of ESP-IDF, for the host tests.
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace opentrail::target::heltec_v4_bench {

// Never printed by the firmware, so an echo of its own log cannot trigger it.
inline constexpr std::string_view kSerialDownloadCommand = "MESHTRAIL-G3 RESTART INTO DOWNLOAD MODE";

// After a crash or a watchdog reset the start waits this long before it goes
// on, so an image that crashes at every start can still be replaced.
inline constexpr std::uint32_t kSerialDownloadTroubleWaitMs = 3000;

// Finds the command in the received bytes: the whole line, nothing before or
// after it, ended by CR or LF. Keeps no text, only how far the line matches.
class SerialDownloadCommand {
public:
    // True once, on the line end that completes the exact command.
    [[nodiscard]] constexpr bool push(std::uint8_t byte) {
        if (byte == '\r' || byte == '\n') {
            const bool complete = !wrong_ && matched_ == kSerialDownloadCommand.size();
            matched_ = 0;
            wrong_ = false;
            return complete;
        }
        if (wrong_) return false;
        if (matched_ < kSerialDownloadCommand.size() &&
            byte == static_cast<std::uint8_t>(kSerialDownloadCommand[matched_])) {
            ++matched_;
        } else {
            wrong_ = true;
        }
        return false;
    }

private:
    std::size_t matched_{0};
    bool wrong_{false};
};

// Called first in app_main, before the self-checks, Bluetooth, the radio and
// Wi-Fi. A failure is logged and the start goes on without the command.
void start_serial_download_mode();

}  // namespace opentrail::target::heltec_v4_bench
