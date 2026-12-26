// The ThinkNode G3's serial command into download mode (OT-0693): only the
// exact line counts.
#include "serial_download_mode.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

using opentrail::target::heltec_v4_bench::kSerialDownloadCommand;
using opentrail::target::heltec_v4_bench::SerialDownloadCommand;

namespace {

void check(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::exit(1);
}

int feed(SerialDownloadCommand& command, const std::string& bytes) {
    int hits = 0;
    for (const char c : bytes) hits += command.push(static_cast<std::uint8_t>(c)) ? 1 : 0;
    return hits;
}

int fresh(const std::string& bytes) {
    SerialDownloadCommand command;
    return feed(command, bytes);
}

}  // namespace

int main() {
    const std::string line{kSerialDownloadCommand};

    check(fresh(line + "\n") == 1, "LF ends the line");
    check(fresh(line + "\r") == 1, "CR ends the line");
    check(fresh(line + "\r\n") == 1, "CR LF is one line end, one hit");
    check(fresh(line) == 0, "nothing before the line end");
    check(fresh("\n\r\n\n") == 0, "empty lines");

    for (std::size_t cut = 0; cut < line.size(); ++cut) {
        check(fresh(line.substr(0, cut) + "\n") == 0, "a shorter line");
        check(fresh(line.substr(cut + 1) + "\n") == 0, "a line without its start");
        std::string changed = line;
        changed[cut] = static_cast<char>(changed[cut] ^ 0x20);
        check(fresh(changed + "\n") == 0, "one changed character, case included");
        if (cut > 0) check(fresh(line.substr(0, cut) + "\n" + line.substr(cut) + "\n") == 0, "split over two lines");
    }
    check(fresh(line + " \n") == 0 && fresh(" " + line + "\n") == 0, "spaces around it");
    check(fresh(line + line + "\n") == 0, "twice on one line");
    check(fresh("I (512) ot_bench: " + line + "\n") == 0, "quoted inside another line");
    check(fresh(line + std::string(1, '\0') + "\n") == 0, "a zero byte after it");

    // Noise or half a line first (the board started mid-send), then the line.
    check(fresh(std::string("\xff\x00\x80junk\n", 8) + line + "\n") == 1, "after noise and a line end");
    check(fresh(std::string(100000, 'M') + "\n" + line + "\n") == 1, "after a very long line");
    check(fresh(line.substr(7) + "\n" + line + "\n" + line + "\n") == 2, "sent again and again");

    std::puts("serial download command tests passed");
    return 0;
}
