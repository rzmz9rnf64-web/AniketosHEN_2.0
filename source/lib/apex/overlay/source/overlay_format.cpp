/* Project ApexHEN - monitor bar value formatting helpers (Milestone 6). */
#include <apex/overlay/overlay_format.hpp>

#include <cmath>
#include <cinttypes>
#include <cstdio>

namespace apex {
namespace overlay {

bool value_in_range(double value, double lo, double hi) {
  return std::isfinite(value) && value >= lo && value <= hi;
}

std::string format_fps(float fps, bool available) {
  if (!available || !value_in_range(fps, 1.0, 10000.0))
    return kUnavailable;
  char buf[24];
  if (fps >= 100.0f)
    std::snprintf(buf, sizeof(buf), "%.0f", static_cast<double>(fps));
  else
    std::snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(fps));
  return buf;
}

std::string format_temperature(int celsius, bool available) {
  if (!available || celsius < -100 || celsius > 200)
    return kUnavailableTemp;
  char buf[24];
  std::snprintf(buf, sizeof(buf), "%dC", celsius);
  return buf;
}

std::string format_percent(double percent, bool available) {
  if (!available || !value_in_range(percent, 0.0, 1000.0))
    return kUnavailablePercent;
  char buf[24];
  std::snprintf(buf, sizeof(buf), "%.0f%%", percent);
  return buf;
}

std::string format_memory_mb(int megabytes, bool available) {
  if (!available || megabytes < 0)
    return kUnavailableMemory;
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%d MB", megabytes);
  return buf;
}

std::string format_fan_duty(double percent, bool available) {
  if (!available || !value_in_range(percent, 0.0, 100.0))
    return kUnavailablePercent;
  char buf[24];
  std::snprintf(buf, sizeof(buf), "%.0f%%", percent);
  return buf;
}

std::string format_ip(std::string_view ip, bool available) {
  if (!available || ip.empty())
    return kUnavailableIp;
  return std::string(ip);
}

double refresh_hz_from_frames(uint64_t frames, double elapsed_seconds) {
  if (frames == 0 || !std::isfinite(elapsed_seconds) || elapsed_seconds <= 0.0)
    return 0.0;
  const double hz = static_cast<double>(frames) / elapsed_seconds;
  if (!std::isfinite(hz) || hz < 15.0 || hz > 480.0)
    return 0.0;
  return hz;
}

int snap_refresh_hz(double measured_hz) {
  if (!std::isfinite(measured_hz) || measured_hz < 15.0 || measured_hz > 480.0)
    return 0;
  int best_standard = 0;
  double best_error = 1.0;
  for (const int standard : kStandardRefreshRates) {
    const double relative =
        std::fabs(measured_hz - standard) / static_cast<double>(standard);
    if (relative < best_error) {
      best_error = relative;
      best_standard = standard;
    }
  }
  if (best_standard > 0 && best_error <= kRefreshSnapTolerance)
    return best_standard;
  const long rounded = std::lround(measured_hz);
  if (rounded < 15 || rounded > 480)
    return 0;
  return static_cast<int>(rounded);
}

std::string format_refresh_hz(double measured_hz, bool available) {
  const int hz = available ? snap_refresh_hz(measured_hz) : 0;
  if (hz <= 0)
    return kUnavailableHz;
  char buf[24];
  std::snprintf(buf, sizeof(buf), "%dHz", hz);
  return buf;
}

std::string format_session_time(uint64_t seconds) {
  const uint64_t hours = seconds / 3600;
  const uint64_t minutes = (seconds % 3600) / 60;
  const uint64_t secs = seconds % 60;
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%" PRIu64 ":%02" PRIu64 ":%02" PRIu64,
                hours, minutes, secs);
  return buf;
}

void RefreshMeter::reset() { *this = RefreshMeter{}; }

bool RefreshMeter::add_frame(double now_seconds) {
  if (!std::isfinite(now_seconds) || now_seconds <= 0.0)
    return false;
  if (!has_start_) {
    has_start_ = true;
    start_seconds_ = now_seconds;
    last_seconds_ = now_seconds;
    frames_ = 1;
    return false;
  }
  if (now_seconds < last_seconds_) {
    // Monotonic clock went backwards: start the window again.
    reset();
    return false;
  }
  last_seconds_ = now_seconds;
  ++frames_;
  if (valid_ && now_seconds - last_measure_seconds_ > kStaleSeconds)
    valid_ = false;
  const double elapsed = now_seconds - start_seconds_;
  if (elapsed < kMinWindowSeconds || frames_ < kMinWindowFrames)
    return false;
  const double hz = refresh_hz_from_frames(frames_ - 1, elapsed);
  frames_ = 1;
  start_seconds_ = now_seconds;
  if (hz <= 0.0)
    return false;
  const int snapped = snap_refresh_hz(hz);
  if (snapped <= 0)
    return false;
  measured_hz_ = hz;
  snapped_hz_ = snapped;
  valid_ = true;
  last_measure_seconds_ = now_seconds;
  return true;
}

std::string RefreshMeter::format() const {
  return format_refresh_hz(measured_hz_, valid_);
}

}  // namespace overlay
}  // namespace apex
