// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Engine.h"

#include <core/ApplicationSettings.h>
#include <core/filters/page_number/OcrEngine.h>
#include <foundation/TaskStatus.h>

#include <QBuffer>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <utility>

namespace document_ocr {
namespace {

bool hasClass(const QDomElement& element, const QString& name) {
  return element.attribute(QStringLiteral("class")).simplified().split(QLatin1Char(' ')).contains(name);
}

QRect readBox(const QDomElement& element, const QRect& region) {
  static const QRegularExpression bbox(QStringLiteral(R"((?:^|;)\s*bbox\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s*(?:;|$))"));
  const auto match = bbox.match(element.attribute(QStringLiteral("title")));
  int coord[4];
  for (int i = 0; i < 4; ++i) {
    bool ok;
    coord[i] = match.captured(i + 1).toInt(&ok);
    if (!ok) {
      return {};
    }
  }
  if (coord[2] <= coord[0] || coord[3] <= coord[1] || coord[2] > region.width() || coord[3] > region.height()) {
    return {};
  }
  return QRect(coord[0], coord[1], coord[2] - coord[0], coord[3] - coord[1]).translated(region.topLeft());
}

bool readLine(const QDomElement& element, const QRect& region, Line& line) {
  line.box = readBox(element, region);
  if (!line.box.isValid()) {
    return false;
  }
  static const QRegularExpression baseline(QStringLiteral(R"((?:^|;)\s*baseline\s+([^;\s]+)\s+([^;\s]+)\s*(?:;|$))"));
  const auto match = baseline.match(element.attribute(QStringLiteral("title")));
  if (match.hasMatch()) {
    bool slopeOk, interceptOk;
    line.slope = match.captured(1).toDouble(&slopeOk);
    line.intercept = match.captured(2).toDouble(&interceptOk);
    if (!slopeOk || !interceptOk || !std::isfinite(line.slope) || !std::isfinite(line.intercept)) {
      return false;
    }
  }
  for (auto el = element.firstChildElement(); !el.isNull(); el = el.nextSiblingElement()) {
    if (!hasClass(el, QStringLiteral("ocrx_word"))) {
      continue;
    }
    const QString text = el.text().trimmed();
    if (text.isEmpty()) {
      continue;
    }
    const QRect box = readBox(el, region);
    if (!box.isValid()) {
      return false;
    }
    line.words.append(Word{text, box});
  }
  return true;
}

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

int wordCount(const QList<Paragraph>& paragraphs) {
  int count = 0;
  for (const Paragraph& paragraph : paragraphs) {
    for (const Line& line : paragraph.lines) {
      count += line.words.size();
    }
  }
  return count;
}

QRect doctrBox(const QJsonValue& value, const QSize& size) {
  const QJsonArray corners = value.toArray();
  if (corners.size() != 2 || !corners[0].isArray() || !corners[1].isArray()) {
    return {};
  }
  const QJsonArray first = corners[0].toArray();
  const QJsonArray second = corners[1].toArray();
  if (first.size() != 2 || second.size() != 2 || !first[0].isDouble() || !first[1].isDouble() || !second[0].isDouble()
      || !second[1].isDouble()) {
    return {};
  }
  const double left = first[0].toDouble(), top = first[1].toDouble();
  const double right = second[0].toDouble(), bottom = second[1].toDouble();
  if (!std::isfinite(left) || !std::isfinite(top) || !std::isfinite(right) || !std::isfinite(bottom) || left < 0
      || top < 0 || right > 1 || bottom > 1 || right <= left || bottom <= top) {
    return {};
  }
  const int x = int(std::floor(left * size.width()));
  const int y = int(std::floor(top * size.height()));
  const int x2 = int(std::ceil(right * size.width()));
  const int y2 = int(std::ceil(bottom * size.height()));
  return {x, y, x2 - x, y2 - y};
}

void appendDoctrParagraphs(const Paragraph& block, QList<Paragraph>& paragraphs) {
  if (block.lines.size() < 2) {
    paragraphs.append(block);
    return;
  }

  std::vector<int> lineHeights;
  lineHeights.reserve(size_t(block.lines.size()));
  for (const Line& line : block.lines) {
    lineHeights.push_back(line.box.height());
  }
  std::sort(lineHeights.begin(), lineHeights.end());
  const size_t middle = lineHeights.size() / 2;
  const double medianLineHeight
      = lineHeights.size() % 2 == 0 ? (lineHeights[middle - 1] + lineHeights[middle]) / 2.0 : lineHeights[middle];
  // docTR blocks are layout regions, so large vertical line gaps approximate paragraph boundaries.
  const double paragraphGapThreshold = medianLineHeight * 0.5;

  QList<Paragraph> splitParagraphs;
  Paragraph paragraph = block;
  paragraph.lines.clear();
  paragraph.box = {};
  for (const Line& line : block.lines) {
    if (!paragraph.lines.isEmpty()) {
      const Line& previousLine = paragraph.lines.last();
      const int verticalGap = line.box.y() - previousLine.box.y() - previousLine.box.height();
      if (verticalGap > paragraphGapThreshold) {
        splitParagraphs.append(std::move(paragraph));
        paragraph = block;
        paragraph.lines.clear();
        paragraph.box = {};
      }
    }
    paragraph.lines.append(line);
    paragraph.box = paragraph.box.isEmpty() ? line.box : paragraph.box.united(line.box);
  }

  if (splitParagraphs.isEmpty()) {
    paragraph.box = block.box;
  }
  splitParagraphs.append(std::move(paragraph));
  for (Paragraph& splitParagraph : splitParagraphs) {
    paragraphs.append(std::move(splitParagraph));
  }
}

bool parseNormalizedJson(const QByteArray& json,
                         const QSize& rasterSize,
                         const QString& modelName,
                         const bool confidenceRequired,
                         OcrModelResult& result,
                         QString& error) {
  result = {};
  error.clear();
  QJsonParseError parseError;
  const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
  if (parseError.error != QJsonParseError::NoError) {
    error = QStringLiteral("Invalid %1 JSON: %2").arg(modelName, parseError.errorString());
    return false;
  }
  if (!document.isObject() || rasterSize.isEmpty()) {
    error = QStringLiteral("%1 JSON must be an object and the input raster must not be empty.").arg(modelName);
    return false;
  }
  const QJsonValue pagesValue = document.object().value(QStringLiteral("pages"));
  const QJsonArray pages = pagesValue.toArray();
  if (!pagesValue.isArray() || pages.size() != 1 || !pages.first().isObject()) {
    error = QStringLiteral("%1 must return exactly one page.").arg(modelName);
    return false;
  }
  const QJsonObject page = pages.first().toObject();
  const QJsonArray dimensions = page.value(QStringLiteral("dimensions")).toArray();
  const QJsonValue blocksValue = page.value(QStringLiteral("blocks"));
  if (dimensions.size() != 2 || !dimensions[0].isDouble() || !dimensions[1].isDouble()
      || dimensions[0].toDouble() != rasterSize.height() || dimensions[1].toDouble() != rasterSize.width()
      || !blocksValue.isArray()) {
    error = QStringLiteral("%1 page dimensions or blocks do not match the OCR input.").arg(modelName);
    return false;
  }

  OcrModelResult parsed;
  parsed.model = modelName.toLower();
  const QJsonValue infoValue = document.object().value(parsed.model + QStringLiteral("_info"));
  if (!infoValue.isUndefined()) {
    const QJsonObject info = infoValue.toObject();
    const QJsonValue version = info.value(QStringLiteral("version"));
    if (!infoValue.isObject() || !version.isString()) {
      error = QStringLiteral("Invalid %1 model metadata.").arg(modelName);
      return false;
    }
    parsed.engineVersion = version.toString();
    if (parsed.model == QStringLiteral("doctr")) {
      const QJsonValue detection = info.value(QStringLiteral("detection_model"));
      const QJsonValue recognition = info.value(QStringLiteral("recognition_model"));
      if (!detection.isString() || !recognition.isString()) {
        error = QStringLiteral("Invalid %1 model metadata.").arg(modelName);
        return false;
      }
      parsed.detectionModel = detection.toString();
      parsed.recognitionModel = recognition.toString();
    }
  }

  int blockIndex = 0;
  for (const QJsonValue& blockValue : blocksValue.toArray()) {
    const QJsonObject block = blockValue.toObject();
    const QJsonValue linesValue = block.value(QStringLiteral("lines"));
    Paragraph paragraph;
    paragraph.block = blockIndex++;
    paragraph.recognizedWith = parsed.model;
    paragraph.box = doctrBox(block.value(QStringLiteral("geometry")), rasterSize);
    if (!blockValue.isObject() || paragraph.box.isEmpty() || !linesValue.isArray()) {
      error = QStringLiteral("Invalid %1 block geometry or lines.").arg(modelName);
      return false;
    }
    for (const QJsonValue& lineValue : linesValue.toArray()) {
      const QJsonObject lineObject = lineValue.toObject();
      const QJsonValue wordsValue = lineObject.value(QStringLiteral("words"));
      Line line;
      line.box = doctrBox(lineObject.value(QStringLiteral("geometry")), rasterSize);
      if (!lineValue.isObject() || line.box.isEmpty() || !wordsValue.isArray()) {
        error = QStringLiteral("Invalid %1 line geometry or words.").arg(modelName);
        return false;
      }
      for (const QJsonValue& wordValue : wordsValue.toArray()) {
        const QJsonObject wordObject = wordValue.toObject();
        const QJsonValue text = wordObject.value(QStringLiteral("value"));
        const QJsonValue confidence = wordObject.value(QStringLiteral("confidence"));
        Word word;
        word.box = doctrBox(wordObject.value(QStringLiteral("geometry")), rasterSize);
        if (!wordValue.isObject() || word.box.isEmpty() || !text.isString() || text.toString().isEmpty()
            || (confidenceRequired && !confidence.isDouble())
            || (!confidence.isUndefined()
                && (!confidence.isDouble() || !std::isfinite(confidence.toDouble()) || confidence.toDouble() < 0
                    || confidence.toDouble() > 1))) {
          error = QStringLiteral("Invalid %1 word, geometry or confidence.").arg(modelName);
          return false;
        }
        word.text = text.toString();
        if (confidence.isDouble()) {
          word.confidence = confidence.toDouble();
        }
        line.words.append(std::move(word));
      }
      if (!line.words.isEmpty()) {
        paragraph.lines.append(std::move(line));
      }
    }
    if (!paragraph.lines.isEmpty()) {
      if (parsed.model == QStringLiteral("doctr")) {
        appendDoctrParagraphs(paragraph, parsed.paragraphs);
      } else {
        parsed.paragraphs.append(std::move(paragraph));
      }
    }
  }
  result = std::move(parsed);
  return true;
}

bool runJsonOcr(const QImage& page,
                const QString& executable,
                const QStringList& engineArguments,
                const QString& engineName,
                OcrModelResult& result,
                QString& error,
                const TaskStatus& status,
                bool (*parseResult)(const QByteArray&, const QSize&, OcrModelResult&, QString&)) {
  result = {};
  error.clear();
  status.throwIfCancelled();
  QTemporaryDir directory;
  if (!directory.isValid()) {
    error = QStringLiteral("Could not create temporary files for %1.").arg(engineName);
    return false;
  }
  const QString imagePath = directory.filePath(QStringLiteral("page.png"));
  const QString outputPath = directory.filePath(QStringLiteral("result.json"));
  if (page.isNull() || !page.save(imagePath, "PNG")) {
    error = QStringLiteral("Could not write the temporary %1 input image.").arg(engineName);
    return false;
  }
  status.throwIfCancelled();
  QProcess process;
  ProcessCleanup cleanup(process);
  QStringList arguments{imagePath};
  arguments.append(engineArguments);
  arguments << QStringLiteral("--output") << outputPath;
  process.start(executable, arguments);
  if (!process.waitForStarted(5000)) {
    error = QStringLiteral("Could not start %1 (%2): %3").arg(engineName, executable, process.errorString());
    return false;
  }
  QElapsedTimer timer;
  timer.start();
  while (process.state() != QProcess::NotRunning) {
    status.throwIfCancelled();
    if (timer.elapsed() > 1800000) {
      error = QStringLiteral("%1 timed out after 30 minutes.").arg(engineName);
      return false;
    }
    process.waitForFinished(50);
  }
  if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
    error = QString::fromUtf8(process.readAllStandardError()).trimmed();
    if (error.isEmpty()) {
      error = QStringLiteral("%1 failed (exit code %2): %3")
                  .arg(engineName)
                  .arg(process.exitCode())
                  .arg(process.errorString());
    }
    return false;
  }
  QFile output(outputPath);
  if (!output.open(QIODevice::ReadOnly)) {
    error = QStringLiteral("Could not read the %1 result: %2").arg(engineName, output.errorString());
    return false;
  }
  return parseResult(output.readAll(), page.size(), result, error);
}

bool runTesseractHocr(const QByteArray& imageData,
                      const QRect& region,
                      const QString& languages,
                      const bool singleParagraph,
                      QList<Paragraph>& result,
                      QString& error,
                      const TaskStatus& status) {
  QProcess process;
  ProcessCleanup cleanup(process);
  const ExternalToolSettings tools = ApplicationSettings::getInstance().getExternalToolSettings();
  process.setProcessEnvironment(tools.tesseractEnvironment());
  process.start(
      tools.tesseractExecutable(),
      {QStringLiteral("stdin"), QStringLiteral("stdout"), QStringLiteral("-l"), languages, QStringLiteral("--psm"),
       singleParagraph ? QStringLiteral("6") : QStringLiteral("3"), QStringLiteral("-c"),
       QStringLiteral("thresholding_method=0"), QStringLiteral("-c"), QStringLiteral("tessedit_create_hocr=1")});
  if (!process.waitForStarted(5000)) {
    error
        = QStringLiteral("Could not start Tesseract (%1): %2").arg(tools.tesseractExecutable(), process.errorString());
    return false;
  }
  if (process.write(imageData) != imageData.size()) {
    error = QStringLiteral("Could not send the OCR region to Tesseract.");
    return false;
  }
  process.closeWriteChannel();
  QElapsedTimer timer;
  timer.start();
  while (process.state() != QProcess::NotRunning) {
    status.throwIfCancelled();
    if (timer.elapsed() > 120000) {
      error = QStringLiteral("Tesseract document OCR timed out after 120 seconds.");
      return false;
    }
    process.waitForFinished(50);
  }
  const QByteArray diagnostic = process.readAllStandardError();
  if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0
      || diagnostic.contains("Failed loading language") || diagnostic.contains("Error opening data file")) {
    error = QString::fromUtf8(diagnostic).trimmed();
    if (error.isEmpty()) {
      error = QStringLiteral("Tesseract failed (exit code %1): %2").arg(process.exitCode()).arg(process.errorString());
    }
    return false;
  }
  return parseHocr(process.readAllStandardOutput(), region, languages, result, error);
}

}  // namespace

QStringList installedLanguages(QString& error) {
  QStringList languages = page_number::OcrEngine::availableLanguages(&error);
  languages.removeAll(QStringLiteral("osd"));
  if (languages.isEmpty() && error.isEmpty()) {
    error = QStringLiteral("No Tesseract text recognition models are installed.");
  }
  return languages;
}

bool parseDoctrJson(const QByteArray& json, const QSize& rasterSize, OcrModelResult& result, QString& error) {
  return parseNormalizedJson(json, rasterSize, QStringLiteral("docTR"), true, result, error);
}

bool parsePeroJson(const QByteArray& json, const QSize& rasterSize, OcrModelResult& result, QString& error) {
  return parseNormalizedJson(json, rasterSize, QStringLiteral("PERO"), false, result, error);
}

bool recognizeDoctr(const QImage& page,
                    const QString& executable,
                    OcrModelResult& result,
                    QString& error,
                    const TaskStatus& status) {
  return runJsonOcr(page, executable, {}, QStringLiteral("docTR"), result, error, status, &parseDoctrJson);
}

bool recognizePero(const QImage& page,
                   const QString& executable,
                   const QString& configPath,
                   const QString& device,
                   OcrModelResult& result,
                   QString& error,
                   const TaskStatus& status) {
  if (configPath.trimmed().isEmpty()) {
    result = {};
    error = QStringLiteral("PERO model configuration path is empty.");
    return false;
  }
  if (device != QStringLiteral("cpu") && device != QStringLiteral("gpu")) {
    result = {};
    error = QStringLiteral("PERO device must be either cpu or gpu.");
    return false;
  }
  return runJsonOcr(page, executable, {QStringLiteral("--config"), configPath, QStringLiteral("--device"), device},
                    QStringLiteral("PERO"), result, error, status, &parsePeroJson);
}

bool parseHocr(const QByteArray& hocr,
               const QRect& region,
               const QString& languages,
               QList<Paragraph>& result,
               QString& error) {
  result.clear();
  error.clear();
  QDomDocument doc;
  if (!doc.setContent(hocr)) {
    error = QStringLiteral("Tesseract returned invalid hOCR XML.");
    return false;
  }
  QDomElement page;
  const auto divs = doc.elementsByTagName(QStringLiteral("div"));
  for (int i = 0; i < divs.count(); ++i) {
    if (const auto el = divs.at(i).toElement(); hasClass(el, QStringLiteral("ocr_page"))) {
      page = el;
      break;
    }
  }
  if (page.isNull()) {
    error = QStringLiteral("Tesseract returned no hOCR page.");
    return false;
  }
  QList<Paragraph> parsed;
  int block = 0;
  for (auto area = page.firstChildElement(); !area.isNull(); area = area.nextSiblingElement()) {
    if (!hasClass(area, QStringLiteral("ocr_carea"))) {
      continue;
    }
    ++block;
    for (auto el = area.firstChildElement(); !el.isNull(); el = el.nextSiblingElement()) {
      if (!hasClass(el, QStringLiteral("ocr_par"))) {
        continue;
      }
      Paragraph par;
      par.box = readBox(el, region);
      if (!par.box.isValid()) {
        error = QStringLiteral("Invalid hOCR paragraph bounds.");
        return false;
      }
      par.block = block;
      par.recognizedWith = languages;
      for (auto row = el.firstChildElement(); !row.isNull(); row = row.nextSiblingElement()) {
        if (!hasClass(row, QStringLiteral("ocr_line")) && !hasClass(row, QStringLiteral("ocr_header"))
            && !hasClass(row, QStringLiteral("ocr_caption")) && !hasClass(row, QStringLiteral("ocr_textfloat"))) {
          continue;
        }
        Line line;
        if (!readLine(row, region, line)) {
          error = QStringLiteral("Invalid hOCR line or word geometry.");
          return false;
        }
        if (!line.words.isEmpty()) {
          par.lines.append(std::move(line));
        }
      }
      if (!par.lines.isEmpty()) {
        parsed.append(std::move(par));
      }
    }
  }
  result = std::move(parsed);
  return true;
}

bool recognize(const QImage& page,
               const QRect& region,
               const QString& languages,
               bool singleParagraph,
               QList<Paragraph>& result,
               QString& error,
               const TaskStatus& status,
               RecognitionStatistics* statistics,
               const RecognitionProgressCallback& progress) {
  result.clear();
  error.clear();
  RecognitionStatistics collected;
  QElapsedTimer totalTimer;
  totalTimer.start();
  struct StatisticsFinalizer {
    RecognitionStatistics* target;
    RecognitionStatistics& collected;
    QElapsedTimer& timer;
    ~StatisticsFinalizer() {
      collected.totalMilliseconds = timer.elapsed();
      if (target) {
        *target = collected;
      }
    }
  } statisticsFinalizer{statistics, collected, totalTimer};
  if (statistics) {
    *statistics = {};
  }

  status.throwIfCancelled();
  if (page.isNull() || !region.isValid() || !page.rect().contains(region)) {
    error = QStringLiteral("The OCR region must be inside the page image.");
    return false;
  }
  const auto available = installedLanguages(error);
  status.throwIfCancelled();
  if (!error.isEmpty()) {
    return false;
  }
  for (const QString& name : languages.split(QLatin1Char('+'))) {
    if (name.isEmpty() || !available.contains(name)) {
      error = QStringLiteral("Missing or invalid Tesseract language model: '%1'.").arg(name);
      return false;
    }
  }

  const QImage crop = region == page.rect() ? page : page.copy(region);
  QByteArray imageData;
  QBuffer buffer(&imageData);
  if (!buffer.open(QIODevice::WriteOnly) || !crop.save(&buffer, "PNG")) {
    error = QStringLiteral("Could not encode the OCR region as PNG.");
    return false;
  }

  collected.otsuAttempted = true;
  QElapsedTimer recognitionTimer;
  recognitionTimer.start();
  if (progress) {
    progress(RecognitionStage::Otsu, 0, 1, collected);
  }
  if (!runTesseractHocr(imageData, region, languages, singleParagraph, result, error, status)) {
    collected.otsuMilliseconds = recognitionTimer.elapsed();
    return false;
  }
  collected.otsuMilliseconds = recognitionTimer.elapsed();
  collected.otsuCompleted = true;
  collected.otsuBoxes = wordCount(result);
  collected.candidateBoxes = collected.otsuBoxes;
  collected.totalMilliseconds = totalTimer.elapsed();
  if (progress) {
    progress(RecognitionStage::Otsu, 1, 1, collected);
    progress(RecognitionStage::Complete, 1, 1, collected);
  }
  return true;
}

}  // namespace document_ocr
