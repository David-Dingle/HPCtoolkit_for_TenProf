// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// TenProf: Compute-Sanitizer detach / re-attach control. See sanitizer-detach.h.

#define _GNU_SOURCE

#include "sanitizer-detach.h"

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// sanitizerSubscribe() performs its callbacks-attach via
//   pthread_once(ctrl, init)
// SanitizerDetach() tears the attach down but leaves the once-guard at "done"
// (glibc stores 2), so a later re-subscribe is a no-op. Writing PTHREAD_ONCE_INIT
// (0) to *ctrl makes the next subscribe re-run the attach.
//
// We locate *ctrl by DISASSEMBLING the loaded sanitizerSubscribe at init (see
// derive_attach_once_ctrl) instead of hardcoding its library offset -- the offset
// shifts between libsanitizer-public.so versions. The hardcoded value below is
// only a last-resort fallback if the instruction scan ever fails.
//
//   re-derive (objdump -d): the two-arg pthread_once shows up as
//     48 8d 35 <i32>   lea d(%rip),%rsi    ; arg2 = attach init
//     48 8d 3d <i32>   lea d(%rip),%rdi    ; arg1 = the once control  <-- target
//     e8       <i32>   call pthread_once@plt
#define SANITIZER_ATTACH_ONCE_VADDR_FALLBACK 0x279874UL

typedef int (*sanitizer_detach_fn_t)(void); // SanitizerResult SanitizerDetach(void)

static sanitizer_detach_fn_t f_SanitizerDetach = NULL;
static volatile int32_t *attach_once_ctrl = NULL;
static bool bound = false;

// Scan the loaded sanitizerSubscribe machine code for the attach pthread_once and
// return the runtime address of its control variable, computed from the
// RIP-relative `lea ...,%rdi` displacement. Version-robust (reads whatever the
// code points at); x86-64 / System V only. Returns NULL if the pattern isn't
// found (caller falls back to the hardcoded offset).
static volatile int32_t *
derive_attach_once_ctrl(const void *subscribe_fn)
{
  const uint8_t *p = (const uint8_t *)subscribe_fn;
  for (int i = 0; i < 512; i++) {                 // attach is the first thing subscribe does
    if (p[i + 0] == 0x48 && p[i + 1] == 0x8d && p[i + 2] == 0x35 &&  // lea d,%rsi (init)
        p[i + 7] == 0x48 && p[i + 8] == 0x8d && p[i + 9] == 0x3d &&  // lea d,%rdi (ctrl)
        p[i + 14] == 0xe8) {                                         // call pthread_once@plt
      int32_t disp;
      memcpy(&disp, p + i + 10, sizeof disp);     // disp32 of the %rdi lea
      const uint8_t *rip = p + i + 14;            // RIP = address after the %rdi lea
      return (volatile int32_t *)(rip + disp);
    }
  }
  return NULL;
}

bool
sanitizer_detach_bind(void)
{
  if (bound) {
    return f_SanitizerDetach != NULL && attach_once_ctrl != NULL;
  }
  bound = true;

  // libsanitizer-public.so is already loaded RTLD_GLOBAL by sanitizer_bind, so
  // its symbols resolve via RTLD_DEFAULT.
  f_SanitizerDetach = (sanitizer_detach_fn_t)dlsym(RTLD_DEFAULT, "SanitizerDetach");
  if (f_SanitizerDetach == NULL) {
    fprintf(stderr, "[sanitizer-detach] SanitizerDetach not found: %s\n", dlerror());
    return false;
  }

  // Resolve sanitizerSubscribe in the LOADED libsanitizer-public.so (RTLD_DEFAULT,
  // already loaded RTLD_GLOBAL by sanitizer_bind).
  void *anchor = dlsym(RTLD_DEFAULT, "sanitizerSubscribe");
  Dl_info info;
  if (anchor == NULL || dladdr(anchor, &info) == 0 || info.dli_fbase == NULL) {
    fprintf(stderr, "[sanitizer-detach] cannot locate libsanitizer base\n");
    return false;
  }

  // Derive the once-control address from sanitizerSubscribe's code (version-
  // robust). Done ONCE here (bound-guarded). Fall back to the hardcoded offset
  // only if the instruction scan fails.
  attach_once_ctrl = derive_attach_once_ctrl(anchor);
  if (attach_once_ctrl == NULL) {
    attach_once_ctrl = (volatile int32_t *)((char *)info.dli_fbase +
                                            SANITIZER_ATTACH_ONCE_VADDR_FALLBACK);
    fprintf(stderr,
            "[sanitizer-detach] pthread_once scan failed; using hardcoded "
            "offset 0x%lx (re-derive for this libsanitizer-public.so version)\n",
            (unsigned long)SANITIZER_ATTACH_ONCE_VADDR_FALLBACK);
  }

  return true;
}

void
sanitizer_full_detach(void)
{
  if (!sanitizer_detach_bind()) {
    return;
  }
  int rc = f_SanitizerDetach();
  if (getenv("HPCRUN_KR_DEBUG")) {
    static unsigned long n = 0;
    if (n++ < 6)
      fprintf(stderr, "[sanitizer-detach] detach #%lu rc=%d once_ctrl=%p val=%d\n",
              n, rc, (void *)attach_once_ctrl, attach_once_ctrl ? *attach_once_ctrl : -99);
  }
  if (rc != 0) {
    fprintf(stderr, "[sanitizer-detach] SanitizerDetach rc=%d\n", rc);
  }
}

void
sanitizer_prepare_reattach(void)
{
  if (!sanitizer_detach_bind()) {
    return;
  }
  // PTHREAD_ONCE_INIT == 0; after a completed once it holds 2 (glibc). Reset so
  // the next sanitizerSubscribe re-runs the attach.
  if (getenv("HPCRUN_KR_DEBUG")) {
    static unsigned long n = 0;
    if (n++ < 6)
      fprintf(stderr, "[sanitizer-detach] reattach #%lu once_ctrl=%p val_before=%d (want 2)\n",
              n, (void *)attach_once_ctrl, attach_once_ctrl ? *attach_once_ctrl : -99);
  }
  *attach_once_ctrl = 0;
}
