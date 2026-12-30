/* Project ApexHEN - per-game playtime hook implementation (util). */
#include "apex_game_hook.hpp"

#include "apex/games/game_settings.hpp"
#include "apex_120hz.hpp"
#include "apex/games/session_tracker.hpp"
#include "util_platform.h"

#include <ctime>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr unsigned int kPollMicros = 500u * 1000u;
constexpr uint64_t kFlushSeconds = 60;
constexpr const char *kStateDir = "/data/apex";
constexpr const char *kSettingsPath = "/data/apex/game_settings.tsv";

std::mutex g_hook_mu;
ApexGameHookStatus g_hook_status;
apex::games::SessionTracker g_tracker;

uint64_t now_unix() { return static_cast<uint64_t>(std::time(nullptr)); }

void begin_session(const std::string &title_id, int pid, uint64_t now) {
  (void)mkdir(kStateDir, 0777);
  apex::games::GameSettingsStore store;
  (void)apex::games::load_game_settings(kSettingsPath, &store);
  apex::games::record_launch(&store, title_id, now);
  (void)apex::games::save_game_settings(kSettingsPath, store);
  // Per-game 120 Hz: the hook gates itself on the display capability query,
  // so a 60 Hz TV is reported as display-unsupported and never switched.
  if (apex::games::should_apply_120hz(store.find(title_id)))
    apex_120hz_start(pid, title_id);
}

void credit_playtime(const std::string &title_id, uint64_t seconds,
                     uint64_t now) {
  if (title_id.empty() || seconds == 0)
    return;
  (void)mkdir(kStateDir, 0777);
  apex::games::GameSettingsStore store;
  (void)apex::games::load_game_settings(kSettingsPath, &store);
  apex::games::add_playtime(&store, title_id, seconds, now);
  (void)apex::games::save_game_settings(kSettingsPath, store);
}

void *game_loop(void *) {
  uint64_t credited = 0; // seconds already flushed for the current session
  for (;;) {
    game_context_t game{};
    const bool active = util_get_running_bigapp(&game) == 0 && game.pid > 0 &&
                        game.title_id[0] != '\0';
    const uint64_t now = now_unix();
    const std::string title = active ? std::string(game.title_id) : std::string();
    const int pid = active ? game.pid : 0;
    const apex::games::SessionEvent ev =
        g_tracker.observe(active, title, pid, now);
    if (ev.ended) {
      credit_playtime(ev.ended_title_id, ev.ended_seconds, now);
      credited = 0;
    }
    if (ev.started) {
      begin_session(ev.title_id, ev.pid, now);
      credited = 0;
      std::lock_guard<std::mutex> lock(g_hook_mu);
      g_hook_status.session_count += 1;
    }
    if (g_tracker.in_session()) {
      const uint64_t elapsed = g_tracker.elapsed(now);
      if (elapsed >= credited + kFlushSeconds) {
        credit_playtime(g_tracker.title_id(), kFlushSeconds, now);
        credited += kFlushSeconds;
      }
    }
    {
      std::lock_guard<std::mutex> lock(g_hook_mu);
      g_hook_status.running = true;
      g_hook_status.in_session = g_tracker.in_session();
      g_hook_status.pid = g_tracker.in_session() ? g_tracker.pid() : 0;
      g_hook_status.title_id = g_tracker.in_session() ? g_tracker.title_id() : "";
      g_hook_status.app_ver =
          g_tracker.in_session() && g_tracker.pid() == pid ? game.version : "";
      g_hook_status.started_unix =
          g_tracker.in_session() ? g_tracker.started_unix() : 0;
      g_hook_status.elapsed_seconds = g_tracker.elapsed(now);
    }
    usleep(kPollMicros);
  }
  return nullptr;
}

} // namespace

void start_apex_game_hook() {
  {
    std::lock_guard<std::mutex> lock(g_hook_mu);
    if (g_hook_status.running)
      return;
    g_hook_status.running = true;
  }
  pthread_t thread;
  if (pthread_create(&thread, nullptr, game_loop, nullptr) != 0) {
    std::lock_guard<std::mutex> lock(g_hook_mu);
    g_hook_status.running = false;
    return;
  }
  pthread_detach(thread);
}

bool apex_game_hook_snapshot(ApexGameHookStatus *out) {
  if (out == nullptr)
    return false;
  std::lock_guard<std::mutex> lock(g_hook_mu);
  *out = g_hook_status;
  return true;
}
