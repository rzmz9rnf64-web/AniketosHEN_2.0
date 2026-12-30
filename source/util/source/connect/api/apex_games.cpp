/* Project ApexHEN - Per-game settings HTTP API (Connect from PC & Phone).
 *
 * Routes (all under the authenticated Connect API):
 *   GET  /api/v1/apex/games                  list per-game settings + session
 *   GET  /api/v1/apex/games/status           playtime hook session state
 *   GET  /api/v1/apex/games/{title_id}       one game's settings (defaults if new)
 *   POST /api/v1/apex/games/{title_id}       {"allow_120hz":bool,"plugin_profile":"..","name":".."}
 *
 * Settings live in /data/apex/game_settings.tsv; playtime, last played and
 * launch count are written by the util game hook (apex_game_hook.cpp). */
#include "api_common.hpp"
#include "apex/games/game_settings.hpp"
#include "apex_120hz.hpp"
#include "apex_game_hook.hpp"
#include "connect/api.hpp"
#include "connect/http.hpp"

#include <cctype>
#include <string>

namespace web::api {
namespace {

constexpr const char *kStateDir = "/data/apex";
constexpr const char *kSettingsPath = "/data/apex/game_settings.tsv";

apex::games::GameSettingsStore load_all() {
  apex::games::GameSettingsStore store;
  (void)apex::games::load_game_settings(kSettingsPath, &store);
  return store;
}

cJSON *entry_json(const apex::games::GameSettings &entry) {
  cJSON *item = cJSON_CreateObject();
  cJSON_AddStringToObject(item, "title_id", entry.title_id.c_str());
  cJSON_AddStringToObject(item, "name", entry.name.c_str());
  cJSON_AddBoolToObject(item, "allow_120hz", entry.allow_120hz);
  cJSON_AddStringToObject(item, "plugin_profile", entry.plugin_profile.c_str());
  cJSON_AddNumberToObject(item, "playtime_seconds",
                          static_cast<double>(entry.playtime_seconds));
  cJSON_AddStringToObject(
      item, "playtime",
      apex::games::format_playtime(entry.playtime_seconds).c_str());
  cJSON_AddNumberToObject(item, "last_played_unix",
                          static_cast<double>(entry.last_played_unix));
  cJSON_AddNumberToObject(item, "launches",
                          static_cast<double>(entry.launches));
  return item;
}

cJSON *session_json() {
  ApexGameHookStatus hook;
  apex_game_hook_snapshot(&hook);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddBoolToObject(data, "hook_running", hook.running);
  cJSON_AddBoolToObject(data, "in_session", hook.in_session);
  cJSON_AddNumberToObject(data, "pid", hook.pid);
  cJSON_AddStringToObject(data, "title_id", hook.title_id.c_str());
  cJSON_AddStringToObject(data, "app_ver", hook.app_ver.c_str());
  cJSON_AddNumberToObject(data, "started_unix",
                          static_cast<double>(hook.started_unix));
  cJSON_AddNumberToObject(data, "elapsed_seconds",
                          static_cast<double>(hook.elapsed_seconds));
  cJSON_AddNumberToObject(data, "session_count",
                          static_cast<double>(hook.session_count));
  Apex120HzStatus hz;
  apex_120hz_snapshot(&hz);
  cJSON *video = cJSON_CreateObject();
  cJSON_AddBoolToObject(video, "active", hz.active);
  cJSON_AddStringToObject(video, "title_id", hz.title_id.c_str());
  cJSON_AddStringToObject(video, "state", hz.state.c_str());
  cJSON_AddStringToObject(video, "message", hz.message.c_str());
  cJSON_AddNumberToObject(video, "supported", hz.supported);
  cJSON_AddNumberToObject(video, "configured", hz.configured);
  cJSON_AddNumberToObject(video, "hooked_imports",
                          static_cast<double>(hz.hooked_imports));
  cJSON_AddItemToObject(data, "video120", video);
  return data;
}

void list_games(Request &, Response &res) {
  const apex::games::GameSettingsStore store = load_all();
  cJSON *data = cJSON_CreateObject();
  cJSON *items = cJSON_CreateArray();
  for (const auto &entry : store.entries)
    cJSON_AddItemToArray(items, entry_json(entry));
  cJSON_AddItemToObject(data, "games", items);
  cJSON_AddNumberToObject(data, "count",
                          static_cast<double>(store.entries.size()));
  cJSON_AddItemToObject(data, "session", session_json());
  ok(res, data);
}

void get_status(Request &, Response &res) { ok(res, session_json()); }

void get_game(Request &req, Response &res) {
  std::string id;
  if (!text_param(req, res, "title_id", &id))
    return;
  id = apex::games::normalize_title_id(id);
  const apex::games::GameSettingsStore store = load_all();
  const apex::games::GameSettings *entry = store.find(id);
  apex::games::GameSettings defaults;
  defaults.title_id = id;
  cJSON *data = entry_json(entry != nullptr ? *entry : defaults);
  cJSON_AddBoolToObject(data, "found", entry != nullptr);
  ApexGameHookStatus hook;
  apex_game_hook_snapshot(&hook);
  cJSON_AddBoolToObject(data, "running_now",
                        hook.in_session && hook.title_id == id);
  ok(res, data);
}

void update_game(Request &req, Response &res) {
  std::string id;
  if (!text_param(req, res, "title_id", &id))
    return;
  id = apex::games::normalize_title_id(id);
  if (id.empty()) {
    fail(res, 400, "invalid_value", "Title id is empty.");
    return;
  }
  Json body = json_body(req, res);
  if (!body)
    return;
  if (!cJSON_IsObject(body.get())) {
    fail(res, 400, "invalid_body", "Send a JSON object.");
    return;
  }
  const cJSON *allow = onion_cjson::item(body.get(), "allow_120hz");
  const cJSON *profile = onion_cjson::item(body.get(), "plugin_profile");
  const cJSON *name = onion_cjson::item(body.get(), "name");
  if (allow != nullptr && !cJSON_IsBool(allow)) {
    fail(res, 400, "invalid_value", "allow_120hz must be true or false.");
    return;
  }
  if (profile != nullptr && !cJSON_IsString(profile)) {
    fail(res, 400, "invalid_value", "plugin_profile must be a string.");
    return;
  }
  if (name != nullptr && !cJSON_IsString(name)) {
    fail(res, 400, "invalid_value", "name must be a string.");
    return;
  }
  apex::games::GameSettingsStore store = load_all();
  apex::games::GameSettings &entry = store.upsert(id);
  if (allow != nullptr)
    entry.allow_120hz = cJSON_IsTrue(allow) != 0;
  if (profile != nullptr) {
    const std::string value = profile->valuestring != nullptr ? profile->valuestring : "";
    if (value.size() > 64) {
      fail(res, 400, "invalid_value", "plugin_profile is longer than 64 characters.");
      return;
    }
    entry.plugin_profile = value;
  }
  if (name != nullptr) {
    const std::string value = name->valuestring != nullptr ? name->valuestring : "";
    if (value.size() > 128) {
      fail(res, 400, "invalid_value", "name is longer than 128 characters.");
      return;
    }
    entry.name = value;
  }
  make_folders(kStateDir);
  if (!apex::games::save_game_settings(kSettingsPath, store)) {
    fail(res, 500, "write_failed", "Could not save the game settings file.");
    return;
  }
  cJSON *data = entry_json(entry);
  cJSON_AddBoolToObject(data, "found", true);
  ok(res, data);
}

} // namespace

void register_apex_games() {
  route(Method::Get, "/api/v1/apex/games", Authed, list_games);
  route(Method::Get, "/api/v1/apex/games/status", Authed, get_status);
  route(Method::Get, "/api/v1/apex/games/{title_id}", Authed, get_game);
  route(Method::Post, "/api/v1/apex/games/{title_id}", Authed | Mutating,
        update_game);
}

} // namespace web::api
