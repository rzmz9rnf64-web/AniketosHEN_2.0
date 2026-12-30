/* Project ApexHEN — on-disk patch store implementation. */
#include "apex/patches/patch_store.hpp"

#include "apex/patches/patch_xml.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <dirent.h>
#include <string>
#include <utility>
#include <vector>

namespace apex::patches {
namespace {

bool ends_with_xml(const std::string &name) {
  if (name.size() < 4)
    return false;
  std::string tail = name.substr(name.size() - 4);
  for (char &c : tail)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return tail == ".xml";
}

void scan_dir(const char *dir_path, LoadedPatchStore *loaded) {
  DIR *dir = opendir(dir_path);
  if (dir == nullptr)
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
  std::sort(names.begin(), names.end());
  for (const std::string &name : names) {
    const std::string path = std::string(dir_path) + "/" + name;
    std::string text;
    if (!read_patch_text_file(path, &text)) {
      loaded->issues.push_back(
          {name, "file is unreadable or larger than 4 MiB"});
      continue;
    }
    loaded->files.push_back(path);
    const auto entries = parse_patch_xml(text, name, loaded->issues);
    loaded->registry.add_entries(entries);
  }
}

} // namespace

bool read_patch_text_file(const std::string &path, std::string *out) {
  if (out == nullptr)
    return false;
  FILE *file = std::fopen(path.c_str(), "rb");
  if (file == nullptr)
    return false;
  std::string data;
  char buffer[8192];
  for (;;) {
    const std::size_t got = std::fread(buffer, 1, sizeof(buffer), file);
    if (got == 0)
      break;
    data.append(buffer, got);
    if (data.size() > kMaxPatchFileSize) {
      std::fclose(file);
      return false;
    }
  }
  std::fclose(file);
  *out = std::move(data);
  return true;
}

LoadedPatchStore load_patch_store(const PatchStorePaths &paths) {
  LoadedPatchStore loaded;
  if (paths.primary_dir != nullptr)
    scan_dir(paths.primary_dir, &loaded);
  if (paths.compat_dir != nullptr)
    scan_dir(paths.compat_dir, &loaded);
  std::string state;
  if (paths.state_path != nullptr &&
      read_patch_text_file(paths.state_path, &state))
    loaded.registry.load_state(state);
  return loaded;
}

bool save_patch_state(const char *state_path, const PatchRegistry &registry) {
  if (state_path == nullptr)
    return false;
  const std::string data = registry.serialize_state();
  FILE *file = std::fopen(state_path, "wb");
  if (file == nullptr)
    return false;
  const bool ok = data.empty() ||
                  std::fwrite(data.data(), 1, data.size(), file) == data.size();
  std::fclose(file);
  return ok;
}

} // namespace apex::patches
