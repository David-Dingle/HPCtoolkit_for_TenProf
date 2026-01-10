// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0
//
// SPDX-License-Identifier: MIT
// Copyright (C) 2024 Intel Corporation
// This file was inspired by and uses some code fragments from Intel's
// MIT-licensed pti-gpu (https://github.com/intel/pti-gpu)

// -*-Mode: C++;-*-

#ifndef LEVEL0_TRACING_H_
#define LEVEL0_TRACING_H_

//*****************************************************************************
// level zero includes
//*****************************************************************************

#include <level_zero/layers/zel_tracing_api.h>


//******************************************************************************
// local includes
//******************************************************************************

#include "level0-assert.hpp"
#include "level0-tracing-callbacks.hpp"


//*****************************************************************************
 // Forward Declaration
//*****************************************************************************

class ZeCollector;


//******************************************************************************
// interface operations
//******************************************************************************

bool
level0CreateTracer
(
  ZeCollector* collector
);

void
level0DestroyTracer
(
);


#endif // LEVEL0_TRACING_H_
