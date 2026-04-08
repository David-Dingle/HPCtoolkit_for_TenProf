// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// metric_name_map_test.cpp

#include <gmock/gmock.h>
#include <gtest/gtest.h>

extern "C" {
#include "metric_name_map.h"
}
// Minimal stand‑in for metric_desc_t for unit testing.
// Replace with the real definition or include the proper header.
struct metric_desc_t_test {
  const char* name;
  int id;
};

// If metric_name_hash is not visible from C++, declare it here as C.
uint64_t metric_name_hash(const char* s);

using ::testing::IsNull;
using ::testing::NotNull;

// ---------- Hash function tests ----------

TEST(MetricNameHashTest, EmptyString) {
  uint64_t h = metric_name_hash("");
  // For 64‑bit FNV‑1a, empty string hash equals the offset basis.
  uint64_t expected = 14695981039346656037ULL;
  EXPECT_EQ(h, expected);
}

TEST(MetricNameHashTest, SimpleStringsDiffer) {
  uint64_t h_empty = metric_name_hash("");
  uint64_t h_a = metric_name_hash("a");
  uint64_t h_b = metric_name_hash("b");

  EXPECT_NE(h_a, h_empty);
  EXPECT_NE(h_b, h_empty);
  EXPECT_NE(h_a, h_b);
}

TEST(MetricNameHashTest, StableForSameInput) {
  const char* s = "metric_name";
  uint64_t h1 = metric_name_hash(s);
  uint64_t h2 = metric_name_hash(s);
  EXPECT_EQ(h1, h2);
}

// ---------- Map tests ----------

class MetricNameMapTest : public ::testing::Test {
protected:
  void SetUp() override {
    map_ = metric_name_map_create(0);
    ASSERT_THAT(map_, NotNull());
  }

  void TearDown() override {
    if (map_)
      metric_name_map_destroy(map_);
  }

  metric_name_map_t* map_ = nullptr;
};

TEST_F(MetricNameMapTest, InsertAndLookupBasic) {
  metric_desc_t_test m1{"cycles", 1};
  metric_desc_t_test m2{"instructions", 2};
  metric_desc_t_test m3{"CPI", 3};

  EXPECT_EQ(
      metric_name_map_insert(map_, m1.name, reinterpret_cast<metric_desc_t*>(&m1)), 0);
  EXPECT_EQ(
      metric_name_map_insert(map_, m2.name, reinterpret_cast<metric_desc_t*>(&m2)), 0);
  EXPECT_EQ(
      metric_name_map_insert(map_, m3.name, reinterpret_cast<metric_desc_t*>(&m3)), 0);

  auto* r1 =
      reinterpret_cast<metric_desc_t_test*>(metric_name_map_lookup(map_, "cycles"));
  auto* r2 = reinterpret_cast<metric_desc_t_test*>(
      metric_name_map_lookup(map_, "instructions"));
  auto* r3 = reinterpret_cast<metric_desc_t_test*>(metric_name_map_lookup(map_, "CPI"));

  EXPECT_EQ(r1, &m1);
  EXPECT_EQ(r2, &m2);
  EXPECT_EQ(r3, &m3);

  EXPECT_THAT(metric_name_map_lookup(map_, "missing"), IsNull());
}

TEST_F(MetricNameMapTest, UpdateExistingKey) {
  metric_desc_t_test m1{"cycles", 1};
  metric_desc_t_test m1_updated{"cycles", 42};

  EXPECT_EQ(
      metric_name_map_insert(map_, m1.name, reinterpret_cast<metric_desc_t*>(&m1)), 0);

  auto* r1 =
      reinterpret_cast<metric_desc_t_test*>(metric_name_map_lookup(map_, "cycles"));
  ASSERT_EQ(r1, &m1);
  EXPECT_EQ(r1->id, 1);

  // Insert same key with a new value.
  EXPECT_EQ(metric_name_map_insert(map_, m1_updated.name,
                                   reinterpret_cast<metric_desc_t*>(&m1_updated)),
            0);

  auto* r2 =
      reinterpret_cast<metric_desc_t_test*>(metric_name_map_lookup(map_, "cycles"));
  EXPECT_EQ(r2, &m1_updated);
  EXPECT_EQ(r2->id, 42);
}

TEST_F(MetricNameMapTest, RemoveKeyAndKeepOthers) {
  metric_desc_t_test m1{"cycles", 1};
  metric_desc_t_test m2{"instructions", 2};

  metric_name_map_insert(map_, m1.name, reinterpret_cast<metric_desc_t*>(&m1));
  metric_name_map_insert(map_, m2.name, reinterpret_cast<metric_desc_t*>(&m2));

  EXPECT_EQ(metric_name_map_remove(map_, "cycles"), 1);
  EXPECT_THAT(metric_name_map_lookup(map_, "cycles"), IsNull());

  auto* r2 = reinterpret_cast<metric_desc_t_test*>(
      metric_name_map_lookup(map_, "instructions"));
  EXPECT_EQ(r2, &m2);

  EXPECT_EQ(metric_name_map_remove(map_, "cycles"), 0);
}

TEST_F(MetricNameMapTest, ManyEntriesAndRehash) {
  // Force several resizes and check that all entries survive.
  constexpr int N = 1000;
  metric_desc_t_test metrics[N];
  char names[N][32];

  for (int i = 0; i < N; ++i) {
    std::snprintf(names[i], sizeof(names[i]), "metric_%d", i);
    metrics[i].name = names[i];
    metrics[i].id = i;

    EXPECT_EQ(metric_name_map_insert(map_, metrics[i].name,
                                     reinterpret_cast<metric_desc_t*>(&metrics[i])),
              0);
  }

  for (int i = 0; i < N; ++i) {
    auto* r =
        reinterpret_cast<metric_desc_t_test*>(metric_name_map_lookup(map_, names[i]));
    ASSERT_THAT(r, NotNull());
    EXPECT_EQ(r, &metrics[i]);
    EXPECT_EQ(r->id, i);
  }
}

namespace {
int foreach_count_fn(const char* /*name*/, metric_desc_t* /*desc*/, void* user_data) {
  auto* count = static_cast<int*>(user_data);
  ++(*count);
  return 0; // continue
}
} // namespace

TEST_F(MetricNameMapTest, ForeachVisitsAllEntries) {
  metric_desc_t_test m1{"cycles", 1};
  metric_desc_t_test m2{"instructions", 2};
  metric_desc_t_test m3{"CPI", 3};

  metric_name_map_insert(map_, m1.name, reinterpret_cast<metric_desc_t*>(&m1));
  metric_name_map_insert(map_, m2.name, reinterpret_cast<metric_desc_t*>(&m2));
  metric_name_map_insert(map_, m3.name, reinterpret_cast<metric_desc_t*>(&m3));

  int count = 0;
  EXPECT_EQ(metric_name_map_foreach(map_, foreach_count_fn, &count), 0);
  EXPECT_EQ(count, 3);
}
