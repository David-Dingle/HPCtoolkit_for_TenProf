// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0
//
// SPDX-License-Identifier: MIT
// Copyright (C) 2024 Intel Corporation
// This file was inspired by and uses some code fragments from Intel's
// MIT-licensed pti-gpu (https://github.com/intel/pti-gpu)

// -*-Mode: C++;-*-

#ifndef LEVEL0_COLLECTOR_H_
#define LEVEL0_COLLECTOR_H_

//*****************************************************************************
// level zero includes
//*****************************************************************************

#include <level_zero/ze_api.h>
#include <level_zero/zet_api.h>


//******************************************************************************
// local includes
//******************************************************************************

#include "level0-assert.hpp"
#include "level0-device.hpp"
#include "level0-driver.hpp"
#include "level0-logging.hpp"
#include "level0-metric-profiler.hpp"
#include "level0-module.hpp"
#include "level0-tracing-callback-methods.hpp"
#include "level0-tracing.hpp"


//*****************************************************************************
// class definition
//*****************************************************************************

class ZeCollector {
 public:
 static ZeCollector* Create();
  static void Destroy(ZeCollector* collector);
  ZeCollector(const ZeCollector& that) = delete;
  ZeCollector& operator=(const ZeCollector& that) = delete;
  ~ZeCollector();

 private:
  ZeCollector();
};


#endif // LEVEL0_COLLECTOR_H_
