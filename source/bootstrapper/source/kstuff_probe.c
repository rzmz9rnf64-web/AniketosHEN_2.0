/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "kstuff_probe.h"

#include <aniketos/proc_query.h>

#include <stddef.h>

int sceKernelMprotect(void *addr, size_t len, int prot);

bool kstuff_mprotect_ready(void) {
  char probe[100] = {0};
  return sceKernelMprotect(probe, sizeof(probe), 0x7) == 0;
}

bool kstuff_process_running(void) {
  /* kstuff-ng sets this name at entry. On 14.xx no-TF, older builds do not
     install the legacy mprotect test hook, so the process is the only
     userland-visible sign that kstuff was sent. */
  return aniketos_find_pid_substr("kstuff") > 0;
}

bool kstuff_already_running(void) {
  return kstuff_mprotect_ready() || kstuff_process_running();
}
