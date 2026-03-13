// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*- // technically C99

// metric_context.h
// this file contains the definition of the metric context struct
// used by metrics.c or metric.h to manage the parent-child relationship between metrics.

#ifndef HPCTOOLKIT_METRIC_CONTEXT_H
#define HPCTOOLKIT_METRIC_CONTEXT_H

#include "hpcrun-fmt.h"

#if defined(__cplusplus)
extern "C" {
#endif

// possible "error" codes returned by `metric_context_get_parent_by_desc()`
// - METRIC_CONTEXT_NO_PARENT: The metric has no parent. This is not an error.
// - METRIC_CONTEXT_PARENT_UNKNOWN: The parent metric is unknown, or invalid registration occurs.
// - METRIC_CONTEXT_ERROR: An error occurred while retrieving the parent metric.
#define METRIC_CONTEXT_NO_PARENT       (-1)
#define METRIC_CONTEXT_PARENT_UNKNOWN  (-2)
#define METRIC_CONTEXT_ERROR           (-3)

/// @brief Different types of dependencies between metrics.
/// - METRIC_CONTEXT_DEPENDENCY_NONE: No dependency, the metric has no children (default value)
/// - METRIC_CONTEXT_DEPENDENCY_PEER: %_child = child / (sum_children) x 100
/// - METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT: The metric is the sum of the child metrics. They are the same unit.
/// - METRIC_CONTEXT_DEPENDENCY_REL: The metric's ratio is the sum of the children's ratio. They are not the same unit.
/// - METRIC_CONTEXT_DEPENDENCY_VIEW: Only one child metric is used, others are empty or hidden.
typedef enum {
    METRIC_CONTEXT_DEPENDENCY_NONE = 0,
    METRIC_CONTEXT_DEPENDENCY_PEERS = 1,           // percent value = value / sum_children x 100
    METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT  = 2, // percent value = value / parent x 100
    METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT = 3, // percent value = value / sum_children x parent_percent
    METRIC_CONTEXT_DEPENDENCY_VIEW = 4             // one child at a time
} metric_context_dependency_t;

typedef enum {
  METRIC_CONTEXT_PRESENTATION_COLUMNS = 0,   // default for flat metrics
  METRIC_CONTEXT_PRESENTATION_TOPDOWN = 1,   // default if the root has children
  METRIC_CONTEXT_PRESENTATION_BAR     = 2    // another option for hierarchical metric
} metric_context_presentation_t;

/// @brief Information about the parent metric relationship
/// The struct contains two primary fields:
/// - parent: either name if not finalized or the ID if finalized
/// - dependency_type: The type of dependency between the parent and child metrics.
typedef struct metric_context_s {
  int orderId;

  // info what kind of dependency to the child metrics
  metric_context_dependency_t dependency_type;

  metric_context_presentation_t presentation_type;

  // flag to indicate if the metric is finalized
  // if it is the case, use the parent `id`, otherwise use the `name`.
  bool finalized;

  // info on parent metric
  // if it has no parent, parent.id == -1 or parent.name == NULL
  union {
    const char *name; // parent's name when it is not finalized
    int id;           // parent's id when it is finalized
  } parent;
} metric_context_t;


// Allocate memory and initialize the map root
void
metric_context_init_hierarchy();

// Free allocated resources
void
metric_context_finalize_hierarchy();

// Register a metric for hierarchy.
// When a new metric is created, it's recommended to call this function.
// It will store the metric's name and its descriptor to a hash table,
// which is used to retrieve the metric descriptor given its name during finalization.
void
metric_context_register_hierarchy(metric_desc_t *desc);

// Retrieve the metric descriptor given its name
// if the metric is not found, return NULL
metric_desc_t*
metric_context_get_desc(const char* name);


/// Specify the parent metric by its name. The parent may not have been created yet.
/// This should be called before "finalization", or the parent hasn't been created yet.
void
metric_context_set_parent_by_name(metric_desc_t *metric_desc, const char* parent_name);


/// Specify the parent metric by its name, and the child's order ID.
/// Note: The parent may not have been created yet.
/// This should be called before "finalization".
void
metric_context_set_parent_by_name_ordered(metric_desc_t *metric_desc, const char* parent_name, int orderId);


/// Set the order ID of the metric.
void
metric_context_set_orderId(metric_desc_t *metric_desc, int orderId);


/// return the order ID of the metric. If the metric has no particular order, it returns 0
int
metric_context_get_orderId(metric_desc_t *metric_desc);


/// specify the parent metric by its ID. The parent must already be created, and
/// the metrics must have been "finalized" before this function is called.
void
metric_context_set_parent_by_id(metric_desc_t *metric_desc, int parent_id);

/// Get the parent metric of a given metric descriptor.
/// Metrics have been finalized before this function is called.
/// returns METRIC_CONTEXT_NO_PARENT if the metric has no parent.
/// See also METRIC_CONTEXT_PARENT_UNKNOWN and METRIC_CONTEXT_ERROR constants
int
metric_context_get_parent_id(metric_desc_t *metric_desc);

/// Get the parent metric name of a given metric, BEFORE finalization.
/// returns NULL if the metric has no parent, or the argument is not valid.
const char*
metric_context_get_parent_name(metric_desc_t *parent_desc);

/// Set the dependency type of a given metric.
/// Metrics may have not been finalized, and the parent may not have been created yet.
/// returns
/// 0 if the operation succeeds
/// -1 if the metric has no parent or metrics are not created yet
int
metric_context_set_dependency_type(metric_desc_t *parent_desc,
                                  metric_context_dependency_t val_dep);

/// Get the dependency type of a given metric.
/// Metrics may have not been finalized, and the parent may not have been created yet.
/// returns METRIC_CONTEXT_DEPENDENCY_NO_DEPENDENCY if the metric has no children or not created yet
metric_context_dependency_t
metric_context_get_dependency_type(metric_desc_t *parent_desc);


/// @brief Set the presentation type of the metric, mostly the root metric.
void
metric_context_set_presentation(metric_desc_t *root_desc, metric_context_presentation_t presentation);

metric_context_presentation_t
metric_context_get_presentation(metric_desc_t *root_desc);

#if defined(__cplusplus)
} /* extern "C" */
#endif

#endif // HPCTOOLKIT_METRIC_CONTEXT_H
