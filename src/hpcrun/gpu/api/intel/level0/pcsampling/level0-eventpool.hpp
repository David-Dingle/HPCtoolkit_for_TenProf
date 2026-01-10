// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0
//
// SPDX-License-Identifier: MIT
// Copyright (C) 2024 Intel Corporation
// This file was inspired by and uses some code fragments from Intel's
// MIT-licensed pti-gpu (https://github.com/intel/pti-gpu)

// -*-Mode: C++;-*-

#ifndef LEVEL0_EVENTPOOL_HPP
#define LEVEL0_EVENTPOOL_HPP

//*****************************************************************************
// level zero includes
//*****************************************************************************

#include <level_zero/ze_api.h>


//*****************************************************************************
// local includes
//*****************************************************************************

#include "../../../../../foil/level0.h"
#include "level0-assert.hpp"


//******************************************************************************
// interface operations
//******************************************************************************

ze_event_pool_handle_t
level0CreateEventPool
(
  ze_context_handle_t context,                           // [in] handle of the context object
  ze_device_handle_t device,                             // [in] device handle which have visibility to the event pool
  uint32_t event_count,                                  // [in] number of events that can be allocated from this pool
  ze_event_pool_flag_t event_pool_flag                   // [in] flags controlling event pool behavior and scope
);

#endif // LEVEL0_EVENTPOOL_HPP
