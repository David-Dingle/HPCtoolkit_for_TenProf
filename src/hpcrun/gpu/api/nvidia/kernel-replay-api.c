// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// TenProf: single-run kernel-replay mode-switch state machine. See header.
//
// Transitions are exactly the ones validated in playground/reattach_cycle.cu and
// in-hpcrun by the replay_probe event:
//   SAN -> PC : sanitizer_callbacks_unsubscribe + sanitizer_full_detach
//               (release CUPTI slot) + pc_sampling_mode_on
//   PC -> SAN : pc_sampling_mode_off (stop/drain/disable + profilerDeInit
//               releases the slot) + sanitizer_prepare_reattach
//               (reset pthread_once) + sanitizer_callbacks_subscribe (revive)

#define _GNU_SOURCE

#include "kernel-replay-api.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda_runtime_api.h>
#include <vector_types.h>
#include <cupti.h>

#include "pc-sampling-api.h"
#include "sanitizer-api.h"
#include "sanitizer-detach.h"
#include "checkpoint-api.h"
#include "cuda-api.h"
#include "../../gpu-correlation-id.h"

static kernel_replay_mode_t kr_mode = KR_MODE_NONE;

void
kernel_replay_init(void *context)
{
  (void)context;
  sanitizer_detach_bind();
  // The torch_view setup (run at event init) subscribes the sanitizer, so the
  // process starts in SAN mode.
  kr_mode = KR_MODE_SAN;
}

void
kernel_replay_enter_pc_mode(void *context)
{
  if (kr_mode == KR_MODE_PC) {
    pc_sampling_mode_on(context); // already PC; (re)ensure sampling is running
    return;
  }
  // SAN -> PC: release the sanitizer's CUPTI hold via SanitizerDetach only -- do
  // NOT call the heavy sanitizer_callbacks_unsubscribe (it tears down the
  // torch_view/redshow callback path and loses the accumulated tensor accesses).
  // Then bring up the profiler.
  //
  // TENPROF reattach fix (try): "detach-only" left the sanitizer un-revived after
  // the first kernel on bench's compute-sanitizer -> kernels 2..N got NO SAN pass
  // (KR_LEVEL=2 isolation: 1/62 captured). Restore the VALIDATED PC<->SAN sequence
  // (header): unsubscribe here + re-subscribe in enter_san_mode. redshow_torch_view
  // _enable() in subscribe is idempotent (re-enables capture; does NOT destroy the
  // accumulated TorchView forest).
  sanitizer_callbacks_unsubscribe();   // TENPROF reattach fix
  sanitizer_full_detach();
  pc_sampling_mode_on(context);
  kr_mode = KR_MODE_PC;
}

void
kernel_replay_enter_san_mode(void)
{
  if (kr_mode == KR_MODE_SAN) {
    return;
  }
  // PC -> SAN: de-init the profiler (releases the slot), then revive the
  // sanitizer by resetting its attach guard -- the next launch re-attaches
  // through that path. No heavy re-subscribe (which would re-init redshow and
  // wipe torch_view); the callback path is preserved across the detach.
  pc_sampling_mode_off();
  // REQUIRED: reset the pthread_once attach guard (2 "done" -> 0). VERIFIED by
  // experiment: removing this drops SAN coverage back to 1/62 even WITH the
  // re-subscribe below -- the guard at "done" makes sanitizerSubscribe's internal
  // attach a no-op, so no callbacks fire. Both the once-reset AND the re-subscribe
  // are needed (the NVIDIA reattach bug).
  sanitizer_prepare_reattach();
  // TENPROF reattach fix (try): prepare_reattach() (pthread_once reset) ALONE does
  // not re-arm the sanitizer's callbacks on bench's libsanitizer -> kernels 2..N
  // lose their SAN pass. The validated PC->SAN sequence re-subscribes; do that so
  // the next kernel is actually instrumented. (Paired with the unsubscribe added
  // in enter_pc_mode.) Comment this out to fall back to the detach-only variant.
  // Use the LIGHTWEIGHT re-subscribe (CUPTI sanitizer only): the full
  // sanitizer_callbacks_subscribe() re-runs redshow_torch_view_enable() ->
  // torch_monitor_domain_enable() which returns status 5 and exit(1)s on kernel 2.
  // sanitizer_callbacks_subscribe();  // <- full subscribe EXITS on re-enable; kept for reference
  sanitizer_callbacks_resubscribe();   // TENPROF reattach fix
  kr_mode = KR_MODE_SAN;
}

kernel_replay_mode_t
kernel_replay_mode(void)
{
  return kr_mode;
}

//******************************************************************************
// Per-kernel launch interception + checkpoint replay (cudaLaunchKernel interposer).
//
// We CANNOT intercept on a CUPTI subscriber: the sanitizer holds the single
// cuptiSubscribe slot, so adding our own callback fails with
// MULTIPLE_SUBSCRIBERS (39). Instead libhpcrun (preloaded) DEFINES
// cudaLaunchKernel, interposing the app's launches. Our wrapper runs in normal
// app context -- the only place the heavy PC<->SAN mode switch is safe (it is
// NOT inside any CUPTI/sanitizer callback dispatch). The real entry point is
// resolved with dlsym(RTLD_NEXT).
//
// Per kernel (KERNEL_SERIALIZED + per-pass sync + global-state checkpoint => one
// kernel replayed at a time), starting in SAN mode (the sanitizer is subscribed
// at event setup):
//   checkpoint_save (pre-kernel state)
//   SAN pass : real launch -> sanitizer instruments it (tensor accesses); sync
//   checkpoint_restore (undo the kernel's memory effects)
//   PC  pass : enter_pc_mode (detach sanitizer + profiler on); real launch; sync;
//              drain PC samples, attributed to this kernel's pystates_hash
//   enter_san_mode (revive sanitizer) -- leaves the app in correct final state
//              (the PC pass re-ran the kernel; we do NOT restore after it).
// A thread-local guard makes our own re-issued launches pass straight through.
//******************************************************************************

typedef cudaError_t (*cuda_launch_fn_t)(const void *, dim3, dim3, void **,
                                        size_t, cudaStream_t);
// TENPROF: modern PyTorch launches most kernels via cudaLaunchKernelExC (config-
// based), which the legacy cudaLaunchKernel interposer below does NOT catch -- so
// those kernels bypass kernel_replay entirely. We also interpose ExC (below).
typedef cudaError_t (*cuda_launch_exc_fn_t)(const cudaLaunchConfig_t *,
                                            const void *, void **);
typedef cudaError_t (*cuda_sync_fn_t)(void);

static cuda_launch_fn_t real_cudaLaunchKernel;
static cuda_launch_exc_fn_t real_cudaLaunchKernelExC;
static cuda_sync_fn_t real_cudaDeviceSynchronize;

static int kr_active = 0;             // interposer drives replay only when armed
static __thread int kr_replaying = 0; // our own re-issued launch -> pass through
static int kr_debug = 0;              // HPCRUN_KR_DEBUG: stage/ctx trace to stderr

void
kernel_replay_arm(void)
{
  // Resolve the real entry points (RTLD_NEXT: the next definition after ours --
  // libcudart's). The app's libcudart/libcuda are already loaded.
  real_cudaLaunchKernel = (cuda_launch_fn_t)dlsym(RTLD_NEXT, "cudaLaunchKernel");
  real_cudaLaunchKernelExC =
      (cuda_launch_exc_fn_t)dlsym(RTLD_NEXT, "cudaLaunchKernelExC");
  real_cudaDeviceSynchronize =
      (cuda_sync_fn_t)dlsym(RTLD_NEXT, "cudaDeviceSynchronize");
  if (!real_cudaLaunchKernel)
    fprintf(stderr, "[kernel_replay] FATAL: real cudaLaunchKernel not found via "
                    "RTLD_NEXT -- interposition not in effect\n");
  kr_debug = getenv("HPCRUN_KR_DEBUG") ? 1 : 0;
  kr_active = 1;
}

// The interposed symbol. libhpcrun is preloaded, so the app binds here.
//
// STAGE 1 (binding derisk): log the first interception + count, then pass
// through. Confirms the interposer actually binds under hpcrun's preload/LD_AUDIT
// loader before the full checkpoint-replay orchestration is wired in.
static unsigned long kr_launch_count = 0;

// The interposed symbol -- libhpcrun (preloaded under the audit loader) exports
// it (forced default visibility; the lib is otherwise -fvisibility=hidden) and
// the app's cudaLaunchKernel binds here. THIS is the checkpoint-major replay
// controller: it owns the per-kernel loop in app context, where the heavy
// PC<->SAN mode switch is safe. See header.
//
//   checkpoint_save (pre-kernel device state; works while the sanitizer is on)
//   SAN pass : real launch -> the (subscribed) sanitizer patches + records
//              tensor accesses and mints the natural persistent_id; sync; read
//              that id as kid (the "first kernel exec's id").
//   checkpoint_restore (undo the SAN pass's memory effects)
//   PC  pass : enter_pc_mode (detach sanitizer; profiler on); real launch; sync;
//              drain stalls stamped with kid (so pc_samples.kernel_id ==
//              torch_view.ctx_id)
//   enter_san_mode (revive the sanitizer for the next kernel); checkpoint_free.
// SAN runs FIRST so the sanitizer initializes/patches naturally (detaching it
// before it ever sees a kernel leaves it un-initialized -> no torch_view).
__attribute__((visibility("default")))
cudaError_t
cudaLaunchKernel(const void *func, dim3 gridDim, dim3 blockDim, void **args,
                 size_t sharedMem, cudaStream_t stream)
{
  if (!real_cudaLaunchKernel)
    real_cudaLaunchKernel =
        (cuda_launch_fn_t)dlsym(RTLD_NEXT, "cudaLaunchKernel");

  // Pass straight through when not armed, or when this is one of our own
  // re-issued launches (the two passes below).
  if (!kr_active || kr_replaying)
    return real_cudaLaunchKernel(func, gridDim, blockDim, args, sharedMem, stream);

  if (kr_debug && kr_launch_count == 0)
    fprintf(stderr, "[kernel_replay] interposer ACTIVE -- checkpoint replay "
                    "engaged (binding works)\n");
  kr_launch_count++;
  if (kr_debug && (kr_launch_count <= 8 || kr_launch_count % 100 == 0))
    fprintf(stderr, "[kernel_replay] classic cudaLaunchKernel hit #%lu\n", kr_launch_count);

  // hpcrun's cuda_context() wraps cuCtxGetCurrent via libcuda bound in the right
  // audit-loader namespace (our own dlsym(RTLD_NEXT/DEFAULT) can't reach libcuda).
  CUcontext ctx = NULL;
  cuda_context(&ctx);
  if (kr_debug && kr_launch_count == 1)
    fprintf(stderr, "[kernel_replay] ctx=%p\n", (void *)ctx);

  // We are INSIDE the (nearest) aten op here -- torch-monitor's python state is
  // live (redshow keeps it). Capture the kernel's pystates_hash now so both the
  // SAN-pass torch_view records and the PC-pass samples carry the SAME hash (the
  // canonical join that aggregates stalls across invocations of this code site).
  pc_sampling_capture_hash();

#define KR_DBG(stage) do { if (kr_debug && kr_launch_count == 1) { \
    fprintf(stderr, "[kernel_replay] stage: " stage "\n"); fflush(stderr); } } while (0)

  KR_DBG("checkpoint_create+save");
  // DEBUG isolation levels (HPCRUN_KR_LEVEL): 1 = SAN passthrough only (no
  // checkpoint/PC) -> 1000 rows, proves interposition is innocent. 2 = SAN pass +
  // detach + reattach (no checkpoint, no PC pass) -> isolates whether the
  // sanitizer detach/reattach alone empties torch_view (vs checkpoint_restore).
  static int kr_level = -2;
  if (kr_level == -2) { const char *e = getenv("HPCRUN_KR_LEVEL"); kr_level = e ? atoi(e) : 0; }
  if (kr_level == 1) {
    kr_replaying = 1;
    cudaError_t r = real_cudaLaunchKernel(func, gridDim, blockDim, args, sharedMem, stream);
    kr_replaying = 0;
    return r;
  }
  if (kr_level == 2) {
    kr_replaying = 1;
    cudaError_t r = real_cudaLaunchKernel(func, gridDim, blockDim, args, sharedMem, stream);
    if (real_cudaDeviceSynchronize) real_cudaDeviceSynchronize();
    kr_replaying = 0;
    kernel_replay_enter_pc_mode(ctx);   // detach sanitizer + profiler on
    kernel_replay_enter_san_mode();     // reattach
    return r;
  }

  checkpoint_handle_t *cp = checkpoint_create(ctx, CHECKPOINT_OPT_TRANSFER);
  if (cp) checkpoint_save(cp);

  // ---- SAN pass (first exec): sanitizer patches + records; mints kid ----
  KR_DBG("SAN pass launch");
  kr_replaying = 1;
  cudaError_t ret =
      real_cudaLaunchKernel(func, gridDim, blockDim, args, sharedMem, stream);
  if (real_cudaDeviceSynchronize) real_cudaDeviceSynchronize();
  kr_replaying = 0;
  int32_t kid = sanitizer_replay_last_kernel_id_get();  // natural persistent_id
  KR_DBG("SAN pass done");

  // ---- PC pass: memory-stall samples, stamped with the SAME kid ----
  // Detach the sanitizer FIRST: cuptiCheckpointRestore deadlocks against the
  // sanitizer's live device streams/patch buffers, so the restore must run with
  // the sanitizer off (in PC mode).
  KR_DBG("enter_pc_mode");
  kernel_replay_enter_pc_mode(ctx);   // SAN -> PC (detach sanitizer, profiler on)
  KR_DBG("checkpoint_restore");
  if (cp) checkpoint_restore(cp);     // undo the SAN pass's memory effects
  KR_DBG("PC pass launch");
  kr_replaying = 1;
  ret = real_cudaLaunchKernel(func, gridDim, blockDim, args, sharedMem, stream);
  if (real_cudaDeviceSynchronize) real_cudaDeviceSynchronize();
  kr_replaying = 0;
  KR_DBG("pc_drain");
  pc_sampling_drain_kernel(kid);

  KR_DBG("enter_san_mode");
  kernel_replay_enter_san_mode();     // PC -> SAN (revive sanitizer for next kernel)
  if (cp) checkpoint_free(cp);
  KR_DBG("kernel done");
  return ret;
}

// ---------------------------------------------------------------------------
// TENPROF: cudaLaunchKernelExC interposer. Modern PyTorch launches MOST kernels
// through this config-based API; without interposing it, kernel_replay catches
// only the few kernels still using the legacy cudaLaunchKernel (e.g. fill_) and
// silently misses the rest. For an attribute-free launch (numAttrs == 0), ExC is
// exactly equivalent to cudaLaunchKernel(func, gridDim, blockDim, args,
// dynamicSmemBytes, stream) -- so we route it through the SAME, already-verified
// replay controller above (which re-issues via real_cudaLaunchKernel for the SAN
// and PC passes; kr_replaying is 0 here so the nested call does the full replay).
// Launches that actually carry attributes (clusters, programmatic stream
// serialization, ...) are passed straight through UNPROFILED rather than risk an
// inexact classic re-issue.
//
// #undef defends against the per-thread-default-stream macro in cuda_runtime_api.h
// renaming our defined symbol to cudaLaunchKernelExC_ptsz (libtorch imports the
// plain cudaLaunchKernelExC).
#undef cudaLaunchKernelExC
__attribute__((visibility("default")))
cudaError_t
cudaLaunchKernelExC(const cudaLaunchConfig_t *config, const void *func, void **args)
{
  if (!real_cudaLaunchKernelExC)
    real_cudaLaunchKernelExC =
        (cuda_launch_exc_fn_t)dlsym(RTLD_NEXT, "cudaLaunchKernelExC");

  if (kr_debug && kr_active && !kr_replaying) {
    static unsigned long exc_hits = 0, exc_attr = 0;
    exc_hits++; if (config && config->numAttrs != 0) exc_attr++;
    if (exc_hits <= 8 || exc_hits % 100 == 0)
      fprintf(stderr, "[kernel_replay] ExC hit #%lu numAttrs=%u (attr-bearing so far=%lu -> these BYPASS)\n",
              exc_hits, config ? config->numAttrs : 0u, exc_attr);
  }

  if (!kr_active || kr_replaying || !config || config->numAttrs != 0)
    return real_cudaLaunchKernelExC(config, func, args);

  return cudaLaunchKernel(func, config->gridDim, config->blockDim, args,
                          config->dynamicSmemBytes, config->stream);
}

// Total app launches the interposer saw (logged at shutdown for the derisk).
unsigned long
kernel_replay_launch_count(void)
{
  return kr_launch_count;
}

// ---------------------------------------------------------------------------
// TENPROF (Option 1, auditor-forced redirect): hand the auditor the address of
// our launch interposer for `symname` so it can FORCE the app's GOT slot to us.
//
// Background: libhpcrun is preloaded and DEFINES cudaLaunchKernel, but torch
// >= 2.8 references it as the *versioned* `cudaLaunchKernel@libcudart.so.12` and
// the loader binds it straight to libcudart -- the preloaded unversioned def is
// bypassed (confirmed: 0 interposer hits in torch 2.8 vs 8 in 2.7.1, with an
// IDENTICAL R_X86_64_JUMP_SLOT reloc). The auditor's la_symbind64 calls this to
// override that binding for the launch symbols, version-robustly.
//
// Returns our interposer address ONLY when kernel_replay is armed (kr_active),
// so pc_sampling / cpu modes and non-kernel_replay runs keep the default
// binding (libcudart) and are byte-identical. Runs inside the loader's
// la_symbind path: it must do nothing but compare strings and return an address
// (no locks, no allocation, no dlopen).
//
// #undef defends against cuda_runtime_api.h's per-thread-default-stream macros
// renaming cudaLaunchKernel/ExC to their _ptsz forms here.
#undef cudaLaunchKernel
#undef cudaLaunchKernelExC
void *
kernel_replay_launch_interposer(const char *symname)
{
  if (!kr_active || symname == NULL)
    return NULL;  // only redirect in kernel_replay mode
  if (strcmp(symname, "cudaLaunchKernel") == 0 ||
      strcmp(symname, "cudaLaunchKernel_ptsz") == 0)
    return (void *) &cudaLaunchKernel;
  if (strcmp(symname, "cudaLaunchKernelExC") == 0 ||
      strcmp(symname, "cudaLaunchKernelExC_ptsz") == 0)
    return (void *) &cudaLaunchKernelExC;
  return NULL;
}
