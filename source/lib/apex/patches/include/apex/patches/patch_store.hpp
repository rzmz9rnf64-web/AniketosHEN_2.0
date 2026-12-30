/* Project ApexHEN — on-disk patch store shared by the Connect API and the
 * util launch hook: loads *.xml patch documents from the patch folders,
 * applies the saved enable state, and writes the state file. Plain stdio
 * only, so the same code runs in util and in the host tests. */
#pragma once

#include "apex/patches/patch_registry.hpp"
#include "apex/patches/patch_types.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace apex::patches {

struct PatchStorePaths {
  const char *primary_dir = "/data/apex/patches";
  const char *compat_dir = "/data/user/patches";
  const char *state_path = "/data/apex/patches_state.tsv";
};

struct LoadedPatchStore {
  PatchRegistry registry;
  std::vector<ParseIssue> issues;
  std::vector<std::string> files;
};

constexpr std::size_t kMaxPatchFileSize = 4u * 1024u * 1024u;
constexpr std::size_t kMaxPatchFiles = 512;

/* Reads a whole text file up to kMaxPatchFileSize bytes. */
bool read_patch_text_file(const std::string &path, std::string *out);

/* Scans primary_dir then compat_dir for *.xml (non-recursive, sorted by
 * name) and loads the enable state from state_path when it exists. */
LoadedPatchStore load_patch_store(const PatchStorePaths &paths = {});

/* Writes registry.serialize_state() to state_path (its directory must
 * already exist). */
bool save_patch_state(const char *state_path, const PatchRegistry &registry);

} // namespace apex::patches
