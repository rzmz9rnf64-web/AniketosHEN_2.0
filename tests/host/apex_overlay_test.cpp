/* Project ApexHEN - host-side unit tests for the monitor bar value helpers
 * (Milestone 6: refresh rate, session time, unavailable markers).
 * Build: g++ -std=c++17 -Wall -Wextra -Werror -I source/lib/apex/overlay/include \
 *        tests/host/apex_overlay_test.cpp \
 *        source/lib/apex/overlay/source/overlay_format.cpp -o apex_overlay_test */
#include "apex/overlay/overlay_format.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>

using namespace apex::overlay;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                            \
  do {                                                                         \
    ++g_checks;                                                                \
    if (!(cond)) {                                                             \
      ++g_failures;                                                            \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
    }                                                                          \
  } while (0)

static void test_value_in_range() {
  CHECK(value_in_range(60.0, 15.0, 480.0));
  CHECK(value_in_range(15.0, 15.0, 480.0));
  CHECK(!value_in_range(14.9, 15.0, 480.0));
  CHECK(!value_in_range(480.1, 15.0, 480.0));
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  CHECK(!value_in_range(nan, 0.0, 100.0));
  CHECK(!value_in_range(inf, 0.0, 100.0));
}

static void test_unavailable_markers() {
  CHECK(std::string(kUnavailable) == "--");
  CHECK(format_fps(0.0f, false) == "--");
  CHECK(format_fps(60.0f, false) == "--");
  CHECK(format_fps(0.0f, true) == "--");
  CHECK(format_temperature(0, false) == "--C");
  CHECK(format_percent(0.0, false) == "--%");
  CHECK(format_memory_mb(0, false) == "---- MB");
  CHECK(format_fan_duty(0.0, false) == "--%");
  CHECK(format_ip("", false) == "---.---.---.---");
  CHECK(format_ip("192.168.1.90", false) == "---.---.---.---");
  CHECK(format_ip("", true) == "---.---.---.---");
  CHECK(format_refresh_hz(0.0, false) == "--Hz");
  CHECK(format_refresh_hz(0.0, true) == "--Hz");
}

static void test_value_formats() {
  CHECK(format_fps(59.94f, true) == "59.9");
  CHECK(format_fps(30.0f, true) == "30.0");
  CHECK(format_fps(120.0f, true) == "120");
  CHECK(format_fps(59.4f, true) == "59.4");
  CHECK(format_temperature(52, true) == "52C");
  CHECK(format_temperature(-20, true) == "-20C");
  CHECK(format_temperature(500, true) == "--C");
  CHECK(format_percent(13.4, true) == "13%");
  CHECK(format_percent(33.6, true) == "34%");
  CHECK(format_percent(100.0, true) == "100%");
  CHECK(format_percent(-1.0, true) == "--%");
  CHECK(format_percent(1000.0, true) == "1000%");
  CHECK(format_percent(1001.0, true) == "--%");
  CHECK(format_memory_mb(5120, true) == "5120 MB");
  CHECK(format_memory_mb(0, true) == "0 MB");
  CHECK(format_memory_mb(-1, true) == "---- MB");
  CHECK(format_fan_duty(23.4, true) == "23%");
  CHECK(format_fan_duty(100.0, true) == "100%");
  CHECK(format_fan_duty(100.5, true) == "--%");
  CHECK(format_ip("192.168.1.90", true) == "192.168.1.90");
}

static void test_refresh_measurement() {
  CHECK(refresh_hz_from_frames(90, 1.5) == 60.0);
  CHECK(refresh_hz_from_frames(0, 1.5) == 0.0);
  CHECK(refresh_hz_from_frames(90, 0.0) == 0.0);
  CHECK(refresh_hz_from_frames(90, -1.0) == 0.0);
  CHECK(refresh_hz_from_frames(600, 1.0) == 0.0);

  CHECK(snap_refresh_hz(59.94) == 60);
  CHECK(snap_refresh_hz(59.5) == 60);
  CHECK(snap_refresh_hz(60.0) == 60);
  CHECK(snap_refresh_hz(119.88) == 120);
  CHECK(snap_refresh_hz(120.1) == 120);
  CHECK(snap_refresh_hz(23.976) == 24);
  CHECK(snap_refresh_hz(29.97) == 30);
  CHECK(snap_refresh_hz(49.96) == 50);
  CHECK(snap_refresh_hz(143.9) == 144);
  CHECK(snap_refresh_hz(90.0) == 90);
  CHECK(snap_refresh_hz(240.0) == 240);
  CHECK(snap_refresh_hz(10.0) == 0);
  CHECK(snap_refresh_hz(500.0) == 0);
  CHECK(snap_refresh_hz(std::numeric_limits<double>::quiet_NaN()) == 0);

  CHECK(format_refresh_hz(59.94, true) == "60Hz");
  CHECK(format_refresh_hz(119.88, true) == "120Hz");
  CHECK(format_refresh_hz(10.0, true) == "--Hz");
}

static void test_session_time() {
  CHECK(format_session_time(0) == "0:00:00");
  CHECK(format_session_time(59) == "0:00:59");
  CHECK(format_session_time(60) == "0:01:00");
  CHECK(format_session_time(61) == "0:01:01");
  CHECK(format_session_time(3599) == "0:59:59");
  CHECK(format_session_time(3600) == "1:00:00");
  CHECK(format_session_time(3725) == "1:02:05");
  CHECK(format_session_time(360000) == "100:00:00");
}

static void test_refresh_meter_60hz() {
  RefreshMeter meter;
  CHECK(!meter.valid());
  CHECK(meter.format() == "--Hz");

  // 60 frames per second: one frame every 1/60 s.
  const double dt = 1.0 / 60.0;
  double t = 100.0;
  bool measured = false;
  int frames_until_measure = 0;
  for (int i = 0; i < 120; ++i) {
    t += dt;
    if (meter.add_frame(t) && !measured) {
      measured = true;
      frames_until_measure = i;
    }
  }
  CHECK(measured);
  CHECK(frames_until_measure >= 79);  // at least 90 frames / 1.5 s window
  CHECK(meter.valid());
  CHECK(meter.snapped_hz() == 60);
  CHECK(std::fabs(meter.measured_hz() - 60.0) < 0.5);
  CHECK(meter.format() == "60Hz");
}

static void test_refresh_meter_120hz_and_reset() {
  RefreshMeter meter;
  const double dt = 1.0 / 120.0;
  double t = 5.0;
  for (int i = 0; i < 240; ++i) {
    t += dt;
    meter.add_frame(t);
  }
  CHECK(meter.valid());
  CHECK(meter.snapped_hz() == 120);
  CHECK(meter.format() == "120Hz");

  meter.reset();
  CHECK(!meter.valid());
  CHECK(meter.format() == "--Hz");
  CHECK(meter.snapped_hz() == 0);
}

static void test_refresh_meter_bad_input() {
  RefreshMeter meter;
  CHECK(!meter.add_frame(0.0));
  CHECK(!meter.add_frame(-1.0));
  CHECK(!meter.add_frame(std::numeric_limits<double>::quiet_NaN()));
  CHECK(!meter.valid());

  // Clock going backwards restarts the window instead of reporting garbage.
  CHECK(!meter.add_frame(10.0));
  CHECK(!meter.add_frame(9.0));
  CHECK(!meter.valid());
  CHECK(!meter.add_frame(10.0));
  CHECK(!meter.valid());
}

static void test_refresh_meter_stale() {
  RefreshMeter meter;
  // One valid 60 Hz window.
  double t = 1.0;
  for (int i = 0; i < 100; ++i) {
    t += 1.0 / 60.0;
    meter.add_frame(t);
  }
  CHECK(meter.valid());
  CHECK(meter.snapped_hz() == 60);
  // Very slow frames (0.5 s apart -> 2 Hz) for more than kStaleSeconds make
  // the old measurement stale.
  for (int i = 0; i < 12; ++i) {
    t += 0.5;
    meter.add_frame(t);
  }
  CHECK(!meter.valid());
  CHECK(meter.format() == "--Hz");
}

int main() {
  test_value_in_range();
  test_unavailable_markers();
  test_value_formats();
  test_refresh_measurement();
  test_session_time();
  test_refresh_meter_60hz();
  test_refresh_meter_120hz_and_reset();
  test_refresh_meter_bad_input();
  test_refresh_meter_stale();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
