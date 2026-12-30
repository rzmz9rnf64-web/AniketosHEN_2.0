/* Project ApexHEN - Diagnostics Toolbox page (ShellUI).
 *
 * Shows the HEN boot state (.boot_state) with a button to clear an
 * unfinished-start (safe mode) marker, config backups in /data/apex/diag/backups
 * with a "back up now" and per-backup restore action, and the HEN crash logs /
 * boot-unfinished reports sitting in /data/AniketosHEN_2.0/reports. */
#include "aniketos_shell/toolbox/apex_diag_page.hpp"

#include "apex/diag/backup.hpp"
#include "apex/diag/boot_state.hpp"
#include "apex/diag/logs.hpp"
#include "hooked_funcs.hpp"
#include "onpress.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"

#include <aniketos/boot_safety.h>
#include <aniketos/distribution.h>
#include <aniketos/ipc_client.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <dirent.h>
#include <functional>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <vector>

namespace {

constexpr const char *kBackupRoot = "/data/apex/diag/backups";
constexpr const char *kReportsDir = ANIKETOS_DIST_DATA_ROOT "/reports";
constexpr const char *kKstuffLog = "/data/kstuff_p3.log";
constexpr const char *kBackupId = "id_apex_dbackup";
constexpr const char *kClearId = "id_apex_dclear";
constexpr const char *kRestorePrefix = "id_apex_drestore_";
constexpr const char *kIconDiag =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_debug.png";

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

/* ShellUI has its own view of the file system: /data is /user/data there. */
std::string shellui_path(std::string_view path) {
  constexpr std::string_view kData = "/data/";
  constexpr std::string_view kUser = "/user/data/";
  if (path.size() >= kData.size() && path.compare(0, kData.size(), kData) == 0)
    return std::string(kUser) + std::string(path.substr(kData.size()));
  return std::string(path);
}

struct DiagPaths {
  std::string backup_root;
  std::string boot_state;
  std::string reports_dir;
  std::string session_a;
  std::string session_b;
};

const DiagPaths &paths() {
  static const DiagPaths value = {
      shellui_path(kBackupRoot),
      shellui_path(ANIKETOS_BOOT_STATE_PATH),
      shellui_path(kReportsDir),
      ANIKETOS_BOOT_SESSION_PATH,
      shellui_path(ANIKETOS_BOOT_SESSION_PATH),
  };
  return value;
}

bool file_exists(const std::string &path) {
  struct stat st {};
  return stat(path.c_str(), &st) == 0;
}

std::vector<BackupItemSpec> backup_items_shellui() {
  std::vector<BackupItemSpec> items = {
      {"hen_config", ANIKETOS_DIST_CONFIG_PATH},
      {"plugins_ini", ANIKETOS_DIST_DATA_ROOT "/plugins.ini"},
      {"pldmgr_autoload", "/data/pldmgr/autoload.txt"},
      {"pldmgr_config", "/data/pldmgr/pldmgr_config.txt"},
      {"apex_game_settings", "/data/apex/game_settings.tsv"},
      {"apex_patches_state", "/data/apex/patches_state.tsv"},
      {"home_tabs", ANIKETOS_DIST_DATA_ROOT "/home_tabs.json"},
  };
  for (BackupItemSpec &item : items)
    item.source = shellui_path(item.source);
  return items;
}

BootState load_boot_state() {
  std::string text;
  if (!read_file_head(paths().boot_state, 4096, &text, nullptr))
    return BootState{};
  return parse_boot_state(text);
}

bool write_boot_cleared(const BootState &state) {
  const std::string text = format_boot_state_cleared(state);
  FILE *file = std::fopen(paths().boot_state.c_str(), "wb");
  if (!file)
    return false;
  const std::size_t wrote = std::fwrite(text.data(), 1, text.size(), file);
  const int closed = std::fclose(file);
  return wrote == text.size() && closed == 0;
}

bool session_present() {
  return file_exists(paths().session_a) || file_exists(paths().session_b);
}

std::string format_size(std::uint64_t bytes) {
  char buffer[48];
  if (bytes >= 1024ull * 1024ull)
    std::snprintf(buffer, sizeof(buffer), "%.1f MB",
                  static_cast<double>(bytes) / (1024.0 * 1024.0));
  else if (bytes >= 1024ull)
    std::snprintf(buffer, sizeof(buffer), "%.1f KB",
                  static_cast<double>(bytes) / 1024.0);
  else
    std::snprintf(buffer, sizeof(buffer), "%llu B",
                  static_cast<unsigned long long>(bytes));
  return buffer;
}

struct ReportRow {
  std::string file;
  std::string kind;
  std::string build;
  std::string body;
};

std::vector<ReportRow> list_reports() {
  std::vector<ReportRow> rows;
  DIR *dir = opendir(paths().reports_dir.c_str());
  if (!dir)
    return rows;
  std::vector<std::string> names;
  while (const struct dirent *entry = readdir(dir)) {
    const std::string name = entry->d_name;
    if (name.size() > 4 && name.compare(name.size() - 4, 4, ".txt") == 0 &&
        name != "." && name != "..")
      names.push_back(name);
  }
  closedir(dir);
  std::sort(names.begin(), names.end(), std::greater<std::string>());
  for (const std::string &name : names) {
    if (rows.size() >= 3)
      break;
    const std::string path = paths().reports_dir + "/" + name;
    std::string head;
    if (!read_file_head(path, 2048, &head, nullptr))
      continue;
    const ReportInfo info = parse_report(head);
    ReportRow row;
    row.file = name;
    row.kind = info.kind;
    row.build = info.build;
    row.body = info.body;
    if (row.body.size() > 220)
      row.body.resize(220);
    for (char &c : row.body) {
      const unsigned char u = static_cast<unsigned char>(c);
      if (c != '\n' && c != ' ' && (u < 0x20 || u >= 0x7f))
        c = ' ';
    }
    rows.push_back(row);
  }
  return rows;
}

std::string default_backup_name() {
  const std::time_t now = std::time(nullptr);
  std::tm tm_value{};
  gmtime_r(&now, &tm_value);
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%04d%02d%02d-%02d%02d%02d",
                tm_value.tm_year + 1900, tm_value.tm_mon + 1, tm_value.tm_mday,
                tm_value.tm_hour, tm_value.tm_min, tm_value.tm_sec);
  return std::string(buffer);
}

std::string unique_backup_name(const std::string &root) {
  const std::string base = default_backup_name();
  if (!file_exists(root + "/" + base + "/manifest.tsv"))
    return base;
  for (int suffix = 2; suffix < 100; ++suffix) {
    const std::string candidate = base + "-" + std::to_string(suffix);
    if (!file_exists(root + "/" + candidate + "/manifest.tsv"))
      return candidate;
  }
  return base;
}

struct LogRow {
  std::string name;
  bool present = false;
  std::uint64_t size = 0;
};

std::vector<LogRow> list_log_rows() {
  std::vector<LogRow> rows;
  for (const LogDef &def : kLogDefs) {
    LogRow row;
    row.name = def.name;
    row.present = file_size_at(shellui_path(def.path), &row.size);
    rows.push_back(row);
  }
  return rows;
}

bool page_model(ps5ui::Node &model) {
  ps5ui::Page page("id_apex_diag_page", toolbox_i18n::tr("apex_diag.title"));
  page.root_restorable(false);

  const BootState state = load_boot_state();
  const NextBoot next = predict_boot(state, session_present());

  if (!state.present) {
    page.label("id_apex_dboot", toolbox_i18n::tr("apex_diag.boot_none"),
               ps5ui::Style::Center);
  } else {
    page.label("id_apex_dboot",
               toolbox_i18n::format(
                   "apex_diag.boot_fmt", boot_level_name(state.level),
                   state.phase.empty() ? "unknown" : state.phase.c_str()),
               ps5ui::Style::Center);
    if (!state.step.empty())
      page.label("id_apex_dstep",
                 toolbox_i18n::format("apex_diag.boot_step_fmt",
                                      state.step.c_str()),
                 ps5ui::Style::Center);
  }
  if (next.safe_mode)
    page.label("id_apex_dnext",
               toolbox_i18n::format("apex_diag.boot_safe_fmt",
                                    boot_level_name(next.level)),
               ps5ui::Style::Center);
  else
    page.label("id_apex_dnext", toolbox_i18n::tr("apex_diag.boot_ok"),
               ps5ui::Style::Center);

  page.button(kClearId, toolbox_i18n::tr("apex_diag.clear"),
              toolbox_i18n::tr("apex_diag.clear.sub"), std::nullopt, kIconDiag,
              ps5ui::Style::None, toolbox_i18n::tr("apex_diag.clear.confirm"),
              toolbox_i18n::confirm_phrase());

  const std::vector<std::string> backups =
      list_backup_names(paths().backup_root);
  page.group(
      "id_apex_dgroup_backup", toolbox_i18n::tr("apex_diag.backup_group"),
      [backups](ps5ui::Group &group) {
        group.button(kBackupId, toolbox_i18n::tr("apex_diag.backup"),
                     toolbox_i18n::tr("apex_diag.backup.sub"), std::nullopt,
                     kIconDiag, ps5ui::Style::None);
        if (backups.empty()) {
          group.label("id_apex_dbackup_none",
                      toolbox_i18n::tr("apex_diag.backups_none"),
                      ps5ui::Style::Left);
          return;
        }
        const std::size_t shown = backups.size() < 3 ? backups.size() : 3;
        for (std::size_t i = 0; i < shown; ++i) {
          group.button(std::string(kRestorePrefix) + backups[i],
                       toolbox_i18n::format("apex_diag.restore_fmt",
                                            backups[i].c_str()),
                       toolbox_i18n::tr("apex_diag.restore.sub"), std::nullopt,
                       kIconDiag, ps5ui::Style::None,
                       toolbox_i18n::tr("apex_diag.restore.confirm"),
                       toolbox_i18n::confirm_phrase());
        }
      },
      backups.empty()
          ? toolbox_i18n::tr("apex_diag.backups_none")
          : toolbox_i18n::format("apex_diag.backups_fmt",
                                 static_cast<int>(backups.size()),
                                 backups.front().c_str()),
      kIconDiag);

  const std::vector<LogRow> logs = list_log_rows();
  const std::vector<ReportRow> reports = list_reports();
  page.group(
      "id_apex_dgroup_logs", toolbox_i18n::tr("apex_diag.logs_group"),
      [logs, reports](ps5ui::Group &group) {
        for (const LogRow &row : logs) {
          const std::string text =
              row.present
                  ? toolbox_i18n::format("apex_diag.log_line_fmt",
                                         row.name.c_str(),
                                         format_size(row.size).c_str())
                  : toolbox_i18n::format("apex_diag.log_missing_fmt",
                                         row.name.c_str());
          group.label("id_apex_dlog_" + row.name, text, ps5ui::Style::Left);
        }
        if (reports.empty()) {
          group.label("id_apex_drep_none",
                      toolbox_i18n::tr("apex_diag.report_none"),
                      ps5ui::Style::Left);
          return;
        }
        for (std::size_t i = 0; i < reports.size(); ++i) {
          std::string text = toolbox_i18n::format(
              "apex_diag.report_line_fmt", reports[i].file.c_str(),
              reports[i].kind.empty() ? "report" : reports[i].kind.c_str());
          if (!reports[i].body.empty())
            text += " — " + reports[i].body.substr(
                                0, reports[i].body.find('\n') == std::string::npos
                                       ? reports[i].body.size()
                                       : reports[i].body.find('\n'));
          group.label("id_apex_drep_" + std::to_string(i), text,
                      ps5ui::Style::Left);
        }
      },
      toolbox_i18n::format("apex_diag.logs_fmt", static_cast<int>(logs.size()),
                           static_cast<int>(reports.size())),
      kIconDiag);

  page.label("id_apex_dhint", toolbox_i18n::tr("apex_diag.hint"),
             ps5ui::Style::Center);

  model = page.root();
  return true;
}

OnPressResult handle_backup(OnPressContext &ctx) {
  ctx.dirty = false;
  const std::string root = paths().backup_root;
  const std::string name = unique_backup_name(root);
  BackupManifest manifest;
  if (!create_backup(root, name, static_cast<long long>(std::time(nullptr)),
                     backup_items_shellui(), &manifest)) {
    notify("%s", toolbox_i18n::tr("apex_diag.backup_failed"));
    return OnPressResult::Consumed;
  }
  int present = 0;
  for (const BackupEntry &entry : manifest.entries)
    if (entry.present)
      ++present;
  notify("%s", toolbox_i18n::format("apex_diag.backup_done_fmt", present,
                                    name.c_str())
                   .c_str());
  aniketos::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult handle_restore(OnPressContext &ctx) {
  ctx.dirty = false;
  const std::string name =
      ctx.id.substr(std::string_view(kRestorePrefix).size());
  int restored = 0;
  int skipped = 0;
  if (!valid_backup_name(name) ||
      !restore_backup(paths().backup_root, name, backup_items_shellui(),
                      &restored, &skipped) ||
      restored == 0) {
    notify("%s", toolbox_i18n::tr("apex_diag.restore_failed"));
    return OnPressResult::Consumed;
  }
  notify("%s", toolbox_i18n::format("apex_diag.restored_fmt", restored, skipped)
                   .c_str());
  aniketos::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult handle_clear(OnPressContext &ctx) {
  ctx.dirty = false;
  const BootState state = load_boot_state();
  if (!write_boot_cleared(state)) {
    notify("%s", toolbox_i18n::tr("apex_diag.clear_failed"));
    return OnPressResult::Consumed;
  }
  notify("%s", toolbox_i18n::tr("apex_diag.cleared"));
  aniketos::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

const OnPressPrefixEntry kPrefix[] = {
    {kBackupId, handle_backup},
    {kClearId, handle_clear},
    {kRestorePrefix, handle_restore},
};

} // namespace

const OnPressPrefixEntry *onpress_apex_diag_prefix(size_t *count) {
  *count = sizeof(kPrefix) / sizeof(kPrefix[0]);
  return kPrefix;
}

namespace ApexDiagPage {

void GenerateXml(std::string &xml) {
  ps5ui::Node model;
  page_model(model);
  xml = aniketos::shellui::settings::publish(model, page_model);
}

} // namespace ApexDiagPage
