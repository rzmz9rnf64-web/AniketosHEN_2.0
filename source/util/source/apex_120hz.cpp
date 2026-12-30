/* Project ApexHEN - per-game 120 Hz video output hook implementation (util).
 *
 * The code stub and its data page layout follow nexHEN's video_output.cpp
 * (Copyright (C) 2026 ItsJokerZz, GPL-3.0): the hook runs inside the game
 * process, calls the original sceVideoOutOpen / sceVideoOutRegisterBuffers,
 * and on the first video output handle asks:
 *   sceVideoOutIsOutputSupported(handle, 15)   -> data.supported
 *   sceVideoOutConfigureOutput(handle, 15, 0, 0, 0) -> data.configured
 * result 1 = 120 Hz configured, 2 = display/game not capable, 3 = failed. */
#include "apex_120hz.hpp"

#include "apex/games/game_settings.hpp"
#include "cheats/i_memory_backend.hpp"
#include "pt.h"
#include "util_platform.h"

#include <aniketos/notify.h>
#include <ps5/kernel.h>

#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

extern "C" const uint8_t apex_hfr_stub[], apex_hfr_stub_regbuf[],
    apex_hfr_stub_end[];

__asm__(R"(
  .pushsection .rodata
  .intel_syntax noprefix
  .p2align 4
  .globl apex_hfr_stub
  .hidden apex_hfr_stub
  .globl apex_hfr_stub_regbuf
  .hidden apex_hfr_stub_regbuf
  .globl apex_hfr_stub_end
  .hidden apex_hfr_stub_end
apex_hfr_stub:
.Lapex_hfr:
  push rbx
  call qword ptr [rip + .Lapex_hfr + 0x4000]
  mov ebx, eax
  test eax, eax
  jle 1f
  mov edi, eax
  call .Lapex_hfr_set
1:
  mov eax, ebx
  pop rbx
  ret
apex_hfr_stub_regbuf:
  push rdi
  push rsi
  push rdx
  push rcx
  push r8
  call .Lapex_hfr_set
  pop r8
  pop rcx
  pop rdx
  pop rsi
  pop rdi
  jmp qword ptr [rip + .Lapex_hfr + 0x4008]
.Lapex_hfr_set:
  mov al, 1
  xchg byte ptr [rip + .Lapex_hfr + 0x4021], al
  test al, al
  jnz 6f
  push rbx
  mov ebx, edi
  mov esi, 15
  xor edx, edx
  xor ecx, ecx
  xor r8d, r8d
  call qword ptr [rip + .Lapex_hfr + 0x4010]
  mov dword ptr [rip + .Lapex_hfr + 0x4024], eax
  test eax, eax
  jle 3f
  mov edi, ebx
  mov esi, 15
  xor edx, edx
  xor ecx, ecx
  xor r8d, r8d
  call qword ptr [rip + .Lapex_hfr + 0x4018]
  mov dword ptr [rip + .Lapex_hfr + 0x4028], eax
  mov ecx, 1
  test eax, eax
  jz 4f
  mov ecx, 3
  jmp 4f
3:
  mov ecx, 2
4:
  cmp byte ptr [rip + .Lapex_hfr + 0x4020], 0
  jne 5f
  mov byte ptr [rip + .Lapex_hfr + 0x4020], cl
5:
  pop rbx
6:
  ret
apex_hfr_stub_end:
  .att_syntax prefix
  .popsection
)");

namespace {

constexpr size_t kHfrPage = 0x4000;
constexpr int kHfrDataCount = 4;
constexpr int kVideoOutWaitSteps = 60;      // 60 x 250 ms = 15 s
constexpr useconds_t kVideoOutWaitUs = 250u * 1000u;
constexpr int kResultWatchSteps = 240;      // 240 x 500 ms = 120 s
constexpr useconds_t kResultWatchUs = 500u * 1000u;
constexpr size_t kScanChunk = 1024u * 1024u;
constexpr uint64_t kPageMask = static_cast<uint64_t>(kHfrPage - 1);

constexpr const char *kStateDir = "/data/apex";
constexpr const char *kLastPath = "/data/apex/last_120hz.txt";

struct HfrData {
  uint64_t functions[kHfrDataCount];
  uint8_t result;
  uint8_t attempted;
  int32_t supported;
  int32_t configured;
};

static_assert(offsetof(HfrData, result) == 0x20 &&
                  offsetof(HfrData, attempted) == 0x21 &&
                  offsetof(HfrData, supported) == 0x24 &&
                  offsetof(HfrData, configured) == 0x28,
              "offsets used by the hook stub");

std::mutex g_mu;
Apex120HzStatus g_status;
std::atomic<bool> g_busy{false};
std::atomic<bool> g_display_has_120hz{false};

bool pid_is_running(int pid) {
  game_context_t game{};
  return util_get_running_bigapp(&game) == 0 && game.pid == pid;
}

void publish(const Apex120HzStatus &status) {
  {
    std::lock_guard<std::mutex> lock(g_mu);
    g_status = status;
  }
  (void)mkdir(kStateDir, 0777);
  FILE *file = std::fopen(kLastPath, "w");
  if (!file)
    return;
  std::string text;
  text += "title_id=" + status.title_id + "\n";
  text += "state=" + status.state + "\n";
  text += "message=" + status.message + "\n";
  text += "supported=" + std::to_string(status.supported) + "\n";
  text += "configured=" + std::to_string(status.configured) + "\n";
  text += "imports=" + std::to_string(status.hooked_imports) + "\n";
  std::fwrite(text.data(), 1, text.size(), file);
  std::fclose(file);
}

uint64_t read_u64(const uint8_t *buffer, size_t offset) {
  uint64_t value = 0;
  std::memcpy(&value, buffer + offset, sizeof(value));
  return value;
}

/* Collects every 8-byte slot in the game's modules whose value equals the
 * resolved address of one of the two hooked imports (the loader resolves
 * imports eagerly, so the GOT/PLT slot holds the function address). */
bool find_import_slots(aniketos::cheats::IMemoryBackend &backend, pid_t pid,
                       uint64_t open_addr, uint64_t regbuf_addr,
                       std::vector<uint64_t> *open_slots,
                       std::vector<uint64_t> *regbuf_slots) {
  static const char *const kModules[] = {"eboot.bin"};
  std::vector<uint8_t> buffer(kScanChunk);
  bool any_module = false;
  for (const char *name : kModules) {
    util_module_info_t module{};
    if (util_find_module(pid, name, &module) != 0)
      continue;
    any_module = true;
    for (int i = 0; i < UTIL_MODULE_INFO_MAX_SECTIONS; ++i) {
      const util_module_section_t &section = module.sections[i];
      if (section.size == 0 || section.vaddr == 0)
        continue;
      uint64_t offset = 0;
      while (offset < section.size) {
        const size_t want = static_cast<size_t>(
            (section.size - offset) < kScanChunk ? (section.size - offset)
                                                 : kScanChunk);
        if (backend.read(pid, section.vaddr + offset, buffer.data(), want) <
            0) {
          offset += want;
          continue;
        }
        for (size_t pos = 0; pos + sizeof(uint64_t) <= want; pos += 8) {
          const uint64_t value = read_u64(buffer.data(), pos);
          const uint64_t slot = section.vaddr + offset + pos;
          if (value == open_addr)
            open_slots->push_back(slot);
          else if (value == regbuf_addr)
            regbuf_slots->push_back(slot);
        }
        offset += want;
      }
    }
  }
  return any_module;
}

bool write_slot(aniketos::cheats::IMemoryBackend &backend, pid_t pid,
                uint64_t slot, uint64_t value) {
  if (backend.write(pid, slot, &value, sizeof(value)) >= 0)
    return true;
  (void)kernel_mprotect(pid, slot & ~kPageMask, kHfrPage,
                        PROT_READ | PROT_WRITE);
  return backend.write(pid, slot, &value, sizeof(value)) >= 0;
}

void set_state(const std::string &title, const char *state,
               const std::string &message, int pid, int supported, int configured,
               uint64_t imports) {
  Apex120HzStatus status;
  status.active = true;
  status.pid = pid;
  status.title_id = title;
  status.state = state;
  status.message = message;
  status.supported = supported;
  status.configured = configured;
  status.hooked_imports = imports;
  publish(status);
}

void *hook_thread(void *arg) {
  const int pid = static_cast<int>(reinterpret_cast<intptr_t>(arg));
  std::string title;
  {
    std::lock_guard<std::mutex> lock(g_mu);
    title = g_status.title_id;
  }
  auto backend = aniketos::cheats::MemoryBackendFactory::create(
      util_system_fw_major());
  if (!backend) {
    set_state(title, "failed", "memory backend unavailable", pid, 0, 0, 0);
    g_busy = false;
    return nullptr;
  }

  set_state(title, "waiting-videoout", "waiting for libSceVideoOut.sprx", pid,
            0, 0, 0);
  uint32_t videoout = 0;
  bool have_videoout = false;
  for (int step = 0; step < kVideoOutWaitSteps; ++step) {
    if (!pid_is_running(pid)) {
      set_state(title, "exited", "the game exited before video output loaded",
                pid, 0, 0, 0);
      g_busy = false;
      return nullptr;
    }
    if (kernel_dynlib_handle(pid, "libSceVideoOut.sprx", &videoout) == 0 &&
        videoout != 0) {
      have_videoout = true;
      break;
    }
    usleep(kVideoOutWaitUs);
  }
  if (!have_videoout) {
    set_state(title, "failed", "libSceVideoOut.sprx was not loaded", pid, 0, 0,
              0);
    g_busy = false;
    return nullptr;
  }

  const char *const names[kHfrDataCount] = {
      "sceVideoOutOpen", "sceVideoOutRegisterBuffers",
      "sceVideoOutIsOutputSupported", "sceVideoOutConfigureOutput"};
  HfrData data{};
  for (int i = 0; i < kHfrDataCount; ++i) {
    const intptr_t addr = kernel_dynlib_dlsym(pid, videoout, names[i]);
    if (addr <= 0) {
      set_state(title, "failed",
                std::string("symbol not found: ") + names[i], pid, 0, 0, 0);
      g_busy = false;
      return nullptr;
    }
    data.functions[i] = static_cast<uint64_t>(addr);
  }

  set_state(title, "hooking", "scanning the game for video output imports",
            pid, 0, 0, 0);
  std::vector<uint64_t> open_slots;
  std::vector<uint64_t> regbuf_slots;
  if (!find_import_slots(*backend, pid, data.functions[0], data.functions[1],
                         &open_slots, &regbuf_slots) ||
      (open_slots.empty() && regbuf_slots.empty())) {
    set_state(title, "failed",
              "no video output import slots found in the game module", pid, 0,
              0, 0);
    g_busy = false;
    return nullptr;
  }

  if (pt_attach_proc(pid) < 0) {
    set_state(title, "failed", "could not attach to the game process", pid, 0,
              0, 0);
    g_busy = false;
    return nullptr;
  }
  const intptr_t stub =
      pt_mmap(pid, 0, 2 * kHfrPage, PROT_READ | PROT_WRITE,
              MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (stub <= 0) {
    pt_detach_proc(pid, 0);
    set_state(title, "failed", "could not map the hook page", pid, 0, 0, 0);
    g_busy = false;
    return nullptr;
  }
  std::vector<uint8_t> page(2 * kHfrPage, 0);
  std::memcpy(page.data(), apex_hfr_stub,
              static_cast<size_t>(apex_hfr_stub_end - apex_hfr_stub));
  std::memcpy(page.data() + kHfrPage, &data, sizeof(data));
  if (backend->write(pid, static_cast<uint64_t>(stub), page.data(),
                     page.size()) < 0 ||
      kernel_mprotect(pid, static_cast<uint64_t>(stub), kHfrPage,
                      PROT_READ | PROT_EXEC) < 0) {
    pt_munmap(pid, stub, 2 * kHfrPage);
    pt_detach_proc(pid, 0);
    set_state(title, "failed", "could not write the hook page", pid, 0, 0, 0);
    g_busy = false;
    return nullptr;
  }
  pt_detach_proc(pid, 0);

  const uint64_t open_hook = static_cast<uint64_t>(stub);
  const uint64_t regbuf_hook = static_cast<uint64_t>(stub) +
                               static_cast<uint64_t>(apex_hfr_stub_regbuf -
                                                     apex_hfr_stub);
  uint64_t moved = 0;
  for (uint64_t slot : open_slots)
    if (write_slot(*backend, pid, slot, open_hook))
      ++moved;
  for (uint64_t slot : regbuf_slots)
    if (write_slot(*backend, pid, slot, regbuf_hook))
      ++moved;
  if (moved == 0) {
    set_state(title, "failed", "no import slot could be patched", pid, 0, 0,
              0);
    g_busy = false;
    return nullptr;
  }
  set_state(title, "waiting-result",
            "hook installed, waiting for the game to open video output", pid,
            0, 0, moved);

  const uint64_t data_addr = static_cast<uint64_t>(stub) + kHfrPage;
  HfrData seen{};
  for (int step = 0; step < kResultWatchSteps; ++step) {
    usleep(kResultWatchUs);
    if (backend->read(pid, data_addr, &seen, sizeof(seen)) < 0 ||
        !pid_is_running(pid)) {
      set_state(title, "exited",
                "the game exited before it opened video output", pid, 0, 0,
                moved);
      g_busy = false;
      return nullptr;
    }
    if (seen.result != 0) {
      if (seen.supported > 0)
        g_display_has_120hz = true;
      const apex::games::Hz120Result result = apex::games::classify_120hz(
          true, seen.supported, seen.result, g_display_has_120hz.load());
      const char *state = apex::games::hz120_result_name(result);
      std::string message;
      bool ok = false;
      if (result == apex::games::Hz120Result::On) {
        message = "120 Hz enabled for this game";
        ok = true;
      } else if (result == apex::games::Hz120Result::DisplayUnsupported) {
        message = "this display does not support 120 Hz";
      } else {
        message = "the game cannot switch to 120 Hz";
      }
      set_state(title, state, message, pid, seen.supported, seen.configured,
                moved);
      aniketos_notify(ok, "ApexHEN: %s %s",
                      title.empty() ? "game" : title.c_str(),
                      ok ? "120Hz on"
                         : (result == apex::games::Hz120Result::DisplayUnsupported
                                ? "display is not 120Hz"
                                : "cannot run 120Hz"));
      g_busy = false;
      return nullptr;
    }
  }
  set_state(title, "failed", "video output was not opened within 2 minutes",
            pid, 0, 0, moved);
  g_busy = false;
  return nullptr;
}

} // namespace

void apex_120hz_start(int pid, const std::string &title_id) {
  if (pid <= 0 || title_id.empty())
    return;
  bool expected = false;
  if (!g_busy.compare_exchange_strong(expected, true))
    return;
  set_state(title_id, "waiting-videoout", "starting the 120 Hz hook", pid, 0,
            0, 0);
  pthread_t thread;
  if (pthread_create(&thread, nullptr, hook_thread,
                     reinterpret_cast<void *>(static_cast<intptr_t>(pid))) !=
      0) {
    set_state(title_id, "failed", "could not start the hook thread", pid, 0,
              0, 0);
    g_busy = false;
    return;
  }
  pthread_detach(thread);
}

bool apex_120hz_snapshot(Apex120HzStatus *out) {
  if (out == nullptr)
    return false;
  std::lock_guard<std::mutex> lock(g_mu);
  *out = g_status;
  return true;
}
