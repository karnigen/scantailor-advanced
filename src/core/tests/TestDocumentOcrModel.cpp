// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "filters/document_ocr/Model.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("Document OCR preserves corrected text, language provenance and geometry", "[document-ocr]") {
  using namespace document_ocr;
  Page page;
  page.geometryKey = "page-at-source-resolution";
  page.confirmed = true;
  Paragraph paragraph;
  paragraph.box = QRect(50, 80, 320, 130);
  paragraph.recognizedWith = "ces+deu";
  paragraph.textLanguage = "cs";
  paragraph.block = 2;
  const QRect box(55, 85, 180, 34);
  paragraph.lines.append(Line{box, 0.02, -4.1, {{QStringLiteral("číslo"), box}}});
  page.paragraphs.append(paragraph);
  paragraph.textLanguage = "de";
  paragraph.languageOverride = "deu";
  paragraph.recognizedWith = "deu";
  paragraph.lines.front().words.front().text = QStringLiteral("Größe");
  page.paragraphs.append(paragraph);

  QDomDocument doc;
  doc.appendChild(toXml(page, doc));
  QDomDocument parsed;
  REQUIRE(parsed.setContent(doc.toByteArray()));
  const auto restored = fromXml(parsed.documentElement());
  REQUIRE(restored);
  REQUIRE(restored->paragraphs.size() == 2);
  CHECK(restored->confirmed);
  CHECK(restored->geometryKey == page.geometryKey);
  CHECK(restored->paragraphs.first().languageOverride.isEmpty());
  CHECK(restored->paragraphs.first().recognizedWith == "ces+deu");
  CHECK(restored->paragraphs.first().lines.first().words.first().text == QStringLiteral("číslo"));
  const auto& de = restored->paragraphs.last();
  CHECK(de.textLanguage == "de");
  CHECK(de.languageOverride == "deu");
  CHECK(de.lines.first().words.first().text == QStringLiteral("Größe"));
  CHECK(de.lines.first().words.first().box == box);
  CHECK(de.lines.first().intercept == -4.1);
  CHECK(de.lines.first().slope == 0.02);

  parsed.elementsByTagName("word").at(0).toElement().setAttribute("w", "-1");
  CHECK_FALSE(fromXml(parsed.documentElement()));
}

TEST_CASE("Document OCR persists independent GPT output and both providers' run statistics", "[document-ocr]") {
  using namespace document_ocr;
  Page page;
  page.geometryKey = "raster-key";
  Paragraph paragraph;
  paragraph.box = QRect(5, 10, 80, 20);
  paragraph.lines.append(Line{paragraph.box, 0, 0, {{QStringLiteral("text"), QRect(5, 10, 40, 20)}}});
  page.paragraphs.append(paragraph);
  page.hasRecognitionStatistics = true;
  page.recognitionStatistics.otsuAttempted = true;
  page.recognitionStatistics.otsuCompleted = true;
  page.recognitionStatistics.otsuBoxes = 1;
  page.recognitionStatistics.totalMilliseconds = 4100;

  GptResult gpt;
  gpt.geometryKey = "raster-key";
  gpt.model = "gpt-6-luna";
  gpt.markdown = "A page with text.";
  gpt.words.append({QStringLiteral("text"), QRect(5, 10, 40, 20)});
  gpt.uncertain.append({QStringLiteral("reading"), QStringLiteral("line one")});
  gpt.usageAvailable = true;
  gpt.elapsedMilliseconds = 50000;
  gpt.apiMilliseconds = 49000;
  gpt.inputTokens = 100;
  gpt.outputTokens = 30;
  gpt.apiCalls = 2;
  page.gptResult = gpt;

  QDomDocument doc;
  doc.appendChild(toXml(page, doc));
  const auto restored = fromXml(doc.documentElement());
  REQUIRE(restored);
  REQUIRE(restored->gptResult);
  CHECK(restored->hasRecognitionStatistics);
  CHECK(restored->recognitionStatistics.otsuBoxes == 1);
  CHECK(restored->recognitionStatistics.totalMilliseconds == 4100);
  CHECK(restored->paragraphs.first().lines.first().words.first().text == QStringLiteral("text"));
  CHECK(restored->gptResult->geometryKey == "raster-key");
  CHECK(restored->gptResult->markdown == "A page with text.");
  CHECK(restored->gptResult->words.size() == 1);
  CHECK(restored->gptResult->words.first().box == QRect(5, 10, 40, 20));
  CHECK(restored->gptResult->uncertain.first().bestReading == "reading");
  CHECK(restored->gptResult->elapsedMilliseconds == 50000);
  CHECK(restored->gptResult->apiMilliseconds == 49000);
  CHECK(restored->gptResult->inputTokens == 100);
  CHECK(restored->gptResult->outputTokens == 30);
  CHECK(restored->gptResult->apiCalls == 2);

  doc.elementsByTagName("word").at(1).toElement().setAttribute("w", "-1");
  CHECK_FALSE(fromXml(doc.documentElement()));
}
