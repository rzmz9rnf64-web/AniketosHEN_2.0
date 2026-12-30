/* Project ApexHEN - config backup / restore implementation. */
#include "apex/diag/backup.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif

namespace {

constexpr const char *kManifestName = "manifest.tsv";

bool make_dir(const std::string &path) {
  if (path.empty())
    return false;
#ifdef _WIN32
  return _mkdir(path.c_str()) == 0;
#else
  return mkdir(path.c_str(), 0777) == 0;
#endif
}

bool make_dirs(const std::string &path) {
  if (path.empty())
    return false;
  struct stat st {};
  if (stat(path.c_str(), &st) == 0)
    return S_ISDIR(st.st_mode);
  std::string current;
  std::size_t start = 0;
  if (path[0] == '/') {
    current = "/";
    start = 1;
  }
  while (start <= path.size()) {
    std::size_t slash = path.find('/', start);
    const std::string part = slash == std::string::npos
                                 ? path.substr(start)
                                 : path.substr(start, slash - start);
    if (!part.empty()) {
      if (!current.empty() && current.back() != '/')
        current += '/';
      current += part;
      if (stat(current.c_str(), &st) != 0 && !make_dir(current))
        return false;
    }
    if (slash == std::string::npos)
      break;
    start = slash + 1;
  }
  return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool regular_file_size(const std::string &path, std::uint64_t *size) {
  struct stat st {};
  if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
    return false;
  if (size != nullptr)
    *size = static_cast<std::uint64_t>(st.st_size);
  return true;
}

bool copy_file(const std::string &from, const std::string &to) {
  FILE *in = std::fopen(from.c_str(), "rb");
  if (!in)
    return false;
  FILE *out = std::fopen(to.c_str(), "wb");
  if (!out) {
    std::fclose(in);
    return false;
  }
  bool ok = true;
  char buffer[65536];
  std::size_t got = 0;
  while ((got = std::fread(buffer, 1, sizeof(buffer), in)) > 0) {
    if (std::fwrite(buffer, 1, got, out) != got) {
      ok = false;
      break;
    }
  }
  if (std::ferror(in))
    ok = false;
  if (std::fclose(out) != 0)
    ok = false;
  std::fclose(in);
  return ok;
}

bool write_text(const std::string &path, const std::string &text) {
  FILE *file = std::fopen(path.c_str(), "wb");
  if (!file)
    return false;
  const std::size_t wrote =
      text.empty() ? 0 : std::fwrite(text.data(), 1, text.size(), file);
  const bool ok = wrote == text.size();
  if (std::fclose(file) != 0)
    return false;
  return ok;
}

bool read_text(const std::string &path, std::string *out) {
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file)
    return false;
  std::string text;
  char buffer[4096];
  std::size_t got = 0;
  while ((got = std::fread(buffer, 1, sizeof(buffer), file)) > 0)
    text.append(buffer, got);
  std::fclose(file);
  *out = std::move(text);
  return true;
}

std::string backup_dir(const std::string &root, const std::string &name) {
  if (root.empty())
    return name;
  if (root.back() == '/')
    return root + name;
  return root + "/" + name;
}

std::uint64_t parse_u64(std::string_view text) {
  if (text.empty())
    return 0;
  std::uint64_t value = 0;
  for (const char c : text) {
    if (c < '0' || c > '9')
      return 0;
    value = value * 10 + static_cast<std::uint64_t>(c - '0');
  }
  return value;
}

std::vector<std::string> split_tabs(const std::string &line) {
  std::vector<std::string> cols;
  std::size_t start = 0;
  for (;;) {
    const std::size_t pos = line.find('\t', start);
    if (pos == std::string::npos) {
      cols.push_back(line.substr(start));
      break;
    }
    cols.push_back(line.substr(start, pos - start));
    start = pos + 1;
  }
  return cols;
}

} // namespace

bool valid_backup_name(std::string_view name) {
  if (name.empty() || name.size() > 64)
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
  return true;
}

std::string backup_manifest_text(const BackupManifest &manifest) {
  std::string out = "# apexhen diag backup v1\n";
  out += "name=" + manifest.name + "\n";
  out += "created=" + std::to_string(manifest.created_unix) + "\n";
  for (const BackupEntry &entry : manifest.entries) {
    out += "item=" + entry.key + "\t";
    out += entry.present ? "1" : "0";
    out += "\t" + std::to_string(entry.size) + "\n";
  }
  return out;
}

bool parse_backup_manifest(std::string_view text, BackupManifest *out) {
  if (out == nullptr)
    return false;
  BackupManifest manifest;
  std::size_t start = 0;
  while (start < text.size()) {
    std::size_t pos = text.find('\n', start);
    std::string line = pos == std::string_view::npos
                           ? std::string(text.substr(start))
                           : std::string(text.substr(start, pos - start));
    start = pos == std::string_view::npos ? text.size() : pos + 1;
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (line.empty() || line[0] == '#')
      continue;
    if (line.rfind("name=", 0) == 0) {
      manifest.name = line.substr(5);
    } else if (line.rfind("created=", 0) == 0) {
      const std::string value = line.substr(8);
      char *end = nullptr;
      const long long created = std::strtoll(value.c_str(), &end, 10);
      manifest.created_unix = end != value.c_str() && *end == '\0' ? created : 0;
    } else if (line.rfind("item=", 0) == 0) {
      const std::vector<std::string> cols = split_tabs(line.substr(5));
      if (cols.size() < 3)
        continue;
      BackupEntry entry;
      entry.key = cols[0];
      if (entry.key.empty())
        continue;
      entry.present = cols[1] == "1" || cols[1] == "true";
      entry.size = parse_u64(cols[2]);
      manifest.entries.push_back(entry);
    }
  }
  *out = std::move(manifest);
  return true;
}

bool create_backup(const std::string &backup_root, const std::string &name,
                   long long created_unix,
                   const std::vector<BackupItemSpec> &items,
                   BackupManifest *out) {
  if (!valid_backup_name(name))
    return false;
  const std::string dir = backup_dir(backup_root, name);
  if (!make_dirs(dir))
    return false;
  BackupManifest manifest;
  manifest.name = name;
  manifest.created_unix = created_unix;
  for (const BackupItemSpec &spec : items) {
    if (!valid_backup_name(spec.key)) {
      BackupEntry entry;
      entry.key = spec.key;
      manifest.entries.push_back(entry);
      continue;
    }
    BackupEntry entry;
    entry.key = spec.key;
    std::uint64_t size = 0;
    if (regular_file_size(spec.source, &size) &&
        copy_file(spec.source, backup_dir(dir, spec.key))) {
      entry.present = true;
      entry.size = size;
    }
    manifest.entries.push_back(entry);
  }
  if (!write_text(backup_dir(dir, kManifestName), backup_manifest_text(manifest)))
    return false;
  if (out != nullptr)
    *out = manifest;
  return true;
}

bool restore_backup(const std::string &backup_root, const std::string &name,
                    const std::vector<BackupItemSpec> &items,
                    int *restored_count, int *skipped_count) {
  if (restored_count != nullptr)
    *restored_count = 0;
  if (skipped_count != nullptr)
    *skipped_count = 0;
  if (!valid_backup_name(name))
    return false;
  const std::string dir = backup_dir(backup_root, name);
  BackupManifest manifest;
  if (!read_backup_manifest(backup_root, name, &manifest))
    return false;
  int restored = 0;
  int skipped = 0;
  for (const BackupItemSpec &spec : items) {
    if (!valid_backup_name(spec.key))
      continue;
    const BackupEntry *entry = nullptr;
    for (const BackupEntry &candidate : manifest.entries)
      if (candidate.key == spec.key) {
        entry = &candidate;
        break;
      }
    if (entry == nullptr || !entry->present) {
      ++skipped;
      continue;
    }
    const std::string from = backup_dir(dir, spec.key);
    const std::size_t slash = spec.source.rfind('/');
    if (slash != std::string::npos && slash > 0)
      (void)make_dirs(spec.source.substr(0, slash));
    if (copy_file(from, spec.source))
      ++restored;
    else
      ++skipped;
  }
  if (restored_count != nullptr)
    *restored_count = restored;
  if (skipped_count != nullptr)
    *skipped_count = skipped;
  return restored > 0;
}

bool read_backup_manifest(const std::string &backup_root,
                          const std::string &name, BackupManifest *out) {
  if (out == nullptr || !valid_backup_name(name))
    return false;
  const std::string dir = backup_dir(backup_root, name);
  std::string text;
  if (!read_text(backup_dir(dir, kManifestName), &text))
    return false;
  if (!parse_backup_manifest(text, out))
    return false;
  if (out->name.empty())
    out->name = name;
  return true;
}

std::vector<std::string> list_backup_names(const std::string &backup_root) {
  std::vector<std::string> names;
#ifdef _WIN32
  WIN32_FIND_DATAA data;
  const std::string pattern = backup_dir(backup_root, "*");
  HANDLE handle = FindFirstFileA(pattern.c_str(), &data);
  if (handle == INVALID_HANDLE_VALUE)
    return names;
  do {
    if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
      continue;
    const std::string name = data.cFileName;
    if (name == "." || name == ".." || !valid_backup_name(name))
      continue;
    std::uint64_t size = 0;
    if (regular_file_size(backup_dir(backup_dir(backup_root, name), kManifestName),
                          &size))
      names.push_back(name);
  } while (FindNextFileA(handle, &data));
  FindClose(handle);
#else
  DIR *dir = opendir(backup_root.c_str());
  if (dir == nullptr)
    return names;
  while (const struct dirent *entry = readdir(dir)) {
    const std::string name = entry->d_name;
    if (name == "." || name == ".." || !valid_backup_name(name))
      continue;
    std::uint64_t size = 0;
    if (regular_file_size(backup_dir(backup_dir(backup_root, name), kManifestName),
                          &size))
      names.push_back(name);
  }
  closedir(dir);
#endif
  std::sort(names.begin(), names.end(), std::greater<std::string>());
  return names;
}
