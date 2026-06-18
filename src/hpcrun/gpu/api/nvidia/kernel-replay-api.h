// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C;-*-

// TenProf: single-run kernel-replay orchestration (GPA merge).
//
// In ONE process, profile each kernel under BOTH modes by replaying it from a
// CUPTI checkpoint:
//   PC mode  : CUPTI PC sampling      -> memory-stall samples (pc_samples.csv)
//   SAN mode : Compute-Sanitizer      -> tensor accesses (torch_view)
//
// The two modes are mutually exclusive (the sanitizer holds the CUPTI slot), so
// we switch between them with the reverse-engineered levers (sanitizer-detach.h)
// and the validated profiler de-init:
//   SAN -> PC : unsubscribe sanitizer + SanitizerDetach (release slot) + PC on
//   PC -> SAN : PC off (profiler de-init releases slot) + reattach + subscribe
//
// This header exposes the mode-switch state machine. The per-kernel
// checkpoint+replay driving it lives in the kernel-replay launch interception.

#ifndef HPCRUN_GPU_NVIDIA_KERNEL_REPLAY_API_H
#define HPCRUN_GPU_NVIDIA_KERNEL_REPLAY_API_H

typedef enum {
  KR_MODE_NONE = 0,
  KR_MODE_PC,   // CUPTI PC sampling active
  KR_MODE_SAN,  // Compute-Sanitizer active
} kernel_replay_mode_t;

// One-time init. Binds the detach levers and records that the process starts in
// SAN mode (the sanitizer is subscribed by the torch_view setup at event init).
void
kernel_replay_init
(
 void *context  // CUcontext
);

// Switch to PC mode (idempotent). SAN->PC: unsubscribe sanitizer + detach to
// release the CUPTI slot, then enable the profiler + PC sampling on `context`.
void
kernel_replay_enter_pc_mode
(
 void *context
);

// Switch to SAN mode (idempotent). PC->SAN: disable PC sampling + de-init the
// profiler (releases the slot), reset the attach guard, re-subscribe the
// sanitizer (revives instrumentation).
void
kernel_replay_enter_san_mode
(
 void
);

// Current mode (for re-entrancy / replay guards).
kernel_replay_mode_t
kernel_replay_mode
(
 void
);

// Arm the cudaLaunchKernel interposer (libhpcrun DEFINES cudaLaunchKernel and is
// preloaded, so app launches bind to our wrapper). The checkpoint replay
// controller -- the "major" -- drives each launch through a PC pass then a SAN
// pass, switching modes in app context (safe; NOT inside any CUPTI/sanitizer
// callback). No cuptiSubscribe is used, so there is no MULTIPLE_SUBSCRIBERS
// conflict with the sanitizer. Call after kernel_replay_init.
void
kernel_replay_arm
(
 void
);

// TENPROF (kernel_replay): auditor callback. Returns the address of libhpcrun's
// launch interposer for `symname` (cudaLaunchKernel / cudaLaunchKernelExC and
// their _ptsz variants) when kernel_replay is armed, else NULL. Wired into
// auditor_hooks_t::launch_interposer so the auditor can force the app's GOT to
// our interposer even when the loader would bind the symbol straight to
// libcudart (torch >= 2.8). See kernel-replay-api.c for the rationale.
void *
kernel_replay_launch_interposer
(
 const char *symname
);

#endif // HPCRUN_GPU_NVIDIA_KERNEL_REPLAY_API_H
