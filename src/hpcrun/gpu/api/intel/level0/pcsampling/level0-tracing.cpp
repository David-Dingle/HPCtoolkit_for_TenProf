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
// local includes
//*****************************************************************************

#include "level0-tracing.hpp"
#include "level0-pc-api-receiver.hpp"


//*****************************************************************************
// local variables
//*****************************************************************************

static zel_tracer_handle_t tracer_ = nullptr;


//*****************************************************************************
// private operations
//*****************************************************************************

static void
configureTracerCallbacks
(
  zel_tracer_handle_t tracer
)
{
  // FIXME -- delete this function/file
  return;
  
  
  // Initialize the prologue and epilogue callback structures with zero
  zet_core_callbacks_t prologue{};
  zet_core_callbacks_t epilogue{};

  // Set callback functions for module and kernel operations
  epilogue.Module.pfnCreateCb = zeModuleCreateOnExit;
  prologue.Module.pfnDestroyCb = zeModuleDestroyOnEnter;
  epilogue.Kernel.pfnCreateCb = zeKernelCreateOnExit;

  // Set callback functions for command list operations
  prologue.CommandList.pfnAppendLaunchKernelCb = zeCommandListAppendLaunchKernelOnEnter;
  epilogue.CommandList.pfnAppendLaunchKernelCb = zeCommandListAppendLaunchKernelOnExit;
  epilogue.CommandList.pfnCreateImmediateCb = zeCommandListCreateImmediateOnExit;

  // Set the prologue callbacks
  ze_result_t status = f_zelTracerSetPrologues(tracer, &prologue);
  level0_check_result(status, __LINE__);

  // Set the epilogue callbacks
  status = f_zelTracerSetEpilogues(tracer, &epilogue);
  level0_check_result(status, __LINE__);

  // Enable the tracer
  status = f_zelTracerSetEnabled(tracer, true);
  level0_check_result(status, __LINE__);
}


//******************************************************************************
// interface operations
//******************************************************************************

bool
level0CreateTracer
(
  ZeCollector* collector
)
{
  // FIXME -- delete this function/file
  return true;

  
  // Configure the tracer descriptor.
  // The pointer provided to pUserData here will be passed as the
  // 'global_user_data' argument to all callbacks associated with this tracer.
  zel_tracer_desc_t tracer_desc = {
    ZEL_STRUCTURE_TYPE_TRACER_EXP_DESC,  // [in] Must be this value
    nullptr,                             // [in][optional] No extension structures used
    /* .pUserData = */ collector         // [in] User context passed to callbacks
  };

  // Create the tracer
  ze_result_t status = f_zelTracerCreate(&tracer_desc, &tracer_);
  if (status != ZE_RESULT_SUCCESS) {
    pcsampling::warn("Unable to create Level Zero tracer");
    return false;
  }

  configureTracerCallbacks(tracer_);
  return true;
}

void
level0DestroyTracer
(
)
{
  if (tracer_ == nullptr) {
    return;  // Nothing to destroy
  }

  try {
    // Disable the tracer
    ze_result_t status = f_zelTracerSetEnabled(tracer_, false);
    level0_check_result(status, __LINE__);

    // Destroy the tracer
    status = f_zelTracerDestroy(tracer_);
    if (status != ZE_RESULT_SUCCESS) {
      pcsampling::warn("Failed to destroy Level Zero tracer: %s", ze_result_to_string(status));
    } else {
      tracer_ = nullptr;
    }
  } catch (const std::exception& e) {
    pcsampling::error("Exception in level0DestroyTracer: %s", e.what());
  }
}
