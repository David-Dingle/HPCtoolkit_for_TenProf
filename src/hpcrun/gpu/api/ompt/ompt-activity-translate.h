// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*- // technically C99

#ifndef ompt_activity_translate_h
#define ompt_activity_translate_h


//******************************************************************************
// OpenMP includes
//******************************************************************************

#include "../../../ompt/ompt-device-map.h"
#include "../../../ompt/omp-tools.h"



//******************************************************************************
// type declarations
//******************************************************************************

typedef struct gpu_activity_t gpu_activity_t;
typedef struct cct_node_t cct_node_t;



//******************************************************************************
// interface operations
//******************************************************************************

void
ompt_activity_translate
(
 ompt_translate_time_t ompt_translate_time,
 ompt_device_map_entry_t *device_entry,
 gpu_activity_t *entry,
 ompt_record_ompt_t *record,
 uint64_t *cid_ptr
);



#endif
