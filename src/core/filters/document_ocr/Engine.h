// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "Model.h"

#include <QStringList>

#include <functional>

class QImage;
class TaskStatus;

namespace document_ocr {
enum class RecognitionStage { Otsu, Complete };

using RecognitionProgressCallback
    = std::function<void(RecognitionStage, int completed, int total, const RecognitionStatistics&)>;

QStringList installedLanguages(QString& error);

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

bool parseDoctrJson(const QByteArray& json, const QSize& rasterSize, OcrModelResult& result, QString& error);

bool parsePeroJson(const QByteArray& json, const QSize& rasterSize, OcrModelResult& result, QString& error);

bool recognizeDoctr(const QImage& page,
                    const QString& executable,
                    OcrModelResult& result,
                    QString& error,
                    const TaskStatus& status);

bool recognizePero(const QImage& page,
                   const QString& executable,
                   const QString& configPath,
                   const QString& device,
                   OcrModelResult& result,
                   QString& error,
                   const TaskStatus& status);
}  // namespace document_ocr
