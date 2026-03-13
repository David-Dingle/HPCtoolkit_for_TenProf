// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// metrics_test.cpp

#include "gmock/gmock.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

extern "C" {
#include "../common/lean/hpcrun-fmt.h"
#include "../common/lean/metric_context.h"
#include "metrics.h"
}

#include <atomic>
#define ATOMIC(T) std::atomic<T>

using ::testing::Eq;
using ::testing::Ge;
using ::testing::IsNull;
using ::testing::Lt;
using ::testing::NotNull;
using ::testing::StrEq;

// ---------- Minimal type definitions and stubs for testing ----------

// Atomic state to track finalization (simplified version)
typedef enum { KIND_UNINITIALIZED, KIND_INITIALIZING, KIND_INITIALIZED } kind_state_t;

static ATOMIC(kind_state_t) kind_state;

#define MAX_TEST_METRICS 100

// the index of test_metric_data is the metric ID
static metric_desc_t* test_metric_data[MAX_TEST_METRICS];
static int test_metric_count = 0;

// Stub implementation of hpcrun_id2metric_linked for testing (before finalization)
extern "C" metric_desc_t* hpcrun_id2metric_linked(int metric_id) {
  if (metric_id >= 0 && metric_id < test_metric_count)
    return test_metric_data[metric_id];

  return nullptr;
}

// Stub implementation of hpcrun_id2metric for testing
extern "C" metric_desc_t* hpcrun_id2metric(int metric_id) {
  if (atomic_load(&kind_state) != KIND_INITIALIZED)
    return nullptr;

  return hpcrun_id2metric_linked(metric_id);
}

static metric_desc_t* get_metric_desc(int metric_id) {
  metric_desc_t* desc = nullptr;
  if (atomic_load(&kind_state) != KIND_INITIALIZED)
    desc = hpcrun_id2metric_linked(metric_id);
  else
    desc = hpcrun_id2metric(metric_id);

  return desc;
}

// Implementation of the functions we're testing
extern "C" void hpcrun_metric_set_parent(int metric_id, const char* parent_name) {
  metric_desc_t* desc = get_metric_desc(metric_id);
  metric_context_set_parent_by_name(desc, parent_name);
}

extern "C" int hpcrun_metric_get_parent(int metric_id) {
  metric_desc_t* desc = get_metric_desc(metric_id);
  return metric_context_get_parent_id(desc);
}

extern "C" void hpcrun_metric_set_parent_ordered(int metric_id, const char* parent_name,
                                                 int order_id) {
  metric_desc_t* desc = get_metric_desc(metric_id);
  metric_context_set_parent_by_name_ordered(desc, parent_name, order_id);
}

int hpcrun_metric_get_order_id(int metric_id) {
  metric_desc_t* desc = get_metric_desc(metric_id);
  return metric_context_get_orderId(desc);
}

extern "C" void hpcrun_metric_set_dependency(int metric_id,
                                             metric_context_dependency_t val_dep) {
  metric_desc_t* desc = get_metric_desc(metric_id);
  metric_context_set_dependency_type(desc, val_dep);
}

extern "C" metric_context_dependency_t hpcrun_metric_get_dependency(int metric_id) {
  metric_desc_t* desc = get_metric_desc(metric_id);
  return metric_context_get_dependency_type(desc);
}

// Helper to finalize metrics in tests
extern "C" void test_finalize_metrics() {
  if (atomic_load(&kind_state) == KIND_INITIALIZED)
    return;

  for (int i = 0; i < test_metric_count; i++) {
    metric_desc_t* desc = test_metric_data[i];
    const char* parent_name = metric_context_get_parent_name(desc);
    if (parent_name) {
      metric_desc_t* parent_desc = metric_context_get_desc(parent_name);
      if (parent_desc) {
        for (int j = 0; j < test_metric_count; j++) {
          if (test_metric_data[j] == parent_desc && parent_desc != desc) {
            metric_context_set_parent_by_id(desc, j);
            break;
          }
        }
      }
    }
  }
  atomic_store(&kind_state, KIND_INITIALIZED);
}

// Helper function to create a test metric
static metric_desc_t* create_test_metric(const char* name, int id) {
  auto* desc = static_cast<metric_desc_t*>(calloc(1, sizeof(metric_desc_t)));
  desc->name = strdup(name);
  desc->description = nullptr;
  desc->context = nullptr;

  if (test_metric_count < MAX_TEST_METRICS) {
    test_metric_data[id] = desc;
    test_metric_count++;
  }

  metric_context_register_hierarchy(desc);
  return desc;
}

// Helper function to free a test metric
static void free_test_metric(metric_desc_t* desc) {
  if (desc) {
    if (desc->name)
      free(const_cast<char*>(desc->name));
    if (desc->context)
      free(desc->context);
    free(desc);
  }
}

// Helper to reset test state
static void reset_test_state() {
  for (int i = 0; i < test_metric_count; i++) {
    // Don't free here, will be freed in TearDown
    test_metric_data[i] = nullptr;
  }
  test_metric_count = 0;
  atomic_store(&kind_state, KIND_UNINITIALIZED);
}

// ---------- Test Fixture ----------

class MetricsParentTest : public ::testing::Test {
protected:
  void SetUp() override {
    // Reset test state
    reset_test_state();

    // Initialize metric hierarchy
    metric_context_init_hierarchy();

    // Create test metrics with IDs
    parent_metric_ = create_test_metric("parent_metric", 0);
    parent_id_ = 0;

    child1_metric_ = create_test_metric("child1_metric", 1);
    child1_id_ = 1;

    child2_metric_ = create_test_metric("child2_metric", 2);
    child2_id_ = 2;

    standalone_metric_ = create_test_metric("standalone_metric", 3);
    standalone_id_ = 3;
  }

  void TearDown() override {
    // Clean up metric hierarchy
    metric_context_finalize_hierarchy();

    // Free test metrics
    free_test_metric(parent_metric_);
    free_test_metric(child1_metric_);
    free_test_metric(child2_metric_);
    free_test_metric(standalone_metric_);

    // Reset state
    reset_test_state();
  }

  metric_desc_t* parent_metric_ = nullptr;
  metric_desc_t* child1_metric_ = nullptr;
  metric_desc_t* child2_metric_ = nullptr;
  metric_desc_t* standalone_metric_ = nullptr;

  int parent_id_ = -1;
  int child1_id_ = -1;
  int child2_id_ = -1;
  int standalone_id_ = -1;
};

// ---------- Basic functionality tests (before finalization) ----------

TEST_F(MetricsParentTest, SetParentBeforeFinalization) {
  // Set parent before metrics are finalized
  hpcrun_metric_set_parent(child1_id_, "parent_metric");

  // Should not crash
  SUCCEED();
}

TEST_F(MetricsParentTest, GetParentBeforeFinalization) {
  // Set parent before finalization
  hpcrun_metric_set_parent(child1_id_, "parent_metric");

  // Try to get parent before finalization
  int parent = hpcrun_metric_get_parent(child1_id_);

  // Before finalization, parent lookup returns unknown
  EXPECT_THAT(parent, METRIC_CONTEXT_PARENT_UNKNOWN);
}

TEST_F(MetricsParentTest, SetParentWithInvalidMetricId) {
  // Try to set parent with invalid metric ID
  hpcrun_metric_set_parent(-1, "parent_metric");

  // Should not crash
  SUCCEED();
}

TEST_F(MetricsParentTest, GetParentWithInvalidMetricId) {
  // Try to get parent with invalid metric ID
  int parent = hpcrun_metric_get_parent(-1);

  // Should return METRIC_CONTEXT_ERROR for invalid ID
  EXPECT_THAT(parent, METRIC_CONTEXT_ERROR);
}

TEST_F(MetricsParentTest, SetParentWithNullName) {
  // Try to set parent with NULL name
  hpcrun_metric_set_parent(child1_id_, nullptr);

  // Should not crash
  SUCCEED();
}

TEST_F(MetricsParentTest, GetParentWithLargeInvalidId) {
  // Try to get parent with very large invalid ID
  int parent = hpcrun_metric_get_parent(9999);

  // Should return METRIC_CONTEXT_ERROR for invalid ID
  EXPECT_THAT(parent, METRIC_CONTEXT_ERROR);
}

// ---------- Tests after finalization ----------

TEST_F(MetricsParentTest, SetAndGetParentAfterFinalization) {
  // Set parent relationship
  hpcrun_metric_set_parent(child1_id_, "parent_metric");

  // Finalize metrics to establish relationships
  test_finalize_metrics();

  // Get parent after finalization
  int parent = hpcrun_metric_get_parent(child1_id_);

  // Verify parent is correctly retrieved
  ASSERT_GE(parent, 0);
  EXPECT_EQ(parent, parent_id_);
}

TEST_F(MetricsParentTest, GetParentForMetricWithoutParent) {
  // Don't set any parent for standalone_id_

  // Finalize metrics
  test_finalize_metrics();

  // Get parent for metric without parent
  int parent = hpcrun_metric_get_parent(standalone_id_);

  // Should return no parent
  EXPECT_EQ(parent, METRIC_CONTEXT_NO_PARENT);
}

TEST_F(MetricsParentTest, MultipleChildrenSameParent) {
  // Set same parent for multiple children
  hpcrun_metric_set_parent(child1_id_, "parent_metric");
  hpcrun_metric_set_parent(child2_id_, "parent_metric");

  // Finalize metrics
  test_finalize_metrics();

  // Verify both children have the same parent
  int parent1 = hpcrun_metric_get_parent(child1_id_);
  int parent2 = hpcrun_metric_get_parent(child2_id_);

  ASSERT_GE(parent1, 0);
  ASSERT_GE(parent2, 0);
  EXPECT_EQ(parent1, parent2);
  EXPECT_EQ(parent1, parent_id_);
}

TEST_F(MetricsParentTest, SetParentWithNonexistentParentName) {
  // Set parent to a name that doesn't exist
  hpcrun_metric_set_parent(child1_id_, "nonexistent_metric");

  // Finalize metrics
  test_finalize_metrics();

  // Get parent - should return error since parent doesn't exist
  int parent = hpcrun_metric_get_parent(child1_id_);

  EXPECT_LT(parent, 0); // error or unknown parent
}

TEST_F(MetricsParentTest, GetParentAfterFinalizationWithInvalidId) {
  // Finalize metrics
  test_finalize_metrics();

  // Try to get parent with invalid ID after finalization
  int parent = hpcrun_metric_get_parent(9999);

  // Should return error
  EXPECT_EQ(parent, METRIC_CONTEXT_ERROR);
}

TEST_F(MetricsParentTest, SetParentMultipleTimes) {
  // Set parent multiple times (overwriting previous setting)
  hpcrun_metric_set_parent(child1_id_, "parent_metric");
  hpcrun_metric_set_parent(child1_id_, "child2_metric");

  // Finalize metrics
  test_finalize_metrics();

  // Get parent - should be the last one set
  int parent = hpcrun_metric_get_parent(child1_id_);

  ASSERT_GE(parent, 0);
  EXPECT_EQ(parent, child2_id_);
}

// ---------- Integration tests ----------

TEST_F(MetricsParentTest, CompleteWorkflowWithParentChild) {
  // Set up parent-child relationship
  hpcrun_metric_set_parent(child1_id_, "parent_metric");

  // Verify we can get metric descriptors before finalization
  metric_desc_t* child_desc = hpcrun_id2metric_linked(child1_id_);
  ASSERT_THAT(child_desc, NotNull());
  EXPECT_THAT(child_desc->name, StrEq("child1_metric"));

  // Finalize metrics
  test_finalize_metrics();

  // Verify we can still get metric descriptors after finalization
  metric_desc_t* child_desc_after = hpcrun_id2metric(child1_id_);
  ASSERT_THAT(child_desc_after, NotNull());
  EXPECT_THAT(child_desc_after->name, StrEq("child1_metric"));

  // Get parent after finalization
  int parent = hpcrun_metric_get_parent(child1_id_);
  ASSERT_GE(parent, 0);
  EXPECT_EQ(parent, parent_id_);
}

TEST_F(MetricsParentTest, ThreeLevelHierarchy) {
  // Create a three-level hierarchy:
  // grandparent_metric -> parent_metric -> child1_metric

  metric_desc_t* grandparent_metric = create_test_metric("grandparent_metric", 4);
  int grandparent_id = 4;
  hpcrun_metric_set_dependency(grandparent_id, METRIC_CONTEXT_DEPENDENCY_PEERS);

  // Set up hierarchy
  hpcrun_metric_set_parent(parent_id_, "grandparent_metric");
  hpcrun_metric_set_dependency(parent_id_, METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);

  hpcrun_metric_set_parent(child1_id_, "parent_metric");

  // Finalize metrics
  test_finalize_metrics();

  // Verify child1's parent is parent_metric
  int child_parent = hpcrun_metric_get_parent(child1_id_);
  EXPECT_EQ(child_parent, parent_id_);

  metric_context_dependency_t child_dep_type = hpcrun_metric_get_dependency(child1_id_);
  EXPECT_EQ(child_dep_type, METRIC_CONTEXT_DEPENDENCY_NONE);

  // Verify parent's parent is grandparent_metric
  int parent_parent = hpcrun_metric_get_parent(parent_id_);
  EXPECT_EQ(parent_parent, grandparent_id);

  metric_context_dependency_t dep_type = hpcrun_metric_get_dependency(parent_id_);
  EXPECT_EQ(dep_type, METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);

  // Verify grandparent has unknown parent
  int grandparent_parent = hpcrun_metric_get_parent(grandparent_id);
  EXPECT_EQ(grandparent_parent, METRIC_CONTEXT_PARENT_UNKNOWN);

  metric_context_dependency_t grandparent_dep_type =
      hpcrun_metric_get_dependency(grandparent_id);
  EXPECT_EQ(grandparent_dep_type, METRIC_CONTEXT_DEPENDENCY_PEERS);

  free_test_metric(grandparent_metric);
}

TEST_F(MetricsParentTest, MixedMetricsWithAndWithoutParents) {
  // Create a mix of metrics with and without parents
  metric_desc_t* metric1 = create_test_metric("metric1", 5);
  metric_desc_t* metric2 = create_test_metric("metric2", 6);
  metric_desc_t* metric3 = create_test_metric("metric3", 7);

  // Set parents for some but not all
  hpcrun_metric_set_parent(6, "metric1");
  // metric3 has no parent

  // Finalize metrics
  test_finalize_metrics();

  // Verify metric1 has no parent
  EXPECT_LT(hpcrun_metric_get_parent(5), 0);

  // Verify metric2 has metric1 as parent
  int parent2 = hpcrun_metric_get_parent(6);
  EXPECT_EQ(parent2, 5);

  // Verify metric3 has no parent
  EXPECT_LT(hpcrun_metric_get_parent(7), 0);

  free_test_metric(metric1);
  free_test_metric(metric2);
  free_test_metric(metric3);
}

// ---------- Edge case tests ----------

TEST_F(MetricsParentTest, SetParentToSelf) {
  // Try to set a metric as its own parent
  hpcrun_metric_set_parent(child1_id_, "child1_metric");

  // Finalize metrics
  test_finalize_metrics();

  // Get parent - this creates a self-reference
  int parent = hpcrun_metric_get_parent(child1_id_);

  // The metric can't be its own parent (implementation doesn't allow this)
  ASSERT_THAT(parent, Lt(0));
  EXPECT_THAT(parent, Eq(METRIC_CONTEXT_PARENT_UNKNOWN));
}

TEST_F(MetricsParentTest, SetParentAfterFinalization) {
  // Finalize metrics first
  test_finalize_metrics();

  // Try to set parent after finalization
  hpcrun_metric_set_parent(child1_id_, "parent_metric");

  // Get parent - the parent should be set even after finalization
  int parent = hpcrun_metric_get_parent(child1_id_);

  // After finalization, setting parent should still work, but parent should be unknown
  // again until the metric is finalized again
  ASSERT_THAT(parent, Eq(METRIC_CONTEXT_PARENT_UNKNOWN));
}

// ---------- ordered tests ----------

TEST_F(MetricsParentTest, MetricChildOrdered) {
  // Set parent
  hpcrun_metric_set_parent_ordered(child1_id_, "parent_metric", 1);
  hpcrun_metric_set_parent_ordered(child2_id_, "parent_metric", 2);

  // Finalize metrics
  test_finalize_metrics();

  int child1_order = hpcrun_metric_get_order_id(child1_id_);
  EXPECT_EQ(1, child1_order);

  int child2_order = hpcrun_metric_get_order_id(child2_id_);
  EXPECT_THAT(2, child2_order);
}

// ---------- Stress tests ----------

TEST_F(MetricsParentTest, RepeatedGetParentCalls) {
  // Set parent
  hpcrun_metric_set_parent(child1_id_, "parent_metric");

  // Finalize metrics
  test_finalize_metrics();

  // Call get_parent many times to ensure consistency
  for (int i = 0; i < 100; ++i) {
    int parent = hpcrun_metric_get_parent(child1_id_);
    ASSERT_THAT(parent, Ge(0));
    EXPECT_THAT(parent, Eq(parent_id_));
  }
}

TEST_F(MetricsParentTest, AlternatingSetAndGetBeforeFinalization) {
  // Alternate between setting and getting parent before finalization
  hpcrun_metric_set_parent(child1_id_, "parent_metric");
  hpcrun_metric_get_parent(child1_id_);

  hpcrun_metric_set_parent(child2_id_, "parent_metric");
  hpcrun_metric_get_parent(child2_id_);

  // Finalize and verify
  test_finalize_metrics();

  int parent1 = hpcrun_metric_get_parent(child1_id_);
  int parent2 = hpcrun_metric_get_parent(child2_id_);

  ASSERT_THAT(parent1, Ge(0));
  ASSERT_THAT(parent2, Ge(0));
  EXPECT_EQ(parent1, parent2);
}

TEST_F(MetricsParentTest, EmptyMetricName) {
  // Create a metric with empty name
  metric_desc_t* empty_metric = create_test_metric("", 8);

  hpcrun_metric_set_parent(child1_id_, "");

  // Finalize metrics
  test_finalize_metrics();

  // Get parent
  int parent = hpcrun_metric_get_parent(child1_id_);

  // should be invalid parent?
  ASSERT_EQ(parent, METRIC_CONTEXT_PARENT_UNKNOWN);

  free_test_metric(empty_metric);
}
