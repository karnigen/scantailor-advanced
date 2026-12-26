// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "../filters/page_layout/CacheDrivenTask.h"
#include "../filters/page_layout/Params.h"
#include "../filters/page_layout/Settings.h"

#include <Dpi.h>
#include <FilterStatusCollector.h>
#include <ImageId.h>
#include <ImageTransformation.h>
#include <PageId.h>
#include <PageInfo.h>

#include <QRectF>
#include <QSizeF>
#include <catch2/catch_test_macros.hpp>
#include <memory>

TEST_CASE("PageLayoutCacheDrivenTaskTestSuite / preview geometry does not overwrite worker settings") {
  const auto settings = std::make_shared<page_layout::Settings>();
  const PageId pageId(ImageId("/page.tif", 0), PageId::SINGLE_PAGE);
  const QRectF workerPageRect(0.0, 0.0, 200.0, 300.0);
  const QRectF workerContentRect(20.0, 30.0, 160.0, 250.0);
  const QSizeF workerContentSize(160.0, 250.0);
  settings->setPageParams(pageId, page_layout::Params(Margins(5.0, 5.0, 5.0, 5.0), workerPageRect, workerContentRect,
                                                      workerContentSize, page_layout::Alignment(), false));

  PageInfo pageInfo;
  pageInfo.setId(pageId);
  const ImageTransformation xform(QRectF(0.0, 0.0, 100.0, 100.0), Dpi(300, 300));
  page_layout::CacheDrivenTask task(nullptr, settings);
  task.process(pageInfo, nullptr, xform, QRectF(0.0, 0.0, 120.0, 120.0), QRectF(15.0, 15.0, 90.0, 90.0));

  const std::unique_ptr<page_layout::Params> currentParams = settings->getPageParams(pageId);
  REQUIRE(currentParams);
  CHECK(currentParams->pageRect() == workerPageRect);
  CHECK(currentParams->contentRect() == workerContentRect);
  CHECK(currentParams->contentSizeMM() == workerContentSize);
}

TEST_CASE("PageLayoutCacheDrivenTaskTestSuite / placement warning appears in stage status") {
  const auto settings = std::make_shared<page_layout::Settings>();
  const PageId pageId(ImageId("/warning.tif", 0), PageId::SINGLE_PAGE);
  const QRectF pageRect(0, 0, 200, 200);
  const QRectF contentRect(30, 30, 100, 100);
  settings->setPageParams(pageId, page_layout::Params(Margins(0, 0, 0, 0), pageRect, contentRect, QSizeF(10, 10),
                                                      page_layout::Alignment(), false, true, QSizeF(20, 20), true));
  PageInfo pageInfo;
  pageInfo.setId(pageId);
  const ImageTransformation xform(QRectF(0, 0, 200, 200), Dpi(254, 254));
  FilterStatusCollector collector;
  page_layout::CacheDrivenTask task(nullptr, settings);
  task.process(pageInfo, &collector, xform, pageRect, contentRect, true);
  const auto summaries = collector.summaries();
  const auto& status = summaries[static_cast<std::size_t>(FilterStatusCollector::Stage::Margins)];
  CHECK(status.level == FilterStatusCollector::Level::Attention);
  CHECK(
      status.reasons.count(filterStatusText("The previous content position could not be preserved. Check the margins."))
      == 1);
}
