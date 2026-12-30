/* Project ApexHEN — game patch launch hook implementation (util). */
#include "apex_patch_hook.hpp"

#include "apex/patches/patch_store.hpp"
#include "cheats/i_memory_backend.hpp"
#include "util_platform.h"

#include <aniketos/notify.h>

#include <cstdio>
#include <cstring>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr unsigned int kPollMicros = 250u * 1000u;
constexpr int kModuleWaitMicros = 20000 * 1000;
constexpr unsigned int kModuleRetryMicros = 500u * 1000u;
constexpr uint64_t kMaxScanLimit = 8ull * apex::patches::kDefaultScanLimit;

constexpr const char *kLastApplyDir = "/data/apex";
constexpr const char *kLastApplyPath = "/data/apex/last_apply.txt";

std::mutex g_hook_mu;
ApexPatchHookStatus g_hook_status;
int g_last_pid = 0;

std::string join_keys(const std::vector<std::string> &keys) {
  std::string out;
  for (const std::string &key : keys) {
    if (!out.empty())
      out.push_back(',');
    out += key;
  }
  return out;
}

/* Mirrors the last apply result to a small key=value file the ShellUI
 * Game Patches page reads (the hook state itself lives in util memory). */
void write_last_apply_file(const ApexPatchHookStatus &status) {
  (void)mkdir(kLastApplyDir, 0777);
  std::size_t ops_ok = 0;
  for (const auto &result : status.results)
    if (result.status == apex::patches::OpStatus::Applied)
      ++ops_ok;
  std::string message = status.message;
  for (char &c : message)
    if (c == '\n' || c == '\r')
      c = ' ';
  std::string text;
  text += "stage=" + status.stage + "\n";
  text += "title_id=" + status.title_id + "\n";
  text += "app_ver=" + status.app_ver + "\n";
  text += "module=" + status.module + "\n";
  text += "pid=" + std::to_string(status.pid) + "\n";
  text += "ops_ok=" + std::to_string(ops_ok) + "\n";
  text += "ops_total=" + std::to_string(status.results.size()) + "\n";
  text += "applied_keys=" + join_keys(status.applied_keys) + "\n";
  text += "failed_keys=" + join_keys(status.failed_keys) + "\n";
  text += "message=" + message + "\n";
  FILE *file = std::fopen(kLastApplyPath, "w");
  if (!file)
    return;
  std::fwrite(text.data(), 1, text.size(), file);
  std::fclose(file);
}

void publish_status(const ApexPatchHookStatus &status) {
  {
    std::lock_guard<std::mutex> lock(g_hook_mu);
    g_hook_status = status;
  }
  write_last_apply_file(status);
}

/* Adapts the cheat memory backend (kernel copyin/copyout) to PlanMemory. */
class BackendPlanMemory final : public apex::patches::PlanMemory {
public:
  BackendPlanMemory(aniketos::cheats::IMemoryBackend &backend, pid_t pid)
      : backend_(backend), pid_(pid) {}

  bool read(uint64_t address, void *buffer, std::size_t length) override {
    return backend_.read(pid_, address, buffer, length) >= 0;
  }
  bool write(uint64_t address, const void *buffer, std::size_t length) override {
    return backend_.write(pid_, address, buffer, length) >= 0;
  }

private:
  aniketos::cheats::IMemoryBackend &backend_;
  pid_t pid_;
};

/* Module map extent from the section table; falls back to the default scan
 * window when the loader only reported the image base (eboot fallback). */
uint64_t module_scan_size(const util_module_info_t &module, uint64_t map_base) {
  uint64_t end = 0;
  for (int i = 0; i < UTIL_MODULE_INFO_MAX_SECTIONS; ++i) {
    const util_module_section_t &section = module.sections[i];
    if (section.size == 0)
      continue;
    const uint64_t section_end = section.vaddr + section.size;
    if (section_end > end)
      end = section_end;
  }
  if (end <= map_base)
    return apex::patches::kDefaultScanLimit;
  const uint64_t size = end - map_base;
  return size > kMaxScanLimit ? kMaxScanLimit : size;
}

void process_launch(const game_context_t &game) {
  ApexPatchHookStatus status;
  status.running = true;
  status.has_session = true;
  status.pid = game.pid;
  status.title_id = game.title_id;
  if (std::strcmp(game.version, "unknown") != 0)
    status.app_ver = game.version;
  status.stage = "planning";
  publish_status(status);

  const apex::patches::LoadedPatchStore store =
      apex::patches::load_patch_store();
  const apex::patches::GameInfo game_info{status.title_id, "", status.app_ver};
  const apex::patches::LaunchPlan plan =
      apex::patches::build_launch_plan(store.registry, game_info);
  if (plan.ops.empty()) {
    status.stage = "no-patches";
    status.message = "no enabled compatible patches";
    publish_status(status);
    return;
  }
  status.module = plan.module;
  status.stage = "waiting-module";
  publish_status(status);

  util_module_info_t module{};
  bool found = false;
  const int attempts = kModuleWaitMicros / static_cast<int>(kModuleRetryMicros);
  for (int attempt = 0; attempt < attempts; ++attempt) {
    if (util_find_module(static_cast<pid_t>(game.pid), plan.module.c_str(),
                         &module) == 0) {
      found = true;
      break;
    }
    game_context_t current{};
    if (util_get_running_bigapp(&current) != 0 || current.pid != game.pid) {
      status.stage = "exited";
      status.message = "the game exited before its module appeared";
      publish_status(status);
      return;
    }
    usleep(kModuleRetryMicros);
  }
  if (!found) {
    status.stage = "failed";
    status.message = "module not found: " + plan.module;
    publish_status(status);
    return;
  }

  const uint64_t map_base = module.sections[0].vaddr;
  const uint64_t scan_size = module_scan_size(module, map_base);
  status.map_base = map_base;
  status.scan_size = scan_size;

  auto backend = aniketos::cheats::MemoryBackendFactory::create(
      util_system_fw_major());
  if (!backend) {
    status.stage = "failed";
    status.message = "memory backend unavailable";
    publish_status(status);
    return;
  }

  BackendPlanMemory memory(*backend, static_cast<pid_t>(game.pid));
  const apex::patches::PatchApplyReport report =
      apex::patches::apply_launch_plan(plan, memory, map_base, scan_size);

  status.results = report.results;
  status.applied_keys = report.applied_keys;
  status.failed_keys = report.failed_keys;
  status.stage = report.failed_keys.empty() ? "applied" : "failed";
  publish_status(status);

  const int applied = static_cast<int>(report.applied_keys.size());
  const int failed = static_cast<int>(report.failed_keys.size());
  if (applied > 0)
    aniketos_notify(true, "ApexHEN: %d game patch(es) applied", applied);
  if (failed > 0)
    aniketos_notify(false, "ApexHEN: %d game patch(es) failed", failed);
}

void *hook_loop(void *) {
  for (;;) {
    game_context_t game{};
    const bool active = util_get_running_bigapp(&game) == 0 && game.pid > 0 &&
                        game.title_id[0] != '\0';
    if (!active) {
      g_last_pid = 0;
    } else if (game.pid != g_last_pid) {
      g_last_pid = game.pid;
      process_launch(game);
    }
    usleep(kPollMicros);
  }
  return nullptr;
}

} // namespace

void start_apex_patch_hook() {
  {
    std::lock_guard<std::mutex> lock(g_hook_mu);
    if (g_hook_status.running)
      return;
    g_hook_status.running = true;
  }
  pthread_t thread;
  if (pthread_create(&thread, nullptr, hook_loop, nullptr) != 0) {
    std::lock_guard<std::mutex> lock(g_hook_mu);
    g_hook_status.running = false;
    return;
  }
  pthread_detach(thread);
}

bool apex_patch_hook_snapshot(ApexPatchHookStatus *out) {
  if (out == nullptr)
    return false;
  std::lock_guard<std::mutex> lock(g_hook_mu);
  *out = g_hook_status;
  return true;
}
