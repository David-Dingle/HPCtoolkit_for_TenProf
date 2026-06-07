// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*- // technically C99

//
// CUPTI synchronous sampling via PAPI sample source simple oo interface
//

//******************************************************************************
// system includes
//******************************************************************************

#define _GNU_SOURCE

#include <dlfcn.h>

//******************************************************************************
// libmonitor includes
//******************************************************************************

#include "../libmonitor/monitor.h"

//******************************************************************************
// local includes
//******************************************************************************

#include "../audit/audit-api.h"
#include "../control-knob.h"
#include "../device-finalizers.h"
#include "../gpu/api/nvidia/cuda-api.h"
#include "../gpu/api/nvidia/cupti-api.h"
#include "../gpu/api/nvidia/sanitizer-api.h"  // TENPROF: torch_view sanitizer config
#include "../gpu/api/nvidia/pc-sampling-api.h"  // TENPROF: pc_sampling (new CUPTI API)
#include "../gpu/api/nvidia/kernel-replay-api.h"  // TENPROF: single-run kernel replay
#include "../files.h"  // TENPROF: hpcrun_files_output_directory()
#include "../gpu/common/gpu-monitoring.h"
#include "../gpu/gpu-metrics.h"
#include "../gpu/trace/gpu-trace-api.h"
#include "../messages/messages.h"
#include "../sample_sources_registered.h"
#include "../thread_data.h"
#include "../trace.h"
#include "../utilities/tokenize.h"
#include "common.h"
#include "display.h"
#include "nvidia.h"
#include "sample_source_obj.h"
#include "simple_oo.h"

/******************************************************************************
 * macros
 *****************************************************************************/

#define SOURCE_NAME "cuda"
#define NVIDIA_CUDA "gpu=cuda"
#define NVIDIA_CUDA_PC_SAMPLING "gpu=cuda,pc"
#define NVIDIA_CUDA_NV_LINK "nvlink"
// TENPROF: compute-sanitizer + redshow tensor-attribution event (DrGPUM torch_view).
#define NVIDIA_CUDA_TORCH_VIEW "gpu=cuda,torch_view"
// TENPROF: GPA PC-sampling (Run 1), NEW CUPTI PC-sampling API. Separate from the
// old Activity-API "gpu=cuda,pc" event; a separate run from torch_view.
#define NVIDIA_CUDA_PC_SAMPLING_V2 "gpu=cuda,pc_sampling"
// TENPROF: single-run kernel-replay risk probe. Runs the torch_view (sanitizer +
// patching) path, then at flush tests whether SanitizerDetach releases the CUPTI
// slot so the profiler can init in-process.
#define NVIDIA_CUDA_REPLAY_PROBE "gpu=cuda,replay_probe"
// TENPROF: single-run kernel-replay profile. In ONE process, each kernel is run
// under BOTH PC sampling (memory stalls) and the sanitizer (tensor accesses) by
// replaying it from a CUPTI checkpoint, switching modes with the detach levers.
// Emits both pc_sampling/pc_samples.csv and torch_view; joined on (pystates_hash, pc).
#define NVIDIA_CUDA_KERNEL_REPLAY "gpu=cuda,kernel_replay"

/******************************************************************************
 * local variables
 *****************************************************************************/

// finalizers
static device_finalizer_fn_entry_t device_finalizer_flush;
static device_finalizer_fn_entry_t device_finalizer_shutdown;
static device_finalizer_fn_entry_t device_trace_finalizer_shutdown;

// default trace all activities
// -1: disabled, >0: x ms per activity
static long trace_period = -1;
static long trace_period_default = -1;

#ifdef ENABLE_CUDA_PC_SAMPLING
// -1: disabled, 5-31: period = 2^(period_log)
static long pc_sampling_period = -1;
static long pc_sampling_period_log = -1;
static long pc_sampling_period_log_default = 20;
#endif

static int cupti_enabled_activities = 0;

// event name, which is nvidia-cuda
static char nvidia_name[128];

// TENPROF: compute-sanitizer / redshow (torch_view) configuration.
// Defaults from DrGPUM; knob-based tuning (HPCRUN_SANITIZER_*) is a TODO.
static long block_sampling_frequency = 0;
static long block_sampling_frequency_default = 1;
static int kernel_sampling_frequency = 0;

static const int DEFAULT_GPU_PATCH_RECORD_NUM = 16 * 1024;
static const int DEFAULT_BUFFER_POOL_SIZE = 500;
static const int DEFAULT_APPROX_LEVEL = 0;
static const int DEFAULT_PC_VIEWS = 30;
static const int DEFAULT_MEM_VIEWS = 30;
static const int DEFAULT_KERNEL_SAMPLING_FREQUENCY = 1;
static const int DEFAULT_GPU_ANALYSIS_BLOCKS = 0;
static const int DEFAULT_READ_TRACE_IGNORE = 0;
static const int DEFAULT_DATA_FLOW_HASH = 0;
static const int DEFAULT_LIVENESS_ONGPU = 0;
static const int DEFAULT_TORCH_ANALYSIS = 0;
static const int DEFAULT_TORCH_ANALYSIS_ONGPU = 0;
static const int DEFAULT_TORCH_VIEW_ONGPU = 1;  // TenProf: on-GPU path (CPU path is very slow)

int
sanitizer_block_sampling_frequency_get(void)
{
  return block_sampling_frequency;
}

int
sanitizer_kernel_sampling_frequency_get(void)
{
  return kernel_sampling_frequency;
}

//******************************************************************************
// constants
//******************************************************************************

CUpti_ActivityKind external_correlation_activities[] = {
    CUPTI_ACTIVITY_KIND_EXTERNAL_CORRELATION, CUPTI_ACTIVITY_KIND_INVALID};

CUpti_ActivityKind data_motion_explicit_activities[] = {
    CUPTI_ACTIVITY_KIND_MEMCPY2, CUPTI_ACTIVITY_KIND_MEMCPY, CUPTI_ACTIVITY_KIND_MEMSET,
    // FIXME(keren): memory activity does not have a correlation id
    // CUPTI_ACTIVITY_KIND_MEMORY,
    CUPTI_ACTIVITY_KIND_INVALID};

CUpti_ActivityKind data_motion_implicit_activities[] = {
    CUPTI_ACTIVITY_KIND_UNIFIED_MEMORY_COUNTER, CUPTI_ACTIVITY_KIND_INVALID};

CUpti_ActivityKind kernel_invocation_activities[] = {
    CUPTI_ACTIVITY_KIND_CONCURRENT_KERNEL,
    // CUPTI currently provides host side time stamps for synchronization.
    // CUPTI_ACTIVITY_KIND_SYNCHRONIZATION,
    CUPTI_ACTIVITY_KIND_INVALID};

CUpti_ActivityKind kernel_execution_activities[] = {
    CUPTI_ACTIVITY_KIND_CONTEXT, CUPTI_ACTIVITY_KIND_FUNCTION,
    // FIXME(keren): cupti does not allow the following activities to be profiled with
    // pc sampling CUPTI_ACTIVITY_KIND_GLOBAL_ACCESS, CUPTI_ACTIVITY_KIND_SHARED_ACCESS,
    // CUPTI_ACTIVITY_KIND_BRANCH,
    CUPTI_ACTIVITY_KIND_INVALID};

CUpti_ActivityKind overhead_activities[] = {CUPTI_ACTIVITY_KIND_OVERHEAD,
                                            CUPTI_ACTIVITY_KIND_INVALID};

CUpti_ActivityKind driver_activities[] = {CUPTI_ACTIVITY_KIND_DEVICE,
                                          CUPTI_ACTIVITY_KIND_DRIVER,
                                          CUPTI_ACTIVITY_KIND_INVALID};

CUpti_ActivityKind runtime_activities[] = {CUPTI_ACTIVITY_KIND_DEVICE,
                                           CUPTI_ACTIVITY_KIND_RUNTIME,
                                           CUPTI_ACTIVITY_KIND_INVALID};

typedef enum cupti_activities_flags {
  CUPTI_DATA_MOTION_EXPLICIT = 1,
  CUPTI_DATA_MOTION_IMPLICIT = 2,
  CUPTI_KERNEL_INVOCATION = 4,
  CUPTI_KERNEL_EXECUTION = 8,
  CUPTI_DRIVER = 16,
  CUPTI_RUNTIME = 32,
  CUPTI_OVERHEAD = 64
} cupti_activities_flags_t;

#ifdef ENABLE_CUDA_PC_SAMPLING
int cupti_pc_sampling_period_log_get() { return pc_sampling_period_log; }
#endif

int cupti_trace_period_get() { return trace_period; }

void cupti_enable_activities() {
  TMSG(CUPTI, "Enter cupti_enable_activities");

  cupti_correlation_enable();

#define FORALL_ACTIVITIES(macro)                                                       \
  macro(CUPTI_DATA_MOTION_EXPLICIT, data_motion_explicit_activities)                   \
      macro(CUPTI_KERNEL_INVOCATION, kernel_invocation_activities)                     \
          macro(CUPTI_KERNEL_EXECUTION, kernel_execution_activities)                   \
              macro(CUPTI_DRIVER, driver_activities)                                   \
                  macro(CUPTI_RUNTIME, runtime_activities)                             \
                      macro(CUPTI_OVERHEAD, overhead_activities)

#define CUPTI_SET_ACTIVITIES(activity_kind, activity)                                  \
  if (cupti_enabled_activities & activity_kind) {                                      \
    cupti_monitoring_set(activity, true);                                              \
  }

  FORALL_ACTIVITIES(CUPTI_SET_ACTIVITIES)

  TMSG(CUPTI, "Exit cupti_enable_activities");
}

//******************************************************************************
// interface operations
//******************************************************************************

static void METHOD_FN(init) {
  self->state = INIT;

  control_knob_register("HPCRUN_CUDA_DEVICE_BUFFER_SIZE", "8388608", ck_int);

  // Note: no longer used since CUDA 12.3
  control_knob_register("HPCRUN_CUDA_DEVICE_SEMAPHORE_SIZE", "65536", ck_int);

  control_knob_register("HPCRUN_CUDA_KERNEL_SERIALIZATION", "FALSE", ck_string);

  // TENPROF: compute-sanitizer / redshow (torch_view) tuning knobs. Override at
  // run time with `-ck NAME=VALUE` (e.g. -ck HPCRUN_SANITIZER_TORCH_VIEW_ONGPU=0
  // to use the CPU analysis path). Defaults match the TenProf DEFAULT_* values.
  control_knob_register("HPCRUN_SANITIZER_GPU_PATCH_RECORD_NUM", "16384", ck_int);
  control_knob_register("HPCRUN_SANITIZER_BUFFER_POOL_SIZE", "500", ck_int);
  control_knob_register("HPCRUN_SANITIZER_APPROX_LEVEL", "0", ck_int);
  control_knob_register("HPCRUN_SANITIZER_PC_VIEWS", "30", ck_int);
  control_knob_register("HPCRUN_SANITIZER_MEM_VIEWS", "30", ck_int);
  control_knob_register("HPCRUN_SANITIZER_GPU_ANALYSIS_BLOCKS", "0", ck_int);
  control_knob_register("HPCRUN_SANITIZER_READ_TRACE_IGNORE", "0", ck_int);
  control_knob_register("HPCRUN_SANITIZER_DATA_FLOW_HASH", "0", ck_int);
  control_knob_register("HPCRUN_SANITIZER_LIVENESS_ONGPU", "0", ck_int);
  control_knob_register("HPCRUN_SANITIZER_TORCH_ANALYSIS", "0", ck_int);
  control_knob_register("HPCRUN_SANITIZER_TORCH_ANALYSIS_ONGPU", "0", ck_int);
  control_knob_register("HPCRUN_SANITIZER_TORCH_VIEW", "1", ck_int);
  control_knob_register("HPCRUN_SANITIZER_TORCH_VIEW_ONGPU", "1", ck_int);
  control_knob_register("HPCRUN_SANITIZER_KERNEL_SAMPLING_FREQUENCY", "1", ck_int);
  control_knob_register("HPCRUN_SANITIZER_DEFAULT_TYPE", "", ck_string);
  control_knob_register("HPCRUN_SANITIZER_WHITELIST", "", ck_string);
  control_knob_register("HPCRUN_SANITIZER_BLACKLIST", "", ck_string);

  // Reset cupti flags
  cupti_device_init();

  // Init records
  gpu_trace_init();
}

static void METHOD_FN(thread_init) { TMSG(CUDA, "thread_init"); }

static void METHOD_FN(thread_init_action) { TMSG(CUDA, "thread_init_action"); }
static void METHOD_FN(start) {
  TMSG(CUDA, "start");
  TD_GET(ss_state)[self->sel_idx] = START;
}

static void METHOD_FN(thread_fini_action) { TMSG(CUDA, "thread_fini_action"); }

static void METHOD_FN(stop) {
  hpcrun_get_thread_data();

  TD_GET(ss_state)[self->sel_idx] = STOP;
}

static void METHOD_FN(shutdown) { self->state = UNINIT; }

static bool METHOD_FN(supports_event, const char* ev_str) {
  return hpcrun_ev_is(ev_str, NVIDIA_CUDA) ||
         hpcrun_ev_is(ev_str, NVIDIA_CUDA_PC_SAMPLING) ||
         hpcrun_ev_is(ev_str, NVIDIA_CUDA_NV_LINK) ||
         hpcrun_ev_is(ev_str, NVIDIA_CUDA_TORCH_VIEW) ||
         hpcrun_ev_is(ev_str, NVIDIA_CUDA_PC_SAMPLING_V2) ||
         hpcrun_ev_is(ev_str, NVIDIA_CUDA_REPLAY_PROBE) ||
         hpcrun_ev_is(ev_str, NVIDIA_CUDA_KERNEL_REPLAY);
}

// FIXME: The contents of this function (and potentially the entire sample source
//        callback set) should be rearranged to better handle fork().
// As part of fork() handling, the CUPTI sample source is shut down nearly
// completely, and doesn't get started again upon a call to gen_event_set below.
// As such, after a fork() no CUPTI data is processed even though CUPTI activities
// are delivered, resulting in (at best) mysteriously blank trace lines.
//
// The current hotfix is to not zero out as much in cupti_device_init (called
// by init above, called by the post-fork() hook in main.c). For PyTorch it
// functions sufficiently for testing purposes.
//
// A proper fix will require investigation and reevaluation of the design for
// sample sources' lifetimes.

// TENPROF: set up the compute-sanitizer + redshow torch_view path, tuned by the
// HPCRUN_SANITIZER_* control knobs (registered in METHOD_FN(init), overridable with
// -ck). This replaces the CUPTI-activity setup for the gpu=cuda,torch_view event.
static void
nvidia_setup_torch_view(void)
{
  // TENPROF: initialize the GPU metric subsystem (DrGPUM calls this for ALL
  // events, before the per-event branches). Without it, the GPU correlation
  // callback's hpcrun_sample_callpath segfaults in hpcrun_new_metric_data_list
  // (no registered metrics) -> infinite segv/longjmp loop -> teardown hang.
  gpu_metrics_default_enable();
  gpu_metrics_KINFO_enable();

#ifndef HPCRUN_STATIC_LINK
  if (sanitizer_bind()) {
    EEMSG("hpcrun: unable to bind to NVIDIA Sanitizer library %s\n", dlerror());
    auditor_exports()->exit(-1);
  }
#endif

  // TENPROF: tuning via -ck HPCRUN_SANITIZER_* control knobs (registered in
  // METHOD_FN(init); -ck/env overrides the registered defaults). Locals are
  // pre-seeded with DEFAULT_* so they stay sane even if a knob isn't registered.
  int gpu_patch_record_num = DEFAULT_GPU_PATCH_RECORD_NUM;
  int buffer_pool_size     = DEFAULT_BUFFER_POOL_SIZE;
  int approx_level         = DEFAULT_APPROX_LEVEL;
  int pc_views             = DEFAULT_PC_VIEWS;
  int mem_views            = DEFAULT_MEM_VIEWS;
  int gpu_analysis_blocks  = DEFAULT_GPU_ANALYSIS_BLOCKS;
  int read_trace_ignore    = DEFAULT_READ_TRACE_IGNORE;
  int data_flow_hash       = DEFAULT_DATA_FLOW_HASH;
  int liveness_ongpu       = DEFAULT_LIVENESS_ONGPU;
  int torch_analysis       = DEFAULT_TORCH_ANALYSIS;
  int torch_analysis_ongpu = DEFAULT_TORCH_ANALYSIS_ONGPU;
  int torch_view           = 1;  // the gpu=cuda,torch_view event implies torch_view on
  int torch_view_ongpu     = DEFAULT_TORCH_VIEW_ONGPU;  // TenProf default: on-GPU path
  char *data_type = NULL, *whitelist = NULL, *blacklist = NULL;
  kernel_sampling_frequency = DEFAULT_KERNEL_SAMPLING_FREQUENCY;

  control_knob_value_get_int("HPCRUN_SANITIZER_GPU_PATCH_RECORD_NUM", &gpu_patch_record_num);
  control_knob_value_get_int("HPCRUN_SANITIZER_BUFFER_POOL_SIZE", &buffer_pool_size);
  control_knob_value_get_int("HPCRUN_SANITIZER_APPROX_LEVEL", &approx_level);
  control_knob_value_get_int("HPCRUN_SANITIZER_PC_VIEWS", &pc_views);
  control_knob_value_get_int("HPCRUN_SANITIZER_MEM_VIEWS", &mem_views);
  control_knob_value_get_int("HPCRUN_SANITIZER_GPU_ANALYSIS_BLOCKS", &gpu_analysis_blocks);
  control_knob_value_get_int("HPCRUN_SANITIZER_READ_TRACE_IGNORE", &read_trace_ignore);
  control_knob_value_get_int("HPCRUN_SANITIZER_DATA_FLOW_HASH", &data_flow_hash);
  control_knob_value_get_int("HPCRUN_SANITIZER_LIVENESS_ONGPU", &liveness_ongpu);
  control_knob_value_get_int("HPCRUN_SANITIZER_TORCH_ANALYSIS", &torch_analysis);
  control_knob_value_get_int("HPCRUN_SANITIZER_TORCH_ANALYSIS_ONGPU", &torch_analysis_ongpu);
  control_knob_value_get_int("HPCRUN_SANITIZER_TORCH_VIEW", &torch_view);
  control_knob_value_get_int("HPCRUN_SANITIZER_TORCH_VIEW_ONGPU", &torch_view_ongpu);
  control_knob_value_get_int("HPCRUN_SANITIZER_KERNEL_SAMPLING_FREQUENCY", &kernel_sampling_frequency);
  control_knob_value_get_string("HPCRUN_SANITIZER_DEFAULT_TYPE", &data_type);
  control_knob_value_get_string("HPCRUN_SANITIZER_WHITELIST", &whitelist);
  control_knob_value_get_string("HPCRUN_SANITIZER_BLACKLIST", &blacklist);
  // An empty knob string means "unset" -> pass NULL.
  if (data_type && *data_type == '\0') data_type = NULL;
  if (whitelist && *whitelist == '\0') whitelist = NULL;
  if (blacklist && *blacklist == '\0') blacklist = NULL;

  sanitizer_function_config(whitelist, blacklist);
  sanitizer_buffer_config(gpu_patch_record_num, buffer_pool_size);
  sanitizer_approx_level_config(approx_level);
  sanitizer_views_config(pc_views, mem_views);
  sanitizer_data_type_config(data_type);
  sanitizer_gpu_analysis_config(gpu_analysis_blocks);
  sanitizer_read_trace_ignore_config(read_trace_ignore);
  sanitizer_data_flow_hash_config(data_flow_hash);
  sanitizer_liveness_ongpu_config(liveness_ongpu);
  sanitizer_torch_analysis_config(torch_analysis);
  sanitizer_torch_analysis_ongpu_config(torch_analysis_ongpu);
  sanitizer_torch_view_config(torch_view);
  sanitizer_torch_view_ongpu_config(torch_view_ongpu);

  block_sampling_frequency = block_sampling_frequency_default;
  srand(time(0));

  device_finalizer_flush.fn = sanitizer_device_flush;
  device_finalizer_register(device_finalizer_type_flush, &device_finalizer_flush);
  device_finalizer_shutdown.fn = sanitizer_device_shutdown;
  device_finalizer_register(device_finalizer_type_shutdown, &device_finalizer_shutdown);

  set_init_analysis(REDSHOW_TORCH_VIEW_ANALYSIS);
  sanitizer_callbacks_subscribe();
  sanitizer_process_init();
}

// TENPROF: set up the NEW CUPTI PC-sampling collector (GPA merge, Run 1). Like
// torch_view, this drives its own CUPTI usage (PC-sampling profiler + launch
// callbacks) instead of the normal CUPTI-activity path, so it returns before the
// activity init tail and never calls cupti_enable_activities().
static device_finalizer_fn_entry_t pc_sampling_finalizer_flush;
static device_finalizer_fn_entry_t pc_sampling_finalizer_shutdown;
static device_finalizer_fn_entry_t replay_probe_finalizer; // TENPROF: kernel-replay risk probe

// TENPROF: the PC-sampling infrastructure shared by the pc_sampling and
// kernel_replay events: GPU metrics, CUPTI bind, torch-monitor Python state,
// output dir, and the flush/shutdown finalizers. Does NOT subscribe the launch
// callback -- the caller chooses the interceptor (pc_sampling uses its own;
// kernel_replay owns the single CUPTI subscriber via kernel_replay).
static void
nvidia_setup_pc_sampling_infra(void)
{
  // Match torch_view: bring up the GPU metric subsystem so any gpu correlation
  // path that runs has registered metrics (avoids a null-metric segfault).
  gpu_metrics_default_enable();
  gpu_metrics_KINFO_enable();

  if (pc_sampling_bind()) {
    EEMSG("hpcrun: unable to bind to CUPTI PC sampling\n");
    auditor_exports()->exit(-1);
  }

  pc_sampling_python_state_init();
  pc_sampling_output_dir_config(hpcrun_files_output_directory());

  pc_sampling_finalizer_flush.fn = pc_sampling_device_flush;
  device_finalizer_register(device_finalizer_type_flush, &pc_sampling_finalizer_flush);
  pc_sampling_finalizer_shutdown.fn = pc_sampling_device_shutdown;
  device_finalizer_register(device_finalizer_type_shutdown,
                            &pc_sampling_finalizer_shutdown);
}

static void
nvidia_setup_pc_sampling(void)
{
  nvidia_setup_pc_sampling_infra();
  pc_sampling_callbacks_subscribe();  // pc_sampling's own launch interceptor
}

// TENPROF: single-run kernel-replay setup. Combines the sanitizer/torch_view
// path (SAN-pass tensor accesses; also subscribes the sanitizer so the process
// starts in SAN mode) with the PC-sampling infra (PC-pass stalls), then installs
// the kernel-replay launch interceptor that drives the per-kernel checkpoint
// replay and PC<->SAN mode switching.
static void
nvidia_setup_kernel_replay(void)
{
  nvidia_setup_torch_view();        // sanitizer config + subscribe (SAN mode)
  nvidia_setup_pc_sampling_infra(); // PC sampling bring-up + finalizers
  kernel_replay_init(NULL);         // bind detach levers; record SAN start mode
  kernel_replay_arm();              // arm the cudaLaunchKernel interposer
}

static void
METHOD_FN(process_event_list)
{
  int nevents = (self->evl).nevents;

  TMSG(CUDA, "nevents = %d", nevents);
  hpcrun_set_trace_metric(HPCRUN_GPU_TRACE_FLAG);

  // Fetch the event string for the sample source
  // only one event is allowed
  char* evlist = METHOD_CALL(self, get_event_str);
  char* event = start_tok(evlist);

  long int value = 0;

  hpcrun_extract_ev_thresh(event, sizeof(nvidia_name), nvidia_name, &value,
                           GPU_SAMPLING_PERIOD_UNSPECIFIED);

  for (; event != NULL; event = next_tok()) {
    if (hpcrun_ev_is(event, NVIDIA_CUDA)) {
      trace_period =
          (value == GPU_SAMPLING_PERIOD_UNSPECIFIED) ? trace_period_default : value;
      gpu_monitoring_trace_sampling_period_set(trace_period);
    }
    else if (hpcrun_ev_is(event, NVIDIA_CUDA_PC_SAMPLING)) {
#ifdef ENABLE_CUDA_PC_SAMPLING
      pc_sampling_period_log =
          (value == GPU_SAMPLING_PERIOD_UNSPECIFIED) ?
          pc_sampling_period_log_default : value;

      pc_sampling_period = 1 << pc_sampling_period_log;

      gpu_monitoring_instruction_sampling_period_set(pc_sampling_period);

      gpu_metrics_GPU_CYCLES_TYPE_enable(true); // gpu cycles
      gpu_metrics_GPU_INST_enable(); // instruction counts
      gpu_metrics_GPU_INST_TYPE_enable(NVIDIA_GPU); // instruction type metrics
      gpu_metrics_GPU_INST_STALL_enable(NVIDIA_GPU); // stall metrics
      gpu_metrics_GPU_INST_STALL_enable(NVIDIA_GPU); // stall metrics
      gpu_metrics_GPU_TopDown_create();

      gpu_metrics_GSAMP_enable(); // GPU utilization from sampling

      // pc sampling cannot be on with concurrent kernels
      kernel_invocation_activities[0] = CUPTI_ACTIVITY_KIND_KERNEL;
#else
      // cuda pc sampling not available
      hpcrun_ssfail_unsupported(SOURCE_NAME, NVIDIA_CUDA_PC_SAMPLING);
#endif
    }
    else if (hpcrun_ev_is(event, NVIDIA_CUDA_NV_LINK)) {
      gpu_metrics_GXFER_enable();
    }
  }

  // TENPROF: torch_view drives the compute-sanitizer/redshow path instead of CUPTI
  // activities, so set it up and return before the CUPTI finalizer/init tail below.
  if (hpcrun_ev_is(nvidia_name, NVIDIA_CUDA_TORCH_VIEW)) {
    nvidia_setup_torch_view();
    return;
  }

  // TENPROF: pc_sampling drives the NEW CUPTI PC-sampling API + its own launch
  // callbacks; like torch_view it bypasses the CUPTI-activity init tail.
  if (hpcrun_ev_is(nvidia_name, NVIDIA_CUDA_PC_SAMPLING_V2)) {
    nvidia_setup_pc_sampling();
    return;
  }

  // TENPROF: kernel-replay risk probe. Run the torch_view sanitizer+patching
  // path, then at flush test SanitizerDetach -> cuptiProfilerInitialize in-proc.
  // TENPROF: single-run kernel replay -- both PC sampling and the sanitizer in
  // one process via per-kernel checkpoint replay. Drives its own CUPTI subscriber
  // and sanitizer, so it bypasses the CUPTI-activity init tail too.
  if (hpcrun_ev_is(nvidia_name, NVIDIA_CUDA_KERNEL_REPLAY)) {
    nvidia_setup_kernel_replay();
    return;
  }

  if (hpcrun_ev_is(nvidia_name, NVIDIA_CUDA_REPLAY_PROBE)) {
    nvidia_setup_torch_view();
    replay_probe_finalizer.fn = pc_sampling_replay_probe;
    device_finalizer_register(device_finalizer_type_flush, &replay_probe_finalizer);
    return;
  }

  gpu_metrics_default_enable();
  gpu_metrics_KINFO_enable();

  // Register hpcrun callbacks
  device_finalizer_flush.fn = cupti_device_flush;
  device_finalizer_register(device_finalizer_type_flush, &device_finalizer_flush);

  device_finalizer_shutdown.fn = cupti_device_shutdown;
  device_finalizer_register(device_finalizer_type_shutdown, &device_finalizer_shutdown);

  // Get control knobs
  int device_buffer_size;
  if (control_knob_value_get_int("HPCRUN_CUDA_DEVICE_BUFFER_SIZE",
                                 &device_buffer_size) != 0)
    auditor_exports()->exit(-1);

  // Note: no longer used since CUDA 12.3
  int device_semaphore_size;
  if (control_knob_value_get_int("HPCRUN_CUDA_DEVICE_SEMAPHORE_SIZE",
                                 &device_semaphore_size) != 0)
    auditor_exports()->exit(-1);

  char* kernel_serialization = NULL;
  if (control_knob_value_get_string("HPCRUN_CUDA_KERNEL_SERIALIZATION",
                                    &kernel_serialization) != 0)
    auditor_exports()->exit(-1);

  TMSG(CUDA, "Device buffer size %d", device_buffer_size);
  TMSG(CUDA, "Device semaphore size %d", device_semaphore_size);
  TMSG(CUDA, "Kernel serialization %s", kernel_serialization);

  // By default we enable concurrent kernel monitoring,
  // which instruments the begin and exit of a block to measure running time.
  // It introduces not neglibile overhead if a kernel has many short-lived blocks.
  // Force kernels to serialize will reduce the measurement overhead and improve
  // accuracy for applications that use a single stream.
  if (strcmp(kernel_serialization, "TRUE") == 0) {
    kernel_invocation_activities[0] = CUPTI_ACTIVITY_KIND_KERNEL;
  }

  monitor_disable_new_threads();

  cupti_device_buffer_config(device_buffer_size, device_semaphore_size);

  // Register cupti callbacks
  cupti_init();
  cupti_callbacks_subscribe();
  cupti_start();

  // Set enabling activities
  cupti_enabled_activities |= CUPTI_DRIVER;
  cupti_enabled_activities |= CUPTI_RUNTIME;
  cupti_enabled_activities |= CUPTI_KERNEL_EXECUTION;
  cupti_enabled_activities |= CUPTI_KERNEL_INVOCATION;
  cupti_enabled_activities |= CUPTI_DATA_MOTION_EXPLICIT;
  cupti_enabled_activities |= CUPTI_OVERHEAD;

  // Register shutdown functions to write trace files
  device_trace_finalizer_shutdown.fn = gpu_trace_fini;
  device_finalizer_register(device_finalizer_type_shutdown,
                            &device_trace_finalizer_shutdown);

  monitor_enable_new_threads();
}

static void METHOD_FN(finalize_event_list) {
  // TENPROF: torch_view drives the compute-sanitizer/redshow path, not CUPTI
  // activities, so it must NOT call cupti_enable_activities() (which would also
  // collide with PyTorch's CUPTI subscriber -> CUPTI_ERROR_MULTIPLE_SUBSCRIBERS).
  if (hpcrun_ev_is(nvidia_name, NVIDIA_CUDA_TORCH_VIEW)) return;
  // TENPROF: pc_sampling uses the profiler-target PC-sampling API, which is
  // incompatible with CUPTI activities; do not enable them.
  if (hpcrun_ev_is(nvidia_name, NVIDIA_CUDA_PC_SAMPLING_V2)) return;
  if (hpcrun_ev_is(nvidia_name, NVIDIA_CUDA_REPLAY_PROBE)) return;
  if (hpcrun_ev_is(nvidia_name, NVIDIA_CUDA_KERNEL_REPLAY)) return;
  cupti_enable_activities();
}

static void
METHOD_FN(gen_event_set)
{
}

static void METHOD_FN(display_events) {

  display_header(stdout, "Available events for monitoring CUDA on NVIDIA GPUs");

  display_header_event(stdout);

  display_event_info(stdout, NVIDIA_CUDA,
    "Comprehensive operation-level monitoring of CUDA on NVIDIA GPUs. "
    "Collect timing information on GPU kernel invocations, "
    "memory copies (implicit and explicit), driver and runtime "
    "activity, and overhead.");

#ifdef ENABLE_CUDA_PC_SAMPLING
  display_event_info(stdout, NVIDIA_CUDA_PC_SAMPLING "[@k]",
    "Comprehensive monitoring on an NVIDIA GPU as described above"
    "with the addition of PC sampling. NVIDIA's hardware support for "
    "PC sampling measures instruction issues, stalls, and stall reasons. "
    "The sampling period is 2^k instructions [Default k=20]. NVIDIA's PC sampling also "
    "records aggregate statistics about the TOTAL number of samples measured, "
    "the number of samples EXPECTED, and the number of samples DROPPED. "
    "GPU utilization for a kernel is computed as 100*(TOTAL+DROPPED)/EXPECTED.");
#else
  printf("Note: '%s' is not supported on CUDA >= 13\n\n", NVIDIA_CUDA_PC_SAMPLING);
#endif
}

//******************************************************************************
// object
//******************************************************************************

#define ss_name nvidia_gpu
#define ss_cls SS_HARDWARE
#define ss_sort_order 20

#include "ss_obj.h"
