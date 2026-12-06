// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "../ApplicationSettings.h"
#include "../NullTaskStatus.h"
#include "../filters/document_ocr/Engine.h"

#include <QCoreApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QTcpServer>
#include <QTcpSocket>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <vector>

namespace {

void startMockOllama(QTcpServer& server, const QByteArray& responseText, int& requestCount) {
  QObject::connect(&server, &QTcpServer::newConnection, &server, [&server, &responseText, &requestCount] {
    while (QTcpSocket* socket = server.nextPendingConnection()) {
      auto requestData = std::make_shared<QByteArray>();
      auto responseSent = std::make_shared<bool>(false);
      QObject::connect(socket, &QTcpSocket::readyRead, socket,
                       [socket, requestData, responseSent, &responseText, &requestCount] {
                         if (*responseSent) {
                           return;
                         }
                         *requestData += socket->readAll();
                         const qsizetype headerEnd = requestData->indexOf("\r\n\r\n");
                         if (headerEnd < 0) {
                           return;
                         }
                         int contentLength = 0;
                         for (QByteArray header : requestData->left(headerEnd).split('\n')) {
                           header = header.trimmed();
                           if (header.toLower().startsWith("content-length:")) {
                             contentLength = header.mid(header.indexOf(':') + 1).trimmed().toInt();
                           }
                         }
                         if (requestData->size() < headerEnd + 4 + contentLength) {
                           return;
                         }
                         *responseSent = true;
                         ++requestCount;
                         const QByteArray body
                             = QJsonDocument(QJsonObject{{QStringLiteral("response"), QString::fromUtf8(responseText)},
                                                         {QStringLiteral("done"), true}})
                                   .toJson(QJsonDocument::Compact);
                         socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                                       + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                         socket->disconnectFromHost();
                       });
      QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    }
  });
}

}  // namespace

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

TEST_CASE("Document OCR requires readable text and tolerates case, accents and punctuation differences") {
  CHECK(document_ocr::hasMinimumOcrAgreement(QStringLiteral("Příliš,"), QStringLiteral("PRILIS")));
  CHECK(document_ocr::hasMinimumOcrAgreement(QStringLiteral("Praha-123"), QStringLiteral("PRAHA 123")));
  CHECK_FALSE(document_ocr::hasMinimumOcrAgreement(QStringLiteral("..."), QStringLiteral("...")));
  CHECK_FALSE(document_ocr::hasMinimumOcrAgreement(QStringLiteral("Příliš"), QStringLiteral("Köln")));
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
  const QString models = available.contains("eng") ? QStringLiteral("eng") : available.first();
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
  document_ocr::RecognitionStatistics statistics;
  std::vector<document_ocr::RecognitionStage> progressStages;
  const document_ocr::RecognitionProgressCallback progress
      = [&progressStages](document_ocr::RecognitionStage stage, int, int, const document_ocr::RecognitionStatistics&) {
          progressStages.push_back(stage);
        };
  REQUIRE_FALSE(document_ocr::recognize(page, crop, models + "+no-such-model", true, result, error, status));
  CHECK(error.contains("no-such-model"));

  std::unique_ptr<QCoreApplication> application;
  if (!QCoreApplication::instance()) {
    static int argc = 1;
    static char appName[] = "core_tests";
    static char* argv[] = {appName, nullptr};
    application = std::make_unique<QCoreApplication>(argc, argv);
  }
  QTcpServer mockOllama;
  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const QString previousHost = settings.getOllamaHost();
  const int previousPort = settings.getOllamaPort();
  const bool previousLocalOnly = settings.isDocumentOcrLocalOnly();
  struct RestoreOllamaSettings {
    ApplicationSettings& settings;
    QString host;
    int port;
    bool localOnly;
    ~RestoreOllamaSettings() {
      settings.setOllamaHost(host);
      settings.setOllamaPort(port);
      settings.setDocumentOcrLocalOnly(localOnly);
    }
  } restoreSettings{settings, previousHost, previousPort, previousLocalOnly};

  if (qEnvironmentVariableIsSet("SCANTAILOR_DOCUMENT_OCR_REAL_OLLAMA")) {
    const bool ok = document_ocr::recognize(page, crop, models, true, result, error, status, &statistics, progress);
    INFO(error.toStdString());
    REQUIRE(ok);
    REQUIRE(result.size() == 1);
    REQUIRE_FALSE(result.first().lines.isEmpty());
    REQUIRE_FALSE(result.first().lines.first().words.isEmpty());
    CHECK(
        document_ocr::hasMinimumOcrAgreement(QStringLiteral("HALLO"), result.first().lines.first().words.first().text));
    return;
  }

  REQUIRE(mockOllama.listen(QHostAddress::LocalHost, 0));
  int requestCount = 0;
  QByteArray ollamaResponse = QByteArrayLiteral("HALL0");
  startMockOllama(mockOllama, ollamaResponse, requestCount);
  REQUIRE(settings.setOllamaHost(QStringLiteral("127.0.0.1")));
  REQUIRE(settings.setOllamaPort(mockOllama.serverPort()));
  REQUIRE(settings.setDocumentOcrLocalOnly(true));
  REQUIRE(settings.setOllamaHost(QStringLiteral("example.invalid")));
  CHECK_FALSE(document_ocr::recognize(page, crop, models, true, result, error, status, &statistics, progress));
  CHECK(error.contains("local models only"));
  CHECK(requestCount == 0);
  REQUIRE(settings.setDocumentOcrLocalOnly(false));
  REQUIRE(settings.setOllamaHost(QStringLiteral("127.0.0.1")));

  const bool ok = document_ocr::recognize(page, crop, models, true, result, error, status, &statistics, progress);
  INFO(error.toStdString());
  REQUIRE(ok);
  CHECK(requestCount > 0);
  CHECK(statistics.otsuCompleted);
  CHECK(statistics.adaptiveOtsuCompleted);
  CHECK(statistics.candidateBoxes > 0);
  CHECK(statistics.confirmedWords == 1);
  CHECK(statistics.correctedWords == 1);
  CHECK(statistics.otsuMilliseconds >= 0);
  CHECK(statistics.adaptiveOtsuMilliseconds >= 0);
  CHECK(statistics.ovisMilliseconds >= 0);
  CHECK(std::find(progressStages.begin(), progressStages.end(), document_ocr::RecognitionStage::Otsu)
        != progressStages.end());
  CHECK(std::find(progressStages.begin(), progressStages.end(), document_ocr::RecognitionStage::AdaptiveOtsu)
        != progressStages.end());
  CHECK(std::find(progressStages.begin(), progressStages.end(), document_ocr::RecognitionStage::Ovis)
        != progressStages.end());
  REQUIRE(result.size() == 1);
  CHECK(result.first().recognizedWith == models);
  REQUIRE_FALSE(result.first().lines.isEmpty());
  REQUIRE_FALSE(result.first().lines.first().words.isEmpty());
  const auto& word = result.first().lines.first().words.first();
  CHECK(word.text == QStringLiteral("HALL0"));
  CHECK(crop.contains(word.box));

  const int confirmedRequestCount = requestCount;
  ollamaResponse = QByteArrayLiteral("UNRELATED");
  result.clear();
  REQUIRE(document_ocr::recognize(page, crop, models, true, result, error, status, &statistics, progress));
  CHECK(result.isEmpty());
  CHECK(requestCount > confirmedRequestCount);
  CHECK(statistics.confirmedWords == 0);
  CHECK(statistics.rejectedWords == statistics.candidateBoxes);
}

TEST_CASE("GPT-6 Luna JSONL output requires matching page dimensions and in-page boxes", "[document-ocr]") {
  using namespace document_ocr;
  const auto jsonLines = [](const QJsonArray& box, const QJsonArray& dimensions = QJsonArray{300, 200}) {
    const QJsonObject response{
        {QStringLiteral("page_size_px"), dimensions},
        {QStringLiteral("markdown"), QStringLiteral("A line with text.")},
        {QStringLiteral("words"),
         QJsonArray{QJsonObject{{QStringLiteral("text"), QStringLiteral("text")}, {QStringLiteral("bbox_px"), box}}}},
        {QStringLiteral("uncertain"),
         QJsonArray{QJsonObject{{QStringLiteral("best_reading"), QStringLiteral("1")},
                                {QStringLiteral("location"), QStringLiteral("line one")}}}}};
    const QJsonObject event{{QStringLiteral("type"), QStringLiteral("assistant.message")},
                            {QStringLiteral("data"),
                             QJsonObject{{QStringLiteral("model"), QStringLiteral("gpt-6-luna")},
                                         {QStringLiteral("content"),
                                          QString::fromUtf8(QJsonDocument(response).toJson(QJsonDocument::Compact))}}}};
    return QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n';
  };
  const QJsonObject modelMetrics{
      {QStringLiteral("gpt-6-luna"),
       QJsonObject{{QStringLiteral("requests"), QJsonObject{{QStringLiteral("count"), 2}, {QStringLiteral("cost"), 1}}},
                   {QStringLiteral("usage"), QJsonObject{{QStringLiteral("inputTokens"), 100},
                                                         {QStringLiteral("outputTokens"), 30},
                                                         {QStringLiteral("cacheReadTokens"), 10},
                                                         {QStringLiteral("cacheWriteTokens"), 20},
                                                         {QStringLiteral("reasoningTokens"), 5}}}}}};
  const QByteArray usage = QJsonDocument(QJsonObject{{QStringLiteral("currentModel"), QStringLiteral("gpt-6-luna")},
                                                     {QStringLiteral("totalApiDurationMs"), 49000},
                                                     {QStringLiteral("modelMetrics"), modelMetrics}})
                               .toJson(QJsonDocument::Compact);

  GptResult result;
  QString error;
  REQUIRE(
      parseGpt6LunaOutput(jsonLines(QJsonArray{10, 20, 50, 40}), usage, QSize(300, 200), "raster-key", result, error));
  CHECK(result.model == "gpt-6-luna");
  CHECK(result.geometryKey == "raster-key");
  CHECK(result.words.size() == 1);
  CHECK(result.words.first().box == QRect(10, 20, 40, 20));
  CHECK(result.uncertain.size() == 1);
  CHECK(result.usageAvailable);
  CHECK(result.apiMilliseconds == 49000);
  CHECK(result.apiCalls == 2);
  CHECK(result.inputTokens == 100);
  CHECK(result.outputTokens == 30);

  CHECK_FALSE(
      parseGpt6LunaOutput(jsonLines(QJsonArray{10, 20, 301, 40}), usage, QSize(300, 200), "raster-key", result, error));
  CHECK(error.contains("geometry"));
  CHECK_FALSE(parseGpt6LunaOutput(jsonLines(QJsonArray{10, 20, 50, 40}, QJsonArray{301, 200}), usage, QSize(300, 200),
                                  "raster-key", result, error));
  CHECK(error.contains("dimensions"));
}

TEST_CASE("GPT-6 Luna is blocked by the Document OCR local-only preference", "[document-ocr]") {
  using namespace document_ocr;
  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const bool previousLocalOnly = settings.isDocumentOcrLocalOnly();
  struct RestoreLocalOnly {
    ApplicationSettings& settings;
    bool value;
    ~RestoreLocalOnly() { settings.setDocumentOcrLocalOnly(value); }
  } restore{settings, previousLocalOnly};
  REQUIRE(settings.setDocumentOcrLocalOnly(true));

  QImage page(20, 20, QImage::Format_RGB32);
  GptResult result;
  QString error;
  NullTaskStatus status;
  CHECK_FALSE(recognizeWithGpt6Luna(page, QStringLiteral("ces"), QByteArrayLiteral("key"), result, error, status));
  CHECK(error.contains("Use only local models"));
}
