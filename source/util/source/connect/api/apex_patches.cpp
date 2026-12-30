/* Project ApexHEN — Game Patch Manager HTTP API (Connect from PC & Phone).
 *
 * Routes (all under the authenticated Connect API):
 *   GET  /api/v1/apex/patches                 list imported patch entries
 *   GET  /api/v1/apex/patches/game/{title_id} compatible patches for a game
 *   GET  /api/v1/apex/patches/game/{title_id}/plan  launch plan (ops) for a game
 *   POST /api/v1/apex/patches/{key}           {"enabled":true|false}
 *   POST /api/v1/apex/patches/reset/{title_id} disable every patch for a game
 *
 * Patch documents are read from /data/apex/patches (ApexHEN) and, read-only,
 * /data/user/patches (ps-patch-system layout). State lives in
 * /data/apex/patches_state.tsv. Nothing here writes to game memory yet; this
 * milestone is import / compatibility / toggle only (see ARCHITECTURE.md). */
#include "api_common.hpp"
#include "apex/patches/patch_lines.hpp"
#include "apex/patches/patch_plan.hpp"
#include "apex/patches/patch_registry.hpp"
#include "apex/patches/patch_xml.hpp"
#include "connect/api.hpp"
#include "connect/bridge.hpp"
#include "common_utils.h"
#include "util_platform.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace web::api {
namespace {

constexpr const char *kPatchDirPrimary = "/data/apex/patches";
constexpr const char *kPatchDirCompat = "/data/user/patches";
constexpr const char *kStateDir = "/data/apex";
constexpr const char *kStatePath = "/data/apex/patches_state.tsv";
constexpr std::size_t kMaxPatchFile = 4u * 1024u * 1024u;
constexpr std::size_t kMaxPatchFiles = 512;

struct Loaded {
  apex::patches::PatchRegistry registry;
  std::vector<apex::patches::ParseIssue> issues;
  std::vector<std::string> files;
};

bool ends_with_xml(const std::string &name) {
  if (name.size() < 4)
    return false;
  std::string tail = name.substr(name.size() - 4);
  for (char &c : tail)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return tail == ".xml";
}

bool read_text_file(const std::string &path, std::string *out) {
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file)
    return false;
  std::string data;
  char buffer[8192];
  for (;;) {
    const std::size_t got = std::fread(buffer, 1, sizeof(buffer), file);
    if (got == 0)
      break;
    data.append(buffer, got);
    if (data.size() > kMaxPatchFile) {
      std::fclose(file);
      return false;
    }
  }
  std::fclose(file);
  *out = std::move(data);
  return true;
}

bool write_text_file(const std::string &path, const std::string &data) {
  FILE *file = std::fopen(path.c_str(), "wb");
  if (!file)
    return false;
  const bool ok = data.empty() || std::fwrite(data.data(), 1, data.size(), file) == data.size();
  std::fclose(file);
  return ok;
}

void scan_dir(const char *dir_path, Loaded *loaded) {
  DIR *dir = opendir(dir_path);
  if (!dir)
    return;
  std::vector<std::string> names;
  while (const dirent *entry = readdir(dir)) {
    const std::string name = entry->d_name;
    if (name == "." || name == ".." || !ends_with_xml(name))
      continue;
    names.push_back(name);
    if (names.size() >= kMaxPatchFiles)
      break;
  }
  closedir(dir);
  for (const std::string &name : names) {
    const std::string path = std::string(dir_path) + "/" + name;
    std::string text;
    if (!read_text_file(path, &text)) {
      loaded->issues.push_back({name, "file is unreadable or larger than 4 MiB"});
      continue;
    }
    loaded->files.push_back(path);
    const auto entries =
        apex::patches::parse_patch_xml(text, name, loaded->issues);
    loaded->registry.add_entries(entries);
  }
}

Loaded load_all() {
  Loaded loaded;
  scan_dir(kPatchDirPrimary, &loaded);
  scan_dir(kPatchDirCompat, &loaded);
  std::string state;
  if (read_text_file(kStatePath, &state))
    loaded.registry.load_state(state);
  return loaded;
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
  if (!write_text_file(kStatePath, registry.serialize_state())) {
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
  if (!write_text_file(kStatePath, registry.serialize_state())) {
    fail(res, 500, "write_failed", "Could not save the patch state file.");
    return;
  }
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "title_id", id.c_str());
  cJSON_AddNumberToObject(data, "disabled", static_cast<double>(removed));
  ok(res, data);
}

} // namespace

void register_apex_patches() {
  route(Method::Get, "/api/v1/apex/patches", Authed, list_patches);
  route(Method::Get, "/api/v1/apex/patches/game/{title_id}", Authed, get_game);
  route(Method::Get, "/api/v1/apex/patches/game/{title_id}/plan", Authed,
        get_plan);
  route(Method::Post, "/api/v1/apex/patches/reset/{title_id}", Authed | Mutating,
        reset_title);
  route(Method::Post, "/api/v1/apex/patches/{key}", Authed | Mutating,
        toggle_patch);
}

} // namespace web::api
