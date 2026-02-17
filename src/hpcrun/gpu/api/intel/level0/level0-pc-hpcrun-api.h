// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

#ifndef _LEVEL0_PC_HPCRUN_API_H_
#define _LEVEL0_PC_HPCRUN_API_H_

//******************************************************************************
// system includes
//******************************************************************************

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// Include Level Zero headers for proper type definitions
#include <level_zero/ze_api.h>
#include <level_zero/zet_api.h>
#include <level_zero/layers/zel_tracing_api.h>

#include "../../../../../common/lean/mcs-lock.h"
#include "../../../common/gpu-monitoring.h"


//******************************************************************************
// forward declarations
//******************************************************************************

typedef struct gpu_activity_t gpu_activity_t;
typedef struct gpu_activity_channel_t gpu_activity_channel_t;
typedef struct zebin_id_map_entry_s zebin_id_map_entry_t;


//******************************************************************************
// macros
//******************************************************************************

#define LEVEL0_PC_API_VERSION 1


//******************************************************************************
// type definitions
//******************************************************************************

// Error codes for proper error propagation
typedef enum {
    LEVEL0_PC_SUCCESS = 0,
    LEVEL0_PC_ERROR_INIT_FAILED = -1,
    LEVEL0_PC_ERROR_LIBRARY_LOAD = -2,
    LEVEL0_PC_ERROR_LEVEL0_API = -3,
    LEVEL0_PC_ERROR_RESOURCE_EXHAUSTED = -4,
    LEVEL0_PC_ERROR_VERSION_MISMATCH = -5,
    LEVEL0_PC_ERROR_NOT_SUPPORTED = -6
} level0_pc_result_t;

// Capabilities for feature negotiation
typedef struct level0_pc_capabilities_t {
    uint32_t api_version;
    bool supports_stall_sampling;
    bool supports_instruction_sampling;
    size_t max_buffer_size;
} level0_pc_capabilities_t;

// Function pointer types for cleaner API definition
typedef void (*level0_pc_error_handler_t)(int error_code, const char* message,
                                          const char* file, int line);
typedef void (*level0_pc_warning_handler_t)(const char* fmt, ...);
typedef void (*level0_pc_cleanup_handler_t)(void* arg);
typedef void (*correlation_handler_fn_t)(uint64_t, gpu_activity_channel_t*, void*);

// API structure for functions PC sampling needs from libhpcrun
typedef struct level0_pc_hpcrun_api_t {
    // API version for compatibility checking
    uint32_t api_version;

    // Memory management - CRITICAL for cross-library safety
    gpu_activity_t* (*gpu_activity_alloc)(void);
    void (*gpu_activity_free)(gpu_activity_t* activity);
    gpu_activity_t** (*gpu_activity_batch_alloc)(size_t count);
    void (*gpu_activity_batch_free)(gpu_activity_t** activities, size_t count);
    void (*gpu_activity_init)(gpu_activity_t* activity);

    // General memory allocation (for thread args, etc.)
    void* (*hpcrun_malloc)(size_t size);
    void (*hpcrun_free)(void* ptr);

    // Thread management - Must use hpcrun's thread infrastructure
    int (*create_profiling_thread)(void* (*thread_func)(void*), void* arg, const char* name);
    void (*join_profiling_thread)(int thread_id);

    // sample period
    gpu_instruction_sampling_period_t (*get_sample_period)();

    // Error handling - No exit() calls allowed
    level0_pc_error_handler_t error_handler;
    level0_pc_warning_handler_t warning_handler;

    // Safe entry/exit
    int (*safe_enter)(void);
    void (*safe_exit)(void);

    // GPU activity channel operations
    gpu_activity_channel_t* (*gpu_activity_channel_lookup)(void);
    void (*gpu_activity_channel_send)(gpu_activity_channel_t* channel, const gpu_activity_t* activity);
    uint32_t (*gpu_activity_channel_correlation_id_get_thread_id)(uint64_t correlation_id);

    // Direct activity send using correlation ID (for PC sampling thread)
    void (*gpu_activity_send)(uint64_t correlation_id, gpu_activity_t* activity);

    // Correlation channel operations
    void (*gpu_correlation_channel_send)(uint64_t idx, uint64_t host_correlation_id,
                                        gpu_activity_channel_t* channel);
    void (*gpu_correlation_channel_receive)(uint64_t idx,
                                           void (*receive_fn)(uint64_t, gpu_activity_channel_t*, void*), void* data);

    // Thread monitoring
    void (*monitor_disable_new_threads)(void);
    void (*monitor_enable_new_threads)(void);

    // Synchronization primitives
    void* (*mutex_alloc)(void);
    void (*mutex_free)(void* mutex);
    void (*mutex_lock)(void* mutex);
    void (*mutex_unlock)(void* mutex);

    // MCS lock helpers
    void (*mcs_lock)(mcs_lock_t* lock, mcs_node_t* node);
    void (*mcs_unlock)(mcs_lock_t* lock, mcs_node_t* node);

    // Other utilities
    uint64_t (*hpcrun_nanotime)(void);
    void (*messages_warn)(const char* fmt, ...);
    void (*messages_error)(const char* fmt, ...);
    void (*tmsg)(int level, const char* fmt, ...);

    // Environment variable access
    const char* (*getenv)(const char* name);

    // Hashing utilities
    int (*crypto_compute_hash_string)(const void* data, size_t size,
                                      char* out, unsigned int out_len);

    // Cleanup registration
    int (*register_cleanup_handler)(level0_pc_cleanup_handler_t handler, void* arg);

    // Zebin ID map operations
    zebin_id_map_entry_t* (*zebin_id_map_lookup)(uint32_t id);
    uint32_t (*zebin_id_map_entry_hpctoolkit_id_get)(zebin_id_map_entry_t* entry);
    void (*level0FillKernelSizeMap)(zebin_id_map_entry_t* entry);
    size_t (*kernel_size_lookup)(const char* kernel_name);
} level0_pc_hpcrun_api_t;


//******************************************************************************
// interface functions exported by PC sampling library
//******************************************************************************

#ifdef __cplusplus
extern "C" {
#endif

// Version and capability checking
uint32_t level0_pc_get_api_version(void);
const level0_pc_capabilities_t* level0_pc_get_capabilities(void);

// Set the API table from hpcrun
void level0_pc_hpcrun_api_set(level0_pc_hpcrun_api_t* api);

// Initialization with error propagation
level0_pc_result_t level0_pc_init(
    char* error_buffer,
    size_t error_buffer_size
);

level0_pc_result_t level0_pc_shutdown(void);
// bool level0_pc_enabled(void);

// Context-based profiler creation
void* level0_pc_profiler_create(
    level0_pc_result_t* result
);

void level0_pc_profiler_destroy(void* profiler);

// Correlation ID management
void level0_pc_update_correlation_id(uint64_t cid, gpu_activity_channel_t* channel, void* context);

//----------------------------------------------------------------------
// C wrappers for PC sampling prologue and epilogue functions
//----------------------------------------------------------------------

void pc_OnExitModuleCreate(
  ze_module_create_params_t* params,
  ze_result_t result
);

void pc_OnEnterModuleDestroy(
  ze_module_destroy_params_t* params
);

void pc_OnExitKernelCreate(
  ze_kernel_create_params_t *params,
  ze_result_t result
);

void pc_OnEnterCommandListAppendLaunchKernel(
  ze_command_list_append_launch_kernel_params_t* params
);

void pc_OnExitCommandListAppendLaunchKernel(
  ze_command_list_append_launch_kernel_params_t* params
);

void pc_OnExitCommandListCreateImmediate(
  ze_command_list_create_immediate_params_t* params,
  void* global_user_data
);
  
#ifdef __cplusplus
}
#endif

#endif // _LEVEL0_PC_HPCRUN_API_H_
