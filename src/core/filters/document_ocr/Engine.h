// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "Model.h"

#include <QStringList>

#include <functional>

class QImage;
class TaskStatus;

namespace document_ocr {
enum class RecognitionStage { Otsu, AdaptiveOtsu, Ovis, Complete };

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

using RecognitionProgressCallback
    = std::function<void(RecognitionStage, int completed, int total, const RecognitionStatistics&)>;

QStringList installedLanguages(QString& error);

bool hasMinimumOcrAgreement(const QString& tesseractText, const QString& ovisText);

bool recognize(const QImage& page,
               const QRect& region,
               const QString& languages,
               bool singleParagraph,
               QList<Paragraph>& result,
               QString& error,
               const TaskStatus& status,
               RecognitionStatistics* statistics = nullptr,
               const RecognitionProgressCallback& progress = {});

// hOCR coordinates are local to region; baseline coefficients stay relative to the line's bottom-left.
bool parseHocr(const QByteArray& hocr,
               const QRect& region,
               const QString& languages,
               QList<Paragraph>& result,
               QString& error);
}  // namespace document_ocr
