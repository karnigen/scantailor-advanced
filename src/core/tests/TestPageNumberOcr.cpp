// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "../filters/page_number/OcrEngine.h"

#include <QCoreApplication>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <memory>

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
      "5\t1\t1\t1\t1\t3\t10\t60\t40\t12\t-1\t-\n"
      "5\t1\t1\t1\t1\t4\t10\t80\t0\t12\t90.0\t4\n"
      "4\t1\t1\t1\t1\t5\t10\t100\t40\t12\t90.0\t7\n"
      "malformed\n");

  CHECK(page_number::OcrEngine::parseTsv(tsv).empty());
}

TEST_CASE("PageNumberOcrTestSuite / filter punctuation without discarding letters") {
  const QByteArray tsv(
      "level\tpage_num\tblock_num\tpar_num\tline_num\tword_num\tleft\ttop\twidth\theight\tconf\ttext\n"
      "5\t1\t1\t1\t1\t1\t100\t50\t70\t20\t75.0\tpage-24-\n");

  const auto candidates = page_number::OcrEngine::parseTsv(tsv);

  REQUIRE(candidates.size() == 1);
  CHECK(candidates[0].number == "page24");
}

TEST_CASE("PageNumberOcrTestSuite / filter only configured characters") {
  const QByteArray tsv(
      "level\tpage_num\tblock_num\tpar_num\tline_num\tword_num\tleft\ttop\twidth\theight\tconf\ttext\n"
      "5\t1\t1\t1\t1\t1\t10\t20\t40\t12\t88.0\t-12/3-\n");
  auto candidates = page_number::OcrEngine::parseTsv(tsv, QStringLiteral("-"));
  REQUIRE(candidates.size() == 1);
  CHECK(candidates[0].number == "12/3");
  candidates = page_number::OcrEngine::parseTsv(tsv, QStringLiteral("-/"));
  REQUIRE(candidates.size() == 1);
  CHECK(candidates[0].number == "123");
  candidates = page_number::OcrEngine::parseTsv(tsv, QString());
  REQUIRE(candidates.size() == 1);
  CHECK(candidates[0].number == "-12/3-");
  CHECK(page_number::OcrEngine::parseTsv(tsv, QStringLiteral("-/123")).empty());
  std::vector<page_number::OcrCandidate> response;
  QString error;
  REQUIRE(
      page_number::OcrEngine::parseOllamaResponse(R"({"response":"-12/3-"})", &response, &error, QStringLiteral("-/")));
  REQUIRE(response.size() == 1);
  CHECK(response[0].number == "123");
  REQUIRE(page_number::OcrEngine::parseOllamaResponse(R"({"response":"-12/3-"})", &response, &error,
                                                      QStringLiteral("-/123")));
  CHECK(response.empty());
}

TEST_CASE("PageNumberOcrTestSuite / retain page labels from the selected region") {
  const QByteArray tsv(
      "level\tpage_num\tblock_num\tpar_num\tline_num\tword_num\tleft\ttop\twidth\theight\tconf\ttext\n"
      "5\t1\t1\t1\t1\t1\t10\t20\t40\t12\t88.0\t-iv-\n"
      "5\t1\t1\t1\t1\t2\t10\t40\t40\t12\t88.0\tA\n"
      "5\t1\t1\t1\t1\t3\t10\t60\t40\t12\t88.0\t12a\n");
  const auto candidates = page_number::OcrEngine::parseTsv(tsv);
  REQUIRE(candidates.size() == 3);
  CHECK(candidates[0].number == "iv");
  CHECK(candidates[1].number == "A");
  CHECK(candidates[2].number == "12a");

  for (const QString& label :
       {QStringLiteral("iii"), QStringLiteral("B"), QString::fromUtf8("١٢"), QStringLiteral("12a")}) {
    const QByteArray response = QByteArray("{\"response\":\"") + label.toUtf8() + QByteArray("\"}");
    std::vector<page_number::OcrCandidate> result;
    QString error;
    REQUIRE(page_number::OcrEngine::parseOllamaResponse(response, &result, &error));
    REQUIRE(result.size() == 1);
    CHECK(result[0].number == label);
  }
}

TEST_CASE("PageNumberOcrTestSuite / parse a plain Ollama Qwen page number") {
  const QByteArray response(R"({"response":"204"})");
  std::vector<page_number::OcrCandidate> candidates;
  QString errorMessage;

  REQUIRE(page_number::OcrEngine::parseOllamaResponse(response, &candidates, &errorMessage));

  REQUIRE(candidates.size() == 1);
  CHECK(candidates[0].number == "204");
  CHECK(candidates[0].confidence == -1.0);
  CHECK(candidates[0].bounds.isNull());
  CHECK(errorMessage.isEmpty());
}

TEST_CASE("PageNumberOcrTestSuite / extract digits from a verbose dashed Ollama answer") {
  const QByteArray response(R"({"response":"The page number is -5-."})");
  std::vector<page_number::OcrCandidate> candidates;
  QString errorMessage;

  REQUIRE(page_number::OcrEngine::parseOllamaResponse(response, &candidates, &errorMessage));

  REQUIRE(candidates.size() == 1);
  CHECK(candidates[0].number == "5");
  CHECK(errorMessage.isEmpty());
}

TEST_CASE("PageNumberOcrTestSuite / treat an explicit Ollama NONE answer as no detected number") {
  const QByteArray response(R"({"response":"NONE."})");
  std::vector<page_number::OcrCandidate> candidates;
  QString errorMessage;

  REQUIRE(page_number::OcrEngine::parseOllamaResponse(response, &candidates, &errorMessage));

  CHECK(candidates.empty());
  CHECK(errorMessage.isEmpty());
}

TEST_CASE("PageNumberOcrTestSuite / reject Ollama answers without digits or NONE") {
  const QByteArray response(R"({"response":"I cannot read this page number."})");
  std::vector<page_number::OcrCandidate> candidates;
  QString errorMessage;

  CHECK_FALSE(page_number::OcrEngine::parseOllamaResponse(response, &candidates, &errorMessage));

  CHECK(candidates.empty());
  CHECK_FALSE(errorMessage.isEmpty());
}

TEST_CASE("PageNumberOcrTestSuite / report when Ollama reaches the output token limit") {
  const QByteArray response(R"({"response":"","done_reason":"length"})");
  std::vector<page_number::OcrCandidate> candidates;
  QString errorMessage;

  CHECK_FALSE(page_number::OcrEngine::parseOllamaResponse(response, &candidates, &errorMessage));

  CHECK(candidates.empty());
  CHECK(errorMessage.contains("token limit"));
}

TEST_CASE("PageNumberOcrTestSuite / recognize a real crop through the local Ollama API", "[ollama-integration]") {
  const QString imagePath = qEnvironmentVariable("SCANTAILOR_OLLAMA_TEST_IMAGE");
  if (imagePath.isEmpty()) {
    SKIP("Set SCANTAILOR_OLLAMA_TEST_IMAGE to opt in to a local Ollama integration test.");
  }
  const QString expectedNumber = qEnvironmentVariable("SCANTAILOR_OLLAMA_EXPECTED_NUMBER");
  if (expectedNumber.isEmpty()) {
    SKIP("Set SCANTAILOR_OLLAMA_EXPECTED_NUMBER to the printed number in the test crop.");
  }
  const QString model = qEnvironmentVariable("SCANTAILOR_OLLAMA_TEST_MODEL", QStringLiteral("qwen3-vl:4b"));

  std::unique_ptr<QCoreApplication> application;
  if (!QCoreApplication::instance()) {
    static int argc = 1;
    static char appName[] = "core_tests";
    static char* argv[] = {appName, nullptr};
    application = std::make_unique<QCoreApplication>(argc, argv);
  }

  const QImage image(imagePath);
  REQUIRE_FALSE(image.isNull());
  std::vector<page_number::OcrCandidate> candidates;
  QString errorMessage;
  REQUIRE(page_number::OcrEngine::recognizeOllama(image, model, &candidates, &errorMessage));

  REQUIRE(candidates.size() == 1);
  CHECK(candidates[0].number == expectedNumber);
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
  // Real OCR can produce false positives for blank images; this test only checks the image pipe.
}
