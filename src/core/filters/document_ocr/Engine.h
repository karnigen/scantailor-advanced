// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "Model.h"

#include <QStringList>

#include <functional>

class QImage;
class TaskStatus;

namespace document_ocr {
enum class RecognitionStage { Otsu, AdaptiveOtsu, Ovis, Copilot, Complete };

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

bool recognizeWithGpt6Luna(const QImage& page,
                           const QString& languages,
                           const QByteArray& geometryKey,
                           GptResult& result,
                           QString& error,
                           const TaskStatus& status,
                           const RecognitionProgressCallback& progress = {});

bool parseGpt6LunaOutput(const QByteArray& jsonLines,
                         const QByteArray& usageJson,
                         const QSize& pageSize,
                         const QByteArray& geometryKey,
                         GptResult& result,
                         QString& error);

// hOCR coordinates are local to region; baseline coefficients stay relative to the line's bottom-left.
bool parseHocr(const QByteArray& hocr,
               const QRect& region,
               const QString& languages,
               QList<Paragraph>& result,
               QString& error);
}  // namespace document_ocr
