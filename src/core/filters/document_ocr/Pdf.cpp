// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Pdf.h"

#include <QFontMetricsF>
#include <QPageLayout>
#include <QPainter>
#include <QPdfWriter>
#include <QReadLocker>
#include <QSaveFile>

#include <algorithm>
#include <cmath>
#include <limits>

#include "ImageAllocationLimit.h"
#include "Model.h"

namespace document_ocr {

void drawTextLayer(QPainter& painter, const Page& page) {
  QFont font(QStringLiteral("sans-serif"));
  font.setPixelSize(100);
  font.setStyleStrategy(QFont::PreferNoShaping);
  painter.setFont(font);
  painter.setPen(Qt::transparent);
  const QFontMetricsF metrics(font, painter.device());
  for (const Paragraph& paragraph : outputParagraphs(page)) {
    for (const Line& line : paragraph.lines) {
      for (const Word& word : line.words) {
        if (word.box.isEmpty() || word.text.isEmpty()) {
          continue;
        }
        const qreal advance = metrics.horizontalAdvance(word.text);
        if (advance <= 0) {
          continue;
        }
        // hOCR baselines use the lower left of the line box, not the page origin.
        const double baseline = double(line.box.y()) + line.box.height() + line.intercept
                                + line.slope * (double(word.box.x()) - line.box.x());
        if (!std::isfinite(baseline) || !std::isfinite(line.slope)) {
          continue;
        }
        painter.save();
        painter.translate(word.box.x(), baseline);
        // Keep each word on one PDF text baseline. Some extractors split a
        // sheared word into fragments even though its glyphs are contiguous.
        painter.scale(word.box.width() / advance, word.box.height() / metrics.height());
        painter.drawText(QPointF(0, 0), word.text);
        painter.restore();
      }
    }
  }
}

bool exportPagePdf(const QString& path, const QImage& raster, const Page& page, int dpi, QString& error) {
  error.clear();
  if (unresolvedOcrCorrections(page) > 0) {
    error = QStringLiteral("Cannot export: approved OCR corrections cannot be matched to the selected output.");
    return false;
  }
  if (raster.isNull() || dpi <= 0 || raster.dotsPerMeterX() <= 0 || raster.dotsPerMeterY() <= 0) {
    error = QStringLiteral("Cannot export a page without a raster and positive resolution.");
    return false;
  }
  const QSizeF inches(raster.width() / (0.0254 * raster.dotsPerMeterX()),
                      raster.height() / (0.0254 * raster.dotsPerMeterY()));
  const QSizeF pixels = inches * dpi;
  if (std::max(pixels.width(), pixels.height()) > std::numeric_limits<int>::max()
      || std::max(inches.width(), inches.height()) * 72 > std::numeric_limits<int>::max()) {
    error = QStringLiteral("The requested PDF page is too large.");
    return false;
  }
  const QSize outputSize = pixels.toSize().expandedTo(QSize(1, 1));
  QImage image;
  {
    QReadLocker lock(&ImageAllocationLimit::readWriteLock());
    ImageAllocationLimitInfo limit;
    if (ImageAllocationLimit::exceeds(outputSize, 32, &limit)) {
      error = QStringLiteral("Rendering the PDF at %1 DPI exceeds the %2 MiB image allocation limit.")
                  .arg(dpi)
                  .arg(limit.currentLimitMb);
      return false;
    }
    image = raster.scaled(outputSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
  }
  if (image.isNull()) {
    error = QStringLiteral("Could not resample the page image.");
    return false;
  }
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly)) {
    error = file.errorString();
    return false;
  }
  {
    QPdfWriter writer(&file);
    writer.setResolution(dpi);
    // A custom QPageSize already has the desired orientation (including landscape).
    const QPageSize pageSize(inches, QPageSize::Inch, QString(), QPageSize::ExactMatch);
    const QPageLayout layout(pageSize, QPageLayout::Portrait, QMarginsF(), QPageLayout::Point);
    if (!writer.setPageLayout(layout)) {
      error = QStringLiteral("Could not set the PDF page dimensions.");
      return false;
    }
    QPainter painter;
    if (!painter.begin(&writer)) {
      error = QStringLiteral("Could not start writing the PDF.");
      return false;
    }
    painter.setRenderHint(QPainter::LosslessImageRendering);
    painter.scale(double(writer.width()) / raster.width(), double(writer.height()) / raster.height());
    painter.drawImage(QRectF(0, 0, raster.width(), raster.height()), image);
    Page textPage = page;
    scalePageForRaster(textPage, raster.size());
    drawTextLayer(painter, textPage);
    if (!painter.end()) {
      error = QStringLiteral("Could not finish writing the PDF.");
      return false;
    }
  }
  if (!file.commit()) {
    error = file.errorString();
    return false;
  }
  return true;
}
}  // namespace document_ocr
