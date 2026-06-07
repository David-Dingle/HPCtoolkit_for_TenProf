// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C;-*-

// TenProf: Compute-Sanitizer detach / re-attach control for the single-run
// kernel-replay profile.
//
// The new CUPTI PC-sampling profiler and the Compute-Sanitizer cannot be active
// in one process at the same time (the sanitizer holds the CUPTI subscriber
// slot). To alternate them per kernel we need two levers, both reverse-
// engineered from libsanitizer-public.so (validated in playground):
//
//   sanitizer -> PC : SanitizerDetach()  -- undocumented export; releases the
//                     CUPTI slot so cuptiProfilerInitialize() can run.
//   PC -> sanitizer : sanitizer_prepare_reattach() then sanitizerSubscribe() --
//                     the attach runs once via pthread_once; SanitizerDetach
//                     leaves the once-guard "done", so we reset it so the next
//                     subscribe re-runs the attach (CallbacksAttach).
//
// NOTE: the pthread_once control is at a VERSION-SPECIFIC vaddr in
// libsanitizer-public.so (re-derive per version; see sanitizer-detach.c). This
// is undocumented/unsupported, the same way DrGPUM's gdb-derived mod_id is.

#ifndef HPCRUN_GPU_NVIDIA_SANITIZER_DETACH_H
#define HPCRUN_GPU_NVIDIA_SANITIZER_DETACH_H

#include <stdbool.h>

// Resolve SanitizerDetach + the pthread_once control from the already-loaded
// libsanitizer-public.so (loaded RTLD_GLOBAL by sanitizer_bind). Returns true on
// success. Safe to call multiple times.
bool
sanitizer_detach_bind
(
 void
);

// Release the sanitizer's CUPTI slot (calls SanitizerDetach). After this,
// cuptiProfilerInitialize()/PC sampling can run. The sanitizer is left detached;
// call sanitizer_prepare_reattach() before re-subscribing.
void
sanitizer_full_detach
(
 void
);

// Reset the attach pthread_once guard so the NEXT sanitizerSubscribe() re-runs
// the attach and revives the sanitizer (after a prior SanitizerDetach).
void
sanitizer_prepare_reattach
(
 void
);

#endif // HPCRUN_GPU_NVIDIA_SANITIZER_DETACH_H
