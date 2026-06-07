// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// TenProf: CUPTI Checkpoint API wrapper (RESERVED for kernel-replay). See
// checkpoint-api.h. Implemented in C++ because the CUPTI checkpoint types live
// in namespace NV::Cupti::Checkpoint; exposed to hpcrun via a plain-C interface.

#include "checkpoint-api.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include <cuda.h>
#include <cupti.h>
#include <cupti_checkpoint.h>

using namespace NV::Cupti::Checkpoint;

struct checkpoint_handle_t {
  CUpti_Checkpoint cp;
};

static int
checkpoint_report(const char* fn, CUptiResult r)
{
  if (r != CUPTI_SUCCESS) {
    const char* msg = nullptr;
    cuptiGetResultString(r, &msg);
    fprintf(stderr, "[checkpoint] %s failed: %s (%d)\n", fn, msg ? msg : "?",
            (int)r);
    return (int)r;
  }
  return 0;
}

extern "C" checkpoint_handle_t*
checkpoint_create(void* cu_context, int optimizations)
{
  checkpoint_handle_t* h =
      (checkpoint_handle_t*)calloc(1, sizeof(checkpoint_handle_t));
  if (h == nullptr) {
    return nullptr;
  }
  h->cp.structSize = CUpti_Checkpoint_STRUCT_SIZE;
  h->cp.ctx = (CUcontext)cu_context;
  h->cp.reserveDeviceMB = 0;
  h->cp.reserveHostMB = 0;
  h->cp.allowOverwrite = 0;
  h->cp.optimizations = (uint8_t)optimizations;
  h->cp.pPriv = nullptr;
  return h;
}

extern "C" int
checkpoint_save(checkpoint_handle_t* cp)
{
  if (cp == nullptr) {
    return -1;
  }
  return checkpoint_report("cuptiCheckpointSave", cuptiCheckpointSave(&cp->cp));
}

extern "C" int
checkpoint_restore(checkpoint_handle_t* cp)
{
  if (cp == nullptr) {
    return -1;
  }
  return checkpoint_report("cuptiCheckpointRestore",
                           cuptiCheckpointRestore(&cp->cp));
}

extern "C" int
checkpoint_free(checkpoint_handle_t* cp)
{
  if (cp == nullptr) {
    return -1;
  }
  int rc = checkpoint_report("cuptiCheckpointFree", cuptiCheckpointFree(&cp->cp));
  free(cp);
  return rc;
}
