/* Project ApexHEN - per-game 120 Hz video output hook (util).
 *
 * When a game starts with allow_120hz set in /data/apex/game_settings.tsv,
 * util hooks the game's imports of sceVideoOutOpen/sceVideoOutRegisterBuffers
 * (same stub layout as nexHEN's 120 Hz experiment): once the game opens its
 * video output the stub asks sceVideoOutIsOutputSupported(handle, 15) and only
 * then calls sceVideoOutConfigureOutput - so a 60 Hz display is never asked
 * to switch and the page reports it as display-unsupported.
 *
 * The last result is mirrored to /data/apex/last_120hz.txt for the Toolbox
 * Game Settings page and exposed through GET /api/v1/apex/games/status. */
#pragma once

#include <cstdint>
#include <string>

struct Apex120HzStatus {
  bool active = false; // a hook/watch thread is running
  int pid = 0;
  std::string title_id;
  // idle | waiting-videoout | hooking | waiting-result | on |
  // display-unsupported | game-unsupported | failed | exited
  std::string state = "idle";
  std::string message;
  int supported = 0;
  int configured = 0;
  uint64_t hooked_imports = 0;
};

/* Starts the 120 Hz hook for one game launch. Later calls for the same
 * pid/title are ignored while a hook is still active. */
void apex_120hz_start(int pid, const std::string &title_id);

/* Copies the latest hook state. Returns false only when out is null. */
bool apex_120hz_snapshot(Apex120HzStatus *out);
