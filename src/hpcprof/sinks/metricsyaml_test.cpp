// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*-

/// Unit tests for MetricsYAML::standard().
///
/// Strategy
/// --------
/// MetricsYAML::standard() reads its data entirely through a
/// ProfilePipeline::Sink.  Metric objects can only be constructed by the
/// pipeline machinery (they require a ud_t::struct_t handle that comes from
/// ProfilePipeline::structs.metric).  Therefore the cleanest approach that
/// avoids touching production APIs is:
///
///   1. Define a lightweight TestSource that emits a caller-supplied list of
///      metric descriptors (name, orderId, parentOrderId, …) into the pipeline
///      during the "attributes" wave.
///   2. Build a ProfilePipeline with that source and a MetricsYAML sink
///      pointing at an empty directory path (dry-run: notifyWavefront returns
///      immediately without touching the filesystem).
///   3. Run the pipeline so that all Metric objects are materialised and frozen
///      inside the pipeline's data structures.
///   4. Call MetricsYAML::standard() *directly* (it is public) with a
///      std::ostringstream while the pipeline object is still alive.
///   5. Parse the resulting YAML string with yaml-cpp and assert the hierarchy.
///
/// Note: Each test metric explicitly requests a "Sum" statistic before it is
/// frozen.  Without at least one statistic dumpMetricNode() silently skips the
/// metric (matching the production guard `if (m.statistics().empty()) return`).

#include "../dataclass.hpp"
#include "../finalizer.hpp"
#include "../metric.hpp"
#include "../pipeline.hpp"
#include "../source.hpp"

// dirty hack: have to undefine these macros which are defined inside finalizer.hpp
#undef _GLIBCXX_SYNCHRONIZATION_HAPPENS_BEFORE
#undef _GLIBCXX_SYNCHRONIZATION_HAPPENS_AFTER

#include "metricsyaml.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <optional>
#include <sstream>
#include <string>
#include <vector>

using namespace hpctoolkit;
using namespace hpctoolkit::sinks;

namespace {

// ---------------------------------------------------------------------------
// TestSource – a minimal ProfileSource that emits pre-defined metrics.
// ---------------------------------------------------------------------------

/// Descriptor for a single metric emitted by TestSource.
struct MetricDef {
  std::string name;
  std::string description = "";
  unsigned int orderId = 0;
  std::optional<unsigned int> parentOrderId = std::nullopt;
  metric_context_dependency_t depType = METRIC_CONTEXT_DEPENDENCY_NONE;
  Metric::Settings::visibility_t visibility =
      Metric::Settings::visibility_t::shownByDefault;
  // Sibling ordering hint: maps to Metric::Settings::siblingOrder.
  // When set, children are sorted by this value before being emitted.
  // It is a per-parent local index (0, 1, 2 …) and must NOT be confused
  // with orderId, which is the globally unique parent-lookup key.
  std::optional<unsigned int> siblingOrder = std::nullopt;
};

/// Descriptor for an ExtraStatistic to be emitted by TestSource.
/// The formula is left as the trivial constant 0.0 (sufficient for YAML output
/// testing where the rendered formula value does not matter).
struct ExtraStatDef {
  std::string name;
  std::string description = "";
  unsigned int orderId = 0;
  std::optional<unsigned int> parentOrderId = std::nullopt;
  metric_context_dependency_t depType = METRIC_CONTEXT_DEPENDENCY_NONE;
  Metric::Settings::visibility_t visibility =
      Metric::Settings::visibility_t::shownByDefault;
  std::optional<unsigned int> siblingOrder = std::nullopt;
};

class TestSource final : public ProfileSource {
public:
  TestSource() = default;

  void add(MetricDef def) { defs_.push_back(std::move(def)); }
  void addExtraStat(ExtraStatDef def) { estatDefs_.push_back(std::move(def)); }

  // --- ProfileSource interface ---

  DataClass provides() const noexcept override {
    using namespace literals::data;
    return attributes;
  }

  DataClass finalizeRequest(const DataClass& dc) const noexcept override { return dc; }

  void read(const DataClass& needed) override {
    if (!needed.hasAttributes())
      return;

    // The pipeline requires at least a name attribute to be emitted.
    ProfileAttributes pa;
    pa.name("test");
    sink.attributes(std::move(pa));

    for (const auto& def : defs_) {
      Metric::Settings s{def.name, def.description};
      s.orderId = def.orderId;
      s.parentMetricOrderId = def.parentOrderId;
      s.dependencyType = def.depType;
      s.visibility = def.visibility;
      s.siblingOrder = def.siblingOrder;
      // Give each metric both inclusive (execution) and exclusive (function)
      // scopes so that rawLeafVariants produces a non-empty variants block.
      s.scopes = {MetricScope::execution, MetricScope::function};

      Metric& m = sink.metric(s);

      // Explicitly request the Sum statistic so that m.statistics() is
      // non-empty after freeze().  Without this dumpMetricNode() skips the
      // metric entirely.
      Metric::Statistics stats;
      stats.sum = true;
      m.statsAccess().requestStatistics(stats);

      sink.metricFreeze(m);
    }

    // Emit ExtraStatistics registered via addExtraStat().
    for (const auto& def : estatDefs_) {
      ExtraStatistic::Settings es;
      es.name = def.name;
      es.description = def.description;
      es.orderId = def.orderId;
      es.parentMetricOrderId = def.parentOrderId;
      es.dependencyType = def.depType;
      es.visibility = def.visibility;
      es.siblingOrder = def.siblingOrder;
      es.scopes = {MetricScope::execution, MetricScope::function};
      // A trivial constant formula so the ExtraStatistic is valid.
      es.formula = Expression(0.0);
      sink.extraStatistic(std::move(es));
    }
  }

private:
  std::vector<MetricDef> defs_;
  std::vector<ExtraStatDef> estatDefs_;
};

// ---------------------------------------------------------------------------
// Helper: run a pipeline containing the given TestSource and return the YAML
// string produced by MetricsYAML::standard().
// ---------------------------------------------------------------------------
static std::string runAndGetYaml(TestSource& src) {
  // Create the MetricsYAML sink with an empty directory path.
  // MetricsYAML::notifyWavefront() returns immediately when dir.empty(), so
  // no filesystem access happens.  We then call standard() directly.
  MetricsYAML yamlSink{""};

  ProfilePipeline::Settings ps;
  ps << src;
  ps << yamlSink;

  // team_size=1: single-threaded, deterministic execution.
  ProfilePipeline pipe(std::move(ps), 1);
  pipe.run();

  // Call standard() while `pipe` is still alive so that yamlSink.src.pipe
  // remains a valid pointer.
  std::ostringstream oss;
  yamlSink.standard(oss);
  return oss.str();
}

// ---------------------------------------------------------------------------
// Convenience helpers for interrogating the parsed YAML tree.
// ---------------------------------------------------------------------------

/// Return the number of nodes in a YAML sequence, or 0 if it is not a
/// sequence (avoids test crashes on malformed output).
static std::size_t seqSize(const YAML::Node& n) {
  return n.IsSequence() ? n.size() : 0;
}

/// Search a YAML sequence for a map node whose "name" key equals `name`.
/// Returns a Null node if not found.
/// Return true iff `seq` contains a map node whose "name" key equals `name`.
/// Uses a bool return so that EXPECT_TRUE/EXPECT_FALSE work correctly with
/// yaml-cpp 0.8.0, where YAML::Node(NodeType::Null).IsDefined() == true and
/// therefore a Null node is truthy when used directly in an EXPECT_FALSE.
static bool findByName(const YAML::Node& seq, const std::string& name) {
  if (!seq.IsSequence())
    return false;
  for (const auto& item : seq) {
    if (item["name"] && item["name"].as<std::string>() == name)
      return true;
  }
  return false;
}

/// Like findByName but returns the matching YAML::Node itself (needed when the
/// caller wants to inspect the node further, e.g. to check its children).
/// Returns a Null node when not found.
static YAML::Node getByName(const YAML::Node& seq, const std::string& name) {
  if (!seq.IsSequence())
    return YAML::Node(YAML::NodeType::Null);
  for (const auto& item : seq) {
    if (item["name"] && item["name"].as<std::string>() == name)
      return item;
  }
  return YAML::Node(YAML::NodeType::Null);
}

/// Return true iff the YAML subtree rooted at `node` contains a descendant
/// at `name`.  Traverses the "children" key recursively.
static bool containsDescendant(const YAML::Node& node, const std::string& name) {
  if (!node["children"] || !node["children"].IsSequence())
    return false;
  for (const auto& child : node["children"]) {
    if (child["name"] && child["name"].as<std::string>() == name)
      return true;
    if (containsDescendant(child, name))
      return true;
  }
  return false;
}

// ===========================================================================
// Test suite
// ===========================================================================

// ---------------------------------------------------------------------------
// Basic structural invariants
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, OutputIsValidYAML) {
  TestSource src;
  src.add({"CYCLES", "CPU cycles", 1});
  const std::string yaml = runAndGetYaml(src);
  // yaml-cpp throws on parse error; a successful Load proves well-formedness.
  EXPECT_NO_THROW(YAML::Load(yaml));
}

TEST(MetricsYAMLTest, TopLevelKeysPresent) {
  TestSource src;
  const std::string yaml = runAndGetYaml(src);
  auto doc = YAML::Load(yaml);
  EXPECT_TRUE(doc["version"]);
  EXPECT_TRUE(doc["inputs"]);
  EXPECT_TRUE(doc["roots"]);
}

TEST(MetricsYAMLTest, VersionIsZero) {
  TestSource src;
  auto doc = YAML::Load(runAndGetYaml(src));
  EXPECT_EQ(doc["version"].as<int>(), 0);
}

// ---------------------------------------------------------------------------
// Empty metric set
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, EmptyMetricsProducesEmptyRoots) {
  TestSource src;
  auto doc = YAML::Load(runAndGetYaml(src));
  ASSERT_TRUE(doc["roots"].IsSequence());
  EXPECT_EQ(doc["roots"].size(), 0u);
}

// ---------------------------------------------------------------------------
// Single flat metric (no hierarchy)
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, SingleMetricAppearsAsRoot) {
  TestSource src;
  src.add({"CYCLES", "CPU cycles", 1});
  auto doc = YAML::Load(runAndGetYaml(src));
  ASSERT_TRUE(doc["roots"].IsSequence());
  ASSERT_EQ(doc["roots"].size(), 1u);
  EXPECT_EQ(doc["roots"][0]["name"].as<std::string>(), "CYCLES");
}

TEST(MetricsYAMLTest, SingleMetricHasNoChildren) {
  TestSource src;
  src.add({"CYCLES", "CPU cycles", 1});
  auto doc = YAML::Load(runAndGetYaml(src));
  EXPECT_FALSE(doc["roots"][0]["children"]);
}

TEST(MetricsYAMLTest, SingleMetricHasVariantsBlock) {
  TestSource src;
  src.add({"CYCLES", "CPU cycles", 1});
  auto doc = YAML::Load(runAndGetYaml(src));
  EXPECT_TRUE(doc["roots"][0]["variants"]);
}

// ---------------------------------------------------------------------------
// Multiple flat metrics (no hierarchy)
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, MultipleFlatMetricsAllAppearAsRoots) {
  TestSource src;
  src.add({"CYCLES", "CPU cycles", 1});
  src.add({"INSTRUCTIONS", "CPU instructions", 2});
  src.add({"CPUTIME", "Wall-clock time", 3});
  auto doc = YAML::Load(runAndGetYaml(src));
  ASSERT_EQ(seqSize(doc["roots"]), 3u);
}

// ---------------------------------------------------------------------------
// Parent-child hierarchy (one level)
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, ChildMetricIsRemovedFromRoots) {
  TestSource src;
  src.add({"CYCLES", "Parent", 1, std::nullopt});
  src.add({"CYCLES:USER", "Child", 2, 1u});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];
  ASSERT_EQ(seqSize(roots), 1u)
      << "Only the parent should appear as a root; child must be nested";
  EXPECT_EQ(roots[0]["name"].as<std::string>(), "CYCLES");
}

TEST(MetricsYAMLTest, ChildMetricAppearsUnderParentsChildren) {
  TestSource src;
  src.add({"CYCLES", "Parent", 1, std::nullopt});
  src.add({"CYCLES:USER", "Child", 2, 1u});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto parent = doc["roots"][0];
  ASSERT_TRUE(parent["children"].IsSequence());
  ASSERT_EQ(parent["children"].size(), 1u);
  EXPECT_EQ(parent["children"][0]["name"].as<std::string>(), "CYCLES:USER");
}

TEST(MetricsYAMLTest, ChildHasNoFurtherChildren) {
  TestSource src;
  src.add({"CYCLES", "Parent", 1, std::nullopt});
  src.add({"CYCLES:USER", "Child", 2, 1u});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto child = doc["roots"][0]["children"][0];
  EXPECT_FALSE(child["children"]);
}

// ---------------------------------------------------------------------------
// Multiple children under one parent
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, MultipleChildrenUnderOneParent) {
  TestSource src;
  src.add({"TOTAL", "Total", 1, std::nullopt});
  src.add({"USER", "User", 2, 1u});
  src.add({"KERNEL", "Kernel", 3, 1u});
  src.add({"IRQ", "IRQ", 4, 1u});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto children = doc["roots"][0]["children"];
  ASSERT_TRUE(children.IsSequence());
  EXPECT_EQ(children.size(), 3u);
}

TEST(MetricsYAMLTest, MultipleChildrenHaveCorrectNames) {
  TestSource src;
  src.add({"TOTAL", "Total", 1, std::nullopt});
  src.add({"USER", "User", 2, 1u});
  src.add({"KERNEL", "Kernel", 3, 1u});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto children = doc["roots"][0]["children"];
  EXPECT_TRUE(findByName(children, "USER"));
  EXPECT_TRUE(findByName(children, "KERNEL"));
}

// ---------------------------------------------------------------------------
// Two-level hierarchy (grandparent → parent → child)
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, TwoLevelHierarchySingleRoot) {
  TestSource src;
  src.add({"TOP", "Top", 1, std::nullopt});
  src.add({"MID", "Middle", 2, 1u});
  src.add({"LEAF", "Leaf", 3, 2u});
  auto doc = YAML::Load(runAndGetYaml(src));
  ASSERT_EQ(seqSize(doc["roots"]), 1u);
  EXPECT_EQ(doc["roots"][0]["name"].as<std::string>(), "TOP");
}

TEST(MetricsYAMLTest, TwoLevelHierarchyStructure) {
  TestSource src;
  src.add({"TOP", "Top", 1, std::nullopt});
  src.add({"MID", "Middle", 2, 1u});
  src.add({"LEAF", "Leaf", 3, 2u});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto top = doc["roots"][0];

  ASSERT_EQ(seqSize(top["children"]), 1u);
  auto mid = top["children"][0];
  EXPECT_EQ(mid["name"].as<std::string>(), "MID");

  ASSERT_EQ(seqSize(mid["children"]), 1u);
  EXPECT_EQ(mid["children"][0]["name"].as<std::string>(), "LEAF");
}

TEST(MetricsYAMLTest, TwoLevelHierarchyLeafHasNoChildren) {
  TestSource src;
  src.add({"TOP", "Top", 1, std::nullopt});
  src.add({"MID", "Middle", 2, 1u});
  src.add({"LEAF", "Leaf", 3, 2u});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto leaf = doc["roots"][0]["children"][0]["children"][0];
  EXPECT_FALSE(leaf["children"]);
}

// ---------------------------------------------------------------------------
// Orphan child (parent orderId does not exist in the visible set)
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, OrphanChildFallsBackToRoot) {
  TestSource src;
  // orderId=99 is not present in the metric set.
  src.add({"ORPHAN", "Orphan", 5, 99u});
  auto doc = YAML::Load(runAndGetYaml(src));
  ASSERT_EQ(seqSize(doc["roots"]), 1u);
  EXPECT_EQ(doc["roots"][0]["name"].as<std::string>(), "ORPHAN");
}

TEST(MetricsYAMLTest, MixOfOrphansAndProperChildren) {
  TestSource src;
  src.add({"REAL_PARENT", "Parent", 1, std::nullopt});
  src.add({"REAL_CHILD", "Real child", 2, 1u});
  src.add({"ORPHAN", "Orphan", 3, 99u}); // 99 not present
  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];
  // Both REAL_PARENT and ORPHAN should be roots.
  ASSERT_EQ(seqSize(roots), 2u);
  EXPECT_TRUE(findByName(roots, "REAL_PARENT"));
  EXPECT_TRUE(findByName(roots, "ORPHAN"));
  // REAL_CHILD must be nested under REAL_PARENT, not at root level.
  EXPECT_FALSE(findByName(roots, "REAL_CHILD"));
  EXPECT_TRUE(containsDescendant(getByName(roots, "REAL_PARENT"), "REAL_CHILD"));
}

// ---------------------------------------------------------------------------
// Invisible metrics (must never appear in the output)
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, InvisibleMetricIsNotEmitted) {
  TestSource src;
  src.add({"VISIBLE", "Shown", 1, std::nullopt, METRIC_CONTEXT_DEPENDENCY_NONE,
           Metric::Settings::visibility_t::shownByDefault});
  src.add({"INVISIBLE", "Completely hidden", 2, std::nullopt,
           METRIC_CONTEXT_DEPENDENCY_NONE, Metric::Settings::visibility_t::invisible});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];
  ASSERT_EQ(seqSize(roots), 1u);
  EXPECT_EQ(roots[0]["name"].as<std::string>(), "VISIBLE");
}

TEST(MetricsYAMLTest, InvisibleMetricAppearsInInputs) {
  // Invisible metrics must be emitted into the "inputs" section so that their
  // YAML anchors are defined and available for alias references from visible
  // parent metrics' variants blocks.
  TestSource src;
  src.add({"VISIBLE", "Shown", 1, std::nullopt, METRIC_CONTEXT_DEPENDENCY_NONE,
           Metric::Settings::visibility_t::shownByDefault});
  src.add({"INVISIBLE", "Hidden", 2, std::nullopt, METRIC_CONTEXT_DEPENDENCY_NONE,
           Metric::Settings::visibility_t::invisible});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto inputs = doc["inputs"];
  ASSERT_TRUE(inputs.IsSequence()) << "inputs section must be a sequence";
  bool found = false;
  for (const auto& inp : inputs) {
    if (inp["metric"] && inp["metric"].as<std::string>() == "INVISIBLE")
      found = true;
  }
  EXPECT_TRUE(found) << "INVISIBLE metric must appear in the inputs section";
}

TEST(MetricsYAMLTest, InvisibleMetricStillAbsentFromRoots) {
  // Even though invisible metrics now appear in inputs, they must still be
  // absent from the roots/hierarchy section of the YAML output.
  TestSource src;
  src.add({"VISIBLE", "Shown", 1, std::nullopt, METRIC_CONTEXT_DEPENDENCY_NONE,
           Metric::Settings::visibility_t::shownByDefault});
  src.add({"INVISIBLE", "Hidden", 2, std::nullopt, METRIC_CONTEXT_DEPENDENCY_NONE,
           Metric::Settings::visibility_t::invisible});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];
  ASSERT_EQ(seqSize(roots), 1u);
  EXPECT_EQ(roots[0]["name"].as<std::string>(), "VISIBLE");
  EXPECT_FALSE(findByName(roots, "INVISIBLE"))
      << "INVISIBLE metric must not appear in the roots section";
}

TEST(MetricsYAMLTest, InvisibleParentChildTreatedAsOrphan) {
  // When a child's declared parent is invisible, that parent won't appear in
  // the metricByOrderId lookup table, so the child falls back to being a root.
  TestSource src;
  src.add({"INVIS_PARENT", "Invisible parent", 1, std::nullopt,
           METRIC_CONTEXT_DEPENDENCY_NONE, Metric::Settings::visibility_t::invisible});
  src.add({"CHILD", "Child of invisible", 2, 1u, METRIC_CONTEXT_DEPENDENCY_NONE,
           Metric::Settings::visibility_t::shownByDefault});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];
  // CHILD should appear at root level because its parent is invisible.
  ASSERT_EQ(seqSize(roots), 1u);
  EXPECT_EQ(roots[0]["name"].as<std::string>(), "CHILD");
}

// ---------------------------------------------------------------------------
// Hidden-by-default metrics (appear in output but with a visibility flag)
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, HiddenMetricAppearsInRoots) {
  TestSource src;
  src.add({"HIDDEN", "Hidden metric", 1, std::nullopt, METRIC_CONTEXT_DEPENDENCY_NONE,
           Metric::Settings::visibility_t::hiddenByDefault});
  auto doc = YAML::Load(runAndGetYaml(src));
  ASSERT_EQ(seqSize(doc["roots"]), 1u);
  EXPECT_EQ(doc["roots"][0]["name"].as<std::string>(), "HIDDEN");
}

TEST(MetricsYAMLTest, HiddenMetricHasVisibleByDefaultFalse) {
  TestSource src;
  src.add({"HIDDEN", "Hidden metric", 1, std::nullopt, METRIC_CONTEXT_DEPENDENCY_NONE,
           Metric::Settings::visibility_t::hiddenByDefault});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto node = doc["roots"][0];
  ASSERT_TRUE(node["visible by default"]);
  EXPECT_FALSE(node["visible by default"].as<bool>());
}

TEST(MetricsYAMLTest, ShownMetricHasNoVisibleByDefaultKey) {
  TestSource src;
  src.add({"SHOWN", "Visible metric", 1, std::nullopt, METRIC_CONTEXT_DEPENDENCY_NONE,
           Metric::Settings::visibility_t::shownByDefault});
  auto doc = YAML::Load(runAndGetYaml(src));
  // The key should be absent (default is shown).
  EXPECT_FALSE(doc["roots"][0]["visible by default"]);
}

// ---------------------------------------------------------------------------
// Mixed roots: independent trees alongside standalone metrics
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, TwoIndependentTrees) {
  TestSource src;
  // Tree 1
  src.add({"CPU", "CPU", 1, std::nullopt});
  src.add({"CPU:USER", "CPU user", 2, 1u});
  // Tree 2
  src.add({"GPU", "GPU", 3, std::nullopt});
  src.add({"GPU:MEM", "GPU mem", 4, 3u});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];
  ASSERT_EQ(seqSize(roots), 2u);

  auto cpu = getByName(roots, "CPU");
  ASSERT_TRUE(cpu.IsDefined() && !cpu.IsNull());
  EXPECT_TRUE(containsDescendant(cpu, "CPU:USER"));

  auto gpu = getByName(roots, "GPU");
  ASSERT_TRUE(gpu.IsDefined() && !gpu.IsNull());
  EXPECT_TRUE(containsDescendant(gpu, "GPU:MEM"));
}

TEST(MetricsYAMLTest, TreeAndStandaloneMetricCoexist) {
  TestSource src;
  src.add({"PARENT", "Parent", 1, std::nullopt});
  src.add({"CHILD", "Child", 2, 1u});
  src.add({"ALONE", "Standalone", 3, std::nullopt});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];
  ASSERT_EQ(seqSize(roots), 2u);
  EXPECT_TRUE(findByName(roots, "PARENT"));
  EXPECT_TRUE(findByName(roots, "ALONE"));
  EXPECT_FALSE(findByName(roots, "CHILD")); // must be nested
}

// ---------------------------------------------------------------------------
// Roots are sorted in ascending orderId order
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, RootsAreSortedByOrderId) {
  TestSource src;
  // Register in reverse order to verify the sort.
  src.add({"THIRD", "3rd", 30, std::nullopt});
  src.add({"FIRST", "1st", 10, std::nullopt});
  src.add({"SECOND", "2nd", 20, std::nullopt});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];
  ASSERT_EQ(seqSize(roots), 3u);
  EXPECT_EQ(roots[0]["name"].as<std::string>(), "FIRST");
  EXPECT_EQ(roots[1]["name"].as<std::string>(), "SECOND");
  EXPECT_EQ(roots[2]["name"].as<std::string>(), "THIRD");
}

// ---------------------------------------------------------------------------
// inputs section mirrors visible metrics
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, InputsSectionNonEmpty) {
  TestSource src;
  src.add({"CYCLES", "CPU cycles", 1});
  auto doc = YAML::Load(runAndGetYaml(src));
  ASSERT_TRUE(doc["inputs"].IsSequence());
  EXPECT_GT(doc["inputs"].size(), 0u);
}

TEST(MetricsYAMLTest, InputsSectionContainsMetricName) {
  TestSource src;
  src.add({"CYCLES", "CPU cycles", 1});
  auto doc = YAML::Load(runAndGetYaml(src));
  auto inputs = doc["inputs"];
  bool found = false;
  for (const auto& inp : inputs) {
    if (inp["metric"] && inp["metric"].as<std::string>() == "CYCLES") {
      found = true;
      break;
    }
  }
  EXPECT_TRUE(found) << "Expected to find CYCLES in the inputs section";
}

// ---------------------------------------------------------------------------
// descriptions are preserved
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, MetricDescriptionIsPreserved) {
  TestSource src;
  src.add({"CYCLES", "Number of CPU clock cycles elapsed", 1});
  auto doc = YAML::Load(runAndGetYaml(src));
  ASSERT_EQ(seqSize(doc["roots"]), 1u);
  EXPECT_EQ(doc["roots"][0]["description"].as<std::string>(),
            "Number of CPU clock cycles elapsed");
}

// ---------------------------------------------------------------------------
// Self-referential parent (orderId == parentOrderId) must not crash and the
// metric should appear as a root (the self-reference is not in the lookup
// table when the map is built in order, but even if it were, we just want no
// infinite recursion).
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, SelfReferentialMetricDoesNotCrash) {
  TestSource src;
  // orderId 7 refers to itself as parent.
  src.add({"SELF", "Self-referential", 7, 7u});
  EXPECT_NO_THROW({
    auto doc = YAML::Load(runAndGetYaml(src));
    // The metric must appear somewhere in the output (root or child).
    auto roots = doc["roots"];
    (void)roots; // just make sure we got this far
  });
}

// ---------------------------------------------------------------------------
// Regression: orderId=0 parent with a child whose parentMetricOrderId=0
//
// This replicates the real hpcrun file case:
//   (id: 0) (nm: perf::CACHE-REFERENCES)            (parent: 65534)
//   (id: 1) (nm: perf::PERF_COUNT_HW_CACHE_L1D:ACCESS) (parent: 0)
//
// In hpcrun4.cpp the fallback orderId was computed as the 1-based loop counter
// `id` (i.e. 1 for the first metric, 2 for the second …), whereas the on-disk
// parent.id field is 0-based.  This caused the child's parentMetricOrderId (0)
// to never match the parent's orderId (1), so both metrics fell back to root
// level and the YAML output was flat instead of hierarchical.
//
// After the fix the fallback uses `id - 1` so that:
//   parent orderId          = 0   (first metric, 1-based id=1, fallback = 1-1 = 0)
//   child parentMetricOrderId = 0   (raw file parent.id = 0)
// and the lookup succeeds.
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, OrderIdZeroParentChildIsHierarchical) {
  TestSource src;
  // orderId=0: first metric, no parent (models perf::CACHE-REFERENCES).
  src.add({"perf::CACHE-REFERENCES", "PERF_COUNT_HW_CACHE_REFERENCES", 0u, std::nullopt,
           METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT});
  // orderId=1, parentOrderId=0: child of the metric above
  // (models perf::PERF_COUNT_HW_CACHE_L1D:ACCESS).
  src.add({"perf::PERF_COUNT_HW_CACHE_L1D:ACCESS", "hit access", 1u, 0u});

  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];

  // Only the parent should appear at root level.
  ASSERT_EQ(seqSize(roots), 1u)
      << "Only perf::CACHE-REFERENCES should be a root; the child must be nested";
  EXPECT_EQ(roots[0]["name"].as<std::string>(), "perf::CACHE-REFERENCES");

  // The child must be nested under the parent's "children" key.
  ASSERT_TRUE(roots[0]["children"].IsSequence())
      << "Parent must have a children sequence";
  ASSERT_EQ(roots[0]["children"].size(), 1u);
  EXPECT_EQ(roots[0]["children"][0]["name"].as<std::string>(),
            "perf::PERF_COUNT_HW_CACHE_L1D:ACCESS");
}

TEST(MetricsYAMLTest, OrderIdZeroParentChildNotBothAtRoot) {
  TestSource src;
  src.add({"perf::CACHE-REFERENCES", "PERF_COUNT_HW_CACHE_REFERENCES", 0u, std::nullopt,
           METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT});
  src.add({"perf::PERF_COUNT_HW_CACHE_L1D:ACCESS", "hit access", 1u, 0u});

  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];

  // Verify the child does NOT appear as a second root entry.
  for (std::size_t i = 0; i < seqSize(roots); ++i) {
    EXPECT_NE(roots[i]["name"].as<std::string>(),
              "perf::PERF_COUNT_HW_CACHE_L1D:ACCESS")
        << "Child metric must not appear at root level";
  }
}

// ---------------------------------------------------------------------------
// ExtraStatistic-as-parent: a metric whose formula makes it an ExtraStatistic
// can still be a parent of plain Metric children.
//
// This replicates the real hpcrun case where the "memory" synthetic event
// carries a formula (e.g. "3+2") and is therefore stored as an ExtraStatistic,
// while its children (e.g. perf::PERF_COUNT_HW_CACHE_L1I) are plain Metrics.
//
// Before the fix, metricByOrderId only contained plain Metric objects.  When a
// child tried to look up the ExtraStatistic parent's orderId it failed and both
// fell back to root level, producing a flat YAML with no "children:" key under
// "memory".
// ---------------------------------------------------------------------------

/// An ExtraStatistic with orderId=10 is the root; two Metric children reference
/// it via parentOrderId=10.  The ExtraStatistic must appear as the sole root
/// and its children must be nested under it.
TEST(MetricsYAMLTest, ExtraStatAsParentEmitsChildren) {
  TestSource src;
  // "memory" is an ExtraStatistic (formula-carrying), orderId=10, no parent.
  src.addExtraStat(
      {"memory", "memory", 10u, std::nullopt, METRIC_CONTEXT_DEPENDENCY_NONE});
  // Two Metric children whose parent is the ExtraStatistic above.
  src.add({"perf::PERF_COUNT_HW_CACHE_L1I", "L1 instruction cache", 7u, 10u,
           METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT});
  src.add({"perf::PERF_COUNT_HW_CACHE_L1I:READ", "read access", 8u, 7u});
  src.add({"perf::PERF_COUNT_HW_CACHE_L1I:MISS", "miss access", 9u, 7u});

  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];

  // Only "memory" must appear at root level (orderId sort puts it last, but
  // it is the only root once children are correctly nested).
  ASSERT_EQ(seqSize(roots), 1u)
      << "Only 'memory' should be a root; its Metric children must be nested";
  EXPECT_EQ(roots[0]["name"].as<std::string>(), "memory");

  // The intermediate child must be directly under "memory".
  ASSERT_TRUE(roots[0]["children"].IsSequence())
      << "'memory' ExtraStatistic must have a children sequence";
  ASSERT_EQ(seqSize(roots[0]["children"]), 1u);
  auto l1i = roots[0]["children"][0];
  EXPECT_EQ(l1i["name"].as<std::string>(), "perf::PERF_COUNT_HW_CACHE_L1I");

  // The leaf children must be nested one level deeper.
  ASSERT_TRUE(l1i["children"].IsSequence())
      << "perf::PERF_COUNT_HW_CACHE_L1I must have a children sequence";
  EXPECT_EQ(seqSize(l1i["children"]), 2u);
  EXPECT_TRUE(findByName(l1i["children"], "perf::PERF_COUNT_HW_CACHE_L1I:READ"));
  EXPECT_TRUE(findByName(l1i["children"], "perf::PERF_COUNT_HW_CACHE_L1I:MISS"));
}

/// The Metric children of an ExtraStatistic parent must NOT appear at root
/// level.
TEST(MetricsYAMLTest, ExtraStatAsParentChildNotAtRoot) {
  TestSource src;
  src.addExtraStat({"memory", "memory", 10u, std::nullopt});
  src.add({"perf::PERF_COUNT_HW_CACHE_L1I", "L1 instruction cache", 7u, 10u});

  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];

  for (std::size_t i = 0; i < seqSize(roots); ++i) {
    EXPECT_NE(roots[i]["name"].as<std::string>(), "perf::PERF_COUNT_HW_CACHE_L1I")
        << "Child metric must not appear at root level when its parent is an "
           "ExtraStatistic";
  }
}

/// An ExtraStatistic with no children must still be emitted as a flat entry
/// (no "children:" key) — i.e. the new dumpExtraStatNode behaves like the old
/// rawLeaf when there are no children.
TEST(MetricsYAMLTest, ExtraStatWithNoChildrenIsFlat) {
  TestSource src;
  src.addExtraStat({"memory", "memory", 10u, std::nullopt});

  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];

  ASSERT_EQ(seqSize(roots), 1u);
  EXPECT_EQ(roots[0]["name"].as<std::string>(), "memory");
  EXPECT_FALSE(roots[0]["children"].IsDefined())
      << "ExtraStatistic with no children must not emit a 'children:' key";
}

/// An ExtraStatistic child of another ExtraStatistic must also be correctly
/// nested (ExtraStatistic → ExtraStatistic parent-child).
TEST(MetricsYAMLTest, ExtraStatChildOfExtraStatIsNested) {
  TestSource src;
  // "root-stat" is the parent ExtraStatistic.
  src.addExtraStat({"root-stat", "root", 1u, std::nullopt});
  // "child-stat" is an ExtraStatistic child.
  src.addExtraStat({"child-stat", "child", 2u, 1u});

  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];

  ASSERT_EQ(seqSize(roots), 1u) << "Only 'root-stat' should appear at root level";
  EXPECT_EQ(roots[0]["name"].as<std::string>(), "root-stat");

  ASSERT_TRUE(roots[0]["children"].IsSequence());
  ASSERT_EQ(seqSize(roots[0]["children"]), 1u);
  EXPECT_EQ(roots[0]["children"][0]["name"].as<std::string>(), "child-stat");
}

// ---------------------------------------------------------------------------
// Regression: sibling orderId collision when orderId is used as unique key
//
// hpcrun_metric_set_parent_ordered() stores a *per-parent sibling index*
// (0, 1, 2 … among children of the same parent) in the on-disk orderId field.
// Before the fix, hpcrun4.cpp set settings.orderId = on-disk-orderId when > 0,
// causing multiple metrics from different subtrees that share the same sibling
// position (e.g. every "second child" has sibling index 1) to collide in
// metricByOrderId.  When a child then looked up its parent via
// parentMetricOrderId (= parent's 0-based file position), it would find the
// wrong metric or nothing at all, and fall back to root level.
//
// The perf_memory layout that triggered this (file-pos = orderId after fix):
//
//   file-pos  name                    sibling-idx  parent-file-pos
//   0         CACHE-REFERENCES        0            9  (memory)
//   1         L1D:ACCESS              0            0  (CACHE-REFERENCES)
//   2         L1-DCACHE-LOADS         1            0  (CACHE-REFERENCES)
//   3         CACHE-MISSES            1            9  (memory)   ← collides at 1
//   4         L1D:MISS                0            3  (CACHE-MISSES)
//   5         L1-DCACHE-LOAD-MISSES   1            3  (CACHE-MISSES) ← collides at 1
//   6         L1I                     2            9  (memory)
//   7         L1I:READ                0            6  (L1I)
//   8         L1I:MISS                1            6  (L1I)      ← collides at 1
//   9         memory                  0            (none)
//
// After the fix: orderId = file-pos (always unique); sibling-idx → siblingOrder.
// ---------------------------------------------------------------------------

// Helper that registers the full perf_memory tree into src.
static void addPerfMemoryTree(TestSource& src) {
  // orderId = file-pos (0-based), parentOrderId = parent's file-pos,
  // siblingOrder = per-parent sibling index as set by hpcrun_metric_set_parent_ordered.
  src.add({"perf::CACHE-REFERENCES",
           "PERF_COUNT_HW_CACHE_REFERENCES",
           0u,
           9u,
           METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT,
           Metric::Settings::visibility_t::shownByDefault,
           {0u}});
  src.add({"perf::PERF_COUNT_HW_CACHE_L1D:ACCESS",
           "hit access",
           1u,
           0u,
           METRIC_CONTEXT_DEPENDENCY_NONE,
           Metric::Settings::visibility_t::shownByDefault,
           {0u}});
  src.add({"perf::L1-DCACHE-LOADS",
           "L1 data cache",
           2u,
           0u,
           METRIC_CONTEXT_DEPENDENCY_NONE,
           Metric::Settings::visibility_t::shownByDefault,
           {1u}});
  src.add({"perf::CACHE-MISSES",
           "PERF_COUNT_HW_CACHE_MISSES",
           3u,
           9u,
           METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT,
           Metric::Settings::visibility_t::shownByDefault,
           {1u}});
  src.add({"perf::PERF_COUNT_HW_CACHE_L1D:MISS",
           "miss access",
           4u,
           3u,
           METRIC_CONTEXT_DEPENDENCY_NONE,
           Metric::Settings::visibility_t::shownByDefault,
           {0u}});
  src.add({"perf::L1-DCACHE-LOAD-MISSES",
           "miss access",
           5u,
           3u,
           METRIC_CONTEXT_DEPENDENCY_NONE,
           Metric::Settings::visibility_t::shownByDefault,
           {1u}});
  src.add({"perf::PERF_COUNT_HW_CACHE_L1I",
           "L1 instruction cache",
           6u,
           9u,
           METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT,
           Metric::Settings::visibility_t::shownByDefault,
           {2u}});
  src.add({"perf::PERF_COUNT_HW_CACHE_L1I:READ",
           "read access",
           7u,
           6u,
           METRIC_CONTEXT_DEPENDENCY_NONE,
           Metric::Settings::visibility_t::shownByDefault,
           {0u}});
  src.add({"perf::PERF_COUNT_HW_CACHE_L1I:MISS",
           "miss access",
           8u,
           6u,
           METRIC_CONTEXT_DEPENDENCY_NONE,
           Metric::Settings::visibility_t::shownByDefault,
           {1u}});
  src.add({"memory",
           "memory",
           9u,
           std::nullopt,
           METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT,
           Metric::Settings::visibility_t::shownByDefault,
           {0u}});
}

// Only "memory" must appear at root level; every other metric must be
// nested somewhere in the hierarchy.
TEST(MetricsYAMLTest, PerfMemorySiblingCollision_OnlyMemoryAtRoot) {
  TestSource src;
  addPerfMemoryTree(src);
  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];
  ASSERT_EQ(seqSize(roots), 1u)
      << "Only 'memory' should be a root; all other metrics must be nested";
  EXPECT_EQ(roots[0]["name"].as<std::string>(), "memory");
}

// memory must have exactly the three direct children declared in hpcrun
// (CACHE-REFERENCES, CACHE-MISSES, L1I), in sibling order.
TEST(MetricsYAMLTest, PerfMemorySiblingCollision_MemoryHasThreeChildren) {
  TestSource src;
  addPerfMemoryTree(src);
  auto doc = YAML::Load(runAndGetYaml(src));
  auto children = doc["roots"][0]["children"];
  ASSERT_TRUE(children.IsSequence());
  ASSERT_EQ(seqSize(children), 3u);
  EXPECT_EQ(children[0]["name"].as<std::string>(), "perf::CACHE-REFERENCES");
  EXPECT_EQ(children[1]["name"].as<std::string>(), "perf::CACHE-MISSES");
  EXPECT_EQ(children[2]["name"].as<std::string>(), "perf::PERF_COUNT_HW_CACHE_L1I");
}

// CACHE-MISSES must have its two children; before the fix both fell back to root.
TEST(MetricsYAMLTest, PerfMemorySiblingCollision_CacheMissesHasTwoChildren) {
  TestSource src;
  addPerfMemoryTree(src);
  auto doc = YAML::Load(runAndGetYaml(src));
  auto memory = doc["roots"][0];
  auto misses = getByName(memory["children"], "perf::CACHE-MISSES");
  ASSERT_TRUE(misses.IsDefined()) << "perf::CACHE-MISSES must be a child of memory";
  ASSERT_TRUE(misses["children"].IsSequence())
      << "perf::CACHE-MISSES must have a children sequence";
  ASSERT_EQ(seqSize(misses["children"]), 2u);
  EXPECT_TRUE(findByName(misses["children"], "perf::PERF_COUNT_HW_CACHE_L1D:MISS"));
  EXPECT_TRUE(findByName(misses["children"], "perf::L1-DCACHE-LOAD-MISSES"));
}

// L1I must have its two children; before the fix both fell back to root.
TEST(MetricsYAMLTest, PerfMemorySiblingCollision_L1IHasTwoChildren) {
  TestSource src;
  addPerfMemoryTree(src);
  auto doc = YAML::Load(runAndGetYaml(src));
  auto memory = doc["roots"][0];
  auto l1i = getByName(memory["children"], "perf::PERF_COUNT_HW_CACHE_L1I");
  ASSERT_TRUE(l1i.IsDefined())
      << "perf::PERF_COUNT_HW_CACHE_L1I must be a child of memory";
  ASSERT_TRUE(l1i["children"].IsSequence())
      << "perf::PERF_COUNT_HW_CACHE_L1I must have a children sequence";
  ASSERT_EQ(seqSize(l1i["children"]), 2u);
  EXPECT_TRUE(findByName(l1i["children"], "perf::PERF_COUNT_HW_CACHE_L1I:READ"));
  EXPECT_TRUE(findByName(l1i["children"], "perf::PERF_COUNT_HW_CACHE_L1I:MISS"));
}

// None of the non-root metrics may appear at root level.
TEST(MetricsYAMLTest, PerfMemorySiblingCollision_NoSpuriousRoots) {
  TestSource src;
  addPerfMemoryTree(src);
  auto doc = YAML::Load(runAndGetYaml(src));
  auto roots = doc["roots"];
  const std::vector<std::string> nonRoots = {
      "perf::CACHE-REFERENCES",
      "perf::PERF_COUNT_HW_CACHE_L1D:ACCESS",
      "perf::L1-DCACHE-LOADS",
      "perf::CACHE-MISSES",
      "perf::PERF_COUNT_HW_CACHE_L1D:MISS",
      "perf::L1-DCACHE-LOAD-MISSES",
      "perf::PERF_COUNT_HW_CACHE_L1I",
      "perf::PERF_COUNT_HW_CACHE_L1I:READ",
      "perf::PERF_COUNT_HW_CACHE_L1I:MISS",
  };
  for (const auto& name : nonRoots)
    EXPECT_FALSE(findByName(roots, name)) << name << " must not appear at root level";
}

// ---------------------------------------------------------------------------
// Sibling ordering: children must be emitted in siblingOrder, not file order.
//
// Register two children whose file positions (orderId) would place B before A,
// but whose siblingOrder values place A before B.  After sorting by siblingOrder
// the YAML output must show A first.
// ---------------------------------------------------------------------------

TEST(MetricsYAMLTest, SiblingOrderOverridesFilePositionOrder) {
  TestSource src;
  // parent at file-pos 0, no sibling order of its own
  src.add({"parent", "parent", 0u, std::nullopt});
  // child_B at file-pos 1 but siblingOrder=1 → should appear SECOND
  MetricDef childB{"child_B", "second child", 1u, 0u};
  childB.siblingOrder = 1u;
  src.add(childB);
  // child_A at file-pos 2 but siblingOrder=0 → should appear FIRST
  MetricDef childA{"child_A", "first child", 2u, 0u};
  childA.siblingOrder = 0u;
  src.add(childA);

  auto doc = YAML::Load(runAndGetYaml(src));
  auto children = doc["roots"][0]["children"];
  ASSERT_TRUE(children.IsSequence());
  ASSERT_EQ(seqSize(children), 2u);
  EXPECT_EQ(children[0]["name"].as<std::string>(), "child_A")
      << "child_A (siblingOrder=0) must appear before child_B (siblingOrder=1)";
  EXPECT_EQ(children[1]["name"].as<std::string>(), "child_B");
}

} // anonymous namespace
