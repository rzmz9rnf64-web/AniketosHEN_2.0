/* Project ApexHEN — Game Patch Manager HTTP API (Connect from PC & Phone).
 *
 * Routes (all under the authenticated Connect API):
 *   GET  /api/v1/apex/patches                 list imported patch entries
 *   GET  /api/v1/apex/patches/game/{title_id} compatible patches for a game
 *   GET  /api/v1/apex/patches/game/{title_id}/plan  launch plan (ops) for a game
 *   GET  /api/v1/apex/patches/status          launch hook state + last apply
 *   POST /api/v1/apex/patches/{key}           {"enabled":true|false}
 *   POST /api/v1/apex/patches/reset/{title_id} disable every patch for a game
 *
 * Patch documents are read from /data/apex/patches (ApexHEN) and, read-only,
 * /data/user/patches (ps-patch-system layout) through the shared patch store;
 * state lives in /data/apex/patches_state.tsv. The util launch hook applies
 * enabled patches when a game starts (apex_patch_hook.cpp). */
#include "api_common.hpp"
#include "apex/patches/patch_lines.hpp"
#include "apex/patches/patch_plan.hpp"
#include "apex/patches/patch_registry.hpp"
#include "apex/patches/patch_store.hpp"
#include "apex/patches/patch_xml.hpp"
#include "apex_patch_hook.hpp"
#include "connect/api.hpp"
#include "connect/bridge.hpp"
#include "common_utils.h"
#include "util_platform.h"

#include <cctype>
#include <cstdio>
#include <string>
#include <vector>

namespace web::api {
namespace {

constexpr const char *kPatchDirPrimary = "/data/apex/patches";
constexpr const char *kPatchDirCompat = "/data/user/patches";
constexpr const char *kStateDir = "/data/apex";
constexpr const char *kStatePath = "/data/apex/patches_state.tsv";

using Loaded = apex::patches::LoadedPatchStore;

Loaded load_all() {
  apex::patches::PatchStorePaths paths;
  paths.primary_dir = kPatchDirPrimary;
  paths.compat_dir = kPatchDirCompat;
  paths.state_path = kStatePath;
  return apex::patches::load_patch_store(paths);
}

std::string installed_version(const std::string &id) {
  char version[32] = {};
  return util_resolve_game_version(id.c_str(), version, sizeof(version)) == 0
             ? version
             : "";
}

cJSON *issues_json(const std::vector<apex::patches::ParseIssue> &issues) {
  cJSON *array = cJSON_CreateArray();
  for (const auto &issue : issues) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "source", issue.source.c_str());
    cJSON_AddStringToObject(item, "message", issue.message.c_str());
    cJSON_AddItemToArray(array, item);
  }
  return array;
}

cJSON *entry_json(const apex::patches::PatchEntry &entry) {
  cJSON *item = cJSON_CreateObject();
  cJSON_AddStringToObject(item, "title", entry.title.c_str());
  cJSON_AddStringToObject(item, "name", entry.name.c_str());
  cJSON_AddStringToObject(item, "note", entry.note.c_str());
  cJSON_AddStringToObject(item, "author", entry.author.c_str());
  cJSON_AddStringToObject(item, "app_ver", entry.app_ver.c_str());
  cJSON_AddStringToObject(item, "app_elf", entry.app_elf.c_str());
  cJSON_AddStringToObject(item, "image_base", entry.image_base.c_str());
  cJSON_AddStringToObject(item, "source", entry.source.c_str());
  cJSON_AddNumberToObject(item, "lines", static_cast<double>(entry.lines.size()));
  cJSON *ids = cJSON_CreateArray();
  for (const std::string &id : entry.title_ids)
    cJSON_AddItemToArray(ids, cJSON_CreateString(id.c_str()));
  cJSON_AddItemToObject(item, "title_ids", ids);
  bool valid = true;
  std::string problem;
  for (std::size_t i = 0; i < entry.lines.size() && valid; ++i) {
    std::string error;
    if (!apex::patches::validate_line(entry.lines[i], error)) {
      valid = false;
      problem = "line " + std::to_string(i + 1) + ": " + error;
    }
  }
  cJSON_AddBoolToObject(item, "valid", valid);
  if (problem.empty())
    cJSON_AddNullToObject(item, "problem");
  else
    cJSON_AddStringToObject(item, "problem", problem.c_str());
  return item;
}

void list_patches(Request &, Response &res) {
  const Loaded loaded = load_all();
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "name", "ApexHEN");
  cJSON_AddStringToObject(data, "primary_dir", kPatchDirPrimary);
  cJSON_AddStringToObject(data, "compat_dir", kPatchDirCompat);
  cJSON_AddNumberToObject(data, "files", static_cast<double>(loaded.files.size()));
  cJSON_AddItemToObject(data, "issues", issues_json(loaded.issues));
  cJSON *patches = cJSON_CreateArray();
  for (const auto &entry : loaded.registry.entries())
    cJSON_AddItemToArray(patches, entry_json(entry));
  cJSON_AddItemToObject(data, "patches", patches);
  cJSON *enabled = cJSON_CreateArray();
  for (const std::string &key : loaded.registry.enabled_keys())
    cJSON_AddItemToArray(enabled, cJSON_CreateString(key.c_str()));
  cJSON_AddItemToObject(data, "enabled", enabled);
  ok(res, data);
}

void get_game(Request &req, Response &res) {
  std::string id;
  if (!text_param(req, res, "title_id", &id))
    return;
  for (char &c : id)
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  const Loaded loaded = load_all();
  const std::string version = installed_version(id);
  const apex::patches::GameInfo game{id, "", version};
  const auto views = loaded.registry.list_for_game(game);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "title_id", id.c_str());
  cJSON_AddStringToObject(data, "installed_version", version.c_str());
  cJSON *patches = cJSON_CreateArray();
  for (const auto &view : views) {
    cJSON *item = entry_json(view.entry);
    cJSON_AddStringToObject(item, "key", view.key.c_str());
    cJSON_AddStringToObject(
        item, "compatibility",
        apex::patches::compatibility_name(view.compatibility));
    cJSON_AddBoolToObject(item, "compatible", view.compatible);
    cJSON_AddBoolToObject(item, "enabled", view.enabled);
    cJSON_AddItemToArray(patches, item);
  }
  cJSON_AddItemToObject(data, "patches", patches);
  ok(res, data);
}


cJSON *pattern_json(const std::vector<int> &tokens) {
  cJSON *array = cJSON_CreateArray();
  for (int token : tokens) {
    char text[8];
    if (token < 0)
      std::snprintf(text, sizeof(text), "??");
    else
      std::snprintf(text, sizeof(text), "%02X", token & 0xff);
    cJSON_AddItemToArray(array, cJSON_CreateString(text));
  }
  return array;
}

std::string hex_string(const std::vector<uint8_t> &bytes) {
  static const char *kHex = "0123456789ABCDEF";
  std::string out;
  out.reserve(bytes.size() * 2);
  for (uint8_t value : bytes) {
    out.push_back(kHex[value >> 4]);
    out.push_back(kHex[value & 0x0f]);
  }
  return out;
}

void get_plan(Request &req, Response &res) {
  std::string id;
  if (!text_param(req, res, "title_id", &id))
    return;
  for (char &c : id)
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  const Loaded loaded = load_all();
  const std::string version = installed_version(id);
  const apex::patches::GameInfo game{id, "", version};
  const apex::patches::LaunchPlan plan =
      apex::patches::build_launch_plan(loaded.registry, game);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "title_id", id.c_str());
  cJSON_AddStringToObject(data, "installed_version", version.c_str());
  cJSON_AddStringToObject(data, "module", plan.module.c_str());
  cJSON_AddNumberToObject(data, "default_image_base",
                          static_cast<double>(apex::patches::kDefaultImageBase));
  cJSON *ops = cJSON_CreateArray();
  for (const auto &op : plan.ops) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "key", op.patch_key.c_str());
    cJSON_AddNumberToObject(item, "line", static_cast<double>(op.line_index));
    cJSON_AddStringToObject(item, "kind",
                            apex::patches::plan_op_kind_name(op.kind));
    cJSON_AddNumberToObject(item, "address", static_cast<double>(op.address));
    cJSON_AddNumberToObject(item, "image_base",
                            static_cast<double>(op.image_base));
    cJSON_AddNumberToObject(item, "offset_from_base",
                            static_cast<double>(op.address - op.image_base));
    cJSON_AddStringToObject(item, "bytes", hex_string(op.bytes).c_str());
    cJSON_AddItemToObject(item, "pattern", pattern_json(op.pattern));
    cJSON_AddItemToObject(item, "jump_target", pattern_json(op.jump_target));
    cJSON_AddNumberToObject(item, "offset", static_cast<double>(op.offset));
    cJSON_AddNumberToObject(item, "jump_size",
                            static_cast<double>(op.jump_size));
    cJSON_AddItemToArray(ops, item);
  }
  cJSON_AddItemToObject(data, "ops", ops);
  cJSON *issues = cJSON_CreateArray();
  for (const auto &issue : plan.issues) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "key", issue.patch_key.c_str());
    cJSON_AddNumberToObject(item, "line", static_cast<double>(issue.line_index));
    cJSON_AddStringToObject(item, "message", issue.message.c_str());
    cJSON_AddItemToArray(issues, item);
  }
  cJSON_AddItemToObject(data, "issues", issues);
  cJSON *applied = cJSON_CreateArray();
  for (const std::string &key : plan.applied_keys)
    cJSON_AddItemToArray(applied, cJSON_CreateString(key.c_str()));
  cJSON_AddItemToObject(data, "applied", applied);
  cJSON *skipped = cJSON_CreateArray();
  for (const std::string &key : plan.skipped_keys)
    cJSON_AddItemToArray(skipped, cJSON_CreateString(key.c_str()));
  cJSON_AddItemToObject(data, "skipped", skipped);
  ok(res, data);
}

void toggle_patch(Request &req, Response &res) {
  std::string key;
  if (!text_param(req, res, "key", &key))
    return;
  for (char &c : key)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *enabled = onion_cjson::item(body.get(), "enabled");
  if (!cJSON_IsBool(enabled)) {
    fail(res, 400, "invalid_value", "Send {\"enabled\": true} or {\"enabled\": false}.");
    return;
  }
  const bool want = cJSON_IsTrue(enabled) != 0;
  apex::patches::PatchRegistry registry = load_all().registry;
  if (!registry.set_enabled(key, want)) {
    fail(res, 404, "not_found", "No imported patch has that key.");
    return;
  }
  make_folders(kStateDir);
  if (!apex::patches::save_patch_state(kStatePath, registry)) {
    fail(res, 500, "write_failed", "Could not save the patch state file.");
    return;
  }
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "key", key.c_str());
  cJSON_AddBoolToObject(data, "enabled", registry.is_enabled(key));
  ok(res, data);
}

void reset_title(Request &req, Response &res) {
  std::string id;
  if (!text_param(req, res, "title_id", &id))
    return;
  for (char &c : id)
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  apex::patches::PatchRegistry registry = load_all().registry;
  const std::size_t removed = registry.reset_title(id);
  make_folders(kStateDir);
  if (!apex::patches::save_patch_state(kStatePath, registry)) {
    fail(res, 500, "write_failed", "Could not save the patch state file.");
    return;
  }
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "title_id", id.c_str());
  cJSON_AddNumberToObject(data, "disabled", static_cast<double>(removed));
  ok(res, data);
}

void get_status(Request &, Response &res) {
  ApexPatchHookStatus hook;
  apex_patch_hook_snapshot(&hook);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddBoolToObject(data, "running", hook.running);
  cJSON_AddBoolToObject(data, "has_session", hook.has_session);
  cJSON_AddNumberToObject(data, "pid", hook.pid);
  cJSON_AddStringToObject(data, "title_id", hook.title_id.c_str());
  cJSON_AddStringToObject(data, "app_ver", hook.app_ver.c_str());
  cJSON_AddStringToObject(data, "module", hook.module.c_str());
  cJSON_AddNumberToObject(data, "map_base",
                          static_cast<double>(hook.map_base));
  cJSON_AddNumberToObject(data, "scan_size",
                          static_cast<double>(hook.scan_size));
  cJSON_AddStringToObject(data, "stage", hook.stage.c_str());
  cJSON_AddStringToObject(data, "message", hook.message.c_str());
  cJSON *applied = cJSON_CreateArray();
  for (const std::string &key : hook.applied_keys)
    cJSON_AddItemToArray(applied, cJSON_CreateString(key.c_str()));
  cJSON_AddItemToObject(data, "applied", applied);
  cJSON *failed = cJSON_CreateArray();
  for (const std::string &key : hook.failed_keys)
    cJSON_AddItemToArray(failed, cJSON_CreateString(key.c_str()));
  cJSON_AddItemToObject(data, "failed", failed);
  cJSON *results = cJSON_CreateArray();
  for (const auto &item : hook.results) {
    cJSON *entry = cJSON_CreateObject();
    cJSON_AddStringToObject(entry, "key", item.patch_key.c_str());
    cJSON_AddNumberToObject(entry, "line",
                            static_cast<double>(item.line_index));
    cJSON_AddStringToObject(entry, "kind",
                            apex::patches::plan_op_kind_name(item.kind));
    cJSON_AddStringToObject(entry, "status",
                            apex::patches::op_status_name(item.status));
    cJSON_AddNumberToObject(entry, "site", static_cast<double>(item.site));
    cJSON_AddItemToArray(results, entry);
  }
  cJSON_AddItemToObject(data, "results", results);
  ok(res, data);
}

} // namespace

void register_apex_patches() {
  route(Method::Get, "/api/v1/apex/patches", Authed, list_patches);
  route(Method::Get, "/api/v1/apex/patches/game/{title_id}", Authed, get_game);
  route(Method::Get, "/api/v1/apex/patches/game/{title_id}/plan", Authed,
        get_plan);
  route(Method::Get, "/api/v1/apex/patches/status", Authed, get_status);
  route(Method::Post, "/api/v1/apex/patches/reset/{title_id}", Authed | Mutating,
        reset_title);
  route(Method::Post, "/api/v1/apex/patches/{key}", Authed | Mutating,
        toggle_patch);
}

} // namespace web::api
