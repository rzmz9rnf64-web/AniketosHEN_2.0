/* Project ApexHEN — Game Patches Toolbox page (ShellUI).
 *
 * Lists the imported XML patch entries from the shared patch store, lets the
 * player switch each patch on or off for the running (or selected) game, and
 * shows the last launch result written by the util launch hook
 * (/data/apex/last_apply.txt). The Connect web UI (Game Patches tab) covers
 * the same store from a browser. */
#include "aniketos_shell/toolbox/apex_patches_page.hpp"

#include "apex/patches/patch_lines.hpp"
#include "apex/patches/patch_registry.hpp"
#include "apex/patches/patch_store.hpp"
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
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr const char *kPrimaryDir = "/data/apex/patches";
constexpr const char *kCompatDir = "/data/user/patches";
constexpr const char *kStatePath = "/data/apex/patches_state.tsv";
constexpr const char *kLastApplyPath = "/data/apex/last_apply.txt";
constexpr const char *kTogglePrefix = "id_apex_toggle_";
constexpr const char *kResetPrefix = "id_apex_reset_";
constexpr const char *kIconPatches =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_cheats.png";

/* ShellUI has its own view of the file system: /data is /user/data there,
 * so the shared /data/... paths must be aliased before opening them here. */
std::string shellui_path(std::string_view path) {
  constexpr std::string_view kData = "/data/";
  constexpr std::string_view kUser = "/user/data/";
  if (path.starts_with(kData))
    return std::string(kUser) + std::string(path.substr(kData.size()));
  return std::string(path);
}

const std::string &shellui_primary_dir() {
  static const std::string value = shellui_path(kPrimaryDir);
  return value;
}

const std::string &shellui_compat_dir() {
  static const std::string value = shellui_path(kCompatDir);
  return value;
}

const std::string &shellui_state_path() {
  static const std::string value = shellui_path(kStatePath);
  return value;
}

apex::patches::LoadedPatchStore load_store() {
  apex::patches::PatchStorePaths paths;
  paths.primary_dir = shellui_primary_dir().c_str();
  paths.compat_dir = shellui_compat_dir().c_str();
  paths.state_path = shellui_state_path().c_str();
  return apex::patches::load_patch_store(paths);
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

std::vector<std::string> split_keys(const std::string &value) {
  std::vector<std::string> keys;
  std::size_t start = 0;
  while (start < value.size()) {
    std::size_t comma = value.find(',', start);
    if (comma == std::string::npos)
      comma = value.size();
    if (comma > start)
      keys.push_back(value.substr(start, comma - start));
    start = comma + 1;
  }
  return keys;
}

struct LastApply {
  bool present = false;
  std::string stage;
  std::string title_id;
  std::string app_ver;
  std::string message;
  int ops_ok = 0;
  int ops_total = 0;
  std::vector<std::string> applied_keys;
  std::vector<std::string> failed_keys;
};

LastApply read_last_apply() {
  LastApply last;
  const std::string text = read_text_file(shellui_path(kLastApplyPath).c_str());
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
    if (key == "stage")
      last.stage = value;
    else if (key == "title_id")
      last.title_id = value;
    else if (key == "app_ver")
      last.app_ver = value;
    else if (key == "message")
      last.message = value;
    else if (key == "ops_ok")
      last.ops_ok = std::atoi(value.c_str());
    else if (key == "ops_total")
      last.ops_total = std::atoi(value.c_str());
    else if (key == "applied_keys")
      last.applied_keys = split_keys(value);
    else if (key == "failed_keys")
      last.failed_keys = split_keys(value);
  }
  return last;
}

std::string patch_display_name(const apex::patches::PatchEntry &entry) {
  if (!entry.name.empty())
    return entry.name;
  if (!entry.title.empty())
    return entry.title;
  return "patch";
}

std::string patch_name_for_key(const apex::patches::PatchRegistry &registry,
                               const std::string &key) {
  for (const apex::patches::PatchEntry &entry : registry.entries())
    if (apex::patches::patch_key(registry.title_for_key(key), entry) == key)
      return patch_display_name(entry);
  return key;
}

std::string join_names(const apex::patches::PatchRegistry &registry,
                       const std::vector<std::string> &keys) {
  std::string out;
  for (const std::string &key : keys) {
    if (!out.empty())
      out += ", ";
    out += patch_name_for_key(registry, key);
  }
  return out;
}

std::string view_subtitle(const apex::patches::PatchView &view) {
  std::string sub = toolbox_i18n::format(
      "apex_patches.lines_fmt", static_cast<int>(view.line_count));
  if (!view.entry.app_ver.empty())
    sub += " · " +
           toolbox_i18n::format("apex_patches.ver_fmt",
                                view.entry.app_ver.c_str());
  if (!view.entry.author.empty())
    sub += " · " +
           toolbox_i18n::format("apex_patches.by_fmt",
                                view.entry.author.c_str());
  return sub;
}

std::string last_apply_text(const apex::patches::PatchRegistry &registry,
                            const LastApply &last) {
  if (!last.present)
    return toolbox_i18n::tr("apex_patches.last_none");
  std::string detail;
  if (last.stage == "applied")
    detail = toolbox_i18n::format(
        "apex_patches.detail_applied_fmt",
        static_cast<int>(last.applied_keys.size()), last.ops_ok,
        last.ops_total);
  else if (last.stage == "failed")
    detail = toolbox_i18n::format(
        "apex_patches.detail_failed_fmt",
        static_cast<int>(last.failed_keys.size()), last.ops_ok,
        last.ops_total);
  else if (last.stage == "no-patches")
    detail = toolbox_i18n::tr("apex_patches.detail_none");
  else
    detail = last.stage;
  std::string text = toolbox_i18n::format(
      "apex_patches.last_fmt", last.title_id.empty() ? "-" : last.title_id.c_str(),
      last.app_ver.empty() ? "-" : last.app_ver.c_str(), detail.c_str());
  if (last.stage == "failed" && !last.message.empty())
    text += " (" + last.message + ")";
  if (!last.applied_keys.empty()) {
    const std::string names = join_names(registry, last.applied_keys);
    if (!names.empty())
      text += " · " + toolbox_i18n::format("apex_patches.last_names_fmt",
                                           names.c_str());
  }
  return text;
}

template <typename GroupType>
void append_patch_rows(GroupType &group,
                       const std::vector<apex::patches::PatchView> &views,
                       const std::string &title_id, bool show_reset) {
  bool any_enabled = false;
  for (const apex::patches::PatchView &view : views) {
    const std::string name = patch_display_name(view.entry);
    if (view.valid &&
        view.compatibility == apex::patches::Compatibility::Compatible) {
      group.toggle(std::string(kTogglePrefix) + view.key, name, view.enabled,
                   view_subtitle(view));
      if (view.enabled)
        any_enabled = true;
    } else if (!view.valid) {
      group.label("id_apex_info_" + view.key,
                  name + " — " + toolbox_i18n::format(
                                     "apex_patches.invalid_fmt",
                                     view.problem.c_str()),
                  ps5ui::Style::Left);
    } else {
      group.label("id_apex_info_" + view.key,
                  name + " — " + toolbox_i18n::format(
                                     "apex_patches.needs_ver_fmt",
                                     view.entry.app_ver.c_str()),
                  ps5ui::Style::Left);
    }
  }
  if (show_reset && any_enabled)
    group.button(std::string(kResetPrefix) + title_id,
                 toolbox_i18n::tr("apex_patches.reset"),
                 toolbox_i18n::tr("apex_patches.reset.sub"), std::nullopt,
                 kIconPatches, ps5ui::Style::None,
                 toolbox_i18n::tr("apex_patches.reset.confirm"),
                 toolbox_i18n::confirm_phrase());
}

std::string uppercase_ascii(std::string value) {
  for (char &c : value)
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return value;
}

bool page_model(ps5ui::Node &model) {
  const apex::patches::LoadedPatchStore store = load_store();
  ps5ui::Page page("id_apex_patches_page", toolbox_i18n::tr("apex_patches.title"));
  page.root_restorable(false);

  const std::size_t entry_count = store.registry.size();
  if (entry_count == 0) {
    page.label("id_apex_no_patches", toolbox_i18n::tr("apex_patches.empty"),
               ps5ui::Style::Center);
    page.label("id_apex_patch_dir",
               toolbox_i18n::format("apex_patches.dir_fmt", kPrimaryDir),
               ps5ui::Style::Center);
    model = page.root();
    return true;
  }

  page.label("id_apex_summary",
             toolbox_i18n::format("apex_patches.summary_fmt",
                                  static_cast<int>(store.files.size()),
                                  static_cast<int>(entry_count),
                                  static_cast<int>(
                                      store.registry.enabled_keys().size())),
             ps5ui::Style::Center);

  std::string running_tid;
  int app_id = -1;
  const bool game_open =
      Get_Running_App_TID(running_tid, app_id) && !running_tid.empty();
  std::string target_tid = game_open ? running_tid : g_ui.current_menu_tid;
  if (!target_tid.empty())
    target_tid = uppercase_ascii(target_tid);

  IPC_Client &client = IPC_Client::getInstance(true);
  if (!target_tid.empty()) {
    std::string target_ver;
    (void)client.GameVerFromTid(target_tid, target_ver);
    const apex::patches::GameInfo game{target_tid, "", target_ver};
    const std::vector<apex::patches::PatchView> views =
        store.registry.list_for_game(game);
    if (!views.empty()) {
      if (!game_open)
        page.label("id_apex_target_note",
                   toolbox_i18n::tr("apex_patches.note_not_open"),
                   ps5ui::Style::Center);
      page.label("id_apex_target",
                 toolbox_i18n::format(
                     "apex_patches.game_fmt", target_tid.c_str(),
                     target_ver.empty()
                         ? toolbox_i18n::tr("apex_patches.ver_unknown")
                         : target_ver.c_str()),
                 ps5ui::Style::Center);
      append_patch_rows(page, views, target_tid, true);
    } else {
      page.label("id_apex_target_none",
                 toolbox_i18n::format("apex_patches.target_none_fmt",
                                      target_tid.c_str()),
                 ps5ui::Style::Center);
    }
  }

  std::vector<std::string> other_tids;
  for (const apex::patches::PatchEntry &entry : store.registry.entries())
    for (const std::string &id : entry.title_ids) {
      const std::string tid = uppercase_ascii(id);
      if (tid == target_tid)
        continue;
      if (std::find(other_tids.begin(), other_tids.end(), tid) ==
          other_tids.end())
        other_tids.push_back(tid);
    }
  std::sort(other_tids.begin(), other_tids.end());
  for (const std::string &tid : other_tids) {
    std::string ver;
    (void)client.GameVerFromTid(tid, ver);
    const apex::patches::GameInfo game{tid, "", ver};
    const std::vector<apex::patches::PatchView> views =
        store.registry.list_for_game(game);
    if (views.empty())
      continue;
    page.group(
        "id_apex_group_" + tid,
        toolbox_i18n::format("apex_patches.game_fmt", tid.c_str(),
                             ver.empty()
                                 ? toolbox_i18n::tr("apex_patches.ver_unknown")
                                 : ver.c_str()),
        [&views, &tid](ps5ui::Group &group) {
          append_patch_rows(group, views, tid, true);
        },
        toolbox_i18n::format("apex_patches.group_sub_fmt",
                             static_cast<int>(views.size())),
        kIconPatches);
  }

  if (!store.issues.empty())
    page.label("id_apex_issues",
               toolbox_i18n::format("apex_patches.issues_fmt",
                                    static_cast<int>(store.issues.size()),
                                    store.issues[0].message.c_str()),
               ps5ui::Style::Center);

  const LastApply last = read_last_apply();
  page.label("id_apex_last", last_apply_text(store.registry, last),
             ps5ui::Style::Center);
  page.label("id_apex_hint", toolbox_i18n::tr("apex_patches.hint"),
             ps5ui::Style::Center);

  model = page.root();
  return true;
}

OnPressResult handle_toggle(OnPressContext &ctx) {
  ctx.dirty = false;
  const std::string key =
      ctx.id.substr(std::string_view(kTogglePrefix).size());
  const bool enabled = value_as_int(ctx);
  apex::patches::PatchRegistry registry = load_store().registry;
  if (!registry.set_enabled(key, enabled)) {
    notify("%s", toolbox_i18n::tr("apex_patches.unknown_key"));
    return OnPressResult::Consumed;
  }
  if (!apex::patches::save_patch_state(shellui_state_path().c_str(), registry)) {
    notify("%s", toolbox_i18n::tr("apex_patches.save_failed"));
    return OnPressResult::Consumed;
  }
  notify("%s", toolbox_i18n::tr(enabled ? "apex_patches.notify_on"
                                        : "apex_patches.notify_off"));
  aniketos::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult handle_reset(OnPressContext &ctx) {
  ctx.dirty = false;
  const std::string tid =
      ctx.id.substr(std::string_view(kResetPrefix).size());
  apex::patches::PatchRegistry registry = load_store().registry;
  const std::size_t removed = registry.reset_title(tid);
  if (removed == 0) {
    notify("%s", toolbox_i18n::tr("apex_patches.reset_none"));
    return OnPressResult::Consumed;
  }
  if (!apex::patches::save_patch_state(shellui_state_path().c_str(), registry)) {
    notify("%s", toolbox_i18n::tr("apex_patches.save_failed"));
    return OnPressResult::Consumed;
  }
  notify("%s", toolbox_i18n::format("apex_patches.reset_done_fmt",
                                    static_cast<int>(removed))
                   .c_str());
  aniketos::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

const OnPressPrefixEntry kPrefix[] = {
    {kTogglePrefix, handle_toggle},
    {kResetPrefix, handle_reset},
};

} // namespace

const OnPressPrefixEntry *onpress_apex_patches_prefix(size_t *count) {
  *count = sizeof(kPrefix) / sizeof(kPrefix[0]);
  return kPrefix;
}

namespace ApexPatchesPage {

void GenerateXml(std::string &xml) {
  ps5ui::Node model;
  page_model(model);
  xml = aniketos::shellui::settings::publish(model, page_model);
}

} // namespace ApexPatchesPage
