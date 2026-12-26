// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "Thumbnail.h"

#include <PolygonUtils.h>

#include <QPainter>
#include <utility>

#include "Utils.h"

using namespace imageproc;

namespace page_layout {
Thumbnail::Thumbnail(std::shared_ptr<ThumbnailPixmapCache> thumbnailCache,
                     const QSizeF& maxSize,
                     const ImageId& imageId,
                     const Params& params,
                     const ImageTransformation& xform,
                     const QPolygonF& physContentRect,
                     bool deviant,
                     const page_number::ThumbnailNumber& pageNumber)
    : ThumbnailBase(std::move(thumbnailCache), maxSize, imageId, xform, xform.resultingRect(), pageNumber.text),
      m_params(params),
      m_virtContentRect(xform.transform().map(physContentRect).boundingRect()),
      m_virtOuterRect(xform.resultingRect()),
      m_deviant(deviant),
      m_pageNumber(pageNumber) {
  if (!pageNumber.text.isEmpty()) {
    QString state;
    switch (pageNumber.state) {
      case page_number::ThumbnailState::NoOcr:
        state = pageNumber.warning ? tr("OCR failed or found no number") : tr("No OCR result");
        break;
      case page_number::ThumbnailState::CurrentOcr:
        state = tr("Unconfirmed OCR result");
        break;
      case page_number::ThumbnailState::StaleOcr:
        state = tr("Older OCR result");
        break;
      case page_number::ThumbnailState::Manual:
        state = tr("Unconfirmed manual number");
        break;
      case page_number::ThumbnailState::Confirmed:
        state = tr("Confirmed number");
        break;
      case page_number::ThumbnailState::NoNumber:
        state = tr("Intentionally unnumbered");
        break;
    }
    QString tip = tr("Page number: %1\n%2").arg(pageNumber.text, state);
    if (pageNumber.warning) {
      tip += tr("\nWarning: check page-number details");
    }
    setToolTip(tip);
  }
}

void Thumbnail::paintOverImage(QPainter& painter, const QTransform& imageToDisplay, const QTransform& thumbToDisplay) {
  // We work in display coordinates because we want to be
  // pixel-accurate with what we draw.
  painter.setWorldTransform(QTransform());

  const QTransform virtToDisplay(virtToThumb() * thumbToDisplay);

  const QRectF innerRect(virtToDisplay.map(m_virtContentRect).boundingRect());

  // We extend the outer rectangle because otherwise we may get white
  // thin lines near the edges due to rounding errors and the lack
  // of subpixel accuracy.  Doing that is actually OK, because what
  // we paint will be clipped anyway.
  const QRectF outerRect(virtToDisplay.map(m_virtOuterRect).boundingRect());

  QPainterPath outerOutline;
  outerOutline.addPolygon(outerRect);

  QPainterPath contentOutline;
  contentOutline.addPolygon(innerRect);

  painter.setRenderHint(QPainter::Antialiasing, true);

  QColor bgColor;
  QColor fgColor;
  if (m_params.alignment().isNull()) {
    // "Align with other pages" is turned off.
    // Different color is useful on a thumbnail list to
    // distinguish "safe" pages from potentially problematic ones.
    bgColor = QColor(0x58, 0x7f, 0xf4, 70);
    fgColor = QColor(0x00, 0x52, 0xff);
  } else {
    bgColor = QColor(0xbb, 0x00, 0xff, 40);
    fgColor = QColor(0xbe, 0x5b, 0xec);
  }

  // we round inner rect to check whether content rect is empty and this is just an adapted rect.
  const bool isNullContentRect = m_virtContentRect.toRect().isEmpty();

  // Draw margins.
  if (!isNullContentRect) {
    painter.fillPath(outerOutline.subtracted(contentOutline), bgColor);
  } else {
    painter.fillPath(outerOutline, bgColor);
  }

  QPen pen(fgColor);
  pen.setCosmetic(true);
  pen.setWidthF(1.0);
  painter.setPen(pen);
  painter.setBrush(Qt::NoBrush);

  // inner rect
  if (!isNullContentRect) {
    painter.drawRect(innerRect);
  }

  // outer rect
  if (!m_params.alignment().isNull()) {
    pen.setStyle(Qt::DashLine);
  }
  painter.setPen(pen);
  painter.drawRect(outerRect);

  if (!m_pageNumber.text.isEmpty()) {
    const double fontSize = std::max(7.0, std::min(outerRect.height() * 0.34, 30.0));
    QFont font = painter.font();
    font.setBold(true);
    font.setPixelSize(qRound(fontSize));
    painter.setFont(font);
    const QFontMetricsF metrics(font);
    const double markerHeight = m_pageNumber.warning ? std::max(7.0, fontSize * 0.55) : 0.0;
    const double badgeWidth
        = std::min(outerRect.width() * 0.9,
                   std::max(metrics.horizontalAdvance(m_pageNumber.text) + fontSize * 0.7, markerHeight + 4.0));
    const double badgeHeight = std::min(outerRect.height() * 0.7, fontSize * 1.4 + markerHeight);
    const QRectF badgeRect(outerRect.center().x() - badgeWidth / 2.0, outerRect.center().y() - badgeHeight / 2.0,
                           badgeWidth, badgeHeight);

    painter.setPen(Qt::NoPen);
    QColor color;
    switch (m_pageNumber.state) {
      case page_number::ThumbnailState::NoOcr:
        color = QColor(0x6a, 0x32, 0x9f);
        break;
      case page_number::ThumbnailState::CurrentOcr:
        color = QColor(0x17, 0x5a, 0xb6);
        break;
      case page_number::ThumbnailState::StaleOcr:
        color = QColor(0x60, 0x66, 0x6c);
        break;
      case page_number::ThumbnailState::Manual:
        color = QColor(0xb3, 0x26, 0x1e);
        break;
      case page_number::ThumbnailState::Confirmed:
        color = QColor(0x14, 0x73, 0x3c);
        break;
      case page_number::ThumbnailState::NoNumber:
        color = QColor(0x37, 0x37, 0x37);
        break;
    }
    painter.setBrush(color);
    painter.drawRoundedRect(badgeRect, badgeHeight * 0.15, badgeHeight * 0.15);
    const QRectF textRect(badgeRect.left(), badgeRect.top() + markerHeight, badgeRect.width(),
                          badgeRect.height() - markerHeight);
    while (font.pixelSize() > 5
           && (QFontMetricsF(font).horizontalAdvance(m_pageNumber.text) > textRect.width() - 4.0
               || QFontMetricsF(font).height() > textRect.height())) {
      font.setPixelSize(font.pixelSize() - 1);
    }
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(textRect, Qt::AlignCenter, m_pageNumber.text);
    if (m_pageNumber.warning) {
      const int markerSize = qMax(7, qRound(markerHeight));
      const QRectF markerRect(badgeRect.left(), badgeRect.top(), markerHeight, markerHeight);
      painter.setPen(Qt::NoPen);
      painter.setBrush(QColor(0xff, 0xe0, 0x70));
      painter.drawEllipse(markerRect);
      QFont markerFont(font);
      markerFont.setPixelSize(markerSize);
      painter.setFont(markerFont);
      painter.setPen(QColor(0x22, 0x22, 0x22));
      painter.drawText(markerRect, Qt::AlignCenter, QStringLiteral("!"));
    }
  }

  if (m_deviant) {
    painter.setWorldTransform(thumbToDisplay);
    paintDeviant(painter);
  }
}  // Thumbnail::paintOverImage
}  // namespace page_layout