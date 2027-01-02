// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QByteArray>
#include <QDomDocument>
#include <QList>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>

#include <map>
#include <optional>

namespace document_ocr {
struct Word {
  QString text;
  QRect box;
  std::optional<double> confidence = std::nullopt;
  QString stableId{};
};
struct Line {
  QRect box;
  double slope = 0;
  double intercept = 0;
  QList<Word> words;
};
struct Paragraph {
  QRect box;
  QString languageOverride;
  QString recognizedWith;
  QList<Line> lines;
  int block = 0;
};

struct RecognitionStatistics {
  bool otsuAttempted = false;
  bool otsuCompleted = false;
  bool adaptiveOtsuAttempted = false;
  bool adaptiveOtsuCompleted = false;
  bool ovisAttempted = false;
  bool ovisCompleted = false;
  int otsuBoxes = 0;
  int adaptiveOtsuBoxes = 0;
  int candidateBoxes = 0;
  int ovisRequests = 0;
  int confirmedWords = 0;
  int rejectedWords = 0;
  int correctedWords = 0;
  qint64 otsuMilliseconds = 0;
  qint64 adaptiveOtsuMilliseconds = 0;
  qint64 ovisMilliseconds = 0;
  qint64 totalMilliseconds = 0;
};

enum class OcrAttemptStatus {
  NotAttempted,
  TextFound,
  NoText,
  Failed,
};

enum class OutputModel {
  Tesseract,
  DocTR,
  Pero,
};

enum class ConsensusSource {
  OcrMajority,
  ChandraMarkdown,
};

struct ConsensusReading {
  QString text;
  ConsensusSource source = ConsensusSource::OcrMajority;
  int votes = 0;
};

QString outputModelId(OutputModel model);
QString outputModelName(OutputModel model);
std::optional<ConsensusReading> resolveConsensusReading(const QStringList& readings,
                                                        const QStringList& contextBefore,
                                                        const QStringList& contextAfter,
                                                        const QString& chandraMarkdown);
QStringList alignChandraWords(const QStringList& outputWords,
                              const QString& markdown,
                              QList<QPair<int, int>>* markdownRanges = nullptr);
struct ChandraGroupReading {
  int start = 0;
  int count = 0;
  QString text;
  int markdownStart = -1;
  int markdownEnd = -1;
};
QList<ChandraGroupReading> alignChandraGroups(const QStringList& outputWords,
                                              const QString& markdown,
                                              bool* tooLarge = nullptr);

struct UncertainReading {
  QString bestReading;
  QString location;
};

struct OcrModelResult {
  QByteArray geometryKey;
  QString model;
  QString markdown;
  QString engineVersion;
  QString detectionModel;
  QString recognitionModel;
  QSize rasterSize;
  int rasterDpiX = 0;
  int rasterDpiY = 0;
  QList<Paragraph> paragraphs;
  QList<Word> words;
  QList<UncertainReading> uncertain;
  QString usageError;
  bool usageAvailable = false;
  qint64 elapsedMilliseconds = 0;
  qint64 apiMilliseconds = 0;
  qint64 inputTokens = 0;
  qint64 outputTokens = 0;
  qint64 cacheReadTokens = 0;
  qint64 cacheWriteTokens = 0;
  qint64 reasoningTokens = 0;
  int apiCalls = 0;
  int premiumRequestCost = 0;
};

struct OcrCorrection {
  QByteArray geometryKey;
  QRect box;
  QString text;
  bool group = false;
  bool omitted = false;
  bool restoreCorrection = false;
  QString omissionModel{};
  QString omissionSource{};
  QString anchorModel{};
  QString anchorSource{};
  int anchorCount = 0;
  int anchorWordIndex = -1;
  QStringList anchorTokenIds{};
};

struct OcrTextAddition {
  QByteArray geometryKey;
  QString outputModel;
  QString sourceModel;
  QSize rasterSize;
  QRect box;
  QString text;
  QString id{};
};

struct OcrReviewApproval {
  QByteArray geometryKey;
  QString outputModel;
  QRect box;
  QString text;
};

struct ComparisonReview {
  QByteArray geometryKey;
  QString outputModel;
  int pendingDifferences = 0;

  bool operator==(const ComparisonReview& other) const {
    return geometryKey == other.geometryKey && outputModel == other.outputModel
           && pendingDifferences == other.pendingDifferences;
  }
};

enum class ComparisonReviewStatus { Unavailable, NotCompared, Pending, Complete };

struct Page {
  qint64 revision = 0;
  QList<Paragraph> paragraphs;
  QByteArray geometryKey;
  QString model{QStringLiteral("tesseract")};
  QSize rasterSize;
  int rasterDpiX = 0;
  int rasterDpiY = 0;
  RecognitionStatistics recognitionStatistics;
  std::map<QString, OcrModelResult> modelResults;
  QList<OcrCorrection> corrections;
  QList<OcrTextAddition> textAdditions;
  QList<OcrReviewApproval> reviewApprovals;
  std::optional<ComparisonReview> comparisonReview;
  std::map<QString, OcrAttemptStatus> modelAttempts;
  std::optional<OutputModel> outputModel;
  OcrAttemptStatus lastOcrAttempt = OcrAttemptStatus::NotAttempted;
  bool confirmed = false;
  bool stale = false;
  bool hasRecognitionStatistics = false;
};

void preserveCurrentModelResult(Page& page);
bool hasOcrResult(const Page& page);
bool hasModelText(const Page& page, const QString& model);
OcrAttemptStatus modelAttemptStatus(const Page& page, const QString& model);
void setModelAttemptStatus(Page& page, const QString& model, OcrAttemptStatus status);
OutputModel outputModelForPage(const Page& page);
QList<Paragraph> outputParagraphs(const Page& page);
int unresolvedOcrCorrections(const Page& page);
QList<int> unresolvedOcrCorrectionIndexes(const Page& page);
inline constexpr int maxOutputGroupWords = 3;
bool isOutputWordGroupValid(const QList<Paragraph>& paragraphs, int paragraph, int line, int word, int count);
bool correctOutputWord(Page& page, int paragraph, int line, int word, const QString& text, const QByteArray& geometry);
bool correctOutputGroup(Page& page,
                        int paragraph,
                        int line,
                        int word,
                        int count,
                        const QString& text,
                        const QByteArray& geometry);
bool replaceOutputGroup(Page& page,
                        int paragraph,
                        int line,
                        int word,
                        int count,
                        const QString& text,
                        const QByteArray& geometry);
bool addOutputText(Page& page,
                   const QRect& box,
                   const QSize& rasterSize,
                   const QString& text,
                   const QString& sourceModel,
                   const QByteArray& geometry);
bool omitOutputGroup(Page& page, int paragraph, int line, int word, int count, const QByteArray& geometry);
bool approveOutputGroup(Page& page, int paragraph, int line, int word, int count, const QByteArray& geometry);
QList<OcrReviewApproval> currentOutputReviewApprovals(const Page& page,
                                                      const QList<Paragraph>& output,
                                                      const QByteArray& geometry);
bool isOutputReviewApproved(const Page& page,
                            const QList<Paragraph>& output,
                            const QRect& box,
                            const QString& text,
                            const QByteArray& geometry);
bool hasCurrentOutputText(const Page& page);
ComparisonReviewStatus comparisonReviewStatus(const Page& page);
void updateOcrStaleness(Page& page, const QByteArray& geometryKey);
int applyOcrMajority(Page& page, const QByteArray& geometryKey);
QRect scaleRectForRaster(const QRect& rect, const QSize& sourceSize, const QSize& targetSize);
void scalePageForRaster(Page& page, const QSize& targetSize);

QDomElement toXml(const Page& page, QDomDocument& doc);
std::optional<Page> fromXml(const QDomElement& element);
}  // namespace document_ocr
