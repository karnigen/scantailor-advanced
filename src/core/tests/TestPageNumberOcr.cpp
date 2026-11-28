// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "../filters/page_number/OcrEngine.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("PageNumberOcrTestSuite / parse dashed folio and preserve confidence and bounds") {
  const QByteArray tsv(
      "level\tpage_num\tblock_num\tpar_num\tline_num\tword_num\tleft\ttop\twidth\theight\tconf\ttext\n"
      "5\t1\t1\t1\t1\t1\t195\t36\t112\t38\t87.899025\t-6-\n");

  const auto candidates = page_number::OcrEngine::parseTsv(tsv);

  REQUIRE(candidates.size() == 1);
  CHECK(candidates[0].number == "6");
  CHECK(candidates[0].confidence == Catch::Approx(87.899025));
  CHECK(candidates[0].bounds == QRect(195, 36, 112, 38));
}

TEST_CASE("PageNumberOcrTestSuite / ignore TSV rows that contain no number") {
  const QByteArray tsv(
      "level\tpage_num\tblock_num\tpar_num\tline_num\tword_num\tleft\ttop\twidth\theight\tconf\ttext\n"
      "5\t1\t1\t1\t1\t1\t10\t20\t40\t12\t88.0\t-\n"
      "5\t1\t1\t1\t1\t2\t10\t40\t80\t12\t91.0\tHeading\n"
      "5\t1\t1\t1\t1\t3\t10\t60\t40\t12\t-1\t-\n"
      "5\t1\t1\t1\t1\t4\t10\t80\t0\t12\t90.0\t4\n"
      "4\t1\t1\t1\t1\t5\t10\t100\t40\t12\t90.0\t7\n"
      "malformed\n");

  CHECK(page_number::OcrEngine::parseTsv(tsv).empty());
}

TEST_CASE("PageNumberOcrTestSuite / retain only ASCII digits in OCR token") {
  const QByteArray tsv(
      "level\tpage_num\tblock_num\tpar_num\tline_num\tword_num\tleft\ttop\twidth\theight\tconf\ttext\n"
      "5\t1\t1\t1\t1\t1\t100\t50\t70\t20\t75.0\tpage-24-\n");

  const auto candidates = page_number::OcrEngine::parseTsv(tsv);

  REQUIRE(candidates.size() == 1);
  CHECK(candidates[0].number == "24");
}

TEST_CASE("PageNumberOcrTestSuite / invoke optional Tesseract with an image pipe") {
  QString errorMessage;
  const QStringList languages = page_number::OcrEngine::availableLanguages(&errorMessage);
  if (!languages.contains(QStringLiteral("eng"))) {
    if (errorMessage.isEmpty()) {
      SKIP("English Tesseract data is not installed.");
    }
    SKIP(errorMessage.toStdString());
  }

  QImage blankImage(800, 200, QImage::Format_RGB32);
  blankImage.fill(Qt::white);
  std::vector<page_number::OcrCandidate> candidates;

  REQUIRE(page_number::OcrEngine::recognize(blankImage, QStringLiteral("eng"), &candidates, &errorMessage));
  CHECK(errorMessage.isEmpty());
  CHECK(candidates.empty());
}
