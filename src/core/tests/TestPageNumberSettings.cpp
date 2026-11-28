// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "../filters/page_number/Settings.h"

#include <catch2/catch_test_macros.hpp>

#include "PageInfo.h"
#include "PageSequence.h"

#include <filesystem>

TEST_CASE("PageNumberSettingsTestSuite / validate regions and invalidate OCR configuration") {
  page_number::Settings settings;
  const std::uint64_t initialRevision = settings.configurationRevision();

  CHECK_FALSE(settings.setRegions({QRectF(0.9, 0.1, 0.2, 0.2)}));
  CHECK(settings.configurationRevision() == initialRevision);
  CHECK(settings.setRegions({}));
  CHECK(settings.configurationRevision() == initialRevision + 1);
}

TEST_CASE("PageNumberSettingsTestSuite / validate language arguments and preserve installed language choices") {
  page_number::Settings settings;

  CHECK(settings.language() == "eng");
  CHECK(settings.setLanguage("eng+deu"));
  CHECK(settings.language() == "eng+deu");
  CHECK_FALSE(settings.setLanguage("-l;invalid"));
  CHECK(settings.language() == "eng+deu");
}

TEST_CASE("PageNumberSettingsTestSuite / keep manual and unnumbered confirmations consistent") {
  page_number::Settings settings;
  const PageId pageId;

  CHECK(settings.setManualNumber(pageId, "17"));
  CHECK(settings.pageResult(pageId).manualNumber == "17");
  settings.setConfirmedNoNumber(pageId, true);
  CHECK(settings.pageResult(pageId).manualNumber.isEmpty());
  CHECK(settings.pageResult(pageId).confirmedNoNumber);
  CHECK(settings.setManualNumber(pageId, "18"));
  CHECK_FALSE(settings.pageResult(pageId).confirmedNoNumber);
  settings.setConfirmedSectionStart(pageId, true);
  CHECK(settings.pageResult(pageId).confirmedSectionStart);
}

TEST_CASE("PageNumberSettingsTestSuite / display manual or current OCR number on thumbnails") {
  page_number::Settings settings;
  const PageId pageId;

  CHECK(settings.displayNumberForPage(pageId).isEmpty());
  const std::uint64_t initialRevision = settings.configurationRevision();
  settings.setOcrResult(pageId, "12", 86.0, QRectF(), QString(), initialRevision);
  CHECK(settings.displayNumberForPage(pageId) == "12");

  CHECK(settings.setManualNumber(pageId, "13"));
  CHECK(settings.displayNumberForPage(pageId) == "13");
  settings.setConfirmedNoNumber(pageId, true);
  CHECK(settings.displayNumberForPage(pageId).isEmpty());

  settings.setConfirmedNoNumber(pageId, false);
  settings.setLanguage(QStringLiteral("ces"));
  settings.setOcrResult(pageId, "12", 86.0, QRectF(), QString(), initialRevision);
  CHECK(settings.displayNumberForPage(pageId).isEmpty());
  settings.setOcrResult(pageId, "14", 91.0, QRectF(), QString(), settings.configurationRevision());
  CHECK(settings.displayNumberForPage(pageId) == "14");
}

TEST_CASE("PageNumberSettingsTestSuite / apply region overrides only within confirmed sections") {
  const PageId first(ImageId(std::filesystem::path("first.tif")));
  const PageId sectionStart(ImageId(std::filesystem::path("section.tif")));
  const PageId nextSection(ImageId(std::filesystem::path("next-section.tif")));
  PageSequence pages;
  pages.append(PageInfo(first, ImageMetadata(), 1, false, false));
  pages.append(PageInfo(sectionStart, ImageMetadata(), 1, false, false));
  pages.append(PageInfo(nextSection, ImageMetadata(), 1, false, false));

  page_number::Settings settings;
  const std::vector<QRectF> sectionRegions{QRectF(0.1, 0.1, 0.2, 0.1), QRectF(0.6, 0.1, 0.2, 0.1)};
  settings.setConfirmedSectionStart(sectionStart, true);

  CHECK(settings.setRegionsForPage(sectionStart, pages, sectionRegions));
  CHECK(settings.regionsForPage(first, pages) != sectionRegions);
  CHECK(settings.regionsForPage(sectionStart, pages) == sectionRegions);
  CHECK(settings.regionsForPage(nextSection, pages) == sectionRegions);

  settings.setConfirmedSectionStart(nextSection, true);
  CHECK(settings.regionsForPage(nextSection, pages) != sectionRegions);
}
