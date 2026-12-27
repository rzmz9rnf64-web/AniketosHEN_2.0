/* Copyright (C) 2025 OnionHEN / LightningMods */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** True when the legacy userland mprotect probe succeeds. */
bool kstuff_mprotect_ready(void);

/** True while a live process named *kstuff* exists (no-TF fallback). */
bool kstuff_process_running(void);

/**
 * True when kstuff is loaded. mprotect is preferred; on 14.xx no-TF kstuff the
 * process name is the fallback because the mprotect capability may not be
 * exposed on older/lower builds.
 */
bool kstuff_already_running(void);

#ifdef __cplusplus
}
#endif
