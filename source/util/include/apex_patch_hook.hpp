/* Project ApexHEN — game patch launch hook (util).
 *
 * Watches the running big app and, once per game launch, builds the launch
 * plan from the on-disk patch store, resolves the game module (plan.module,
 * default eboot.bin) and applies the plan through the cheat memory backend.
 * Status is served by GET /api/v1/apex/patches/status. */
#pragma once

#include "apex/patches/patch_plan.hpp"

#include <cstdint>
#include <string>
#include <vector>

struct ApexPatchHookStatus {
  bool running = false;     // watcher thread started
  bool has_session = false; // at least one launch was observed
  int pid = 0;
  std::string title_id;
  std::string app_ver;
  std::string module;
  uint64_t map_base = 0;
  uint64_t scan_size = 0;
  // idle | planning | no-patches | waiting-module | applied | failed | exited
  std::string stage = "idle";
  std::string message;
  std::vector<apex::patches::OpResult> results;
  std::vector<std::string> applied_keys;
  std::vector<std::string> failed_keys;
};

/* Starts the background watcher thread once; later calls are no-ops. */
void start_apex_patch_hook();

/* Copies the latest hook state. Returns false only when out is null. */
bool apex_patch_hook_snapshot(ApexPatchHookStatus *out);
