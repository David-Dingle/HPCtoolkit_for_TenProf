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

#include <cstdlib>
#include <cstring>


//*****************************************************************************
// local includes
//*****************************************************************************

#include "../level0-pc-hpcrun-api.h"
#include "level0-pc-api-receiver.hpp"
#include "level0-correlation-id.hpp"
#include "level0-pc-manager.hpp"


//*****************************************************************************
// local data
//*****************************************************************************

static bool level0_pc_initialized = false;


//*****************************************************************************
// exported interface (called from libhpcrun via shim)
//*****************************************************************************

extern "C" {

// NOTE: level0_pc_hpcrun_api_set, level0_pc_get_api_version, and
// level0_pc_get_capabilities are implemented in pcsampling-api-receiver.cpp.

__attribute__((visibility("default")))
level0_pc_result_t
level0_pc_init(
  char* error_buffer,
  size_t error_buffer_size
)
{
  if (!pcsampling::isInitialized()) {
    if (error_buffer && error_buffer_size > 0) {
      std::strncpy(error_buffer, "PC sampling API not initialized", error_buffer_size - 1);
      error_buffer[error_buffer_size - 1] = '\0';
    }
    return LEVEL0_PC_ERROR_INIT_FAILED;
  }

  if (level0_pc_initialized) {
    if (error_buffer && error_buffer_size > 0) {
      std::strncpy(error_buffer, "PC sampling already initialized", error_buffer_size - 1);
      error_buffer[error_buffer_size - 1] = '\0';
    }
    return LEVEL0_PC_SUCCESS;
  }

  level0PCSamplingInit();

  if (!level0PCSamplingIsReady()) {
    if (error_buffer && error_buffer_size > 0) {
      std::strncpy(error_buffer, "Level Zero PC sampling initialization failed", error_buffer_size - 1);
      error_buffer[error_buffer_size - 1] = '\0';
    }
    return LEVEL0_PC_ERROR_INIT_FAILED;
  }

  level0_pc_initialized = true;
  return LEVEL0_PC_SUCCESS;
}


__attribute__((visibility("default")))
level0_pc_result_t
level0_pc_shutdown(void)
{
  if (!level0_pc_initialized) {
    return LEVEL0_PC_SUCCESS;
  }

  level0PCSamplingFini();
  level0_pc_initialized = false;
  return LEVEL0_PC_SUCCESS;
}


__attribute__((visibility("default")))
bool
level0_pc_enabled(void)
{
  return level0PCSamplingIsReady();
}


__attribute__((visibility("default")))
void*
level0_pc_profiler_create(
  level0_pc_result_t* result
)
{
  if (!level0_pc_initialized) {
    if (result) *result = LEVEL0_PC_ERROR_INIT_FAILED;
    return nullptr;
  }

  if (result) *result = LEVEL0_PC_SUCCESS;
  return reinterpret_cast<void*>(0x1);
}


__attribute__((visibility("default")))
void
level0_pc_profiler_destroy(void* profiler)
{
  (void)profiler;
}


__attribute__((visibility("default")))
void
level0_pc_update_correlation_id(
  uint64_t cid,
  gpu_activity_channel_t* channel,
  void* context
)
{
  level0UpdateCorrelationId(cid, channel, context);
}

} // extern "C"
