// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "ImageView.h"

#include <QColor>
#include <QPainter>
#include <QPen>

#include "ImagePresentation.h"
#include "OptionsWidget.h"

namespace page_number {

ImageView::ImageView(const QImage& image,
                     const QImage& downscaledImage,
                     const ImageTransformation& xform,
                     const QRectF& resultBounds,
                     const OptionsWidget& optionsWidget)
    : ImageViewBase(image,
                    downscaledImage,
                    ImagePresentation(xform.transform(), xform.resultingPreCropArea(), xform.resultingRect())),
      m_optionsWidget(optionsWidget),
      m_virtualImageRect(xform.resultingRect()),
      m_regions(optionsWidget.regions()),
      m_resultBounds(resultBounds),
      m_dragHandler(*this),
      m_zoomHandler(*this) {
  rootInteractionHandler().makeLastFollower(*this);
  rootInteractionHandler().makeLastFollower(m_dragHandler);
  rootInteractionHandler().makeLastFollower(m_zoomHandler);
}

void ImageView::regionsChanged() {
  m_regions = m_optionsWidget.regions();
  update();
}

void ImageView::onPaint(QPainter& painter, const InteractionState&) {
  painter.save();
  QPen regionPen(QColor(0x00, 0x9d, 0x9f), 2.0, Qt::DashLine);
  regionPen.setCosmetic(true);
  painter.setPen(regionPen);
  painter.setBrush(Qt::NoBrush);
  for (const QRectF& region : m_regions) {
    const QRectF virtualRect(m_virtualImageRect.x() + region.x() * m_virtualImageRect.width(),
                             m_virtualImageRect.y() + region.y() * m_virtualImageRect.height(),
                             region.width() * m_virtualImageRect.width(),
                             region.height() * m_virtualImageRect.height());
    painter.drawRect(virtualRect);
  }

  if (!m_resultBounds.isNull()) {
    QPen resultPen(QColor(0xd0, 0x32, 0x32), 2.0);
    resultPen.setCosmetic(true);
    painter.setPen(resultPen);
    painter.setBrush(QColor(0xd0, 0x32, 0x32, 35));
    const QRectF virtualRect(m_virtualImageRect.x() + m_resultBounds.x() * m_virtualImageRect.width(),
                             m_virtualImageRect.y() + m_resultBounds.y() * m_virtualImageRect.height(),
                             m_resultBounds.width() * m_virtualImageRect.width(),
                             m_resultBounds.height() * m_virtualImageRect.height());
    painter.drawRect(virtualRect);
  }
  painter.restore();
}

}  // namespace page_number
