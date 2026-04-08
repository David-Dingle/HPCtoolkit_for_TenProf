// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*- // technically C99
/* metric_name_map.c */

#define _GNU_SOURCE

#include <stdlib.h>
#include <string.h>

#include "hpcrun-fmt.h"

#include "metric_name_map.h"

struct metric_name_map_entry {
  const char    *key;   // metric name
  metric_desc_t *value; // descriptor pointer
  unsigned char state; // 0 = empty, 1 = occupied, 2 = tombstone
};

struct metric_name_map {
  struct metric_name_map_entry *entries;
  size_t                        capacity;   // always power of two
  size_t                        size;       // number of occupied entries
  size_t                        resize_threshold; // capacity * load_factor
};

/* Load factor ~0.75 for good speed/memory tradeoff. */
static const float METRIC_MAP_LOAD_FACTOR = 0.75f;
static const size_t METRIC_MAP_MIN_CAPACITY = 16;


/// @brief Calculate the hash value for a given metric name using FNV-1a algorithm.
/// See https://en.wikipedia.org/wiki/Fowler%E2%80%93Noll%E2%80%93Vo_hash_function
/// @param s The metric name to hash.
/// @return The hash value.
uint64_t
metric_name_hash(const char *s)
{
  const unsigned char *p = (const unsigned char *) s;
  uint64_t h = 14695981039346656037ULL; // 64-bit FNV offset basis
  while (*p) {
    h ^= (uint64_t)(*p++);
    h *= 1099511628211ULL;
  }
  return h;
}

static size_t
next_power_of_two(size_t x)
{
  if (x < METRIC_MAP_MIN_CAPACITY) return METRIC_MAP_MIN_CAPACITY;
  x--;
  x |= x >> 1;
  x |= x >> 2;
  x |= x >> 4;
  x |= x >> 8;
  x |= x >> 16;
#if SIZE_MAX > 0xffffffffu
  x |= x >> 32;
#endif
  x++;
  return x;
}

metric_name_map_t *
metric_name_map_create(size_t initial_capacity)
{
  metric_name_map_t *map = (metric_name_map_t *) malloc(sizeof(*map));
  if (!map) return NULL;

  size_t cap = next_power_of_two(initial_capacity ? initial_capacity
                                                  : METRIC_MAP_MIN_CAPACITY);
  map->entries = (struct metric_name_map_entry *)
                 calloc(cap, sizeof(struct metric_name_map_entry));
  if (!map->entries) {
    free(map);
    return NULL;
  }

  map->capacity = cap;
  map->size = 0;
  map->resize_threshold = (size_t)(cap * METRIC_MAP_LOAD_FACTOR);
  return map;
}

void
metric_name_map_destroy(metric_name_map_t *map)
{
  if (!map) return;
  free(map->entries);
  free(map);
}

static int
metric_name_map_rehash(metric_name_map_t *map, size_t new_capacity)
{
  struct metric_name_map_entry *old_entries = map->entries;
  size_t old_cap = map->capacity;

  struct metric_name_map_entry *new_entries =
    (struct metric_name_map_entry *)
    calloc(new_capacity, sizeof(struct metric_name_map_entry));
  if (!new_entries) return -1;

  map->entries = new_entries;
  map->capacity = new_capacity;
  map->size = 0;
  map->resize_threshold = (size_t)(new_capacity * METRIC_MAP_LOAD_FACTOR);

  for (size_t i = 0; i < old_cap; ++i) {
    if (old_entries[i].state == 1) {
      /* reinsert */
      const char *key = old_entries[i].key;
      metric_desc_t *val = old_entries[i].value;
      uint64_t h = metric_name_hash(key);
      size_t idx = (size_t) h & (new_capacity - 1);

      while (1) {
        if (new_entries[idx].state != 1) {
          new_entries[idx].key = key;
          new_entries[idx].value = val;
          new_entries[idx].state = 1;
          map->size++;
          break;
        }
        idx = (idx + 1) & (new_capacity - 1);
      }
    }
  }

  free(old_entries);
  return 0;
}

int
metric_name_map_insert(metric_name_map_t *map,
                       const char        *name,
                       metric_desc_t     *desc)
{
  if (!map || !name) return -1;

  if (map->size >= map->resize_threshold) {
    if (metric_name_map_rehash(map, map->capacity * 2) != 0) {
      return -1;
    }
  }

  uint64_t h = metric_name_hash(name);
  size_t idx = (size_t) h & (map->capacity - 1);

  size_t first_tombstone = (size_t)(-1);

  while (1) {
    struct metric_name_map_entry *e = &map->entries[idx];

    if (e->state == 0) {
      /* empty slot */
      size_t use_idx = (first_tombstone != (size_t)(-1))
                         ? first_tombstone : idx;
      e = &map->entries[use_idx];
      e->key = name;
      e->value = desc;
      e->state = 1;
      map->size++;
      return 0;
    } else if (e->state == 2) {
      /* tombstone */
      if (first_tombstone == (size_t)(-1)) first_tombstone = idx;
    } else if (e->state == 1) {
      /* occupied */
      if (strcmp(e->key, name) == 0) {
        /* update existing */
        e->value = desc;
        return 0;
      }
    }

    idx = (idx + 1) & (map->capacity - 1);
  }

  return 0;
}

metric_desc_t *
metric_name_map_lookup(metric_name_map_t *map,
                       const char        *name)
{
  if (!map || !name) return NULL;

  uint64_t h = metric_name_hash(name);
  size_t idx = (size_t) h & (map->capacity - 1);

  while (1) {
    struct metric_name_map_entry *e = &map->entries[idx];

    if (e->state == 0) {
      /* empty: not found */
      return NULL;
    } else if (e->state == 1) {
      if (strcmp(e->key, name) == 0) {
        return e->value;
      }
    }
    /* if tombstone (2), keep probing */

    idx = (idx + 1) & (map->capacity - 1);
  }
}

int
metric_name_map_remove(metric_name_map_t *map,
                       const char        *name)
{
  if (!map || !name) return 0;

  uint64_t h = metric_name_hash(name);
  size_t idx = (size_t) h & (map->capacity - 1);

  while (1) {
    struct metric_name_map_entry *e = &map->entries[idx];

    if (e->state == 0) {
      /* empty: not found */
      return 0;
    } else if (e->state == 1) {
      if (strcmp(e->key, name) == 0) {
        e->state = 2;  /* tombstone */
        e->key = NULL;
        e->value = NULL;
        return 1;
      }
    }

    idx = (idx + 1) & (map->capacity - 1);
  }
}

int
metric_name_map_foreach(metric_name_map_t     *map,
                        metric_name_map_iter_fn fn,
                        void                  *user_data)
{
  if (!map || !fn) return -1;

  for (size_t i = 0; i < map->capacity; ++i) {
    struct metric_name_map_entry *e = &map->entries[i];
    if (e->state == 1) {
      int r = fn(e->key, e->value, user_data);
      if (r != 0) return r;
    }
  }
  return 0;
}
