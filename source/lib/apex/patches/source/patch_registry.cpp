/* Project ApexHEN — patch registry implementation. */
#include "apex/patches/patch_registry.hpp"

#include "apex/patches/patch_lines.hpp"

#include <sstream>

namespace apex::patches {
namespace {

bool lists_title(const PatchEntry &entry, const std::string &title_id) {
  for (const std::string &id : entry.title_ids)
    if (lowercase_ascii(id) == lowercase_ascii(title_id))
      return true;
  return false;
}

void validate_entry(const PatchEntry &entry, bool *valid, std::string *problem) {
  *valid = true;
  problem->clear();
  if (entry.lines.empty()) {
    *valid = false;
    *problem = "patch has no lines";
    return;
  }
  for (std::size_t i = 0; i < entry.lines.size(); ++i) {
    std::string error;
    if (!validate_line(entry.lines[i], error)) {
      *valid = false;
      *problem = "line " + std::to_string(i + 1) + ": " + error;
      return;
    }
  }
}

} // namespace

void PatchRegistry::clear() {
  entries_.clear();
  enabled_.clear();
}

void PatchRegistry::add_entries(const std::vector<PatchEntry> &entries) {
  for (const PatchEntry &entry : entries) {
    bool duplicate = false;
    for (const PatchEntry &seen : entries_) {
      if (seen.title == entry.title && seen.name == entry.name &&
          seen.app_ver == entry.app_ver && seen.app_elf == entry.app_elf &&
          seen.title_ids == entry.title_ids) {
        duplicate = true;
        break;
      }
    }
    if (!duplicate)
      entries_.push_back(entry);
  }
}

bool PatchRegistry::has_key(const std::string &key) const {
  if (key.empty())
    return false;
  for (const PatchEntry &entry : entries_)
    for (const std::string &id : entry.title_ids)
      if (patch_key(id, entry) == key)
        return true;
  return false;
}

std::string PatchRegistry::title_for_key(const std::string &key) const {
  for (const PatchEntry &entry : entries_)
    for (const std::string &id : entry.title_ids)
      if (patch_key(id, entry) == key)
        return id;
  return std::string();
}

bool PatchRegistry::set_enabled(const std::string &key, bool enabled) {
  if (!has_key(key))
    return false;
  auto it = enabled_.begin();
  while (it != enabled_.end()) {
    if (it->key == key) {
      if (!enabled)
        it = enabled_.erase(it);
      else
        ++it;
    } else {
      ++it;
    }
  }
  if (enabled)
    enabled_.push_back({title_for_key(key), key});
  return true;
}

bool PatchRegistry::is_enabled(const std::string &key) const {
  for (const EnabledEntry &entry : enabled_)
    if (entry.key == key)
      return true;
  return false;
}

std::size_t PatchRegistry::reset_title(const std::string &title_id) {
  const std::string want = lowercase_ascii(title_id);
  std::size_t removed = 0;
  auto it = enabled_.begin();
  while (it != enabled_.end()) {
    if (lowercase_ascii(it->title_id) == want) {
      it = enabled_.erase(it);
      ++removed;
    } else {
      ++it;
    }
  }
  return removed;
}

std::vector<std::string> PatchRegistry::enabled_keys() const {
  std::vector<std::string> keys;
  keys.reserve(enabled_.size());
  for (const EnabledEntry &entry : enabled_)
    keys.push_back(entry.key);
  return keys;
}

std::vector<PatchView> PatchRegistry::list_for_game(const GameInfo &game) const {
  std::vector<PatchView> views;
  const std::string title_id = trim_ascii(game.title_id);
  if (title_id.empty())
    return views;
  for (const PatchEntry &entry : entries_) {
    if (!lists_title(entry, title_id))
      continue;
    PatchView view;
    view.title_id = title_id;
    view.key = patch_key(title_id, entry);
    view.entry = entry;
    view.line_count = entry.lines.size();
    validate_entry(entry, &view.valid, &view.problem);
    if (!versions_compatible(entry.app_ver, game.app_ver)) {
      view.compatibility = Compatibility::VersionMismatch;
      view.compatible = false;
    } else if (!view.valid) {
      view.compatibility = Compatibility::Compatible;
      view.compatible = false;
    } else {
      view.compatibility = Compatibility::Compatible;
      view.compatible = true;
    }
    view.enabled = is_enabled(view.key) && view.compatible;
    views.push_back(std::move(view));
  }
  return views;
}

std::string PatchRegistry::serialize_state() const {
  std::string out;
  for (const EnabledEntry &entry : enabled_)
    out += entry.title_id + "\t" + entry.key + "\t1\n";
  return out;
}

void PatchRegistry::load_state(const std::string &text) {
  enabled_.clear();
  std::istringstream stream(text);
  std::string line;
  while (std::getline(stream, line)) {
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (line.empty() || line[0] == '#')
      continue;
    const std::size_t t1 = line.find('\t');
    if (t1 == std::string::npos)
      continue;
    const std::size_t t2 = line.find('\t', t1 + 1);
    if (t2 == std::string::npos)
      continue;
    const std::string tid = trim_ascii(line.substr(0, t1));
    const std::string key = trim_ascii(line.substr(t1 + 1, t2 - t1 - 1));
    const std::string flag = trim_ascii(line.substr(t2 + 1));
    if (tid.empty() || key.empty() || flag != "1")
      continue;
    if (!has_key(key))
      continue; // stale state from a removed patch file
    bool duplicate = false;
    for (const EnabledEntry &entry : enabled_)
      if (entry.key == key)
        duplicate = true;
    if (!duplicate)
      enabled_.push_back({tid, key});
  }
}

} // namespace apex::patches
