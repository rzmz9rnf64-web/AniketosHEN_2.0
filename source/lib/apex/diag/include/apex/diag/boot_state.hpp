/* Project ApexHEN - HEN boot state (.boot_state) parsing and safe-mode helpers.
 * Mirrors the on-console format written by aniketos_boot_guard_begin:
 *   level=0|1|2|3
 *   phase=starting|running|ended
 *   began_uptime=.. / began_time=.. / step=.. / step_uptime=..  (optional) */
#pragma once

#include <string>
#include <string_view>

struct BootState {
  bool present = false;
  int level = 0;
  std::string phase; // "starting" | "running" | "ended" (empty when missing)
  long long began_uptime = -1;
  long long began_time = -1;
  std::string step;
  long long step_uptime = -1;
};

struct NextBoot {
  int level = 0;
  bool previous_ended = false;
  bool previous_unfinished = false;
  bool previous_rebooted = false;
  bool safe_mode = false;
};

const char *boot_level_name(int level);
bool boot_state_running(const BootState &state);
bool boot_state_ended(const BootState &state);
bool boot_state_unfinished(const BootState &state);

BootState parse_boot_state(std::string_view text);
std::string format_boot_state(const BootState &state);
std::string format_boot_state_cleared(const BootState &state);
NextBoot predict_boot(const BootState &previous, bool same_session);
