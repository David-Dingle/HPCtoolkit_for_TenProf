// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0
//
// SPDX-License-Identifier: MIT
// Copyright (C) 2024 Intel Corporation
// This file was inspired by and uses some code fragments from Intel's
// MIT-licensed pti-gpu (https://github.com/intel/pti-gpu)

// -*-Mode: C++;-*-

//*****************************************************************************
// system includes
//*****************************************************************************

#include <cstring>
#include <cstdarg>
#include <cstdio>
#include <atomic>
#include <string>


//*****************************************************************************
// local includes
//*****************************************************************************

#include "../level0-pc-hpcrun-api.h"
#include "level0-kernel-size-map.hpp"


//*****************************************************************************
// global data
//*****************************************************************************

// Global API pointer - received from libhpcrun
static level0_pc_hpcrun_api_t* hpcrun_api = nullptr;

// Initialization state
static std::atomic<bool> api_initialized(false);


//*****************************************************************************
// capabilities definition
//*****************************************************************************

static const level0_pc_capabilities_t level0_pc_capabilities = {
    .api_version = LEVEL0_PC_API_VERSION,
    .supports_stall_sampling = true,
    .supports_instruction_sampling = false,  // Not yet implemented
    .max_buffer_size = 1024 * 1024  // 1MB default buffer size
};


//*****************************************************************************
// exported functions (called from libhpcrun)
//*****************************************************************************

extern "C" {

__attribute__((visibility("default")))
uint32_t
level0_pc_get_api_version(void)
{
    return LEVEL0_PC_API_VERSION;
}


__attribute__((visibility("default")))
const level0_pc_capabilities_t*
level0_pc_get_capabilities(void)
{
    return &level0_pc_capabilities;
}


__attribute__((visibility("default")))
void
level0_pc_hpcrun_api_set(level0_pc_hpcrun_api_t* api)
{
    if (api && api->api_version == LEVEL0_PC_API_VERSION) {
        hpcrun_api = api;
        api_initialized = true;
    }
}

} // extern "C"


//*****************************************************************************
// wrapper functions for use within PC sampling library
//*****************************************************************************

namespace pcsampling {

namespace {

constexpr size_t kMessageBufferSize = 1024;

void emitFormattedMessage(void (*fn)(const char*, ...), const char* fmt, va_list args)
{
    if (!fn || !fmt) {
        return;
    }

    char buffer[kMessageBufferSize];
    va_list copy;
    va_copy(copy, args);
    int written = vsnprintf(buffer, sizeof(buffer), fmt, copy);
    va_end(copy);

    if (written < 0) {
        return;
    }

    if (static_cast<size_t>(written) >= sizeof(buffer)) {
        constexpr char kTruncatedSuffix[] = " ...";
        size_t suffix_len = sizeof(kTruncatedSuffix) - 1;
        if (suffix_len < sizeof(buffer)) {
            std::memcpy(buffer + sizeof(buffer) - suffix_len - 1, kTruncatedSuffix, suffix_len);
            buffer[sizeof(buffer) - 1] = '\0';
        }
    }

    fn("%s", buffer);
}

} // namespace

bool
isInitialized()
{
    return api_initialized.load() && hpcrun_api != nullptr;
}

level0_pc_hpcrun_api_t*
getHpcrunApi()
{
    return hpcrun_api;
}


//-----------------------------------------------------------------------------
// Memory management wrappers
//-----------------------------------------------------------------------------

gpu_activity_t*
allocActivity()
{
    if (hpcrun_api && hpcrun_api->gpu_activity_alloc) {
        return hpcrun_api->gpu_activity_alloc();
    }
    return nullptr;
}


void
freeActivity(gpu_activity_t* activity)
{
    if (hpcrun_api && hpcrun_api->gpu_activity_free) {
        hpcrun_api->gpu_activity_free(activity);
    }
}


void
initActivity(gpu_activity_t* activity)
{
    if (hpcrun_api && hpcrun_api->gpu_activity_init && activity) {
        hpcrun_api->gpu_activity_init(activity);
    }
}


gpu_activity_t**
allocActivityBatch(size_t count)
{
    if (hpcrun_api && hpcrun_api->gpu_activity_batch_alloc) {
        return hpcrun_api->gpu_activity_batch_alloc(count);
    }
    return nullptr;
}


void
freeActivityBatch(gpu_activity_t** activities, size_t count)
{
    if (hpcrun_api && hpcrun_api->gpu_activity_batch_free) {
        hpcrun_api->gpu_activity_batch_free(activities, count);
    }
}


void*
allocMemory(size_t size)
{
    if (hpcrun_api && hpcrun_api->hpcrun_malloc) {
        return hpcrun_api->hpcrun_malloc(size);
    }
    return nullptr;
}


void
freeMemory(void* ptr)
{
    if (hpcrun_api && hpcrun_api->hpcrun_free) {
        hpcrun_api->hpcrun_free(ptr);
    }
}


//-----------------------------------------------------------------------------
// Thread management wrappers
//-----------------------------------------------------------------------------

int
createProfilingThread(void* (*thread_func)(void*), void* arg, const char* name)
{
    if (hpcrun_api && hpcrun_api->create_profiling_thread) {
        return hpcrun_api->create_profiling_thread(thread_func, arg, name);
    }
    return -1;
}


void
joinProfilingThread(int thread_id)
{
    if (hpcrun_api && hpcrun_api->join_profiling_thread) {
        hpcrun_api->join_profiling_thread(thread_id);
    }
}


void
disableNewThreads()
{
    if (hpcrun_api && hpcrun_api->monitor_disable_new_threads) {
        hpcrun_api->monitor_disable_new_threads();
    }
}


void
enableNewThreads()
{
    if (hpcrun_api && hpcrun_api->monitor_enable_new_threads) {
        hpcrun_api->monitor_enable_new_threads();
    }
}

//-----------------------------------------------------------------------------
// sample period
//-----------------------------------------------------------------------------


uint64_t
get_sampling_period()
{
    if (hpcrun_api && hpcrun_api->get_sample_period) {
        return hpcrun_api->get_sample_period();
    }
    return 0;
}

//-----------------------------------------------------------------------------
// Error handling wrappers
//-----------------------------------------------------------------------------

void
reportError(level0_pc_result_t error_code, const char* message,
            const char* file, int line)
{
    if (hpcrun_api && hpcrun_api->error_handler) {
        hpcrun_api->error_handler(error_code, message, file, line);
    }
}


void
reportWarning(const char* fmt, ...)
{
    if (hpcrun_api && hpcrun_api->warning_handler) {
        va_list args;
        va_start(args, fmt);
        hpcrun_api->warning_handler(fmt, args);
        va_end(args);
    }
}


//-----------------------------------------------------------------------------
// Safe entry/exit wrappers
//-----------------------------------------------------------------------------

int
safeEnter()
{
    if (hpcrun_api && hpcrun_api->safe_enter) {
        return hpcrun_api->safe_enter();
    }
    return -1;
}


void
safeExit()
{
    if (hpcrun_api && hpcrun_api->safe_exit) {
        hpcrun_api->safe_exit();
    }
}


//-----------------------------------------------------------------------------
// GPU activity channel wrappers
//-----------------------------------------------------------------------------

gpu_activity_channel_t*
lookupActivityChannel(uint32_t thread_id)
{
    if (hpcrun_api && hpcrun_api->gpu_activity_channel_lookup) {
        return hpcrun_api->gpu_activity_channel_lookup();
    }
    return nullptr;
}


void
sendActivity(gpu_activity_channel_t* channel, gpu_activity_t* activity)
{
    if (hpcrun_api && hpcrun_api->gpu_activity_channel_send) {
        hpcrun_api->gpu_activity_channel_send(channel, activity);
    }
}


void
sendActivityDirect(uint64_t correlation_id, gpu_activity_t* activity)
{
    if (hpcrun_api && hpcrun_api->gpu_activity_send) {
        hpcrun_api->gpu_activity_send(correlation_id, activity);
    }
}


uint32_t
getThreadIdFromCorrelationId(uint64_t cid)
{
    if (hpcrun_api && hpcrun_api->gpu_activity_channel_correlation_id_get_thread_id) {
        return hpcrun_api->gpu_activity_channel_correlation_id_get_thread_id(cid);
    }
    return 0;
}


//-----------------------------------------------------------------------------
// Correlation channel wrappers
//-----------------------------------------------------------------------------

void
sendCorrelation(int device_id, uint64_t cid, gpu_activity_channel_t* channel)
{
    if (hpcrun_api && hpcrun_api->gpu_correlation_channel_send) {
        hpcrun_api->gpu_correlation_channel_send(device_id, cid, channel);
    }
}


void
receiveCorrelation(int device_id, correlation_handler_fn_t handler, void* arg)
{
    if (hpcrun_api && hpcrun_api->gpu_correlation_channel_receive) {
        hpcrun_api->gpu_correlation_channel_receive(device_id, handler, arg);
    }
}


void
receiveCorrelationChannel(int device_id, correlation_handler_fn_t handler, void* arg)
{
    if (hpcrun_api && hpcrun_api->gpu_correlation_channel_receive) {
        hpcrun_api->gpu_correlation_channel_receive(device_id, handler, arg);
    }
}


//-----------------------------------------------------------------------------
// Synchronization wrappers
//-----------------------------------------------------------------------------

void*
allocMutex()
{
    if (hpcrun_api && hpcrun_api->mutex_alloc) {
        return hpcrun_api->mutex_alloc();
    }
    return nullptr;
}


void
freeMutex(void* mutex)
{
    if (hpcrun_api && hpcrun_api->mutex_free) {
        hpcrun_api->mutex_free(mutex);
    }
}


void
lockMutex(void* mutex)
{
    if (hpcrun_api && hpcrun_api->mutex_lock) {
        hpcrun_api->mutex_lock(mutex);
    }
}


void
unlockMutex(void* mutex)
{
    if (hpcrun_api && hpcrun_api->mutex_unlock) {
        hpcrun_api->mutex_unlock(mutex);
    }
}


//-----------------------------------------------------------------------------
// Utility wrappers
//-----------------------------------------------------------------------------

uint64_t
nanotime()
{
    if (hpcrun_api && hpcrun_api->hpcrun_nanotime) {
        return hpcrun_api->hpcrun_nanotime();
    }
    return 0;
}


int
computeHashString(const void* data, size_t size, char* out, unsigned int out_len)
{
    if (hpcrun_api && hpcrun_api->crypto_compute_hash_string) {
        return hpcrun_api->crypto_compute_hash_string(data, size, out, out_len);
    }
    return -1;
}


void
mcsLock(mcs_lock_t* lock, mcs_node_t* node)
{
    if (hpcrun_api && hpcrun_api->mcs_lock) {
        hpcrun_api->mcs_lock(lock, node);
    }
}


void
mcsUnlock(mcs_lock_t* lock, mcs_node_t* node)
{
    if (hpcrun_api && hpcrun_api->mcs_unlock) {
        hpcrun_api->mcs_unlock(lock, node);
    }
}


void
warn(const char* fmt, ...)
{
    if (!hpcrun_api || !hpcrun_api->messages_warn) return;

    va_list args;
    va_start(args, fmt);
    emitFormattedMessage(hpcrun_api->messages_warn, fmt, args);
    va_end(args);
}


void
error(const char* fmt, ...)
{
    if (!hpcrun_api || !hpcrun_api->messages_error) return;

    va_list args;
    va_start(args, fmt);
    emitFormattedMessage(hpcrun_api->messages_error, fmt, args);
    va_end(args);
}


const char*
getEnvironmentVariable(const char* name)
{
    if (hpcrun_api && hpcrun_api->getenv) {
        return hpcrun_api->getenv(name);
    }
    return nullptr;
}

//******************************************************************************
// Zebin ID map wrapper functions
//******************************************************************************

zebin_id_map_entry_t*
lookupZebinIdMap(uint32_t id)
{
    if (hpcrun_api && hpcrun_api->zebin_id_map_lookup) {
        return hpcrun_api->zebin_id_map_lookup(id);
    }
    return nullptr;
}


uint32_t
getZebinIdMapEntryHpctoolkitId(zebin_id_map_entry_t* entry)
{
    if (hpcrun_api && hpcrun_api->zebin_id_map_entry_hpctoolkit_id_get) {
        return hpcrun_api->zebin_id_map_entry_hpctoolkit_id_get(entry);
    }
    return 0;
}


void
fillKernelSizeMap(zebin_id_map_entry_t* entry)
{
    if (entry) {
        level0FillKernelSizeMap(entry);
    }
}


size_t
lookupKernelSize(const char* kernel_name)
{
    if (!kernel_name) {
        return static_cast<size_t>(-1);
    }
    return level0GetKernelSize(std::string(kernel_name));
}

} // namespace pcsampling
