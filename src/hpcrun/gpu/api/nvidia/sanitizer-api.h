#ifndef _HPCTOOLKIT_GPU_NVIDIA_SANITIZER_API_H_
#define _HPCTOOLKIT_GPU_NVIDIA_SANITIZER_API_H_
#include <stdbool.h>
#include <stdint.h>
#include <cuda_runtime_api.h>
#include <cuda.h>

// TENPROF: gdb-reverse-engineered CUDA module struct (not in upstream/open docs).
// Upstream cupti-api.c only exposes the cubin id (cubin_id_v12 at offset 4); the
// sanitizer/redshow path also needs mod_id (module-load instance id at offset 8).
// DrGPUM validated this layout. Kept in this sanitizer-only header so it can't
// collide with cupti-api.c's own local hpctoolkit_cumod_st_t definition.
#if CUDA_VERSION >= 12000
typedef struct {
  uint32_t unknown_field_0[1];
  uint32_t cubin_id;
  uint32_t mod_id;
  uint32_t unknown_field_1[1];
} hpctoolkit_cumod_st_t;
#else
typedef struct {
  uint32_t cubin_id;
  uint32_t unknown_field[1];
  uint32_t mod_id;
} hpctoolkit_cumod_st_t;
#endif

typedef enum redshow_init_analysis{
  REDSHOW_UNDEFINED_ANALYSIS,
  REDSHOW_REDUNDANCY_ANALYSIS,
  REDSHOW_DATA_FLOW_ANALYSIS,
  REDSHOW_VALUE_PATTERN_ANALYSIS,
  REDSHOW_MEMORY_PROFILE_ANALYSIS,
  REDSHOW_MEMORY_HEATMAP_ANALYSIS,
  REDSHOW_MEMORY_LIVENESS_ANALYSIS,
  REDSHOW_DATA_DEPENDENCY_ANALYSIS,
  REDSHOW_TORCH_MONITOR_ANALYSIS,
  REDSHOW_TORCH_VIEW_ANALYSIS,
} redshow_init_analysis_t;

redshow_init_analysis_t get_init_analysis();

void set_init_analysis(redshow_init_analysis_t val);

/**
 * --------------------------------------------
 * */
CUcontext
My_Get_Context();

void
My_Set_Context(CUcontext context);

int
sanitizer_bind();

void
sanitizer_redundancy_analysis_enable();

void
sanitizer_data_flow_analysis_enable();

void
sanitizer_value_pattern_analysis_enable();

void
sanitizer_memory_profile_analysis_enable();

void
sanitizer_memory_heatmap_analysis_enable();

void
sanitizer_memory_liveness_analysis_enable();

void 
sanitizer_data_dependency_analysis_enable();

void 
sanitizer_torch_monitor_analysis_enable();

void
sanitizer_torch_view_analysis_enable();

// for sub-allocation callback
void
memory_sub_alloc_callback (void *ptr, size_t size);

void
sanitizer_callbacks_subscribe();

// TENPROF: lightweight re-subscribe (CUPTI sanitizer only, no redshow re-init) for
// the kernel_replay PC->SAN revival -- the full subscribe re-runs torch-monitor
// domain enable which exit(1)s on the 2nd call.
void
sanitizer_callbacks_resubscribe();

void
sanitizer_callbacks_unsubscribe();

void
sanitizer_stop_flag_set();

void
sanitizer_stop_flag_unset();

void
sanitizer_device_flush(void *args);

void
sanitizer_device_shutdown(void *args);

void
sanitizer_init();

void
sanitizer_process_init();

void
sanitizer_process_signal();

void
sanitizer_async_config(bool async);

void
sanitizer_function_config(char *whitelist, char *blacklist);

void
sanitizer_buffer_config(int gpu_patch_record_num, int buffer_pool_size);

void
sanitizer_approx_level_config(int approx_level);

void
sanitizer_views_config(int pc_views, int mem_views);

void
sanitizer_data_type_config(char *data_type);

void
sanitizer_read_trace_ignore_config(int read_trace_ignore);

void
sanitizer_data_flow_hash_config(int data_flow_hash);

void
sanitizer_liveness_ongpu_config(int liveness_ongpu);

void
sanitizer_torch_analysis_config(int torch_analysis);

void
sanitizer_torch_analysis_ongpu_config(int torch_ongpu);

void
sanitizer_torch_view_config(int torch_view);

void
sanitizer_torch_view_ongpu_config(int torch_view_ongpu);

size_t
sanitizer_gpu_patch_record_num_get();

size_t
sanitizer_gpu_analysis_record_num_get();

int
sanitizer_buffer_pool_size_get();

void
sanitizer_gpu_analysis_config(int gpu_analysis_blocks);

// TENPROF kernel_replay: the SAN pass runs first and mints the natural
// persistent_id; this exposes it (thread-local) so the checkpoint controller can
// stamp the PC pass's pc_samples with the SAME id (the join key). torch_view logs
// this id as ctx_id.
void sanitizer_replay_last_kernel_id_set(int32_t kid);
int32_t sanitizer_replay_last_kernel_id_get(void);

#endif
