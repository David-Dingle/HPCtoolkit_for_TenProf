// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C;-*-

// TenProf: CUPTI Checkpoint API wrapper (RESERVED for kernel-replay).
//
// The CUPTI Checkpoint API (cuptiCheckpointSave/Restore/Free) captures and
// restores user-visible device state (memory + registers) so a kernel can be
// replayed from an identical starting point. It is intended for the GPA
// kernel-replay mode, where one captured kernel launch is re-executed under
// different profiling configurations.
//
// NOTE: the CUPTI types live in the C++ namespace NV::Cupti::Checkpoint, so the
// implementation is checkpoint-api.cpp; this header exposes a plain-C interface.
// libcheckpoint.so is a separate CUPTI library (-lcheckpoint), distinct from
// libcupti. This wrapper is not yet wired into a collector ("will use it once
// the issue is fixed") — it is built and ready to call.

#ifndef HPCRUN_GPU_NVIDIA_CHECKPOINT_API_H
#define HPCRUN_GPU_NVIDIA_CHECKPOINT_API_H

#ifdef __cplusplus
extern "C" {
#endif

// Optimization flags (mirror CUpti_CheckpointOptimizations).
enum checkpoint_opt_t {
  CHECKPOINT_OPT_NONE = 0,
  // Restore only the memory blocks that changed since save. Cached, so restore
  // must always be called at the same point in the application.
  CHECKPOINT_OPT_TRANSFER = 1,
};

// Opaque handle wrapping a CUpti_Checkpoint.
typedef struct checkpoint_handle_t checkpoint_handle_t;

// Create a checkpoint bound to a CUDA context (CUcontext passed as void*; NULL
// uses the current context). `optimizations` is a CHECKPOINT_OPT_* mask.
// Returns NULL on allocation failure.
checkpoint_handle_t*
checkpoint_create(void* cu_context, int optimizations);

// Capture user-visible device state into the checkpoint (first call). Returns 0
// on success, otherwise the CUptiResult code.
int
checkpoint_save(checkpoint_handle_t* cp);

// Restore device state to the previously saved checkpoint. Returns 0 on success.
int
checkpoint_restore(checkpoint_handle_t* cp);

// Release the checkpoint's resources and free the handle. Returns 0 on success.
int
checkpoint_free(checkpoint_handle_t* cp);

#ifdef __cplusplus
}
#endif

#endif // HPCRUN_GPU_NVIDIA_CHECKPOINT_API_H
