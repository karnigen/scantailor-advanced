// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

#include "filters/document_ocr/Model.h"

class OutputFileNameGenerator;
class PageId;
class PageSequence;

class ProcessedPagesExporter {
 public:
  using ProgressCallback = std::function<bool(int completed, int total)>;
  using OcrPageProvider = std::function<std::optional<document_ocr::Page>(const PageId&)>;

  static QStringList supportedImageFormats();

  static bool exportImages(const PageSequence& pages,
                           const OutputFileNameGenerator& fileNameGenerator,
                           const QString& outputDirectory,
                           const QString& format,
                           const ProgressCallback& progress,
                           QString* errorMessage);

  static bool exportPdf(const PageSequence& pages,
                        const OutputFileNameGenerator& fileNameGenerator,
                        const QString& outputFilePath,
                        const ProgressCallback& progress,
                        QString* errorMessage);

  static bool exportPdf(const PageSequence& pages,
                        const OutputFileNameGenerator& fileNameGenerator,
                        const QString& outputFilePath,
                        const OcrPageProvider& ocrPageProvider,
                        const ProgressCallback& progress,
                        QString* errorMessage);
};
