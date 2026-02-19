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

#include <new>


//*****************************************************************************
// local includes
//*****************************************************************************

// #include "level0-collector.hpp"
#include "level0-tracing-callbacks.hpp"
#include "level0-pc-api-receiver.hpp"

extern "C" {
#include "../../../../../messages/messages.h"
}


//******************************************************************************
// public methods
//******************************************************************************

ZeCollector*
ZeCollector::Create
(
)
{
  // Verify that the driver version meets minimum requirements
  if (!level0CheckDriverVersion(1, 2, /*printVersion=*/false)) {
    EEMSG("Level0: Failed to create collector: driver version requirements not met");
    return nullptr;
  }

  void* raw = pcsampling::allocMemory(sizeof(ZeCollector));
  if (!raw) {
    EEMSG("Level0: Failed to allocate memory for ZeCollector");
    return nullptr;
  }

  ZeCollector* collector = new (raw) ZeCollector();

#if 0
  if (!level0CreateTracer(collector)) {
    EEMSG("Level0: Failed to create tracer for collector");
    ZeCollector::Destroy(collector);
    return nullptr;
  }
#endif

  level0InitializeKernelBaseAddressFunction();

  return collector;
}

ZeCollector::ZeCollector
(
)
{
  // Enumerate and set up all available devices
  level0EnumerateAndSetupDevices();
}

ZeCollector::~ZeCollector()
{
#if 0
  // Clean up tracer resources
  level0DestroyTracer();
#endif

  // Dump collected kernel profiles
  level0DumpKernelProfiles();
}

void
ZeCollector::Destroy
(
  ZeCollector* collector
)
{
  if (!collector) return;
  collector->~ZeCollector();
  pcsampling::freeMemory(collector);
}
