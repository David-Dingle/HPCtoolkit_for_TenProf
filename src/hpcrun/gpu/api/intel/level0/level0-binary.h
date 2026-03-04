// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*- // technically C99

#ifndef level0_binary_h
#define level0_binary_h

//*****************************************************************************
// local includes
//*****************************************************************************

#include "../../../../utilities/ip-normalized.h"

#include "../../common/gpu-binary.h"

#include "level0-api.h"



//******************************************************************************
// interface operations
//******************************************************************************

void
level0_binary_process
(
  ze_module_handle_t module
);

void
level0_module_handle_map_lookup
(
  ze_module_handle_t module,
  const char **hash_string,
  gpu_binary_kind_t *bkind
);

void
level0_module_handle_map_delete
(
  ze_module_handle_t module
);

ip_normalized_t
level0_func_ip_resolve
(
  ze_kernel_handle_t hKernel
);

#endif
