/* Project ApexHEN - per-game playtime hook (util).
 *
 * Watches the running big app every 500 ms, opens/closes play sessions and
 * credits the seconds to /data/apex/game_settings.tsv (playtime, last played,
 * launches). Status is served by GET /api/v1/apex/games/status. */
#pragma once

#include <cstdint>
#include <string>

struct ApexGameHookStatus {
  bool running = false;      // watcher thread started
  bool in_session = false;   // a game session is currently open
  int pid = 0;
  std::string title_id;
  std::string app_ver;
  uint64_t started_unix = 0;
  uint64_t elapsed_seconds = 0;
  uint64_t session_count = 0; // sessions observed since util started
};

/* Starts the background watcher thread once; later calls are no-ops. */
void start_apex_game_hook();

/* Copies the latest hook state. Returns false only when out is null. */
bool apex_game_hook_snapshot(ApexGameHookStatus *out);
