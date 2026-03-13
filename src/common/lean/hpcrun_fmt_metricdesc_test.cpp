// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*-

/// Unit tests for hpcrun_fmt_metricDesc_fread / hpcrun_fmt_metricDesc_fwrite
/// compatibility in src/common/lean/hpcrun-fmt.c.
///
/// Strategy
/// --------
/// For each test a metric_desc_t is populated, serialised to an in-memory
/// anonymous file with hpcrun_fmt_metricDesc_fwrite(), the file is rewound,
/// and the bytes are parsed back with hpcrun_fmt_metricDesc_fread().  The
/// re-read descriptor is then compared field-by-field with the original.
///
/// Key serialisation notes
/// -----------------------
///  * Strings (name, description, formula, format) are heap-allocated by
///    fread via the supplied alloc callback.  hpcrun_fmt_metricDesc_free()
///    must be called on every *read-back* descriptor to avoid leaks.
///  * metric_desc_t::properties (time / cycles) is NOT written to the stream;
///    fread always sets both sub-fields to 0.
///  * metric_desc_t::context is always set to NULL by fread before the
///    hierarchy helpers re-create it, so the caller's original pointer is
///    never propagated.
///  * dependency_type and parent_id travel through the stream as uint16_t.
///    METRIC_CONTEXT_NO_PARENT (-1) therefore becomes 0xFFFF (65535) after a
///    round-trip.  That value will never match a real orderId in the YAML
///    layer, so the metric correctly falls back to root level.
///  * The new-format (portable) flag path is triggered only when
///    flags.fields.ty == MetricFlags_Ty_Raw or MetricFlags_Ty_Final AND
///    flags.fields.unused1 == 0.  All tests in this file use those values.

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

extern "C" {
#include "hpcfmt.h"
#include "hpcrun-fmt.h"
#include "metric_context.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
}

using ::testing::DoubleNear;
using ::testing::IsNull;
using ::testing::NotNull;

// ---------------------------------------------------------------------------
// Memory helpers: simple malloc/free callbacks for hpcfmt_alloc_fn /
// hpcfmt_free_fn.
// ---------------------------------------------------------------------------
static void* test_alloc(size_t n) { return malloc(n); }
static void test_free(void* p) { free(p); }

// ---------------------------------------------------------------------------
// RAII wrapper around tmpfile() so every test gets its own anonymous stream.
// ---------------------------------------------------------------------------
struct TmpFile {
  FILE* fp = nullptr;

  TmpFile() {
    fp = tmpfile();
    EXPECT_NE(fp, nullptr) << "tmpfile() failed";
  }

  ~TmpFile() {
    if (fp)
      fclose(fp);
  }

  /// Rewind to the beginning so fread can re-consume what fwrite produced.
  void rewind_to_start() { ::rewind(fp); }

  // Non-copyable, non-movable
  TmpFile(const TmpFile&) = delete;
  TmpFile& operator=(const TmpFile&) = delete;
};

// ---------------------------------------------------------------------------
// make_metric – build a fully-initialised metric_desc_t on the stack.
//
// Caller is responsible for the lifetime of the char* strings (pass string
// literals or static/stack buffers).  The returned struct's context is NULL;
// use metric_context_set_parent_by_id / metric_context_set_dependency_type to
// attach hierarchy information before writing.
// ---------------------------------------------------------------------------
static metric_desc_t make_metric(const char* name, const char* description,
                                 const char* formula, const char* format,
                                 MetricFlags_Ty_t ty, MetricFlags_ValTy_t valTy,
                                 MetricFlags_ValFmt_t valFmt, uint16_t partner,
                                 uint8_t show, uint8_t showPercent, uint64_t period,
                                 bool is_frequency_metric, bool is_multiplexed,
                                 double threshold_mean, uint64_t num_samples) {
  metric_desc_t m{};

  m.name = const_cast<char*>(name);
  m.description = const_cast<char*>(description);
  m.formula = const_cast<char*>(formula);
  m.format = const_cast<char*>(format);

  m.flags.bits_big[0] = 0;
  m.flags.bits_big[1] = 0;
  m.flags.fields.ty = ty;
  m.flags.fields.valTy = valTy;
  m.flags.fields.valFmt = valFmt;
  m.flags.fields.partner = partner;
  m.flags.fields.show = show;
  m.flags.fields.showPercent = showPercent;
  m.flags.fields.unused1 = 0; // keep on new-format path

  m.period = period;

  m.properties.time = 0;
  m.properties.cycles = 0;

  m.is_frequency_metric = is_frequency_metric;
  m.aux_info.is_multiplexed = is_multiplexed;
  m.aux_info.threshold_mean = threshold_mean;
  m.aux_info.num_samples = num_samples;

  m.context = nullptr;
  return m;
}

// ---------------------------------------------------------------------------
// roundTrip – serialise *src into f, rewind, deserialise into *dst.
// Returns the fread return code (HPCFMT_OK on success).
// ---------------------------------------------------------------------------
static int roundTrip(metric_desc_t* src, metric_desc_t* dst, TmpFile& f) {
  int wrc = hpcrun_fmt_metricDesc_fwrite(src, f.fp);
  if (wrc != HPCFMT_OK)
    return wrc;
  f.rewind_to_start();
  // fmtVersion 0.0 uses the new portable flags path (only old non-Raw/Final
  // formats trigger the legacy seek-back branch).
  return hpcrun_fmt_metricDesc_fread(dst, f.fp, 0.0, test_alloc);
}

// ---------------------------------------------------------------------------
// Test fixture – initialise / finalise the metric hierarchy for each test.
// ---------------------------------------------------------------------------
class MetricDescFmtTest : public ::testing::Test {
protected:
  void SetUp() override { metric_context_init_hierarchy(); }
  void TearDown() override { metric_context_finalize_hierarchy(); }
};

// ===========================================================================
// fwrite return-code sanity
// ===========================================================================

TEST_F(MetricDescFmtTest, FwriteReturnsHpcfmtOk) {
  metric_desc_t src = make_metric("M", "desc", "formula", "fmt", MetricFlags_Ty_Raw,
                                  MetricFlags_ValTy_Incl, MetricFlags_ValFmt_Int, 0, 1,
                                  1, 100, false, false, 0.0, 0);

  TmpFile f;
  EXPECT_EQ(hpcrun_fmt_metricDesc_fwrite(&src, f.fp), HPCFMT_OK);
}

TEST_F(MetricDescFmtTest, FreadReturnsHpcfmtOk) {
  metric_desc_t src =
      make_metric("M", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  EXPECT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

// ===========================================================================
// String-field round-trip
// ===========================================================================

TEST_F(MetricDescFmtTest, RoundTrip_NameIsPreserved) {
  metric_desc_t src =
      make_metric("CYCLES", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 100, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  ASSERT_THAT(dst.name, NotNull());
  EXPECT_STREQ(dst.name, "CYCLES");

  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_DescriptionIsPreserved) {
  metric_desc_t src = make_metric(
      "CYCLES", "Number of CPU cycles", "", "", MetricFlags_Ty_Raw,
      MetricFlags_ValTy_Incl, MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  ASSERT_THAT(dst.description, NotNull());
  EXPECT_STREQ(dst.description, "Number of CPU cycles");

  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_FormulaIsPreserved) {
  metric_desc_t src =
      make_metric("IPC", "", "INSTRUCTIONS/CYCLES", "", MetricFlags_Ty_Final,
                  MetricFlags_ValTy_Incl, MetricFlags_ValFmt_Real, 0, 1, 1, 0, false,
                  false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  ASSERT_THAT(dst.formula, NotNull());
  EXPECT_STREQ(dst.formula, "INSTRUCTIONS/CYCLES");

  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_FormatIsPreserved) {
  metric_desc_t src =
      make_metric("CPUTIME", "", "", "%.3f", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Real, 0, 1, 1, 0, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  ASSERT_THAT(dst.format, NotNull());
  EXPECT_STREQ(dst.format, "%.3f");

  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_EmptyStringsRoundTrip) {
  metric_desc_t src =
      make_metric("", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 0, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  // fread allocates strings even for empty content
  ASSERT_THAT(dst.name, NotNull());
  ASSERT_THAT(dst.description, NotNull());
  ASSERT_THAT(dst.formula, NotNull());
  ASSERT_THAT(dst.format, NotNull());
  EXPECT_STREQ(dst.name, "");
  EXPECT_STREQ(dst.description, "");
  EXPECT_STREQ(dst.formula, "");
  EXPECT_STREQ(dst.format, "");

  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_LongStringsRoundTrip) {
  const std::string longName(255, 'X');
  const std::string longDesc(512, 'Y');
  const std::string longFormula(1024, 'Z');

  metric_desc_t src = make_metric(
      longName.c_str(), longDesc.c_str(), longFormula.c_str(), "", MetricFlags_Ty_Raw,
      MetricFlags_ValTy_Incl, MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_STREQ(dst.name, longName.c_str());
  EXPECT_STREQ(dst.description, longDesc.c_str());
  EXPECT_STREQ(dst.formula, longFormula.c_str());

  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_StringsWithSpecialChars) {
  const char* special = "metric (ns/op) [wall-clock] {v2}";

  metric_desc_t src = make_metric(
      special, special, special, special, MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
      MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_STREQ(dst.name, special);
  EXPECT_STREQ(dst.description, special);
  EXPECT_STREQ(dst.formula, special);
  EXPECT_STREQ(dst.format, special);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

// ===========================================================================
// Flags round-trip
// ===========================================================================

TEST_F(MetricDescFmtTest, RoundTrip_FlagTyRawIsPreserved) {
  metric_desc_t src =
      make_metric("M", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.flags.fields.ty, MetricFlags_Ty_Raw);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_FlagTyFinalIsPreserved) {
  metric_desc_t src =
      make_metric("M", "", "", "", MetricFlags_Ty_Final, MetricFlags_ValTy_Excl,
                  MetricFlags_ValFmt_Real, 0, 1, 1, 1, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.flags.fields.ty, MetricFlags_Ty_Final);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_FlagValTyInclIsPreserved) {
  metric_desc_t src =
      make_metric("M", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.flags.fields.valTy, MetricFlags_ValTy_Incl);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_FlagValTyExclIsPreserved) {
  metric_desc_t src =
      make_metric("M", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Excl,
                  MetricFlags_ValFmt_Real, 0, 1, 1, 1, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.flags.fields.valTy, MetricFlags_ValTy_Excl);
  EXPECT_EQ(dst.flags.fields.valFmt, MetricFlags_ValFmt_Real);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_FlagValFmtIntIsPreserved) {
  metric_desc_t src =
      make_metric("M", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.flags.fields.valFmt, MetricFlags_ValFmt_Int);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_FlagValFmtRealIsPreserved) {
  metric_desc_t src =
      make_metric("M", "", "", "", MetricFlags_Ty_Final, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Real, 0, 1, 1, 1, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.flags.fields.valFmt, MetricFlags_ValFmt_Real);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_FlagShowTrueIsPreserved) {
  metric_desc_t src =
      make_metric("M", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, /*show=*/1, /*showPercent=*/1, 1, false,
                  false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.flags.fields.show, 1u);
  EXPECT_EQ(dst.flags.fields.showPercent, 1u);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_FlagShowFalseIsPreserved) {
  metric_desc_t src =
      make_metric("M", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, /*show=*/0, /*showPercent=*/0, 1, false,
                  false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.flags.fields.show, 0u);
  EXPECT_EQ(dst.flags.fields.showPercent, 0u);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_FlagPartnerIsPreserved) {
  metric_desc_t src = make_metric("M", "", "", "", MetricFlags_Ty_Raw,
                                  MetricFlags_ValTy_Incl, MetricFlags_ValFmt_Int,
                                  /*partner=*/42, 1, 0, 1, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.flags.fields.partner, 42u);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_FlagPartnerMaxIsPreserved) {
  // partner is uint16_t – verify the maximum value round-trips cleanly
  metric_desc_t src = make_metric("M", "", "", "", MetricFlags_Ty_Raw,
                                  MetricFlags_ValTy_Incl, MetricFlags_ValFmt_Int,
                                  /*partner=*/65535u, 1, 0, 1, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.flags.fields.partner, 65535u);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

// ===========================================================================
// Period round-trip
// ===========================================================================

TEST_F(MetricDescFmtTest, RoundTrip_PeriodTypicalValue) {
  const uint64_t period = 999983ULL;
  metric_desc_t src =
      make_metric("M", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, period, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.period, period);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_PeriodZero) {
  metric_desc_t src =
      make_metric("M", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, /*period=*/0, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.period, 0u);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_PeriodMaxUint64) {
  metric_desc_t src =
      make_metric("M", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, UINT64_MAX, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.period, UINT64_MAX);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

// ===========================================================================
// Metric hierarchy: dependency_type round-trip
// ===========================================================================

TEST_F(MetricDescFmtTest, RoundTrip_DependencyTypeNone) {
  metric_desc_t src =
      make_metric("ROOT", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);
  metric_context_set_dependency_type(&src, METRIC_CONTEXT_DEPENDENCY_NONE);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(metric_context_get_dependency_type(&dst), METRIC_CONTEXT_DEPENDENCY_NONE);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
  if (src.context)
    free(src.context);
}

TEST_F(MetricDescFmtTest, RoundTrip_DependencyTypeFolder) {
  metric_desc_t src =
      make_metric("FOLDER", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);
  metric_context_set_dependency_type(&src, METRIC_CONTEXT_DEPENDENCY_PEERS);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(metric_context_get_dependency_type(&dst), METRIC_CONTEXT_DEPENDENCY_PEERS);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
  if (src.context)
    free(src.context);
}

TEST_F(MetricDescFmtTest, RoundTrip_DependencyTypeAbsolute) {
  metric_desc_t src =
      make_metric("PARENT", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);
  metric_context_set_dependency_type(&src, METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(metric_context_get_dependency_type(&dst),
            METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
  if (src.context)
    free(src.context);
}

TEST_F(MetricDescFmtTest, RoundTrip_DependencyTypeRelative) {
  metric_desc_t src =
      make_metric("PARENT", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);
  metric_context_set_dependency_type(&src, METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(metric_context_get_dependency_type(&dst),
            METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
  if (src.context)
    free(src.context);
}

TEST_F(MetricDescFmtTest, RoundTrip_DependencyTypeView) {
  metric_desc_t src =
      make_metric("PARENT", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);
  metric_context_set_dependency_type(&src, METRIC_CONTEXT_DEPENDENCY_VIEW);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(metric_context_get_dependency_type(&dst), METRIC_CONTEXT_DEPENDENCY_VIEW);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
  if (src.context)
    free(src.context);
}

// ===========================================================================
// Metric hierarchy: parent_id round-trip
// (parent_id is written/read as uint16_t; valid range [0, 65534])
// ===========================================================================

TEST_F(MetricDescFmtTest, RoundTrip_ParentIdZeroIsPreserved) {
  metric_desc_t src =
      make_metric("CHILD", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);
  metric_context_set_parent_by_id(&src, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(metric_context_get_parent_id(&dst), 0);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
  if (src.context)
    free(src.context);
}

TEST_F(MetricDescFmtTest, RoundTrip_ParentIdPositiveIsPreserved) {
  metric_desc_t src =
      make_metric("CHILD", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);
  metric_context_set_parent_by_id(&src, 7);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(metric_context_get_parent_id(&dst), 7);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
  if (src.context)
    free(src.context);
}

TEST_F(MetricDescFmtTest, RoundTrip_ParentIdLargeValueIsPreserved) {
  // 65534 is the largest ID that survives the int→uint16→int round-trip
  // without being confused with the METRIC_CONTEXT_NO_PARENT sentinel (0xFFFF).
  metric_desc_t src =
      make_metric("CHILD", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);
  metric_context_set_parent_by_id(&src, 65534);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(metric_context_get_parent_id(&dst), 65534);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
  if (src.context)
    free(src.context);
}

TEST_F(MetricDescFmtTest, RoundTrip_ParentIdAndDependencyTypeTogether) {
  metric_desc_t src =
      make_metric("CHILD", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);
  metric_context_set_parent_by_id(&src, 3);
  metric_context_set_dependency_type(&src, METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(metric_context_get_parent_id(&dst), 3);
  EXPECT_EQ(metric_context_get_dependency_type(&dst),
            METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
  if (src.context)
    free(src.context);
}

// ===========================================================================
// No-parent (NULL context) round-trip
// ===========================================================================

TEST_F(MetricDescFmtTest, RoundTrip_NullContextDependencyTypeRemainsNone) {
  // With context == NULL, get_dependency_type returns NONE (0).
  // After fread the dependency_type field must still be NONE.
  metric_desc_t src =
      make_metric("ROOT", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);
  // context intentionally left as nullptr

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(metric_context_get_dependency_type(&dst), METRIC_CONTEXT_DEPENDENCY_NONE);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_NullContextParentIdBecomesNoParentSentinel) {
  // With context == NULL, get_parent_id returns METRIC_CONTEXT_NO_PARENT (-1).
  // Written as uint16_t that is 0xFFFF (65535).  After fread the context is
  // non-NULL and get_parent_id returns 65535 – a value that will never match
  // a real metric orderId, so the YAML layer correctly treats this metric as
  // a root.  This test documents that exact numeric contract.
  metric_desc_t src =
      make_metric("ROOT", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  const int expectedWrapped = static_cast<int>(
      static_cast<uint16_t>(METRIC_CONTEXT_NO_PARENT)); // (uint16_t)(-1) = 65535
  EXPECT_EQ(metric_context_get_parent_id(&dst), expectedWrapped);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

// ===========================================================================
// Metric hierarchy: order_id round-trip
// (order_id is written/read as uint16_t; valid range [0, 65534])
// ===========================================================================

TEST_F(MetricDescFmtTest, RoundTrip_OrderIdZeroIsPreserved) {
  metric_desc_t src =
      make_metric("CHILD", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);
  metric_context_set_orderId(&src, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(metric_context_get_orderId(&dst), 0);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
  if (src.context)
    free(src.context);
}

TEST_F(MetricDescFmtTest, RoundTrip_OrderIdPositiveIsPreserved) {
  metric_desc_t src =
      make_metric("CHILD", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);
  metric_context_set_orderId(&src, 7);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(metric_context_get_orderId(&dst), 7);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
  if (src.context)
    free(src.context);
}

// ===========================================================================
// Perf-event auxiliary info round-trip
// ===========================================================================

TEST_F(MetricDescFmtTest, RoundTrip_IsFrequencyMetricTrue) {
  metric_desc_t src = make_metric("PERF", "", "", "", MetricFlags_Ty_Raw,
                                  MetricFlags_ValTy_Incl, MetricFlags_ValFmt_Int, 0, 1,
                                  0, 1, /*is_frequency_metric=*/true, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_TRUE(dst.is_frequency_metric);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_IsFrequencyMetricFalse) {
  metric_desc_t src = make_metric("PERF", "", "", "", MetricFlags_Ty_Raw,
                                  MetricFlags_ValTy_Incl, MetricFlags_ValFmt_Int, 0, 1,
                                  0, 1, /*is_frequency_metric=*/false, false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_FALSE(dst.is_frequency_metric);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_IsMultiplexedTrue) {
  metric_desc_t src = make_metric("PERF", "", "", "", MetricFlags_Ty_Raw,
                                  MetricFlags_ValTy_Incl, MetricFlags_ValFmt_Int, 0, 1,
                                  0, 1, false, /*is_multiplexed=*/true, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_TRUE(dst.aux_info.is_multiplexed);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_IsMultiplexedFalse) {
  metric_desc_t src = make_metric("PERF", "", "", "", MetricFlags_Ty_Raw,
                                  MetricFlags_ValTy_Incl, MetricFlags_ValFmt_Int, 0, 1,
                                  0, 1, false, /*is_multiplexed=*/false, 0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_FALSE(dst.aux_info.is_multiplexed);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_ThresholdMeanIsPreserved) {
  const double threshold = 123456.789012345;
  metric_desc_t src =
      make_metric("PERF", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Real, 0, 1, 1, 1, false, true, threshold, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  // Transmitted as IEEE-754 big-endian double – no precision loss expected
  EXPECT_THAT(dst.aux_info.threshold_mean, DoubleNear(threshold, 1e-9));
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_ThresholdMeanZero) {
  metric_desc_t src = make_metric("PERF", "", "", "", MetricFlags_Ty_Raw,
                                  MetricFlags_ValTy_Incl, MetricFlags_ValFmt_Int, 0, 1,
                                  0, 1, false, false, /*threshold_mean=*/0.0, 0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_THAT(dst.aux_info.threshold_mean, DoubleNear(0.0, 1e-15));
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_NumSamplesIsPreserved) {
  const uint64_t samples = 987654321ULL;
  metric_desc_t src =
      make_metric("PERF", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, samples);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.aux_info.num_samples, samples);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_NumSamplesZero) {
  metric_desc_t src = make_metric("PERF", "", "", "", MetricFlags_Ty_Raw,
                                  MetricFlags_ValTy_Incl, MetricFlags_ValFmt_Int, 0, 1,
                                  0, 1, false, false, 0.0, /*num_samples=*/0);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.aux_info.num_samples, 0u);
  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

TEST_F(MetricDescFmtTest, RoundTrip_AllAuxInfoFieldsTogether) {
  metric_desc_t src =
      make_metric("PERF_FULL", "full perf metric", "sum(x)", "%d", MetricFlags_Ty_Raw,
                  MetricFlags_ValTy_Incl, MetricFlags_ValFmt_Int, 0, 1, 1, 500,
                  /*is_frequency_metric=*/true, /*is_multiplexed=*/true,
                  /*threshold_mean=*/3.14159265358979,
                  /*num_samples=*/42ULL);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_TRUE(dst.is_frequency_metric);
  EXPECT_TRUE(dst.aux_info.is_multiplexed);
  EXPECT_THAT(dst.aux_info.threshold_mean, DoubleNear(3.14159265358979, 1e-9));
  EXPECT_EQ(dst.aux_info.num_samples, 42u);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

// ===========================================================================
// Properties are NOT serialised
// ===========================================================================

TEST_F(MetricDescFmtTest, RoundTrip_PropertiesAlwaysZeroedOnRead) {
  // Even when the written descriptor has non-zero properties, fread must
  // always produce zero because the fields are not included in the stream.
  metric_desc_t src =
      make_metric("M", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);
  src.properties.time = 1;
  src.properties.cycles = 1;

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_EQ(dst.properties.time, 0u);
  EXPECT_EQ(dst.properties.cycles, 0u);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
}

// ===========================================================================
// Context pointer is always freshly created by fread
// ===========================================================================

TEST_F(MetricDescFmtTest, RoundTrip_FreadCreatesContextForHierarchyFields) {
  // After a successful fread the context must be non-NULL because
  // metric_context_set_dependency_type / metric_context_set_parent_by_id both
  // allocate a fresh metric_context_t unconditionally.
  metric_desc_t src =
      make_metric("M", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);
  metric_context_set_dependency_type(&src, METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT);
  metric_context_set_parent_by_id(&src, 2);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  EXPECT_THAT(dst.context, NotNull());

  hpcrun_fmt_metricDesc_free(&dst, test_free);
  if (src.context)
    free(src.context);
}

TEST_F(MetricDescFmtTest, RoundTrip_FreadContextIsNotTheSamePointerAsSrc) {
  // The context pointer written by fwrite must NOT be reused; fread must
  // allocate fresh storage.
  metric_desc_t src =
      make_metric("M", "", "", "", MetricFlags_Ty_Raw, MetricFlags_ValTy_Incl,
                  MetricFlags_ValFmt_Int, 0, 1, 0, 1, false, false, 0.0, 0);
  metric_context_set_parent_by_id(&src, 5);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  // fread resets context to NULL and then re-allocates; the pointer must differ
  EXPECT_NE(dst.context, src.context);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
  if (src.context)
    free(src.context);
}

// ===========================================================================
// Sequential multi-metric round-trip
// ===========================================================================

TEST_F(MetricDescFmtTest, RoundTrip_MultipleMetricsInSequence) {
  // Write three heterogeneous metrics back-to-back into one stream, read them
  // back in order, and verify each field independently.
  struct Case {
    const char* name;
    uint64_t period;
    int parent_id; // -1 → no context set
    metric_context_dependency_t dep;
    bool is_freq;
    double threshold;
  };

  const std::vector<Case> cases = {
      {"CYCLES", 1000, -1, METRIC_CONTEXT_DEPENDENCY_NONE, false, 0.0},
      {"INSTRUCTIONS", 2000, 0, METRIC_CONTEXT_DEPENDENCY_PERCENT_PARENT, false, 0.0},
      {"WALL_TIME", 3000, 1, METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT, true, 2.718},
  };

  TmpFile f;

  // ---- Write phase ----
  std::vector<metric_desc_t> srcs;
  for (const auto& c : cases) {
    metric_desc_t m = make_metric(c.name, "desc", "", "", MetricFlags_Ty_Raw,
                                  MetricFlags_ValTy_Incl, MetricFlags_ValFmt_Int, 0, 1,
                                  0, c.period, c.is_freq, false, c.threshold, 0);
    if (c.parent_id >= 0)
      metric_context_set_parent_by_id(&m, c.parent_id);
    metric_context_set_dependency_type(&m, c.dep);
    ASSERT_EQ(hpcrun_fmt_metricDesc_fwrite(&m, f.fp), HPCFMT_OK)
        << "fwrite failed for " << c.name;
    srcs.push_back(m);
  }

  f.rewind_to_start();

  // ---- Read phase ----
  for (std::size_t i = 0; i < cases.size(); ++i) {
    metric_desc_t dst{};
    ASSERT_EQ(hpcrun_fmt_metricDesc_fread(&dst, f.fp, 0.0, test_alloc), HPCFMT_OK)
        << "fread failed at index " << i;

    EXPECT_STREQ(dst.name, cases[i].name) << "name mismatch at index " << i;
    EXPECT_EQ(dst.period, cases[i].period) << "period mismatch at index " << i;
    EXPECT_EQ(metric_context_get_dependency_type(&dst), cases[i].dep)
        << "dependency_type mismatch at index " << i;
    EXPECT_EQ(dst.is_frequency_metric, cases[i].is_freq)
        << "is_frequency_metric mismatch at index " << i;
    EXPECT_THAT(dst.aux_info.threshold_mean, DoubleNear(cases[i].threshold, 1e-9))
        << "threshold_mean mismatch at index " << i;
    if (cases[i].parent_id >= 0) {
      EXPECT_EQ(metric_context_get_parent_id(&dst), cases[i].parent_id)
          << "parent_id mismatch at index " << i;
    }

    hpcrun_fmt_metricDesc_free(&dst, test_free);
  }

  for (auto& s : srcs)
    if (s.context)
      free(s.context);
}

// ===========================================================================
// Full field round-trip: every field written and read back simultaneously
// ===========================================================================

TEST_F(MetricDescFmtTest, RoundTrip_AllFieldsTogether) {
  const char* name = "WALL_TIME";
  const char* description = "Wall-clock elapsed time";
  const char* formula = "sum(walltime)";
  const char* format = "%.6f";

  metric_desc_t src =
      make_metric(name, description, formula, format, MetricFlags_Ty_Final,
                  MetricFlags_ValTy_Incl, MetricFlags_ValFmt_Real,
                  /*partner=*/5, /*show=*/1, /*showPercent=*/1,
                  /*period=*/1000000ULL,
                  /*is_frequency_metric=*/true,
                  /*is_multiplexed=*/false,
                  /*threshold_mean=*/2.718281828459045,
                  /*num_samples=*/100000ULL);

  metric_context_set_parent_by_id(&src, 2);
  metric_context_set_dependency_type(&src, METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT);

  TmpFile f;
  metric_desc_t dst{};
  ASSERT_EQ(roundTrip(&src, &dst, f), HPCFMT_OK);

  // ---- Strings ----
  EXPECT_STREQ(dst.name, name);
  EXPECT_STREQ(dst.description, description);
  EXPECT_STREQ(dst.formula, formula);
  EXPECT_STREQ(dst.format, format);

  // ---- Flags ----
  EXPECT_EQ(dst.flags.fields.ty, MetricFlags_Ty_Final);
  EXPECT_EQ(dst.flags.fields.valTy, MetricFlags_ValTy_Incl);
  EXPECT_EQ(dst.flags.fields.valFmt, MetricFlags_ValFmt_Real);
  EXPECT_EQ(dst.flags.fields.partner, 5u);
  EXPECT_EQ(dst.flags.fields.show, 1u);
  EXPECT_EQ(dst.flags.fields.showPercent, 1u);

  // ---- Period ----
  EXPECT_EQ(dst.period, 1000000ULL);

  // ---- Hierarchy ----
  EXPECT_EQ(metric_context_get_parent_id(&dst), 2);
  EXPECT_EQ(metric_context_get_dependency_type(&dst),
            METRIC_CONTEXT_DEPENDENCY_RELATIVE_PARENT);

  // ---- Perf-event info ----
  EXPECT_TRUE(dst.is_frequency_metric);
  EXPECT_FALSE(dst.aux_info.is_multiplexed);
  EXPECT_THAT(dst.aux_info.threshold_mean, DoubleNear(2.718281828459045, 1e-9));
  EXPECT_EQ(dst.aux_info.num_samples, 100000ULL);

  // ---- Properties: NOT serialised, must be zero ----
  EXPECT_EQ(dst.properties.time, 0u);
  EXPECT_EQ(dst.properties.cycles, 0u);

  hpcrun_fmt_metricDesc_free(&dst, test_free);
  if (src.context)
    free(src.context);
}
