// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: BSD-3-Clause

// TENPROF: CUDA driver-API helpers used by the sanitizer/redshow path.
// These were DrGPUM additions to gpu/nvidia/cuda-api.{c,h}. The newest upstream
// cuda-api.c has its own (different) driver binding, so to avoid symbol/define
// collisions we keep these in a separate sanitizer-only translation unit
// (sanitizer-cuda-driver.c) with file-local, lazily-bound driver pointers.

#ifndef _HPCTOOLKIT_SANITIZER_CUDA_DRIVER_H_
#define _HPCTOOLKIT_SANITIZER_CUDA_DRIVER_H_

#include <stdbool.h>
#include <stdint.h>
#include <cuda.h>

void
cuda_module_load
(
 CUmodule *module,
 const char *fname
);

void
cuda_module_function_get
(
 CUfunction *hfunc,
 CUmodule hmod,
 const char *name
);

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
);

CUstream
cuda_priority_stream_create
(
 void
);

CUstream
cuda_stream_create
(
 void
);

void
cuda_unload_callback
(
 uint32_t cubin_id
);

int
cuda_path
(
 char *buffer
);

bool
cuda_api_internal
(
 void
);

#endif  // _HPCTOOLKIT_SANITIZER_CUDA_DRIVER_H_
