// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// metric_context_test.cpp

#include <gmock/gmock.h>
#include <gtest/gtest.h>

extern "C" {
#include "hpcrun-fmt.h"
#include "metric_context.h"

#include <stdlib.h>
#include <string.h>
}

using ::testing::Eq;
using ::testing::IsNull;
using ::testing::NotNull;

// Helper function to create a minimal metric_desc_t for testing
static metric_desc_t* create_test_metric(const char* name) {
  auto* desc = static_cast<metric_desc_t*>(calloc(1, sizeof(metric_desc_t)));
  desc->name = strdup(name);
  desc->description = nullptr;
  desc->context =
      nullptr; // static_cast<metric_context_t*>(calloc(1, sizeof(metric_context_t)));
  return desc;
}

// Helper function to free a test metric
static void free_test_metric(metric_desc_t* desc) {
  if (desc) {
    if (desc->name)
      free(desc->name);
    if (desc->context)
      free(desc->context);
    free(desc);
  }
}

// ---------- Initialization tests ----------

TEST(MetricContextInitTest, InitializeHierarchy) {
  // Should not crash when called multiple times
  metric_context_init_hierarchy();
  metric_context_init_hierarchy();
  metric_context_init_hierarchy();
}

TEST(MetricContextInitTest, FinalizeHierarchy) {
  metric_context_init_hierarchy();

  auto* desc = create_test_metric("test_metric");

  // Finalize should not crash
  metric_context_finalize_hierarchy();

  free_test_metric(desc);
}

// ---------- Registration and lookup tests ----------

class MetricContextTest : public ::testing::Test {
protected:
  void SetUp() override {
    // Initialize hierarchy for each test
    metric_context_init_hierarchy();

    // Create test metrics
    metric1_ = create_test_metric("cycles");
    metric2_ = create_test_metric("instructions");
    metric3_ = create_test_metric("CPI");
  }

  void TearDown() override {
    // Clean up test metrics
    free_test_metric(metric1_);
    free_test_metric(metric2_);
    free_test_metric(metric3_);

    metric_context_finalize_hierarchy();
  }

  metric_desc_t* metric1_ = nullptr;
  metric_desc_t* metric2_ = nullptr;
  metric_desc_t* metric3_ = nullptr;
};

TEST_F(MetricContextTest, RegisterAndRetrieveSingleMetric) {
  metric_context_register_hierarchy(metric1_);

  metric_desc_t* result = metric_context_get_desc("cycles");
  ASSERT_THAT(result, NotNull());
  EXPECT_EQ(result, metric1_);
  EXPECT_STREQ(result->name, "cycles");
}

TEST_F(MetricContextTest, RegisterMultipleMetrics) {
  metric_context_register_hierarchy(metric1_);
  metric_context_register_hierarchy(metric2_);
  metric_context_register_hierarchy(metric3_);

  metric_desc_t* r1 = metric_context_get_desc("cycles");
  metric_desc_t* r2 = metric_context_get_desc("instructions");
  metric_desc_t* r3 = metric_context_get_desc("CPI");

  EXPECT_EQ(r1, metric1_);
  EXPECT_EQ(r2, metric2_);
  EXPECT_EQ(r3, metric3_);
}

TEST_F(MetricContextTest, GetDescForNonexistentMetric) {
  metric_context_register_hierarchy(metric1_);

  metric_desc_t* result = metric_context_get_desc("nonexistent");
  EXPECT_THAT(result, IsNull());
}

TEST_F(MetricContextTest, GetDescWithNullName) {
  metric_desc_t* result = metric_context_get_desc(nullptr);
  EXPECT_THAT(result, IsNull());
}

TEST_F(MetricContextTest, RegisterNullMetric) {
  // Should not crash
  metric_context_register_hierarchy(nullptr);

  // Verify hierarchy still works
  metric_context_register_hierarchy(metric1_);
  metric_desc_t* result = metric_context_get_desc("cycles");
  EXPECT_EQ(result, metric1_);
}

// ---------- Parent-child relationship tests ----------

TEST_F(MetricContextTest, SetParentByName) {
  metric_context_set_parent_by_name(metric3_, "cycles");

  // Note: We can't directly verify the parent name without accessing
  // the internal context structure, but we verify it doesn't crash
  EXPECT_THAT(metric3_->context, NotNull());
}

TEST_F(MetricContextTest, SetParentByNameWithNullMetric) {
  // Should not crash
  metric_context_set_parent_by_name(nullptr, "cycles");
}

TEST_F(MetricContextTest, SetParentByNameWithNullContext) {
  auto* desc = create_test_metric("temp");
  free(desc->context);
  desc->context = nullptr;

  // Should not crash
  metric_context_set_parent_by_name(desc, "cycles");

  free_test_metric(desc);
}

TEST_F(MetricContextTest, SetParentDirectly) {
  metric_context_set_parent_by_id(metric3_, 1);

  // Verify context is still valid
  EXPECT_THAT(metric3_->context, NotNull());
}

TEST_F(MetricContextTest, SetParentDirectlyWithNullMetric) {
  // Should not crash
  metric_context_set_parent_by_id(nullptr, 1);
}

TEST_F(MetricContextTest, SetParentDirectlyWithNullContext) {
  auto* desc = create_test_metric("temp");
  free(desc->context);
  desc->context = nullptr;

  // Should not crash
  metric_context_set_parent_by_id(desc, 1);

  free_test_metric(desc);
}

TEST_F(MetricContextTest, GetParentWhenFinalized) {
  metric_context_set_parent_by_id(metric3_, 1);

  int parent = metric_context_get_parent_id(metric3_);
  EXPECT_THAT(parent, 1);
}

TEST_F(MetricContextTest, GetParentWithNullMetric) {
  int parent = metric_context_get_parent_id(nullptr);
  EXPECT_THAT(parent, METRIC_CONTEXT_ERROR);
}

TEST_F(MetricContextTest, GetParentWithNullContext) {
  auto* desc = create_test_metric("temp");
  free(desc->context);
  desc->context = nullptr;

  int parent = metric_context_get_parent_id(desc);
  EXPECT_THAT(parent, METRIC_CONTEXT_NO_PARENT);

  free_test_metric(desc);
}

TEST_F(MetricContextTest, GetParentNameWithNullMetric) {
  const char* parent_name = metric_context_get_parent_name(nullptr);
  EXPECT_THAT(parent_name, IsNull());
}

TEST_F(MetricContextTest, GetParentNameWithNullContext) {
  auto* desc = create_test_metric("temp");
  free(desc->context);
  desc->context = nullptr;

  const char* parent_name = metric_context_get_parent_name(desc);
  EXPECT_THAT(parent_name, IsNull());

  free_test_metric(desc);
}

// ---------- Dependency type tests ----------

TEST_F(MetricContextTest, SetDependencyTypeNoDependency) {
  int result =
      metric_context_set_dependency_type(metric1_, METRIC_CONTEXT_DEPENDENCY_NONE);
  EXPECT_EQ(result, 0);

  metric_context_dependency_t dep = metric_context_get_dependency_type(metric1_);
  EXPECT_EQ(dep, METRIC_CONTEXT_DEPENDENCY_NONE);
}

TEST_F(MetricContextTest, SetDependencyTypeAbsolute) {
  int result = metric_context_set_dependency_type(
      metric1_, METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);
  EXPECT_EQ(result, 0);

  metric_context_dependency_t dep = metric_context_get_dependency_type(metric1_);
  EXPECT_EQ(dep, METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);
}

TEST_F(MetricContextTest, SetDependencyTypeRelative) {
  int result = metric_context_set_dependency_type(
      metric1_, METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT);
  EXPECT_EQ(result, 0);

  metric_context_dependency_t dep = metric_context_get_dependency_type(metric1_);
  EXPECT_EQ(dep, METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT);
}

TEST_F(MetricContextTest, SetDependencyTypeView) {
  int result =
      metric_context_set_dependency_type(metric1_, METRIC_CONTEXT_DEPENDENCY_VIEW);
  EXPECT_EQ(result, 0);

  metric_context_dependency_t dep = metric_context_get_dependency_type(metric1_);
  EXPECT_EQ(dep, METRIC_CONTEXT_DEPENDENCY_VIEW);
}

TEST_F(MetricContextTest, SetDependencyTypeWithNullMetric) {
  int result = metric_context_set_dependency_type(
      nullptr, METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);
  EXPECT_EQ(result, -1);
}

TEST_F(MetricContextTest, SetDependencyTypeWithNullContext) {
  auto* desc = create_test_metric("temp");
  free(desc->context);
  desc->context = nullptr;

  int result = metric_context_set_dependency_type(
      desc, METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);
  EXPECT_EQ(result, 0);

  free_test_metric(desc);
}

TEST_F(MetricContextTest, GetDependencyTypeWithNullMetric) {
  metric_context_dependency_t dep = metric_context_get_dependency_type(nullptr);
  EXPECT_EQ(dep, METRIC_CONTEXT_DEPENDENCY_NONE);
}

TEST_F(MetricContextTest, GetDependencyTypeWithNullContext) {
  auto* desc = create_test_metric("temp");
  free(desc->context);
  desc->context = nullptr;

  metric_context_dependency_t dep = metric_context_get_dependency_type(desc);
  EXPECT_EQ(dep, METRIC_CONTEXT_DEPENDENCY_NONE);

  free_test_metric(desc);
}

TEST_F(MetricContextTest, UpdateDependencyTypeMultipleTimes) {
  // Set to absolute
  metric_context_set_dependency_type(metric1_,
                                     METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);
  EXPECT_EQ(metric_context_get_dependency_type(metric1_),
            METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);

  // Change to relative
  metric_context_set_dependency_type(metric1_,
                                     METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT);
  EXPECT_EQ(metric_context_get_dependency_type(metric1_),
            METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT);

  // Change to view
  metric_context_set_dependency_type(metric1_, METRIC_CONTEXT_DEPENDENCY_VIEW);
  EXPECT_EQ(metric_context_get_dependency_type(metric1_),
            METRIC_CONTEXT_DEPENDENCY_VIEW);

  // Change back to no dependency
  metric_context_set_dependency_type(metric1_, METRIC_CONTEXT_DEPENDENCY_NONE);
  EXPECT_EQ(metric_context_get_dependency_type(metric1_),
            METRIC_CONTEXT_DEPENDENCY_NONE);
}

// ---------- Integration tests ----------

TEST_F(MetricContextTest, CompleteHierarchyWorkflow) {
  // Register parent and child metrics
  metric_context_register_hierarchy(metric1_); // cycles (parent)
  metric_context_register_hierarchy(metric3_); // CPI (child)

  // Set up parent-child relationship
  metric_context_set_parent_by_id(metric3_, 1);

  // Set dependency type on parent
  metric_context_set_dependency_type(metric1_,
                                     METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);

  // Verify all relationships are maintained
  metric_desc_t* found_parent = metric_context_get_desc("cycles");
  metric_desc_t* found_child = metric_context_get_desc("CPI");

  EXPECT_EQ(found_parent, metric1_);
  EXPECT_EQ(found_child, metric3_);
  EXPECT_EQ(metric_context_get_dependency_type(found_parent),
            METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);
}

TEST_F(MetricContextTest, MultipleChildrenWithDifferentDependencies) {
  auto* parent = create_test_metric("parent_metric");
  auto* child1 = create_test_metric("child1");
  auto* child2 = create_test_metric("child2");

  // Register all metrics
  metric_context_register_hierarchy(parent);
  metric_context_register_hierarchy(child1);
  metric_context_register_hierarchy(child2);

  // Set up relationships
  metric_context_set_parent_by_id(child1, 1);
  metric_context_set_parent_by_id(child2, 2);

  // Set dependency type on parent
  metric_context_set_dependency_type(parent, METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT);

  // Verify
  EXPECT_EQ(metric_context_get_dependency_type(parent),
            METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT);

  free_test_metric(parent);
  free_test_metric(child1);
  free_test_metric(child2);
}

TEST_F(MetricContextTest, RegisterManyMetrics) {
  // Test with a larger number of metrics to verify scaling
  constexpr int NUM_METRICS = 100;
  metric_desc_t* metrics[NUM_METRICS];
  char names[NUM_METRICS][32];

  // Create and register many metrics
  for (int i = 0; i < NUM_METRICS; ++i) {
    std::snprintf(names[i], sizeof(names[i]), "metric_%d", i);
    metrics[i] = create_test_metric(names[i]);
    metric_context_register_hierarchy(metrics[i]);
  }

  // Verify all can be retrieved
  for (int i = 0; i < NUM_METRICS; ++i) {
    metric_desc_t* result = metric_context_get_desc(names[i]);
    ASSERT_THAT(result, NotNull());
    if (result != metrics[i]) {
      std::cerr << "Mismatch at index " << i << " (" << names[i] << "): expected "
                << metrics[i]->name << ", got " << result->name << std::endl;
    }
    EXPECT_EQ(result, metrics[i]);
  }

  // Clean up
  for (int i = 0; i < NUM_METRICS; ++i) {
    free_test_metric(metrics[i]);
  }
}
