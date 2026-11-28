// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "OcrEngine.h"

#include <QBuffer>
#include <QElapsedTimer>
#include <QProcess>
#include <QTextStream>

#include <cmath>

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

}  // namespace page_number
