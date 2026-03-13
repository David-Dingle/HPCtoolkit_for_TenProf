// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*- // technically C99

#define _GNU_SOURCE

#include <stdlib.h>

#include "metric_name_map.h"
#include "metric_context.h"

#include "hpcrun-fmt.h"

//*************************** Macros / Constants **************************

// the default number of metrics to map from string name to metric descriptor
// Most of the time, we only need one or a few metrics.
// Except for GPU and topdown events, this can be 100s or more.
// It is fine to start with a small number and grow as needed.
#define DEFAULT_NUM_METRICS 4


//*************************** struct type **************************


//*************************** Variables **************************

// map from metric name to metric descriptor
// Used to quickly look up metric descriptor for topdown metrics
static metric_name_map_t* metric_name_map = NULL;


static
metric_context_t* allocate_metric_context()
{
  metric_context_t* context = malloc(sizeof(metric_context_t));
  context->dependency_type = METRIC_CONTEXT_DEPENDENCY_NONE;
  context->orderId = 0;

  context->finalized = false;
  context->parent.name = NULL;

  return context;
}

//*************************** API **************************

void
metric_context_init_hierarchy()
{
  if (metric_name_map) return;

  metric_name_map = metric_name_map_create(DEFAULT_NUM_METRICS);
}

// At the moment, this function does nothing
void
metric_context_finalize_hierarchy()
{
  if (metric_name_map)
    metric_name_map_destroy(metric_name_map);

  metric_name_map = NULL;
}

void
metric_context_register_hierarchy(metric_desc_t *metric_desc)
{
  if (!metric_desc) return;

  metric_desc->context = NULL;

  // initialize mapping from metric name to metric descriptor
  metric_context_init_hierarchy();
  metric_name_map_insert(metric_name_map, metric_desc->name, metric_desc);
}

metric_desc_t*
metric_context_get_desc(const char* name)
{
  if (!name) return NULL;
  return metric_name_map_lookup(metric_name_map, name);
}

/// Store the parent name since it may not have been created yet.
void
metric_context_set_parent_by_name(metric_desc_t *metric_desc, const char* parent_name)
{
  if (!metric_desc) return;

  if (!metric_desc->context) {
    metric_desc->context = allocate_metric_context();
  }

  metric_desc->context->parent.name = parent_name;
  metric_desc->context->finalized = false;
}


void
metric_context_set_parent_by_name_ordered(metric_desc_t *metric_desc, const char* parent_name, int orderId)
{
  metric_context_set_parent_by_name(metric_desc, parent_name);
  metric_desc->context->orderId = orderId;
}

void
metric_context_set_orderId(metric_desc_t *metric_desc, int orderId)
{
  if (!metric_desc) return;

  if (!metric_desc->context) {
    metric_desc->context = allocate_metric_context();
  }
  metric_desc->context->orderId = orderId;
}


int
metric_context_get_orderId(metric_desc_t *metric_desc)
{
  if (metric_desc && metric_desc->context) {
    return metric_desc->context->orderId;
  }
  return 0; // default: no particular order
}


/// The parent must already be created, so we assign the pointer directly.
void
metric_context_set_parent_by_id(metric_desc_t *metric_desc, int parent_id)
{
  if (!metric_desc) return;

  if (!metric_desc->context) {
    metric_desc->context = allocate_metric_context();
  }
  metric_desc->context->parent.id = parent_id;
  metric_desc->context->finalized = true;
}

/// Here we assume The parent has been created and finalized.
int
metric_context_get_parent_id(metric_desc_t *metric_desc)
{
  if (!metric_desc) return METRIC_CONTEXT_ERROR; //error, invalid argument
  if (!metric_desc->context) return METRIC_CONTEXT_NO_PARENT; // no parent

  if (metric_desc->context->finalized) {
    return metric_desc->context->parent.id;
  } else {
    // should be an error, we only know the parent name at this stage
    return METRIC_CONTEXT_PARENT_UNKNOWN;
  }
}

const char*
metric_context_get_parent_name(metric_desc_t *metric_desc)
{
  if (!metric_desc || !metric_desc->context) return NULL;

  if (!metric_desc->context->finalized) {
    return metric_desc->context->parent.name;
  } else {
    // error
  }
  return NULL;
}

int
metric_context_set_dependency_type(metric_desc_t *parent_desc,
                                  metric_context_dependency_t val_dep)
{
  if (!parent_desc) return -1;

  if (!parent_desc->context) {
    parent_desc->context = allocate_metric_context();
  }

  parent_desc->context->dependency_type = val_dep;
  return 0;
}

metric_context_dependency_t
metric_context_get_dependency_type(metric_desc_t *parent_desc)
{
  if (!parent_desc || !parent_desc->context) return METRIC_CONTEXT_DEPENDENCY_NONE;

  return parent_desc->context->dependency_type;
}

void
metric_context_set_presentation(metric_desc_t *root_desc, metric_context_presentation_t presentation)
{
    if (!root_desc || !root_desc->context) return;
    root_desc->context->presentation_type = presentation;
}


metric_context_presentation_t
metric_context_get_presentation(metric_desc_t *root_desc)
{
    // default is column
    if (!root_desc || !root_desc->context) return METRIC_CONTEXT_PRESENTATION_COLUMNS;
    return root_desc->context->presentation_type;
}
