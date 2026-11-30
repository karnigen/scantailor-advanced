// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "../filters/page_number/RegionCoordinates.h"

#include <catch2/catch_approx.hpp>
#include "../filters/page_number/Settings.h"

#include <catch2/catch_test_macros.hpp>

#include "PageInfo.h"
#include "PageSequence.h"

#include <filesystem>

TEST_CASE("PageNumberSettingsTestSuite / validate regions and invalidate OCR configuration") {
  page_number::Settings settings;
  const std::uint64_t initialRevision = settings.configurationRevision();

  CHECK_FALSE(settings.setDefaultRegion(QRectF(0.9, 0.1, 0.2, 0.2)));
  CHECK(settings.configurationRevision() == initialRevision);
  CHECK(settings.setDefaultRegion(QRectF(0.1, 0.1, 0.2, 0.2)));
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

TEST_CASE("PageNumberSettingsTestSuite / run OCR only when enabled, requested, or needed by batch") {
  page_number::Settings settings;
  const PageId pageId(ImageId(std::filesystem::path("ocr-policy.tif")));
  const std::uint64_t configurationRevision = settings.configurationRevision();
  const std::uint64_t regionRevision = settings.regionRevision(pageId);

  CHECK_FALSE(settings.automaticRecognitionEnabled());
  CHECK_FALSE(settings.shouldRunOcr(pageId, configurationRevision, regionRevision, false));
  CHECK(settings.shouldRunOcr(pageId, configurationRevision, regionRevision, true));

  settings.setAutomaticRecognitionEnabled(true);
  CHECK(settings.shouldRunOcr(pageId, configurationRevision, regionRevision, false));
  settings.setOcrResult(pageId, QStringLiteral("12"), -1.0, QRectF(), QString(), configurationRevision, regionRevision);
  CHECK_FALSE(settings.shouldRunOcr(pageId, configurationRevision, regionRevision, false));
  CHECK_FALSE(settings.shouldRunOcr(pageId, configurationRevision, regionRevision, true));

  settings.requestRecognition(pageId);
  CHECK(settings.shouldRunOcr(pageId, configurationRevision, regionRevision, false));
  settings.clearRecognitionRequest(pageId);
  CHECK_FALSE(settings.shouldRunOcr(pageId, configurationRevision, regionRevision, false));
  CHECK(settings.shouldRunOcr(pageId, configurationRevision + 1, regionRevision, true));
}

TEST_CASE("PageNumberSettingsTestSuite / invalidate results when OCR configuration changes") {
  page_number::Settings settings;
  const PageId pageId(ImageId(std::filesystem::path("ocr-configuration.tif")));
  const auto revision = settings.configurationRevision();
  settings.setOcrResult(pageId, "12", 90.0, QRectF(), QString(), revision, settings.regionRevision(pageId));
  CHECK_FALSE(settings.shouldRunOcr(pageId, revision, settings.regionRevision(pageId), true));
  settings.invalidateOcrConfiguration();
  CHECK(settings.shouldRunOcr(pageId, settings.configurationRevision(), settings.regionRevision(pageId), true));
}

TEST_CASE("PageNumberSettingsTestSuite / skip confirmed unnumbered pages and reject late OCR results") {
  page_number::Settings settings;
  const PageId pageId(ImageId(std::filesystem::path("unnumbered-page.tif")));
  const auto revision = settings.configurationRevision();
  const auto regionRevision = settings.regionRevision(pageId);
  settings.setOcrResult(pageId, "old", 90.0, QRectF(), "old error", revision, regionRevision);
  settings.setAutomaticRecognitionEnabled(true);
  settings.requestRecognition(pageId);
  settings.setConfirmedNoNumber(pageId, true);

  CHECK_FALSE(settings.shouldRunOcr(pageId, revision, regionRevision, false));
  CHECK_FALSE(settings.shouldRunOcr(pageId, revision, regionRevision, true));
  settings.requestRecognition(pageId);
  CHECK_FALSE(settings.shouldRunOcr(pageId, revision, regionRevision, false));
  settings.setOcrResult(pageId, "late", 100.0, QRectF(), QString(), revision, regionRevision);
  CHECK(settings.pageResult(pageId).recognizedNumber == "old");
  CHECK(settings.pageResult(pageId).errorMessage == "old error");

  settings.setAutomaticRecognitionEnabled(false);
  settings.setConfirmedNoNumber(pageId, false);
  CHECK_FALSE(settings.shouldRunOcr(pageId, revision, regionRevision, false));
  settings.requestRecognition(pageId);
  CHECK(settings.shouldRunOcr(pageId, revision, regionRevision, false));
}

TEST_CASE("PageNumberSettingsTestSuite / select Ollama or Tesseract and persist supported Qwen models") {
  page_number::Settings settings;
  const std::uint64_t initialRevision = settings.configurationRevision();

  CHECK(settings.ocrBackend() == page_number::OcrBackend::Ollama);
  CHECK(settings.ollamaModel() == "qwen3-vl:4b");
  CHECK(settings.setOcrBackend(page_number::OcrBackend::Tesseract));
  CHECK(settings.configurationRevision() == initialRevision + 1);
  CHECK(settings.setOllamaModel("qwen3-vl:2b"));
  CHECK(settings.ollamaModel() == "qwen3-vl:2b");
  CHECK(settings.setOllamaModel("qwen3-vl:8b"));
  CHECK(settings.ollamaModel() == "qwen3-vl:8b");
  CHECK_FALSE(settings.setOllamaModel("qwen3 vl:8b"));

  const std::uint64_t revisionBeforeEndpointChange = settings.configurationRevision();
  CHECK(settings.setOllamaEndpoint("127.0.0.2", 11435));
  CHECK(settings.configurationRevision() > revisionBeforeEndpointChange);
  const std::uint64_t revisionAfterEndpointChange = settings.configurationRevision();
  CHECK(settings.setOllamaEndpoint("127.0.0.2", 11435));
  CHECK(settings.configurationRevision() == revisionAfterEndpointChange);
  CHECK_FALSE(settings.setOllamaEndpoint("bad host", 11435));
}

TEST_CASE("PageNumberSettingsTestSuite / clear resets settings without re-locking the mutex") {
  const PageId pageId(ImageId(std::filesystem::path("clear-settings.tif")));
  page_number::Settings settings;
  CHECK(settings.setLanguage("deu"));
  CHECK(settings.setRegionForPage(pageId, QRectF(0.1, 0.1, 0.2, 0.1)));

  settings.clear();

  CHECK(settings.language() == "eng");
  CHECK(settings.defaultRegion() == QRectF(0.25, 0.035, 0.5, 0.05));
  CHECK(settings.regionRevision(pageId) == 0);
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
  CHECK(settings.setManualNumber(pageId, "19"));
  CHECK(settings.pageResult(pageId).manualNumber == "19");
  settings.setConfirmedSectionStart(pageId, true);
  CHECK(settings.pageResult(pageId).confirmedSectionStart);
}

TEST_CASE("PageNumberSettingsTestSuite / protect confirmed OCR candidates through changes and late results") {
  page_number::Settings settings;
  const PageId pageId(ImageId(std::filesystem::path("confirmed-page.tif")));
  const auto revision = settings.configurationRevision();
  settings.setOcrResult(pageId, "iv", 12.0, QRectF(0.1, 0.1, 0.1, 0.1), QString(), revision);
  REQUIRE(settings.setRegionForPage(pageId, QRectF(0.2, 0.2, 0.1, 0.1)));
  REQUIRE(settings.setNumberConfirmed(pageId, true));
  CHECK(settings.displayNumberForPage(pageId) == "iv");
  CHECK_FALSE(settings.thumbnailNumbers({pageId}).at(pageId).warning);
  settings.setLanguage("ces");
  settings.setAutomaticRecognitionEnabled(true);
  settings.requestRecognition(pageId);
  CHECK_FALSE(settings.shouldRunOcr(pageId, settings.configurationRevision(), settings.regionRevision(pageId), false));
  CHECK_FALSE(settings.shouldRunOcr(pageId, settings.configurationRevision(), settings.regionRevision(pageId), true));
  settings.setOcrResult(pageId, "99", 90.0, QRectF(), QString(), settings.configurationRevision(),
                        settings.regionRevision(pageId));
  CHECK(settings.pageResult(pageId).recognizedNumber == "iv");
  REQUIRE(settings.setNumberConfirmed(pageId, false));
  CHECK(settings.shouldRunOcr(pageId, settings.configurationRevision(), settings.regionRevision(pageId), true));
}

TEST_CASE("PageNumberSettingsTestSuite / validate and confirm manual Unicode labels") {
  page_number::Settings settings;
  const PageId pageId(ImageId(std::filesystem::path("manual-label.tif")));
  CHECK_FALSE(settings.setNumberConfirmed(pageId, true));
  REQUIRE(settings.setManualNumber(pageId, QString::fromUtf8("١٢")));
  CHECK(settings.pageResult(pageId).confirmedNumber);
  CHECK_FALSE(settings.setManualNumber(pageId, "bad label"));
  CHECK(settings.pageResult(pageId).manualNumber == QString::fromUtf8("١٢"));
  REQUIRE(settings.setNumberConfirmed(pageId, false));
  CHECK_FALSE(settings.pageResult(pageId).confirmedNumber);
  REQUIRE(settings.setManualNumber(pageId, "12a"));
  CHECK(settings.pageResult(pageId).confirmedNumber);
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

TEST_CASE("PageNumberSettingsTestSuite / distinguish OCR and confirmed manual thumbnail numbers") {
  const std::vector<PageId> pages{PageId(ImageId(std::filesystem::path("ocr-page.tif"))),
                                  PageId(ImageId(std::filesystem::path("manual-page.tif")))};
  page_number::Settings settings;
  const std::uint64_t revision = settings.configurationRevision();
  settings.setOcrResult(pages[0], "12", 86.0, QRectF(), QString(), revision);
  CHECK(settings.setManualNumber(pages[1], "13"));

  const auto numbers = settings.thumbnailNumbers(pages);

  CHECK(numbers.at(pages[0]).text == "12");
  CHECK(numbers.at(pages[0]).state == page_number::ThumbnailState::CurrentOcr);
  CHECK(numbers.at(pages[1]).text == "13");
  CHECK(numbers.at(pages[1]).state == page_number::ThumbnailState::Confirmed);
}

TEST_CASE("PageNumberSettingsTestSuite / distinguish thumbnail states from warnings") {
  using page_number::ThumbnailState;
  const PageId pageId(ImageId(std::filesystem::path("thumbnail-status.tif")));
  page_number::Settings settings;
  auto thumbnail = [&]() { return settings.thumbnailNumbers({pageId}).at(pageId); };

  CHECK(thumbnail().text == "?");
  CHECK(thumbnail().state == ThumbnailState::NoOcr);
  CHECK_FALSE(thumbnail().warning);

  settings.setOcrResult(pageId, "iv", 12.0, QRectF(), QString(), settings.configurationRevision());
  CHECK(thumbnail().state == ThumbnailState::CurrentOcr);
  CHECK(thumbnail().warning);
  settings.setOcrResult(pageId, "iv", 90.0, QRectF(), QString(), settings.configurationRevision());
  CHECK(thumbnail().state == ThumbnailState::CurrentOcr);
  CHECK_FALSE(thumbnail().warning);
  REQUIRE(settings.setRegionForPage(pageId, QRectF(0.2, 0.2, 0.1, 0.1)));
  CHECK(thumbnail().state == ThumbnailState::StaleOcr);
  CHECK_FALSE(thumbnail().warning);
  REQUIRE(settings.setNumberConfirmed(pageId, true));
  CHECK(thumbnail().state == ThumbnailState::Confirmed);
  CHECK_FALSE(thumbnail().warning);

  REQUIRE(settings.setManualNumber(pageId, QString::fromUtf8("١٢")));
  CHECK(thumbnail().state == ThumbnailState::Confirmed);
  REQUIRE(settings.setNumberConfirmed(pageId, false));
  CHECK(thumbnail().state == ThumbnailState::Manual);

  settings.setConfirmedNoNumber(pageId, true);
  CHECK(thumbnail().state == ThumbnailState::NoNumber);
  CHECK(thumbnail().text == "-");
  CHECK_FALSE(thumbnail().warning);
}

TEST_CASE("PageNumberSettingsTestSuite / retain OCR and sequence warnings independently of thumbnail state") {
  using page_number::ThumbnailState;
  const std::vector<PageId> pages{PageId(ImageId(std::filesystem::path("warning-one.tif"))),
                                  PageId(ImageId(std::filesystem::path("warning-four.tif"))),
                                  PageId(ImageId(std::filesystem::path("warning-error.tif"))),
                                  PageId(ImageId(std::filesystem::path("warning-empty.tif")))};
  page_number::Settings settings;
  const auto revision = settings.configurationRevision();
  settings.setOcrResult(pages[0], "1", 90.0, QRectF(), QString(), revision);
  settings.setOcrResult(pages[1], "4", 90.0, QRectF(), QString(), revision);
  REQUIRE(settings.setNumberConfirmed(pages[1], true));
  settings.setOcrResult(pages[2], QString(), -1.0, QRectF(), "OCR error", revision);
  settings.setOcrResult(pages[3], QString(), -1.0, QRectF(), QString(), revision);

  const auto numbers = settings.thumbnailNumbers(pages);
  CHECK(numbers.at(pages[1]).state == ThumbnailState::Confirmed);
  CHECK(numbers.at(pages[1]).warning);
  CHECK(numbers.at(pages[2]).state == ThumbnailState::NoOcr);
  CHECK(numbers.at(pages[2]).warning);
  CHECK(numbers.at(pages[3]).state == ThumbnailState::NoOcr);
  CHECK(numbers.at(pages[3]).warning);
}

TEST_CASE("PageNumberSettingsTestSuite / flag sequence gaps and suppress an intentional section boundary") {
  const std::vector<PageId> pages{
      PageId(ImageId(std::filesystem::path("one.tif"))), PageId(ImageId(std::filesystem::path("two.tif"))),
      PageId(ImageId(std::filesystem::path("four.tif"))), PageId(ImageId(std::filesystem::path("five.tif")))};
  page_number::Settings settings;
  std::uint64_t revision = settings.configurationRevision();
  settings.setOcrResult(pages[0], "1", 90.0, QRectF(), QString(), revision);
  settings.setOcrResult(pages[1], "2", 90.0, QRectF(), QString(), revision);
  settings.setOcrResult(pages[2], "4", 90.0, QRectF(), QString(), revision);
  settings.setOcrResult(pages[3], "5", 90.0, QRectF(), QString(), revision);

  auto numbers = settings.thumbnailNumbers(pages);
  CHECK_FALSE(numbers.at(pages[1]).warning);
  CHECK(numbers.at(pages[2]).warning);
  CHECK_FALSE(numbers.at(pages[3]).warning);

  settings.setConfirmedSectionStart(pages[2], true);
  revision = settings.configurationRevision();
  settings.setOcrResult(pages[0], "1", 90.0, QRectF(), QString(), revision);
  settings.setOcrResult(pages[1], "2", 90.0, QRectF(), QString(), revision);
  settings.setOcrResult(pages[2], "4", 90.0, QRectF(), QString(), revision);
  settings.setOcrResult(pages[3], "5", 90.0, QRectF(), QString(), revision);

  numbers = settings.thumbnailNumbers(pages);
  CHECK_FALSE(numbers.at(pages[2]).warning);
  CHECK_FALSE(numbers.at(pages[3]).warning);
}

TEST_CASE("PageNumberSettingsTestSuite / store one independent region per page") {
  const PageId first(ImageId(std::filesystem::path("first.tif")));
  const PageId sectionStart(ImageId(std::filesystem::path("section.tif")));
  const PageId nextSection(ImageId(std::filesystem::path("next-section.tif")));
  PageSequence pages;
  pages.append(PageInfo(first, ImageMetadata(), 1, false, false));
  pages.append(PageInfo(sectionStart, ImageMetadata(), 1, false, false));
  pages.append(PageInfo(nextSection, ImageMetadata(), 1, false, false));

  page_number::Settings settings;
  const QRectF legacySectionRegion(0.1, 0.1, 0.2, 0.1);
  const QRectF pageRegion(0.6, 0.1, 0.2, 0.1);
  settings.setConfirmedSectionStart(sectionStart, true);

  CHECK(settings.setLegacySectionRegion(sectionStart, legacySectionRegion));
  CHECK(settings.regionForPage(first, pages) != legacySectionRegion);
  CHECK(settings.regionForPage(sectionStart, pages) == legacySectionRegion);
  CHECK(settings.regionForPage(nextSection, pages) == legacySectionRegion);

  CHECK(settings.setRegionForPage(nextSection, pageRegion));
  CHECK(settings.regionForPage(nextSection, pages) == pageRegion);
  CHECK(settings.regionForPage(sectionStart, pages) == legacySectionRegion);
}

TEST_CASE("PageNumberSettingsTestSuite / map copied regions through filtered page coordinates") {
  const QRectF originalRegion(0.25, 0.25, 0.2, 0.1);
  QTransform sourceTransform;
  sourceTransform.translate(-20.0, -40.0);
  const QRectF sourceBounds(0.0, 0.0, 80.0, 160.0);

  const std::optional<QRectF> filteredRegion
      = page_number::originalToFilteredRegion(originalRegion, QSize(100, 200), sourceTransform, sourceBounds);
  REQUIRE(filteredRegion.has_value());
  CHECK(filteredRegion->x() == Catch::Approx(0.0625));
  CHECK(filteredRegion->y() == Catch::Approx(0.0625));
  CHECK(filteredRegion->width() == Catch::Approx(0.25));
  CHECK(filteredRegion->height() == Catch::Approx(0.125));

  QTransform targetTransform;
  targetTransform.translate(-10.0, -20.0);
  const QRectF targetBounds(0.0, 0.0, 90.0, 180.0);
  const std::optional<QPolygonF> targetRegion
      = page_number::filteredToOriginalRegion(*filteredRegion, QSize(100, 200), targetTransform, targetBounds);
  REQUIRE(targetRegion.has_value());
  CHECK(targetRegion->boundingRect().x() == Catch::Approx(0.15625));
  CHECK(targetRegion->boundingRect().y() == Catch::Approx(0.15625));
  CHECK(targetRegion->boundingRect().width() == Catch::Approx(0.225));
  CHECK(targetRegion->boundingRect().height() == Catch::Approx(0.1125));
}

TEST_CASE("Copied page number regions retain their size across rotations") {
  const QRectF desired(0.3, 0.1, 0.32, 0.035);
  const QSize originalSize(2200, 3400);
  const QRectF bounds(0, 0, 2300, 3500);
  const auto cropFor = [&bounds](const QRectF& rect) {
    return page_number::regionInPixels(QRectF(rect.x() * bounds.width(), rect.y() * bounds.height(),
                                              rect.width() * bounds.width(), rect.height() * bounds.height()),
                                       bounds.size().toSize());
  };
  const QRect expectedCrop = cropFor(desired);
  CHECK(page_number::regionInPixels(QRectF(9.9999, 20.0, 10.0002, 5.0), QSize(100, 100)) == QRect(9, 20, 12, 5));
  for (const double angle : {-2.1875, -0.1875, 0.0, 1.4375}) {
    QTransform transform;
    transform.translate(50, 30);
    transform.rotate(angle);
    const auto original = page_number::filteredToOriginalRegion(desired, originalSize, transform, bounds);
    REQUIRE(original);
    CHECK(page_number::Settings::isValidRegion(*original));
    const auto restored = page_number::originalToFilteredRegion(*original, originalSize, transform, bounds);
    REQUIRE(restored);
    CHECK(restored->x() == Catch::Approx(desired.x()).margin(1e-12));
    CHECK(restored->y() == Catch::Approx(desired.y()).margin(1e-12));
    CHECK(restored->width() == Catch::Approx(desired.width()).margin(1e-12));
    CHECK(restored->height() == Catch::Approx(desired.height()).margin(1e-12));
    CHECK(cropFor(*restored) == expectedCrop);
    const auto repeated = page_number::filteredToOriginalRegion(*restored, originalSize, transform, bounds);
    REQUIRE(repeated);
    const auto roundTrip = page_number::originalToFilteredRegion(*repeated, originalSize, transform, bounds);
    REQUIRE(roundTrip);
    CHECK(roundTrip->height() == Catch::Approx(desired.height()).margin(1e-12));
  }

  QTransform withMargin;
  withMargin.translate(50, 30);
  const QRectF marginRegion(0.0, 0.0, 0.02, 0.02);
  const auto marginCorners = page_number::filteredToOriginalRegion(marginRegion, originalSize, withMargin, bounds);
  REQUIRE(marginCorners);
  CHECK(marginCorners->boundingRect().x() < 0);
  CHECK(page_number::Settings::isValidRegion(*marginCorners));
  const auto restoredMargin = page_number::originalToFilteredRegion(*marginCorners, originalSize, withMargin, bounds);
  REQUIRE(restoredMargin);
  CHECK(restoredMargin->width() == Catch::Approx(marginRegion.width()).margin(1e-12));
  CHECK(restoredMargin->height() == Catch::Approx(marginRegion.height()).margin(1e-12));
}

TEST_CASE("PageNumberSettingsTestSuite / resolve deferred filtered regions for each target page") {
  const PageId pageId(ImageId(std::filesystem::path("pending-region.tif")));
  PageSequence pages;
  pages.append(PageInfo(pageId, ImageMetadata(), 1, false, false));
  page_number::Settings settings;
  const QRectF filteredRegion(0.1, 0.2, 0.3, 0.1);
  const QRectF originalRegion(0.2, 0.3, 0.25, 0.12);

  CHECK(settings.setPendingFilteredRegionForPage(pageId, filteredRegion));
  CHECK(settings.pendingFilteredRegionForPage(pageId) == filteredRegion);
  CHECK(settings.regionRevision(pageId) == 1);
  CHECK(settings.resolvePendingFilteredRegionForPage(pageId, filteredRegion, originalRegion));
  CHECK_FALSE(settings.pendingFilteredRegionForPage(pageId).has_value());
  CHECK(settings.regionForPage(pageId, pages) == originalRegion);
  CHECK(settings.regionRevision(pageId) == 2);
}

TEST_CASE("PageNumberSettingsTestSuite / discard OCR results from an outdated page region") {
  const PageId first(ImageId(std::filesystem::path("first-region.tif")));
  const PageId second(ImageId(std::filesystem::path("second-region.tif")));
  page_number::Settings settings;
  const QRectF firstRegion(0.1, 0.1, 0.2, 0.1);
  const QRectF movedRegion(0.2, 0.1, 0.2, 0.1);
  CHECK(settings.setRegionForPage(first, firstRegion));

  const std::uint64_t configurationRevision = settings.configurationRevision();
  const std::uint64_t firstRegionRevision = settings.regionRevision(first);
  settings.setOcrResult(first, "1", 90.0, QRectF(), QString(), configurationRevision, firstRegionRevision);
  settings.setOcrResult(second, "2", 90.0, QRectF(), QString(), configurationRevision);
  CHECK(settings.pageResult(first).processed);
  CHECK(settings.pageResult(second).processed);

  CHECK(settings.setRegionForPage(first, movedRegion));
  settings.setOcrResult(first, "9", 90.0, QRectF(), QString(), configurationRevision, firstRegionRevision);

  CHECK_FALSE(settings.pageResult(first).processed);
  CHECK(settings.pageResult(second).processed);
}

TEST_CASE("PageNumberSettingsTestSuite / include every OCR number in the sequence") {
  const std::vector<PageId> pages{PageId(ImageId(std::filesystem::path("page-1.tif"))),
                                  PageId(ImageId(std::filesystem::path("document.tif"))),
                                  PageId(ImageId(std::filesystem::path("page-2.tif")))};
  page_number::Settings settings;
  const std::uint64_t revision = settings.configurationRevision();
  settings.setOcrResult(pages[0], "1", 90.0, QRectF(), QString(), revision);
  settings.setOcrResult(pages[1], "4821", 90.0, QRectF(), QString(), revision);
  settings.setOcrResult(pages[2], "2", 90.0, QRectF(), QString(), revision);

  const auto numbers = settings.thumbnailNumbers(pages);
  CHECK(numbers.at(pages[1]).text == "4821");
  CHECK_FALSE(numbers.at(pages[0]).warning);
  CHECK(numbers.at(pages[1]).warning);
  CHECK(numbers.at(pages[2]).warning);
}
