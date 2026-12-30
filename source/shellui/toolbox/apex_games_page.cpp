/* Project ApexHEN — Game Settings Toolbox page (ShellUI).
 *
 * Shows the per-game entries written by the util game hook and Connect API
 * (/data/apex/game_settings.tsv): playtime, launch count, the per-game 120 Hz
 * switch and the reset-stats action, plus the last 120 Hz hook result
 * (/data/apex/last_120hz.txt). */
#include "aniketos_shell/toolbox/apex_games_page.hpp"

#include "apex/games/game_settings.hpp"
#include "hooked_funcs.hpp"
#include "onpress.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"

#include <aniketos/distribution.h>
#include <aniketos/ipc_client.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr const char *kSettingsPath = "/data/apex/game_settings.tsv";
constexpr const char *kLast120Path = "/data/apex/last_120hz.txt";
constexpr const char *kTogglePrefix = "id_apex_g120_";
constexpr const char *kResetPrefix = "id_apex_greset_";
constexpr const char *kGroupPrefix = "id_apex_ggroup_";
constexpr const char *kIconGame =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_game.png";

/* ShellUI has its own view of the file system: /data is /user/data there. */
std::string shellui_path(std::string_view path) {
  constexpr std::string_view kData = "/data/";
  constexpr std::string_view kUser = "/user/data/";
  if (path.starts_with(kData))
    return std::string(kUser) + std::string(path.substr(kData.size()));
  return std::string(path);
}

const std::string &settings_path() {
  static const std::string value = shellui_path(kSettingsPath);
  return value;
}

const std::string &last120_path() {
  static const std::string value = shellui_path(kLast120Path);
  return value;
}

apex::games::GameSettingsStore load_store() {
  apex::games::GameSettingsStore store;
  (void)apex::games::load_game_settings(settings_path().c_str(), &store);
  return store;
}

bool save_store(const apex::games::GameSettingsStore &store) {
  return apex::games::save_game_settings(settings_path().c_str(), store);
}

std::string read_text_file(const char *path) {
  FILE *file = std::fopen(path, "r");
  if (!file)
    return {};
  std::string text;
  char buffer[2048];
  std::size_t got = 0;
  while ((got = std::fread(buffer, 1, sizeof(buffer), file)) > 0)
    text.append(buffer, got);
  std::fclose(file);
  return text;
}

struct Last120 {
  bool present = false;
  std::string title_id;
  std::string state;
  std::string message;
};

Last120 read_last_120() {
  Last120 last;
  const std::string text = read_text_file(last120_path().c_str());
  if (text.empty())
    return last;
  last.present = true;
  std::size_t start = 0;
  while (start < text.size()) {
    std::size_t end = text.find('\n', start);
    if (end == std::string::npos)
      end = text.size();
    const std::string line = text.substr(start, end - start);
    start = end + 1;
    const std::size_t eq = line.find('=');
    if (eq == std::string::npos)
      continue;
    const std::string key = line.substr(0, eq);
    const std::string value = line.substr(eq + 1);
    if (key == "title_id")
      last.title_id = value;
    else if (key == "state")
      last.state = value;
    else if (key == "message")
      last.message = value;
  }
  return last;
}

std::string uppercase_ascii(std::string value) {
  for (char &c : value)
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return value;
}

std::string hz_state_text(const Last120 &last) {
  if (!last.present)
    return toolbox_i18n::tr("apex_games.hz_none");
  const char *key = "apex_games.hz_pending";
  if (last.state == "on")
    key = "apex_games.hz_on";
  else if (last.state == "display-unsupported")
    key = "apex_games.hz_display";
  else if (last.state == "game-unsupported")
    key = "apex_games.hz_game";
  else if (last.state == "failed" || last.state == "exited")
    key = "apex_games.hz_failed";
  std::string detail = toolbox_i18n::tr(key);
  if ((last.state == "failed" || last.state == "exited") &&
      !last.message.empty())
    detail += " (" + last.message + ")";
  return toolbox_i18n::format("apex_games.hz_last_fmt",
                              last.title_id.empty() ? "-" : last.title_id.c_str(),
                              detail.c_str());
}

std::string game_title(const apex::games::GameSettings &entry) {
  if (!entry.name.empty())
    return entry.name + " (" + entry.title_id + ")";
  return entry.title_id;
}

std::string stats_text(const apex::games::GameSettings &entry) {
  return toolbox_i18n::format(
      "apex_games.stats_fmt",
      apex::games::format_playtime(entry.playtime_seconds).c_str(),
      static_cast<int>(entry.launches));
}

template <typename GroupType>
void append_game_rows(GroupType &group,
                      const apex::games::GameSettings &entry) {
  group.toggle(std::string(kTogglePrefix) + entry.title_id,
               toolbox_i18n::tr("apex_games.hz_toggle"), entry.allow_120hz,
               toolbox_i18n::tr("apex_games.hz_toggle.sub"));
  if (!entry.plugin_profile.empty())
    group.label("id_apex_gprof_" + entry.title_id,
                toolbox_i18n::format("apex_games.profile_fmt",
                                     entry.plugin_profile.c_str()),
                ps5ui::Style::Left);
  group.button(std::string(kResetPrefix) + entry.title_id,
               toolbox_i18n::tr("apex_games.reset"),
               toolbox_i18n::tr("apex_games.reset.sub"), std::nullopt,
               kIconGame, ps5ui::Style::None,
               toolbox_i18n::tr("apex_games.reset.confirm"),
               toolbox_i18n::confirm_phrase());
}

bool page_model(ps5ui::Node &model) {
  const apex::games::GameSettingsStore store = load_store();
  ps5ui::Page page("id_apex_games_page",
                   toolbox_i18n::tr("apex_games.title"));
  page.root_restorable(false);

  std::string running_tid;
  int app_id = -1;
  const bool game_open =
      Get_Running_App_TID(running_tid, app_id) && !running_tid.empty();
  if (game_open)
    running_tid = uppercase_ascii(running_tid);

  if (store.entries.empty()) {
    page.label("id_apex_games_empty",
               toolbox_i18n::tr("apex_games.empty"),
               ps5ui::Style::Center);
    page.label("id_apex_games_dir",
               toolbox_i18n::format("apex_games.dir_fmt", kSettingsPath),
               ps5ui::Style::Center);
    page.label("id_apex_games_hz", hz_state_text(read_last_120()),
               ps5ui::Style::Center);
    model = page.root();
    return true;
  }

  uint64_t total_seconds = 0;
  for (const apex::games::GameSettings &entry : store.entries)
    total_seconds += entry.playtime_seconds;
  page.label("id_apex_games_summary",
             toolbox_i18n::format(
                 "apex_games.summary_fmt",
                 static_cast<int>(store.entries.size()),
                 apex::games::format_playtime(total_seconds).c_str()),
             ps5ui::Style::Center);

  const std::vector<const apex::games::GameSettings *> order =
      apex::games::sorted_for_display(store);
  for (const apex::games::GameSettings *item : order) {
    const apex::games::GameSettings entry = *item;
    std::string title = game_title(entry);
    if (game_open && entry.title_id == running_tid)
      title = "★ " + title;
    page.group(
        std::string(kGroupPrefix) + entry.title_id, title,
        [entry](ps5ui::Group &group) { append_game_rows(group, entry); },
        stats_text(entry), kIconGame);
  }

  page.label("id_apex_games_hz", hz_state_text(read_last_120()),
             ps5ui::Style::Center);
  page.label("id_apex_games_hint", toolbox_i18n::tr("apex_games.hint"),
             ps5ui::Style::Center);

  model = page.root();
  return true;
}

OnPressResult handle_toggle(OnPressContext &ctx) {
  ctx.dirty = false;
  const std::string tid =
      uppercase_ascii(ctx.id.substr(std::string_view(kTogglePrefix).size()));
  const bool enabled = value_as_int(ctx) != 0;
  apex::games::GameSettingsStore store = load_store();
  apex::games::GameSettings &entry = store.upsert(tid);
  entry.allow_120hz = enabled;
  if (!save_store(store)) {
    notify("%s", toolbox_i18n::tr("apex_games.save_failed"));
    return OnPressResult::Consumed;
  }
  notify("%s", toolbox_i18n::tr(enabled ? "apex_games.notify_on"
                                        : "apex_games.notify_off"));
  aniketos::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult handle_reset(OnPressContext &ctx) {
  ctx.dirty = false;
  const std::string tid =
      uppercase_ascii(ctx.id.substr(std::string_view(kResetPrefix).size()));
  apex::games::GameSettingsStore store = load_store();
  if (store.find(tid) == nullptr) {
    notify("%s", toolbox_i18n::tr("apex_games.reset_none"));
    return OnPressResult::Consumed;
  }
  apex::games::reset_stats(&store, tid);
  if (!save_store(store)) {
    notify("%s", toolbox_i18n::tr("apex_games.save_failed"));
    return OnPressResult::Consumed;
  }
  notify("%s", toolbox_i18n::tr("apex_games.notify_reset"));
  aniketos::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

const OnPressPrefixEntry kPrefix[] = {
    {kTogglePrefix, handle_toggle},
    {kResetPrefix, handle_reset},
};

} // namespace

const OnPressPrefixEntry *onpress_apex_games_prefix(size_t *count) {
  *count = sizeof(kPrefix) / sizeof(kPrefix[0]);
  return kPrefix;
}

namespace ApexGamesPage {

void GenerateXml(std::string &xml) {
  ps5ui::Node model;
  page_model(model);
  xml = aniketos::shellui::settings::publish(model, page_model);
}

} // namespace ApexGamesPage
