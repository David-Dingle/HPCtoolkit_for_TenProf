// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// TenProf: Compute-Sanitizer detach / re-attach control. See sanitizer-detach.h.

#define _GNU_SOURCE

#include "sanitizer-detach.h"

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>

//******************************************************************************
// VERSION-SPECIFIC constant (re-derive per libsanitizer-public.so version).
//
// sanitizerSubscribe() performs the attach via
//   pthread_once(ctrl @ vaddr 0x279874, init @ 0x1a39f0)
// SanitizerDetach() tears the attach down but leaves the once-guard at "done"
// (2), so re-subscribe is a no-op. Writing PTHREAD_ONCE_INIT (0) to *ctrl makes
// the next subscribe re-run the attach. The vaddr was found by disassembling
// sanitizerSubscribe (objdump): look for the `lea ...,%rdi ; call pthread_once`
// pair. Located at runtime as (libsanitizer load base) + this offset.
//******************************************************************************
#define SANITIZER_ATTACH_ONCE_VADDR 0x279874UL

typedef int (*sanitizer_detach_fn_t)(void); // SanitizerResult SanitizerDetach(void)

static sanitizer_detach_fn_t f_SanitizerDetach = NULL;
static volatile int32_t *attach_once_ctrl = NULL;
static bool bound = false;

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

  // Locate the library load base from a known exported symbol.
  void *anchor = dlsym(RTLD_DEFAULT, "sanitizerSubscribe");
  Dl_info info;
  if (anchor == NULL || dladdr(anchor, &info) == 0 || info.dli_fbase == NULL) {
    fprintf(stderr, "[sanitizer-detach] cannot locate libsanitizer base\n");
    return false;
  }
  attach_once_ctrl =
      (volatile int32_t *)((char *)info.dli_fbase + SANITIZER_ATTACH_ONCE_VADDR);

  return true;
}

void
sanitizer_full_detach(void)
{
  if (!sanitizer_detach_bind()) {
    return;
  }
  int rc = f_SanitizerDetach();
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
  *attach_once_ctrl = 0;
}
