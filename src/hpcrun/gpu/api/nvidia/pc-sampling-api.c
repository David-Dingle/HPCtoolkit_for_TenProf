// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// TenProf: NEW CUPTI PC Sampling API collector (GPA merge, Run 1). See header.
//
// Collection mechanics validated standalone in playground/pc_sampling_probe/:
//  - KERNEL_SERIALIZED mode => each PC record has a valid per-kernel
//    correlationId + cubinCrc + pcOffset + stallReason[].
//  - the SAMPLING_DATA_BUFFER config buffer MUST differ from the
//    cuptiPCSamplingGetData buffer, else 0 samples.
//  - CUPTI launch callbacks coexist with PC sampling and their correlationId
//    equals the PC record's correlationId (the GPA external_id seam).
//
// NOTE: this file is intentionally standalone-ish; the hpcrun CCT-handle hook
// (pc_sampling_launch_callpath) is the one integration point to finalize when
// wiring into the build.

#define _GNU_SOURCE

#include "pc-sampling-api.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <cuda.h>
#include <cupti_pcsampling.h>
#include <cupti_profiler_target.h>
#include <cupti.h>

// torch-monitor: Python state (same library redshow links for torch_view)
#include "torch_monitor.h"

// TenProf: sanitizer detach/re-attach levers (single-run kernel-replay)
#include "sanitizer-detach.h"

//******************************************************************************
// macros
//******************************************************************************

#define PC_COLLECT_NUM     16384
#define MAX_PY_STATES      128
#define PC_LOG_NAME        "pc_samples.csv"

#define PCS_CALL(fn, args)                                                      \
  do {                                                                          \
    CUptiResult _s = fn args;                                                   \
    if (_s != CUPTI_SUCCESS) {                                                  \
      const char *_m = NULL;                                                    \
      cuptiGetResultString(_s, &_m);                                            \
      fprintf(stderr, "[pc_sampling] %s failed: %s (%d)\n", #fn,                \
              _m ? _m : "?", (int)_s);                                          \
    }                                                                           \
  } while (0)

//******************************************************************************
// local data
//******************************************************************************

// correlationId -> pystates_hash captured at launch. The join with torch_view is
// on (pystates_hash, pc) exactly like DrGPUM (cct is NOT a join key).
typedef struct corr_entry_s {
  uint32_t correlation_id;
  uint64_t pystates_hash;
  struct corr_entry_s *next;
} corr_entry_t;

#define CORR_BUCKETS 4096
static corr_entry_t *corr_table[CORR_BUCKETS];
static pthread_mutex_t corr_lock = PTHREAD_MUTEX_INITIALIZER;

static CUcontext pc_context;
static bool pc_enabled = false;

// Current Python-state hash, set at each aten-op ENTER by the torch-monitor
// callback and read by the (same-thread) launch callback. See pc_sampling_torch_cb.
static __thread uint64_t tls_pystates_hash = 0;

// stall-reason table (runtime strings) + which indices are memory-related
static size_t num_stall_reasons = 0;
static uint32_t *stall_reason_index = NULL;
static char **stall_reason_name = NULL;
static bool *stall_reason_is_mem = NULL;

// Overhead reduction: collect ONLY the memory stall reasons (scoreboard/throttle/
// drain) the blame-shift uses -- configured into CUPTI via the STALL_REASON
// attribute so the hardware never collects the rest (smaller records + less CPU).
static uint32_t *mem_stall_index = NULL;   // CUPTI indices of the mem stall reasons
static size_t num_mem_stall_reasons = 0;
// Sampling period exponent: the period is 2^pc_sampling_period cycles. Default 12
// (= 4096 cycles, matching DrGPUM); CUPTI's unset default is an SM-based value
// that over-samples on a 128-SM GPU. Override with HPCRUN_PC_SAMPLING_PERIOD.
static uint32_t pc_sampling_period = 12;

// the two required buffers (config vs getdata) -- see playground note
static CUpti_PCSamplingData cfg_buffer;   // SAMPLING_DATA_BUFFER (continuous)
static CUpti_PCSamplingData get_buffer;   // cuptiPCSamplingGetData target

static char output_dir[2048];
// TENPROF kernel_replay: kernel id + pystates_hash stamped on drained rows. The
// (pystates_hash, pc) pair is the canonical join with torch_view -- it aggregates
// stalls across every invocation of the same Python code location. In single-run
// kernel_replay torch-monitor is owned by redshow (sole subscriber), so we don't
// add a second callback; instead the kernel-replay interposer (which runs INSIDE
// the aten op, sharing redshow's live torch-monitor state) captures the hash via
// pc_sampling_capture_hash() and the drain stamps pc_current_hash.
static int32_t pc_current_kid = 0;
static uint64_t pc_current_hash = 0;
static FILE *pc_log = NULL;
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;

static CUpti_SubscriberHandle pc_subscriber;

//******************************************************************************
// correlation map
//******************************************************************************

static void
corr_insert(uint32_t cid, uint64_t hash)
{
  corr_entry_t *e = (corr_entry_t *)malloc(sizeof(corr_entry_t));
  e->correlation_id = cid;
  e->pystates_hash = hash;
  pthread_mutex_lock(&corr_lock);
  unsigned b = cid % CORR_BUCKETS;
  e->next = corr_table[b];
  corr_table[b] = e;
  pthread_mutex_unlock(&corr_lock);
}

static bool
corr_lookup(uint32_t cid, uint64_t *hash)
{
  pthread_mutex_lock(&corr_lock);
  for (corr_entry_t *e = corr_table[cid % CORR_BUCKETS]; e; e = e->next) {
    if (e->correlation_id == cid) {
      *hash = e->pystates_hash;
      pthread_mutex_unlock(&corr_lock);
      return true;
    }
  }
  pthread_mutex_unlock(&corr_lock);
  return false;
}

//******************************************************************************
// pystates_hash -- MUST match redshow torch_view.cpp exactly (so the two runs
// join). Recipe: concat over the Python stack of
//   file_name + function_name + str(function_first_lineno) + str(lineno)
// with a special case: for state 0, if function_name contains '^', use the
// substring before '^'. Hash with std::hash<std::string> == this FNV-equivalent?
// redshow uses libstdc++ std::hash<string> (MurmurHash2/64A). We reproduce that
// by calling into a tiny C++ shim is overkill; instead we build the SAME string
// and apply the SAME std::hash. Since this .c is compiled as C, the hash is
// implemented in pc-sampling-hash.cpp (std::hash<std::string>) -- declared here.
//******************************************************************************

extern uint64_t pc_sampling_std_string_hash(const char *s, size_t n);

static uint64_t
compute_pystates_hash(void)
{
  torch_monitor_python_state_t states[MAX_PY_STATES];
  size_t n = 0;
  if (torch_monitor_python_state_get(MAX_PY_STATES, states, &n) !=
          TORCH_MONITOR_STATUS_SUCCESS ||
      n == 0) {
    return 0;
  }

  // build all_states exactly as redshow does
  char *buf = NULL;
  size_t cap = 0, len = 0;
#define APP(str)                                                               \
  do {                                                                         \
    size_t _l = strlen(str);                                                   \
    if (len + _l + 1 > cap) {                                                  \
      cap = (len + _l + 1) * 2;                                                \
      buf = (char *)realloc(buf, cap);                                         \
    }                                                                          \
    memcpy(buf + len, (str), _l);                                             \
    len += _l;                                                                 \
    buf[len] = '\0';                                                           \
  } while (0)

  for (size_t i = 0; i < n; i++) {
    APP(states[i].file_name ? states[i].file_name : "");
    if (i == 0 && states[0].function_name &&
        strchr(states[0].function_name, '^')) {
      // substring before '^'
      const char *fn = states[0].function_name;
      size_t pre = (size_t)(strchr(fn, '^') - fn);
      char *tmp = (char *)malloc(pre + 1);
      memcpy(tmp, fn, pre);
      tmp[pre] = '\0';
      APP(tmp);
      free(tmp);
    } else {
      APP(states[i].function_name ? states[i].function_name : "");
    }
    char num[32];
    // redshow uses std::to_string(size_t); match exactly so the hash joins.
    snprintf(num, sizeof(num), "%zu", states[i].function_first_lineno);
    APP(num);
    snprintf(num, sizeof(num), "%zu", states[i].lineno);
    APP(num);
  }
#undef APP

  uint64_t h = buf ? pc_sampling_std_string_hash(buf, len) : 0;
  free(buf);
  return h;
}

// Record correlationId -> current-thread pystates_hash. Exposed so the
// kernel-replay launch interceptor (which owns the single CUPTI subscriber) can
// reuse pc-sampling's correlation map without a second cuptiSubscribe.
void
pc_sampling_record_launch(uint32_t correlation_id)
{
  corr_insert(correlation_id, tls_pystates_hash);
}

//******************************************************************************
// CUPTI launch callback: stamp correlationId -> pystates_hash. The join with
// torch_view is on (pystates_hash, pc), so no host-unwind/CCT is needed here.
// PC sampling is enabled lazily on the first launch, when a CUDA context exists.
//******************************************************************************

static void pc_sampling_enable(void *context); // lazy-enabled on first launch
static void pc_sampling_drain(void);

static void CUPTIAPI
pc_sampling_launch_cb(void *ud, CUpti_CallbackDomain domain,
                      CUpti_CallbackId cbid, const CUpti_CallbackData *cbinfo)
{
  (void)ud; (void)domain; (void)cbid;
  if (cbinfo->callbackSite != CUPTI_API_ENTER) return;
  // Enable PC sampling lazily on the first launch, using the launch's own
  // context (avoids a libcuda link for cuCtxGetCurrent).
  if (!pc_enabled && cbinfo->context) pc_sampling_enable(cbinfo->context);
  corr_insert(cbinfo->correlationId, tls_pystates_hash);
}

//******************************************************************************
// buffer allocation
//******************************************************************************

static void
alloc_pc_buffer(CUpti_PCSamplingData *d)
{
  d->size = sizeof(CUpti_PCSamplingData);
  d->collectNumPcs = PC_COLLECT_NUM;
  d->pPcData = (CUpti_PCSamplingPCData *)calloc(d->collectNumPcs,
                                                sizeof(CUpti_PCSamplingPCData));
  for (size_t i = 0; i < d->collectNumPcs; i++)
    d->pPcData[i].stallReason = (CUpti_PCSamplingStallReason *)calloc(
        num_stall_reasons, sizeof(CUpti_PCSamplingStallReason));
}

//******************************************************************************
// interface
//******************************************************************************

int
pc_sampling_bind(void)
{
  // CUPTI is dlopen'd by cupti-api.c; the new pcsampling/profiler entry points
  // resolve from the same libcupti. Nothing extra to bind here when linked.
  return 0;
}

// The Python state is only reliably available DURING a torch-monitor callback
// (the RecordFunction scope), not at cudaLaunchKernel time. So we compute the
// pystates_hash here at each aten-op ENTER and stash it thread-locally; the
// launch callback (same thread, synchronous dispatch) reads it. This mirrors
// where redshow's torch_view computes its pytates_hash, so the keys match.
static void
pc_sampling_torch_cb(torch_monitor_callback_site_t site,
                     torch_monitor_callback_data_t *data)
{
  (void)data;
  if (site == TORCH_MONITOR_CALLBACK_ENTER)
    tls_pystates_hash = compute_pystates_hash();
}

void
pc_sampling_python_state_init(void)
{
  // Mirror redshow's known-good order: domain_enable -> callback_subscribe -> init.
  torch_monitor_domain_enable(TORCH_MONITOR_DOMAIN_FUNCTION);
  torch_monitor_callback_subscribe(pc_sampling_torch_cb);
  torch_monitor_init();
}

void
pc_sampling_output_dir_config(const char *measurements_dir)
{
  snprintf(output_dir, sizeof(output_dir), "%s", measurements_dir ? measurements_dir : ".");
}

void
pc_sampling_callbacks_subscribe(void)
{
  PCS_CALL(cuptiSubscribe, (&pc_subscriber,
                            (CUpti_CallbackFunc)pc_sampling_launch_cb, NULL));
  PCS_CALL(cuptiEnableCallback, (1, pc_subscriber, CUPTI_CB_DOMAIN_RUNTIME_API,
                                 CUPTI_RUNTIME_TRACE_CBID_cudaLaunchKernel_v7000));
  PCS_CALL(cuptiEnableCallback, (1, pc_subscriber, CUPTI_CB_DOMAIN_DRIVER_API,
                                 CUPTI_DRIVER_TRACE_CBID_cuLaunchKernel));
}

static bool pc_onetime = false; // stall table / buffers / log set up once

static void
pc_sampling_enable(void *context)
{
  pc_context = (CUcontext)context;

  CUpti_Profiler_Initialize_Params pinit = {CUpti_Profiler_Initialize_Params_STRUCT_SIZE};
  PCS_CALL(cuptiProfilerInitialize, (&pinit));

  CUpti_PCSamplingEnableParams en = {0};
  en.size = CUpti_PCSamplingEnableParamsSize;
  en.ctx = pc_context;
  PCS_CALL(cuptiPCSamplingEnable, (&en));

  // One-time: stall-reason table + collection buffers + the log. (For the
  // kernel-replay cycle, mode_on/off is called repeatedly; only profilerInit /
  // PCSamplingEnable / SetConfig / Start re-run each time.)
  if (!pc_onetime) {
    CUpti_PCSamplingGetNumStallReasonsParams nsr = {0};
    nsr.size = CUpti_PCSamplingGetNumStallReasonsParamsSize;
    nsr.ctx = pc_context;
    nsr.numStallReasons = &num_stall_reasons;
    PCS_CALL(cuptiPCSamplingGetNumStallReasons, (&nsr));

    stall_reason_index = (uint32_t *)calloc(num_stall_reasons, sizeof(uint32_t));
    stall_reason_name = (char **)calloc(num_stall_reasons, sizeof(char *));
    stall_reason_is_mem = (bool *)calloc(num_stall_reasons, sizeof(bool));
    for (size_t i = 0; i < num_stall_reasons; i++)
      stall_reason_name[i] = (char *)calloc(CUPTI_STALL_REASON_STRING_SIZE, 1);

    CUpti_PCSamplingGetStallReasonsParams srp = {0};
    srp.size = CUpti_PCSamplingGetStallReasonsParamsSize;
    srp.ctx = pc_context;
    srp.numStallReasons = num_stall_reasons;
    srp.stallReasonIndex = stall_reason_index;
    srp.stallReasons = stall_reason_name;
    PCS_CALL(cuptiPCSamplingGetStallReasons, (&srp));

    // Flag the memory stall reasons AND collect their CUPTI indices into a
    // compact array to hand to the STALL_REASON config attribute (collect only
    // these -> less hardware/driver work + smaller records).
    mem_stall_index = (uint32_t *)calloc(num_stall_reasons, sizeof(uint32_t));
    num_mem_stall_reasons = 0;
    for (size_t i = 0; i < num_stall_reasons; i++) {
      const char *nm = stall_reason_name[i];
      // Memory stalls: scoreboard (long/short = mem dependency), the MEMORY
      // throttles (lg/mio/tex), and drain. Collect ONLY the BASE reason of each --
      // exclude the "_not_issued" variant: CUPTI's new API splits the old activity
      // API's (samples, latencySamples) into a base/"_not_issued" stall-reason pair
      // where "_not_issued" is the latency subset of the base (always <= base), so
      // keeping both and summing would double-count it. The base is the total
      // stalled-warp count. Also exclude math_pipe_throttle (a math, not memory,
      // stall that a bare strstr("throttle") would otherwise catch).
      stall_reason_is_mem[i] = (strstr(nm, "scoreboard") ||
                                (strstr(nm, "throttle") && !strstr(nm, "math_pipe_throttle")) ||
                                strstr(nm, "drain")) &&
                               !strstr(nm, "not_issued");
      if (stall_reason_is_mem[i])
        mem_stall_index[num_mem_stall_reasons++] = stall_reason_index[i];
    }
    // optional period override: 2^N cycles, N in [5,31]
    { const char *e = getenv("HPCRUN_PC_SAMPLING_PERIOD");
      if (e && *e) { int v = atoi(e); if (v >= 5 && v <= 31) pc_sampling_period = (uint32_t)v; } }

    alloc_pc_buffer(&cfg_buffer);
    alloc_pc_buffer(&get_buffer);

    char path[4096];
    snprintf(path, sizeof(path), "%s/pc_sampling", output_dir);
    mkdir(path, 0755);
    snprintf(path, sizeof(path), "%s/pc_sampling/%s", output_dir, PC_LOG_NAME);
    pc_log = fopen(path, "w");
    if (pc_log)
      fprintf(pc_log, "kernel_id,pystates_hash,cubin_hash,pc_offset,stall_reason,samples\n");

    pc_onetime = true;
  }

  CUpti_PCSamplingConfigurationInfo cfg[5];
  memset(cfg, 0, sizeof(cfg));
  cfg[0].attributeType = CUPTI_PC_SAMPLING_CONFIGURATION_ATTR_TYPE_COLLECTION_MODE;
  cfg[0].attributeData.collectionModeData.collectionMode =
      CUPTI_PC_SAMPLING_COLLECTION_MODE_KERNEL_SERIALIZED;
  cfg[1].attributeType =
      CUPTI_PC_SAMPLING_CONFIGURATION_ATTR_TYPE_ENABLE_START_STOP_CONTROL;
  cfg[1].attributeData.enableStartStopControlData.enableStartStopControl = true;
  cfg[2].attributeType = CUPTI_PC_SAMPLING_CONFIGURATION_ATTR_TYPE_SAMPLING_DATA_BUFFER;
  cfg[2].attributeData.samplingDataBufferData.samplingDataBuffer = &cfg_buffer;
  // Overhead: sample every 2^pc_sampling_period cycles (default 12 = 4096 cycles,
  // matching DrGPUM) instead of CUPTI's SM-based default (over-samples on 128 SMs).
  cfg[3].attributeType = CUPTI_PC_SAMPLING_CONFIGURATION_ATTR_TYPE_SAMPLING_PERIOD;
  cfg[3].attributeData.samplingPeriodData.samplingPeriod = pc_sampling_period;
  // Overhead: collect ONLY the memory stall reasons the blame-shift consumes,
  // instead of CUPTI's default (all reasons).
  cfg[4].attributeType = CUPTI_PC_SAMPLING_CONFIGURATION_ATTR_TYPE_STALL_REASON;
  cfg[4].attributeData.stallReasonData.stallReasonCount = num_mem_stall_reasons;
  cfg[4].attributeData.stallReasonData.pStallReasonIndex = mem_stall_index;

  CUpti_PCSamplingConfigurationInfoParams cfgp = {0};
  cfgp.size = CUpti_PCSamplingConfigurationInfoParamsSize;
  cfgp.ctx = pc_context;
  cfgp.numAttributes = 5;
  cfgp.pPCSamplingConfigurationInfo = cfg;
  PCS_CALL(cuptiPCSamplingSetConfigurationAttribute, (&cfgp));

  CUpti_PCSamplingStartParams st = {0};
  st.size = CUpti_PCSamplingStartParamsSize;
  st.ctx = pc_context;
  PCS_CALL(cuptiPCSamplingStart, (&st));
  pc_enabled = true;
}

// PC mode ON: enable the profiler + PC sampling on `context` (idempotent
// one-time setup). Used by the kernel-replay state machine.
void
pc_sampling_mode_on(void *context)
{
  pc_sampling_enable(context);
}

// PC mode OFF: stop + drain + disable PC sampling AND de-initialize the profiler
// (cuptiProfilerDeInitialize releases the slot so the sanitizer can re-attach).
void
pc_sampling_mode_off(void)
{
  if (!pc_enabled) return;
  CUpti_PCSamplingStopParams sp = {0};
  sp.size = CUpti_PCSamplingStopParamsSize;
  sp.ctx = pc_context;
  PCS_CALL(cuptiPCSamplingStop, (&sp));
  pc_sampling_drain();

  CUpti_PCSamplingDisableParams di = {0};
  di.size = CUpti_PCSamplingDisableParamsSize;
  di.ctx = pc_context;
  PCS_CALL(cuptiPCSamplingDisable, (&di));

  CUpti_Profiler_DeInitialize_Params dp = {CUpti_Profiler_DeInitialize_Params_STRUCT_SIZE};
  PCS_CALL(cuptiProfilerDeInitialize, (&dp));
  pc_enabled = false;
}

// pull collected samples and append rows. GetData can be called while sampling
// is running, so periodic flush just drains; only shutdown stops. Serialized by
// log_lock so concurrent thread flushes don't race on the shared get_buffer.
static void
pc_sampling_drain(void)
{
  if (!pc_enabled) return;
  pthread_mutex_lock(&log_lock);
  CUpti_PCSamplingGetDataParams gd = {0};
  gd.size = CUpti_PCSamplingGetDataParamsSize;
  gd.ctx = pc_context;
  gd.pcSamplingData = &get_buffer;
  PCS_CALL(cuptiPCSamplingGetData, (&gd));

  for (size_t i = 0; i < get_buffer.totalNumPcs; i++) {
    CUpti_PCSamplingPCData *p = &get_buffer.pPcData[i];
    // kernel_replay: the interposer captured the kernel's pystates_hash from the
    // shared (redshow-owned) torch-monitor state; use it directly. Standalone
    // pc_sampling event: fall back to the correlationId->hash map.
    uint64_t hash = pc_current_kid ? pc_current_hash : 0;
    if (!pc_current_kid) corr_lookup(p->correlationId, &hash);
    for (size_t j = 0; j < p->stallReasonCount; j++) {
      uint32_t sidx = p->stallReason[j].pcSamplingStallReasonIndex;
      uint32_t samples = p->stallReason[j].samples;
      if (samples == 0) continue;
      // map the index to its name. The STALL_REASON config already restricts
      // collection to the memory stall reasons, so no post-sample filter here.
      const char *nm = "?";
      for (size_t k = 0; k < num_stall_reasons; k++)
        if (stall_reason_index[k] == sidx) { nm = stall_reason_name[k]; break; }
      if (pc_log)
        fprintf(pc_log, "%d,%llu,0x%llx,0x%llx,%s,%u\n",
                (int)pc_current_kid,
                (unsigned long long)hash,
                (unsigned long long)p->cubinCrc,
                (unsigned long long)p->pcOffset, nm, samples);
    }
  }
  pthread_mutex_unlock(&log_lock);
}

// kernel_replay: capture the current aten op's pystates_hash from the shared
// torch-monitor state (redshow is the sole subscriber maintaining it). The
// interposer calls this INSIDE the aten op (GIL held), where torch-monitor's
// python state is live -- same recipe/value redshow stamps on torch_view, so the
// (pystates_hash, pc) join lines up across the paired SAN/PC passes.
void
pc_sampling_capture_hash(void)
{
  pc_current_hash = compute_pystates_hash();
}

// kernel-replay drain: pull THIS kernel's PC samples (KERNEL_SERIALIZED + the
// controller's post-launch sync guarantee GetData returns only this kernel's
// records) and log them stamped with the controller's kernel id.
void
pc_sampling_drain_kernel(int32_t kernel_id)
{
  // Keep pc_current_kid set (do NOT reset to 0): the subsequent post-Stop drain
  // in pc_sampling_mode_off (during enter_san_mode) picks up stragglers for the
  // SAME kernel and must stamp them with this id, not 0. The next kernel's
  // drain_kernel overwrites it. (Standalone pc_sampling never calls this, so its
  // pc_current_kid stays 0.)
  pc_current_kid = kernel_id;
  pc_sampling_drain();
}

void
pc_sampling_device_flush(void *args, int how)
{
  (void)args; (void)how;
  // GetData works while sampling runs; just drain (no Stop/Start, which would
  // race across the per-thread flush finalizer calls).
  pc_sampling_drain();
}

void
pc_sampling_device_shutdown(void *args, int how)
{
  (void)args; (void)how;
  if (!pc_enabled) return;
  CUpti_PCSamplingStopParams sp = {0};
  sp.size = CUpti_PCSamplingStopParamsSize;
  sp.ctx = pc_context;
  PCS_CALL(cuptiPCSamplingStop, (&sp));
  pc_sampling_drain();

  CUpti_PCSamplingDisableParams di = {0};
  di.size = CUpti_PCSamplingDisableParamsSize;
  di.ctx = pc_context;
  PCS_CALL(cuptiPCSamplingDisable, (&di));
  pc_enabled = false;

  if (pc_log) { fclose(pc_log); pc_log = NULL; }
  torch_monitor_finalize();
}

// Kernel-replay risk probe: runs while the sanitizer is still active+patching in
// this process, and tests the one in-hpcrun unknown of the single-run design --
// does SanitizerDetach() release the CUPTI slot so the profiler can initialize?
void
pc_sampling_replay_probe(void *args, int how)
{
  (void)args; (void)how;
  static bool done = false;
  pthread_mutex_lock(&log_lock);
  if (done) { pthread_mutex_unlock(&log_lock); return; }
  done = true;
  pthread_mutex_unlock(&log_lock);

  fprintf(stderr, "[replay_probe] sanitizer was active+patching in this process.\n");
  fprintf(stderr, "[replay_probe] SanitizerDetach() ...\n");
  sanitizer_full_detach();

  CUpti_Profiler_Initialize_Params pi = {CUpti_Profiler_Initialize_Params_STRUCT_SIZE};
  CUptiResult r = cuptiProfilerInitialize(&pi);
  fprintf(stderr,
          "[replay_probe] cuptiProfilerInitialize after detach: rc=%d -> %s\n",
          (int)r,
          r == CUPTI_SUCCESS ? "SLOT RELEASED in hpcrun -> single-run cycle VIABLE"
                             : "STILL BLOCKED (rc=39?) -> cycle NOT viable here");
  if (r == CUPTI_SUCCESS) {
    CUpti_Profiler_DeInitialize_Params dp = {CUpti_Profiler_DeInitialize_Params_STRUCT_SIZE};
    cuptiProfilerDeInitialize(&dp);
    sanitizer_prepare_reattach();
    fprintf(stderr, "[replay_probe] profiler de-init + reattach-reset done "
                    "(re-subscribe revives the sanitizer; proven on this lib).\n");
  }
}
