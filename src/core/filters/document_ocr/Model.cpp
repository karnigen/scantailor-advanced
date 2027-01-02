// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Model.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

#include <QHash>
#include <QRegularExpression>
#include <QStringList>
#include <QUuid>
#include <QtGlobal>

namespace document_ocr {
namespace {
struct WordParts {
  QString prefix;
  QString core;
  QString suffix;
};

WordParts splitWord(const QString& text) {
  qsizetype first = 0;
  qsizetype last = text.size();
  while (first < last && !text.at(first).isLetterOrNumber()) {
    ++first;
  }
  while (last > first && !text.at(last - 1).isLetterOrNumber()) {
    --last;
  }
  return {text.left(first), text.mid(first, last - first), text.mid(last)};
}

QString normalizedWord(QString word) {
  word = word.normalized(QString::NormalizationForm_C).toCaseFolded();
  word.replace(QChar(0x2019), QLatin1Char('\''));
  word.replace(QChar(0x2010), QLatin1Char('-'));
  word.replace(QChar(0x2011), QLatin1Char('-'));
  return splitWord(word).core;
}

std::optional<QString> majorityReplacement(const QString& original,
                                           const QString& replacement,
                                           const QStringList& readings) {
  const WordParts source = splitWord(original);
  const WordParts target = splitWord(replacement);
  const QString normalized = normalizedWord(replacement);
  QString prefix;
  QString suffix;
  bool prefixAgrees = true;
  bool suffixAgrees = true;
  int votes = 0;
  for (const QString& reading : readings) {
    if (normalizedWord(reading) != normalized) {
      continue;
    }
    const WordParts parts = splitWord(reading);
    if (votes++ == 0) {
      prefix = parts.prefix;
      suffix = parts.suffix;
    } else {
      prefixAgrees = prefixAgrees && prefix == parts.prefix;
      suffixAgrees = suffixAgrees && suffix == parts.suffix;
    }
  }
  if (votes < 2 || (source.prefix.isEmpty() && !prefixAgrees) || (source.suffix.isEmpty() && !suffixAgrees)) {
    return std::nullopt;
  }
  return (source.prefix.isEmpty() ? prefix : source.prefix) + target.core
         + (source.suffix.isEmpty() ? suffix : source.suffix);
}

QStringList markdownWords(QString markdown,
                          bool preservePunctuation = false,
                          QList<QPair<int, int>>* ranges = nullptr) {
  QList<int> offsets;
  if (ranges) {
    ranges->clear();
    offsets.reserve(markdown.size());
    for (int i = 0; i < markdown.size(); ++i) {
      offsets.append(i);
    }
  }
  const auto replaceMatches = [&](const QRegularExpression& expression, int capture) {
    QString result;
    QList<int> resultOffsets;
    result.reserve(markdown.size());
    if (ranges) {
      resultOffsets.reserve(offsets.size());
    }
    const auto append = [&](qsizetype start, qsizetype length) {
      result.append(markdown.mid(start, length));
      if (ranges) {
        for (qsizetype i = start; i < start + length; ++i) {
          resultOffsets.append(offsets[i]);
        }
      }
    };
    auto matches = expression.globalMatch(markdown);
    qsizetype previous = 0;
    while (matches.hasNext()) {
      const auto match = matches.next();
      append(previous, match.capturedStart() - previous);
      if (capture > 0) {
        append(match.capturedStart(capture), match.capturedLength(capture));
      } else if (capture == 0) {
        result.append(QLatin1Char(' '));
        if (ranges) {
          resultOffsets.append(offsets[match.capturedStart()]);
        }
      }
      previous = match.capturedEnd();
    }
    append(previous, markdown.size() - previous);
    markdown = std::move(result);
    offsets = std::move(resultOffsets);
  };
  replaceMatches(QRegularExpression(QStringLiteral("!\\[[^\\]]*\\]\\([^)]*\\)")), -1);
  replaceMatches(QRegularExpression(QStringLiteral("\\[([^\\]]+)\\]\\([^)]*\\)")), 1);
  replaceMatches(QRegularExpression(QStringLiteral("<[^>]*>")), 0);
  const QRegularExpression words(
      preservePunctuation ? QStringLiteral("[\\p{L}\\p{N}]+(?:°[\\p{L}\\p{N}]+)?(?:['’\\-][\\p{L}\\p{N}]+)*[.,!?;:]*"
                                           "[-‐‑–—]?|[-‐‑–—]")
                          : QStringLiteral("[\\p{L}\\p{N}]+(?:°[\\p{L}\\p{N}]+)?(?:['’\\-][\\p{L}\\p{N}]+)*"));
  QStringList result;
  auto match = words.globalMatch(markdown);
  while (match.hasNext()) {
    const auto word = match.next();
    result.append(word.captured());
    if (ranges) {
      ranges->append({offsets[word.capturedStart()], offsets[word.capturedEnd() - 1] + 1});
    }
  }
  return result;
}

QDomElement boxElement(QDomDocument& doc, const QString& tag, const QRect& box) {
  auto element = doc.createElement(tag);
  element.setAttribute("x", box.x());
  element.setAttribute("y", box.y());
  element.setAttribute("w", box.width());
  element.setAttribute("h", box.height());
  return element;
}

QRect readBox(const QDomElement& element) {
  bool okX, okY, okW, okH;
  const int x = element.attribute("x").toInt(&okX), y = element.attribute("y").toInt(&okY);
  const int w = element.attribute("w").toInt(&okW), h = element.attribute("h").toInt(&okH);
  if (!okX || !okY || !okW || !okH || x < 0 || y < 0 || w <= 0 || h <= 0 || x > std::numeric_limits<int>::max() - w
      || y > std::numeric_limits<int>::max() - h) {
    return {};
  }
  return {x, y, w, h};
}

QDomElement wordElement(QDomDocument& doc, const Word& word) {
  auto element = boxElement(doc, "word", word.box);
  if (word.confidence) {
    element.setAttribute("confidence", QString::number(*word.confidence, 'g', 17));
  }
  element.appendChild(doc.createTextNode(word.text));
  return element;
}

bool readWord(const QDomElement& element, Word& word) {
  word.box = readBox(element);
  word.text = element.text();
  if (word.box.isEmpty()) {
    return false;
  }
  if (element.hasAttribute("confidence")) {
    bool ok;
    const double confidence = element.attribute("confidence").toDouble(&ok);
    if (!ok || !std::isfinite(confidence) || confidence < 0 || confidence > 1) {
      return false;
    }
    word.confidence = confidence;
  }
  return true;
}

void appendParagraphs(QDomElement& parent, const QList<Paragraph>& paragraphs, QDomDocument& doc) {
  for (const Paragraph& p : paragraphs) {
    auto par = boxElement(doc, "paragraph", p.box);
    par.setAttribute("block", p.block);
    par.setAttribute("ocr-language", p.recognizedWith);
    if (!p.languageOverride.isEmpty()) {
      par.setAttribute("language-override", p.languageOverride);
    }
    for (const Line& l : p.lines) {
      auto line = boxElement(doc, "line", l.box);
      line.setAttribute("slope", QString::number(l.slope, 'g', 17));
      line.setAttribute("intercept", QString::number(l.intercept, 'g', 17));
      for (const Word& w : l.words) {
        line.appendChild(wordElement(doc, w));
      }
      par.appendChild(line);
    }
    parent.appendChild(par);
  }
}

bool readParagraphs(const QDomElement& parent, QList<Paragraph>& paragraphs) {
  for (auto par = parent.firstChildElement("paragraph"); !par.isNull(); par = par.nextSiblingElement("paragraph")) {
    Paragraph p;
    p.box = readBox(par);
    if (p.box.isEmpty()) {
      return false;
    }
    p.block = par.attribute("block").toInt();
    p.recognizedWith = par.attribute("ocr-language");
    p.languageOverride = par.attribute("language-override");
    for (auto line = par.firstChildElement("line"); !line.isNull(); line = line.nextSiblingElement("line")) {
      Line l;
      l.box = readBox(line);
      bool okSlope, okIntercept;
      l.slope = line.attribute("slope").toDouble(&okSlope);
      l.intercept = line.attribute("intercept").toDouble(&okIntercept);
      if (l.box.isEmpty() || !okSlope || !okIntercept || !std::isfinite(l.slope) || !std::isfinite(l.intercept)) {
        return false;
      }
      for (auto element = line.firstChildElement("word"); !element.isNull();
           element = element.nextSiblingElement("word")) {
        Word word;
        if (!readWord(element, word)) {
          return false;
        }
        l.words.append(std::move(word));
      }
      p.lines.append(std::move(l));
    }
    paragraphs.append(std::move(p));
  }
  return true;
}

bool readBoolAttribute(const QDomElement& element, const QString& name, bool& value) {
  const QString attribute = element.attribute(name);
  if (attribute != "0" && attribute != "1") {
    return false;
  }
  value = attribute == "1";
  return true;
}

bool readNonNegativeInt(const QDomElement& element, const QString& name, int& value) {
  bool ok;
  const qlonglong parsed = element.attribute(name).toLongLong(&ok);
  if (!ok || parsed < 0 || parsed > std::numeric_limits<int>::max()) {
    return false;
  }
  value = int(parsed);
  return true;
}

bool readNonNegativeLongLong(const QDomElement& element, const QString& name, qint64& value) {
  bool ok;
  const qlonglong parsed = element.attribute(name).toLongLong(&ok);
  if (!ok || parsed < 0) {
    return false;
  }
  value = parsed;
  return true;
}

QDomElement statisticsElement(const RecognitionStatistics& statistics, QDomDocument& doc) {
  auto element = doc.createElement("recognition-statistics");
  element.setAttribute("otsu-attempted", statistics.otsuAttempted ? 1 : 0);
  element.setAttribute("otsu-completed", statistics.otsuCompleted ? 1 : 0);
  element.setAttribute("adaptive-otsu-attempted", statistics.adaptiveOtsuAttempted ? 1 : 0);
  element.setAttribute("adaptive-otsu-completed", statistics.adaptiveOtsuCompleted ? 1 : 0);
  element.setAttribute("ovis-attempted", statistics.ovisAttempted ? 1 : 0);
  element.setAttribute("ovis-completed", statistics.ovisCompleted ? 1 : 0);
  element.setAttribute("otsu-boxes", statistics.otsuBoxes);
  element.setAttribute("adaptive-otsu-boxes", statistics.adaptiveOtsuBoxes);
  element.setAttribute("candidate-boxes", statistics.candidateBoxes);
  element.setAttribute("ovis-requests", statistics.ovisRequests);
  element.setAttribute("confirmed-words", statistics.confirmedWords);
  element.setAttribute("rejected-words", statistics.rejectedWords);
  element.setAttribute("corrected-words", statistics.correctedWords);
  element.setAttribute("otsu-ms", QString::number(statistics.otsuMilliseconds));
  element.setAttribute("adaptive-otsu-ms", QString::number(statistics.adaptiveOtsuMilliseconds));
  element.setAttribute("ovis-ms", QString::number(statistics.ovisMilliseconds));
  element.setAttribute("total-ms", QString::number(statistics.totalMilliseconds));
  return element;
}

bool readStatistics(const QDomElement& element, RecognitionStatistics& statistics) {
  return readBoolAttribute(element, "otsu-attempted", statistics.otsuAttempted)
         && readBoolAttribute(element, "otsu-completed", statistics.otsuCompleted)
         && readBoolAttribute(element, "adaptive-otsu-attempted", statistics.adaptiveOtsuAttempted)
         && readBoolAttribute(element, "adaptive-otsu-completed", statistics.adaptiveOtsuCompleted)
         && readBoolAttribute(element, "ovis-attempted", statistics.ovisAttempted)
         && readBoolAttribute(element, "ovis-completed", statistics.ovisCompleted)
         && readNonNegativeInt(element, "otsu-boxes", statistics.otsuBoxes)
         && readNonNegativeInt(element, "adaptive-otsu-boxes", statistics.adaptiveOtsuBoxes)
         && readNonNegativeInt(element, "candidate-boxes", statistics.candidateBoxes)
         && readNonNegativeInt(element, "ovis-requests", statistics.ovisRequests)
         && readNonNegativeInt(element, "confirmed-words", statistics.confirmedWords)
         && readNonNegativeInt(element, "rejected-words", statistics.rejectedWords)
         && readNonNegativeInt(element, "corrected-words", statistics.correctedWords)
         && readNonNegativeLongLong(element, "otsu-ms", statistics.otsuMilliseconds)
         && readNonNegativeLongLong(element, "adaptive-otsu-ms", statistics.adaptiveOtsuMilliseconds)
         && readNonNegativeLongLong(element, "ovis-ms", statistics.ovisMilliseconds)
         && readNonNegativeLongLong(element, "total-ms", statistics.totalMilliseconds);
}

QDomElement modelResultElement(const OcrModelResult& result, QDomDocument& doc) {
  auto element = doc.createElement("result");
  element.setAttribute("geometry", QString::fromLatin1(result.geometryKey));
  element.setAttribute("model", result.model);
  if (!result.engineVersion.isEmpty()) {
    element.setAttribute("engine-version", result.engineVersion);
  }
  if (!result.detectionModel.isEmpty()) {
    element.setAttribute("detection-model", result.detectionModel);
  }
  if (!result.recognitionModel.isEmpty()) {
    element.setAttribute("recognition-model", result.recognitionModel);
  }
  if (!result.rasterSize.isEmpty()) {
    element.setAttribute("raster-width", result.rasterSize.width());
    element.setAttribute("raster-height", result.rasterSize.height());
  }
  if (result.rasterDpiX > 0 && result.rasterDpiY > 0) {
    element.setAttribute("raster-dpi-x", result.rasterDpiX);
    element.setAttribute("raster-dpi-y", result.rasterDpiY);
  }
  element.setAttribute("usage-available", result.usageAvailable ? 1 : 0);
  element.setAttribute("usage-error", result.usageError);
  element.setAttribute("elapsed-ms", QString::number(result.elapsedMilliseconds));
  element.setAttribute("api-ms", QString::number(result.apiMilliseconds));
  element.setAttribute("input-tokens", QString::number(result.inputTokens));
  element.setAttribute("output-tokens", QString::number(result.outputTokens));
  element.setAttribute("cache-read-tokens", QString::number(result.cacheReadTokens));
  element.setAttribute("cache-write-tokens", QString::number(result.cacheWriteTokens));
  element.setAttribute("reasoning-tokens", QString::number(result.reasoningTokens));
  element.setAttribute("api-calls", result.apiCalls);
  element.setAttribute("premium-request-cost", result.premiumRequestCost);

  auto markdown = doc.createElement("markdown");
  markdown.appendChild(doc.createTextNode(result.markdown));
  element.appendChild(markdown);
  auto words = doc.createElement("words");
  for (const Word& word : result.words) {
    words.appendChild(wordElement(doc, word));
  }
  element.appendChild(words);
  if (!result.paragraphs.isEmpty()) {
    auto paragraphs = doc.createElement("paragraphs");
    appendParagraphs(paragraphs, result.paragraphs, doc);
    element.appendChild(paragraphs);
  }
  auto uncertain = doc.createElement("uncertain");
  for (const UncertainReading& reading : result.uncertain) {
    auto readingElement = doc.createElement("reading");
    readingElement.setAttribute("best-reading", reading.bestReading);
    readingElement.setAttribute("location", reading.location);
    uncertain.appendChild(readingElement);
  }
  element.appendChild(uncertain);
  return element;
}

bool readOptionalLongLong(const QDomElement& element, const QString& name, qint64& value) {
  return !element.hasAttribute(name) || readNonNegativeLongLong(element, name, value);
}

bool readOptionalInt(const QDomElement& element, const QString& name, int& value) {
  return !element.hasAttribute(name) || readNonNegativeInt(element, name, value);
}

bool readModelResult(const QDomElement& element, OcrModelResult& result) {
  result.geometryKey = element.attribute("geometry").toLatin1();
  result.model = element.attribute("model");
  result.engineVersion = element.attribute("engine-version");
  result.detectionModel = element.attribute("detection-model");
  result.recognitionModel = element.attribute("recognition-model");
  bool rasterWidthOk = true;
  bool rasterHeightOk = true;
  bool rasterDpiXOk = true;
  bool rasterDpiYOk = true;
  result.rasterSize.setWidth(element.attribute("raster-width").toInt(&rasterWidthOk));
  result.rasterSize.setHeight(element.attribute("raster-height").toInt(&rasterHeightOk));
  result.rasterDpiX = element.attribute("raster-dpi-x").toInt(&rasterDpiXOk);
  result.rasterDpiY = element.attribute("raster-dpi-y").toInt(&rasterDpiYOk);
  if ((element.hasAttribute("raster-width") && (!rasterWidthOk || result.rasterSize.width() < 0))
      || (element.hasAttribute("raster-height") && (!rasterHeightOk || result.rasterSize.height() < 0))
      || (element.hasAttribute("raster-dpi-x") && (!rasterDpiXOk || result.rasterDpiX < 0))
      || (element.hasAttribute("raster-dpi-y") && (!rasterDpiYOk || result.rasterDpiY < 0))) {
    return false;
  }
  if (result.model.isEmpty()
      || (element.hasAttribute("usage-available")
          && !readBoolAttribute(element, "usage-available", result.usageAvailable))
      || !readOptionalLongLong(element, "elapsed-ms", result.elapsedMilliseconds)
      || !readOptionalLongLong(element, "api-ms", result.apiMilliseconds)
      || !readOptionalLongLong(element, "input-tokens", result.inputTokens)
      || !readOptionalLongLong(element, "output-tokens", result.outputTokens)
      || !readOptionalLongLong(element, "cache-read-tokens", result.cacheReadTokens)
      || !readOptionalLongLong(element, "cache-write-tokens", result.cacheWriteTokens)
      || !readOptionalLongLong(element, "reasoning-tokens", result.reasoningTokens)
      || !readOptionalInt(element, "api-calls", result.apiCalls)
      || !readOptionalInt(element, "premium-request-cost", result.premiumRequestCost)) {
    return false;
  }
  result.usageError = element.attribute("usage-error");
  result.markdown = element.firstChildElement("markdown").text();
  const auto words = element.firstChildElement("words");
  if (!words.isNull()) {
    for (auto word = words.firstChildElement("word"); !word.isNull(); word = word.nextSiblingElement("word")) {
      Word parsed;
      if (!readWord(word, parsed) || parsed.text.isEmpty()) {
        return false;
      }
      result.words.append(std::move(parsed));
    }
  }
  if (!readParagraphs(element.firstChildElement("paragraphs"), result.paragraphs)) {
    return false;
  }
  const auto uncertain = element.firstChildElement("uncertain");
  for (auto reading = uncertain.firstChildElement("reading"); !reading.isNull();
       reading = reading.nextSiblingElement("reading")) {
    if (!reading.hasAttribute("best-reading") || !reading.hasAttribute("location")) {
      return false;
    }
    result.uncertain.append({reading.attribute("best-reading"), reading.attribute("location")});
  }
  return true;
}

QString attemptStatusName(const OcrAttemptStatus status) {
  switch (status) {
    case OcrAttemptStatus::NotAttempted:
      return QStringLiteral("not-attempted");
    case OcrAttemptStatus::TextFound:
      return QStringLiteral("text-found");
    case OcrAttemptStatus::NoText:
      return QStringLiteral("no-text");
    case OcrAttemptStatus::Failed:
      return QStringLiteral("failed");
  }
  return {};
}

std::optional<OcrAttemptStatus> parseAttemptStatus(const QString& value) {
  if (value == QStringLiteral("not-attempted")) {
    return OcrAttemptStatus::NotAttempted;
  }
  if (value == QStringLiteral("text-found")) {
    return OcrAttemptStatus::TextFound;
  }
  if (value == QStringLiteral("no-text")) {
    return OcrAttemptStatus::NoText;
  }
  if (value == QStringLiteral("failed")) {
    return OcrAttemptStatus::Failed;
  }
  return std::nullopt;
}
}  // namespace

void preserveCurrentModelResult(Page& page) {
  if (page.model.isEmpty() || page.paragraphs.isEmpty()
      || page.modelResults.find(page.model) != page.modelResults.end()) {
    return;
  }
  OcrModelResult result;
  result.model = page.model;
  result.geometryKey = page.geometryKey;
  result.rasterSize = page.rasterSize;
  result.rasterDpiX = page.rasterDpiX;
  result.rasterDpiY = page.rasterDpiY;
  result.elapsedMilliseconds = page.recognitionStatistics.totalMilliseconds;
  QStringList paragraphs;
  for (const Paragraph& paragraph : page.paragraphs) {
    QStringList lines;
    for (const Line& line : paragraph.lines) {
      QStringList words;
      for (const Word& word : line.words) {
        words.append(word.text);
        result.words.append(word);
      }
      lines.append(words.join(QLatin1Char(' ')));
    }
    paragraphs.append(lines.join(QLatin1Char('\n')));
  }
  result.markdown = paragraphs.join(QStringLiteral("\n\n"));
  page.modelResults.emplace(result.model, std::move(result));
}

bool hasOcrResult(const Page& page) {
  return !page.paragraphs.isEmpty() || !page.modelResults.empty();
}

bool hasModelText(const Page& page, const QString& model) {
  if (model == QStringLiteral("tesseract")) {
    if (!page.paragraphs.isEmpty()) {
      return true;
    }
    for (const auto& entry : page.modelResults) {
      if (entry.first.startsWith(model) && !entry.second.paragraphs.isEmpty()) {
        return true;
      }
    }
    return false;
  }
  const auto result = page.modelResults.find(model);
  return result != page.modelResults.end()
         && (!result->second.paragraphs.isEmpty()
             || (model == QStringLiteral("chandra") && !result->second.markdown.trimmed().isEmpty()));
}

OcrAttemptStatus modelAttemptStatus(const Page& page, const QString& model) {
  if (model == QStringLiteral("tesseract")) {
    if (page.lastOcrAttempt != OcrAttemptStatus::NotAttempted) {
      return page.lastOcrAttempt;
    }
  } else {
    const auto attempt = page.modelAttempts.find(model);
    if (attempt != page.modelAttempts.end()) {
      return attempt->second;
    }
  }
  return hasModelText(page, model) ? OcrAttemptStatus::TextFound : OcrAttemptStatus::NotAttempted;
}

void setModelAttemptStatus(Page& page, const QString& model, const OcrAttemptStatus status) {
  if (model == QStringLiteral("tesseract")) {
    page.lastOcrAttempt = status;
  } else if (status == OcrAttemptStatus::NotAttempted) {
    page.modelAttempts.erase(model);
  } else {
    page.modelAttempts.insert_or_assign(model, status);
  }
}

QString outputModelId(const OutputModel model) {
  switch (model) {
    case OutputModel::Tesseract:
      return QStringLiteral("tesseract");
    case OutputModel::DocTR:
      return QStringLiteral("doctr");
    case OutputModel::Pero:
      return QStringLiteral("pero");
  }
  return {};
}

QString outputModelName(const OutputModel model) {
  switch (model) {
    case OutputModel::Tesseract:
      return QStringLiteral("Tesseract");
    case OutputModel::DocTR:
      return QStringLiteral("docTR");
    case OutputModel::Pero:
      return QStringLiteral("PERO");
  }
  return {};
}

std::optional<ConsensusReading> resolveConsensusReading(const QStringList& readings,
                                                        const QStringList& contextBefore,
                                                        const QStringList& contextAfter,
                                                        const QString& chandraMarkdown) {
  for (const QString& reading : readings) {
    const QString normalized = normalizedWord(reading);
    if (normalized.isEmpty()) {
      continue;
    }
    int votes = 0;
    for (const QString& candidate : readings) {
      if (normalizedWord(candidate) == normalized) {
        ++votes;
      }
    }
    if (votes >= 2 && votes * 2 > readings.size()) {
      return ConsensusReading{reading, ConsensusSource::OcrMajority, votes};
    }
  }

  const qsizetype contextCount
      = std::min<qsizetype>(3, contextBefore.size()) + std::min<qsizetype>(3, contextAfter.size());
  const qsizetype requiredMatches = std::min<qsizetype>(3, contextCount);
  if (chandraMarkdown.isEmpty() || requiredMatches < 2) {
    return std::nullopt;
  }

  const QStringList words = markdownWords(chandraMarkdown);
  qsizetype bestIndex = -1;
  qsizetype bestScore = requiredMatches - 1;
  bool ambiguous = false;
  for (qsizetype index = 0; index < words.size(); ++index) {
    qsizetype beforeMatches = 0;
    const qsizetype beforeLimit = std::min<qsizetype>(3, contextBefore.size());
    for (qsizetype offset = 0; offset < beforeLimit && index > offset; ++offset) {
      if (normalizedWord(words[index - offset - 1])
          != normalizedWord(contextBefore[contextBefore.size() - offset - 1])) {
        break;
      }
      ++beforeMatches;
    }

    qsizetype afterMatches = 0;
    const qsizetype afterLimit = std::min<qsizetype>(3, contextAfter.size());
    for (qsizetype offset = 0; offset < afterLimit && index + offset + 1 < words.size(); ++offset) {
      if (normalizedWord(words[index + offset + 1]) != normalizedWord(contextAfter[offset])) {
        break;
      }
      ++afterMatches;
    }
    const qsizetype score = beforeMatches + afterMatches;
    if (score < requiredMatches) {
      continue;
    }
    if (score > bestScore) {
      bestIndex = index;
      bestScore = score;
      ambiguous = false;
    } else if (score == bestScore) {
      ambiguous = true;
    }
  }
  if (bestIndex < 0 || ambiguous) {
    return std::nullopt;
  }
  return ConsensusReading{words[bestIndex], ConsensusSource::ChandraMarkdown, 0};
}

QStringList alignChandraWords(const QStringList& outputWords,
                              const QString& markdown,
                              QList<QPair<int, int>>* markdownRanges) {
  QList<QPair<int, int>> wordRanges;
  const QStringList chandraWords = markdownWords(markdown, true, markdownRanges ? &wordRanges : nullptr);
  if (markdownRanges) {
    markdownRanges->clear();
    markdownRanges->reserve(outputWords.size());
  }
  const auto key = [](const QString& before, const QString& after) {
    const QString left = normalizedWord(before);
    const QString right = normalizedWord(after);
    return left.isEmpty() || right.isEmpty() ? QString() : left + QChar(0) + right;
  };
  const auto neighbors = [](const QStringList& words) {
    std::vector<int> previous(words.size(), -1);
    std::vector<int> next(words.size(), -1);
    int neighbor = -1;
    for (int i = 0; i < words.size(); ++i) {
      previous[std::size_t(i)] = neighbor;
      if (!normalizedWord(words[i]).isEmpty()) {
        neighbor = i;
      }
    }
    neighbor = -1;
    for (int i = int(words.size()) - 1; i >= 0; --i) {
      next[std::size_t(i)] = neighbor;
      if (!normalizedWord(words[i]).isEmpty()) {
        neighbor = i;
      }
    }
    return std::pair{std::move(previous), std::move(next)};
  };
  const auto [previous, next] = neighbors(outputWords);
  const auto [chandraPrevious, chandraNext] = neighbors(chandraWords);
  QHash<QString, int> chandraContexts;
  for (int i = 0; i < chandraWords.size(); ++i) {
    const int before = chandraPrevious[std::size_t(i)];
    const int after = chandraNext[std::size_t(i)];
    if (before < 0 || after < 0 || normalizedWord(chandraWords[i]).isEmpty()) {
      continue;
    }
    const QString context = key(chandraWords[before], chandraWords[after]);
    if (!context.isEmpty()) {
      auto it = chandraContexts.find(context);
      if (it == chandraContexts.end()) {
        chandraContexts.insert(context, i);
      } else {
        *it = -1;
      }
    }
  }
  QHash<QString, int> outputContexts;
  for (int i = 0; i < outputWords.size(); ++i) {
    const int before = previous[std::size_t(i)];
    const int after = next[std::size_t(i)];
    if (before < 0 || after < 0 || normalizedWord(outputWords[i]).isEmpty()) {
      continue;
    }
    const QString context = key(outputWords[before], outputWords[after]);
    if (!context.isEmpty()) {
      ++outputContexts[context];
    }
  }
  QStringList aligned;
  aligned.reserve(outputWords.size());
  for (int i = 0; i < outputWords.size(); ++i) {
    const int before = previous[std::size_t(i)];
    const int after = next[std::size_t(i)];
    if (before < 0 || after < 0 || normalizedWord(outputWords[i]).isEmpty()) {
      aligned.append(QString());
      if (markdownRanges) {
        markdownRanges->append({-1, -1});
      }
      continue;
    }
    const QString context = key(outputWords[before], outputWords[after]);
    const int match = chandraContexts.value(context, -1);
    const bool found = !context.isEmpty() && outputContexts.value(context) == 1 && match >= 0;
    aligned.append(found ? chandraWords[match] : QString());
    if (markdownRanges) {
      markdownRanges->append(found ? wordRanges[match] : QPair<int, int>{-1, -1});
    }
  }
  return aligned;
}

QList<ChandraGroupReading> alignChandraGroups(const QStringList& outputWords, const QString& markdown, bool* tooLarge) {
  if (tooLarge) {
    *tooLarge = false;
  }
  struct Candidate {
    int start;
    int count;
    int left;
    int right;
    int score;
    QString text;
  };
  QList<QPair<int, int>> wordRanges;
  const QStringList words = markdownWords(markdown, true, &wordRanges);
  QList<QPair<int, int>> singleRanges;
  const QStringList singleReadings = alignChandraWords(outputWords, markdown, &singleRanges);
  const auto contextKey = [](const QString& left, const QString& right) {
    const QString a = normalizedWord(left);
    const QString b = normalizedWord(right);
    return a.isEmpty() || b.isEmpty() ? QString() : a + QChar(0) + b;
  };
  QHash<QString, QList<std::pair<int, int>>> contexts;
  for (int left = 0; left < words.size(); ++left) {
    for (int gap = 1; gap <= 3 && left + gap + 1 < words.size(); ++gap) {
      const int right = left + gap + 1;
      const QString key = contextKey(words[left], words[right]);
      if (!key.isEmpty()) {
        contexts[key].append({left, right});
      }
    }
  }
  std::vector<Candidate> candidates;
  qint64 examined = 0;
  for (int start = 1; start + 1 < outputWords.size(); ++start) {
    for (int count = 1; count <= 3 && start + count < outputWords.size(); ++count) {
      const QString key = contextKey(outputWords[start - 1], outputWords[start + count]);
      if (key.isEmpty()) {
        continue;
      }
      for (const auto& [left, right] : contexts.value(key)) {
        if (++examined > 2000000 || candidates.size() >= 2048) {
          if (tooLarge) {
            *tooLarge = true;
          }
          return {};
        }
        if (right - left - 1 == count) {
          continue;
        }
        bool conflictsWithSingle = false;
        for (int i = start; i < start + count; ++i) {
          if (singleRanges[i].first >= 0 && normalizedWord(singleReadings[i]) == normalizedWord(outputWords[i])
              && (singleRanges[i].second <= wordRanges[left + 1].first
                  || singleRanges[i].first >= wordRanges[right - 1].second)) {
            conflictsWithSingle = true;
            break;
          }
        }
        if (conflictsWithSingle) {
          continue;
        }
        int score = 2;
        for (int offset = 2; offset <= 3 && start >= offset && left >= offset - 1; ++offset) {
          if (normalizedWord(outputWords[start - offset]) != normalizedWord(words[left - offset + 1])) {
            break;
          }
          ++score;
        }
        for (int offset = 1;
             offset <= 2 && start + count + offset < outputWords.size() && right + offset < words.size(); ++offset) {
          if (normalizedWord(outputWords[start + count + offset]) != normalizedWord(words[right + offset])) {
            break;
          }
          ++score;
        }
        const QString candidate = words.mid(left + 1, right - left - 1).join(QLatin1Char(' '));
        if (outputWords.mid(start, count).join(QLatin1Char(' ')) != candidate
            || (count == 1 && outputWords[start].contains(QLatin1Char(' ')))) {
          candidates.push_back({start, count, left, right, score, candidate});
        }
      }
    }
  }
  QList<ChandraGroupReading> result;
  for (int i = 0; i < int(candidates.size()); ++i) {
    const auto& candidate = candidates[std::size_t(i)];
    bool unique = true;
    for (int j = 0; j < int(candidates.size()); ++j) {
      if (i == j) {
        continue;
      }
      const auto& other = candidates[std::size_t(j)];
      const bool overlaps
          = candidate.start < other.start + other.count && other.start < candidate.start + candidate.count;
      const bool sharedChandra = candidate.left + 1 < other.right && other.left + 1 < candidate.right;
      if ((overlaps || sharedChandra)
          && (other.score > candidate.score || (other.score == candidate.score && other.count <= candidate.count))) {
        unique = false;
        break;
      }
    }
    if (unique) {
      result.append({candidate.start, candidate.count, candidate.text, wordRanges[candidate.left + 1].first,
                     wordRanges[candidate.right - 1].second});
    }
  }
  return result;
}

int applyOcrMajority(Page& page, const QByteArray& geometryKey) {
  if (geometryKey.isEmpty() || page.confirmed || page.stale || page.geometryKey != geometryKey
      || !page.model.startsWith(QStringLiteral("tesseract")) || outputModelForPage(page) != OutputModel::Tesseract) {
    return 0;
  }
  const auto original = page.modelResults.find(QStringLiteral("tesseract"));
  if (original == page.modelResults.end() || original->second.geometryKey != geometryKey
      || original->second.paragraphs.size() != page.paragraphs.size()) {
    return 0;
  }
  const auto collectWords = [](const QList<Paragraph>& paragraphs) {
    QList<const Word*> words;
    for (const Paragraph& paragraph : paragraphs) {
      for (const Line& line : paragraph.lines) {
        for (const Word& word : line.words) {
          words.append(&word);
        }
      }
    }
    return words;
  };
  const QList<const Word*> sourceWords = collectWords(original->second.paragraphs);
  QList<QList<const Word*>> otherModels;
  double comparisons = 0;
  for (const QString& name : {QStringLiteral("doctr"), QStringLiteral("pero")}) {
    const auto model = page.modelResults.find(name);
    if (model == page.modelResults.end() || model->second.geometryKey != geometryKey) {
      continue;
    }
    const QList<const Word*> words = collectWords(model->second.paragraphs);
    if (words.isEmpty()) {
      continue;
    }
    comparisons += double(sourceWords.size()) * (2 * double(words.size()) + double(sourceWords.size()));
    otherModels.append(words);
  }
  if (comparisons > 50000000) {
    return -1;
  }
  const auto coverage = [](const QRect& a, const QRect& b) {
    const QRect intersection = a.intersected(b);
    if (a.isEmpty() || b.isEmpty() || intersection.isEmpty()) {
      return std::pair<double, double>{0, 0};
    }
    const double overlap = double(intersection.width()) * intersection.height();
    return std::pair<double, double>{overlap / (double(a.width()) * a.height()),
                                     overlap / (double(b.width()) * b.height())};
  };
  const auto uniqueMatch
      = [&coverage, &sourceWords](const Word* source, const QList<const Word*>& candidates) -> const Word* {
    const Word* match = nullptr;
    for (const Word* candidate : candidates) {
      const auto [sourceCoverage, candidateCoverage] = coverage(source->box, candidate->box);
      if (sourceCoverage >= 0.5 && candidateCoverage >= 0.5) {
        if (match) {
          return nullptr;
        }
        match = candidate;
      }
    }
    if (match) {
      // Weaker secondary overlaps can indicate a split or merged word.
      for (const Word* other : candidates) {
        const auto [sourceCoverage, candidateCoverage] = coverage(source->box, other->box);
        if (other != match && sourceCoverage >= 0.2 && candidateCoverage >= 0.5) {
          return nullptr;
        }
      }
      for (const Word* other : sourceWords) {
        const auto [candidateCoverage, sourceCoverage] = coverage(match->box, other->box);
        if (other != source && candidateCoverage >= 0.2 && sourceCoverage >= 0.5) {
          return nullptr;
        }
      }
    }
    return match;
  };
  int changed = 0;
  for (qsizetype p = 0; p < page.paragraphs.size(); ++p) {
    const Paragraph& oldParagraph = original->second.paragraphs[p];
    Paragraph& currentParagraph = page.paragraphs[p];
    if (oldParagraph.lines.size() != currentParagraph.lines.size()) {
      continue;
    }
    for (qsizetype l = 0; l < currentParagraph.lines.size(); ++l) {
      const Line& oldLine = oldParagraph.lines[l];
      Line& currentLine = currentParagraph.lines[l];
      if (oldLine.words.size() != currentLine.words.size()) {
        continue;
      }
      for (qsizetype w = 0; w < currentLine.words.size(); ++w) {
        const Word& source = oldLine.words[w];
        Word& current = currentLine.words[w];
        if (source.box != current.box || source.text != current.text || normalizedWord(current.text).isEmpty()) {
          continue;
        }
        QStringList readings{source.text};
        for (const auto& words : otherModels) {
          if (const Word* match = uniqueMatch(&source, words)) {
            readings.append(match->text);
          }
        }
        const auto consensus = resolveConsensusReading(readings, {}, {}, {});
        if (consensus && normalizedWord(consensus->text) != normalizedWord(current.text)) {
          if (const auto replacement = majorityReplacement(current.text, consensus->text, readings)) {
            current.text = *replacement;
            ++changed;
          }
        }
      }
    }
  }
  return changed;
}

OutputModel outputModelForPage(const Page& page) {
  if (page.outputModel) {
    return *page.outputModel;
  }
  if (page.confirmed && page.model.startsWith(QStringLiteral("doctr"))) {
    return OutputModel::DocTR;
  }
  if (page.confirmed && page.model.startsWith(QStringLiteral("pero"))) {
    return OutputModel::Pero;
  }
  const auto doctr = page.modelResults.find(QStringLiteral("doctr"));
  const bool hasDoctrText = doctr != page.modelResults.end() && !doctr->second.paragraphs.isEmpty();
  const auto pero = page.modelResults.find(QStringLiteral("pero"));
  const bool hasPeroText = pero != page.modelResults.end() && !pero->second.paragraphs.isEmpty();
  const auto tesseract = page.modelResults.find(QStringLiteral("tesseract"));
  const bool hasTesseractText
      = !page.paragraphs.isEmpty() || (tesseract != page.modelResults.end() && !tesseract->second.paragraphs.isEmpty());
  if (!hasTesseractText) {
    if (page.model.startsWith(QStringLiteral("pero")) && hasPeroText) {
      return OutputModel::Pero;
    }
    if (page.model.startsWith(QStringLiteral("doctr")) && hasDoctrText) {
      return OutputModel::DocTR;
    }
    if (hasDoctrText) {
      return OutputModel::DocTR;
    }
    if (hasPeroText) {
      return OutputModel::Pero;
    }
    if (page.lastOcrAttempt == OcrAttemptStatus::NoText) {
      return OutputModel::DocTR;
    }
  }
  return OutputModel::Tesseract;
}

namespace {
QByteArray outputGeometryKey(const Page& page);

int typicalWordHeight(const Line& line) {
  std::vector<int> heights;
  for (const Word& word : line.words) {
    if (!word.text.isEmpty() && !word.box.isEmpty()) {
      heights.push_back(word.box.height());
    }
  }
  if (heights.empty()) {
    return 0;
  }
  const auto middle = heights.begin() + heights.size() / 2;
  std::nth_element(heights.begin(), middle, heights.end());
  int height = *middle;
  if (heights.size() % 2 == 0) {
    height = (*std::max_element(heights.begin(), middle) + height + 1) / 2;
  }
  return height;
}

void appendOutputAddition(QList<Paragraph>& paragraphs,
                          const QString& text,
                          const QRect& box,
                          const QString& stableId) {
  int bestParagraph = -1;
  int bestLine = -1;
  int bestCenterDistance = std::numeric_limits<int>::max();
  for (int p = 0; p < paragraphs.size(); ++p) {
    for (int l = 0; l < paragraphs[p].lines.size(); ++l) {
      const QRect& lineBox = paragraphs[p].lines[l].box;
      const int overlap = std::min(box.bottom(), lineBox.bottom()) - std::max(box.top(), lineBox.top()) + 1;
      if (overlap <= 0 || overlap * 2 < std::min(box.height(), lineBox.height())) {
        continue;
      }
      const int centerDistance = std::abs(box.center().y() - lineBox.center().y());
      if (centerDistance < bestCenterDistance) {
        bestCenterDistance = centerDistance;
        bestParagraph = p;
        bestLine = l;
      }
    }
  }
  if (bestParagraph >= 0) {
    Line& line = paragraphs[bestParagraph].lines[bestLine];
    QRect outputBox = box;
    const int height = std::max(outputBox.height(), typicalWordHeight(line));
    if (height > outputBox.height()) {
      outputBox.setY(outputBox.bottom() - height + 1);
      outputBox.setHeight(height);
    }
    const QRect previousBox = line.box;
    const auto position = std::upper_bound(line.words.begin(), line.words.end(), box.left(),
                                           [](const int left, const Word& word) { return left < word.box.left(); });
    Word added{text, outputBox};
    added.stableId = stableId;
    line.words.insert(int(position - line.words.begin()), std::move(added));
    const QRect expandedBox = previousBox.united(outputBox);
    line.intercept
        += previousBox.bottom() - expandedBox.bottom() + line.slope * (expandedBox.left() - previousBox.left());
    line.box = expandedBox;
    paragraphs[bestParagraph].box |= outputBox;
    return;
  }

  Word added{text, box};
  added.stableId = stableId;
  Line newLine{box, 0, 0, {std::move(added)}};
  int paragraphIndex = -1;
  int paragraphDistance = std::numeric_limits<int>::max();
  for (int p = 0; p < paragraphs.size(); ++p) {
    const QRect& paragraphBox = paragraphs[p].box;
    const int overlap = std::min(box.bottom(), paragraphBox.bottom()) - std::max(box.top(), paragraphBox.top()) + 1;
    if (overlap <= 0) {
      continue;
    }
    const int distance = std::abs(box.center().y() - paragraphBox.center().y());
    if (distance < paragraphDistance) {
      paragraphDistance = distance;
      paragraphIndex = p;
    }
  }
  if (paragraphIndex < 0) {
    paragraphs.append(Paragraph{box, {}, {}, {newLine}});
    return;
  }
  Paragraph& paragraph = paragraphs[paragraphIndex];
  const auto linePosition = std::upper_bound(paragraph.lines.begin(), paragraph.lines.end(), box.top(),
                                             [](const int top, const Line& line) { return top < line.box.top(); });
  paragraph.lines.insert(int(linePosition - paragraph.lines.begin()), std::move(newLine));
  paragraph.box |= box;
}

QList<Paragraph> uncorrectedOutputParagraphs(const Page& page) {
  QList<Paragraph> paragraphs;
  const OutputModel outputModel = outputModelForPage(page);
  const QString modelId = outputModelId(outputModel);
  if (outputModel != OutputModel::Tesseract) {
    const auto result = page.modelResults.find(modelId);
    if (result != page.modelResults.end()) {
      paragraphs = result->second.paragraphs;
    }
  } else if (!page.outputModel) {
    if (!page.paragraphs.isEmpty()) {
      paragraphs = page.paragraphs;
    } else {
      const auto result = page.modelResults.find(QStringLiteral("tesseract"));
      if (result != page.modelResults.end()) {
        paragraphs = result->second.paragraphs;
      }
    }
  } else if (page.model.startsWith(QStringLiteral("tesseract"))) {
    paragraphs = page.paragraphs;
  } else {
    const auto result = page.modelResults.find(QStringLiteral("tesseract"));
    if (result != page.modelResults.end()) {
      paragraphs = result->second.paragraphs;
    }
  }

  const QByteArray geometry = outputGeometryKey(page);
  int sourceWordIndex = 0;
  for (Paragraph& paragraph : paragraphs) {
    for (Line& line : paragraph.lines) {
      for (Word& word : line.words) {
        word.stableId = QStringLiteral("model:%1:%2:%3")
                            .arg(modelId, QString::fromLatin1(geometry.toHex()))
                            .arg(sourceWordIndex++);
      }
    }
  }
  QSize targetSize = page.rasterSize;
  const auto result = page.modelResults.find(modelId);
  if (result != page.modelResults.end() && !result->second.rasterSize.isEmpty()) {
    targetSize = result->second.rasterSize;
  }
  if (targetSize.isEmpty()) {
    const auto addition
        = std::find_if(page.textAdditions.cbegin(), page.textAdditions.cend(), [&](const OcrTextAddition& entry) {
            return entry.geometryKey == geometry && entry.outputModel == modelId && !entry.rasterSize.isEmpty();
          });
    if (addition != page.textAdditions.cend()) {
      targetSize = addition->rasterSize;
    }
  }
  if (!geometry.isEmpty() && !targetSize.isEmpty()) {
    for (int i = 0; i < page.textAdditions.size(); ++i) {
      const OcrTextAddition& addition = page.textAdditions[i];
      if (addition.geometryKey != geometry || addition.outputModel != modelId || addition.box.isEmpty()
          || addition.text.trimmed().isEmpty()) {
        continue;
      }
      const QSize sourceSize = addition.rasterSize.isEmpty() ? targetSize : addition.rasterSize;
      const QString stableId = addition.id.isEmpty() ? QStringLiteral("legacy-addition:%1").arg(i) : addition.id;
      appendOutputAddition(paragraphs, addition.text, scaleRectForRaster(addition.box, sourceSize, targetSize),
                           stableId);
    }
  }
  return paragraphs;
}

QByteArray outputGeometryKey(const Page& page) {
  const OutputModel outputModel = outputModelForPage(page);
  if (outputModel != OutputModel::Tesseract) {
    const auto result = page.modelResults.find(outputModelId(outputModel));
    return result == page.modelResults.end() ? QByteArray() : result->second.geometryKey;
  }
  if (!page.outputModel) {
    const auto result = page.modelResults.find(page.model);
    if (result != page.modelResults.end()) {
      return result->second.geometryKey;
    }
    const auto tesseract = page.modelResults.find(QStringLiteral("tesseract"));
    return tesseract == page.modelResults.end() ? page.geometryKey : tesseract->second.geometryKey;
  }
  const auto result = page.modelResults.find(QStringLiteral("tesseract"));
  if (result != page.modelResults.end()) {
    return result->second.geometryKey;
  }
  return page.model.startsWith(QStringLiteral("tesseract")) ? page.geometryKey : QByteArray();
}
struct OutputWordPosition {
  int paragraph;
  int line;
  int word;
  QRect box;
  QString text;
  QString stableId;
};

struct OutputGroupMatch {
  int start = -1;
  int count = 0;
  QRect box;
};

struct OutputWordAnchor {
  QStringList tokenIds;
};

std::vector<OutputWordPosition> outputWordPositions(const QList<Paragraph>& paragraphs) {
  std::vector<OutputWordPosition> words;
  for (int p = 0; p < paragraphs.size(); ++p) {
    for (int l = 0; l < paragraphs[p].lines.size(); ++l) {
      for (int w = 0; w < paragraphs[p].lines[l].words.size(); ++w) {
        const Word& word = paragraphs[p].lines[l].words[w];
        words.push_back({p, l, w, word.box, word.text, word.stableId});
      }
    }
  }
  return words;
}

bool sameVisualLine(const QRect& first, const QRect& next) {
  if (first.isEmpty() || next.isEmpty()) {
    return false;
  }
  const double maxCenterDistance = double(std::min(first.height(), next.height())) * 0.5;
  return std::abs(double(first.center().y() - next.center().y())) <= maxCenterDistance;
}

bool validOutputWordGroup(const std::vector<OutputWordPosition>& words, const int start, const int count) {
  if (start < 0 || start > int(words.size()) || count < 1 || count > int(words.size()) - start) {
    return false;
  }
  const auto& first = words[std::size_t(start)];
  if (first.box.isEmpty() || first.text.isEmpty()) {
    return false;
  }
  for (int i = 1; i < count; ++i) {
    const auto& previous = words[std::size_t(start + i - 1)];
    const auto& current = words[std::size_t(start + i)];
    if (current.box.isEmpty() || current.text.isEmpty()) {
      return false;
    }
    if (current.paragraph == previous.paragraph && current.line == previous.line) {
      if (current.word != previous.word + 1) {
        return false;
      }
      continue;
    }
    if (current.box.left() < previous.box.left() || !sameVisualLine(first.box, current.box)) {
      return false;
    }
  }
  return true;
}

std::pair<double, double> coverage(const QRect& a, const QRect& b) {
  const QRect overlap = a.intersected(b);
  if (a.isEmpty() || b.isEmpty() || overlap.isEmpty()) {
    return {0, 0};
  }
  const double area = double(overlap.width()) * overlap.height();
  return {area / (double(a.width()) * a.height()), area / (double(b.width()) * b.height())};
}

struct OutputGroupHint {
  QString source;
  int count;
};

std::optional<OutputGroupMatch> matchOutputGroup(const std::vector<OutputWordPosition>& words,
                                                 const QRect& anchor,
                                                 const int maxCount,
                                                 const std::optional<OutputGroupHint>& hint = std::nullopt,
                                                 const bool allowUniqueExact = false) {
  std::optional<OutputGroupMatch> exact;
  std::optional<OutputGroupMatch> sole;
  int candidates = 0;
  int exactCandidates = 0;
  bool exactMatchesHint = false;
  for (int w = 0; w < int(words.size()); ++w) {
    QRect groupBox;
    QStringList source;
    for (int count = 1; count <= maxCount && w + count <= int(words.size()); ++count) {
      const auto& position = words[std::size_t(w + count - 1)];
      if (!validOutputWordGroup(words, w, count)) {
        break;
      }
      groupBox = groupBox.united(position.box);
      source.append(position.text);
      const auto [anchorCoverage, wordCoverage] = coverage(anchor, groupBox);
      if (anchorCoverage < 0.8 || wordCoverage < 0.8) {
        continue;
      }
      ++candidates;
      sole = OutputGroupMatch{w, count, groupBox};
      if (groupBox == anchor) {
        ++exactCandidates;
        exact = OutputGroupMatch{w, count, groupBox};
        exactMatchesHint = hint && hint->count == count && hint->source == source.join(QLatin1Char(' '));
      }
    }
  }
  if (candidates == 1) {
    return sole;
  }
  // Without a matching hint, only callers with an explicit user selection may accept a unique exact box.
  return exactCandidates == 1 && (exactMatchesHint || allowUniqueExact) ? exact : std::nullopt;
}

std::optional<OutputGroupMatch> outputGroupAtIndex(const std::vector<OutputWordPosition>& words,
                                                   const int start,
                                                   const int count) {
  if (!validOutputWordGroup(words, start, count)) {
    return std::nullopt;
  }
  QRect box;
  for (int i = 0; i < count; ++i) {
    box |= words[std::size_t(start + i)].box;
  }
  return OutputGroupMatch{start, count, box};
}

std::optional<OutputGroupMatch> matchOutputGroupAtIndex(const std::vector<OutputWordPosition>& words,
                                                        const int start,
                                                        const int count,
                                                        const QString& source,
                                                        const QRect& anchor) {
  if (source.isEmpty()) {
    return std::nullopt;
  }
  const auto group = outputGroupAtIndex(words, start, count);
  if (!group) {
    return std::nullopt;
  }
  QStringList parts;
  for (int i = 0; i < count; ++i) {
    parts.append(words[std::size_t(start + i)].text);
  }
  const auto [anchorCoverage, wordCoverage] = coverage(anchor, group->box);
  if (parts.join(QLatin1Char(' ')) != source || anchorCoverage < 0.8 || wordCoverage < 0.8) {
    return std::nullopt;
  }
  return group;
}

QStringList outputTokenIds(const std::vector<OutputWordPosition>& words, const int start, const int count) {
  QStringList ids;
  if (start < 0 || count < 1 || start + count > int(words.size())) {
    return ids;
  }
  ids.reserve(count);
  for (int i = 0; i < count; ++i) {
    const QString& id = words[std::size_t(start + i)].stableId;
    if (id.isEmpty()) {
      return {};
    }
    ids.append(id);
  }
  return ids;
}

std::optional<OutputGroupMatch> outputGroupAtTokenIds(const std::vector<OutputWordPosition>& words,
                                                      const QStringList& tokenIds) {
  if (tokenIds.isEmpty()) {
    return std::nullopt;
  }
  int start = -1;
  for (int i = 0; i < int(words.size()); ++i) {
    if (words[std::size_t(i)].stableId == tokenIds.front()) {
      if (start >= 0) {
        return std::nullopt;
      }
      start = i;
    }
  }
  if (start < 0 || start + tokenIds.size() > int(words.size())) {
    return std::nullopt;
  }
  for (int i = 0; i < tokenIds.size(); ++i) {
    if (words[std::size_t(start + i)].stableId != tokenIds[i]) {
      return std::nullopt;
    }
  }
  return outputGroupAtIndex(words, start, tokenIds.size());
}

std::optional<OutputGroupMatch> matchOutputGroupAtTokenIds(const std::vector<OutputWordPosition>& words,
                                                           const QStringList& tokenIds,
                                                           const QString& source,
                                                           const QRect& anchor) {
  if (tokenIds.isEmpty() || source.isEmpty()) {
    return std::nullopt;
  }
  const auto group = outputGroupAtTokenIds(words, tokenIds);
  if (!group) {
    return std::nullopt;
  }
  QStringList parts;
  for (int i = 0; i < group->count; ++i) {
    parts.append(words[std::size_t(group->start + i)].text);
  }
  const auto [anchorCoverage, wordCoverage] = coverage(anchor, group->box);
  if (parts.join(QLatin1Char(' ')) != source || anchorCoverage < 0.8 || wordCoverage < 0.8) {
    return std::nullopt;
  }
  return group;
}

std::optional<OutputGroupMatch> matchUniqueOutputGroupBySource(const std::vector<OutputWordPosition>& words,
                                                               const int count,
                                                               const QString& source,
                                                               const QRect& anchor) {
  if (count < 1 || count > maxOutputGroupWords || source.isEmpty()) {
    return std::nullopt;
  }
  std::optional<OutputGroupMatch> match;
  for (int start = 0; start + count <= int(words.size()); ++start) {
    const auto candidate = outputGroupAtIndex(words, start, count);
    if (!candidate) {
      continue;
    }
    QStringList parts;
    for (int i = 0; i < count; ++i) {
      parts.append(words[std::size_t(start + i)].text);
    }
    if (parts.join(QLatin1Char(' ')) != source) {
      continue;
    }
    const auto [anchorCoverage, wordCoverage] = coverage(anchor, candidate->box);
    if (anchorCoverage < 0.8 || wordCoverage < 0.8) {
      continue;
    }
    if (match) {
      return std::nullopt;
    }
    match = candidate;
  }
  return match;
}

struct CorrectionAnchorMatch {
  std::optional<OutputGroupMatch> match;
  bool stable = false;
};

CorrectionAnchorMatch matchCorrectionAnchor(const OcrCorrection& correction,
                                            const std::vector<OutputWordPosition>& words,
                                            const QString& outputModel,
                                            const bool hasOutputAdditions) {
  const bool sameModel = correction.anchorModel == outputModel;
  if (sameModel && !correction.anchorTokenIds.isEmpty()) {
    const auto match
        = matchOutputGroupAtTokenIds(words, correction.anchorTokenIds, correction.anchorSource, correction.box);
    if (!match || match->count == 1) {
      return {match, bool(match)};
    }
    const OutputGroupHint hint{correction.anchorSource, correction.anchorCount};
    const auto spatialMatch = matchOutputGroup(words, correction.box, correction.group ? maxOutputGroupWords : 1, hint);
    if (!spatialMatch || spatialMatch->start != match->start || spatialMatch->count != match->count) {
      return {};
    }
    return {match, true};
  }
  if (sameModel && !correction.anchorSource.isEmpty() && correction.anchorCount >= 1
      && correction.anchorCount <= maxOutputGroupWords) {
    if (!hasOutputAdditions && correction.anchorWordIndex >= 0) {
      const auto match = matchOutputGroupAtIndex(words, correction.anchorWordIndex, correction.anchorCount,
                                                 correction.anchorSource, correction.box);
      if (match) {
        return {match, true};
      }
    }
    const auto match
        = matchUniqueOutputGroupBySource(words, correction.anchorCount, correction.anchorSource, correction.box);
    return {match, bool(match)};
  }
  std::optional<OutputGroupHint> hint;
  if (sameModel && !correction.anchorSource.isEmpty() && correction.anchorCount >= 1
      && correction.anchorCount <= maxOutputGroupWords) {
    hint = OutputGroupHint{correction.anchorSource, correction.anchorCount};
  }
  return {matchOutputGroup(words, correction.box, correction.group ? maxOutputGroupWords : 1, hint), false};
}

std::pair<QList<Paragraph>, int> correctedOutput(const Page& page,
                                                 QList<int>* unresolvedIndexes = nullptr,
                                                 std::vector<OutputWordAnchor>* outputAnchors = nullptr) {
  QList<Paragraph> paragraphs = uncorrectedOutputParagraphs(page);
  const auto words = outputWordPositions(paragraphs);
  if (outputAnchors) {
    outputAnchors->clear();
    outputAnchors->reserve(words.size());
    for (const OutputWordPosition& word : words) {
      outputAnchors->push_back({QStringList{word.stableId}});
    }
  }
  if (page.corrections.isEmpty()) {
    return {paragraphs, 0};
  }
  std::vector<CorrectionAnchorMatch> anchors(page.corrections.size());
  std::vector<OutputGroupMatch> matches(page.corrections.size());
  std::vector<int> claimed(words.size(), 0);
  const QByteArray geometry = outputGeometryKey(page);
  const QString outputModel = outputModelId(outputModelForPage(page));
  const bool hasOutputAdditions
      = std::any_of(page.textAdditions.cbegin(), page.textAdditions.cend(), [&](const OcrTextAddition& addition) {
          return addition.geometryKey == geometry && addition.outputModel == outputModel;
        });
  if (double(page.corrections.size()) * (double(words.size()) + page.corrections.size()) > 20000000) {
    if (unresolvedIndexes) {
      for (int c = 0; c < page.corrections.size(); ++c) {
        unresolvedIndexes->append(c);
      }
    }
    return {std::move(paragraphs), int(page.corrections.size())};
  }
  for (int c = 0; c < page.corrections.size(); ++c) {
    const auto& correction = page.corrections[c];
    if (geometry.isEmpty() || correction.geometryKey != geometry
        || (correction.omitted && correction.omissionModel != outputModelId(outputModelForPage(page)))) {
      continue;
    }
    anchors[std::size_t(c)] = matchCorrectionAnchor(correction, words, outputModel, hasOutputAdditions);
  }
  for (int c = 0; c < page.corrections.size(); ++c) {
    const auto& correction = page.corrections[c];
    if (geometry.isEmpty() || correction.geometryKey != geometry
        || (correction.omitted && correction.omissionModel != outputModel)) {
      continue;
    }
    const auto& anchor = anchors[std::size_t(c)];
    if (!anchor.match) {
      continue;
    }
    const bool anchored = anchor.stable && anchor.match->count == 1;
    const OutputGroupMatch& match = *anchor.match;
    bool ambiguous = false;
    if (!ambiguous && match.start >= 0 && correction.omitted) {
      QStringList source;
      for (int w = match.start; w < match.start + match.count; ++w) {
        const auto& position = words[std::size_t(w)];
        source.append(paragraphs[position.paragraph].lines[position.line].words[position.word].text);
      }
      if (source.join(QLatin1Char(' ')) != correction.omissionSource) {
        ambiguous = true;
      }
    }
    if (!ambiguous && match.start >= 0 && !anchored) {
      for (int w = 0; w < int(words.size()); ++w) {
        if (w >= match.start && w < match.start + match.count) {
          continue;
        }
        const auto [anchorCoverage, wordCoverage] = coverage(correction.box, words[std::size_t(w)].box);
        if (anchorCoverage >= 0.05 && wordCoverage >= 0.5) {
          ambiguous = true;
          break;
        }
      }
    }
    if (!ambiguous && match.start >= 0) {
      for (int other = 0; other < page.corrections.size(); ++other) {
        if (other == c || page.corrections[other].geometryKey != geometry) {
          continue;
        }
        const auto& otherCorrection = page.corrections[other];
        const auto& otherAnchor = anchors[std::size_t(other)];
        if (anchored && otherAnchor.stable && otherAnchor.match) {
          const int matchEnd = match.start + match.count;
          const int otherEnd = otherAnchor.match->start + otherAnchor.match->count;
          if (matchEnd <= otherAnchor.match->start || otherEnd <= match.start) {
            continue;
          }
        }
        const auto [wordCoverage, anchorCoverage] = coverage(match.box, page.corrections[other].box);
        if (wordCoverage >= 0.2 && anchorCoverage >= 0.5) {
          ambiguous = true;
          break;
        }
      }
    }
    if (!ambiguous && match.start >= 0) {
      matches[c] = match;
      for (int w = match.start; w < match.start + match.count; ++w) {
        ++claimed[std::size_t(w)];
      }
    }
  }
  int unresolved = 0;
  std::vector<int> resolved;
  for (int c = 0; c < page.corrections.size(); ++c) {
    const OutputGroupMatch& match = matches[std::size_t(c)];
    bool unique = match.start >= 0;
    for (int w = match.start; unique && w < match.start + match.count; ++w) {
      unique = claimed[std::size_t(w)] == 1;
    }
    if (!unique) {
      ++unresolved;
      if (unresolvedIndexes) {
        unresolvedIndexes->append(c);
      }
      continue;
    }
    resolved.push_back(c);
  }
  std::sort(resolved.begin(), resolved.end(),
            [&matches](int a, int b) { return matches[std::size_t(a)].start > matches[std::size_t(b)].start; });
  for (const int c : resolved) {
    const OutputGroupMatch& match = matches[std::size_t(c)];
    const auto& position = words[std::size_t(match.start)];
    if (page.corrections[c].omitted) {
      for (int w = match.count - 1; w >= 0; --w) {
        const auto& remove = words[std::size_t(match.start + w)];
        paragraphs[remove.paragraph].lines[remove.line].words.removeAt(remove.word);
        if (outputAnchors) {
          outputAnchors->erase(outputAnchors->begin() + match.start + w);
        }
      }
      continue;
    }
    auto& lineWords = paragraphs[position.paragraph].lines[position.line].words;
    lineWords[position.word].text = page.corrections[c].text;
    if (match.count > 1) {
      lineWords[position.word].box = match.box;
      lineWords[position.word].confidence.reset();
      if (outputAnchors) {
        (*outputAnchors)[std::size_t(match.start)] = {outputTokenIds(words, match.start, match.count)};
      }
      for (int w = match.count - 1; w > 0; --w) {
        const auto& remove = words[std::size_t(match.start + w)];
        paragraphs[remove.paragraph].lines[remove.line].words.removeAt(remove.word);
        if (outputAnchors) {
          outputAnchors->erase(outputAnchors->begin() + match.start + w);
        }
      }
    }
  }
  return {std::move(paragraphs), unresolved};
}
}  // namespace

QList<Paragraph> outputParagraphs(const Page& page) {
  return correctedOutput(page).first;
}

int unresolvedOcrCorrections(const Page& page) {
  return correctedOutput(page).second;
}

QList<int> unresolvedOcrCorrectionIndexes(const Page& page) {
  QList<int> indexes;
  correctedOutput(page, &indexes);
  return indexes;
}

bool isOutputWordGroupValid(const QList<Paragraph>& paragraphs,
                            const int paragraph,
                            const int line,
                            const int word,
                            const int count) {
  if (count < 1 || count > maxOutputGroupWords) {
    return false;
  }
  const auto words = outputWordPositions(paragraphs);
  const auto start = std::find_if(words.cbegin(), words.cend(), [paragraph, line, word](const OutputWordPosition& pos) {
    return pos.paragraph == paragraph && pos.line == line && pos.word == word;
  });
  if (start == words.cend()) {
    return false;
  }
  return validOutputWordGroup(words, int(start - words.cbegin()), count);
}

bool correctOutputWord(Page& page,
                       const int paragraph,
                       const int line,
                       const int word,
                       const QString& text,
                       const QByteArray& geometry) {
  return correctOutputGroup(page, paragraph, line, word, 1, text, geometry);
}

namespace {
bool updateOutputGroup(Page& page,
                       const int paragraph,
                       const int line,
                       const int word,
                       const int count,
                       QString text,
                       const QByteArray& geometry,
                       const bool omit,
                       const bool replaceContainedCorrection) {
  if (page.confirmed || page.stale || geometry.isEmpty() || outputGeometryKey(page) != geometry
      || (!omit && text.trimmed().isEmpty()) || text.contains(QLatin1Char('\n')) || text.contains(QLatin1Char('\r'))) {
    return false;
  }
  std::vector<OutputWordAnchor> outputAnchors;
  const auto corrected = correctedOutput(page, nullptr, &outputAnchors);
  const auto& paragraphs = corrected.first;
  if (count < 1 || count > maxOutputGroupWords || !isOutputWordGroupValid(paragraphs, paragraph, line, word, count)) {
    return false;
  }
  const auto words = outputWordPositions(paragraphs);
  const auto start = std::find_if(words.cbegin(), words.cend(), [paragraph, line, word](const OutputWordPosition& pos) {
    return pos.paragraph == paragraph && pos.line == line && pos.word == word;
  });
  if (start == words.cend()) {
    return false;
  }
  const int startIndex = int(start - words.cbegin());
  if (startIndex + count > int(outputAnchors.size())) {
    return false;
  }
  QStringList anchorTokenIds;
  for (int i = 0; i < count; ++i) {
    const QStringList& tokenIds = outputAnchors[std::size_t(startIndex + i)].tokenIds;
    if (tokenIds.isEmpty()) {
      return false;
    }
    for (const QString& tokenId : tokenIds) {
      if (anchorTokenIds.contains(tokenId)) {
        return false;
      }
      anchorTokenIds.append(tokenId);
    }
  }
  const auto sourceWords = outputWordPositions(uncorrectedOutputParagraphs(page));
  const auto sourceGroup = outputGroupAtTokenIds(sourceWords, anchorTokenIds);
  if (!sourceGroup || sourceGroup->count != anchorTokenIds.size()) {
    return false;
  }
  const int anchorWordIndex = sourceGroup->start;
  const int anchorCount = sourceGroup->count;
  QRect box = sourceGroup->box;
  QStringList anchorParts;
  QStringList currentWords;
  for (int i = 0; i < count; ++i) {
    const auto& position = words[std::size_t(startIndex + i)];
    currentWords.append(position.text);
  }
  for (int i = 0; i < anchorCount; ++i) {
    anchorParts.append(sourceWords[std::size_t(anchorWordIndex + i)].text);
  }
  const QString anchorSource = anchorParts.join(QLatin1Char(' '));
  if (anchorSource.isEmpty()) {
    return false;
  }
  if (omit) {
    text = currentWords.join(QLatin1Char(' '));
  }
  const QString model = outputModelId(outputModelForPage(page));
  const bool hasOutputAdditions
      = std::any_of(page.textAdditions.cbegin(), page.textAdditions.cend(), [&](const OcrTextAddition& addition) {
          return addition.geometryKey == geometry && addition.outputModel == model;
        });
  int existing = -1;
  for (int i = 0; i < page.corrections.size(); ++i) {
    const auto& correction = page.corrections[i];
    if (correction.geometryKey != geometry) {
      continue;
    }
    const bool hasAnchorIdentity = correction.anchorModel == model
                                   && (!correction.anchorTokenIds.isEmpty() || correction.anchorWordIndex >= 0
                                       || !correction.anchorSource.isEmpty());
    if (hasAnchorIdentity) {
      const auto resolved = matchCorrectionAnchor(correction, sourceWords, model, hasOutputAdditions);
      if (resolved.match && resolved.stable) {
        const QStringList existingTokenIds = outputTokenIds(sourceWords, resolved.match->start, resolved.match->count);
        const bool exactMatch = existingTokenIds == anchorTokenIds;
        const bool containedCorrection = replaceContainedCorrection && count > 1 && !existingTokenIds.isEmpty()
                                         && std::search(anchorTokenIds.cbegin(), anchorTokenIds.cend(),
                                                        existingTokenIds.cbegin(), existingTokenIds.cend())
                                                != anchorTokenIds.cend();
        if (exactMatch || containedCorrection) {
          if (existing >= 0) {
            return false;
          }
          existing = i;
        }
      }
      continue;
    }
    const QRect overlap = correction.box.intersected(box);
    if (!overlap.isEmpty()) {
      const double area = double(overlap.width()) * overlap.height();
      const bool coversCorrection = area >= 0.8 * double(correction.box.width()) * correction.box.height();
      const bool exactMatch = area >= 0.8 * double(box.width()) * box.height() && coversCorrection;
      const bool containedCorrection = replaceContainedCorrection && count > 1 && coversCorrection;
      if (exactMatch || containedCorrection) {
        if (existing >= 0) {
          return false;
        }
        existing = i;
      }
    }
  }
  const bool multipleWords
      = std::any_of(text.cbegin(), text.cend(), [](QChar character) { return character.isSpace(); });
  const bool group = anchorCount > 1 || multipleWords || (existing >= 0 && page.corrections[existing].group);
  const std::optional<QString> omissionSource = omit ? std::optional<QString>(anchorSource) : std::nullopt;
  if (omit && (!omissionSource || omissionSource->isEmpty())) {
    return false;
  }
  if (existing >= 0) {
    const QList<int> previousUnresolved = unresolvedOcrCorrectionIndexes(page);
    const bool replacingGroup = replaceContainedCorrection && count > 1;
    if ((count > 1 && !replacingGroup) || page.corrections[existing].omitted
        || (!omit && !replacingGroup && page.corrections[existing].text == text)
        || (previousUnresolved.contains(existing) && !replacingGroup)) {
      return false;
    }
    const OcrCorrection previous = page.corrections[existing];
    if (replacingGroup) {
      OcrCorrection replacement{geometry, box, text, true, false, false};
      replacement.anchorModel = model;
      replacement.anchorSource = anchorSource;
      replacement.anchorCount = anchorCount;
      replacement.anchorWordIndex = anchorWordIndex;
      replacement.anchorTokenIds = anchorTokenIds;
      page.corrections[existing] = std::move(replacement);
    } else {
      page.corrections[existing].anchorModel = model;
      page.corrections[existing].anchorSource = anchorSource;
      page.corrections[existing].anchorCount = anchorCount;
      page.corrections[existing].anchorWordIndex = anchorWordIndex;
      page.corrections[existing].anchorTokenIds = anchorTokenIds;
      if (omit) {
        page.corrections[existing].omitted = true;
        page.corrections[existing].restoreCorrection = true;
        page.corrections[existing].omissionModel = model;
        page.corrections[existing].omissionSource = *omissionSource;
      } else {
        page.corrections[existing].text = text;
        page.corrections[existing].group = previous.group || multipleWords;
      }
    }
    for (const int index : unresolvedOcrCorrectionIndexes(page)) {
      if ((replacingGroup && index == existing) || !previousUnresolved.contains(index)) {
        page.corrections[existing] = previous;
        return false;
      }
    }
    return true;
  }
  if (replaceContainedCorrection) {
    return false;
  }
  const QList<int> previousUnresolved = unresolvedOcrCorrectionIndexes(page);
  OcrCorrection correction{geometry, box, text, group, omit, false};
  correction.anchorModel = model;
  correction.anchorSource = anchorSource;
  correction.anchorCount = anchorCount;
  correction.anchorWordIndex = anchorWordIndex;
  correction.anchorTokenIds = anchorTokenIds;
  if (omit) {
    correction.omissionModel = model;
    correction.omissionSource = *omissionSource;
  }
  page.corrections.append(std::move(correction));
  for (const int index : unresolvedOcrCorrectionIndexes(page)) {
    if (index == page.corrections.size() - 1 || !previousUnresolved.contains(index)) {
      page.corrections.removeLast();
      return false;
    }
  }
  return true;
}
}  // namespace

bool correctOutputGroup(Page& page,
                        const int paragraph,
                        const int line,
                        const int word,
                        const int count,
                        const QString& text,
                        const QByteArray& geometry) {
  return updateOutputGroup(page, paragraph, line, word, count, text, geometry, false, false);
}

bool replaceOutputGroup(Page& page,
                        const int paragraph,
                        const int line,
                        const int word,
                        const int count,
                        const QString& text,
                        const QByteArray& geometry) {
  return count > 1 && updateOutputGroup(page, paragraph, line, word, count, text, geometry, false, true);
}

bool addOutputText(Page& page,
                   const QRect& box,
                   const QSize& rasterSize,
                   const QString& text,
                   const QString& sourceModel,
                   const QByteArray& geometry) {
  const QString outputModel = outputModelId(outputModelForPage(page));
  const QString value = text.trimmed();
  if (page.confirmed || page.stale || geometry.isEmpty() || outputGeometryKey(page) != geometry || box.isEmpty()
      || rasterSize.isEmpty() || value.isEmpty() || value.contains(QLatin1Char('\n'))
      || value.contains(QLatin1Char('\r'))
      || (sourceModel != QStringLiteral("tesseract") && sourceModel != QStringLiteral("doctr")
          && sourceModel != QStringLiteral("pero"))) {
    return false;
  }
  for (const OcrTextAddition& addition : page.textAdditions) {
    if (addition.geometryKey != geometry || addition.outputModel != outputModel) {
      continue;
    }
    const QRect overlap = addition.box.intersected(box);
    if (overlap.isEmpty()) {
      continue;
    }
    const double area = double(overlap.width()) * overlap.height();
    if (area >= 0.8 * double(box.width()) * box.height()
        && area >= 0.8 * double(addition.box.width()) * addition.box.height()) {
      return false;
    }
  }
  const QString id = QStringLiteral("addition:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
  page.textAdditions.append({geometry, outputModel, sourceModel, rasterSize, box, value, id});
  return true;
}

bool omitOutputGroup(Page& page, int paragraph, int line, int word, int count, const QByteArray& geometry) {
  return updateOutputGroup(page, paragraph, line, word, count, {}, geometry, true, false);
}

namespace {
template <typename Callback>
bool forEachOutputGroup(const QList<Paragraph>& paragraphs, Callback callback) {
  for (const Paragraph& paragraph : paragraphs) {
    for (const Line& line : paragraph.lines) {
      for (int start = 0; start < line.words.size(); ++start) {
        QRect candidateBox;
        QStringList candidateWords;
        for (int count = 1; count <= maxOutputGroupWords && start + count <= line.words.size(); ++count) {
          const Word& word = line.words[start + count - 1];
          candidateBox |= word.box;
          candidateWords.append(word.text);
          if (!callback(candidateBox, candidateWords.join(QLatin1Char(' ')))) {
            return false;
          }
        }
      }
    }
  }
  return true;
}

bool uniqueOutputGroup(const QList<Paragraph>& paragraphs, const QRect& box, const QString& text) {
  int matches = 0;
  forEachOutputGroup(paragraphs, [&](const QRect& candidateBox, const QString& candidateText) {
    return candidateBox != box || candidateText != text || ++matches <= 1;
  });
  return matches == 1;
}
}  // namespace

QList<OcrReviewApproval> currentOutputReviewApprovals(const Page& page,
                                                      const QList<Paragraph>& output,
                                                      const QByteArray& geometry) {
  QList<OcrReviewApproval> result;
  if (page.stale || geometry.isEmpty() || outputGeometryKey(page) != geometry || page.reviewApprovals.isEmpty()) {
    return result;
  }
  using Key = std::tuple<int, int, int, int, QString>;
  const auto key
      = [](const QRect& box, const QString& text) { return Key{box.x(), box.y(), box.width(), box.height(), text}; };
  std::map<Key, int> counts;
  const QString model = outputModelId(outputModelForPage(page));
  for (const auto& entry : page.reviewApprovals) {
    if (entry.geometryKey == geometry && entry.outputModel == model && !entry.box.isEmpty() && !entry.text.isEmpty()) {
      counts.emplace(key(entry.box, entry.text), 0);
    }
  }
  if (counts.empty()) {
    return result;
  }
  forEachOutputGroup(output, [&](const QRect& box, const QString& text) {
    const auto it = counts.find(key(box, text));
    if (it != counts.end()) {
      ++it->second;
    }
    return true;
  });
  for (const auto& entry : page.reviewApprovals) {
    const auto it = counts.find(key(entry.box, entry.text));
    if (entry.geometryKey == geometry && entry.outputModel == model && it != counts.end() && it->second == 1) {
      result.append(entry);
    }
  }
  return result;
}

bool isOutputReviewApproved(const Page& page,
                            const QList<Paragraph>& output,
                            const QRect& box,
                            const QString& text,
                            const QByteArray& geometry) {
  if (page.stale || geometry.isEmpty() || outputGeometryKey(page) != geometry || box.isEmpty() || text.isEmpty()) {
    return false;
  }
  const QString model = outputModelId(outputModelForPage(page));
  const bool marked
      = std::any_of(page.reviewApprovals.cbegin(), page.reviewApprovals.cend(), [&](const OcrReviewApproval& entry) {
          return entry.geometryKey == geometry && entry.outputModel == model && entry.box == box && entry.text == text;
        });
  return marked && uniqueOutputGroup(output, box, text);
}

bool approveOutputGroup(Page& page,
                        const int paragraph,
                        const int line,
                        const int word,
                        const int count,
                        const QByteArray& geometry) {
  if (page.confirmed || page.stale || geometry.isEmpty() || outputGeometryKey(page) != geometry) {
    return false;
  }
  const auto paragraphs = outputParagraphs(page);
  if (paragraph < 0 || paragraph >= paragraphs.size() || line < 0 || line >= paragraphs[paragraph].lines.size()
      || word < 0 || count < 1 || count > maxOutputGroupWords
      || word > paragraphs[paragraph].lines[line].words.size() - count) {
    return false;
  }
  QRect box;
  QStringList words;
  for (int i = 0; i < count; ++i) {
    const Word& part = paragraphs[paragraph].lines[line].words[word + i];
    if (part.box.isEmpty() || part.text.isEmpty()) {
      return false;
    }
    box |= part.box;
    words.append(part.text);
  }
  const QString text = words.join(QLatin1Char(' '));
  if (!uniqueOutputGroup(paragraphs, box, text)) {
    return false;
  }
  if (!isOutputReviewApproved(page, paragraphs, box, text, geometry)) {
    page.reviewApprovals.append({geometry, outputModelId(outputModelForPage(page)), box, text});
  }
  return true;
}

bool hasCurrentOutputText(const Page& page) {
  if (page.stale || outputParagraphs(page).isEmpty()) {
    return false;
  }
  const QByteArray sourceGeometry = outputGeometryKey(page);
  return page.geometryKey.isEmpty() || (!sourceGeometry.isEmpty() && sourceGeometry == page.geometryKey);
}

ComparisonReviewStatus comparisonReviewStatus(const Page& page) {
  const QByteArray geometry = outputGeometryKey(page);
  if (page.stale || geometry.isEmpty() || geometry != page.geometryKey || uncorrectedOutputParagraphs(page).isEmpty()) {
    return ComparisonReviewStatus::Unavailable;
  }
  const QString output = outputModelId(outputModelForPage(page));
  const auto hasCurrentAlternative = [&](const QString& model) {
    const auto result = page.modelResults.find(model);
    return model != output && result != page.modelResults.end() && result->second.geometryKey == geometry
           && (model == QStringLiteral("chandra") ? !result->second.markdown.trimmed().isEmpty()
                                                  : !result->second.paragraphs.isEmpty());
  };
  if (!hasCurrentAlternative(QStringLiteral("tesseract")) && !hasCurrentAlternative(QStringLiteral("doctr"))
      && !hasCurrentAlternative(QStringLiteral("pero")) && !hasCurrentAlternative(QStringLiteral("chandra"))) {
    return ComparisonReviewStatus::Unavailable;
  }
  const auto& review = page.comparisonReview;
  if (!review || review->geometryKey != geometry || review->outputModel != output) {
    return ComparisonReviewStatus::NotCompared;
  }
  return review->pendingDifferences > 0 ? ComparisonReviewStatus::Pending : ComparisonReviewStatus::Complete;
}

void updateOcrStaleness(Page& page, const QByteArray& geometryKey) {
  if (page.confirmed) {
    page.stale = false;
  } else {
    QByteArray sourceGeometry = outputGeometryKey(page);
    if (sourceGeometry.isEmpty()) {
      sourceGeometry = page.geometryKey;
    }
    page.stale = !sourceGeometry.isEmpty() && sourceGeometry != geometryKey;
  }
}

QRect scaleRectForRaster(const QRect& rect, const QSize& sourceSize, const QSize& targetSize) {
  if (sourceSize.isEmpty() || targetSize.isEmpty() || sourceSize == targetSize) {
    return rect;
  }
  const double sx = double(targetSize.width()) / sourceSize.width();
  const double sy = double(targetSize.height()) / sourceSize.height();
  const int left = qRound(rect.left() * sx);
  const int top = qRound(rect.top() * sy);
  const int right = qRound((rect.right() + 1) * sx);
  const int bottom = qRound((rect.bottom() + 1) * sy);
  return QRect(left, top, std::max(1, right - left), std::max(1, bottom - top));
}

void scalePageForRaster(Page& page, const QSize& targetSize) {
  const QSize sourceSize = page.rasterSize;
  if (sourceSize.isEmpty() || targetSize.isEmpty()) {
    return;
  }
  const auto scaleParagraphs = [&targetSize](QList<Paragraph>& paragraphs, const QSize& size) {
    const double sx = double(targetSize.width()) / size.width();
    const double sy = double(targetSize.height()) / size.height();
    for (Paragraph& paragraph : paragraphs) {
      paragraph.box = scaleRectForRaster(paragraph.box, size, targetSize);
      for (Line& line : paragraph.lines) {
        line.box = scaleRectForRaster(line.box, size, targetSize);
        line.intercept *= sy;
        line.slope *= sy / sx;
        for (Word& word : line.words) {
          word.box = scaleRectForRaster(word.box, size, targetSize);
        }
      }
    }
  };
  scaleParagraphs(page.paragraphs, sourceSize);
  for (auto& entry : page.modelResults) {
    OcrModelResult& result = entry.second;
    const QSize resultSize = result.rasterSize.isEmpty() ? sourceSize : result.rasterSize;
    scaleParagraphs(result.paragraphs, resultSize);
    for (Word& word : result.words) {
      word.box = scaleRectForRaster(word.box, resultSize, targetSize);
    }
    if (!result.rasterSize.isEmpty()) {
      result.rasterSize = targetSize;
    }
  }
  for (auto& correction : page.corrections) {
    correction.box = scaleRectForRaster(correction.box, sourceSize, targetSize);
  }
  for (auto& addition : page.textAdditions) {
    const QSize additionSize = addition.rasterSize.isEmpty() ? sourceSize : addition.rasterSize;
    addition.box = scaleRectForRaster(addition.box, additionSize, targetSize);
    addition.rasterSize = targetSize;
  }
  for (auto& approval : page.reviewApprovals) {
    approval.box = scaleRectForRaster(approval.box, sourceSize, targetSize);
  }
  page.rasterSize = targetSize;
}

QDomElement toXml(const Page& page, QDomDocument& doc) {
  auto root = doc.createElement("page");
  root.setAttribute("revision", page.revision);
  root.setAttribute("geometry", QString::fromLatin1(page.geometryKey));
  root.setAttribute("model", page.model);
  if (page.outputModel) {
    root.setAttribute("output-model", outputModelId(*page.outputModel));
  }
  root.setAttribute("confirmed", page.confirmed ? 1 : 0);
  if (page.lastOcrAttempt == OcrAttemptStatus::TextFound) {
    root.setAttribute("last-ocr-attempt", QStringLiteral("text-found"));
  } else if (page.lastOcrAttempt == OcrAttemptStatus::NoText) {
    root.setAttribute("last-ocr-attempt", QStringLiteral("no-text"));
  } else if (page.lastOcrAttempt == OcrAttemptStatus::Failed) {
    root.setAttribute("last-ocr-attempt", QStringLiteral("failed"));
  }
  const auto chandraAttempt = page.modelAttempts.find(QStringLiteral("chandra"));
  if (chandraAttempt != page.modelAttempts.end()) {
    root.setAttribute("chandra-attempt", attemptStatusName(chandraAttempt->second));
  }
  if (!page.modelAttempts.empty()) {
    auto attempts = doc.createElement("ocr-attempts");
    for (const auto& entry : page.modelAttempts) {
      if (entry.first == QStringLiteral("chandra")) {
        continue;
      }
      auto attempt = doc.createElement("attempt");
      attempt.setAttribute("model", entry.first);
      attempt.setAttribute("status", attemptStatusName(entry.second));
      attempts.appendChild(attempt);
    }
    if (attempts.hasChildNodes()) {
      root.appendChild(attempts);
    }
  }
  if (!page.rasterSize.isEmpty()) {
    root.setAttribute("raster-width", page.rasterSize.width());
    root.setAttribute("raster-height", page.rasterSize.height());
  }
  if (page.rasterDpiX > 0 && page.rasterDpiY > 0) {
    root.setAttribute("raster-dpi-x", page.rasterDpiX);
    root.setAttribute("raster-dpi-y", page.rasterDpiY);
  }
  appendParagraphs(root, page.paragraphs, doc);
  if (page.hasRecognitionStatistics) {
    root.appendChild(statisticsElement(page.recognitionStatistics, doc));
  }
  if (!page.modelResults.empty()) {
    auto results = doc.createElement("ocr-results");
    for (const auto& entry : page.modelResults) {
      results.appendChild(modelResultElement(entry.second, doc));
    }
    root.appendChild(results);
  }
  if (!page.corrections.isEmpty()) {
    auto corrections = doc.createElement("ocr-corrections");
    for (const auto& entry : page.corrections) {
      auto correction = boxElement(doc, "correction", entry.box);
      correction.setAttribute("geometry", QString::fromLatin1(entry.geometryKey));
      if (entry.group) {
        correction.setAttribute("group", 1);
      }
      if (!entry.anchorModel.isEmpty()) {
        correction.setAttribute("anchor-model", entry.anchorModel);
        correction.setAttribute("anchor-source", entry.anchorSource);
        correction.setAttribute("anchor-count", entry.anchorCount);
        if (entry.anchorWordIndex >= 0) {
          correction.setAttribute("anchor-word-index", entry.anchorWordIndex);
        }
        for (const QString& tokenId : entry.anchorTokenIds) {
          auto token = doc.createElement("anchor-token");
          token.setAttribute("id", tokenId);
          correction.appendChild(token);
        }
      }
      if (entry.omitted) {
        correction.setAttribute("omitted", 1);
        correction.setAttribute("omission-model", entry.omissionModel);
        correction.setAttribute("omission-source", entry.omissionSource);
        if (entry.restoreCorrection) {
          correction.setAttribute("restore-correction", 1);
        }
      }
      correction.appendChild(doc.createTextNode(entry.text));
      corrections.appendChild(correction);
    }
    root.appendChild(corrections);
  }
  if (!page.textAdditions.isEmpty()) {
    auto additions = doc.createElement("ocr-text-additions");
    for (const OcrTextAddition& entry : page.textAdditions) {
      auto addition = boxElement(doc, "addition", entry.box);
      addition.setAttribute("id", entry.id);
      addition.setAttribute("geometry", QString::fromLatin1(entry.geometryKey));
      addition.setAttribute("output-model", entry.outputModel);
      addition.setAttribute("source-model", entry.sourceModel);
      addition.setAttribute("raster-width", entry.rasterSize.width());
      addition.setAttribute("raster-height", entry.rasterSize.height());
      addition.appendChild(doc.createTextNode(entry.text));
      additions.appendChild(addition);
    }
    root.appendChild(additions);
  }
  if (!page.reviewApprovals.isEmpty()) {
    auto approvals = doc.createElement("ocr-review-approvals");
    for (const auto& entry : page.reviewApprovals) {
      auto approval = boxElement(doc, "approval", entry.box);
      approval.setAttribute("geometry", QString::fromLatin1(entry.geometryKey));
      approval.setAttribute("output-model", entry.outputModel);
      approval.appendChild(doc.createTextNode(entry.text));
      approvals.appendChild(approval);
    }
    root.appendChild(approvals);
  }
  if (page.comparisonReview) {
    auto comparison = doc.createElement("ocr-comparison-review");
    comparison.setAttribute("geometry", QString::fromLatin1(page.comparisonReview->geometryKey));
    comparison.setAttribute("output-model", page.comparisonReview->outputModel);
    comparison.setAttribute("pending", page.comparisonReview->pendingDifferences);
    root.appendChild(comparison);
  }
  return root;
}

std::optional<Page> fromXml(const QDomElement& root) {
  Page page;
  if (root.hasAttribute("revision")) {
    bool revisionOk = false;
    page.revision = root.attribute("revision").toLongLong(&revisionOk);
    if (!revisionOk || page.revision < 0) {
      return std::nullopt;
    }
  }
  page.geometryKey = root.attribute("geometry").toLatin1();
  page.model = root.attribute("model", QStringLiteral("tesseract"));
  if (page.model.isEmpty()) {
    return std::nullopt;
  }
  if (root.hasAttribute("output-model")) {
    const QString outputModel = root.attribute("output-model");
    if (outputModel == QStringLiteral("tesseract")) {
      page.outputModel = OutputModel::Tesseract;
    } else if (outputModel == QStringLiteral("doctr")) {
      page.outputModel = OutputModel::DocTR;
    } else if (outputModel == QStringLiteral("pero")) {
      page.outputModel = OutputModel::Pero;
    } else {
      return std::nullopt;
    }
  }
  bool rasterWidthOk = true;
  bool rasterHeightOk = true;
  bool rasterDpiXOk = true;
  bool rasterDpiYOk = true;
  page.rasterSize.setWidth(root.attribute("raster-width").toInt(&rasterWidthOk));
  page.rasterSize.setHeight(root.attribute("raster-height").toInt(&rasterHeightOk));
  page.rasterDpiX = root.attribute("raster-dpi-x").toInt(&rasterDpiXOk);
  page.rasterDpiY = root.attribute("raster-dpi-y").toInt(&rasterDpiYOk);
  if ((root.hasAttribute("raster-width") && (!rasterWidthOk || page.rasterSize.width() < 0))
      || (root.hasAttribute("raster-height") && (!rasterHeightOk || page.rasterSize.height() < 0))
      || (root.hasAttribute("raster-dpi-x") && (!rasterDpiXOk || page.rasterDpiX < 0))
      || (root.hasAttribute("raster-dpi-y") && (!rasterDpiYOk || page.rasterDpiY < 0))) {
    return std::nullopt;
  }
  page.confirmed = root.attribute("confirmed") == "1";
  const QString lastOcrAttempt = root.attribute("last-ocr-attempt");
  if (lastOcrAttempt == QStringLiteral("text-found")) {
    page.lastOcrAttempt = OcrAttemptStatus::TextFound;
  } else if (lastOcrAttempt == QStringLiteral("no-text")) {
    page.lastOcrAttempt = OcrAttemptStatus::NoText;
  } else if (lastOcrAttempt == QStringLiteral("failed")) {
    page.lastOcrAttempt = OcrAttemptStatus::Failed;
  } else if (!lastOcrAttempt.isEmpty()) {
    return std::nullopt;
  }
  if (root.hasAttribute("chandra-attempt")) {
    const auto status = parseAttemptStatus(root.attribute("chandra-attempt"));
    if (!status) {
      return std::nullopt;
    }
    page.modelAttempts.emplace(QStringLiteral("chandra"), *status);
  }
  const auto attempts = root.firstChildElement("ocr-attempts");
  for (auto attempt = attempts.firstChildElement("attempt"); !attempt.isNull();
       attempt = attempt.nextSiblingElement("attempt")) {
    const QString model = attempt.attribute("model");
    const auto status = parseAttemptStatus(attempt.attribute("status"));
    if ((model != QStringLiteral("doctr") && model != QStringLiteral("pero") && model != QStringLiteral("chandra"))
        || !status || page.modelAttempts.find(model) != page.modelAttempts.end()) {
      return std::nullopt;
    }
    page.modelAttempts.emplace(model, *status);
  }
  if (!readParagraphs(root, page.paragraphs)) {
    return std::nullopt;
  }
  const auto statistics = root.firstChildElement("recognition-statistics");
  if (!statistics.isNull()) {
    if (!readStatistics(statistics, page.recognitionStatistics)) {
      return std::nullopt;
    }
    page.hasRecognitionStatistics = true;
    if (!root.hasAttribute("model") && statistics.attribute("ovis-attempted") == "1") {
      page.model = QStringLiteral("tesseract+ovis3");
    }
  }
  const auto results = root.firstChildElement("ocr-results");
  for (auto resultElement = results.firstChildElement("result"); !resultElement.isNull();
       resultElement = resultElement.nextSiblingElement("result")) {
    OcrModelResult result;
    if (!readModelResult(resultElement, result) || page.modelResults.find(result.model) != page.modelResults.end()) {
      return std::nullopt;
    }
    page.modelResults.emplace(result.model, std::move(result));
  }
  const auto corrections = root.firstChildElement("ocr-corrections");
  for (auto element = corrections.firstChildElement("correction"); !element.isNull();
       element = element.nextSiblingElement("correction")) {
    OcrCorrection correction{element.attribute("geometry").toLatin1(), readBox(element), element.text()};
    if (correction.geometryKey.isEmpty() || correction.box.isEmpty() || correction.text.isEmpty()
        || (element.hasAttribute("group") && !readBoolAttribute(element, "group", correction.group))
        || (element.hasAttribute("omitted") && !readBoolAttribute(element, "omitted", correction.omitted))
        || (element.hasAttribute("restore-correction")
            && !readBoolAttribute(element, "restore-correction", correction.restoreCorrection))
        || (correction.restoreCorrection && !correction.omitted)) {
      return std::nullopt;
    }
    if (correction.omitted) {
      correction.omissionModel = element.attribute("omission-model");
      correction.omissionSource = element.attribute("omission-source");
      if (correction.omissionSource.isEmpty()
          || (correction.omissionModel != QStringLiteral("tesseract")
              && correction.omissionModel != QStringLiteral("doctr")
              && correction.omissionModel != QStringLiteral("pero"))) {
        return std::nullopt;
      }
    }
    if (element.hasAttribute("anchor-model") || element.hasAttribute("anchor-source")
        || element.hasAttribute("anchor-count") || element.hasAttribute("anchor-word-index")) {
      correction.anchorModel = element.attribute("anchor-model");
      correction.anchorSource = element.attribute("anchor-source");
      bool countOk = false;
      correction.anchorCount = element.attribute("anchor-count").toInt(&countOk);
      if (element.hasAttribute("anchor-word-index")) {
        bool indexOk = false;
        correction.anchorWordIndex = element.attribute("anchor-word-index").toInt(&indexOk);
        if (!indexOk || correction.anchorWordIndex < 0) {
          return std::nullopt;
        }
      }
      if (correction.anchorSource.isEmpty() || !countOk || correction.anchorCount < 1
          || correction.anchorCount > maxOutputGroupWords
          || (correction.anchorModel != QStringLiteral("tesseract") && correction.anchorModel != QStringLiteral("doctr")
              && correction.anchorModel != QStringLiteral("pero"))) {
        return std::nullopt;
      }
    }
    std::set<QString> correctionTokenIds;
    for (auto token = element.firstChildElement("anchor-token"); !token.isNull();
         token = token.nextSiblingElement("anchor-token")) {
      const QString tokenId = token.attribute("id");
      if (tokenId.isEmpty() || !correctionTokenIds.insert(tokenId).second) {
        return std::nullopt;
      }
      correction.anchorTokenIds.append(tokenId);
    }
    if (!correction.anchorTokenIds.isEmpty()
        && (correction.anchorModel.isEmpty() || correction.anchorCount != correction.anchorTokenIds.size())) {
      return std::nullopt;
    }
    page.corrections.append(std::move(correction));
  }
  const auto additions = root.firstChildElement("ocr-text-additions");
  std::set<QString> textAdditionIds;
  int additionIndex = 0;
  for (auto element = additions.firstChildElement("addition"); !element.isNull();
       element = element.nextSiblingElement("addition")) {
    bool widthOk = false;
    bool heightOk = false;
    OcrTextAddition addition;
    addition.geometryKey = element.attribute("geometry").toLatin1();
    addition.outputModel = element.attribute("output-model");
    addition.sourceModel = element.attribute("source-model");
    addition.id = element.attribute("id");
    if (addition.id.isEmpty() && !element.hasAttribute("id")) {
      addition.id = QStringLiteral("legacy-addition:%1").arg(additionIndex);
      while (textAdditionIds.find(addition.id) != textAdditionIds.end()) {
        addition.id.append(QLatin1Char('_'));
      }
    }
    addition.rasterSize
        = QSize(element.attribute("raster-width").toInt(&widthOk), element.attribute("raster-height").toInt(&heightOk));
    addition.box = readBox(element);
    addition.text = element.text();
    if (addition.id.isEmpty() || !textAdditionIds.insert(addition.id).second || addition.geometryKey.isEmpty()
        || addition.box.isEmpty() || addition.text.trimmed().isEmpty() || !widthOk || !heightOk
        || addition.rasterSize.isEmpty()
        || (addition.outputModel != QStringLiteral("tesseract") && addition.outputModel != QStringLiteral("doctr")
            && addition.outputModel != QStringLiteral("pero"))
        || (addition.sourceModel != QStringLiteral("tesseract") && addition.sourceModel != QStringLiteral("doctr")
            && addition.sourceModel != QStringLiteral("pero"))) {
      return std::nullopt;
    }
    page.textAdditions.append(std::move(addition));
    ++additionIndex;
  }
  const auto approvals = root.firstChildElement("ocr-review-approvals");
  for (auto element = approvals.firstChildElement("approval"); !element.isNull();
       element = element.nextSiblingElement("approval")) {
    OcrReviewApproval approval{element.attribute("geometry").toLatin1(), element.attribute("output-model"),
                               readBox(element), element.text()};
    if (approval.geometryKey.isEmpty() || approval.box.isEmpty() || approval.text.isEmpty()
        || (approval.outputModel != QStringLiteral("tesseract") && approval.outputModel != QStringLiteral("doctr")
            && approval.outputModel != QStringLiteral("pero"))) {
      return std::nullopt;
    }
    page.reviewApprovals.append(std::move(approval));
  }
  const auto comparison = root.firstChildElement("ocr-comparison-review");
  if (!comparison.isNull()) {
    bool pendingOk = false;
    ComparisonReview review{comparison.attribute("geometry").toLatin1(), comparison.attribute("output-model"),
                            comparison.attribute("pending").toInt(&pendingOk)};
    if (review.geometryKey.isEmpty() || !pendingOk || review.pendingDifferences < 0
        || (review.outputModel != QStringLiteral("tesseract") && review.outputModel != QStringLiteral("doctr")
            && review.outputModel != QStringLiteral("pero"))) {
      return std::nullopt;
    }
    page.comparisonReview = std::move(review);
  }
  const auto gpt = root.firstChildElement("gpt-6-luna");
  if (!gpt.isNull()) {
    OcrModelResult result;
    if (!readModelResult(gpt, result) || page.modelResults.find(result.model) != page.modelResults.end()) {
      return std::nullopt;
    }
    page.modelResults.emplace(result.model, std::move(result));
  }
  if (page.lastOcrAttempt == OcrAttemptStatus::TextFound && !hasModelText(page, QStringLiteral("tesseract"))) {
    return std::nullopt;
  }
  for (const auto& entry : page.modelAttempts) {
    if (entry.second == OcrAttemptStatus::TextFound && !hasModelText(page, entry.first)) {
      return std::nullopt;
    }
  }
  if (page.geometryKey.isEmpty() && hasOcrResult(page)) {
    return std::nullopt;
  }
  return page;
}
}  // namespace document_ocr
