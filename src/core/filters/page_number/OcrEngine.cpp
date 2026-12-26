// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "OcrEngine.h"

#include <core/ApplicationSettings.h>

#include <QBuffer>
#include <QCoreApplication>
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

QString filterCharacters(QString text, const QString& filteredCharacters) {
  text = text.trimmed();
  for (qsizetype i = 0; i < filteredCharacters.size(); ++i) {
    if (filteredCharacters[i].isHighSurrogate() && i + 1 < filteredCharacters.size()
        && filteredCharacters[i + 1].isLowSurrogate()) {
      text.remove(filteredCharacters.mid(i, 2));
      ++i;
    } else {
      text.remove(filteredCharacters[i]);
    }
  }
  return text.trimmed();
}

QString pageNumberToken(const QString& text) {
  static const QRegularExpression pageLabel(QStringLiteral("^[\\p{L}\\p{M}\\p{N}\\p{P}\\p{S}]{1,32}$"));
  return pageLabel.match(text).hasMatch() ? text : QString();
}

}  // namespace

QString OcrEngine::defaultFilteredCharacters() {
  return QString::fromUtf8("-–—.,:;()[]{}");
}

std::vector<OcrCandidate> OcrEngine::parseTsv(const QByteArray& tsv, const QString& filteredCharacters) {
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

    const QString number = pageNumberToken(filterCharacters(columns[11], filteredCharacters));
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
  const ExternalToolSettings tools = ApplicationSettings::getInstance().getExternalToolSettings();
  process.setProcessEnvironment(tools.tesseractEnvironment());
  process.start(tools.tesseractExecutable(), {QStringLiteral("--list-langs")}, QIODevice::ReadOnly);
  if (!process.waitForStarted(5000)) {
    if (errorMessage) {
      *errorMessage = QStringLiteral("Could not start Tesseract (%1): %2")
                          .arg(tools.tesseractExecutable(), process.errorString());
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
                          const std::function<void()>& checkCancelled,
                          const QString& filteredCharacters) {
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
  const ExternalToolSettings tools = ApplicationSettings::getInstance().getExternalToolSettings();
  process.setProcessEnvironment(tools.tesseractEnvironment());
  process.start(
      tools.tesseractExecutable(),
      {QStringLiteral("stdin"), QStringLiteral("stdout"), QStringLiteral("-l"), language, QStringLiteral("--psm"),
       QStringLiteral("7"), QStringLiteral("-c"), QStringLiteral("tessedit_create_tsv=1")},
      QIODevice::ReadWrite);
  if (!process.waitForStarted(5000)) {
    *errorMessage
        = QStringLiteral("Could not start Tesseract (%1): %2").arg(tools.tesseractExecutable(), process.errorString());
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

  if (!output.startsWith("level\tpage_num\t")) {
    *errorMessage = QStringLiteral("Tesseract did not produce valid TSV output.");
    return false;
  }
  *candidates = parseTsv(output, filteredCharacters);
  return true;
}

bool OcrEngine::parseOllamaResponse(const QByteArray& response,
                                    std::vector<OcrCandidate>* candidates,
                                    QString* errorMessage,
                                    const QString& filteredCharacters) {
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

  const QJsonObject apiResponse = apiDocument.object();
  const QString answer = apiResponse.value(QStringLiteral("response")).toString().trimmed();
  static const QRegularExpression noNumberPattern(QStringLiteral("\\bNONE\\b"),
                                                  QRegularExpression::CaseInsensitiveOption);
  if (noNumberPattern.match(answer).hasMatch()) {
    return true;
  }

  const QString filteredAnswer = filterCharacters(answer, filteredCharacters);
  if (!answer.isEmpty() && filteredAnswer.isEmpty()) {
    return true;
  }
  const QString token = pageNumberToken(filteredAnswer);
  if (!token.isEmpty()) {
    candidates->push_back({token, -1.0, QRect()});
    return true;
  }

  static const QRegularExpression numberPattern(QStringLiteral("\\p{Nd}+"));
  const QRegularExpressionMatch numberMatch = numberPattern.match(filteredAnswer);
  if (numberMatch.hasMatch()) {
    const QString number = numberMatch.captured();
    if (number.size() > 32) {
      *errorMessage = QStringLiteral("Qwen returned a page number longer than 32 characters.");
      return false;
    }
    candidates->push_back({number, -1.0, QRect()});
    return true;
  }

  *errorMessage = apiResponse.value(QStringLiteral("done_reason")).toString() == QLatin1String("length")
                      ? QStringLiteral("The Ollama model reached the OCR token limit before returning an answer.")
                      : QStringLiteral("Qwen returned no recognizable page number or letter.");
  return false;
}

bool OcrEngine::recognizeOllama(const QImage& image,
                                const QString& model,
                                std::vector<OcrCandidate>* candidates,
                                QString* errorMessage,
                                const std::function<void()>& checkCancelled,
                                const QString& filteredCharacters) {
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
  requestObject.insert(QStringLiteral("prompt"), QStringLiteral("Read text."));
  requestObject.insert(QStringLiteral("images"), QJsonArray{QString::fromLatin1(imageData.toBase64())});
  requestObject.insert(QStringLiteral("stream"), false);
  requestObject.insert(QStringLiteral("think"), false);
  requestObject.insert(QStringLiteral("options"),
                       QJsonObject{{QStringLiteral("temperature"), 0.0}, {QStringLiteral("num_predict"), -1}});

  const ApplicationSettings& settings = ApplicationSettings::getInstance();
  const int timeoutSeconds = settings.getPageNumberOcrTimeoutSeconds();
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
    if (timer.elapsed() >= timeoutSeconds * 1000) {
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
    *errorMessage = QStringLiteral(
                        "Ollama OCR timed out after %1 seconds. Enter the page number manually or "
                        "increase the timeout in Settings.")
                        .arg(timeoutSeconds);
    return false;
  }

  const QByteArray response = reply->readAll();
  if (reply->error() != QNetworkReply::NoError) {
    if (reply->error() == QNetworkReply::ConnectionRefusedError || reply->error() == QNetworkReply::HostNotFoundError) {
      *errorMessage = QCoreApplication::translate(
                          "page_number::OcrEngine",
                          "Cannot connect to Ollama at %1. Make sure Ollama is running and check the host and port "
                          "in Settings. (%2)")
                          .arg(endpoint.toDisplayString(), reply->errorString());
      reply->deleteLater();
      return false;
    }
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
  return parseOllamaResponse(response, candidates, errorMessage, filteredCharacters);
}

}  // namespace page_number
