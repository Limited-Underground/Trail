#include <cassert>
#include <cstdint>

#include <string_view>

#include "../../firmware/targets/heltec_v4_bench/main/heltec_v4_battery.hpp"
#include "../../firmware/targets/heltec_v4_bench/main/repeater_page.hpp"

using opentrail::heltec_v4::battery_reading_from_millivolts;

namespace {
// The MeshTrail Repeater's screen rows.
void repeater_rows() {
  using opentrail::target::heltec_v4_bench::repeater_page;
  const auto page = repeater_page("1.0.0-dev-c28870e2", battery_reading_from_millivolts(4019), 2 * 3600 + 5 * 60 + 59);
  assert(std::string_view(page.firmware.data()) == "1.0.0-dev-c28870e2");
  assert(std::string_view(page.battery.data()) == "BAT 4.01V 80%");
  assert(std::string_view(page.uptime.data()) == "UP 2H 05M");
  const auto days = repeater_page("1.0.0", battery_reading_from_millivolts(3305), 3 * 86400 + 60);
  assert(std::string_view(days.battery.data()) == "BAT 3.30V 1%");
  assert(std::string_view(days.uptime.data()) == "UP 3D 00H 01M");
  // No reading is never shown as an empty battery; the longest rows fit.
  const auto none = repeater_page("1.0.0", battery_reading_from_millivolts(0), ~0ULL);
  assert(std::string_view(none.battery.data()) == "BAT ?");
  assert(std::string_view(none.uptime.data()).size() <= 21);
}
}  // namespace

int main() {
  repeater_rows();
  const auto absent = battery_reading_from_millivolts(0);
  assert(!absent.valid);
  assert(absent.millivolts == 0);
  assert(absent.percent == 0);

  const auto below_electrical_range = battery_reading_from_millivolts(2799);
  assert(!below_electrical_range.valid);
  const auto above_electrical_range = battery_reading_from_millivolts(4401);
  assert(!above_electrical_range.valid);

  const auto low = battery_reading_from_millivolts(2800);
  assert(low.valid);
  assert(low.millivolts == 2800);
  assert(low.percent == 0);

  const auto empty = battery_reading_from_millivolts(3300);
  assert(empty.valid);
  assert(empty.percent == 0);

  const auto midpoint = battery_reading_from_millivolts(3750);
  assert(midpoint.valid);
  assert(midpoint.millivolts == 3750);
  assert(midpoint.percent == 50);

  const auto rounded = battery_reading_from_millivolts(3755);
  assert(rounded.valid);
  assert(rounded.percent == 51);

  const auto full = battery_reading_from_millivolts(4200);
  assert(full.valid);
  assert(full.percent == 100);

  const auto high = battery_reading_from_millivolts(4400);
  assert(high.valid);
  assert(high.millivolts == 4400);
  assert(high.percent == 100);

  return 0;
}
