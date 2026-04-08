// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*-

#include "../util/vgannotations.hpp"

#include "metricsyaml.hpp"

#include "metadb.hpp"

#include <yaml-cpp/yaml.h>

#include <fstream>

using namespace hpctoolkit;
using namespace sinks;
namespace fs = stdshim::filesystem;

namespace hpctoolkit::staticdata {
extern const char metrics_yaml[];
}

MetricsYAML::MetricsYAML(stdshim::filesystem::path p) : dir(std::move(p)) {};

void MetricsYAML::notifyWavefront(DataClass dc) {
  assert(dc.hasAttributes());
  if (dir.empty())
    return; // Dry-run mode
  auto outdir = dir / "metrics";

  // Create the directory and write out all the files
  stdshim::filesystem::create_directories(outdir);
  try {
    std::ofstream out(outdir / "METRICS.yaml.ex", std::ios::out | std::ios::ate);
    if (out.tellp() > 0) {
      util::log::warning w;
      w << "Error while writing out METRICS.yaml.ex: file exists";
    } else {
      out << staticdata::metrics_yaml;
    }
  } catch (std::exception& ex) {
    util::log::warning w;
    w << "Error while writing out METRICS.yaml.ex: " << ex.what();
  }
  {
    std::ofstream out(outdir / "default.yaml");
    standard(out);
  }
}

static std::string sanitize(const std::string& s) {
  std::ostringstream ss;
  ss << std::hex;
  for (const char c : s) {
    if (('a' <= c && c <= 'z') || ('A' <= c && c <= 'Z') || ('0' <= c && c <= '9') ||
        c == '-' || c == '_') {
      ss << c;
    } else {
      ss << 'x' << (int)c << '_';
    }
  }
  return ss.str();
}

static std::string anchorName(const Metric& m, const StatisticPartial& p,
                              MetricScope s) {
  std::ostringstream ss;
  ss << m.name() << '-' << p.combinator() << '-' << p.accumulate() << '-' << s;
  return sanitize(ss.str());
}

static std::string anchorName(const Metric& m, MetricScope s) {
  std::ostringstream ss;
  ss << m.name() << '-' << Statistic::combination_t::sum << '-'
     << Expression(Expression::variable) << '-' << s;
  return sanitize(ss.str());
}

// These need to be in the YAML namespace for ADL to work properly
namespace YAML {
static YAML::Emitter& operator<<(YAML::Emitter& e, const Statistic::combination_t c) {
  switch (c) {
  case Statistic::combination_t::sum:
    return e << "sum";
  case Statistic::combination_t::min:
    return e << "min";
  case Statistic::combination_t::max:
    return e << "max";
  }
  std::abort();
}
static YAML::Emitter& operator<<(YAML::Emitter& e, const MetricScope ms) {
  switch (ms) {
  case MetricScope::point:
    return e << "point";
  case MetricScope::function:
    return e << "function";
  case MetricScope::lex_aware:
    return e << "lex_aware";
  case MetricScope::execution:
    return e << "execution";
  }
  std::abort();
}
static YAML::Emitter& operator<<(YAML::Emitter& e,
                                 const metric_context_dependency_t dt) {
  switch (dt) {
  case METRIC_CONTEXT_DEPENDENCY_NONE:
    return e << "none";
  case METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT:
    return e << "absolute";
  case METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT:
    return e << "relative";
  case METRIC_CONTEXT_DEPENDENCY_VIEW:
    return e << "view";
  case METRIC_CONTEXT_DEPENDENCY_PEERS:
    return e << "peer";
  }
  std::abort();
}
} // namespace YAML

static util::optional_ref<const Metric>
claim(std::unordered_map<std::string_view, const Metric&>::node_type&& node) {
  if (!node)
    return {};
  return node.mapped();
}
static void
claim(std::vector<std::reference_wrapper<const Metric>>& into,
      std::unordered_map<std::string_view, const Metric&>::node_type&& node) {
  if (!node)
    return;
  into.push_back(node.mapped());
}

static bool starts_with(std::string_view a, std::string_view b) {
  return a.substr(0, b.size()) == b;
}

static bool rawFormula(YAML::Emitter& out, const Metric& m, const Statistic& s,
                       MetricScope ms, const std::string& key) {
  using namespace YAML;
  if (!m.scopes().has(ms))
    return false;
  out << Key << key << Value << Flow;
  s.finalizeFormula().citerate_all(
      [&](double v) { out << v; },
      [&](Expression::uservalue_t v) {
        out << Alias(anchorName(m, m.partials()[v], ms));
      },
      [&](const Expression& e) {
        out << BeginMap << Key;
        switch (e.kind()) {
        case Expression::Kind::constant:
        case Expression::Kind::subexpression:
        case Expression::Kind::variable:
          std::abort();
        case Expression::Kind::op_sum:
          out << "+";
          break;
        case Expression::Kind::op_sub:
          if (e.op_args().size() == 1)
            out << "+";
          else
            out << "-";
          break;
        case Expression::Kind::op_neg:
          out << "-";
          break;
        case Expression::Kind::op_prod:
          out << "*";
          break;
        case Expression::Kind::op_div:
          out << "/";
          break;
        case Expression::Kind::op_pow:
          out << "^";
          break;
        case Expression::Kind::op_sqrt:
          out << "sqrt";
          break;
        case Expression::Kind::op_log:
          out << "log";
          break;
        case Expression::Kind::op_ln:
          out << "ln";
          break;
        case Expression::Kind::op_min:
          out << "min";
          break;
        case Expression::Kind::op_max:
          out << "max";
          break;
        case Expression::Kind::op_floor:
          out << "floor";
          break;
        case Expression::Kind::op_ceil:
          out << "ceil";
          break;
        }
        out << Value << BeginSeq;
      },
      [&](const Expression& e) { out << EndSeq << EndMap; });
  return true;
}

static bool rawFormula(YAML::Emitter& out, const ExtraStatistic& es, MetricScope ms,
                       const std::string& key) {
  using namespace YAML;
  if (!es.scopes().has(ms))
    return false;
  out << Key << key << Value << Flow;
  es.formula().citerate_all([&](double v) { out << v; },
                            [&](Expression::uservalue_t v) {
                              assert(v != 0);
                              out << Alias(anchorName(*(const Metric*)v, ms));
                            },
                            [&](const Expression& e) {
                              out << BeginMap << Key;
                              switch (e.kind()) {
                              case Expression::Kind::constant:
                              case Expression::Kind::subexpression:
                              case Expression::Kind::variable:
                                std::abort();
                              case Expression::Kind::op_sum:
                                out << "+";
                                break;
                              case Expression::Kind::op_sub:
                                if (e.op_args().size() == 1)
                                  out << "+";
                                else
                                  out << "-";
                                break;
                              case Expression::Kind::op_neg:
                                out << "-";
                                break;
                              case Expression::Kind::op_prod:
                                out << "*";
                                break;
                              case Expression::Kind::op_div:
                                out << "/";
                                break;
                              case Expression::Kind::op_pow:
                                out << "^";
                                break;
                              case Expression::Kind::op_sqrt:
                                out << "sqrt";
                                break;
                              case Expression::Kind::op_log:
                                out << "log";
                                break;
                              case Expression::Kind::op_ln:
                                out << "ln";
                                break;
                              case Expression::Kind::op_min:
                                out << "min";
                                break;
                              case Expression::Kind::op_max:
                                out << "max";
                                break;
                              case Expression::Kind::op_floor:
                                out << "floor";
                                break;
                              case Expression::Kind::op_ceil:
                                out << "ceil";
                                break;
                              }
                              out << Value << BeginSeq;
                            },
                            [&](const Expression& e) { out << EndSeq << EndMap; });
  return true;
}

static void rawLeafVariants(YAML::Emitter& out, const Metric& m) {
  using namespace YAML;
  out << Key << "variants" << Value << BeginMap;
  assert(!m.statistics().empty());
  for (const auto& s : m.statistics()) {
    out << Key << s.suffix() << Value << BeginMap << Key << "render" << Value << Flow
        << BeginSeq << "number";
    if (s.showPercent())
      out << "percent";
    out << EndSeq << Key << "formula" << Value << BeginMap;
    if (m.scopes().has(MetricScope::execution)) {
      out << Key << "inclusive" << Value << BeginMap;
      rawFormula(out, m, s, MetricScope::execution, "standard");
      out << EndMap;
    }
    if (m.scopes().has(MetricScope::lex_aware) ||
        m.scopes().has(MetricScope::function) || m.scopes().has(MetricScope::point)) {
      out << Key << "exclusive" << Value << BeginMap;
      rawFormula(out, m, s, MetricScope::lex_aware, "custom");
      if (!rawFormula(out, m, s, MetricScope::function, "standard"))
        rawFormula(out, m, s, MetricScope::point, "standard");
      out << EndMap;
    }
    out << EndMap << EndMap;
  }
  out << EndMap;
}

static void rawLeafVariants(YAML::Emitter& out, const ExtraStatistic& es) {
  using namespace YAML;
  out << Key << "variants" << Value << BeginMap << Key << "" << Value << BeginMap << Key
      << "render" << Value << Flow << BeginSeq << "number";
  if (es.showPercent())
    out << "percent";
  out << EndSeq << Key << "formula" << Value << BeginMap;
  if (es.scopes().has(MetricScope::execution)) {
    out << Key << "inclusive" << Value << BeginMap;
    rawFormula(out, es, MetricScope::execution, "standard");
    out << EndMap;
  }
  if (es.scopes().has(MetricScope::lex_aware) ||
      es.scopes().has(MetricScope::function) || es.scopes().has(MetricScope::point)) {
    out << Key << "exclusive" << Value << BeginMap;
    rawFormula(out, es, MetricScope::lex_aware, "custom");
    if (!rawFormula(out, es, MetricScope::function, "standard"))
      rawFormula(out, es, MetricScope::point, "standard");
    out << EndMap;
  }
  out << EndMap << EndMap << EndMap;
}

static void rawLeaf(YAML::Emitter& out, const Metric& m) {
  // TODO: This shouldn't actually happen, but since we're still WIP it does
  // sometimes. Just no-op in this case.
  if (m.statistics().empty())
    return;
  using namespace YAML;
  out << BeginMap << Key << "name" << Value << m.name() << Key << "description" << Value
      << m.description();
  switch (m.visibility()) {
  case Metric::Settings::visibility_t::invisible:
    assert(false && "Unreachable");
    std::abort();
  case Metric::Settings::visibility_t::shownByDefault:
    break; // Default
  case Metric::Settings::visibility_t::hiddenByDefault:
    out << Key << "visible by default" << Value << false;
    break;
  }
  if (m.dependencyType() != METRIC_CONTEXT_DEPENDENCY_NONE)
    out << Key << "type" << Value << m.dependencyType();
  rawLeafVariants(out, m);
  out << EndMap;
}

// Forward declaration so dumpMetricNode can recurse into child metrics.
static void dumpMetricNode(
    YAML::Emitter& out, const Metric& m,
    const std::unordered_map<
        unsigned int, std::vector<std::reference_wrapper<const Metric>>>& childMetrics,
    const std::unordered_map<unsigned int,
                             std::vector<std::reference_wrapper<const ExtraStatistic>>>&
        childExtraStats);

// Forward declaration so dumpMetricNode can call dumpExtraStatNode for its
// ExtraStatistic children and vice-versa.
static void dumpExtraStatNode(
    YAML::Emitter& out, const ExtraStatistic& es,
    const std::unordered_map<
        unsigned int, std::vector<std::reference_wrapper<const Metric>>>& childMetrics,
    const std::unordered_map<unsigned int,
                             std::vector<std::reference_wrapper<const ExtraStatistic>>>&
        childExtraStats);

/// Emit one Metric node (and its children recursively) into the YAML stream.
/// Parent metrics emit their own variants first, then a "children:" sequence.
/// Leaf metrics (no children) behave identically to rawLeaf().
static void dumpMetricNode(
    YAML::Emitter& out, const Metric& m,
    const std::unordered_map<
        unsigned int, std::vector<std::reference_wrapper<const Metric>>>& childMetrics,
    const std::unordered_map<unsigned int,
                             std::vector<std::reference_wrapper<const ExtraStatistic>>>&
        childExtraStats) {
  // Same guard as rawLeaf: skip metrics that have no statistics yet.
  if (m.statistics().empty())
    return;

  using namespace YAML;
  out << BeginMap << Key << "name" << Value << m.name() << Key << "description" << Value
      << m.description();

  switch (m.visibility()) {
  case Metric::Settings::visibility_t::invisible:
    assert(false && "Unreachable");
    std::abort();
  case Metric::Settings::visibility_t::shownByDefault:
    break; // Default
  case Metric::Settings::visibility_t::hiddenByDefault:
    out << Key << "visible by default" << Value << false;
    break;
  }

  if (m.dependencyType() != METRIC_CONTEXT_DEPENDENCY_NONE)
    out << Key << "type" << Value << m.dependencyType();
  rawLeafVariants(out, m);

  // Emit children if this metric is a parent in the hierarchy.
  if (m.orderId().has_value()) {
    unsigned int oid = m.orderId().value();
    auto cmIt = childMetrics.find(oid);
    auto ceIt = childExtraStats.find(oid);

    bool hasChildMetrics = cmIt != childMetrics.end() && !cmIt->second.empty();
    bool hasChildExtraStats = ceIt != childExtraStats.end() && !ceIt->second.empty();

    if (hasChildMetrics || hasChildExtraStats) {
      out << Key << "children" << Value << BeginSeq;
      if (hasChildMetrics) {
        for (const Metric& child : cmIt->second)
          dumpMetricNode(out, child, childMetrics, childExtraStats);
      }
      if (hasChildExtraStats) {
        for (const ExtraStatistic& child : ceIt->second)
          dumpExtraStatNode(out, child, childMetrics, childExtraStats);
      }
      out << EndSeq;
    }
  }

  out << EndMap;
}

/// Emit one ExtraStatistic node (and its children recursively) into the YAML
/// stream.  When the ExtraStatistic has children it emits a "children:"
/// sequence containing Metric and/or ExtraStatistic descendants; otherwise it
/// behaves identically to rawLeaf().
static void dumpExtraStatNode(
    YAML::Emitter& out, const ExtraStatistic& es,
    const std::unordered_map<
        unsigned int, std::vector<std::reference_wrapper<const Metric>>>& childMetrics,
    const std::unordered_map<unsigned int,
                             std::vector<std::reference_wrapper<const ExtraStatistic>>>&
        childExtraStats) {
  using namespace YAML;
  out << BeginMap << Key << "name" << Value << es.name() << Key << "description"
      << Value << es.description();
  if (!es.format().empty())
    out << Key << "format" << Value << es.format();

  switch (es.visibility()) {
  case Metric::Settings::visibility_t::invisible:
    assert(false && "Unreachable");
    std::abort();
  case Metric::Settings::visibility_t::shownByDefault:
    break; // Default
  case Metric::Settings::visibility_t::hiddenByDefault:
    out << Key << "visible by default" << Value << false;
    break;
  }

  if (es.dependencyType() != METRIC_CONTEXT_DEPENDENCY_NONE)
    out << Key << "type" << Value << es.dependencyType();
  rawLeafVariants(out, es);

  // Emit children if this ExtraStatistic is a parent in the hierarchy.
  if (es.orderId().has_value()) {
    unsigned int oid = es.orderId().value();
    auto cmIt = childMetrics.find(oid);
    auto ceIt = childExtraStats.find(oid);

    bool hasChildMetrics = cmIt != childMetrics.end() && !cmIt->second.empty();
    bool hasChildExtraStats = ceIt != childExtraStats.end() && !ceIt->second.empty();

    if (hasChildMetrics || hasChildExtraStats) {
      out << Key << "children" << Value << BeginSeq;
      if (hasChildMetrics) {
        for (const Metric& child : cmIt->second)
          dumpMetricNode(out, child, childMetrics, childExtraStats);
      }
      if (hasChildExtraStats) {
        for (const ExtraStatistic& child : ceIt->second)
          dumpExtraStatNode(out, child, childMetrics, childExtraStats);
      }
      out << EndSeq;
    }
  }

  out << EndMap;
}

namespace {

struct GPU {
  struct Ker {
    bool empty = true;
    util::optional_ref<const Metric> time;
    util::optional_ref<const Metric> count;
    Ker(std::unordered_map<std::string_view, const Metric&>& mets) {
      time = claim(mets.extract("GKER (sec)"));
      if (!time)
        return;
      empty = false;
      count = claim(mets.extract("GKER:COUNT"));
    }
    void dump(YAML::Emitter& out) {
      using namespace YAML;
      if (!time)
        return;
      out << BeginMap << Key << "name" << Value << "Kernel Execution" << Key
          << "description" << Value << "Time spent running kernels on a GPU.";
      rawLeafVariants(out, *time);
      out << EndMap;
    }
  } c_ker;

  struct Sync {
    bool empty;
    std::vector<std::reference_wrapper<const Metric>> kinds;
    Sync(std::unordered_map<std::string_view, const Metric&>& mets) {
      mets.erase("GSYNC:COUNT");
      claim(kinds, mets.extract("GSYNC:STR (sec)"));
      claim(kinds, mets.extract("GSYNC:STRE (sec)"));
      claim(kinds, mets.extract("GSYNC:EVT (sec)"));
      claim(kinds, mets.extract("GSYNC:CTX (sec)"));
      claim(kinds, mets.extract("GSYNC:UNK (sec)"));
      for (auto it = mets.begin(); it != mets.end();) {
        if (starts_with(it->second.name(), "GSYNC:")) {
          kinds.push_back(mets.extract(it++).mapped());
          continue;
        }
        ++it;
      }
      empty = kinds.empty();
    }
    void dump(YAML::Emitter& out) {
      using namespace YAML;
      if (kinds.empty())
        return;
      out << BeginMap << Key << "name" << Value << "Synchronization" << Key
          << "description" << Value
          << "Time spent idle waiting for actions from the host / other GPU operations."
          << Key << "variants" << Value << BeginMap << Key << "Sum" << Value << BeginMap
          << Key << "render" << Value << Flow << BeginSeq << "number" << "percent"
          << "colorbar" << EndSeq << Key << "formula" << Value << "sum" << EndMap
          << EndMap << Key << "children" << Value << BeginSeq;
      for (const Metric& m : kinds)
        rawLeaf(out, m);
      out << EndSeq << EndMap;
    }
  } c_sync;

  struct MemCpy {
    bool empty = true;
    util::optional_ref<const Metric> time_x;
    std::vector<std::reference_wrapper<const Metric>> sub_x;
    util::optional_ref<const Metric> time_i;
    std::vector<std::reference_wrapper<const Metric>> sub_i;
    MemCpy(std::unordered_map<std::string_view, const Metric&>& mets) {
      time_x = claim(mets.extract("GXCOPY (sec)"));
      time_i = claim(mets.extract("GICOPY (sec)"));
      if (!time_x && !time_i)
        return;
      empty = false;
      mets.erase("GXCOPY:COUNT");
      claim(sub_x, mets.extract("GXCOPY:H2D (B)"));
      claim(sub_x, mets.extract("GXCOPY:D2H (B)"));
      claim(sub_x, mets.extract("GXCOPY:H2A (B)"));
      claim(sub_x, mets.extract("GXCOPY:A2H (B)"));
      claim(sub_x, mets.extract("GXCOPY:P2P (B)"));
      claim(sub_x, mets.extract("GXCOPY:D2D (B)"));
      claim(sub_x, mets.extract("GXCOPY:D2A (B)"));
      claim(sub_x, mets.extract("GXCOPY:A2D (B)"));
      claim(sub_x, mets.extract("GXCOPY:A2A (B)"));
      claim(sub_x, mets.extract("GXCOPY:H2H (B)"));
      claim(sub_x, mets.extract("GXCOPY:UNK (B)"));
      mets.erase("GICOPY:COUNT");
      claim(sub_i, mets.extract("GICOPY:H2D (B)"));
      claim(sub_i, mets.extract("GICOPY:D2H (B)"));
      claim(sub_i, mets.extract("GICOPY:D2D (B)"));
      claim(sub_i, mets.extract("GICOPY:UNK (B)"));
      // TODO: There are some other GICOPY:* here, not sure what they measure
    }
    void dump(YAML::Emitter& out) {
      using namespace YAML;
      if (!time_x && !time_i)
        return;
      out << BeginMap << Key << "name" << Value << "Memory Transfer" << Key
          << "description" << Value
          << "Time spent in data transfers to, from and within GPU memory" << Key
          << "variants" << Value << BeginMap << Key << "Sum" << Value << BeginMap << Key
          << "render" << Value << Flow << BeginSeq << "number" << "percent"
          << "colorbar" << EndSeq << Key << "formula" << Value << "sum" << EndMap
          << EndMap << Key << "children" << BeginSeq;
      if (time_x) {
        out << BeginMap << Key << "name" << Value << "Explicit Memory Transfer" << Key
            << "description"
            << "Time spent in data transfers explicitly performed by the user" << Key
            << "variants" << Value << BeginMap;
        for (const auto& s : time_x->statistics()) {
          out << Key << s.suffix() << Value << BeginMap << Key << "render" << Value
              << Flow << BeginSeq << "number" << "hidden";
          if (s.showPercent())
            out << "percent";
          out << EndSeq << Key << "formula" << Value << BeginMap;
          rawFormula(out, *time_x, s, MetricScope::execution, "inclusive");
          if (!rawFormula(out, *time_x, s, MetricScope::function, "exclusive"))
            rawFormula(out, *time_x, s, MetricScope::point, "point");
          out << EndMap << EndMap;
        }
        out << EndMap << Key << "children" << Value << BeginSeq;
        for (const Metric& sm : sub_x)
          rawLeaf(out, sm);
        out << EndSeq << EndMap;
      }
      if (time_i) {
        out << BeginMap << Key << "name" << Value << "Implicit Memory Transfer" << Key
            << "description"
            << "Time spent in data transfers implicitly required by the runtime" << Key
            << "variants" << Value << BeginMap;
        for (const auto& s : time_i->statistics()) {
          out << Key << s.suffix() << Value << BeginMap << Key << "render" << Value
              << Flow << BeginSeq << "number" << "hidden";
          if (s.showPercent())
            out << "percent";
          out << EndSeq << Key << "formula" << Value << BeginMap;
          rawFormula(out, *time_i, s, MetricScope::execution, "inclusive");
          if (!rawFormula(out, *time_i, s, MetricScope::function, "exclusive"))
            rawFormula(out, *time_i, s, MetricScope::point, "point");
          out << EndMap << EndMap;
        }
        out << EndMap << Key << "children" << Value << BeginSeq;
        for (const Metric& sm : sub_i)
          rawLeaf(out, sm);
        out << EndSeq << EndMap;
      }
      out << EndSeq << EndMap;
    }
  } c_memcpy;

  struct MemSet {
    bool empty = true;
    util::optional_ref<const Metric> time;
    std::vector<std::reference_wrapper<const Metric>> sub;
    MemSet(std::unordered_map<std::string_view, const Metric&>& mets) {
      time = claim(mets.extract("GMSET (sec)"));
      if (!time)
        return;
      empty = false;
      mets.erase("GMSET:COUNT"); // Unused, but we can take it out anyway
      claim(sub, mets.extract("GMSET:DEV (B)"));
      claim(sub, mets.extract("GMSET:PIN (B)"));
      claim(sub, mets.extract("GMSET:ARY (B)"));
      claim(sub, mets.extract("GMSET:PAG (B)"));
      claim(sub, mets.extract("GMSET:MAN (B)"));
      claim(sub, mets.extract("GMSET:DST (B)"));
      claim(sub, mets.extract("GMSET:MST (B)"));
      claim(sub, mets.extract("GMSET:UNK (B)"));
      for (auto it = mets.begin(); it != mets.end();) {
        if (starts_with(it->second.name(), "GMSET:")) {
          sub.push_back(mets.extract(it++).mapped());
          continue;
        }
        ++it;
      }
    }
    void dump(YAML::Emitter& out) {
      using namespace YAML;
      if (!time)
        return;
      out << BeginMap << Key << "name" << Value << "Memory Batch Clear" << Key
          << "description" << Value
          << "Operations that set large regions of GPU-related memory" << Key
          << "variants" << Value << BeginMap;
      for (const auto& s : time->statistics()) {
        out << Key << s.suffix() << Value << BeginMap << Key << "render" << Value
            << Flow << BeginSeq << "number" << "hidden";
        if (s.showPercent())
          out << "percent";
        out << EndSeq << Key << "formula" << Value << BeginMap;
        rawFormula(out, *time, s, MetricScope::execution, "inclusive");
        if (!rawFormula(out, *time, s, MetricScope::function, "exclusive"))
          rawFormula(out, *time, s, MetricScope::point, "point");
        out << EndMap << EndMap;
      }
      out << EndMap;
      if (!sub.empty()) {
        out << Key << "children" << Value << BeginSeq << BeginMap << Key << "name"
            << Value << "Bytes Cleared" << Key << "description" << Value
            << "Total number of bytes cleared" << Key << "variants" << Value << BeginMap
            << Key << "Sum" << Value << BeginMap << Key << "render" << Value << Flow
            << BeginSeq << "number" << "percent" << "colorbar" << EndSeq << Key
            << "formula" << Value << "sum" << EndMap << EndMap << Key << "children"
            << Value << BeginSeq;
        for (const Metric& sm : sub)
          rawLeaf(out, sm);
        out << EndSeq << EndMap << EndSeq;
      }
      out << EndMap;
    }
  } c_memset;

  struct MemAlloc {
    bool empty = true;
    util::optional_ref<const Metric> time;
    std::vector<std::reference_wrapper<const Metric>> sub;
    MemAlloc(std::unordered_map<std::string_view, const Metric&>& mets) {
      time = claim(mets.extract("GMEM (sec)"));
      if (!time)
        return;
      empty = false;
      mets.erase("GMEM:COUNT"); // Unused, but we can take it out anyway
      claim(sub, mets.extract("GMEM:DEV (B)"));
      claim(sub, mets.extract("GMEM:PIN (B)"));
      claim(sub, mets.extract("GMEM:ARY (B)"));
      claim(sub, mets.extract("GMEM:PAG (B)"));
      claim(sub, mets.extract("GMEM:MAN (B)"));
      claim(sub, mets.extract("GMEM:DST (B)"));
      claim(sub, mets.extract("GMEM:MST (B)"));
      claim(sub, mets.extract("GMEM:UNK (B)"));
      for (auto it = mets.begin(); it != mets.end();) {
        if (starts_with(it->second.name(), "GMEM:")) {
          sub.push_back(mets.extract(it++).mapped());
          continue;
        }
        ++it;
      }
    }
    void dump(YAML::Emitter& out) {
      using namespace YAML;
      if (!time)
        return;
      out << BeginMap << Key << "name" << Value << "Memory De/Allocation" << Key
          << "description" << Value
          << "Operations that allocate or deallocate GPU-related memory" << Key
          << "variants" << Value << BeginMap;
      for (const auto& s : time->statistics()) {
        out << Key << s.suffix() << Value << BeginMap << Key << "render" << Value
            << Flow << BeginSeq << "number" << "hidden";
        if (s.showPercent())
          out << "percent";
        out << EndSeq << Key << "formula" << Value << BeginMap;
        rawFormula(out, *time, s, MetricScope::execution, "inclusive");
        if (!rawFormula(out, *time, s, MetricScope::function, "exclusive"))
          rawFormula(out, *time, s, MetricScope::point, "point");
        out << EndMap << EndMap;
      }
      out << EndMap;
      if (!sub.empty()) {
        out << Key << "children" << Value << BeginSeq << BeginMap << Key << "name"
            << Value << "Bytes Allocated/Freed" << Key << "description" << Value
            << "Total number of bytes allocated/freed" << Key << "variants" << Value
            << BeginMap << Key << "Sum" << Value << BeginMap << Key << "render" << Value
            << Flow << BeginSeq << "number" << "percent" << "colorbar" << EndSeq << Key
            << "formula" << Value << "sum" << EndMap << EndMap << Key << "children"
            << Value << BeginSeq;
        for (const Metric& sm : sub)
          rawLeaf(out, sm);
        out << EndSeq << EndMap << EndSeq;
      }
      out << EndMap;
    }
  } c_memalloc;

  GPU(std::unordered_map<std::string_view, const Metric&>& mets)
      : c_ker(mets), c_sync(mets), c_memcpy(mets), c_memset(mets), c_memalloc(mets) {};
  void dump(YAML::Emitter& out) {
    if (c_ker.empty && c_sync.empty && c_memcpy.empty && c_memset.empty &&
        c_memalloc.empty)
      return;
    using namespace YAML;
    out << BeginMap << Key << "name" << Value << "GPU" << Key << "description" << Value
        << "GPU-accelerated performance metrics" << Key << "variants" << Value
        << BeginMap << Key << "Sum" << Value << BeginMap << Key << "render" << Value
        << Flow << BeginSeq << "number" << "percent" << "colorbar" << EndSeq << Key
        << "formula" << Value << "sum" << EndMap << EndMap << Key << "children" << Value
        << BeginSeq;
    c_ker.dump(out);
    c_sync.dump(out);
    c_memcpy.dump(out);
    c_memset.dump(out);
    c_memalloc.dump(out);
  }
};

struct CPU {
  bool empty;
  util::optional_ref<const Metric> realtime;
  util::optional_ref<const Metric> cputime;
  CPU(std::unordered_map<std::string_view, const Metric&>& mets) {
    auto oldsz = mets.size();
    // REALTIME and CPUTIME are exceptions we want to promote if possible
    realtime = claim(mets.extract("REALTIME (sec)"));
    cputime = claim(mets.extract("CPUTIME (sec)"));
    empty = mets.size() == oldsz;
  }
  void dump(YAML::Emitter& out) {
    if (empty)
      return;
    using namespace YAML;
    out << BeginMap << Key << "name" << Value << "CPU" << Key << "description" << Value
        << "Time spent within the CPU" << Key << "variants" << Value << BeginMap << Key
        << "Sum" << Value << BeginMap;
    if (realtime || cputime) {
      out << Key << "render" << Value << Flow << BeginSeq << "number" << "percent"
          << EndSeq << Key << "formula" << Value << "first";
    } else {
      out << Key << "render" << Value << "hidden";
    }
    out << EndMap << EndMap << Key << "children" << Value << BeginSeq;
    if (realtime)
      rawLeaf(out, *realtime);
    if (cputime)
      rawLeaf(out, *cputime);
    out << EndSeq << EndMap;
  }
};

} // namespace

// Standard version where we try our best to fit every Metric somewhere reasonable
void MetricsYAML::standard(std::ostream& os) {
  using namespace YAML;
  Emitter out(os);
  out << BeginMap << Key << "version" << Value << 0;

  // Collect all visible metrics and build a lookup table by orderId so that
  // parent-child relationships can be resolved efficiently.
  using MetricRef = std::reference_wrapper<const Metric>;
  using ExtraStatRef = std::reference_wrapper<const ExtraStatistic>;
  using AnyMetricRef = std::variant<MetricRef, ExtraStatRef>;

  std::unordered_map<unsigned int, MetricRef> metricByOrderId;

  // First pass: populate the orderId lookup tables for all visible metrics and
  // extra-statistics.  Both tables must be built before the parent-child
  // classification loops so that a child whose parent is either a plain Metric
  // or an ExtraStatistic (e.g. a "memory" metric that carries a formula and is
  // therefore stored as an ExtraStatistic) can find its parent regardless of
  // the (unspecified) iteration order of the collections.
  for (const Metric& m : src.metrics().citerate()) {
    if (m.visibility() != Metric::Settings::visibility_t::invisible) {
      if (m.orderId().has_value())
        metricByOrderId.emplace(m.orderId().value(), std::cref(m));
    }
  }

  // Parallel lookup table for ExtraStatistics so that Metric children whose
  // declared parent orderId belongs to an ExtraStatistic (not a plain Metric)
  // can still be placed under the correct parent in the hierarchy.
  std::unordered_map<unsigned int, ExtraStatRef> extraStatByOrderId;
  for (const ExtraStatistic& es : src.extraStatistics().citerate()) {
    if (es.visibility() != Metric::Settings::visibility_t::invisible) {
      if (es.orderId().has_value())
        extraStatByOrderId.emplace(es.orderId().value(), std::cref(es));
    }
  }

  // Second pass: emit input anchors for all metrics, including invisible ones.
  // Invisible metrics must appear in "inputs" so that their YAML anchors are
  // defined before any visible parent metric's variants block references them
  // via an alias.
  out << Key << "inputs" << BeginSeq;
  for (const Metric& m : src.metrics().citerate()) {
    const auto f = [&](MetricScope s) {
      if (!m.scopes().has(s))
        return false;
      for (const auto& p : m.partials()) {
        out << Anchor(anchorName(m, p, s)) << BeginMap << Key << "metric" << Value
            << m.name() << Key << "scope" << Value << s << Key << "formula" << Value
            << MetaDB::accumulateFormulaString(p.accumulate()) << Key << "combine"
            << Value << p.combinator() << EndMap;
      }
      return true;
    };
    f(MetricScope::execution);
    f(MetricScope::lex_aware);
    if (!f(MetricScope::function))
      f(MetricScope::point);
  }
  out << EndSeq;

  // Build parent→children maps and collect root-level entries.
  // A metric/extra-statistic is a "root" when it has no parent, or when its
  // declared parent is not present in the visible metric set.
  std::unordered_map<unsigned int, std::vector<MetricRef>> childMetrics;
  std::unordered_map<unsigned int, std::vector<ExtraStatRef>> childExtraStats;
  std::vector<AnyMetricRef> roots;

  for (const Metric& m : src.metrics().citerate()) {
    if (m.visibility() == Metric::Settings::visibility_t::invisible)
      continue;
    if (m.parentMetricOrderId().has_value()) {
      unsigned int pid = m.parentMetricOrderId().value();
      // Accept the metric as a child when its declared parent orderId resolves
      // to either a plain Metric OR an ExtraStatistic (e.g. a formula-carrying
      // "memory" parent that was stored as an ExtraStatistic by hpcrun4.cpp).
      if (metricByOrderId.count(pid) > 0 || extraStatByOrderId.count(pid) > 0) {
        childMetrics[pid].push_back(std::cref(m));
        continue;
      }
    }
    roots.push_back(std::cref(m));
  }

  for (const ExtraStatistic& es : src.extraStatistics().citerate()) {
    if (es.visibility() == Metric::Settings::visibility_t::invisible)
      continue;
    if (es.parentMetricOrderId().has_value()) {
      unsigned int pid = es.parentMetricOrderId().value();
      // Same dual-lookup as for Metric children above.
      if (metricByOrderId.count(pid) > 0 || extraStatByOrderId.count(pid) > 0) {
        childExtraStats[pid].push_back(std::cref(es));
        continue;
      }
    }
    roots.push_back(std::cref(es));
  }

  // Sort each children list by siblingOrder so that the YAML output matches
  // the presentation order declared by hpcrun via hpcrun_metric_set_parent_ordered().
  // siblingOrder is a per-parent local index (0, 1, 2, …) stored separately from
  // orderId, which is the globally unique file-position key used for parent lookup.
  // Fall back to orderId (file position), then name, when siblingOrder is absent.
  const auto siblingComp = [](const auto& a_ref, const auto& b_ref) -> bool {
    const auto& a = a_ref.get();
    const auto& b = b_ref.get();
    if (a.siblingOrder().has_value() && b.siblingOrder().has_value() &&
        a.siblingOrder().value() != b.siblingOrder().value())
      return a.siblingOrder().value() < b.siblingOrder().value();
    if (a.orderId().has_value() && b.orderId().has_value() &&
        a.orderId().value() != b.orderId().value())
      return a.orderId().value() < b.orderId().value();
    return a.name() < b.name();
  };
  for (auto& [pid, children] : childMetrics)
    std::stable_sort(children.begin(), children.end(), siblingComp);
  for (auto& [pid, children] : childExtraStats)
    std::stable_sort(children.begin(), children.end(), siblingComp);

  // Sort root entries in the order we want to present them.
  std::sort(roots.begin(), roots.end(),
            [](const AnyMetricRef& a, const AnyMetricRef& b) -> bool {
              return std::visit(
                  [](auto ref_a, auto ref_b) -> bool {
                    const auto& va = ref_a.get();
                    const auto& vb = ref_b.get();
                    if (va.orderId() && vb.orderId() &&
                        va.orderId().value() != vb.orderId().value())
                      return va.orderId().value() < vb.orderId().value();
                    return va.name() < vb.name();
                  },
                  a, b);
            });

  // Emit the metric hierarchy.  Parent metrics recursively emit their children
  // under a "children:" key; leaf metrics emit only their own data.
  out << Key << "roots" << Value << BeginSeq;
  for (const AnyMetricRef& x : roots) {
    std::visit(
        [&](auto ref_x) {
          using T = std::decay_t<decltype(ref_x.get())>;
          if constexpr (std::is_same_v<T, Metric>)
            dumpMetricNode(out, ref_x.get(), childMetrics, childExtraStats);
          else
            // Use dumpExtraStatNode (not rawLeaf) so that ExtraStatistic roots
            // that are parents in the hierarchy (e.g. the "memory" metric whose
            // formula makes it an ExtraStatistic) still emit their children.
            dumpExtraStatNode(out, ref_x.get(), childMetrics, childExtraStats);
        },
        x);
  }
  out << EndSeq;

  // Close it off
  out << EndMap;
  if (!out.good())
    util::log::fatal{} << "YAML::Emitter error: " << out.GetLastError();
  assert(out.good());
}
