// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "../NullTaskStatus.h"
#include "../filters/document_ocr/Engine.h"

#include <QImage>
#include <QPainter>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("Document OCR preserves reading order, block identity and crop geometry") {
  const QByteArray hocr = R"(<html lang="en"><body><div class="ocr_page">
    <div class="ocr_carea"><p class="ocr_par" lang="ces" title="bbox 10 5 90 40">
      <span class="ocr_line" title="bbox 10 5 90 20; baseline -0.02 -3.5">
        <span class="ocrx_word" title="bbox 10 5 39 20">Příliš</span>
        <span class="ocrx_word" title="bbox 42 5 90 20">žluťoučký</span></span>
      <span class="ocr_line" title="bbox 10 25 40 40">
        <span class="ocrx_word" title="bbox 10 25 40 40">kůň.</span></span></p>
    <p class="ocr_par" lang="deu" title="bbox 5 45 80 60">
      <span class="ocr_line" title="bbox 5 45 80 60">
        <span class="ocrx_word" title="bbox 5 45 80 60">Grüße!</span></span></p></div>
    <div class="ocr_carea"><p class="ocr_par" title="bbox 1 1 30 18">
      <span class="ocr_line" title="bbox 1 1 30 18">
        <span class="ocrx_word" title="bbox 1 1 30 18">&amp;</span></span></p></div>
    </div></body></html>)";
  QList<document_ocr::Paragraph> result;
  QString error;
  const QString models = QStringLiteral("ces+deu");
  REQUIRE(document_ocr::parseHocr(hocr, QRect(120, 80, 100, 75), models, result, error));
  REQUIRE(result.size() == 3);
  CHECK(result[0].block == result[1].block);
  CHECK(result[0].block != result[2].block);
  CHECK(result[0].recognizedWith == models);
  CHECK(result[0].languageOverride.isEmpty());
  CHECK(result[0].textLanguage == "ces");
  CHECK(result[0].box == QRect(130, 85, 80, 35));
  REQUIRE(result[0].lines.size() == 2);
  const auto& line = result[0].lines.first();
  CHECK(line.box == QRect(130, 85, 80, 15));
  CHECK(line.slope == Catch::Approx(-0.02));
  CHECK(line.intercept == Catch::Approx(-3.5));
  REQUIRE(line.words.size() == 2);
  CHECK(line.words[0].text == QStringLiteral("Příliš"));
  CHECK(line.words[1].text == QStringLiteral("žluťoučký"));
  CHECK(line.words[1].box == QRect(162, 85, 48, 15));
  CHECK(result[0].lines[1].words.first().text == QStringLiteral("kůň."));
  CHECK(result[1].textLanguage == "deu");
  CHECK(result[1].lines.first().words.first().text == QStringLiteral("Grüße!"));
  CHECK(result[2].textLanguage.isEmpty());
  CHECK(result[2].lines.first().words.first().text == "&");
}

TEST_CASE("Document OCR does not label mixed text as monolingual or accept out-of-crop geometry") {
  const QByteArray hocr = R"(<div class="ocr_page"><div class="ocr_carea">
    <p class="ocr_par" lang="ces" title="bbox 0 0 100 20"><span class="ocr_line" title="bbox 0 0 100 20">
    <span class="ocrx_word" title="bbox 0 0 40 20">Praha</span>
    <span class="ocrx_word" lang="deu" title="bbox 50 0 100 20">Köln</span></span></p></div></div>)";
  QList<document_ocr::Paragraph> result;
  QString error;
  REQUIRE(document_ocr::parseHocr(hocr, QRect(50, 90, 100, 20), QStringLiteral("ces+deu"), result, error));
  REQUIRE(result.size() == 1);
  CHECK(result.first().textLanguage.isEmpty());
  REQUIRE_FALSE(document_ocr::parseHocr(hocr, QRect(50, 90, 80, 20), QStringLiteral("ces+deu"), result, error));
  CHECK(result.isEmpty());
  CHECK_FALSE(error.isEmpty());
}

TEST_CASE("Document OCR pipes a cropped image to available local models and rejects a missing model") {
  QString error;
  const auto available = document_ocr::installedLanguages(error);
  if (available.isEmpty()) {
    SKIP(error.toStdString());
  }
  const QString models
      = available.contains("ces") && available.contains("deu") ? QStringLiteral("ces+deu") : QStringLiteral("eng");
  if (models == "eng" && !available.contains(models)) {
    SKIP("Test requires local Czech and German models, or English.");
  }
  // Raster letters keep this test independent of fonts, displays and QGuiApplication.
  constexpr const char* rows[]
      = {"X...X...XXX...X......X.......XXX.", "X...X..X...X..X......X......X...X", "X...X..X...X..X......X......X...X",
         "XXXXX..XXXXX..X......X......X...X", "X...X..X...X..X......X......X...X", "X...X..X...X..X......X......X...X",
         "X...X..X...X..XXXXX..XXXXX...XXX."};
  const QRect crop(90, 60, 328, 96);
  QImage page(500, 220, QImage::Format_RGB32);
  page.fill(Qt::white);
  QPainter painter(&page);
  for (int y = 0; y < 7; ++y) {
    for (int x = 0; rows[y][x]; ++x) {
      if (rows[y][x] == 'X') {
        painter.fillRect(crop.x() + 32 + x * 8, crop.y() + 20 + y * 8, 8, 8, Qt::black);
      }
    }
  }
  painter.end();
  QList<document_ocr::Paragraph> result;
  NullTaskStatus status;
  REQUIRE_FALSE(document_ocr::recognize(page, crop, models + "+no-such-model", true, result, error, status));
  CHECK(error.contains("no-such-model"));
  const bool ok = document_ocr::recognize(page, crop, models, true, result, error, status);
  INFO(error.toStdString());
  REQUIRE(ok);
  REQUIRE(result.size() == 1);
  CHECK(result.first().recognizedWith == models);
  REQUIRE_FALSE(result.first().lines.isEmpty());
  REQUIRE_FALSE(result.first().lines.first().words.isEmpty());
  const auto& word = result.first().lines.first().words.first();
  CHECK_FALSE(word.text.isEmpty());
  CHECK(crop.contains(word.box));
}
