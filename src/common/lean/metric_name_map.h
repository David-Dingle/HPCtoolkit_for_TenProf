// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*- // technically C99

#ifndef METRIC_NAME_MAP_H
#define METRIC_NAME_MAP_H

#include "hpcrun-fmt.h"

typedef struct metric_name_map metric_name_map_t;

uint64_t
metric_name_hash(const char *s);

/*
 * Create and destroy a name→descriptor map.
 * `initial_capacity` can be 0 to use a default.
 */
metric_name_map_t *
metric_name_map_create(size_t initial_capacity);

void
metric_name_map_destroy(metric_name_map_t *map);

/*
 * Insert or update an entry: name → desc.
 * `name` is not copied; caller must ensure its lifetime
 * covers all lookups (e.g., use metric descriptor's name field).
 * Returns 0 on success, non‑zero on allocation failure.
 */
int
metric_name_map_insert(metric_name_map_t *map,
                       const char        *name,
                       metric_desc_t     *desc);

/*
 * Find descriptor by name. Returns NULL if not found.
 */
metric_desc_t *
metric_name_map_lookup(metric_name_map_t *map,
                       const char        *name);

/*
 * Remove an entry by name. Returns 1 if removed, 0 if not present.
 */
int
metric_name_map_remove(metric_name_map_t *map,
                       const char        *name);

/*
 * Optional: iterate over all entries.
 * Returns 0 when iteration is done.
 */
typedef int (*metric_name_map_iter_fn)(const char              *name,
                                       metric_desc_t     *desc,
                                       void                    *user_data);

int
metric_name_map_foreach(metric_name_map_t     *map,
                        metric_name_map_iter_fn fn,
                        void                  *user_data);

#endif /* METRIC_NAME_MAP_H */
