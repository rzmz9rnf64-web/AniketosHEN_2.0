/* Project ApexHEN - config backup / restore for HEN, payload manager and
 * ApexHEN settings. A backup is a folder under the backup root holding a copy
 * of each listed file plus a manifest.tsv describing what was present. */
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

struct BackupItemSpec {
  std::string key;    // safe file name inside the backup folder
  std::string source; // absolute path on the console
};

struct BackupEntry {
  std::string key;
  bool present = false;
  std::uint64_t size = 0;
};

struct BackupManifest {
  std::string name;
  long long created_unix = 0;
  std::vector<BackupEntry> entries;
};

bool valid_backup_name(std::string_view name);

std::string backup_manifest_text(const BackupManifest &manifest);
bool parse_backup_manifest(std::string_view text, BackupManifest *out);

bool create_backup(const std::string &backup_root, const std::string &name,
                   long long created_unix,
                   const std::vector<BackupItemSpec> &items,
                   BackupManifest *out);
bool restore_backup(const std::string &backup_root, const std::string &name,
                    const std::vector<BackupItemSpec> &items,
                    int *restored_count, int *skipped_count);
bool read_backup_manifest(const std::string &backup_root,
                          const std::string &name, BackupManifest *out);
std::vector<std::string> list_backup_names(const std::string &backup_root);
