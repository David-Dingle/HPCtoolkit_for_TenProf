// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*- // technically C99

//*****************************************************************************
// includes
//*****************************************************************************

#include "metrics.h"
#include "mt-node.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>



//*****************************************************************************
// type declarations
//*****************************************************************************

typedef struct mt_node_apply_t {
  mt_node_fn_t fn;
  void *arg;
  mt_traversal_t order;
} mt_node_apply_t;


typedef struct {
  char *formula;
} mt_node_formula_t;



//*****************************************************************************
// private operations
//*****************************************************************************

static void
mt_node_link
(
  mt_node_t *child,
  mt_node_t *parent
)
{
  if (parent == NULL) {
    child->parent = NULL;
    child->first_child = NULL;
    child->next = NULL;
    child->prev = NULL;
    child->depth = 0;
    return;
  }
  if (parent->first_child) {
    mt_node_t *next = parent->first_child;
    mt_node_t *prev = parent->first_child->prev;

    // link before successor 
    child->next = next;
    next->prev = child;

    // link after predecessor 
    child->prev = prev;
    prev->next = child;
  } else {
    child->prev = child;
    child->next = child;
  }

  // link below parent
  parent->first_child = child;
  child->parent = parent;
  child->depth = parent->depth + 1;
  child->first_child = NULL;
}


mt_node_t *
mt_node_new
(
  mt_node_t *parent,
  mt_node_info_t *info
)
{
  mt_node_t *node = (mt_node_t *) malloc(sizeof(mt_node_t));
  mt_node_link(node, parent);
  node->info = info;
  return node;
}


static void
mt_node_map_children
(
  mt_node_t *node,
  mt_node_fn_t fn,
  void *arg
)
{
  if (node->first_child) {
    // enumerate them in reverse order (the order in which they were inserted)
    mt_node_t *last_child = node->first_child->prev;
    mt_node_t *child = last_child;
    while (child) {
      fn(child, arg);
      child = child->prev;
      if (child == last_child) break;
    }
  }
}


static void
dfs_traverse
( 
  mt_node_t *node,
  void *arg 
)
{
  mt_node_apply_t *apply = (mt_node_apply_t *) arg;
  if (apply->order != MT_TREE_POST_ORDER) apply->fn(node, apply->arg);
  mt_node_map_children(node, dfs_traverse, arg);
  if (apply->order != MT_TREE_PRE_ORDER) apply->fn(node, apply->arg);
}


mt_node_t *
mt_info_parent
(
  mt_node_info_t *infos,
  int index
)
{
  if (infos[index].parent_info_index == MT_NODE_NOPARENT) return NULL;
  return infos[infos[index].parent_info_index].node;
}


mt_node_t *
mt_info_to_node
(
  mt_node_info_t *infos,
  int index
)
{
  mt_node_t *parent = mt_info_parent(infos, index);
  return mt_node_new(parent, &infos[index]);
}


mt_node_t *
mt_info_to_tree
(
  mt_node_info_t *infos,
  unsigned int n
)
{
  for (unsigned int i = 0; i < n; i++) {
    infos[i].node = mt_info_to_node(infos, i);
  }
  return infos[0].node;
}


void
mt_node_dump
(
  mt_node_t *node, 
  void *arg
)
{
  printf("%*s%s id = %d formula = %s\n",
    node->depth * 2, "", 
    node->info->metric_name,
    node->info->metric_index,
    node->info->formula
  );
}



static void
node_formula_add_self
(
  mt_node_t *node, 
  void *arg
)
{
  mt_node_formula_t *builder = (mt_node_formula_t *) arg;
  char *new_formula = NULL;
  if (builder->formula == NULL && node->info->formula) {
    int len = strlen(node->info->formula) + 3;
    new_formula = (char *) malloc(len);
    snprintf(new_formula, len, "%s+0", node->info->formula);
  } else {
    // add non-empty formula
    if (node->info->formula) {
      int len = strlen(builder->formula) + strlen(node->info->formula) + 2;
      new_formula = (char *) malloc(len);
      snprintf(new_formula, len, "%s+%s",builder->formula, node->info->formula);
    }
  }
  if (new_formula) {
    free(builder->formula);
    builder->formula = new_formula;
  }
}


static void
node_formula_create
(
  mt_node_t *node, 
  void *arg
)
{
  mt_node_fn_t metric_create = (mt_node_fn_t) arg;
  char *new_formula = NULL;
  int index = node->info->metric_index;
  if (index != METRIC_ID_NONE) {
    // handle any node (leaf or interior) with a metric in the same way:
    // create a formula for its metric and ignore its children.
    // node formula is #<metric_index>+0. This ensures that the formula
    // for a node won't just be spliced out in favor of its child metric.
    char buffer[64];
    snprintf(buffer, 64, "#%d+0", node->info->metric_index);
    new_formula = strdup(buffer);
  } else {
    // interior node formula is sum of children
    mt_node_formula_t builder = { NULL };
    mt_node_map_children(node, node_formula_add_self, &builder);
    new_formula = builder.formula;
  }
  node->info->formula = new_formula;
  if (new_formula) {
    metric_create(node, 0);
  }
}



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
)
{
  mt_node_apply_t apply = { fn, arg, order };
  dfs_traverse(node, &apply);
}


mt_node_t *
mt_hierarchy_create
(
  mt_node_info_t *infos,
  unsigned int n,
  mt_node_fn_t node_metric_create
)
{
  mt_node_t *root = mt_info_to_tree(infos, n);

  // mt_node_dfs(root, node_metric_create, MT_TREE_POST_ORDER, 0);
  mt_node_dfs(root, node_formula_create, MT_TREE_POST_ORDER, node_metric_create);

  return root;
}


void
mt_hierarchy_dump
(
  mt_node_t *root
)
{
  mt_node_dfs(root, mt_node_dump, MT_TREE_PRE_ORDER, 0);
}


#if UNIT_TEST
//*****************************************************************************
// unit test
//*****************************************************************************

mt_node_info_t nodes[] = {
  {"root", MT_NODE_NOPARENT, 0, NULL},
  {"root:child1", 0, 0, NULL},
  {"root:child2", 0, 0, NULL},
  {"root:child1:child1", 1, 0, NULL},
  {"root:child1:child2", 1, 0, NULL}
};


void
mt_node_metric_create
(
  mt_node_t *node, 
  void *arg
)
{
  static int metric_id = 17;
  node->info->metric_index = metric_id++;
}


int
main(int argc, char **argv)
{
  mt_node_t *root = 
    mt_hierarchy_create(nodes, sizeof(nodes)/sizeof(mt_node_info_t),
      mt_node_metric_create);
  mt_hierarchy_dump(root);

  return 0;
}
#endif