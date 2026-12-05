// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Engine.h"

#include <core/ApplicationSettings.h>
#include <core/filters/page_number/OcrEngine.h>
#include <foundation/TaskStatus.h>

#include <QBuffer>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QImage>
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
#include <QVector>

#include <algorithm>
#include <cmath>
#include <exception>
#include <utility>

namespace document_ocr {
namespace {

constexpr auto kOvisModel = "hf.co/michalland/OvisOCR3-GGUF:Q8_0";
constexpr int kOvisTimeoutSeconds = 60;
constexpr double kMinimumTextAgreement = 0.5;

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

bool readLine(const QDomElement& element,
              const QRect& region,
              Line& line,
              const QString& paragraphLang,
              bool& mixedLanguage) {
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
  const QString lineLang = element.attribute(QStringLiteral("lang"), paragraphLang);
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
    mixedLanguage |= el.attribute(QStringLiteral("lang"), lineLang) != paragraphLang;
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

struct WordCandidate {
  Word word;
  QStringList sourceTexts;
  int primaryIndex = -1;
  int secondaryParagraph = -1;
  int secondaryLine = -1;
  QString recognizedText;
  bool confirmed = false;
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

double boxIntersectionOverUnion(const QRect& first, const QRect& second) {
  const QRect intersection = first.intersected(second);
  if (intersection.isEmpty()) {
    return 0.0;
  }
  const double intersectionArea = double(intersection.width()) * intersection.height();
  const double firstArea = double(first.width()) * first.height();
  const double secondArea = double(second.width()) * second.height();
  const double unionArea = firstArea + secondArea - intersectionArea;
  return unionArea > 0.0 ? intersectionArea / unionArea : 0.0;
}

QVector<WordCandidate> mergeCandidates(const QList<Paragraph>& primary,
                                       const QList<Paragraph>& secondary,
                                       int& primaryCount) {
  QVector<WordCandidate> candidates;
  primaryCount = 0;
  for (const Paragraph& paragraph : primary) {
    for (const Line& line : paragraph.lines) {
      for (const Word& word : line.words) {
        candidates.append({word, {word.text}, primaryCount++, -1, -1, {}, false});
      }
    }
  }

  for (int paragraphIndex = 0; paragraphIndex < secondary.size(); ++paragraphIndex) {
    const Paragraph& paragraph = secondary[paragraphIndex];
    for (int lineIndex = 0; lineIndex < paragraph.lines.size(); ++lineIndex) {
      const Line& line = paragraph.lines[lineIndex];
      for (const Word& word : line.words) {
        int bestIndex = -1;
        double bestOverlap = 0.0;
        for (int i = 0; i < primaryCount; ++i) {
          const double overlap = boxIntersectionOverUnion(candidates[i].word.box, word.box);
          if (overlap > bestOverlap) {
            bestOverlap = overlap;
            bestIndex = i;
          }
        }
        if (bestIndex >= 0 && bestOverlap >= 0.5) {
          if (!candidates[bestIndex].sourceTexts.contains(word.text)) {
            candidates[bestIndex].sourceTexts.append(word.text);
          }
        } else {
          candidates.append({word, {word.text}, -1, paragraphIndex, lineIndex, {}, false});
        }
      }
    }
  }
  return candidates;
}

bool runTesseractHocr(const QByteArray& imageData,
                      const QRect& region,
                      const QString& languages,
                      const bool singleParagraph,
                      const int thresholdingMethod,
                      QList<Paragraph>& result,
                      QString& error,
                      const TaskStatus& status) {
  QProcess process;
  ProcessCleanup cleanup(process);
  const ExternalToolSettings tools = ApplicationSettings::getInstance().getExternalToolSettings();
  process.setProcessEnvironment(tools.tesseractEnvironment());
  process.start(tools.tesseractExecutable(),
                {QStringLiteral("stdin"), QStringLiteral("stdout"), QStringLiteral("-l"), languages,
                 QStringLiteral("--psm"), singleParagraph ? QStringLiteral("6") : QStringLiteral("3"),
                 QStringLiteral("-c"), QStringLiteral("thresholding_method=%1").arg(thresholdingMethod),
                 QStringLiteral("-c"), QStringLiteral("tessedit_create_hocr=1")});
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

QString normalizeOcrText(const QString& text) {
  const QString normalized = text.normalized(QString::NormalizationForm_D).toCaseFolded();
  QString result;
  result.reserve(normalized.size());
  for (const QChar character : normalized) {
    const QChar::Category category = character.category();
    if (category == QChar::Mark_NonSpacing || category == QChar::Mark_SpacingCombining
        || category == QChar::Mark_Enclosing) {
      continue;
    }
    if (character.isLetterOrNumber()) {
      result.append(character);
    }
  }
  return result;
}

int levenshteinDistance(const QString& first, const QString& second) {
  QVector<int> previous(second.size() + 1);
  QVector<int> current(second.size() + 1);
  for (qsizetype column = 0; column <= second.size(); ++column) {
    previous[column] = int(column);
  }
  for (qsizetype row = 1; row <= first.size(); ++row) {
    current[0] = int(row);
    for (qsizetype column = 1; column <= second.size(); ++column) {
      const int substitutionCost = first[row - 1] == second[column - 1] ? 0 : 1;
      current[column]
          = std::min({previous[column] + 1, current[column - 1] + 1, previous[column - 1] + substitutionCost});
    }
    std::swap(previous, current);
  }
  return previous[second.size()];
}

bool recognizeWithOvis(QNetworkAccessManager& manager,
                       const QImage& crop,
                       const QString& languages,
                       QString& recognizedText,
                       QString& error,
                       const TaskStatus& status) {
  recognizedText.clear();
  error.clear();

  QImage modelImage = crop;
  if (modelImage.height() < 128) {
    modelImage = modelImage.scaledToHeight(128, Qt::SmoothTransformation);
  }
  QByteArray imageData;
  QBuffer imageBuffer(&imageData);
  if (!imageBuffer.open(QIODevice::WriteOnly) || !modelImage.save(&imageBuffer, "PNG")) {
    error = QStringLiteral("Could not encode an OCR word crop for Ovis.");
    return false;
  }

  QJsonObject requestObject;
  requestObject.insert(QStringLiteral("model"), QString::fromLatin1(kOvisModel));
  requestObject.insert(QStringLiteral("prompt"),
                       QStringLiteral("Read the text visible in this crop. Language: %1. Return only the text, "
                                      "without quotes or explanation. Return NONE if no readable text is present.")
                           .arg(languages));
  requestObject.insert(QStringLiteral("images"), QJsonArray{QString::fromLatin1(imageData.toBase64())});
  requestObject.insert(QStringLiteral("stream"), false);
  requestObject.insert(QStringLiteral("think"), false);
  requestObject.insert(QStringLiteral("keep_alive"), QStringLiteral("30m"));
  requestObject.insert(QStringLiteral("options"),
                       QJsonObject{{QStringLiteral("temperature"), 0.0}, {QStringLiteral("num_predict"), 48}});

  const ApplicationSettings& settings = ApplicationSettings::getInstance();
  QUrl endpoint;
  endpoint.setScheme(QStringLiteral("http"));
  endpoint.setHost(settings.getOllamaHost());
  endpoint.setPort(settings.getOllamaPort());
  endpoint.setPath(QStringLiteral("/api/generate"));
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
    try {
      status.throwIfCancelled();
    } catch (...) {
      cancellationException = std::current_exception();
      reply->abort();
      eventLoop.quit();
      return;
    }
    if (timer.elapsed() >= kOvisTimeoutSeconds * 1000) {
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
    error = QStringLiteral("Ovis OCR timed out after %1 seconds.").arg(kOvisTimeoutSeconds);
    return false;
  }

  const QByteArray response = reply->readAll();
  if (reply->error() != QNetworkReply::NoError) {
    const int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    error = QStringLiteral("Ollama Ovis request failed (HTTP %1): %2%3")
                .arg(statusCode)
                .arg(reply->errorString(),
                     response.trimmed().isEmpty() ? QString() : QStringLiteral(" — ") + QString::fromUtf8(response));
    reply->deleteLater();
    return false;
  }
  reply->deleteLater();

  QJsonParseError parseError;
  const QJsonDocument responseDocument = QJsonDocument::fromJson(response, &parseError);
  if (parseError.error != QJsonParseError::NoError || !responseDocument.isObject()) {
    error = QStringLiteral("Ollama returned an invalid Ovis response.");
    return false;
  }
  const QJsonObject responseObject = responseDocument.object();
  if (responseObject.contains(QStringLiteral("error"))) {
    error = QStringLiteral("Ollama Ovis request failed: %1")
                .arg(responseObject.value(QStringLiteral("error")).toString());
    return false;
  }
  if (responseObject.value(QStringLiteral("done_reason")).toString() == QLatin1String("length")) {
    error = QStringLiteral("Ovis reached its output token limit before returning the word.");
    return false;
  }
  recognizedText = responseObject.value(QStringLiteral("response")).toString().simplified();
  if (recognizedText.compare(QStringLiteral("NONE"), Qt::CaseInsensitive) == 0) {
    recognizedText.clear();
  }
  return true;
}

void addSecondaryWord(QList<Paragraph>& result, const QList<Paragraph>& secondary, const WordCandidate& candidate) {
  const Word& word = candidate.word;
  int bestParagraph = -1;
  int bestLine = -1;
  int bestDistance = std::numeric_limits<int>::max();
  for (int paragraphIndex = 0; paragraphIndex < result.size(); ++paragraphIndex) {
    const Paragraph& paragraph = result[paragraphIndex];
    for (int lineIndex = 0; lineIndex < paragraph.lines.size(); ++lineIndex) {
      const Line& line = paragraph.lines[lineIndex];
      const int verticalOverlap = qMin(line.box.bottom(), word.box.bottom()) - qMax(line.box.top(), word.box.top()) + 1;
      const int minHeight = qMin(line.box.height(), word.box.height());
      const int distance = qAbs(line.box.center().y() - word.box.center().y());
      if (minHeight > 0 && verticalOverlap >= minHeight / 2 && distance < bestDistance) {
        bestParagraph = paragraphIndex;
        bestLine = lineIndex;
        bestDistance = distance;
      }
    }
  }
  if (bestParagraph >= 0) {
    Paragraph& paragraph = result[bestParagraph];
    Line& line = paragraph.lines[bestLine];
    line.words.append(word);
    std::sort(line.words.begin(), line.words.end(),
              [](const Word& first, const Word& second) { return first.box.left() < second.box.left(); });
    line.box = line.box.united(word.box);
    paragraph.box = paragraph.box.united(word.box);
    return;
  }

  Paragraph paragraph = secondary.at(candidate.secondaryParagraph);
  const Line sourceLine = paragraph.lines.at(candidate.secondaryLine);
  paragraph.lines.clear();
  paragraph.box = word.box;
  Line line = sourceLine;
  line.box = word.box;
  line.words = {word};
  paragraph.lines.append(line);
  int insertionIndex = result.size();
  for (int i = 0; i < result.size(); ++i) {
    if (result[i].block == paragraph.block && result[i].box.top() > paragraph.box.top()) {
      insertionIndex = i;
      break;
    }
  }
  result.insert(insertionIndex, paragraph);
}

QList<Paragraph> buildConfirmedParagraphs(const QList<Paragraph>& primary,
                                          const QList<Paragraph>& secondary,
                                          const QVector<WordCandidate>& candidates,
                                          const int primaryCount) {
  QList<Paragraph> result;
  int candidateIndex = 0;
  for (const Paragraph& paragraph : primary) {
    Paragraph confirmedParagraph = paragraph;
    confirmedParagraph.box = {};
    confirmedParagraph.lines.clear();
    for (const Line& line : paragraph.lines) {
      Line confirmedLine = line;
      confirmedLine.box = {};
      confirmedLine.words.clear();
      for (int i = 0; i < line.words.size(); ++i) {
        const WordCandidate& candidate = candidates[candidateIndex++];
        if (!candidate.confirmed) {
          continue;
        }
        Word word = candidate.word;
        word.text = candidate.recognizedText;
        confirmedLine.words.append(word);
        confirmedLine.box = confirmedLine.box.united(word.box);
      }
      if (!confirmedLine.words.isEmpty()) {
        confirmedParagraph.box = confirmedParagraph.box.united(confirmedLine.box);
        confirmedParagraph.lines.append(std::move(confirmedLine));
      }
    }
    if (!confirmedParagraph.lines.isEmpty()) {
      result.append(std::move(confirmedParagraph));
    }
  }

  for (int i = primaryCount; i < candidates.size(); ++i) {
    const WordCandidate& candidate = candidates[i];
    if (!candidate.confirmed) {
      continue;
    }
    Word word = candidate.word;
    word.text = candidate.recognizedText;
    WordCandidate confirmedCandidate = candidate;
    confirmedCandidate.word = word;
    addSecondaryWord(result, secondary, confirmedCandidate);
  }
  return result;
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
      par.textLanguage = el.attribute(QStringLiteral("lang"));
      bool mixedLanguage = false;
      for (auto row = el.firstChildElement(); !row.isNull(); row = row.nextSiblingElement()) {
        if (!hasClass(row, QStringLiteral("ocr_line")) && !hasClass(row, QStringLiteral("ocr_header"))
            && !hasClass(row, QStringLiteral("ocr_caption")) && !hasClass(row, QStringLiteral("ocr_textfloat"))) {
          continue;
        }
        Line line;
        if (!readLine(row, region, line, par.textLanguage, mixedLanguage)) {
          error = QStringLiteral("Invalid hOCR line or word geometry.");
          return false;
        }
        if (!line.words.isEmpty()) {
          par.lines.append(std::move(line));
        }
      }
      if (mixedLanguage) {
        par.textLanguage.clear();
      }
      if (!par.lines.isEmpty()) {
        parsed.append(std::move(par));
      }
    }
  }
  result = std::move(parsed);
  return true;
}

bool hasMinimumOcrAgreement(const QString& tesseractText, const QString& ovisText) {
  const QString first = normalizeOcrText(tesseractText);
  const QString second = normalizeOcrText(ovisText);
  if (first.isEmpty() || second.isEmpty()) {
    return false;
  }
  const qsizetype maxLength = qMax(first.size(), second.size());
  const double similarity = 1.0 - double(levenshteinDistance(first, second)) / double(maxLength);
  return similarity >= kMinimumTextAgreement;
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
  const auto reportProgress = [&progress, &collected](RecognitionStage stage, int completed, int total) {
    if (progress) {
      progress(stage, completed, total, collected);
    }
  };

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

  QList<Paragraph> otsu;
  collected.otsuAttempted = true;
  QElapsedTimer otsuTimer;
  otsuTimer.start();
  reportProgress(RecognitionStage::Otsu, 0, 1);
  if (!runTesseractHocr(imageData, region, languages, singleParagraph, 0, otsu, error, status)) {
    collected.otsuMilliseconds = otsuTimer.elapsed();
    return false;
  }
  collected.otsuMilliseconds = otsuTimer.elapsed();
  collected.otsuCompleted = true;
  collected.otsuBoxes = wordCount(otsu);
  reportProgress(RecognitionStage::Otsu, 1, 1);

  QList<Paragraph> adaptiveOtsu;
  collected.adaptiveOtsuAttempted = true;
  QElapsedTimer adaptiveTimer;
  adaptiveTimer.start();
  reportProgress(RecognitionStage::AdaptiveOtsu, 0, 1);
  if (!runTesseractHocr(imageData, region, languages, singleParagraph, 1, adaptiveOtsu, error, status)) {
    collected.adaptiveOtsuMilliseconds = adaptiveTimer.elapsed();
    return false;
  }
  collected.adaptiveOtsuMilliseconds = adaptiveTimer.elapsed();
  collected.adaptiveOtsuCompleted = true;
  collected.adaptiveOtsuBoxes = wordCount(adaptiveOtsu);
  reportProgress(RecognitionStage::AdaptiveOtsu, 1, 1);

  const bool adaptiveIsPrimary = wordCount(adaptiveOtsu) >= wordCount(otsu);
  const QList<Paragraph>& primary = adaptiveIsPrimary ? adaptiveOtsu : otsu;
  const QList<Paragraph>& secondary = adaptiveIsPrimary ? otsu : adaptiveOtsu;
  int primaryCount = 0;
  QVector<WordCandidate> candidates = mergeCandidates(primary, secondary, primaryCount);
  collected.candidateBoxes = candidates.size();
  QNetworkAccessManager networkManager;
  if (!candidates.isEmpty()) {
    collected.ovisAttempted = true;
    QElapsedTimer ovisTimer;
    ovisTimer.start();
    reportProgress(RecognitionStage::Ovis, 0, candidates.size());
    for (int i = 0; i < candidates.size(); ++i) {
      status.throwIfCancelled();
      WordCandidate& candidate = candidates[i];
      const bool hasComparableText = std::any_of(candidate.sourceTexts.cbegin(), candidate.sourceTexts.cend(),
                                                 [](const QString& text) { return !normalizeOcrText(text).isEmpty(); });
      if (!hasComparableText) {
        ++collected.rejectedWords;
        collected.ovisMilliseconds = ovisTimer.elapsed();
        reportProgress(RecognitionStage::Ovis, i + 1, candidates.size());
        continue;
      }

      const int padding = qMax(2, candidate.word.box.height() / 8);
      const QRect cropRect = candidate.word.box.adjusted(-padding, -padding, padding, padding).intersected(page.rect());
      if (!cropRect.isValid() || cropRect.isEmpty()) {
        error = QStringLiteral("Tesseract returned a word box outside the OCR page.");
        collected.ovisMilliseconds = ovisTimer.elapsed();
        return false;
      }
      QString ovisText;
      ++collected.ovisRequests;
      if (!recognizeWithOvis(networkManager, page.copy(cropRect), languages, ovisText, error, status)) {
        collected.ovisMilliseconds = ovisTimer.elapsed();
        return false;
      }
      if (!ovisText.isEmpty()) {
        candidate.confirmed
            = std::any_of(candidate.sourceTexts.cbegin(), candidate.sourceTexts.cend(),
                          [&ovisText](const QString& text) { return hasMinimumOcrAgreement(text, ovisText); });
      }
      if (candidate.confirmed) {
        candidate.recognizedText = ovisText;
        ++collected.confirmedWords;
        const QString normalizedOvis = normalizeOcrText(ovisText);
        const bool exactSourceText
            = std::any_of(candidate.sourceTexts.cbegin(), candidate.sourceTexts.cend(),
                          [&normalizedOvis](const QString& text) { return normalizeOcrText(text) == normalizedOvis; });
        if (!exactSourceText) {
          ++collected.correctedWords;
        }
      } else {
        ++collected.rejectedWords;
      }
      collected.ovisMilliseconds = ovisTimer.elapsed();
      reportProgress(RecognitionStage::Ovis, i + 1, candidates.size());
    }
    collected.ovisCompleted = true;
  }
  status.throwIfCancelled();
  result = buildConfirmedParagraphs(primary, secondary, candidates, primaryCount);
  return true;
}

}  // namespace document_ocr
