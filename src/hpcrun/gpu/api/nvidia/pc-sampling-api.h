// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*-

// TenProf: NEW CUPTI PC Sampling API collector (GPA merge, Run 1).
//
// Collects instruction-level memory-stall samples using the NEW CUPTI
// PC-sampling API (cuptiPCSamplingEnable, KERNEL_SERIALIZED), NOT the deprecated
// Activity PC-sampling API the rest of HPCToolkit uses. Runs as the
// `gpu=cuda,pc_sampling` event, a SEPARATE process from `gpu=cuda,torch_view`
// (the two are mutually exclusive in one process; see
// playground/pc_sampling_probe/).
//
// Each PC sample carries (cubinCrc, pcOffset, correlationId, stallReason).
// At each kernel launch (CUPTI callback) we stamp
//   correlationId -> pystates_hash
// where pystates_hash comes from torch-monitor's Python state (computed with the
// exact redshow recipe so it joins Run 2's torch_view_report.csv). We emit
// pc_sampling/pc_samples.csv keyed by
// (pystates_hash, cubin_hash, pcOffset, stall_reason, samples). The join with
// torch_view is on (pystates_hash, pc) -- exactly DrGPUM's key; cct is NOT a
// join axis (it collapses Python callers). hpcprof blame-shifts then joins.

#ifndef HPCRUN_GPU_NVIDIA_PC_SAMPLING_API_H
#define HPCRUN_GPU_NVIDIA_PC_SAMPLING_API_H

#include <stdbool.h>
#include <stdint.h>

//******************************************************************************
// interface (mirrors sanitizer-api's role for the torch_view event)
//******************************************************************************

// Bind the NEW CUPTI PC-sampling + profiler entry points (dlopen). Returns
// non-zero on failure. No-op under HPCRUN_STATIC_LINK.
int
pc_sampling_bind
(
 void
);

// Initialize torch-monitor (for Python state) for this process. Safe to call
// once during event setup.
void
pc_sampling_python_state_init
(
 void
);

// Set the measurements output directory; pc_samples.csv is written under
// <dir>/pc_sampling/.
void
pc_sampling_output_dir_config
(
 const char *measurements_dir
);

// Subscribe the CUPTI launch callbacks (cudaLaunchKernel / cuLaunchKernel) used
// to capture correlationId -> pystates_hash at each launch. PC sampling itself
// (KERNEL_SERIALIZED) is enabled lazily on the first launch, when a CUDA context
// exists.
void
pc_sampling_callbacks_subscribe
(
 void
);

// device_finalizer flush hook: pull any buffered PC samples and append to the
// log. Registered as device_finalizer_type_flush.
void
pc_sampling_device_flush
(
 void *args,
 int how
);

// device_finalizer shutdown hook: stop + disable PC sampling, flush, close the
// log. Registered as device_finalizer_type_shutdown.
void
pc_sampling_device_shutdown
(
 void *args,
 int how
);

#endif // HPCRUN_GPU_NVIDIA_PC_SAMPLING_API_H
