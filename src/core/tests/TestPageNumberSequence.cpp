// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "../filters/page_number/SequenceAnalyzer.h"

#include <catch2/catch_test_macros.hpp>

namespace {

using page_number::PageObservation;
using page_number::WarningKind;

bool hasWarning(const std::vector<page_number::PageWarning>& warnings,
                const std::size_t pageIndex,
                const WarningKind kind) {
  for (const page_number::PageWarning& warning : warnings) {
    if (warning.pageIndex == pageIndex && warning.kind == kind) {
      return true;
    }
  }
  return false;
}

PageObservation recognized(const QString& number, const double confidence = 90.0, const double baseline = 0.5) {
  return {number, confidence, QString(), false, false, baseline};
}

}  // namespace

TEST_CASE("PageNumberSequenceTestSuite / identify gaps duplicates and out of order values") {
  const std::vector<PageObservation> pages{recognized("1"), recognized("2"), recognized("4"), recognized("4"),
                                           recognized("3")};

  const auto warnings = page_number::SequenceAnalyzer::analyze(pages);

  CHECK(hasWarning(warnings, 2, WarningKind::Gap));
  CHECK(hasWarning(warnings, 3, WarningKind::Duplicate));
  CHECK(hasWarning(warnings, 4, WarningKind::OutOfOrder));
}

TEST_CASE("PageNumberSequenceTestSuite / count missing numbers in a sequence gap") {
  const std::vector<PageObservation> pages{recognized("1"), recognized("4")};

  const auto warnings = page_number::SequenceAnalyzer::analyze(pages);

  for (const page_number::PageWarning& warning : warnings) {
    if (warning.pageIndex == 1 && warning.kind == WarningKind::Gap) {
      CHECK(warning.missingNumberCount == 2);
      return;
    }
  }
  FAIL("Expected a sequence gap warning");
}

TEST_CASE("PageNumberSequenceTestSuite / suggest a section boundary on a reset to one") {
  const std::vector<PageObservation> pages{recognized("23"), recognized("1"), recognized("2")};

  const auto warnings = page_number::SequenceAnalyzer::analyze(pages);

  CHECK(hasWarning(warnings, 1, WarningKind::SuggestedSectionStart));
  CHECK_FALSE(hasWarning(warnings, 1, WarningKind::OutOfOrder));
  CHECK_FALSE(hasWarning(warnings, 2, WarningKind::Gap));
}

TEST_CASE("PageNumberSequenceTestSuite / ignore low-confidence values for sequence comparisons") {
  const std::vector<PageObservation> pages{recognized("4"), recognized("9", 12.0), recognized("5")};

  const auto warnings = page_number::SequenceAnalyzer::analyze(pages);

  CHECK(hasWarning(warnings, 1, WarningKind::LowConfidence));
  CHECK_FALSE(hasWarning(warnings, 2, WarningKind::Gap));
  CHECK_FALSE(hasWarning(warnings, 2, WarningKind::OutOfOrder));
}

TEST_CASE("PageNumberSequenceTestSuite / compare OCR numbers when confidence is unavailable") {
  const std::vector<PageObservation> pages{recognized("4"), recognized("6", -1.0), recognized("7")};

  const auto warnings = page_number::SequenceAnalyzer::analyze(pages);

  CHECK(hasWarning(warnings, 1, WarningKind::Gap));
  CHECK_FALSE(hasWarning(warnings, 1, WarningKind::LowConfidence));
  CHECK_FALSE(hasWarning(warnings, 2, WarningKind::Gap));
}

TEST_CASE("PageNumberSequenceTestSuite / skip intentionally unnumbered pages without resetting sequence") {
  std::vector<PageObservation> pages{recognized("4"), recognized(""), recognized("5")};
  pages[1].confirmedNoNumber = true;

  const auto warnings = page_number::SequenceAnalyzer::analyze(pages);

  CHECK_FALSE(hasWarning(warnings, 1, WarningKind::NoNumber));
  CHECK_FALSE(hasWarning(warnings, 2, WarningKind::Gap));
}

TEST_CASE("PageNumberSequenceTestSuite / compare every recognized page number in sequence") {
  std::vector<PageObservation> pages{recognized("7"), recognized("9123"), recognized("8")};

  const auto warnings = page_number::SequenceAnalyzer::analyze(pages);

  CHECK(hasWarning(warnings, 1, WarningKind::Gap));
  CHECK(hasWarning(warnings, 2, WarningKind::OutOfOrder));
}

TEST_CASE("PageNumberSequenceTestSuite / detect baseline outliers and honor manual overrides") {
  std::vector<PageObservation> pages{recognized("1", 90.0, 0.5), recognized("2", 90.0, 0.5),
                                     recognized("99", 10.0, 0.8), recognized("4", 90.0, 0.5)};
  pages[2].manualNumber = "3";

  const auto warnings = page_number::SequenceAnalyzer::analyze(pages);

  CHECK_FALSE(hasWarning(warnings, 2, WarningKind::LowConfidence));
  CHECK(hasWarning(warnings, 2, WarningKind::BaselineOutlier));
  CHECK_FALSE(hasWarning(warnings, 2, WarningKind::OutOfOrder));
}

TEST_CASE("PageNumberSequenceTestSuite / compare unambiguous Roman and alphabetic sequences") {
  const std::vector<PageObservation> pages{recognized("i"), recognized("ii"), recognized("iv"), recognized("A"),
                                           recognized("B"), recognized("D"),  recognized("1"),  recognized("2")};
  const auto warnings = page_number::SequenceAnalyzer::analyze(pages);
  CHECK(hasWarning(warnings, 2, WarningKind::Gap));
  CHECK(hasWarning(warnings, 5, WarningKind::Gap));
  CHECK_FALSE(hasWarning(warnings, 3, WarningKind::OutOfOrder));
  CHECK_FALSE(hasWarning(warnings, 6, WarningKind::SuggestedSectionStart));
}

TEST_CASE("PageNumberSequenceTestSuite / do not guess ambiguous or unsupported labels") {
  const std::vector<PageObservation> pages{recognized("I"), recognized("V"), recognized("12a"), recognized("1")};
  const auto warnings = page_number::SequenceAnalyzer::analyze(pages);
  CHECK_FALSE(hasWarning(warnings, 1, WarningKind::Gap));
  CHECK_FALSE(hasWarning(warnings, 2, WarningKind::NoNumber));
  CHECK_FALSE(hasWarning(warnings, 3, WarningKind::SuggestedSectionStart));
}

TEST_CASE("PageNumberSequenceTestSuite / use context and reset when numbering type changes") {
  const std::vector<PageObservation> pages{recognized("A"),  recognized("B"),   recognized("C"), recognized("I"),
                                           recognized("ii"), recognized("iii"), recognized("v"), recognized("A")};
  const auto warnings = page_number::SequenceAnalyzer::analyze(pages);
  CHECK(hasWarning(warnings, 3, WarningKind::Gap));
  CHECK_FALSE(hasWarning(warnings, 4, WarningKind::OutOfOrder));
  CHECK_FALSE(hasWarning(warnings, 7, WarningKind::OutOfOrder));
  CHECK_FALSE(hasWarning(warnings, 7, WarningKind::SuggestedSectionStart));
}

TEST_CASE("PageNumberSequenceTestSuite / compare Unicode decimal digits") {
  const std::vector<PageObservation> pages{recognized(QString::fromUtf8("١")), recognized(QString::fromUtf8("٣"))};
  CHECK(hasWarning(page_number::SequenceAnalyzer::analyze(pages), 1, WarningKind::Gap));
}

TEST_CASE("PageNumberSequenceTestSuite / ignore stale OCR bounds in baseline checks") {
  std::vector<PageObservation> pages{recognized("1", 90.0, 0.5), recognized("2", 90.0, 0.5), recognized("3", -1.0, 0.0),
                                     recognized("4", 90.0, 0.5)};
  pages[2].baselineReliable = false;
  CHECK_FALSE(hasWarning(page_number::SequenceAnalyzer::analyze(pages), 2, WarningKind::BaselineOutlier));
}
