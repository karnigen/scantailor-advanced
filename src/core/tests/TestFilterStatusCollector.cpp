// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "FilterStatusCollector.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("Filter status propagates blocked upstream work", "[filter-status]") {
  const PageId page;
  FilterStatusCollector statuses;

  statuses.record(FilterStatusCollector::Stage::FixOrientation, page, FilterStatusCollector::Level::Ready);
  statuses.record(FilterStatusCollector::Stage::PageSplit, page, FilterStatusCollector::Level::Attention,
                  QStringLiteral("Missing split parameters."), true);
  statuses.finishCacheDrivenPage(page);

  const auto summaries = statuses.summaries();
  REQUIRE(summaries[static_cast<std::size_t>(FilterStatusCollector::Stage::FixOrientation)].level
          == FilterStatusCollector::Level::Ready);
  REQUIRE(summaries[static_cast<std::size_t>(FilterStatusCollector::Stage::PageSplit)].attentionPages == 1);
  REQUIRE(summaries[static_cast<std::size_t>(FilterStatusCollector::Stage::Deskew)].attentionPages == 1);
  REQUIRE(summaries[static_cast<std::size_t>(FilterStatusCollector::Stage::Output)].attentionPages == 1);
  REQUIRE(summaries[static_cast<std::size_t>(FilterStatusCollector::Stage::PageNumber)].attentionPages == 1);
  REQUIRE(summaries[static_cast<std::size_t>(FilterStatusCollector::Stage::DocumentOcr)].attentionPages == 1);
}

TEST_CASE("Filter status keeps the most severe page state", "[filter-status]") {
  const PageId page;
  FilterStatusCollector statuses;
  statuses.record(FilterStatusCollector::Stage::DocumentOcr, page, FilterStatusCollector::Level::Attention,
                  QStringLiteral("Text needs confirmation."));
  statuses.record(FilterStatusCollector::Stage::DocumentOcr, page, FilterStatusCollector::Level::Error,
                  QStringLiteral("OCR failed."));

  const auto summary = statuses.summaries()[static_cast<std::size_t>(FilterStatusCollector::Stage::DocumentOcr)];
  REQUIRE(summary.level == FilterStatusCollector::Level::Error);
  REQUIRE(summary.totalPages == 1);
  REQUIRE(summary.errorPages == 1);
  REQUIRE(summary.attentionPages == 0);
}
