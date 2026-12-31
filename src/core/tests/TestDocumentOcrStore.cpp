// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "filters/document_ocr/OcrStore.h"

#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>

#include "PathUtils.h"

TEST_CASE("Document OCR sidecar round-trips revisions and prunes removed pages", "[document-ocr]") {
  using namespace document_ocr;
  QTemporaryDir tempDir;
  REQUIRE(tempDir.isValid());
  const std::filesystem::path projectPath
      = core::toFileSystemPath(tempDir.filePath(QStringLiteral("project.ScanTailor")));
  const PageId pageId(ImageId(core::toFileSystemPath(tempDir.filePath(QStringLiteral("scan.tif")))));
  const QString key = pageStorageKey(pageId, projectPath);

  Page page;
  page.revision = 3;
  page.geometryKey = "scan-geometry";
  page.lastOcrAttempt = OcrAttemptStatus::NoText;
  page.hasRecognitionStatistics = true;
  page.recognitionStatistics.otsuAttempted = true;
  REQUIRE(saveSidecar(projectPath, {{key, page}}, nullptr));

  QString errorMessage;
  const auto restored = loadSidecarPage(projectPath, key, 3, &errorMessage);
  REQUIRE(restored);
  CHECK(errorMessage.isEmpty());
  CHECK(restored->revision == 3);
  CHECK(restored->geometryKey == page.geometryKey);
  CHECK(restored->lastOcrAttempt == OcrAttemptStatus::NoText);
  CHECK(restored->hasRecognitionStatistics);

  page.revision = 4;
  page.model = QStringLiteral("pero");
  page.comparisonReview = ComparisonReview{page.geometryKey, QStringLiteral("pero"), 2};
  REQUIRE(saveSidecar(projectPath, {{key, page}}, &errorMessage));
  CHECK_FALSE(loadSidecarPage(projectPath, key, 3, &errorMessage));
  CHECK_FALSE(errorMessage.isEmpty());
  const auto updated = loadSidecarPage(projectPath, key, 4, &errorMessage);
  REQUIRE(updated);
  CHECK(updated->model == QStringLiteral("pero"));
  CHECK(updated->comparisonReview == page.comparisonReview);

  REQUIRE(saveSidecar(projectPath, {}, &errorMessage));
  CHECK_FALSE(loadSidecarPage(projectPath, key, 4, &errorMessage));
  CHECK_FALSE(errorMessage.isEmpty());
}

TEST_CASE("Document OCR sidecar page keys survive moving a project with its scans", "[document-ocr]") {
  using namespace document_ocr;
  QTemporaryDir tempDir;
  REQUIRE(tempDir.isValid());
  const QString originalProject = tempDir.filePath(QStringLiteral("original/project.ScanTailor"));
  const QString movedProject = tempDir.filePath(QStringLiteral("moved/project.ScanTailor"));
  const PageId originalPage(
      ImageId(core::toFileSystemPath(tempDir.filePath(QStringLiteral("original/scans/scan.tif")))));
  const PageId movedPage(ImageId(core::toFileSystemPath(tempDir.filePath(QStringLiteral("moved/scans/scan.tif")))));
  CHECK(pageStorageKey(originalPage, core::toFileSystemPath(originalProject))
        == pageStorageKey(movedPage, core::toFileSystemPath(movedProject)));
}
