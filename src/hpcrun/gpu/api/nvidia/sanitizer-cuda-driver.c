// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: BSD-3-Clause

// TENPROF: self-contained CUDA driver-API helpers for the sanitizer/redshow path.
// Ported from DrGPUM's gpu/nvidia/cuda-api.c. Driver entry points are dlopen/dlsym'd
// lazily into file-local pointers so this TU does not collide with the new tree's
// own cuda-api.c driver binding. See sanitizer-cuda-driver.h.

#define _GNU_SOURCE
#include <link.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <stdint.h>

#include <cuda.h>

#include "../../../sample-sources/libdl.h"  // DYN_FN_NAME, CHK_DLOPEN, CHK_DLSYM
#include "sanitizer-cuda-driver.h"

//*****************************************************************************
// macros
//*****************************************************************************

#define CUDA_FN_NAME(f) DYN_FN_NAME(f)

#define CUDA_FN(fn, args) static CUresult (*CUDA_FN_NAME(fn)) args

#define HPCRUN_CUDA_API_CALL(fn, args)                          \
{                                                               \
  CUresult error_result = CUDA_FN_NAME(fn) args;               \
  if (error_result != CUDA_SUCCESS) {                          \
    fprintf(stderr, "cuda api %s returned %d\n", #fn,          \
            (int) error_result);                               \
    exit(-1);                                                  \
  }                                                            \
}

//*****************************************************************************
// driver entry points (lazily bound)
//*****************************************************************************

CUDA_FN(cuModuleLoad, (CUmodule *module, const char *fname));
CUDA_FN(cuModuleGetFunction, (CUfunction *hfunc, CUmodule hmod, const char *name));
CUDA_FN(
  cuLaunchKernel,
  (CUfunction f, unsigned int gridDimX, unsigned int gridDimY, unsigned int gridDimZ,
   unsigned int blockDimX, unsigned int blockDimY, unsigned int blockDimZ,
   unsigned int sharedMemBytes, CUstream hStream, void **kernelParams, void **extra));
CUDA_FN(cuCtxGetStreamPriorityRange, (int *leastPriority, int *greatestPriority));
CUDA_FN(cuStreamCreateWithPriority, (CUstream *phStream, unsigned int flags, int priority));
CUDA_FN(cuStreamCreate, (CUstream *phStream, unsigned int Flags));

static __thread bool cuda_internal = false;
static bool cuda_driver_bound = false;

static int
sanitizer_cuda_driver_bind
(
 void
)
{
#ifndef HPCRUN_STATIC_LINK
  CHK_DLOPEN(cuda, "libcuda.so.1", RTLD_NOW | RTLD_GLOBAL);
  CHK_DLSYM(cuda, cuModuleLoad);
  CHK_DLSYM(cuda, cuModuleGetFunction);
  CHK_DLSYM(cuda, cuLaunchKernel);
  CHK_DLSYM(cuda, cuCtxGetStreamPriorityRange);
  CHK_DLSYM(cuda, cuStreamCreateWithPriority);
  CHK_DLSYM(cuda, cuStreamCreate);
#endif
  return 0;
}

static void
ensure_bound
(
 void
)
{
  if (!cuda_driver_bound) {
    if (sanitizer_cuda_driver_bind() == 0) {
      cuda_driver_bound = true;
    }
  }
}

//*****************************************************************************
// interface operations
//*****************************************************************************

void
cuda_module_load
(
 CUmodule *module,
 const char *fname
)
{
  ensure_bound();
  cuda_internal = true;
#ifndef HPCRUN_STATIC_LINK
  HPCRUN_CUDA_API_CALL(cuModuleLoad, (module, fname));
#endif
  cuda_internal = false;
}

void
cuda_module_function_get
(
 CUfunction *hfunc,
 CUmodule hmod,
 const char *name
)
{
  ensure_bound();
  cuda_internal = true;
#ifndef HPCRUN_STATIC_LINK
  HPCRUN_CUDA_API_CALL(cuModuleGetFunction, (hfunc, hmod, name));
#endif
  cuda_internal = false;
}

void
cuda_kernel_launch
(
 CUfunction f,
 unsigned int gridDimX,
 unsigned int gridDimY,
 unsigned int gridDimZ,
 unsigned int blockDimX,
 unsigned int blockDimY,
 unsigned int blockDimZ,
 unsigned int sharedMemBytes,
 CUstream hStream,
 void **kernelParams
)
{
  ensure_bound();
  cuda_internal = true;
#ifndef HPCRUN_STATIC_LINK
  HPCRUN_CUDA_API_CALL(cuLaunchKernel, (f, gridDimX, gridDimY, gridDimZ,
    blockDimX, blockDimY, blockDimZ, 0, hStream, kernelParams, NULL));
#endif
  cuda_internal = false;
}

CUstream
cuda_priority_stream_create
(
 void
)
{
#ifndef HPCRUN_STATIC_LINK
  ensure_bound();
  cuda_internal = true;
  int priority_high, priority_low;
  CUstream stream;
  HPCRUN_CUDA_API_CALL(cuCtxGetStreamPriorityRange, (&priority_low, &priority_high));
  HPCRUN_CUDA_API_CALL(cuStreamCreateWithPriority,
    (&stream, CU_STREAM_NON_BLOCKING, priority_high));
  cuda_internal = false;
  return stream;
#else
  return NULL;
#endif
}

CUstream
cuda_stream_create
(
 void
)
{
#ifndef HPCRUN_STATIC_LINK
  ensure_bound();
  cuda_internal = true;
  CUstream stream;
  HPCRUN_CUDA_API_CALL(cuStreamCreate, (&stream, CU_STREAM_NON_BLOCKING));
  cuda_internal = false;
  return stream;
#else
  return NULL;
#endif
}

void
cuda_unload_callback
(
 uint32_t cubin_id
)
{
  // DrGPUM: intentionally a no-op (redshow_cubin_unregister is disabled).
  (void) cubin_id;
}

static int
cuda_path_exist
(
 struct dl_phdr_info *info,
 size_t size,
 void *data
)
{
  (void) size;
  char *buffer = (char *) data;
  const char *suffix = strstr(info->dlpi_name, "libcudart");
  if (suffix) {
    // CUDA library organization after 9.0
    suffix = strstr(info->dlpi_name, "targets");
    if (!suffix) {
      // CUDA library organization in 9.0 or earlier
      suffix = strstr(info->dlpi_name, "lib64");
    }
  }
  if (suffix) {
    int len = suffix - info->dlpi_name;
    strncpy(buffer, info->dlpi_name, len);
    buffer[len] = 0;
    return 1;
  }
  return 0;
}

int
cuda_path
(
 char *buffer
)
{
  return dl_iterate_phdr(cuda_path_exist, buffer);
}

bool
cuda_api_internal
(
 void
)
{
  return cuda_internal;
}
