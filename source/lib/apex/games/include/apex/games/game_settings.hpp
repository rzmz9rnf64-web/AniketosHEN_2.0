/* Project ApexHEN - per-game settings store shared by the Connect API and the
 * util game hook: one TSV line per title (120 Hz flag, plugin profile,
 * playtime, last played, launches). Plain stdio only, so the same code runs
 * in util and in the host tests. */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace apex::games {

struct GameSettings {
  std::string title_id;
  std::string name;
  bool allow_120hz = false;
  std::string plugin_profile;
  uint64_t playtime_seconds = 0;
  uint64_t last_played_unix = 0;
  uint64_t launches = 0;
};

struct GameSettingsStore {
  std::vector<GameSettings> entries;

  const GameSettings *find(const std::string &title_id) const;
  GameSettings *find(const std::string &title_id);
  GameSettings &upsert(const std::string &title_id);
};

constexpr std::size_t kMaxGameEntries = 2048;

/* Trims ASCII whitespace and upper-cases a title id (" ppsa04609 " -> "PPSA04609"). */
std::string normalize_title_id(const std::string &id);

/* TSV columns: title_id, name, allow_120hz (0/1), plugin_profile,
 * playtime_seconds, last_played_unix, launches. Empty lines and lines starting
 * with '#' are ignored; missing trailing columns default to 0 / empty; tabs
 * and newlines inside free-text fields become spaces. Duplicate title ids
 * merge into the existing entry (later columns win). */
GameSettingsStore parse_game_settings(const std::string &text);
std::string serialize_game_settings(const GameSettingsStore &store);

bool load_game_settings(const char *path, GameSettingsStore *out);
bool save_game_settings(const char *path, const GameSettingsStore &store);

/* Adds seconds of playtime and stamps last_played_unix (when later); creates
 * the entry when needed. */
void add_playtime(GameSettingsStore *store, const std::string &title_id,
                  uint64_t seconds, uint64_t now_unix);

/* Records the start of a launch: launches += 1, last_played_unix = now. */
void record_launch(GameSettingsStore *store, const std::string &title_id,
                   uint64_t now_unix);

/* Human-readable duration: "45s", "12m", "1h 5m", "2d 3h". */
std::string format_playtime(uint64_t seconds);

/* Clears the playtime counter and launch count of a game, keeping the
 * 120 Hz flag, name and plugin profile. */
void reset_stats(GameSettingsStore *store, const std::string &title_id);

/* Entries ordered for the Toolbox page: most recently played first, then by
 * title id. Returned pointers stay valid while the store is alive. */
std::vector<const GameSettings *>
sorted_for_display(const GameSettingsStore &store);

/* Per-game 120 Hz apply result, mirroring the in-game video output hook:
 * requested false -> NotRequested; hook result 1 -> On; supported <= 0 with
 * no display capability seen yet -> DisplayUnsupported; anything else (the
 * game never opened video output, ConfigureOutput failed, or the display is
 * 120 Hz capable but the game refused) -> GameUnsupported. */
enum class Hz120Result {
  NotRequested,
  On,
  DisplayUnsupported,
  GameUnsupported,
};

Hz120Result classify_120hz(bool requested, int supported, int hook_result,
                           bool display_has_120hz);
const char *hz120_result_name(Hz120Result result);

/* True when the launch hook should install the 120 Hz video output hook. */
bool should_apply_120hz(const GameSettings *entry);

} // namespace apex::games
