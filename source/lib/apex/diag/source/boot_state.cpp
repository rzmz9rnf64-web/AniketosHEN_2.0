/* Project ApexHEN - HEN boot state (.boot_state) implementation. */
#include "apex/diag/boot_state.hpp"

#include <cctype>
#include <string>
#include <string_view>

namespace {

long long parse_number(std::string_view value) {
  if (value.empty())
    return -1;
  long long result = 0;
  for (const char c : value) {
    if (c < '0' || c > '9')
      return -1;
    if (result > 100000000000000LL)
      return -1;
    result = result * 10 + (c - '0');
  }
  return result;
}

} // namespace

const char *boot_level_name(int level) {
  switch (level) {
  case 0:
    return "normal";
  case 1:
    return "safe";
  case 2:
    return "minimal";
  case 3:
  default:
    return "recovery";
  }
}

bool boot_state_running(const BootState &state) {
  return state.present && state.phase == "running";
}

bool boot_state_ended(const BootState &state) {
  return state.present && state.phase == "ended";
}

bool boot_state_unfinished(const BootState &state) {
  return state.present && !boot_state_running(state) &&
         !boot_state_ended(state);
}

BootState parse_boot_state(std::string_view text) {
  BootState state;
  std::size_t start = 0;
  while (start < text.size()) {
    std::size_t pos = text.find('\n', start);
    std::string_view line = pos == std::string_view::npos
                                ? text.substr(start)
                                : text.substr(start, pos - start);
    start = pos == std::string_view::npos ? text.size() : pos + 1;
    if (!line.empty() && line.back() == '\r')
      line.remove_suffix(1);
    const std::size_t eq = line.find('=');
    if (eq == std::string_view::npos)
      continue;
    const std::string_view key = line.substr(0, eq);
    const std::string_view value = line.substr(eq + 1);
    if (key == "level") {
      const long long level = parse_number(value);
      if (level < 0)
        continue;
      state.present = true;
      state.level = level > 3 ? 3 : static_cast<int>(level);
    } else if (key == "phase") {
      state.phase = std::string(value);
    } else if (key == "began_uptime") {
      state.began_uptime = parse_number(value);
    } else if (key == "began_time") {
      state.began_time = parse_number(value);
    } else if (key == "step") {
      state.step = std::string(value);
    } else if (key == "step_uptime") {
      state.step_uptime = parse_number(value);
    }
  }
  return state;
}

std::string format_boot_state(const BootState &state) {
  std::string out = "level=" + std::to_string(state.level) + "\n";
  out += "phase=";
  out += state.phase.empty() ? "starting" : state.phase;
  out += "\n";
  if (state.began_uptime >= 0) {
    out += "began_uptime=" + std::to_string(state.began_uptime) + "\n";
    out += "began_time=" + std::to_string(state.began_time) + "\n";
  }
  if (!state.step.empty()) {
    out += "step=" + state.step + "\n";
    out += "step_uptime=" + std::to_string(state.step_uptime) + "\n";
  }
  return out;
}

std::string format_boot_state_cleared(const BootState &) {
  return "level=0\nphase=ended\n";
}

NextBoot predict_boot(const BootState &previous, bool same_session) {
  NextBoot out;
  int level = previous.level;
  if (previous.present && boot_state_ended(previous)) {
    out.previous_ended = true;
  } else if (previous.present && !boot_state_running(previous)) {
    out.previous_unfinished = true;
    out.previous_rebooted = !same_session;
    if (!same_session && level < 3)
      ++level;
  } else if (previous.present && level > 0) {
    --level;
  }
  out.level = level;
  out.safe_mode = level > 0;
  return out;
}
