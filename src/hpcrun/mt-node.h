// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*- // technically C99

#ifndef mt_node_h
#define mt_node_h

//*****************************************************************************
// type declarations
//*****************************************************************************

#define MT_NODE_NOPARENT -1
// forward declarations
struct mt_node_t;


typedef struct mt_node_info_t {
  unsigned int index;
  char *metric_name;
  int parent_info_index;
  int metric_index;
  struct mt_node_t *node;
  char *formula;
} mt_node_info_t;


typedef struct mt_node_t {
  struct mt_node_t *parent;
  struct mt_node_t *first_child;
  struct mt_node_t *next;
  struct mt_node_t *prev;
  unsigned int depth;
  mt_node_info_t *info;
} mt_node_t;


typedef void (*mt_node_fn_t)(
  mt_node_t *node,
  void *arg
);

typedef enum {
  MT_TREE_PRE_ORDER,
  MT_TREE_IN_ORDER,
  MT_TREE_POST_ORDER
} mt_traversal_t;



//*****************************************************************************
// interface operations
//*****************************************************************************

void
mt_node_dfs
( 
  mt_node_t *node,
  mt_node_fn_t fn,
  mt_traversal_t order,
  void *arg 
);


mt_node_t *
mt_hierarchy_create
(
  mt_node_info_t *infos,
  unsigned int n,
  mt_node_fn_t node_metric_create
);


void
mt_hierarchy_dump
(
  mt_node_t *root
);



#endif
