// The MeshTrail Repeater's screens, paging, screen saver and GPS clock.
// With a folder as argument it also writes every screen there as a PBM picture,
// drawn by the same code as on the board.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "../../firmware/targets/heltec_v4_bench/main/repeater_screens.hpp"

using namespace opentrail;
using namespace opentrail::target::heltec_v4_bench;
using time::GpsClock;
using ui::ScreenView;

#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {
unsigned groups = 0;

std::int64_t at(int y, int mo, int d, int h, int mi, int s = 0) {
    return time::days_since_1970(y, mo, d) * 86400 + h * 3600 + mi * 60 + s;
}

std::string sentence(std::string body) {
    unsigned sum = 0;
    for (const char c : body) sum ^= static_cast<unsigned char>(c);
    char end[8];
    std::snprintf(end, sizeof(end), "*%02X\r\n", sum);
    return "$" + body + end;
}
std::string rmc(const char* time, const char* date, char status = 'A', char mode = 'A') {
    return sentence(std::string("GNRMC,") + time + "," + status + ",0000.0000,N,00000.0000,E,0.0,0.0," + date + ",,," + mode);
}
std::optional<std::int64_t> read(const std::string& text) {
    time::RmcTimeReader reader;
    std::optional<std::int64_t> got;
    for (const char c : text) if (const auto t = reader.take(c)) got = t;
    return got;
}

struct Press {
    ui::ScreenPager& pager;
    std::uint64_t& now;
    unsigned operator()() {
        unsigned turns = 0;
        for (const bool down : {true, false})
            for (int i = 0; i < 5; ++i, now += 10) turns += pager.button(down, now);
        return turns;
    }
};

void pages_logo_off_and_back() {
    std::uint64_t now = 0;
    ui::ScreenPager pager{4, 3000};
    Press press{pager, now};
    CHECK(pager.view(0) == ScreenView::logo && pager.view(2999) == ScreenView::logo);
    CHECK(pager.view(3000) == ScreenView::page && pager.page() == 0);
    CHECK(pager.view(32999) == ScreenView::page && pager.view(33000) == ScreenView::logo);
    CHECK(pager.view(182999) == ScreenView::logo && pager.view(183000) == ScreenView::off);
    // From off: page 0. Then round all pages.
    for (; now < 200000; now += 10) CHECK(!pager.button(false, now));
    CHECK(pager.view(now) == ScreenView::off && press() == 1 && pager.view(now) == ScreenView::page && pager.page() == 0);
    for (const std::size_t next : {1U, 2U, 3U, 0U, 1U}) CHECK(press() == 1 && pager.page() == next);
    // Every press starts the 30 s and the 3 minutes again; from the logo it is page 0.
    now += 29000;
    CHECK(pager.view(now) == ScreenView::page && press() == 1 && pager.page() == 2);
    now += 31000;
    CHECK(pager.view(now) == ScreenView::logo && press() == 1 && pager.view(now) == ScreenView::page && pager.page() == 0);
    ++groups;
}

void a_press_counts_once() {
    ui::ScreenPager pager{4, 0};
    std::uint64_t now = 0;
    // Held since the start: nothing until it is let go.
    for (; now < 2000; now += 10) CHECK(!pager.button(true, now));
    for (; now < 2100; now += 10) CHECK(!pager.button(false, now));
    // Contact bounce shorter than 30 ms is no press; a long hold is one.
    for (int i = 0; i < 20; ++i, now += 10) CHECK(!pager.button(i % 2 == 0, now));
    for (; now < 2400; now += 10) CHECK(!pager.button(false, now));
    unsigned turns = 0;
    for (const auto end = now + 5000; now < end; now += 10) turns += pager.button(true, now);
    CHECK(turns == 1 && pager.page() == 1);
    ++groups;
}

void an_alert_lights_and_stays() {
    ui::ScreenPager pager{4, 0};
    std::uint64_t now = 500000;
    Press press{pager, now};
    for (int i = 0; i < 5; ++i, now += 10) (void)pager.button(false, now);
    CHECK(pager.view(now) == ScreenView::off);
    pager.alert(true, now);
    CHECK(pager.view(now) == ScreenView::alert && pager.view(now + 86400000) == ScreenView::alert);
    (void)press();
    CHECK(pager.view(now) == ScreenView::alert && pager.page() == 0);
    now += 400000;
    pager.alert(false, now);
    CHECK(pager.view(now) == ScreenView::page && pager.page() == 0 && pager.view(now + 30000) == ScreenView::logo);
    ++groups;
}

struct Panel {
    ui::ScreenPixels glass{};
    bool lit{true}, works{true};
    unsigned strips{0}, switches{0};
    bool draw_strip(std::size_t row, const std::uint8_t* columns) {
        ++strips;
        for (std::size_t i = 0; i < 128; ++i) glass[row * 128 + i] = columns[i];
        return works;
    }
    bool light(bool on) {
        ++switches;
        lit = on;
        return works;
    }
};

void the_display_is_fed_in_eighths() {
    Panel panel;
    ui::ScreenPump<Panel> pump{panel};
    const auto logo = repeater_logo("REPEATER 1.0.0");
    pump.show(logo);
    for (unsigned i = 1; i <= 8; ++i) {
        CHECK(pump.step());
        CHECK(panel.strips == i && panel.switches == 0);  // never more than one at a time
    }
    CHECK(!pump.step() && panel.glass == logo && panel.strips == 8);
    // Only rows that changed are sent again.
    RepeaterFacts facts{};
    pump.show(repeater_pixels(repeater_page(2, facts)));
    while (pump.step()) {}
    const auto before = panel.strips;
    facts.heard = 7;
    const auto traffic = repeater_pixels(repeater_page(2, facts));
    pump.show(traffic);
    while (pump.step()) {}
    CHECK(panel.strips == before + 1 && panel.glass == traffic);
    // Off once; dark until the whole new picture is there.
    pump.off();
    CHECK(!pump.step() && !panel.lit && !pump.step() && panel.switches == 1);
    pump.show(logo);
    while (pump.step()) CHECK(!panel.lit);
    CHECK(panel.lit && panel.glass == logo);
    // A display that fails is left alone.
    panel.works = false;
    pump.show(traffic);
    CHECK(!pump.step() && pump.failed());
    const auto tries = panel.strips;
    CHECK(!pump.step() && panel.strips == tries);
    ++groups;
}

void dates_and_us_summer_time() {
    CHECK(at(1970, 1, 1, 0, 0) == 0 && at(2000, 3, 1, 0, 0) == 951868800 && at(2026, 12, 31, 0, 0) == 1798675200);
    CHECK(at(2100, 3, 1, 0, 0) == 4107542400LL);
    constexpr time::TimeZone eastern{-300, true}, pacific{-480, true}, utc{};
    const auto shows = [](std::int64_t t, time::TimeZone zone, std::string_view text) {
        return std::string_view(time::clock_text(t, zone).data()) == text;
    };
    // 2027: summer time from 14 March 2:00 to 7 November 2:00.
    CHECK(shows(at(2027, 3, 14, 6, 59), eastern, "1:59 AM") && shows(at(2027, 3, 14, 7, 0), eastern, "3:00 AM"));
    CHECK(shows(at(2027, 11, 7, 5, 59), eastern, "1:59 AM") && shows(at(2027, 11, 7, 6, 0), eastern, "1:00 AM"));
    CHECK(shows(at(2027, 3, 14, 9, 59), pacific, "1:59 AM") && shows(at(2027, 3, 14, 10, 0), pacific, "3:00 AM"));
    // Years whose 1 March or 1 November is itself a Sunday: 2026 (8 March, 1 November).
    CHECK(shows(at(2026, 3, 8, 6, 59), eastern, "1:59 AM") && shows(at(2026, 3, 8, 7, 0), eastern, "3:00 AM"));
    CHECK(shows(at(2026, 11, 1, 5, 59), eastern, "1:59 AM") && shows(at(2026, 11, 1, 6, 0), eastern, "1:00 AM"));
    // Noon, midnight, and New Year's Eve that is already the next year in UTC.
    CHECK(shows(at(2027, 1, 1, 17, 0), eastern, "12:00 PM") && shows(at(2027, 1, 1, 5, 0), eastern, "12:00 AM"));
    CHECK(shows(at(2027, 1, 1, 4, 59), eastern, "11:59 PM") && shows(at(2027, 7, 4, 15, 5), utc, "15:05 UTC"));
    ++groups;
}

void only_a_valid_time_is_read() {
    CHECK(read(rmc("235959.000", "311226")) == at(2026, 12, 31, 23, 59, 59));
    CHECK(read(rmc("235959", "290228")) == at(2028, 2, 29, 23, 59, 59));
    CHECK(read(sentence("GPRMC,010203.00,A,,,,,,,010127,,")) == at(2027, 1, 1, 1, 2, 3));  // older, without a mode
    // Not valid yet, estimated or simulated, wrong sums, other sentences, nonsense.
    CHECK(!read(rmc("235959.000", "311226", 'V', 'N')) && !read(rmc("235959.000", "311226", 'A', 'E')));
    CHECK(!read(rmc("235959.000", "311226", 'A', 'S')));
    auto changed = rmc("235959.000", "311226");
    changed[8] ^= 1;
    CHECK(!read(changed) && !read(sentence("GNGGA,235959.000,,,,,0,00,,,M,,M,,")) && !read(sentence("GNRMC,,V,,,,,,,,,,N")));
    CHECK(!read(rmc("245959", "311226")) && !read(rmc("236059", "311226")) && !read(rmc("2359", "311226")));
    CHECK(!read(rmc("235959", "321226")) && !read(rmc("235959", "311326")));
    CHECK(!read(rmc("235959", "060125")) && !read(rmc("235959", "010100")) && !read(rmc("235959", "")) && !read(rmc("23595x", "311226")));
    CHECK(!read("$" + std::string(500, 'A') + "*00\r\n") && !read("GNRMC,235959,A*00\r\n") && !read("$*00\r\n"));
    // Every shortened sentence, with a right sum, is refused or read; never past its end.
    const std::string whole = "GNRMC,235959.000,A,0000.0000,N,00000.0000,E,0.0,0.0,311226,,,A";
    for (std::size_t n = 0; n <= whole.size(); ++n) (void)read(sentence(whole.substr(0, n)));
    ++groups;
}

void feed(GpsClock& clock, const std::string& text, std::uint64_t now) {
    for (const char c : text) clock.byte(c, now);
}

void the_receiver_runs_until_the_time_is_known() {
    GpsClock clock;
    std::uint64_t now = 1000;
    CHECK(clock.wants_receiver(now) && !clock.utc(now));
    // Indoors for hours: sentences without a time. It goes on, and shows none.
    for (; now < 4 * 3600000ULL; now += 1000) {
        feed(clock, rmc("", "", 'V', 'N'), now);
        CHECK(clock.wants_receiver(now) && !clock.utc(now));
    }
    // One valid sentence is not enough, nor two that disagree.
    feed(clock, rmc("120000", "311226"), now);
    CHECK(clock.wants_receiver(now) && !clock.utc(now));
    now += 1000;
    feed(clock, rmc("130001", "311226"), now);
    CHECK(clock.wants_receiver(now) && !clock.utc(now));
    now += 1000;
    feed(clock, rmc("130002", "311226"), now);
    CHECK(!clock.wants_receiver(now) && clock.utc(now) == at(2026, 12, 31, 13, 0, 2));
    CHECK(clock.receiver() == GpsClock::Receiver::off && clock.utc(now + 3600999) == at(2026, 12, 31, 14, 0, 2));
    // A day later it runs again. Without reception: 15 minutes, then an hour's rest; the time stays.
    const auto set = now;
    CHECK(!clock.wants_receiver(set + GpsClock::kEveryMs - 1) && clock.wants_receiver(set + GpsClock::kEveryMs));
    now = set + GpsClock::kEveryMs;
    feed(clock, rmc("", "", 'V', 'N'), now);
    CHECK(clock.wants_receiver(now + GpsClock::kRefreshMs - 1) && !clock.wants_receiver(now + GpsClock::kRefreshMs));
    CHECK(clock.utc(now) == at(2027, 1, 1, 13, 0, 2));
    now += GpsClock::kRefreshMs + GpsClock::kRetryMs;
    CHECK(clock.wants_receiver(now));
    // A new reading corrects it.
    feed(clock, rmc("142000", "010127"), now);
    feed(clock, rmc("142001", "010127"), now + 1000);
    CHECK(clock.utc(now + 1000) == at(2027, 1, 1, 14, 20, 1) && !clock.wants_receiver(now + 1000));
    // A week without one: no clock again.
    CHECK(clock.utc(now + 1000 + GpsClock::kGoodForMs - 1) && !clock.utc(now + 1000 + GpsClock::kGoodForMs));
    ++groups;
}

void no_receiver_no_clock() {
    GpsClock clock;
    CHECK(clock.wants_receiver(0) && clock.wants_receiver(GpsClock::kSilentMs - 1));
    feed(clock, "noise $ noise\r\n", 5000);
    CHECK(!clock.wants_receiver(GpsClock::kSilentMs) && clock.receiver() == GpsClock::Receiver::not_found);
    CHECK(!clock.utc(GpsClock::kSilentMs) && !clock.wants_receiver(GpsClock::kEveryMs));
    CHECK(clock.wants_receiver(GpsClock::kSilentMs + GpsClock::kEveryMs));
    ++groups;
}

RepeaterFacts example() {
    RepeaterFacts f{};
    f.version = "1.0.0-dev-1a2b3c4d";
    f.id = 0x5E0C41A7;
    f.devices = 2;
    f.region = "US915";
    f.frequency_hz = 925100000;
    f.battery = heltec_v4::battery_reading_from_millivolts(4019);
    f.uptime_s = 2 * 3600 + 5 * 60 + 59;
    f.utc = at(2026, 12, 31, 20, 5);
    f.zone = {-300, true};
    f.gps = GpsClock::Receiver::off;
    f.messages = 12;
    f.heard = 1204;
    f.passed_on = 27;
    f.refused = 3;
    f.other = 1174;
    f.waits = 9;
    f.signal = true;
    f.signal_age_s = 12;
    f.rssi_dbm = -63;
    f.snr_quarter_db = 38;
    f.free_memory = 251 * 1024;
    return f;
}

bool row(const RepeaterRows& rows, std::size_t i, std::string_view text) { return std::string_view(rows[i].data()) == text; }

void what_the_pages_say() {
    auto f = example();
    auto p = repeater_page(0, f);
    CHECK(row(p, 2, "TIME 3:05 PM") && row(p, 3, "BAT 4.01V 80%") && row(p, 4, "UP 2H 05M"));
    CHECK(row(p, 6, "MESSAGES PASSED ON") && row(p, 7, "12 SINCE START"));
    f.utc.reset();
    f.battery = heltec_v4::battery_reading_from_millivolts(0);
    f.uptime_s = 3 * 86400 + 60;
    p = repeater_page(0, f);
    CHECK(row(p, 2, "") && row(p, 3, "BAT ?") && row(p, 4, "UP 3D 00H 01M"));  // no time, no clock
    p = repeater_page(1, f);
    CHECK(row(p, 2, "REGION US915") && row(p, 3, "FREQ 925.1 MHZ") && row(p, 5, "HEARD 12S AGO"));
    CHECK(row(p, 6, "SIGNAL -63 DBM") && row(p, 7, "SNR 9.5 DB"));
    f.snr_quarter_db = -2;
    f.signal_age_s = 3700;
    p = repeater_page(1, f);
    CHECK(row(p, 7, "SNR -0.5 DB") && row(p, 5, "HEARD 1H 01M AGO"));
    f.signal = false;
    p = repeater_page(1, f);
    CHECK(row(p, 5, "NOTHING HEARD YET") && row(p, 6, "") && row(p, 7, ""));
    f.heard = 12'345'678;
    p = repeater_page(2, f);
    CHECK(row(p, 3, "HEARD           12.3M") && row(p, 4, "PASSED ON          27") && row(p, 6, "OTHER TRAFFIC    1174"));
    p = repeater_page(3, f);
    CHECK(row(p, 2, "1.0.0-dev-1a2b3c4d") && row(p, 3, "NUMBER 5E0C41A7") && row(p, 4, "SERVES 2 DEVICES"));
    CHECK(row(p, 5, "FREE MEMORY 251 KB") && row(p, 7, "GPS IDLE"));
    // The widest values still fit, and every character has a picture.
    f = example();
    f.uptime_s = f.signal_age_s = ~0ULL;
    f.messages = 999999999;
    f.heard = f.passed_on = f.refused = f.other = f.waits = ~0U;
    f.free_memory = 16U << 20;
    f.rssi_dbm = -32768;
    f.snr_quarter_db = -32768;
    std::vector<RepeaterRows> all{repeater_alert("SELF-CHECK FAILED", "THE RADIO IS OFF", f.version),
                                  repeater_alert("A KEY IS NOT USABLE", "THE RADIO IS OFF", f.version),
                                  repeater_alert("RADIO ERROR", "RESTART IN 10 S", f.version)};
    for (std::size_t i = 0; i < kRepeaterPages; ++i) all.push_back(repeater_page(i, f)), all.push_back(repeater_page(i, example()));
    for (const auto& rows : all)
        for (const auto& r : rows) {
            const std::string_view text(r.data());
            CHECK(text.size() <= ui::oled_presentation::kCharacters);
            for (const char c : text)
                CHECK((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                      std::string_view(" ?:-~%./_").find(c) != std::string_view::npos);
        }
    ++groups;
}

void picture(const std::string& folder, const char* name, const ui::ScreenPixels& pixels) {
    std::FILE* file = std::fopen((folder + "/" + name + ".pbm").c_str(), "wb");
    CHECK(file != nullptr);
    std::fprintf(file, "P1\n128 64\n");
    for (std::size_t y = 0; y < 64; ++y) {
        for (std::size_t x = 0; x < 128; ++x) std::fputc(pixels[y / 8 * 128 + x] >> (y % 8) & 1 ? '1' : '0', file);
        std::fputc('\n', file);
    }
    CHECK(std::fclose(file) == 0);
}

void pictures(const std::string& folder) {
    const auto f = example();
    auto early = f;
    early.utc.reset();
    early.gps = GpsClock::Receiver::searching;
    early.signal = false;
    early.uptime_s = 65;
    early.messages = early.heard = early.passed_on = early.refused = early.other = early.waits = 0;
    const auto page = [](std::size_t i, const RepeaterFacts& facts) { return repeater_pixels(repeater_page(i, facts)); };
    picture(folder, "0-logo", repeater_logo(std::string("REPEATER ") + f.version));
    picture(folder, "1-repeater", page(0, f));
    picture(folder, "2-radio", page(1, f));
    picture(folder, "3-traffic", page(2, f));
    picture(folder, "4-device", page(3, f));
    picture(folder, "5-repeater-no-time-yet", page(0, early));
    picture(folder, "6-radio-nothing-heard", page(1, early));
    picture(folder, "7-device-gps-searching", page(3, early));
    picture(folder, "8-stopped", repeater_pixels(repeater_alert("WRONG BOARD", "THE RADIO IS OFF", f.version)));
    picture(folder, "9-radio-error", repeater_pixels(repeater_alert("RADIO ERROR", "RESTART IN 10 S", f.version)));
}
}  // namespace

int main(int count, char** arguments) {
    pages_logo_off_and_back();
    a_press_counts_once();
    an_alert_lights_and_stays();
    the_display_is_fed_in_eighths();
    dates_and_us_summer_time();
    only_a_valid_time_is_read();
    the_receiver_runs_until_the_time_is_known();
    no_receiver_no_clock();
    what_the_pages_say();
    if (count > 1) pictures(arguments[1]);
    std::printf("PASS %u repeater screen groups\n", groups);
}
