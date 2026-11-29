// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QImage>
#include <QPainter>
#include <QRectF>
#include <QSize>
#include <QTransform>
#include <QtMath>

#include <optional>

namespace page_number {

inline QImage transformPageForNumberRegion(const QImage& image,
                                           const QTransform& imageToFiltered,
                                           const QRectF& filteredBounds) {
  const QSize transformedSize(qCeil(filteredBounds.width()), qCeil(filteredBounds.height()));
  if (transformedSize.isEmpty()) {
    return {};
  }

  QImage transformed(transformedSize, QImage::Format_ARGB32);
  transformed.setDotsPerMeterX(image.dotsPerMeterX());
  transformed.setDotsPerMeterY(image.dotsPerMeterY());
  transformed.fill(Qt::white);

  QTransform transform = imageToFiltered;
  transform.setMatrix(transform.m11(), transform.m12(), transform.m13(), transform.m21(), transform.m22(),
                      transform.m23(), transform.m31() - filteredBounds.left(), transform.m32() - filteredBounds.top(),
                      transform.m33());
  QPainter painter(&transformed);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  painter.setWorldTransform(transform);
  painter.drawImage(QPointF(0.0, 0.0), image);
  return transformed;
}

inline QRect regionInPixels(const QRectF& region, const QSize& imageSize) {
  const int left = qFloor(region.x());
  const int top = qFloor(region.y());
  const int right = qCeil(region.right());
  const int bottom = qCeil(region.bottom());
  return QRect(QPoint(left, top), QPoint(right - 1, bottom - 1))
      .intersected(QRect(0, 0, imageSize.width(), imageSize.height()));
}

inline std::optional<QRectF> originalToFilteredRegion(const QRectF& originalRegion,
                                                      const QSize& originalImageSize,
                                                      const QTransform& imageToFiltered,
                                                      const QRectF& filteredBounds) {
  if (originalImageSize.isEmpty() || filteredBounds.isEmpty() || originalRegion.isEmpty()) {
    return std::nullopt;
  }

  const QRectF originalPixels(
      originalRegion.x() * originalImageSize.width(), originalRegion.y() * originalImageSize.height(),
      originalRegion.width() * originalImageSize.width(), originalRegion.height() * originalImageSize.height());
  const QRectF filteredPixels = imageToFiltered.mapRect(originalPixels).intersected(filteredBounds);
  if (filteredPixels.isEmpty()) {
    return std::nullopt;
  }

  return QRectF((filteredPixels.x() - filteredBounds.x()) / filteredBounds.width(),
                (filteredPixels.y() - filteredBounds.y()) / filteredBounds.height(),
                filteredPixels.width() / filteredBounds.width(), filteredPixels.height() / filteredBounds.height());
}

inline std::optional<QRectF> filteredToOriginalRegion(const QRectF& filteredRegion,
                                                      const QSize& originalImageSize,
                                                      const QTransform& imageToFiltered,
                                                      const QRectF& filteredBounds) {
  if (originalImageSize.isEmpty() || filteredBounds.isEmpty() || filteredRegion.isEmpty()) {
    return std::nullopt;
  }

  bool invertible = false;
  const QTransform filteredToImage = imageToFiltered.inverted(&invertible);
  if (!invertible) {
    return std::nullopt;
  }

  const QRectF filteredPixels(filteredBounds.x() + filteredRegion.x() * filteredBounds.width(),
                              filteredBounds.y() + filteredRegion.y() * filteredBounds.height(),
                              filteredRegion.width() * filteredBounds.width(),
                              filteredRegion.height() * filteredBounds.height());
  const QRectF originalPixels
      = filteredToImage.mapRect(filteredPixels).intersected(QRectF(QPointF(0.0, 0.0), originalImageSize));
  if (originalPixels.isEmpty()) {
    return std::nullopt;
  }

  return QRectF(originalPixels.x() / originalImageSize.width(), originalPixels.y() / originalImageSize.height(),
                originalPixels.width() / originalImageSize.width(),
                originalPixels.height() / originalImageSize.height());
}

}  // namespace page_number
