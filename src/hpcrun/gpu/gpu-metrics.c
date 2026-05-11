// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*- // technically C99

//
// attribute GPU performance metrics
//

//******************************************************************************
// local includes
//******************************************************************************

#define _GNU_SOURCE

#include "../cct2metrics.h"
#include "../memory/hpcrun-malloc.h"
#include "../metrics.h"
#include "../safe-sampling.h"
#include "../thread_data.h"
#include "../mt-node.h"

#include "activity/gpu-activity.h"
#include "gpu-metrics.h"
#include "common/gpu-monitoring.h"

//*****************************************************************************
// macros
//*****************************************************************************

#define DEBUG_TOPDOWN 0
#if DEBUG_TOPDOWN
#define PRINT_TD printf
#else
#define PRINT_TD(...)
#endif

#define TRACK_NVLINK 0

#define DEBUG_PIPE_TYPES 0

#define FORMAT_DISPLAY_PERCENTAGE "%6.1f%%"
#define FORMAT_DISPLAY_INT "%6.0f"

#define FORALL_INDEXED_METRIC_KINDS(macro) \
  macro(GMEM, 0)                           \
  macro(GMSET, 1)                          \
  macro(GPU_INST_STALL, 2)                 \
  macro(GXCOPY, 3)                         \
  macro(GSYNC, 4)                          \
  macro(GGMEM, 5)                          \
  macro(GLMEM, 6)


#define FORALL_SCALAR_METRIC_KINDS(macro)                        \
  macro(GBR, 7)                                                  \
  macro(GICOPY, 8)                                               \
  macro(GPU_INST, 9)                                             \
  macro(GTIMES, 10)                                              \
  macro(KINFO, 12)                                               \
  macro(GSAMP, 13)                                               \
  macro(GXFER, 14)                                               \
  macro(INTEL_OPTIMIZATION, 15)                                  \
  macro(BLAME_SHIFT, 16)                                         \
  macro(GPU_UTILIZATION, 17)                                     \
  macro(GPAGE, 18)                                               \
  macro(GSCR, 19)

#define FORALL_SINGLETON_METRIC_KINDS(macro)                     \
  macro(GPU_CYCLES_TYPE, 0)                                      \
  macro(GPU_INST_TYPE, 1)                                        \
  macro(GPU_PIPE_TYPE_ISU, 2)                                    \
  macro(GPU_PIPE_TYPE_STL, 3)                                    \
  macro(GPU_UTIL_METRICS, 4)


#define FORALL_METRIC_KINDS(macro)   \
  FORALL_INDEXED_METRIC_KINDS(macro) \
  FORALL_SCALAR_METRIC_KINDS(macro)


//------------------------------------------------------------------------------
// macros for declaring metrics and kinds
//------------------------------------------------------------------------------

// macros for counting entries in a FORALL macro
// The last entry of a indexed metric is reserved for API count
#define COUNT_FORALL_CLAUSE(a, b, c) +1
#define NUM_CLAUSES(forall_macro) 0 forall_macro(COUNT_FORALL_CLAUSE)

#define METRIC_KIND(name) \
  name##_metric_kind

#define INITIALIZE_METRIC_KINDS(name, value) \
  static kind_info_t *METRIC_KIND(name) = NULL;

#define METRIC_ID(name) \
  name##_metric_id

#define INITIALIZE_INDEXED_METRIC(name, value) \
  static int METRIC_ID(name)[NUM_CLAUSES(FORALL_##name)];

#define INITIALIZE_SCALAR_METRIC(string, name, desc) \
  static int METRIC_ID(name);

#define INITIALIZE_SCALAR_METRIC_KIND(kind, value) \
  FORALL_##kind(INITIALIZE_SCALAR_METRIC)

#define INITIALIZE_SINGLETON_METRIC(name, value) \
  static kind_info_t *METRIC_KIND(name)[NUM_CLAUSES(FORALL_##name)]; \
  static int METRIC_ID(name)[NUM_CLAUSES(FORALL_##name)];


//------------------------------------------------------------------------------
// metric initialization
//------------------------------------------------------------------------------

#define APPLY(f, n) f(n)

#define INITIALIZE_METRIC_KIND() \
  APPLY(METRIC_KIND, CURRENT_METRIC) = hpcrun_metrics_new_kind()

#define FINALIZE_METRIC_KIND() \
  hpcrun_close_kind(APPLY(METRIC_KIND, CURRENT_METRIC))

#define INITIALIZE_INDEXED_METRIC_INT(metric_name, index, metric_desc)                                    \
  APPLY(METRIC_ID, CURRENT_METRIC)                                                                        \
  [index] =                                                                                               \
      hpcrun_set_new_metric_desc_and_period(APPLY(METRIC_KIND, CURRENT_METRIC), metric_name, metric_desc, \
                                            MetricFlags_ValFmt_Int, 1, metric_property_none);

#define INITIALIZE_SINGLETON_METRIC_INT(metric_name, index, metric_desc)                                  \
  APPLY(METRIC_KIND, CURRENT_METRIC)[index] = hpcrun_metrics_new_kind();                                  \
  APPLY(METRIC_ID, CURRENT_METRIC)                                                                        \
  [index] =                                                                                               \
      hpcrun_set_new_metric_desc_and_period(APPLY(METRIC_KIND, CURRENT_METRIC)[index], metric_name, metric_desc, \
                                            MetricFlags_ValFmt_Int, 1, metric_property_none);             \
      PRINT_TD("creating metric %s (%d) %s\n", metric_name, APPLY(METRIC_ID, CURRENT_METRIC)[index], metric_desc); \
  hpcrun_close_kind(APPLY(METRIC_KIND, CURRENT_METRIC)[index]);

#define INITIALIZE_SINGLETON_METRIC_REAL(metric_name, index, metric_desc)                                 \
  APPLY(METRIC_KIND, CURRENT_METRIC)[index] = hpcrun_metrics_new_kind();                                  \
  APPLY(METRIC_ID, CURRENT_METRIC)                                                                        \
  [index] =                                                                                               \
      hpcrun_set_new_metric_desc_and_period(APPLY(METRIC_KIND, CURRENT_METRIC)[index], metric_name, metric_desc, \
                                            MetricFlags_ValFmt_Real, 1, metric_property_none);             \
  hpcrun_close_kind(APPLY(METRIC_KIND, CURRENT_METRIC)[index]);

#define INITIALIZE_INDEXED_METRIC_REAL(metric_name, index, metric_desc)                                   \
  APPLY(METRIC_ID, CURRENT_METRIC)                                                                        \
  [index] =                                                                                               \
      hpcrun_set_new_metric_desc_and_period(APPLY(METRIC_KIND, CURRENT_METRIC), metric_name, metric_desc, \
                                            MetricFlags_ValFmt_Real, 1, metric_property_none);

#define INITIALIZE_SCALAR_METRIC_INT(metric_name, metric_var, metric_desc)                                \
  METRIC_ID(metric_var) =                                                                                 \
      hpcrun_set_new_metric_desc_and_period(APPLY(METRIC_KIND, CURRENT_METRIC), metric_name, metric_desc, \
                                            MetricFlags_ValFmt_Int, 1, metric_property_none);


#define INITIALIZE_SINGLETON_SCALAR_METRIC_INT(metric_name, metric_var, metric_desc)                      \
  APPLY(METRIC_KIND, metric_var) = hpcrun_metrics_new_kind(); \
  METRIC_ID(metric_var) =                                                                                 \
      hpcrun_set_new_metric_desc_and_period(APPLY(METRIC_KIND, metric_var), metric_var, metric_desc, \
                                            MetricFlags_ValFmt_Int, 1, metric_property_none); \
  hpcrun_close_kind(APPLY(METRIC_KIND, metric_var));

#define INITIALIZE_SCALAR_METRIC_INT_MOVE2PROC(metric_name, metric_var, metric_desc) \
  INITIALIZE_SCALAR_METRIC_INT(metric_name, metric_var, metric_desc)                 \
  hpcrun_set_move2proc(METRIC_ID(metric_var), true);

#define INITIALIZE_SCALAR_METRIC_REAL(metric_name, metric_var, metric_desc)                               \
  METRIC_ID(metric_var) =                                                                                 \
      hpcrun_set_new_metric_desc_and_period(APPLY(METRIC_KIND, CURRENT_METRIC), metric_name, metric_desc, \
                                            MetricFlags_ValFmt_Real, 1, metric_property_none);

#define INITIALIZE_SCALAR_METRIC_REAL_MOVE2PROC(metric_name, metric_var, metric_desc) \
  INITIALIZE_SCALAR_METRIC_REAL(metric_name, metric_var, metric_desc)                 \
  hpcrun_set_move2proc(METRIC_ID(metric_var), true);

#define SET_DISPLAY_INDEXED_METRIC(name, index, val) \
  hpcrun_set_display(APPLY(METRIC_ID, CURRENT_METRIC)[index], val)

#define SET_DISPLAY_SCALAR_METRIC(name, val) \
  hpcrun_set_display(APPLY(METRIC_ID, name), val);

#define HIDE_INDEXED_METRIC(string, name, desc) \
  SET_DISPLAY_INDEXED_METRIC(name, name, HPCRUN_FMT_METRIC_HIDE);

#define HIDE_SCALAR_METRIC(string, name, desc) \
  SET_DISPLAY_SCALAR_METRIC(name, HPCRUN_FMT_METRIC_HIDE);

#define DIVISION_FORMULA(name)                                                          \
  hpcrun_set_display(METRIC_ID(name##_ACUMU), HPCRUN_FMT_METRIC_INVISIBLE);             \
  hpcrun_set_percent(METRIC_ID(name), 0);                                               \
  hpcrun_set_display(METRIC_ID(name), HPCRUN_FMT_METRIC_SHOW_EXCLUSIVE);                \
  reg_metric = hpcrun_id2metric_linked(METRIC_ID(name));                                \
  reg_formula = hpcrun_malloc_safe(sizeof(char) * MAX_CHAR_FORMULA);                    \
  sprintf(reg_formula, "#%d/#%d", METRIC_ID(name##_ACUMU), METRIC_ID(GPU_KINFO_COUNT)); \
  reg_metric->formula = reg_formula;                                                    \
  reg_metric->format = FORMAT_DISPLAY_INT

#define OCCUPANCY_FORMULA(name)                                                                                  \
  hpcrun_set_percent(METRIC_ID(name), 0);                                                                        \
  hpcrun_set_display(METRIC_ID(name), HPCRUN_FMT_METRIC_SHOW_EXCLUSIVE);                                         \
  reg_metric = hpcrun_id2metric_linked(METRIC_ID(name));                                                         \
  reg_formula = hpcrun_malloc_safe(sizeof(char) * MAX_CHAR_FORMULA);                                             \
  sprintf(reg_formula, "100*(#%d/#%d)", METRIC_ID(GPU_KINFO_WARP_ACT_ACUMU), METRIC_ID(GPU_KINFO_WARP_AVL_ACUMU)); \
  reg_metric->formula = reg_formula;                                                                             \
  reg_metric->format = FORMAT_DISPLAY_PERCENTAGE

#define GPU_UTILIZATION_FORMULA()                                                               \
  hpcrun_set_display(METRIC_ID(EU_ACT), HPCRUN_FMT_METRIC_INVISIBLE);                           \
  hpcrun_set_display(METRIC_ID(EU_STL), HPCRUN_FMT_METRIC_INVISIBLE);                           \
  hpcrun_set_display(METRIC_ID(EU_IDLE), HPCRUN_FMT_METRIC_INVISIBLE);                          \
  hpcrun_set_display(METRIC_ID(GPU_UTIL_DENOMINATOR), HPCRUN_FMT_METRIC_INVISIBLE);             \
  hpcrun_set_percent(METRIC_ID(EU_ACT_PERCENT), 0);                                             \
  hpcrun_set_percent(METRIC_ID(EU_STL_PERCENT), 0);                                             \
  hpcrun_set_percent(METRIC_ID(EU_IDLE_PERCENT), 0);                                            \
  active_metric = hpcrun_id2metric_linked(METRIC_ID(EU_ACT_PERCENT));                           \
  stalled_metric = hpcrun_id2metric_linked(METRIC_ID(EU_STL_PERCENT));                          \
  idle_metric = hpcrun_id2metric_linked(METRIC_ID(EU_IDLE_PERCENT));                            \
  active_formula = hpcrun_malloc_safe(sizeof(char) * MAX_CHAR_FORMULA);                         \
  stall_formula = hpcrun_malloc_safe(sizeof(char) * MAX_CHAR_FORMULA);                          \
  idle_formula = hpcrun_malloc_safe(sizeof(char) * MAX_CHAR_FORMULA);                           \
  sprintf(active_formula, "100*(#%d/#%d)", METRIC_ID(EU_ACT), METRIC_ID(GPU_UTIL_DENOMINATOR)); \
  sprintf(stall_formula, "100*(#%d/#%d)", METRIC_ID(EU_STL), METRIC_ID(GPU_UTIL_DENOMINATOR));  \
  sprintf(idle_formula, "100*(#%d/#%d)", METRIC_ID(EU_IDLE), METRIC_ID(GPU_UTIL_DENOMINATOR));  \
  active_metric->formula = active_formula;                                                      \
  stalled_metric->formula = stall_formula;                                                      \
  idle_metric->formula = idle_formula;                                                          \
  active_metric->format = FORMAT_DISPLAY_PERCENTAGE;                                            \
  stalled_metric->format = FORMAT_DISPLAY_PERCENTAGE;                                           \
  idle_metric->format = FORMAT_DISPLAY_PERCENTAGE

// NOTE: to ensure that this metric is 0 if no latency is measured, rather than computing it as:
//     1 + (uncovered_latency/covered_latency)
// instead, compute it as:
//     (covered_latency/covered_latency) + (uncovered_latency/covered_latency)
// when covered_latency is present (as it would be with any latency measurement), the first term will
// be 1 as expected. when no latency measurements are available, the first term will be 0, causing the
// metric to be unavailable
#define THREADS_TO_COVER_LATENCY_FORMULA()                                                                                                            \
  hpcrun_set_display(METRIC_ID(GPU_INSTRUCTION_THREADS_TO_COVER_LATENCY), HPCRUN_FMT_METRIC_SHOW);                                         \
  thrds_to_cover_latency_metric = hpcrun_id2metric_linked(METRIC_ID(GPU_INSTRUCTION_THREADS_TO_COVER_LATENCY));                            \
  thrds_to_cover_latency_formula = hpcrun_malloc_safe(sizeof(char) * MAX_CHAR_FORMULA);                                                               \
  sprintf(thrds_to_cover_latency_formula, "1 + (#%d/#%d)", METRIC_ID(GPU_INSTRUCTION_UNCOVERED_LATENCY), METRIC_ID(GPU_INSTRUCTION_COVERED_LATENCY)); \
  sprintf(thrds_to_cover_latency_formula, "(#%d/#%d) + (#%d/#%d)",                                                                                    \
          METRIC_ID(GPU_INSTRUCTION_COVERED_LATENCY), METRIC_ID(GPU_INSTRUCTION_COVERED_LATENCY),                                                     \
          METRIC_ID(GPU_INSTRUCTION_UNCOVERED_LATENCY), METRIC_ID(GPU_INSTRUCTION_COVERED_LATENCY));                                                  \
  thrds_to_cover_latency_metric->formula = thrds_to_cover_latency_formula;                                                                            \
  thrds_to_cover_latency_metric->format = FORMAT_DISPLAY_INT

#define FORALL_ISU(MACRO, GPU_KIND) \
  MACRO(GCYCLES_ISU, GPU_INST_TYPE_ANY, GPU_KIND, NVIDIA_GPU | INTEL_GPU) \
  MACRO(GCYCLES_ISU_COMP_VECT_MAT, GPU_INST_TYPE_MATRIX, GPU_KIND, AMD_GPU) \
  MACRO(GCYCLES_ISU_COMP_VECT_VEC2, GPU_INST_TYPE_VECTOR_DUAL, GPU_KIND, AMD_GPU) \
  MACRO(GCYCLES_ISU_COMP_VECT_VEC, GPU_INST_TYPE_VECTOR, GPU_KIND, AMD_GPU) \
  MACRO(GCYCLES_ISU_COMP_SCLR, GPU_INST_TYPE_SCALAR, GPU_KIND, AMD_GPU) \
  MACRO(GCYCLES_ISU_MEM_FLAT, GPU_INST_TYPE_FLAT, GPU_KIND, AMD_GPU) \
  MACRO(GCYCLES_ISU_MEM_LDS, GPU_INST_TYPE_LDS, GPU_KIND, AMD_GPU) \
  MACRO(GCYCLES_ISU_MEM_LDSD, GPU_INST_TYPE_LDS_DIRECT, GPU_KIND, AMD_GPU) \
  MACRO(GCYCLES_ISU_MEM_TEX, GPU_INST_TYPE_TEXTURE, GPU_KIND, AMD_GPU) \
  MACRO(GCYCLES_ISU_COMM_MSG, GPU_INST_TYPE_MSG, GPU_KIND, AMD_GPU) \
  MACRO(GCYCLES_ISU_COMM_XPRT, GPU_INST_TYPE_EXPORT, GPU_KIND, AMD_GPU) \
  MACRO(GCYCLES_ISU_CFLOW_JMP, GPU_INST_TYPE_JUMP, GPU_KIND, AMD_GPU) \
  MACRO(GCYCLES_ISU_CFLOW_BR_TKN, GPU_INST_TYPE_BRANCH_TAKEN, GPU_KIND, AMD_GPU) \
  MACRO(GCYCLES_ISU_CFLOW_BR_NTKN, GPU_INST_TYPE_BRANCH_NOT_TAKEN, GPU_KIND, AMD_GPU) \
  MACRO(GCYCLES_ISU_SYNC, GPU_INST_TYPE_BARRIER, GPU_KIND, AMD_GPU) \
  MACRO(GCYCLES_ISU_OTHR, GPU_INST_TYPE_OTHER, GPU_KIND, AMD_GPU)

#define FORALL_STL(MACRO, GPU_KIND) \
  MACRO(GCYCLES_HSTL_OTHER, GPU_INST_STALL_HIDDEN, GPU_KIND, NVIDIA_GPU | AMD_GPU) \
  MACRO(GCYCLES_HSTL_NSEL, GPU_INST_STALL_NSEL, GPU_KIND, NVIDIA_GPU | AMD_GPU) \
  MACRO(GCYCLES_STL_FE_IFET, GPU_INST_STALL_IFETCH, GPU_KIND, NVIDIA_GPU | INTEL_GPU | AMD_GPU) \
  MACRO(GCYCLES_STL_BE_COMP_INST_DEP,  GPU_INST_STALL_IDEPEND, GPU_KIND, NVIDIA_GPU | INTEL_GPU | AMD_GPU) \
  MACRO(GCYCLES_STL_BE_MEM_LAT, GPU_INST_STALL_MEM_LAT, GPU_KIND, INTEL_GPU | AMD_GPU) \
  MACRO(GCYCLES_STL_BE_MEM_REQ, GPU_INST_STALL_MEM_REQ, GPU_KIND, NVIDIA_GPU | INTEL_GPU | AMD_GPU) \
  MACRO(GCYCLES_STL_BE_MEM_GMEM, GPU_INST_STALL_GMEM, GPU_KIND, NVIDIA_GPU) \
  MACRO(GCYCLES_STL_BE_MEM_CMEM, GPU_INST_STALL_CMEM, GPU_KIND, NVIDIA_GPU) \
  MACRO(GCYCLES_STL_BE_MEM_TMEM, GPU_INST_STALL_TMEM, GPU_KIND, NVIDIA_GPU) \
  MACRO(GCYCLES_STL_BE_SYNC, GPU_INST_STALL_SYNC, GPU_KIND, NVIDIA_GPU | INTEL_GPU | AMD_GPU) \
  MACRO(GCYCLES_STL_BE_SLP, GPU_INST_STALL_SLEEP, GPU_KIND, NVIDIA_GPU | AMD_GPU) \
  MACRO(GCYCLES_STL_BE_OTHR, GPU_INST_STALL_OTHER, GPU_KIND, INTEL_GPU | AMD_GPU) \
  MACRO(GCYCLES_STL_BE_PIPE_RES, GPU_INST_STALL_PIPE_BUSY, GPU_KIND, NVIDIA_GPU | INTEL_GPU | AMD_GPU)

 #define POPULATE_TOPDOWN(td_metric_id, raw_metric_id, gpu_kind, supported_gpus) \
  if ((gpu_kind) & (supported_gpus)) {                                               \
    gpu_topdown_info[td_metric_id].metric_index =                                \
      APPLY(METRIC_ID, CURRENT_METRIC)[raw_metric_id];                           \
  }


//*****************************************************************************
// local variables
//*****************************************************************************

FORALL_METRIC_KINDS(INITIALIZE_METRIC_KINDS);

FORALL_INDEXED_METRIC_KINDS(INITIALIZE_INDEXED_METRIC);

FORALL_SCALAR_METRIC_KINDS(INITIALIZE_SCALAR_METRIC_KIND);

FORALL_SINGLETON_METRIC_KINDS(INITIALIZE_SINGLETON_METRIC);

static kind_info_t *GPU_COUNTER_METRIC_KIND_INFO = NULL;
static int *gpu_counter_hpcrun_metric_id_array = NULL;

static const unsigned int MAX_CHAR_FORMULA = 32;

gpu_pipeline_status_t only_available = {1, 0};

typedef struct mt_node_desc_t {
  unsigned int index;
  const char *desc;
} mt_node_help_t;

mt_node_help_t gpu_topdown_help[] = {
  { GCYCLES, "GPU cycles estimated using PC sampling" },
  { GCYCLES_ISU, "GPU instruction issues estimated using PC sampling." },
  { GCYCLES_ISU_COMP, "GPU compute instruction issues estimated using PC sampling." },
  { GCYCLES_ISU_COMP_VECT, "GPU matrix/scalar/dual-vector/vector instruction issues estimated using PC sampling." },
  { GCYCLES_ISU_COMP_VECT_MAT,  "GPU matrix instruction issues estimated using PC sampling." },
  { GCYCLES_ISU_COMP_VECT_VEC2, "GPU dual issues of vector instructions estimated using PC sampling. "
     "AMD GPUs can issue one simple and one complex vector instruction in the same cycle, e.g. FMA." },
  { GCYCLES_ISU_COMP_VECT_VEC,  "GPU vector instruction issues estimated using PC sampling." },
  { GCYCLES_ISU_COMP_SCLR, "GPU scalar instruction issues estimated using PC sampling. "
    "If scalar issues dominate vector issues, this is a sign that your wavefronts are spending more issue slots "
    "updating index variables, performing address arithmetic, evaluating predicates, and issuing uniform "
    "operations rather than performing vectorized computation. " },
  { GCYCLES_ISU_MEM, "GPU memory access instruction issues estimated using PC sampling." },
  { GCYCLES_ISU_MEM_FLAT, "GPU flat memory access instructions issues estimated using PC sampling." },
  { GCYCLES_ISU_MEM_LDS,  "GPU Local Data Store (LDS) access instruction issues estimated using PC sampling." },
  { GCYCLES_ISU_MEM_LDSD, "GPU Local Data Store (LDS) direct operation issues estimated using PC sampling." },
  { GCYCLES_ISU_MEM_TEX, "GPU texture memory access instruction issues estimated using PC sampling." },
  { GCYCLES_ISU_COMM, "GPU communication instruction issues estimated using PC sampling." },
  { GCYCLES_ISU_COMM_MSG,  "GPU message instruction issues estimated using PC sampling." },
  { GCYCLES_ISU_COMM_XPRT, "GPU export instruction issues estimated using PC sampling." },
  { GCYCLES_ISU_CFLOW, "GPU jump or branch instruction issues estimated using PC sampling." },
  { GCYCLES_ISU_CFLOW_JMP, "GPU jump instruction issues estimated using PC sampling." },
  { GCYCLES_ISU_CFLOW_BR, "GPU branch instruction issues estimated using PC sampling." },
  { GCYCLES_ISU_CFLOW_BR_TKN, "GPU taken branch instructions estimated using PC sampling." },
  { GCYCLES_ISU_CFLOW_BR_NTKN, "GPU not-taken branch instructions estimated using PC sampling." },
  { GCYCLES_ISU_SYNC, "GPU synchronization instruction issues estimated using PC sampling." },
  { GCYCLES_ISU_OTHR, "GPU other instruction issues estimated using PC sampling." },
  { GCYCLES_HSTL, "GPU hidden stalls estimated using PC sampling." },
  { GCYCLES_HSTL_NSEL, "GPU instructions not selected, estimated using PC sampling. "
    "The instruction is ready to execute but another instruction was "
    "selected for execution instead. These are not evidence of a performance problem." },
  { GCYCLES_HSTL_OTHER, "GPU hidden stalls of unknown origin, estimated using PC sampling. "
    "These are not evidence of a performance problem." },
  { GCYCLES_STL, "GPU exposed stalls estimated using PC sampling." },
  { GCYCLES_STL_FE, "GPU front end stalls estimated using PC sampling." },
  { GCYCLES_STL_FE_IFET, "GPU instruction fetch stalls estimated using PC sampling." },
  { GCYCLES_STL_BE, "GPU back end (instruction issue)stalls estimated using PC sampling." },
  { GCYCLES_STL_BE_COMP, "GPU compute stalls estimated using PC sampling." },
  { GCYCLES_STL_BE_COMP_INST_DEP, "GPU instruction dependency stalls estimated using PC sampling. "
    "Such stalls occur when an instruction needs a value from a previous instruction." },
  { GCYCLES_STL_BE_MEM, "GPU memory stalls estimated using PC sampling." },
  { GCYCLES_STL_BE_MEM_LAT,  "GPU memory latency stalls estimated using PC sampling. "
    "Such stalls occur while waiting for memory accesses to complete. " },
  { GCYCLES_STL_BE_MEM_REQ,  "GPU memory request stalls estimated using PC sampling. "
    "The memory subsystem was busy or backpressured because too many requests are in flight. "
    "Large numbers of such stalls often are a sign that memory accesses are not being coalesced. "
    "Accesses are only coalesced when adjacent threads access adjacent memory locations. "
    "\n\nTips to avoid request stalls:\n"
    "In CUDA or HIP, ensure that threadIdx.x is used as the innermost index. "
    "In OpenCL and SYCL, ensure that get_local_id(0) is used as the innermost index. "
    "In Kokkos, ensure that team_rank() is used as the innermost index." },
  { GCYCLES_STL_BE_MEM_GMEM, "GPU global memory stalls estimated using PC sampling." },
  { GCYCLES_STL_BE_MEM_CMEM, "GPU constant memory stalls estimated using PC sampling." },
  { GCYCLES_STL_BE_MEM_TMEM, "GPU texture memory stalls estimated using PC sampling." },
  { GCYCLES_STL_BE_SYNC, "GPU synchronization stalls estimated using PC sampling." },
  { GCYCLES_STL_BE_SLP,  "GPU sleep stalls estimated using PC sampling." },
  { GCYCLES_STL_BE_OTHR, "GPU other stalls estimated using PC sampling." },
  { GCYCLES_STL_BE_PIPE_RES, "GPU pipeline resource stalls estimated using PC sampling. "
    "Pipeline resource stalls occur when a ready instruction cannot be issued on a pipeline because of "
    "resource constraints." },
};

mt_node_info_t gpu_topdown_info[] = {
  { GCYCLES, "GPU Cycles", MT_NODE_NOPARENT, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU, "Issues", GCYCLES, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_COMP, "Compute", GCYCLES_ISU, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_COMP_VECT, "Vector", GCYCLES_ISU_COMP, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_COMP_VECT_MAT,  "Matrix", GCYCLES_ISU_COMP_VECT, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_COMP_VECT_VEC2, "Dual", GCYCLES_ISU_COMP_VECT, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_COMP_VECT_VEC,  "Single", GCYCLES_ISU_COMP_VECT, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_COMP_SCLR, "Scalar", GCYCLES_ISU_COMP, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_MEM, "Memory", GCYCLES_ISU, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_MEM_FLAT, "Flat", GCYCLES_ISU_MEM, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_MEM_LDS,  "LDS", GCYCLES_ISU_MEM, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_MEM_LDSD, "LDS Direct", GCYCLES_ISU_MEM, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_MEM_TEX, "Texture", GCYCLES_ISU_MEM, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_COMM, "Communication", GCYCLES_ISU, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_COMM_MSG,  "Message", GCYCLES_ISU_COMM, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_COMM_XPRT, "Export", GCYCLES_ISU_COMM, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_CFLOW, "Control Flow", GCYCLES_ISU, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_CFLOW_JMP, "Jump", GCYCLES_ISU_CFLOW, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_CFLOW_BR,  "Branch", GCYCLES_ISU_CFLOW, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_CFLOW_BR_TKN,  "Taken", GCYCLES_ISU_CFLOW_BR, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_CFLOW_BR_NTKN, "Not Taken", GCYCLES_ISU_CFLOW_BR, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_SYNC, "Synch Issues", GCYCLES_ISU, METRIC_ID_NONE, NULL },
  { GCYCLES_ISU_OTHR, "Other Issues", GCYCLES_ISU, METRIC_ID_NONE, NULL },
  { GCYCLES_HSTL, "Hidden Stall", GCYCLES, METRIC_ID_NONE, NULL },
  { GCYCLES_HSTL_NSEL, "Not Selected", GCYCLES_HSTL, METRIC_ID_NONE, NULL },
  { GCYCLES_HSTL_OTHER, "Other Hidden", GCYCLES_HSTL, METRIC_ID_NONE, NULL },
  { GCYCLES_STL, "Exposed Stall", GCYCLES, METRIC_ID_NONE, NULL },
  { GCYCLES_STL_FE, "Front End Stall", GCYCLES_STL, METRIC_ID_NONE, NULL },
  { GCYCLES_STL_FE_IFET, "Inst Fetch Stall", GCYCLES_STL_FE, METRIC_ID_NONE, NULL },
  { GCYCLES_STL_BE, "Back End Stall", GCYCLES_STL, METRIC_ID_NONE, NULL },
  { GCYCLES_STL_BE_COMP, "Compute Stall", GCYCLES_STL_BE, METRIC_ID_NONE, NULL },
  { GCYCLES_STL_BE_COMP_INST_DEP, "Inst Depend Stall", GCYCLES_STL_BE_COMP, METRIC_ID_NONE, NULL },
  { GCYCLES_STL_BE_MEM, "Memory Stall", GCYCLES_STL_BE, METRIC_ID_NONE, NULL },
  { GCYCLES_STL_BE_MEM_LAT,  "Latency Stall", GCYCLES_STL_BE_MEM, METRIC_ID_NONE, NULL },
  { GCYCLES_STL_BE_MEM_REQ,  "Request Issue Stall", GCYCLES_STL_BE_MEM, METRIC_ID_NONE, NULL },
  { GCYCLES_STL_BE_MEM_GMEM, "Global Stall",   GCYCLES_STL_BE_MEM, METRIC_ID_NONE, NULL },
  { GCYCLES_STL_BE_MEM_CMEM, "Constant Stall", GCYCLES_STL_BE_MEM, METRIC_ID_NONE, NULL },
  { GCYCLES_STL_BE_MEM_TMEM, "Texture Stall",  GCYCLES_STL_BE_MEM, METRIC_ID_NONE, NULL },
  { GCYCLES_STL_BE_SYNC, "Synchronization Stall", GCYCLES_STL_BE, METRIC_ID_NONE, NULL },
  { GCYCLES_STL_BE_SLP,  "Sleep Stall", GCYCLES_STL_BE, METRIC_ID_NONE, NULL },
  { GCYCLES_STL_BE_OTHR, "Other Stall", GCYCLES_STL_BE, METRIC_ID_NONE, NULL },
  { GCYCLES_STL_BE_PIPE_RES, "Pipeline Resource Stall", GCYCLES_STL_BE, METRIC_ID_NONE, NULL },
};

int gpu_topdown_children[sizeof(gpu_topdown_info)/sizeof(mt_node_info_t)];

typedef struct {
  int hier_index;
  int meas_index;
} metric_mapping_t;

kind_info_t *topdown_kind = NULL;

void
gpu_topdown_open_kind()
{
  topdown_kind = hpcrun_metrics_new_kind();
}

void gpu_topdown_close_kind()
{
  hpcrun_close_kind(topdown_kind);
}


//*****************************************************************************
// private operations
//*****************************************************************************

static void
gpu_metrics_attribute_metric_int
(
 metric_data_list_t *metrics,
 int metric_index,
 uint64_t value
)
{
  hpcrun_metric_std_inc(metric_index, metrics, (cct_metric_data_t){.i = value});
}

static void
gpu_metrics_attribute_metric_real
(
 metric_data_list_t *metrics,
 int metric_index,
 double value
)
{
  hpcrun_metric_std_inc(metric_index, metrics, (cct_metric_data_t){.r = value});
}

static void
gpu_metrics_attribute_metric_time_interval(
    cct_node_t *cct_node,
    int time_index,
    gpu_interval_t *i)
{
  metric_data_list_t *metrics = hpcrun_reify_metric_set(cct_node, time_index);

  // convert from ns to s
  gpu_metrics_attribute_metric_real(metrics, time_index, (i->end - i->start) / 1.0e9);
}


static void
gpu_metrics_attribute_inst_type
(
  cct_node_t *cct_node,
  gpu_pc_sampling_t *sinfo,
  unsigned int sample_count
)
{
#define CASE(type) case type: metric_id = APPLY(METRIC_ID, GPU_INST_TYPE)[type]; break;

  int metric_id = METRIC_ID_NONE;
  switch(sinfo->inst_type) {
    case GPU_INST_TYPE_ANY: break; // not a specific metric to attribute
    CASE(GPU_INST_TYPE_VECTOR)
    CASE(GPU_INST_TYPE_VECTOR_DUAL)
    CASE(GPU_INST_TYPE_SCALAR)
    CASE(GPU_INST_TYPE_MATRIX)
    CASE(GPU_INST_TYPE_TEXTURE)
    CASE(GPU_INST_TYPE_LDS)
    CASE(GPU_INST_TYPE_LDS_DIRECT)
    CASE(GPU_INST_TYPE_FLAT)
    CASE(GPU_INST_TYPE_EXPORT)
    CASE(GPU_INST_TYPE_MSG)
    CASE(GPU_INST_TYPE_BARRIER)
    CASE(GPU_INST_TYPE_BRANCH_TAKEN)
    CASE(GPU_INST_TYPE_BRANCH_NOT_TAKEN)
    CASE(GPU_INST_TYPE_JUMP)
    CASE(GPU_INST_TYPE_OTHER)
    CASE(GPU_INST_TYPE_UNKNOWN)
  }
#undef CASE

  if (metric_id != METRIC_ID_NONE) {
    metric_data_list_t *inst_metric = hpcrun_reify_metric_set(cct_node, metric_id);
    gpu_metrics_attribute_metric_int(inst_metric, metric_id, sample_count);
  }
}

static void
gpu_metrics_attribute_inst_metric
(
  cct_node_t *cct_node,
  unsigned int inst_metric,
  unsigned int count
)
{
#define CASE(type) case type: metric_id = APPLY(METRIC_ID, GPU_UTIL_METRICS)[type]; break;

  int metric_id = METRIC_ID_NONE;
  switch(inst_metric) {
    CASE(GPU_UTIL_METRICS_WAVE_ACT)
    CASE(GPU_UTIL_METRICS_WAVE_AVL)
    CASE(GPU_UTIL_METRICS_WAVE_UTL)
    CASE(GPU_UTIL_METRICS_THR_ACT)
    CASE(GPU_UTIL_METRICS_THR_AVL)
    CASE(GPU_UTIL_METRICS_THR_UTL)

  }
#undef CASE

  if (metric_id != METRIC_ID_NONE) {
    metric_data_list_t *mdl = hpcrun_reify_metric_set(cct_node, metric_id);
    gpu_metrics_attribute_metric_real(mdl, metric_id, count);
  }
}


__attribute__((unused))
static bool
status_is_interesting
(
  gpu_pipeline_status_t status
)
{
  return status.vector_alu |
    status.vector_dual_alu |
    status.xport |
    status.flat |
    status.scalar |
    status.matrix |
    status.lds |
    status.lds_direct |
    status.misc |
    status.branch_msg |
    status.texture;
}


__attribute__((unused))
static void
print_interesting_status
(
  const char *which,
  gpu_pipeline_status_t status
)
{
#define PIPE_STATUS_PRINT(enum, field) , status.field
#define PIPE_STATUS_FORMAT(enum, field) # field "=%d "
  if (status_is_interesting(status)) {
    fprintf(stderr, "%s pipeline status: "
      FORALL_AMD_GPU_PIPES(PIPE_STATUS_FORMAT)
      "\n", which
      FORALL_AMD_GPU_PIPES(PIPE_STATUS_PRINT));
  }
}

static void
attribute_pipe_metric
(
  cct_node_t *cct_node,
  int metric_id,
  int sample_count
)
{
  metric_data_list_t *pipe_metric = hpcrun_reify_metric_set(cct_node, metric_id);                            \
  gpu_metrics_attribute_metric_int(pipe_metric, metric_id, sample_count);
}


static void
gpu_metrics_attribute_pipe_stall_status
(
  cct_node_t *cct_node,
  gpu_pc_sampling_t *sinfo,
  int sample_count
)
{
  gpu_pipeline_status_t status = sinfo->pipeline_info.stalled;
#if DEBUG_PIPE_TYPES
  print_interesting_status("stall", status);
#endif

#define IF(type, field) if (status.field) {                  \
  int metric_id = APPLY(METRIC_ID, GPU_PIPE_TYPE_STL)[type]; \
  attribute_pipe_metric(cct_node, metric_id, sample_count);  \
}

  FORALL_AMD_GPU_PIPES(IF)

#undef IF
}

static void
gpu_metrics_attribute_pipe_issue_status
(
  cct_node_t *cct_node,
  gpu_pc_sampling_t *sinfo,
  int sample_count
)
{
  gpu_pipeline_status_t status = sinfo->pipeline_info.issued;
#if DEBUG_PIPE_TYPES
  print_interesting_status("issue", status);
#endif

#define IF(type, field) if (status.field) {                  \
  int metric_id = APPLY(METRIC_ID, GPU_PIPE_TYPE_ISU)[type]; \
  attribute_pipe_metric(cct_node, metric_id, sample_count);  \
}

  FORALL_AMD_GPU_PIPES(IF)

#undef IF
}


static void
gpu_metrics_attribute_pc_sampling
(
  gpu_activity_t *activity
)
{
  uint64_t sample_period = gpu_monitoring_instruction_sampling_period_get();

  gpu_pc_sampling_t *sinfo = &(activity->details.pc_sampling);
  cct_node_t *cct_node = activity->cct_node;

  uint64_t issue_count = sinfo->issues * sample_period;
  uint64_t stall_count = sinfo->non_issues * sample_period;
  uint64_t all_count = issue_count + stall_count;

  int cycles_metric_id = APPLY(METRIC_ID, GPU_CYCLES_TYPE)[GPU_CYCLES_TYPE_ANY];
  metric_data_list_t *cycles_metric =
    hpcrun_reify_metric_set(cct_node, cycles_metric_id);
  // cycles metric
  gpu_metrics_attribute_metric_int(cycles_metric, cycles_metric_id, all_count);

  if (issue_count) {
    int issue_metric_id = APPLY(METRIC_ID, GPU_INST_TYPE)[GPU_INST_TYPE_ANY];
    metric_data_list_t *issue_metric =
      hpcrun_reify_metric_set(cct_node, issue_metric_id);

    // attribute general instruction issue metric
    gpu_metrics_attribute_metric_int(issue_metric, issue_metric_id, issue_count);

    // attribute specific instruction issue metric
    gpu_metrics_attribute_inst_type(cct_node, sinfo, issue_count);
  }

  // record pipeline issue metrics, if available
  if (sinfo->pipeline_info.issued.available) {
    gpu_metrics_attribute_pipe_issue_status(cct_node, sinfo, sample_period);
  }

  // record pipeline stall metrics, if available
  if (sinfo->pipeline_info.stalled.available) {
    gpu_metrics_attribute_pipe_stall_status(cct_node, sinfo, sample_period);
  }

  if (sinfo->issue_stall_reason != GPU_INST_STALL_INVALID) {
    int stall_summary_metric_index =
      METRIC_ID(GPU_INST_STALL)[GPU_INST_STALL_ANY];

    int stall_kind_metric_index = METRIC_ID(GPU_INST_STALL)[sinfo->issue_stall_reason];

    metric_data_list_t *stall_metrics =
      hpcrun_reify_metric_set(cct_node, stall_kind_metric_index);

    if (sinfo->non_issues > 0) {
      gpu_metrics_attribute_metric_int(stall_metrics,
                                       stall_summary_metric_index, stall_count);
                                         // stall reason specific metric
      gpu_metrics_attribute_metric_int(stall_metrics,
                                       stall_kind_metric_index, stall_count);
    }
  }

  if (sinfo->waves_available) {
    gpu_metrics_attribute_inst_metric(cct_node, GPU_UTIL_METRICS_WAVE_ACT, sinfo->waves_active);
    gpu_metrics_attribute_inst_metric(cct_node, GPU_UTIL_METRICS_WAVE_AVL, sinfo->waves_available);
  }

  if (sinfo->threads_available) {
    gpu_metrics_attribute_inst_metric(cct_node, GPU_UTIL_METRICS_THR_ACT, sinfo->threads_active);
    gpu_metrics_attribute_inst_metric(cct_node, GPU_UTIL_METRICS_THR_AVL, sinfo->threads_available);
  }
}


static void
gpu_metrics_attribute_pc_sampling_info(
    gpu_activity_t *activity)
{
  gpu_pc_sampling_info_t *s = &(activity->details.pc_sampling_info);
  cct_node_t *cct_node = activity->cct_node;

  metric_data_list_t *metrics =
    hpcrun_reify_metric_set(cct_node, METRIC_ID(GPU_SAMPLE_DROPPED));

  // OK to use set here because sampling cycle is changed during execution
  hpcrun_metric_std_set(METRIC_ID(GPU_SAMPLE_PERIOD), metrics,
                        (cct_metric_data_t){.i = s->samplingPeriodInCycles});

  gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_SAMPLE_TOTAL),
                                   s->totalSamples);

  gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_SAMPLE_EXPECTED),
                                   s->fullSMSamples);

  gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_SAMPLE_DROPPED),
                                   s->droppedSamples);
}


static void
gpu_metrics_attribute_mem_op
(
 cct_node_t *cct_node,
 int bytes_metric_index,
 int time_metric_index,
 int count_metric_index,
 gpu_mem_t *m
)
{
  metric_data_list_t *bytes_metrics =
    hpcrun_reify_metric_set(cct_node, bytes_metric_index);

  gpu_metrics_attribute_metric_int(bytes_metrics, bytes_metric_index, m->bytes);

  gpu_metrics_attribute_metric_time_interval(cct_node, time_metric_index,
                                             (gpu_interval_t *)m);

  // gpu operation summary metric
  gpu_metrics_attribute_metric_time_interval(cct_node, METRIC_ID(GPU_TIME_OP),
                                             (gpu_interval_t *)m);

  metric_data_list_t *count_metrics =
      hpcrun_reify_metric_set(cct_node, count_metric_index);

  // increment the count of mem op
  gpu_metrics_attribute_metric_int(count_metrics, count_metric_index, 1);
}


static void
gpu_metrics_attribute_memory
(
 gpu_activity_t *activity
)
{
  gpu_memory_t *m = &(activity->details.memory);
  cct_node_t *cct_node = activity->cct_node;

  int bytes_metric_index = METRIC_ID(GMEM)[m->memKind];

  int count_metric_index = METRIC_ID(GMEM)[GPU_MEM_COUNT];

  gpu_metrics_attribute_mem_op(cct_node, bytes_metric_index,
                               METRIC_ID(GPU_TIME_MEM), count_metric_index, (gpu_mem_t *)m);
}


static void
gpu_metrics_attribute_memcpy
(
    gpu_activity_t *activity
)
{
  gpu_memcpy_t *m = &(activity->details.memcpy);
  cct_node_t *cct_node = activity->cct_node;

  int bytes_metric_index = METRIC_ID(GXCOPY)[m->copyKind];

  int count_metric_index = METRIC_ID(GXCOPY)[GPU_MEMCPY_COUNT];

  gpu_metrics_attribute_mem_op(cct_node, bytes_metric_index,
                               METRIC_ID(GPU_TIME_XCOPY), count_metric_index, (gpu_mem_t *)m);
}


static void
gpu_metrics_attribute_memset
(
 gpu_activity_t *activity
)
{
  gpu_memset_t *m = &(activity->details.memset);
  cct_node_t *cct_node = activity->cct_node;

  int bytes_metric_index = METRIC_ID(GMSET)[m->memKind];

  int count_metric_index = METRIC_ID(GMSET)[GPU_MEM_COUNT];

  gpu_metrics_attribute_mem_op(cct_node, bytes_metric_index,
                               METRIC_ID(GPU_TIME_MSET), count_metric_index, (gpu_mem_t *)m);
}


static void
gpu_metrics_attribute_kernel(
    gpu_activity_t *activity)
{
  gpu_kernel_t *k = &(activity->details.kernel);
  cct_node_t *cct_node = activity->cct_node;

  metric_data_list_t *metrics =
    hpcrun_reify_metric_set(cct_node, METRIC_ID(GPU_KINFO_STMEM_ACUMU));

  if (METRIC_KIND(KINFO)) {
    gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_KINFO_STMEM_ACUMU),
                                     k->staticSharedMemory);

    gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_KINFO_DYMEM_ACUMU),
                                     k->dynamicSharedMemory);

    gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_KINFO_LMEM_ACUMU),
                                     k->localMemoryTotal);

    gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_KINFO_WARP_ACT_ACUMU),
                                     k->activeWarpsPerSM);

    gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_KINFO_WARP_AVL_ACUMU),
                                     k->maxActiveWarpsPerSM);

    gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_KINFO_SREG_ACUMU),
                                     k->scalarRegisters);

    gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_KINFO_VREG_ACUMU),
                                     k->vectorRegisters);

    gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_KINFO_BLK_THREADS_ACUMU),
                                     k->blockThreads);

    gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_KINFO_BLK_SMEM_ACUMU),
                                     k->blockSharedMemory);

    gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_KINFO_BLKS_AVG_ACUMU),
                                     k->blocks);
  }

  // number of kernel launches
  gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_KINFO_COUNT), 1);

  // kernel execution time
  gpu_metrics_attribute_metric_time_interval(cct_node, METRIC_ID(GPU_TIME_KER),
                                             (gpu_interval_t *)k);

  // gpu operation summary metric
  gpu_metrics_attribute_metric_time_interval(cct_node, METRIC_ID(GPU_TIME_OP),
                                             (gpu_interval_t *)k);
}


block_metrics_t
fetch_block_metrics
(
 cct_node_t *block
)
{
  block_metrics_t result;
  metric_data_list_t *metrics = hpcrun_get_metric_data_list(block);
  result.execution_count = fetch_metric(metrics, METRIC_ID(GPU_BLOCK_EXECUTION_COUNT))->i;
  result.latency = fetch_metric(metrics, METRIC_ID(GPU_BLOCK_LATENCY))->i;
  result.active_simd_lanes = fetch_metric(metrics, METRIC_ID(GPU_BLOCK_ACTIVE_SIMD_LANES))->i;
  return result;
}


void
attribute_instruction_metrics
(
 cct_node_t *instruction,
 instruction_metrics_t metrics
)
{
  metric_data_list_t *ins_metrics = hpcrun_reify_metric_set(instruction, METRIC_ID(GPU_INSTRUCTION_EXECUTION_COUNT));
  if (metrics.execution_count) {
    gpu_metrics_attribute_metric_int(ins_metrics, METRIC_ID(GPU_INSTRUCTION_EXECUTION_COUNT), metrics.execution_count);
  }
  if (metrics.total_simd_lanes || metrics.active_simd_lanes || metrics.wasted_simd_lanes || metrics.scalar_simd_loss)
  {
    gpu_metrics_attribute_metric_int(ins_metrics, METRIC_ID(GPU_INSTRUCTION_TOTAL_SIMD_LANES), metrics.total_simd_lanes);
    gpu_metrics_attribute_metric_int(ins_metrics, METRIC_ID(GPU_INSTRUCTION_ACTIVE_SIMD_LANES), metrics.active_simd_lanes);
    gpu_metrics_attribute_metric_int(ins_metrics, METRIC_ID(GPU_INSTRUCTION_WASTED_SIMD_LANES), metrics.wasted_simd_lanes);
    gpu_metrics_attribute_metric_int(ins_metrics, METRIC_ID(GPU_INSTRUCTION_SCALAR_SIMD_LOSS), metrics.scalar_simd_loss);
  }
  if (metrics.latency)
  {
    gpu_metrics_attribute_metric_int(ins_metrics, METRIC_ID(GPU_INSTRUCTION_LATENCY), metrics.latency);
    uint64_t covered_latency = metrics.latency <= 0 ? 0 : metrics.execution_count;
    covered_latency = metrics.latency < covered_latency ? metrics.latency : covered_latency;
    uint64_t uncovered_latency = metrics.latency <= 0 ? 0 : metrics.latency - covered_latency;
    gpu_metrics_attribute_metric_int(ins_metrics, METRIC_ID(GPU_INSTRUCTION_COVERED_LATENCY), covered_latency);
    gpu_metrics_attribute_metric_int(ins_metrics, METRIC_ID(GPU_INSTRUCTION_UNCOVERED_LATENCY), uncovered_latency);
  }
}


static void
gpu_metrics_attribute_kernel_block
(
 gpu_activity_t *activity
)
{
  gpu_kernel_block_t *b = &(activity->details.kernel_block);
  cct_node_t *cct_node = activity->cct_node;

  metric_data_list_t *metrics =
    hpcrun_reify_metric_set(cct_node, METRIC_ID(GPU_BLOCK_EXECUTION_COUNT));

  gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_BLOCK_EXECUTION_COUNT), b->execution_count);
  gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_BLOCK_LATENCY), b->latency);
  gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_BLOCK_ACTIVE_SIMD_LANES), b->active_simd_lanes);
}


static void
gpu_metrics_attribute_synchronization
(
 gpu_activity_t *activity
)
{
  gpu_synchronization_t *s = &(activity->details.synchronization);
  cct_node_t *cct_node = activity->cct_node;

  int sync_kind_metric_id = METRIC_ID(GSYNC)[s->syncKind];

  gpu_metrics_attribute_metric_time_interval(cct_node, sync_kind_metric_id,
                                             (gpu_interval_t *)s);

  gpu_metrics_attribute_metric_time_interval(cct_node,
                                             METRIC_ID(GPU_TIME_SYNC),
                                             (gpu_interval_t *)s);

  // gpu operation summary metric
  gpu_metrics_attribute_metric_time_interval(cct_node,
                                             METRIC_ID(GPU_TIME_OP),
                                             (gpu_interval_t *)s);

  int count_metric_index = METRIC_ID(GSYNC)[GPU_SYNC_COUNT];

  metric_data_list_t *count_metrics = hpcrun_reify_metric_set(cct_node, count_metric_index);

  // increment the count of sync op
  // use 1.0 because sync metrics array is initialized as REAL
  gpu_metrics_attribute_metric_real(count_metrics, count_metric_index, 1.0);
}


static void
gpu_metrics_attribute_global_access
(
 gpu_activity_t *activity
)
{
  gpu_global_access_t *g = &(activity->details.global_access);
  cct_node_t *cct_node = activity->cct_node;

  int type = g->type;

  int l2t_index = METRIC_ID(GGMEM)[GPU_GMEM_LD_CACHED_L2TRANS + type];

  metric_data_list_t *metrics = hpcrun_reify_metric_set(cct_node, l2t_index);

  gpu_metrics_attribute_metric_int(metrics, l2t_index, g->l2_transactions);

  int l2t_theoretical_index =
    METRIC_ID(GMEM)[GPU_GMEM_LD_CACHED_L2TRANS_THEOR + type];

  gpu_metrics_attribute_metric_int(metrics, l2t_theoretical_index,
                                   g->theoreticalL2Transactions);

  int bytes_index = METRIC_ID(GMEM)[GPU_GMEM_LD_CACHED_BYTES + type];
  gpu_metrics_attribute_metric_int(metrics, bytes_index, g->bytes);
}


static void
gpu_metrics_attribute_local_access
(
 gpu_activity_t *activity
)
{
  gpu_local_access_t *l = &(activity->details.local_access);
  cct_node_t *cct_node = activity->cct_node;

  int type = l->type;

  int lmem_trans_index = METRIC_ID(GLMEM)[GPU_LMEM_LD_TRANS + type];

  metric_data_list_t *metrics =
      hpcrun_reify_metric_set(cct_node, lmem_trans_index);

  gpu_metrics_attribute_metric_int(metrics, lmem_trans_index,
                                   l->sharedTransactions);

  int lmem_trans_theor_index = METRIC_ID(GLMEM)[GPU_LMEM_LD_TRANS_THEOR + type];
  gpu_metrics_attribute_metric_int(metrics, lmem_trans_theor_index,
                                   l->theoreticalSharedTransactions);

  int bytes_index = METRIC_ID(GLMEM)[GPU_LMEM_LD_BYTES + type];
  gpu_metrics_attribute_metric_int(metrics, bytes_index, l->bytes);
}


static void
gpu_metrics_attribute_branch
(
 gpu_activity_t *activity
)
{
  gpu_branch_t *b = &(activity->details.branch);
  cct_node_t *cct_node = activity->cct_node;

  metric_data_list_t *metrics =
    hpcrun_reify_metric_set(cct_node, METRIC_ID(GPU_BR_DIVERGED));

  gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_BR_DIVERGED),
                                   b->diverged);

  gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_BR_EXECUTED),
                                   b->executed);
}


static void
gpu_metrics_attribute_counters
(
 gpu_activity_t *activity
)
{
  gpu_counter_t *c = &(activity->details.counters);
  cct_node_t *cct_node = activity->cct_node;

  metric_data_list_t *metrics =
    hpcrun_reify_metric_set(cct_node, gpu_counter_hpcrun_metric_id_array[0]);

  for (int i = 0; i < c->total_counters; ++i) {
    gpu_metrics_attribute_metric_real(metrics, gpu_counter_hpcrun_metric_id_array[i], c->values[i]);
  }

  free(c->values);
}


static void
gpu_metrics_attribute_one_counter
(
 gpu_activity_t *activity
)
{
  gpu_one_counter_t *c = &(activity->details.counter);
  cct_node_t *cct_node = activity->cct_node;

  metric_data_list_t *metrics =
    hpcrun_reify_metric_set(cct_node, c->metric_id);

  gpu_metrics_attribute_metric_real(metrics, c->metric_id, c->value);
}


#if TRACK_NVLINK
static void
gpu_metrics_attribute_link
(
 gpu_activity_t *activity
)
{

  printf("Attribute NVLINK not implemented\n\n");
}
#endif


static void
gpu_metrics_attribute_page_migration
(
 gpu_activity_t *activity
)
{
  gpu_page_migration_t *p = &(activity->details.migration);
  cct_node_t *cct_node = activity->cct_node;

  metric_data_list_t *metrics = hpcrun_reify_metric_set(cct_node, METRIC_ID(GPAGE_MIG_SEC));

  switch(activity->details.migration.op_type) {
      case GPU_PAGE_NONE:
        break;

      case GPU_PAGE_MIGRATE_START:
        gpu_metrics_attribute_metric_real(metrics, METRIC_ID(GPAGE_MIG_SEC), -(double) p->timestamp/1000000000.0);
        break;

      case GPU_PAGE_MIGRATE_END:
        gpu_metrics_attribute_metric_real(metrics, METRIC_ID(GPAGE_MIG_SEC), (double) p->timestamp/1000000000.0);
        gpu_metrics_attribute_metric_real(metrics, METRIC_ID(GPAGE_MIG_BYTES), p->bytes);
        gpu_metrics_attribute_metric_real(metrics, METRIC_ID(GPAGE_MIG_CNT), 1);
        break;

      case GPU_PAGE_FAULT_START:
        gpu_metrics_attribute_metric_real(metrics, METRIC_ID(GPAGE_FLT_SEC), -((double) p->timestamp)/1000000000.0);
        break;

      case GPU_PAGE_FAULT_END:
        gpu_metrics_attribute_metric_real(metrics, METRIC_ID(GPAGE_FLT_SEC), ((double) p->timestamp)/1000000000.0);
        gpu_metrics_attribute_metric_real(metrics, METRIC_ID(GPAGE_FLT_BYTES), p->bytes);
        gpu_metrics_attribute_metric_real(metrics, METRIC_ID(GPAGE_FLT_CNT), 1);
        break;

      case GPU_PAGE_QUEUE_EVICTION:
        gpu_metrics_attribute_metric_real(metrics, METRIC_ID(GPAGE_QSV_CNT), 1);
        break;

      case GPU_PAGE_QUEUE_RESTORE:
        break;

      case GPU_PAGE_UNMAP:
        gpu_metrics_attribute_metric_real(metrics, METRIC_ID(GPAGE_UNMAP_BYTES), p->bytes);
        gpu_metrics_attribute_metric_real(metrics, METRIC_ID(GPAGE_UNMAP_CNT), 1);
        break;

      case GPU_PAGE_DROPPED_EVENT:
        gpu_metrics_attribute_metric_real(metrics, METRIC_ID(GPAGE_DRP_CNT), p->dropped_events_count);
        break;
   }
}


static void
gpu_metrics_attribute_scratch_memory
(
 gpu_activity_t *activity
)
{
  gpu_scratch_t *p = &(activity->details.scratch);
  cct_node_t *cct_node = activity->cct_node;

  metric_data_list_t *metrics = hpcrun_reify_metric_set(cct_node, METRIC_ID(GSCR_SEC));
  gpu_metrics_attribute_metric_real(metrics, METRIC_ID(GSCR_SEC),
    (((double) p->end) - ((double) p->start)) / 1000000000.0);
}


static void
metrics_attribute_intel_optimization
(
 gpu_activity_t *activity
)
{
  intel_optimization_t *i = &(activity->details.intel_optimization);
  cct_node_t *cct_node = activity->cct_node;

  int metric_id = METRIC_ID(INORDER_QUEUE) + i->intelOptKind;
  metric_data_list_t *metrics =
    hpcrun_reify_metric_set(cct_node, metric_id);

  gpu_metrics_attribute_metric_int(metrics, metric_id, i->val);
}


static void
gpu_metrics_attribute_blame_shift
(
 gpu_activity_t *activity
)
{
  gpu_blame_shift_t *bs = &(activity->details.blame_shift);
  cct_node_t *cct_node = activity->cct_node;

  metric_data_list_t *metrics = hpcrun_reify_metric_set(cct_node, METRIC_ID(CPU_IDLE));
  gpu_metrics_attribute_metric_real(metrics, METRIC_ID(CPU_IDLE), bs->cpu_idle_time);
  gpu_metrics_attribute_metric_real(metrics, METRIC_ID(GPU_IDLE_CAUSE), bs->gpu_idle_cause_time);
  gpu_metrics_attribute_metric_real(metrics, METRIC_ID(CPU_IDLE_CAUSE), bs->cpu_idle_cause_time);
}


static void
gpu_metrics_attribute_gpu_utilization(
    gpu_activity_t *activity)
{
  gpu_utilization_t *gpu_info = &(activity->details.gpu_utilization_info);
  cct_node_t *cct_node = activity->cct_node;

  metric_data_list_t *metrics = hpcrun_reify_metric_set(cct_node, METRIC_ID(EU_ACT));
  gpu_metrics_attribute_metric_int(metrics, METRIC_ID(EU_ACT), gpu_info->active);
  gpu_metrics_attribute_metric_int(metrics, METRIC_ID(EU_STL), gpu_info->stalled);
  gpu_metrics_attribute_metric_int(metrics, METRIC_ID(EU_IDLE), gpu_info->idle);
  gpu_metrics_attribute_metric_int(metrics, METRIC_ID(GPU_UTIL_DENOMINATOR), 100);
}



//******************************************************************************
// interface operations
//******************************************************************************

void gpu_metrics_attribute(
    gpu_activity_t *activity)
{
  thread_data_t *td = hpcrun_get_thread_data();
  td->overhead++;
  hpcrun_safe_enter();

  switch (activity->kind) {
  case GPU_ACTIVITY_PC_SAMPLING:
    gpu_metrics_attribute_pc_sampling(activity);
    break;

  case GPU_ACTIVITY_PC_SAMPLING_INFO:
    gpu_metrics_attribute_pc_sampling_info(activity);
    break;

  case GPU_ACTIVITY_MEMCPY:
    gpu_metrics_attribute_memcpy(activity);
    break;

  case GPU_ACTIVITY_MEMSET:
    gpu_metrics_attribute_memset(activity);
    break;

  case GPU_ACTIVITY_KERNEL:
    gpu_metrics_attribute_kernel(activity);
    break;

  case GPU_ACTIVITY_KERNEL_BLOCK:
    gpu_metrics_attribute_kernel_block(activity);
    break;

  case GPU_ACTIVITY_SYNCHRONIZATION:
    gpu_metrics_attribute_synchronization(activity);
    break;

  case GPU_ACTIVITY_MEMORY:
    gpu_metrics_attribute_memory(activity);
    break;

  case GPU_ACTIVITY_GLOBAL_ACCESS:
    gpu_metrics_attribute_global_access(activity);
    break;

  case GPU_ACTIVITY_LOCAL_ACCESS:
    gpu_metrics_attribute_local_access(activity);
    break;

  case GPU_ACTIVITY_BRANCH:
    gpu_metrics_attribute_branch(activity);
    break;

  case GPU_ACTIVITY_COUNTERS:
    gpu_metrics_attribute_counters(activity);
    break;

  case GPU_ACTIVITY_ONE_COUNTER:
    gpu_metrics_attribute_one_counter(activity);
    break;

  case GPU_ACTIVITY_INTEL_OPTIMIZATION:
    metrics_attribute_intel_optimization(activity);
    break;

  case GPU_ACTIVITY_BLAME_SHIFT:
    gpu_metrics_attribute_blame_shift(activity);
    break;

  case GPU_ACTIVITY_INTEL_GPU_UTILIZATION:
    gpu_metrics_attribute_gpu_utilization(activity);
    break;

  case GPU_ACTIVITY_PAGE_MIGRATION:
    gpu_metrics_attribute_page_migration(activity);
    break;

  case GPU_ACTIVITY_SCRATCH:
    gpu_metrics_attribute_scratch_memory(activity);
    break;

  default:
    break;
  }

  hpcrun_safe_exit();
  td->overhead--;
}


void
gpu_metrics_default_enable
(
  void
)
{
// Execution time metrics
#undef CURRENT_METRIC
#define CURRENT_METRIC GTIMES

  INITIALIZE_METRIC_KIND();

  FORALL_GTIMES(INITIALIZE_SCALAR_METRIC_REAL_MOVE2PROC)

  FINALIZE_METRIC_KIND();

// Memory alloc/free metrics
#undef CURRENT_METRIC
#define CURRENT_METRIC GMEM

  INITIALIZE_METRIC_KIND();

  FORALL_GMEM(INITIALIZE_INDEXED_METRIC_INT)

  FORALL_GMEM(HIDE_INDEXED_METRIC);

  SET_DISPLAY_INDEXED_METRIC(GMEM, GPU_MEM_COUNT,
                             HPCRUN_FMT_METRIC_SHOW);

  FINALIZE_METRIC_KIND();

// Memset metrics
#undef CURRENT_METRIC
#define CURRENT_METRIC GMSET

  INITIALIZE_METRIC_KIND();

  FORALL_GMSET(INITIALIZE_INDEXED_METRIC_INT)

  FORALL_GMSET(HIDE_INDEXED_METRIC);

  SET_DISPLAY_INDEXED_METRIC(GMSET, GPU_MEM_COUNT,
                             HPCRUN_FMT_METRIC_SHOW);

  FINALIZE_METRIC_KIND();

// GPU explicit copy merics
#undef CURRENT_METRIC
#define CURRENT_METRIC GXCOPY

  INITIALIZE_METRIC_KIND();

  FORALL_GXCOPY(INITIALIZE_INDEXED_METRIC_INT)

  FORALL_GXCOPY(HIDE_INDEXED_METRIC);

  SET_DISPLAY_INDEXED_METRIC(GXCOPY, GPU_MEMCPY_COUNT,
                             HPCRUN_FMT_METRIC_SHOW);

  FINALIZE_METRIC_KIND();

// GPU synchonrization merics
#undef CURRENT_METRIC
#define CURRENT_METRIC GSYNC

  INITIALIZE_METRIC_KIND();

  FORALL_GSYNC(INITIALIZE_INDEXED_METRIC_REAL)

  FORALL_GSYNC(HIDE_INDEXED_METRIC);

  FINALIZE_METRIC_KIND();

#undef CURRENT_METRIC
#define CURRENT_METRIC GPAGE

  INITIALIZE_METRIC_KIND();

  FORALL_GPAGE(INITIALIZE_SCALAR_METRIC_REAL)

#undef CURRENT_METRIC
  #define CURRENT_METRIC GSCR

    INITIALIZE_METRIC_KIND();

    FORALL_GSCR(INITIALIZE_SCALAR_METRIC_REAL);

  FINALIZE_METRIC_KIND();
}

void
gpu_metrics_KINFO_enable
(
  void
)
{
// GPU kernel characteristics metrics
#undef CURRENT_METRIC
#define CURRENT_METRIC KINFO

  INITIALIZE_METRIC_KIND();

  FORALL_KINFO(INITIALIZE_SCALAR_METRIC_INT_MOVE2PROC)

  FINALIZE_METRIC_KIND();

  metric_desc_t *reg_metric;
  char *reg_formula;

  DIVISION_FORMULA(GPU_KINFO_STMEM);
  DIVISION_FORMULA(GPU_KINFO_DYMEM);
  DIVISION_FORMULA(GPU_KINFO_LMEM);
  DIVISION_FORMULA(GPU_KINFO_WARP_ACT);
  DIVISION_FORMULA(GPU_KINFO_WARP_AVL);
  DIVISION_FORMULA(GPU_KINFO_SREG);
  DIVISION_FORMULA(GPU_KINFO_VREG);
  DIVISION_FORMULA(GPU_KINFO_BLK_THREADS);
  DIVISION_FORMULA(GPU_KINFO_BLK_SMEM);
  DIVISION_FORMULA(GPU_KINFO_BLKS_AVG);
  OCCUPANCY_FORMULA(GPU_KINFO_OCCUPANCY_THR);
}


void
gpu_metrics_GICOPY_enable
(
  void
)
{
// GPU implicit copy metrics
#undef CURRENT_METRIC
#define CURRENT_METRIC GICOPY

  INITIALIZE_METRIC_KIND();

  FORALL_GICOPY(INITIALIZE_SCALAR_METRIC_REAL)

  FINALIZE_METRIC_KIND();
}


void
gpu_metrics_GLMEM_enable
(
  void
)
{
// GPU local memory access metrics
#undef CURRENT_METRIC
#define CURRENT_METRIC GLMEM

  INITIALIZE_METRIC_KIND();

  FORALL_GLMEM(INITIALIZE_INDEXED_METRIC_INT)

  FINALIZE_METRIC_KIND();
}


void
gpu_metrics_GGMEM_enable
(
  void
)
{
// GPU global memory access metrics
#undef CURRENT_METRIC
#define CURRENT_METRIC GGMEM

  INITIALIZE_METRIC_KIND();

  FORALL_GGMEM(INITIALIZE_INDEXED_METRIC_INT)

  FINALIZE_METRIC_KIND();
}


void
gpu_metrics_GPU_INST_enable
(
  void
)
{
#undef CURRENT_METRIC
#define CURRENT_METRIC GPU_INST

  INITIALIZE_METRIC_KIND();

  FORALL_GPU_INST(INITIALIZE_SCALAR_METRIC_INT)

  // hide block level instruction metrics in hpcviewer
  hpcrun_set_display(METRIC_ID(GPU_BLOCK_EXECUTION_COUNT), HPCRUN_FMT_METRIC_INVISIBLE);
  hpcrun_set_display(METRIC_ID(GPU_BLOCK_LATENCY), HPCRUN_FMT_METRIC_INVISIBLE);
  hpcrun_set_display(METRIC_ID(GPU_BLOCK_ACTIVE_SIMD_LANES), HPCRUN_FMT_METRIC_INVISIBLE);

  FINALIZE_METRIC_KIND();

  metric_desc_t *thrds_to_cover_latency_metric;
  char *thrds_to_cover_latency_formula;
  THREADS_TO_COVER_LATENCY_FORMULA();
}


void
gpu_metrics_GPU_CYCLES_TYPE_enable
(
  bool hide_cycles
)
{
#undef CURRENT_METRIC
#define CURRENT_METRIC GPU_CYCLES_TYPE
  FORALL_GPU_CYCLES_TYPE(INITIALIZE_SINGLETON_METRIC_INT);

  if (hide_cycles) {
    FORALL_GPU_CYCLES_TYPE(HIDE_INDEXED_METRIC);
  }
}

void
gpu_metrics_GPU_INST_TYPE_enable
(
  int gpu_kind
)
{
#undef CURRENT_METRIC
#define CURRENT_METRIC GPU_INST_TYPE
  FORALL_GPU_INST_TYPE(INITIALIZE_SINGLETON_METRIC_INT);

  FORALL_GPU_INST_TYPE(HIDE_INDEXED_METRIC);

  FORALL_ISU(POPULATE_TOPDOWN, gpu_kind);
}


void
set_ratio_percent_metric
(
  int percent_metric_id,
  int numerator_metric_id,
  int denominator_metric_id
)
{
  hpcrun_set_percent(percent_metric_id, 0);
  hpcrun_set_display(percent_metric_id, HPCRUN_FMT_METRIC_SHOW);
  metric_desc_t *reg_metric = hpcrun_id2metric_linked(percent_metric_id);
  char *reg_formula = hpcrun_malloc_safe(sizeof(char) * MAX_CHAR_FORMULA);
  sprintf(reg_formula, "100*(#%d/#%d)", numerator_metric_id, denominator_metric_id);
  reg_metric->formula = reg_formula;
  reg_metric->format = FORMAT_DISPLAY_PERCENTAGE;
}


void
gpu_metrics_GPU_UTIL_METRICS_enable
(
  void
)
{
#undef CURRENT_METRIC
#define CURRENT_METRIC GPU_UTIL_METRICS
  FORALL_GPU_UTIL_METRICS(INITIALIZE_SINGLETON_METRIC_REAL);

set_ratio_percent_metric(
  APPLY(METRIC_ID, GPU_UTIL_METRICS)[GPU_UTIL_METRICS_WAVE_UTL],
  APPLY(METRIC_ID, GPU_UTIL_METRICS)[GPU_UTIL_METRICS_WAVE_ACT],
   APPLY(METRIC_ID, GPU_UTIL_METRICS)[GPU_UTIL_METRICS_WAVE_AVL]);

set_ratio_percent_metric(
  APPLY(METRIC_ID, GPU_UTIL_METRICS)[GPU_UTIL_METRICS_THR_UTL],
  APPLY(METRIC_ID, GPU_UTIL_METRICS)[GPU_UTIL_METRICS_THR_ACT],
  APPLY(METRIC_ID, GPU_UTIL_METRICS)[GPU_UTIL_METRICS_THR_AVL]);

  SET_DISPLAY_INDEXED_METRIC(GPU_UTIL, GPU_UTIL_METRICS_WAVE_ACT,
                             HPCRUN_FMT_METRIC_HIDE);
  SET_DISPLAY_INDEXED_METRIC(GPU_UTIL, GPU_UTIL_METRICS_WAVE_AVL,
                             HPCRUN_FMT_METRIC_HIDE);

  SET_DISPLAY_INDEXED_METRIC(GPU_UTIL, GPU_UTIL_METRICS_THR_ACT,
                             HPCRUN_FMT_METRIC_HIDE);
  SET_DISPLAY_INDEXED_METRIC(GPU_UTIL, GPU_UTIL_METRICS_THR_AVL,
                             HPCRUN_FMT_METRIC_HIDE);
}


void
gpu_metrics_GPU_PIPE_enable
(
  void
)
{
#undef CURRENT_METRIC
#define CURRENT_METRIC GPU_PIPE_TYPE_ISU
  FORALL_GPU_PIPE_TYPE_ISU(INITIALIZE_SINGLETON_METRIC_INT);

  FORALL_GPU_PIPE_TYPE_ISU(HIDE_INDEXED_METRIC);

#undef CURRENT_METRIC
#define CURRENT_METRIC GPU_PIPE_TYPE_STL
  FORALL_GPU_PIPE_TYPE_STL(INITIALIZE_SINGLETON_METRIC_INT);

  FORALL_GPU_PIPE_TYPE_STL(HIDE_INDEXED_METRIC);
}

void
gpu_metrics_GSAMP_enable
(
  void
)
{
#undef CURRENT_METRIC
#define CURRENT_METRIC GSAMP

  INITIALIZE_METRIC_KIND();

  FORALL_GSAMP_INT(INITIALIZE_SCALAR_METRIC_INT_MOVE2PROC);

  FORALL_GSAMP_INT(HIDE_SCALAR_METRIC);

  FORALL_GSAMP_REAL(INITIALIZE_SCALAR_METRIC_REAL_MOVE2PROC);

  FINALIZE_METRIC_KIND();

  hpcrun_set_percent(METRIC_ID(GPU_SAMPLE_UTILIZATION), 1);

  metric_desc_t *util_metric =
    hpcrun_id2metric_linked(METRIC_ID(GPU_SAMPLE_UTILIZATION));

  char *util_formula = hpcrun_malloc_safe(sizeof(char) * MAX_CHAR_FORMULA);

  sprintf(util_formula, "min(100, max(0, 100*#%d/#%d))", METRIC_ID(GPU_SAMPLE_TOTAL),
          METRIC_ID(GPU_SAMPLE_EXPECTED));

  util_metric->formula = util_formula;
  util_metric->format = FORMAT_DISPLAY_PERCENTAGE;
}


void
gpu_metrics_GBR_enable
(
  void
)
{
// GPU branch instruction metrics
#undef CURRENT_METRIC
#define CURRENT_METRIC GBR

  INITIALIZE_METRIC_KIND();

  FORALL_GBR(INITIALIZE_SCALAR_METRIC_INT)

  FINALIZE_METRIC_KIND();
}


void
mt_node_metric_create
(
  mt_node_t *node,
  void *arg
)
{
  int metric_id =
    hpcrun_set_new_metric_desc_and_period(topdown_kind, node->info->metric_name,
      gpu_topdown_help[node->info->index].desc,
      MetricFlags_ValFmt_Int, 1, metric_property_none);
  node->info->metric_index = metric_id;

  if (node->parent) hpcrun_set_display(metric_id, HPCRUN_FMT_METRIC_HIDE);

  hpcrun_set_percent(metric_id, 1);

  metric_desc_t *reg_metric = hpcrun_id2metric_linked(metric_id);
  reg_metric->formula = node->info->formula;
}

void
mt_node_set_dependencies
(
  mt_node_t *node,
  void *arg
)
{
  if (node->first_child && node->info->formula) {
    // node has children AND node is in use (has a formula): state relationship to children
    hpcrun_metric_set_dependency(node->info->metric_index, METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);
  }
  if (node->parent && node->info->metric_index != METRIC_ID_NONE) {
    int index = ++gpu_topdown_children[node->parent->info->index];
    hpcrun_metric_set_parent_ordered(node->info->metric_index, node->parent->info->metric_name, index);
    PRINT_TD("%*s%s order_index=%d\n",node->depth*2, "", node->info->metric_name, index);
  } else {
    PRINT_TD("%*s%s\n",node->depth*2, "", node->info->metric_name);
  }
}


void
gpu_metrics_GPU_INST_STALL_enable
(
  int gpu_kind
)
{
#undef CURRENT_METRIC
#define CURRENT_METRIC GPU_INST_STALL

  INITIALIZE_METRIC_KIND();

  FORALL_GPU_INST_STALL(INITIALIZE_INDEXED_METRIC_INT)

  FORALL_GPU_INST_STALL(HIDE_INDEXED_METRIC);

  FINALIZE_METRIC_KIND();

  FORALL_STL(POPULATE_TOPDOWN, gpu_kind);
}


void
gpu_metrics_GPU_TopDown_create
(
  void
)
{
  gpu_topdown_open_kind();
  mt_node_t *root =
    mt_hierarchy_create(gpu_topdown_info, sizeof(gpu_topdown_info)/sizeof(mt_node_info_t),
      mt_node_metric_create);
  mt_node_dfs(root, mt_node_set_dependencies, MT_TREE_PRE_ORDER, 0);
#if DEBUG_TOPDOWN
  mt_hierarchy_dump(root);
#endif
  gpu_topdown_close_kind();
}


int
gpu_metrics_GPU_CTR_enable
(
  int total,
  const char **counter_name,
  const char **counter_desc
)
{
  if (total == 0) return 0;

  gpu_counter_hpcrun_metric_id_array = (int *)malloc(sizeof(int) * total);

  GPU_COUNTER_METRIC_KIND_INFO = hpcrun_metrics_new_kind();

  for (int i = 0; i < total; ++i)
  {
    gpu_counter_hpcrun_metric_id_array[i] = hpcrun_set_new_metric_desc_and_period(
        GPU_COUNTER_METRIC_KIND_INFO, counter_name[i], counter_desc[i],
        MetricFlags_ValFmt_Real, 1, metric_property_none);
    hpcrun_set_move2proc(gpu_counter_hpcrun_metric_id_array[i], true);
  }

  hpcrun_close_kind(GPU_COUNTER_METRIC_KIND_INFO);

  return gpu_counter_hpcrun_metric_id_array[0];
}


void
gpu_metrics_GXFER_enable
(
  void
)
{
#undef CURRENT_METRIC
#define CURRENT_METRIC GXFER

  INITIALIZE_METRIC_KIND();

  FORALL_GXFER(INITIALIZE_SCALAR_METRIC_INT)

  FINALIZE_METRIC_KIND();
}


void
gpu_metrics_INTEL_OPTIMIZATION_enable
(
  void
)
{
#undef CURRENT_METRIC
#define CURRENT_METRIC INTEL_OPTIMIZATION

  INITIALIZE_METRIC_KIND();

  FORALL_INTEL_OPTIMIZATION(INITIALIZE_SCALAR_METRIC_INT)

  FINALIZE_METRIC_KIND();
}


void
gpu_metrics_BLAME_SHIFT_enable
(
  void
)
{
#undef CURRENT_METRIC
#define CURRENT_METRIC BLAME_SHIFT

  INITIALIZE_METRIC_KIND();

  FORALL_BLAME_SHIFT(INITIALIZE_SCALAR_METRIC_REAL)
}


void
gpu_metrics_gpu_utilization_enable
(
  void
)
{
#undef CURRENT_METRIC
#define CURRENT_METRIC GPU_UTILIZATION

  INITIALIZE_METRIC_KIND();

  FORALL_GPU_UTILIZATION(INITIALIZE_SCALAR_METRIC_INT)

  metric_desc_t *active_metric, *stalled_metric, *idle_metric;
  char *active_formula, *stall_formula, *idle_formula;
  GPU_UTILIZATION_FORMULA();
}
