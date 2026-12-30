/* Project ApexHEN — game patch manager core types.
 * Part of ApexHEN, an independent fork of AniketosHEN 2.1.3 (GPL-3.0-or-later).
 * The XML patch document format follows the public GoldHEN / ps-patch-system
 * schema so existing community patch files can be imported unchanged.
 */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace apex::patches {

struct PatchLine {
  std::string type;
  std::string address;
  std::string value;
  std::string offset;
  std::string size;
  std::string target;
};

struct PatchEntry {
  std::string key;
  std::string title;
  std::string name;
  std::string note;
  std::string author;
  std::string app_ver;
  std::string app_elf;
  std::string image_base;
  std::vector<std::string> title_ids;
  std::vector<PatchLine> lines;
  std::string source;
};

struct ParseIssue {
  std::string source;
  std::string message;
};

struct GameInfo {
  std::string title_id;
  std::string title;
  std::string app_ver;
};

enum class Compatibility {
  Compatible = 0,
  VersionMismatch = 1,
  TitleMismatch = 2,
};

inline const char *compatibility_name(Compatibility value) {
  switch (value) {
  case Compatibility::Compatible:
    return "compatible";
  case Compatibility::VersionMismatch:
    return "version_mismatch";
  case Compatibility::TitleMismatch:
    return "title_mismatch";
  }
  return "unknown";
}

} // namespace apex::patches
