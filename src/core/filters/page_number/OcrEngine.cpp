// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "OcrEngine.h"

#include <core/ApplicationSettings.h>

#include <QBuffer>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>

#include <cmath>
#include <exception>

namespace page_number {
namespace {

class ProcessCleanup {
 public:
  explicit ProcessCleanup(QProcess& process) : m_process(process) {}

  ~ProcessCleanup() {
    if (m_process.state() != QProcess::NotRunning) {
      m_process.kill();
      m_process.waitForFinished();
    }
  }

 private:
  QProcess& m_process;
};

QString processError(QProcess& process) {
  QString message = QString::fromUtf8(process.readAllStandardError()).trimmed();
  if (message.isEmpty()) {
    message = process.errorString();
  }
  return message;
}

}  // namespace

std::vector<OcrCandidate> OcrEngine::parseTsv(const QByteArray& tsv) {
  std::vector<OcrCandidate> candidates;
  const QStringList lines = QString::fromUtf8(tsv).split(QLatin1Char('\n'));
  for (int lineIdx = 1; lineIdx < lines.size(); ++lineIdx) {
    const QStringList columns = lines[lineIdx].split(QLatin1Char('\t'));
    if (columns.size() < 12 || columns[0] != QLatin1String("5")) {
      continue;
    }

    bool leftOk = false;
    bool topOk = false;
    bool widthOk = false;
    bool heightOk = false;
    bool confidenceOk = false;
    const int left = columns[6].toInt(&leftOk);
    const int top = columns[7].toInt(&topOk);
    const int width = columns[8].toInt(&widthOk);
    const int height = columns[9].toInt(&heightOk);
    const double confidence = columns[10].toDouble(&confidenceOk);
    if (!leftOk || !topOk || !widthOk || !heightOk || !confidenceOk || !std::isfinite(confidence) || width <= 0
        || height <= 0) {
      continue;
    }

    QString number;
    for (const QChar ch : columns[11]) {
      if (ch >= QLatin1Char('0') && ch <= QLatin1Char('9')) {
        number.append(ch);
      }
    }
    if (number.isEmpty()) {
      continue;
    }

    candidates.push_back({number, confidence, QRect(left, top, width, height)});
  }
  return candidates;
}

QStringList OcrEngine::availableLanguages(QString* errorMessage) {
  if (errorMessage) {
    errorMessage->clear();
  }

  QProcess process;
  process.start(QStringLiteral("tesseract"), {QStringLiteral("--list-langs")}, QIODevice::ReadOnly);
  if (!process.waitForStarted(5000)) {
    if (errorMessage) {
      *errorMessage = QStringLiteral("Tesseract was not found. Install Tesseract OCR and make it available on PATH.");
    }
    return {};
  }
  if (!process.waitForFinished(5000)) {
    process.kill();
    process.waitForFinished();
    if (errorMessage) {
      *errorMessage = QStringLiteral("Tesseract did not respond to --list-langs within 5 seconds.");
    }
    return {};
  }
  if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
    if (errorMessage) {
      *errorMessage = processError(process);
    }
    return {};
  }

  QStringList languages;
  const QStringList lines = QString::fromUtf8(process.readAllStandardOutput()).split(QLatin1Char('\n'));
  for (const QString& line : lines) {
    const QString language = line.trimmed();
    if (language.isEmpty() || language.startsWith(QLatin1String("List of available languages"))) {
      continue;
    }
    languages.push_back(language);
  }
  if (languages.isEmpty() && errorMessage) {
    *errorMessage = QStringLiteral("No Tesseract language data is installed.");
  }
  return languages;
}

bool OcrEngine::recognize(const QImage& image,
                          const QString& language,
                          std::vector<OcrCandidate>* candidates,
                          QString* errorMessage,
                          const std::function<void()>& checkCancelled) {
  if (candidates) {
    candidates->clear();
  }
  if (errorMessage) {
    errorMessage->clear();
  }
  if (!candidates || !errorMessage || image.isNull() || language.trimmed().isEmpty()) {
    if (errorMessage) {
      *errorMessage = QStringLiteral("OCR requires a non-empty image, language, and result output.");
    }
    return false;
  }

  QByteArray imageData;
  QBuffer imageBuffer(&imageData);
  if (!imageBuffer.open(QIODevice::WriteOnly) || !image.save(&imageBuffer, "PNG")) {
    *errorMessage = QStringLiteral("Could not encode the selected page region as PNG.");
    return false;
  }

  QProcess process;
  ProcessCleanup cleanup(process);
  process.start(QStringLiteral("tesseract"),
                {QStringLiteral("stdin"), QStringLiteral("stdout"), QStringLiteral("-l"), language,
                 QStringLiteral("--psm"), QStringLiteral("7"), QStringLiteral("tsv")},
                QIODevice::ReadWrite);
  if (!process.waitForStarted(5000)) {
    *errorMessage = QStringLiteral("Tesseract was not found. Install Tesseract OCR and make it available on PATH.");
    return false;
  }

  if (process.write(imageData) != imageData.size()) {
    *errorMessage = QStringLiteral("Could not send the selected image region to Tesseract.");
    return false;
  }
  process.closeWriteChannel();
  QElapsedTimer timer;
  timer.start();
  while (process.state() != QProcess::NotRunning) {
    if (checkCancelled) {
      checkCancelled();
    }
    if (timer.elapsed() > 30000) {
      process.kill();
      process.waitForFinished();
      *errorMessage = QStringLiteral("Tesseract OCR timed out after 30 seconds.");
      return false;
    }
    process.waitForFinished(50);
  }

  const QByteArray output = process.readAllStandardOutput();
  if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
    *errorMessage = processError(process);
    return false;
  }

  *candidates = parseTsv(output);
  return true;
}

bool OcrEngine::parseOllamaResponse(const QByteArray& response,
                                    std::vector<OcrCandidate>* candidates,
                                    QString* errorMessage) {
  if (candidates) {
    candidates->clear();
  }
  if (errorMessage) {
    errorMessage->clear();
  }
  if (!candidates || !errorMessage) {
    if (errorMessage) {
      *errorMessage = QStringLiteral("Ollama OCR requires result outputs.");
    }
    return false;
  }

  QJsonParseError apiParseError;
  const QJsonDocument apiDocument = QJsonDocument::fromJson(response, &apiParseError);
  if (apiParseError.error != QJsonParseError::NoError || !apiDocument.isObject()) {
    *errorMessage = QStringLiteral("Ollama returned an invalid API response.");
    return false;
  }

  const QString answer = apiDocument.object().value(QStringLiteral("response")).toString().trimmed();
  const int jsonStart = answer.indexOf(QLatin1Char('{'));
  const int jsonEnd = answer.lastIndexOf(QLatin1Char('}'));
  if (jsonStart < 0 || jsonEnd <= jsonStart) {
    *errorMessage = apiDocument.object().value(QStringLiteral("done_reason")).toString() == QLatin1String("length")
                        ? QStringLiteral("The Ollama model reached the OCR token limit before returning an answer.")
                        : QStringLiteral("Qwen returned an invalid OCR result.");
    return false;
  }

  QJsonParseError answerParseError;
  const QJsonDocument answerDocument
      = QJsonDocument::fromJson(answer.mid(jsonStart, jsonEnd - jsonStart + 1).toUtf8(), &answerParseError);
  if (answerParseError.error != QJsonParseError::NoError || !answerDocument.isObject()) {
    *errorMessage = QStringLiteral("Qwen returned malformed OCR JSON.");
    return false;
  }

  const QString number = answerDocument.object().value(QStringLiteral("number")).toString().trimmed();
  if (number.isEmpty() || number.compare(QStringLiteral("NONE"), Qt::CaseInsensitive) == 0) {
    return true;
  }

  static const QRegularExpression numberPattern(QStringLiteral("^[0-9]{1,6}$"));
  if (!numberPattern.match(number).hasMatch()) {
    *errorMessage = QStringLiteral("Qwen returned a result that is not a page number.");
    return false;
  }

  candidates->push_back({number, -1.0, QRect()});
  return true;
}

bool OcrEngine::recognizeOllama(const QImage& image,
                                const QString& model,
                                std::vector<OcrCandidate>* candidates,
                                QString* errorMessage,
                                const std::function<void()>& checkCancelled) {
  if (candidates) {
    candidates->clear();
  }
  if (errorMessage) {
    errorMessage->clear();
  }
  if (!candidates || !errorMessage || image.isNull() || model.trimmed().isEmpty()) {
    if (errorMessage) {
      *errorMessage = QStringLiteral("Ollama OCR requires a non-empty image, model, and result output.");
    }
    return false;
  }

  QByteArray imageData;
  QBuffer imageBuffer(&imageData);
  if (!imageBuffer.open(QIODevice::WriteOnly) || !image.save(&imageBuffer, "PNG")) {
    *errorMessage = QStringLiteral("Could not encode the selected page region as PNG.");
    return false;
  }

  QJsonObject requestObject;
  requestObject.insert(QStringLiteral("model"), model);
  requestObject.insert(
      QStringLiteral("prompt"),
      QStringLiteral("Read the page number visible in this cropped scan. Return exactly one JSON object with the key "
                     "\"number\". Its value must be only the visible ASCII digits, or \"NONE\" if no page number "
                     "is clearly visible. Do not guess, explain, or include other text."));
  requestObject.insert(QStringLiteral("images"), QJsonArray{QString::fromLatin1(imageData.toBase64())});
  requestObject.insert(QStringLiteral("stream"), false);
  requestObject.insert(QStringLiteral("format"), QStringLiteral("json"));
  requestObject.insert(QStringLiteral("think"), false);
  requestObject.insert(QStringLiteral("options"),
                       QJsonObject{{QStringLiteral("temperature"), 0.0}, {QStringLiteral("num_predict"), 4096}});

  const ApplicationSettings& settings = ApplicationSettings::getInstance();
  QUrl endpoint;
  endpoint.setScheme(QStringLiteral("http"));
  endpoint.setHost(settings.getOllamaHost());
  endpoint.setPort(settings.getOllamaPort());
  endpoint.setPath(QStringLiteral("/api/generate"));
  QNetworkAccessManager manager;
  QNetworkRequest request(endpoint);
  request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
  QNetworkReply* const reply = manager.post(request, QJsonDocument(requestObject).toJson(QJsonDocument::Compact));

  QEventLoop eventLoop;
  QElapsedTimer timer;
  timer.start();
  QTimer cancellationTimer;
  cancellationTimer.setInterval(50);
  bool timedOut = false;
  std::exception_ptr cancellationException;
  QObject::connect(reply, &QNetworkReply::finished, &eventLoop, &QEventLoop::quit);
  QObject::connect(&cancellationTimer, &QTimer::timeout, &eventLoop, [&] {
    if (checkCancelled) {
      try {
        checkCancelled();
      } catch (...) {
        cancellationException = std::current_exception();
        reply->abort();
        eventLoop.quit();
        return;
      }
    }
    if (timer.elapsed() >= 10000) {
      timedOut = true;
      reply->abort();
      eventLoop.quit();
    }
  });

  if (!reply->isFinished()) {
    cancellationTimer.start();
    eventLoop.exec();
    cancellationTimer.stop();
  }
  if (cancellationException) {
    reply->deleteLater();
    std::rethrow_exception(cancellationException);
  }
  if (timedOut) {
    reply->deleteLater();
    *errorMessage = QStringLiteral("Ollama OCR timed out after 10 seconds.");
    return false;
  }

  const QByteArray response = reply->readAll();
  if (reply->error() != QNetworkReply::NoError) {
    const int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QString responseText = QString::fromUtf8(response).trimmed();
    *errorMessage
        = QStringLiteral("Ollama request failed (HTTP %1): %2%3")
              .arg(statusCode)
              .arg(reply->errorString(), responseText.isEmpty() ? QString() : QStringLiteral(" — ") + responseText);
    reply->deleteLater();
    return false;
  }
  reply->deleteLater();
  return parseOllamaResponse(response, candidates, errorMessage);
}

}  // namespace page_number
