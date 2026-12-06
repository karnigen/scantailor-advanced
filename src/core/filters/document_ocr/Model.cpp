// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Model.h"

#include <cmath>
#include <limits>

namespace document_ocr {
namespace {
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

QDomElement gptResultElement(const GptResult& result, QDomDocument& doc) {
  auto element = doc.createElement("gpt-6-luna");
  element.setAttribute("geometry", QString::fromLatin1(result.geometryKey));
  element.setAttribute("model", result.model);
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
    auto wordElement = boxElement(doc, "word", word.box);
    wordElement.appendChild(doc.createTextNode(word.text));
    words.appendChild(wordElement);
  }
  element.appendChild(words);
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

bool readGptResult(const QDomElement& element, GptResult& result) {
  result.geometryKey = element.attribute("geometry").toLatin1();
  result.model = element.attribute("model");
  if (result.geometryKey.isEmpty() || result.model.isEmpty()
      || !readBoolAttribute(element, "usage-available", result.usageAvailable)
      || !readNonNegativeLongLong(element, "elapsed-ms", result.elapsedMilliseconds)
      || !readNonNegativeLongLong(element, "api-ms", result.apiMilliseconds)
      || !readNonNegativeLongLong(element, "input-tokens", result.inputTokens)
      || !readNonNegativeLongLong(element, "output-tokens", result.outputTokens)
      || !readNonNegativeLongLong(element, "cache-read-tokens", result.cacheReadTokens)
      || !readNonNegativeLongLong(element, "cache-write-tokens", result.cacheWriteTokens)
      || !readNonNegativeLongLong(element, "reasoning-tokens", result.reasoningTokens)
      || !readNonNegativeInt(element, "api-calls", result.apiCalls)
      || !readNonNegativeInt(element, "premium-request-cost", result.premiumRequestCost)) {
    return false;
  }
  result.usageError = element.attribute("usage-error");
  result.markdown = element.firstChildElement("markdown").text();
  const auto words = element.firstChildElement("words");
  for (auto word = words.firstChildElement("word"); !word.isNull(); word = word.nextSiblingElement("word")) {
    const QRect box = readBox(word);
    if (box.isEmpty() || word.text().isEmpty()) {
      return false;
    }
    result.words.append({word.text(), box});
  }
  const auto uncertain = element.firstChildElement("uncertain");
  for (auto reading = uncertain.firstChildElement("reading"); !reading.isNull();
       reading = reading.nextSiblingElement("reading")) {
    if (!reading.hasAttribute("best-reading") || !reading.hasAttribute("location")) {
      return false;
    }
    result.uncertain.append({reading.attribute("best-reading"), reading.attribute("location")});
  }
  return !words.isNull();
}
}  // namespace

QDomElement toXml(const Page& page, QDomDocument& doc) {
  auto root = doc.createElement("page");
  root.setAttribute("geometry", QString::fromLatin1(page.geometryKey));
  root.setAttribute("confirmed", page.confirmed ? 1 : 0);
  for (const Paragraph& p : page.paragraphs) {
    auto par = boxElement(doc, "paragraph", p.box);
    par.setAttribute("block", p.block);
    par.setAttribute("ocr-language", p.recognizedWith);
    if (!p.languageOverride.isEmpty()) {
      par.setAttribute("language-override", p.languageOverride);
    }
    if (!p.textLanguage.isEmpty()) {
      par.setAttribute("text-language", p.textLanguage);
    }
    for (const Line& l : p.lines) {
      auto line = boxElement(doc, "line", l.box);
      line.setAttribute("slope", QString::number(l.slope, 'g', 17));
      line.setAttribute("intercept", QString::number(l.intercept, 'g', 17));
      for (const Word& w : l.words) {
        auto word = boxElement(doc, "word", w.box);
        word.appendChild(doc.createTextNode(w.text));
        line.appendChild(word);
      }
      par.appendChild(line);
    }
    root.appendChild(par);
  }
  if (page.hasRecognitionStatistics) {
    root.appendChild(statisticsElement(page.recognitionStatistics, doc));
  }
  if (page.gptResult) {
    root.appendChild(gptResultElement(*page.gptResult, doc));
  }
  return root;
}

std::optional<Page> fromXml(const QDomElement& root) {
  Page page;
  page.geometryKey = root.attribute("geometry").toLatin1();
  if (page.geometryKey.isEmpty()) {
    return std::nullopt;
  }
  page.confirmed = root.attribute("confirmed") == "1";
  for (auto par = root.firstChildElement("paragraph"); !par.isNull(); par = par.nextSiblingElement("paragraph")) {
    Paragraph p;
    p.box = readBox(par);
    if (p.box.isEmpty()) {
      return std::nullopt;
    }
    p.block = par.attribute("block").toInt();
    p.recognizedWith = par.attribute("ocr-language");
    p.languageOverride = par.attribute("language-override");
    p.textLanguage = par.attribute("text-language");
    for (auto line = par.firstChildElement("line"); !line.isNull(); line = line.nextSiblingElement("line")) {
      Line l;
      l.box = readBox(line);
      bool okSlope, okIntercept;
      l.slope = line.attribute("slope").toDouble(&okSlope);
      l.intercept = line.attribute("intercept").toDouble(&okIntercept);
      if (l.box.isEmpty() || !okSlope || !okIntercept || !std::isfinite(l.slope) || !std::isfinite(l.intercept)) {
        return std::nullopt;
      }
      for (auto word = line.firstChildElement("word"); !word.isNull(); word = word.nextSiblingElement("word")) {
        const QRect box = readBox(word);
        if (box.isEmpty()) {
          return std::nullopt;
        }
        l.words.append({word.text(), box});
      }
      p.lines.append(std::move(l));
    }
    page.paragraphs.append(std::move(p));
  }
  const auto statistics = root.firstChildElement("recognition-statistics");
  if (!statistics.isNull()) {
    if (!readStatistics(statistics, page.recognitionStatistics)) {
      return std::nullopt;
    }
    page.hasRecognitionStatistics = true;
  }
  const auto gpt = root.firstChildElement("gpt-6-luna");
  if (!gpt.isNull()) {
    GptResult result;
    if (!readGptResult(gpt, result)) {
      return std::nullopt;
    }
    page.gptResult = std::move(result);
  }
  return page;
}
}  // namespace document_ocr
