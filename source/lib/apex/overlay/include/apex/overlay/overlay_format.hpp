/* Project ApexHEN - monitor bar value formatting helpers (Milestone 6).
 *
 * Pure, host-testable helpers used by the in-game monitor bar:
 *  - one consistent unavailable marker per value kind ("--", "--C", "--%", ...)
 *  - refresh rate measured from the ShellUI render cadence and snapped to the
 *    nearest standard display rate
 *  - session time formatted as H:MM:SS
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace apex {
namespace overlay {

// Shared unavailable markers (one per value kind).
inline constexpr const char *kUnavailable = "--";
inline constexpr const char *kUnavailableTemp = "--C";
inline constexpr const char *kUnavailablePercent = "--%";
inline constexpr const char *kUnavailableMemory = "---- MB";
inline constexpr const char *kUnavailableIp = "---.---.---.---";
inline constexpr const char *kUnavailableHz = "--Hz";

// True when a value is finite and inside [lo, hi].
bool value_in_range(double value, double lo, double hi);

// Monitor bar formatters. Each falls back to its unavailable marker when
// "available" is false (or the value is not usable).
std::string format_fps(float fps, bool available);            // "59.9" | "--"
std::string format_temperature(int celsius, bool available);  // "52C" | "--C"
std::string format_percent(double percent, bool available);   // "13%" | "--%"
std::string format_memory_mb(int megabytes, bool available);  // "5120 MB" | "---- MB"
std::string format_fan_duty(double percent, bool available);  // "23%" | "--%"
std::string format_ip(std::string_view ip, bool available);   // ip | "---.---.---.---"

// Standard display refresh rates used to snap a measured cadence.
inline constexpr int kStandardRefreshRates[] = {24,  25,  30,  48,  50,  60,
                                                72,  75,  90,  100, 120, 144,
                                                165, 240};
inline constexpr double kRefreshSnapTolerance = 0.04;  // 59.94 -> 60, 119.88 -> 120

// Measured refresh rate from frames rendered over elapsed_seconds.
// Returns 0 when the window is not usable.
double refresh_hz_from_frames(uint64_t frames, double elapsed_seconds);

// Snaps a measured refresh rate to the nearest standard display rate (within
// kRefreshSnapTolerance), otherwise rounds it. Returns 0 when out of range.
int snap_refresh_hz(double measured_hz);

// "60Hz" when usable, "--Hz" otherwise.
std::string format_refresh_hz(double measured_hz, bool available);

// Elapsed seconds since the session started: "0:07:12", "12:04:59".
std::string format_session_time(uint64_t seconds);

// Accumulates OnRender frame timestamps and reports the display refresh rate
// once a full window has passed. A window needs at least kMinWindowSeconds
// and kMinWindowFrames; the last rate stays valid for kStaleSeconds after the
// last completed measurement.
class RefreshMeter {
 public:
  static constexpr double kMinWindowSeconds = 1.5;
  static constexpr uint64_t kMinWindowFrames = 30;
  static constexpr double kStaleSeconds = 4.0;

  void reset();
  // Add one rendered frame at now_seconds (monotonic seconds).
  // Returns true when this call produced a fresh measurement.
  bool add_frame(double now_seconds);

  bool valid() const { return valid_; }
  double measured_hz() const { return measured_hz_; }
  int snapped_hz() const { return snapped_hz_; }
  // "60Hz" when valid, "--Hz" otherwise.
  std::string format() const;

 private:
  bool has_start_ = false;
  double start_seconds_ = 0.0;
  double last_seconds_ = 0.0;
  double last_measure_seconds_ = 0.0;
  uint64_t frames_ = 0;
  bool valid_ = false;
  double measured_hz_ = 0.0;
  int snapped_hz_ = 0;
};

}  // namespace overlay
}  // namespace apex
