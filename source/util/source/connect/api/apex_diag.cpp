/* Project ApexHEN - diagnostics HTTP API (Connect from PC & Phone).
 *
 * Routes:
 *   GET  /api/v1/apex/diag                 overview: boot state, backups, logs, reports
 *   GET  /api/v1/apex/diag/boot            boot state + safe-mode prediction
 *   POST /api/v1/apex/diag/boot/clear      clear the unfinished-start marker
 *   GET  /api/v1/apex/diag/backups         list config backups
 *   POST /api/v1/apex/diag/backup          create a backup ({"name": "..."} optional)
 *   POST /api/v1/apex/diag/restore         restore a backup ({"name": "..."} default latest)
 *   GET  /api/v1/apex/diag/logs            log and report files
 *   GET  /api/v1/apex/diag/logs/{name}     tail of a log or report (line=NN query)
 */
#include "api_common.hpp"
#include "apex/diag/backup.hpp"
#include "apex/diag/boot_state.hpp"
#include "apex/diag/logs.hpp"
#include "connect/api.hpp"
#include "connect/http.hpp"

#include <aniketos/boot_safety.h>
#include <aniketos/distribution.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <functional>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace web::api {
namespace {

constexpr const char *kBackupRoot = "/data/apex/diag/backups";
constexpr const char *kReportsDir = ANIKETOS_DIST_DATA_ROOT "/reports";
constexpr const char *kKstuffLog = "/data/kstuff_p3.log";
constexpr std::size_t kMaxLogTailBytes = 64 * 1024;

struct LogDef {
  const char *name;
  const char *path;
};

constexpr LogDef kLogDefs[] = {
    {"hen", ANIKETOS_DIST_LOG_PATH},
    {"crash", ANIKETOS_DIST_CRASH_LOG_PATH},
    {"util", ANIKETOS_DIST_UTIL_LOG_PATH},
    {"util_crash", ANIKETOS_DIST_UTIL_CRASH_LOG_PATH},
    {"shellui", ANIKETOS_DIST_SHELLUI_LOG_PATH},
    {"kstuff", kKstuffLog},
};

std::vector<BackupItemSpec> backup_items() {
  return {
      {"hen_config", ANIKETOS_DIST_CONFIG_PATH},
      {"plugins_ini", ANIKETOS_DIST_DATA_ROOT "/plugins.ini"},
      {"pldmgr_autoload", "/data/pldmgr/autoload.txt"},
      {"pldmgr_config", "/data/pldmgr/pldmgr_config.txt"},
      {"apex_game_settings", "/data/apex/game_settings.tsv"},
      {"apex_patches_state", "/data/apex/patches_state.tsv"},
      {"home_tabs", ANIKETOS_DIST_DATA_ROOT "/home_tabs.json"},
  };
}

bool file_exists(const char *path) {
  struct stat st {};
  return path != nullptr && stat(path, &st) == 0;
}

BootState read_boot_state() {
  std::string text;
  if (!read_file_head(ANIKETOS_BOOT_STATE_PATH, 4096, &text, nullptr))
    return BootState{};
  return parse_boot_state(text);
}

cJSON *boot_json() {
  const BootState state = read_boot_state();
  const bool same_session = file_exists(ANIKETOS_BOOT_SESSION_PATH);
  const NextBoot next = predict_boot(state, same_session);
  cJSON *boot = cJSON_CreateObject();
  cJSON_AddBoolToObject(boot, "present", state.present);
  cJSON_AddNumberToObject(boot, "level", state.level);
  cJSON_AddStringToObject(boot, "level_name", boot_level_name(state.level));
  cJSON_AddStringToObject(boot, "phase", state.phase.c_str());
  cJSON_AddStringToObject(boot, "step", state.step.c_str());
  cJSON_AddBoolToObject(boot, "unfinished", boot_state_unfinished(state));
  cJSON_AddBoolToObject(boot, "session_present", same_session);
  cJSON_AddBoolToObject(boot, "next_safe", next.safe_mode);
  cJSON_AddBoolToObject(boot, "next_rebooted", next.previous_rebooted);
  cJSON_AddBoolToObject(boot, "next_unfinished", next.previous_unfinished);
  cJSON_AddNumberToObject(boot, "next_level", next.level);
  cJSON_AddStringToObject(boot, "next_level_name",
                          boot_level_name(next.level));
  cJSON_AddNumberToObject(boot, "began_time",
                          static_cast<double>(state.began_time));
  return boot;
}

cJSON *manifest_json(const BackupManifest &manifest) {
  cJSON *item = cJSON_CreateObject();
  cJSON_AddStringToObject(item, "name", manifest.name.c_str());
  cJSON_AddNumberToObject(item, "created_unix",
                          static_cast<double>(manifest.created_unix));
  cJSON *entries = cJSON_CreateArray();
  int present = 0;
  for (const BackupEntry &entry : manifest.entries) {
    cJSON *entry_json = cJSON_CreateObject();
    cJSON_AddStringToObject(entry_json, "key", entry.key.c_str());
    cJSON_AddBoolToObject(entry_json, "present", entry.present);
    cJSON_AddNumberToObject(entry_json, "size",
                            static_cast<double>(entry.size));
    cJSON_AddItemToArray(entries, entry_json);
    if (entry.present)
      ++present;
  }
  cJSON_AddItemToObject(item, "entries", entries);
  cJSON_AddNumberToObject(item, "present_count", present);
  return item;
}

std::string default_backup_name() {
  const std::time_t now = std::time(nullptr);
  std::tm tm_value{};
#ifdef _WIN32
  gmtime_s(&tm_value, &now);
#else
  gmtime_r(&now, &tm_value);
#endif
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%04d%02d%02d-%02d%02d%02d",
                tm_value.tm_year + 1900, tm_value.tm_mon + 1, tm_value.tm_mday,
                tm_value.tm_hour, tm_value.tm_min, tm_value.tm_sec);
  return std::string(buffer);
}

cJSON *logs_json() {
  cJSON *logs = cJSON_CreateArray();
  for (const LogDef &def : kLogDefs) {
    struct stat st {};
    const bool present = stat(def.path, &st) == 0 && S_ISREG(st.st_mode);
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "name", def.name);
    cJSON_AddBoolToObject(item, "present", present);
    cJSON_AddNumberToObject(item, "size",
                            present ? static_cast<double>(st.st_size) : 0);
    cJSON_AddNumberToObject(item, "modified",
                            present ? static_cast<double>(st.st_mtime) : 0);
    cJSON_AddItemToArray(logs, item);
  }
  return logs;
}

bool report_file_name(const std::string &name) {
  if (name.empty() || name.size() > 128)
    return false;
  if (name == "." || name == "..")
    return false;
  for (const char c : name) {
    const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                       (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                       c == '.';
    if (!plain)
      return false;
  }
  return name.size() > 4 && name.compare(name.size() - 4, 4, ".txt") == 0;
}

cJSON *reports_json() {
  cJSON *reports = cJSON_CreateArray();
  DIR *dir = opendir(kReportsDir);
  if (dir == nullptr)
    return reports;
  std::vector<std::string> names;
  while (const struct dirent *entry = readdir(dir)) {
    const std::string name = entry->d_name;
    if (report_file_name(name))
      names.push_back(name);
  }
  closedir(dir);
  std::sort(names.begin(), names.end(), std::greater<std::string>());
  for (const std::string &name : names) {
    const std::string path = std::string(kReportsDir) + "/" + name;
    struct stat st {};
    if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
      continue;
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "file", name.c_str());
    cJSON_AddNumberToObject(item, "size", static_cast<double>(st.st_size));
    cJSON_AddNumberToObject(item, "modified",
                            static_cast<double>(st.st_mtime));
    std::string head;
    if (read_file_head(path, 512, &head, nullptr)) {
      const ReportInfo info = parse_report(head);
      cJSON_AddStringToObject(item, "kind", info.kind.c_str());
      cJSON_AddStringToObject(item, "build", info.build.c_str());
      cJSON_AddStringToObject(item, "time", info.time_text.c_str());
    }
    cJSON_AddItemToArray(reports, item);
  }
  return reports;
}

cJSON *backups_json() {
  cJSON *items = cJSON_CreateArray();
  const std::vector<std::string> names = list_backup_names(kBackupRoot);
  for (const std::string &name : names) {
    BackupManifest manifest;
    if (!read_backup_manifest(kBackupRoot, name, &manifest))
      continue;
    cJSON_AddItemToArray(items, manifest_json(manifest));
  }
  return items;
}

void get_boot(Request &, Response &res) { ok(res, boot_json()); }

void get_overview(Request &, Response &res) {
  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "boot", boot_json());
  const std::vector<std::string> names = list_backup_names(kBackupRoot);
  cJSON *backups = cJSON_CreateObject();
  cJSON_AddNumberToObject(backups, "count",
                          static_cast<double>(names.size()));
  if (names.empty()) {
    cJSON_AddNullToObject(backups, "latest");
  } else {
    cJSON_AddStringToObject(backups, "latest", names.front().c_str());
  }
  cJSON_AddItemToObject(data, "backups", backups);
  cJSON_AddItemToObject(data, "logs", logs_json());
  cJSON_AddItemToObject(data, "reports", reports_json());
  ok(res, data);
}

void clear_boot(Request &, Response &res) {
  const BootState state = read_boot_state();
  const std::string text = format_boot_state_cleared(state);
  FILE *file = std::fopen(ANIKETOS_BOOT_STATE_PATH, "wb");
  if (file == nullptr) {
    fail(res, 500, "write_failed", "Could not write the boot state file.");
    return;
  }
  const std::size_t wrote = std::fwrite(text.data(), 1, text.size(), file);
  const int closed = std::fclose(file);
  if (wrote != text.size() || closed != 0) {
    fail(res, 500, "write_failed", "Could not write the boot state file.");
    return;
  }
  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "boot", boot_json());
  cJSON_AddBoolToObject(data, "cleared", true);
  ok(res, data);
}

bool backup_name_from_body(Request &req, Response &res, std::string *name) {
  if (req.body.empty())
    return true;
  Json body = json_body(req, res);
  if (!body)
    return false;
  const cJSON *item = onion_cjson::item(body.get(), "name");
  if (item == nullptr || cJSON_IsNull(item))
    return true;
  if (!cJSON_IsString(item)) {
    fail(res, 400, "invalid_value", "name must be a string.");
    return false;
  }
  const std::string value =
      item->valuestring != nullptr ? item->valuestring : "";
  if (!value.empty())
    *name = value;
  return true;
}

void create_backup_route(Request &req, Response &res) {
  std::string name;
  if (!backup_name_from_body(req, res, &name))
    return;
  if (name.empty())
    name = default_backup_name();
  if (!valid_backup_name(name)) {
    fail(res, 400, "invalid_value",
         "name may only use letters, digits, - _ and . (max 64).");
    return;
  }
  const std::vector<BackupItemSpec> items = backup_items();
  BackupManifest manifest;
  if (!create_backup(kBackupRoot, name, static_cast<long long>(std::time(nullptr)),
                     items, &manifest)) {
    fail(res, 500, "write_failed", "Could not create the backup.");
    return;
  }
  cJSON *data = manifest_json(manifest);
  ok(res, data);
}

void restore_backup_route(Request &req, Response &res) {
  std::string name;
  if (!backup_name_from_body(req, res, &name))
    return;
  if (name.empty()) {
    const std::vector<std::string> names = list_backup_names(kBackupRoot);
    if (names.empty()) {
      fail(res, 404, "not_found", "There are no config backups yet.");
      return;
    }
    name = names.front();
  }
  if (!valid_backup_name(name)) {
    fail(res, 400, "invalid_value", "Invalid backup name.");
    return;
  }
  const std::vector<BackupItemSpec> items = backup_items();
  int restored = 0;
  int skipped = 0;
  const bool any = restore_backup(kBackupRoot, name, items, &restored, &skipped);
  if (restored == 0) {
    (void)any;
    fail(res, 404, "not_found",
         skipped > 0 ? "The backup has no files to restore."
                     : "No such backup.");
    return;
  }
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "name", name.c_str());
  cJSON_AddNumberToObject(data, "restored", restored);
  cJSON_AddNumberToObject(data, "skipped", skipped);
  ok(res, data);
}

void list_backups(Request &, Response &res) {
  cJSON *data = cJSON_CreateObject();
  cJSON *items = backups_json();
  cJSON_AddItemToObject(data, "backups", items);
  cJSON_AddNumberToObject(data, "count",
                          static_cast<double>(cJSON_GetArraySize(items)));
  ok(res, data);
}

void list_logs(Request &, Response &res) {
  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "logs", logs_json());
  cJSON_AddItemToObject(data, "reports", reports_json());
  ok(res, data);
}

bool parse_positive(const std::string &text, long max_value, long *out) {
  if (text.empty())
    return false;
  for (const char c : text)
    if (c < '0' || c > '9')
      return false;
  char *end = nullptr;
  const long value = std::strtol(text.c_str(), &end, 10);
  if (end == text.c_str() || *end != '\0' || value < 1 || value > max_value)
    return false;
  *out = value;
  return true;
}

void get_log(Request &req, Response &res) {
  std::string name;
  if (!text_param(req, res, "name", &name, 128))
    return;
  std::string path;
  for (const LogDef &def : kLogDefs) {
    if (name == def.name) {
      path = def.path;
      break;
    }
  }
  if (path.empty()) {
    if (!report_file_name(name)) {
      fail(res, 404, "not_found", "No such log.");
      return;
    }
    path = std::string(kReportsDir) + "/" + name;
  }
  long lines = 200;
  if (const auto query = req.query.find("lines"); query != req.query.end()) {
    if (!parse_positive(query->second, 1000, &lines)) {
      fail(res, 400, "invalid_value", "lines is 1 to 1000.");
      return;
    }
  }
  long bytes = static_cast<long>(kMaxLogTailBytes);
  if (const auto query = req.query.find("bytes"); query != req.query.end()) {
    if (!parse_positive(query->second, 262144, &bytes)) {
      fail(res, 400, "invalid_value", "bytes is 1 to 262144.");
      return;
    }
  }
  std::string raw;
  std::uint64_t size = 0;
  if (!read_file_tail(path, static_cast<std::size_t>(bytes), &raw, &size)) {
    fail(res, 404, "not_found", "This log does not exist yet.");
    return;
  }
  const std::string text = tail_text(raw, static_cast<std::size_t>(lines), 0);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "name", name.c_str());
  cJSON_AddNumberToObject(data, "size", static_cast<double>(size));
  cJSON_AddStringToObject(data, "text",
                          sanitize_text(text).c_str());
  ok(res, data);
}

} // namespace

void register_apex_diag() {
  route(Method::Get, "/api/v1/apex/diag", Authed, get_overview);
  route(Method::Get, "/api/v1/apex/diag/boot", Authed, get_boot);
  route(Method::Post, "/api/v1/apex/diag/boot/clear", Authed | Mutating,
        clear_boot);
  route(Method::Get, "/api/v1/apex/diag/backups", Authed, list_backups);
  route(Method::Post, "/api/v1/apex/diag/backup", Authed | Mutating,
        create_backup_route);
  route(Method::Post, "/api/v1/apex/diag/restore", Authed | Mutating,
        restore_backup_route);
  route(Method::Get, "/api/v1/apex/diag/logs", Authed, list_logs);
  route(Method::Get, "/api/v1/apex/diag/logs/{name}", Authed, get_log);
}

} // namespace web::api
