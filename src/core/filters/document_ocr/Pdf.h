// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QImage>
#include <QString>

namespace document_ocr {
struct Page;

bool exportPagePdf(const QString& path, const QImage& raster, const Page& page, int dpi, QString& error);
}  // namespace document_ocr
