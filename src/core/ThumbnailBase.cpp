// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "ThumbnailBase.h"

#include <PolygonUtils.h>

#include <QApplication>
#include <QCoreApplication>
#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>
#include <QStringList>
#include <QStyleOptionGraphicsItem>
#include <algorithm>
#include <cmath>
#include <utility>

#include "ApplicationSettings.h"
#include "PixmapRenderer.h"

using namespace imageproc;

class ThumbnailBase::LoadCompletionHandler : public AbstractCommand<void, const ThumbnailLoadResult&> {
  DECLARE_NON_COPYABLE(LoadCompletionHandler)

 public:
  explicit LoadCompletionHandler(ThumbnailBase* thumb) : m_thumb(thumb) {}

  void operator()(const ThumbnailLoadResult& result) override { m_thumb->handleLoadResult(result); }

 private:
  ThumbnailBase* m_thumb;
};


ThumbnailBase::ThumbnailBase(std::shared_ptr<ThumbnailPixmapCache> thumbnailCache,
                             const QSizeF& maxSize,
                             const ImageId& imageId,
                             const ImageTransformation& imageXform)
    : ThumbnailBase(std::move(thumbnailCache), maxSize, imageId, imageXform, imageXform.resultingRect()) {}

ThumbnailBase::ThumbnailBase(std::shared_ptr<ThumbnailPixmapCache> thumbnailCache,
                             const QSizeF& maxSize,
                             const ImageId& imageId,
                             const ImageTransformation& imageXform,
                             QRectF displayArea,
                             QString caption)
    : m_thumbnailCache(std::move(thumbnailCache)),
      m_maxSize(maxSize),
      m_imageId(imageId),
      m_imageXform(imageXform),
      m_displayArea(displayArea) {
  m_caption = std::move(caption);
  m_captionHeight = m_caption.isEmpty() ? 0.0 : 14.0;
  setImageXform(m_imageXform);
}

ThumbnailBase::~ThumbnailBase() = default;

QRectF ThumbnailBase::boundingRect() const {
  return m_boundingRect;
}

void ThumbnailBase::paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) {
  QPixmap pixmap;

  if (!m_completionHandler) {
    auto handler = std::make_shared<LoadCompletionHandler>(this);
    const ThumbnailPixmapCache::Status status = m_thumbnailCache->loadRequest(m_imageId, pixmap, handler);
    if (status == ThumbnailPixmapCache::QUEUED) {
      m_completionHandler.swap(handler);
    }
  }

  if (!pixmap.isNull()) {
    pixmap = preparePixmap(pixmap);
  }

  const QTransform thumbToDisplay = painter->worldTransform();
  const QTransform imageToDisplay = m_postScaleXform * thumbToDisplay;

  if (pixmap.isNull()) {
    const double border = 1.0;
    const double shadow = 2.0;
    QRectF rect(m_boundingRect);
    rect.adjust(border, border, -(border + shadow), -(border + shadow));

    painter->fillRect(m_boundingRect, QColor(0x00, 0x00, 0x00));
    painter->fillRect(rect, QColor(0xff, 0xff, 0xff));

    paintOverImage(*painter, imageToDisplay, thumbToDisplay);
    const QRectF displayRect(
        thumbToDisplay.map(QRectF(0.0, 0.0, m_boundingRect.width(), m_boundingRect.height() - m_captionHeight))
            .boundingRect());
    paintStatus(*painter, displayRect);
    paintUnsavedSettings(*painter, displayRect);
    paintCaption(*painter, thumbToDisplay);
    return;
  }

  const QSizeF origImageSize(m_imageXform.origRect().size());
  const double xPreScale = origImageSize.width() / pixmap.width();
  const double yPreScale = origImageSize.height() / pixmap.height();
  QTransform preScaleXform;
  preScaleXform.scale(xPreScale, yPreScale);

  const QTransform pixmapToThumb(preScaleXform * m_imageXform.transform() * m_postScaleXform);

  // The polygon to draw into in original image coordinates.
  QPolygonF imagePoly
      = PolygonUtils::round(m_imageXform.resultingPreCropArea().intersected(m_imageXform.resultingRect()));
  // The polygon to draw into in display coordinates.
  QPolygonF displayPoly(imageToDisplay.map(imagePoly));

  QRectF displayRect(imageToDisplay.map(PolygonUtils::round(m_displayArea)).boundingRect().toAlignedRect());

  QPixmap tempPixmap;
  const QString cacheKey(QString::fromLatin1("ThumbnailBase::tempPixmap"));
  if (!QPixmapCache::find(cacheKey, &tempPixmap) || (tempPixmap.width() < displayRect.width())
      || (tempPixmap.height() < displayRect.height())) {
    auto w = (int) displayRect.width();
    auto h = (int) displayRect.height();
    // Add some extra, to avoid rectreating the pixmap too often.
    w += w / 10;
    h += h / 10;

    tempPixmap = QPixmap(w, h);

    if (!tempPixmap.hasAlphaChannel()) {
      // This actually forces the alpha channel to be created.
      tempPixmap.fill(Qt::transparent);
    }

    QPixmapCache::insert(cacheKey, tempPixmap);
  }

  QPainter tempPainter;
  tempPainter.begin(&tempPixmap);

  QTransform tempAdjustment;
  tempAdjustment.translate(-displayRect.left(), -displayRect.top());

  tempPainter.setWorldTransform(pixmapToThumb * thumbToDisplay * tempAdjustment);
  // Turn off alpha compositing.
  tempPainter.setCompositionMode(QPainter::CompositionMode_Source);
  tempPainter.setRenderHint(QPainter::SmoothPixmapTransform);
  tempPainter.setRenderHint(QPainter::Antialiasing);
  PixmapRenderer::drawPixmap(tempPainter, pixmap);

  // Turn alpha compositing on again.
  tempPainter.setCompositionMode(QPainter::CompositionMode_SourceOver);
  // Setup the painter for drawing in thumbnail coordinates,
  // as required for paintOverImage().
  tempPainter.setWorldTransform(thumbToDisplay * tempAdjustment);
  tempPainter.save();
  prePaintOverImage(tempPainter, imageToDisplay * tempAdjustment, thumbToDisplay * tempAdjustment);
  tempPainter.restore();

  tempPainter.setPen(Qt::NoPen);
  tempPainter.setBrush(Qt::transparent);
  tempPainter.setWorldTransform(tempAdjustment);
  tempPainter.setCompositionMode(QPainter::CompositionMode_Clear);
  {
    QPainterPath outerPath;
    outerPath.addRect(displayRect);
    QPainterPath innerPath;
    innerPath.addPolygon(displayPoly);
    tempPainter.drawPath(outerPath.subtracted(innerPath));
  }

  // Turn alpha compositing on again.
  tempPainter.setCompositionMode(QPainter::CompositionMode_SourceOver);
  // Setup the painter for drawing in thumbnail coordinates,
  // as required for paintOverImage().
  tempPainter.setWorldTransform(thumbToDisplay * tempAdjustment);
  tempPainter.save();
  paintOverImage(tempPainter, imageToDisplay * tempAdjustment, thumbToDisplay * tempAdjustment);
  tempPainter.restore();

  tempPainter.end();

  painter->setWorldTransform(QTransform());
  painter->setClipRect(thumbToDisplay.map(m_boundingRect).boundingRect());
  painter->setRenderHint(QPainter::SmoothPixmapTransform, false);
  painter->setCompositionMode(QPainter::CompositionMode_SourceOver);
  painter->drawPixmap(displayRect.topLeft(), tempPixmap);
  paintStatus(*painter, displayRect);
  paintUnsavedSettings(*painter, displayRect);
  paintCaption(*painter, thumbToDisplay);
}  // ThumbnailBase::paint

void ThumbnailBase::paintStatus(QPainter& painter, const QRectF& displayRect) const {
  if (!m_status.hasAny() || displayRect.width() < 24.0 || displayRect.height() < 18.0) {
    return;
  }

  const bool missingTesseractOutput = m_status.tesseractSelectedForOutput && !m_status.tesseract;
  const bool missingDoctrOutput = m_status.doctrSelectedForOutput && !m_status.doctr;
  const bool missingPeroOutput = m_status.peroSelectedForOutput && !m_status.pero;
  const bool showComparisonBadge = m_status.ocrComparisonNeeded || m_status.pendingOcrDifferences > 0;
  const int count = int(m_status.tesseract) + int(m_status.doctr) + int(m_status.otherOcr) + int(m_status.confirmed)
                    + int(m_status.pero) + int(m_status.chandra) + int(missingTesseractOutput) + int(missingDoctrOutput)
                    + int(missingPeroOutput);
  const qreal nominalHeight = std::min<qreal>(16.0, std::max<qreal>(10.0, displayRect.height() * 0.16));
  const qreal nominalSelectedHeight = std::min<qreal>(20.0, std::max(nominalHeight, displayRect.height() * 0.22));
  const qreal nominalWidth = std::min<qreal>(14.0, nominalHeight * 0.9);
  const qreal nominalSelectedWidth = std::min<qreal>(18.0, nominalSelectedHeight * 0.9);
  const auto badgeWidth = [&](const bool selected) { return selected ? nominalSelectedWidth : nominalWidth; };
  const qreal nominalTotal
      = (m_status.tesseract ? badgeWidth(m_status.tesseractSelectedForOutput) : 0.0)
        + (m_status.doctr ? badgeWidth(m_status.doctrSelectedForOutput) : 0.0)
        + (m_status.pero ? badgeWidth(m_status.peroSelectedForOutput) : 0.0) + (m_status.chandra ? nominalWidth : 0.0)
        + (m_status.otherOcr ? nominalWidth : 0.0) + (m_status.confirmed ? nominalWidth : 0.0)
        + (missingTesseractOutput ? nominalSelectedWidth : 0.0) + (missingDoctrOutput ? nominalSelectedWidth : 0.0)
        + (missingPeroOutput ? nominalSelectedWidth : 0.0) + std::max(0, count - 1);
  const qreal unsavedWidth = m_unsavedSettings ? std::min<qreal>(14.0, displayRect.height() * 0.18) + 1.0 : 0.0;
  const qreal availableWidth = std::max<qreal>(0.0, displayRect.width() - 4.0 - unsavedWidth);
  const qreal scale = nominalTotal > 0.0 ? std::min<qreal>(1.0, availableWidth / nominalTotal) : 1.0;
  const qreal height = nominalHeight * scale;
  const qreal selectedHeight = nominalSelectedHeight * scale;
  const qreal width = nominalWidth * scale;
  const qreal selectedWidth = nominalSelectedWidth * scale;
  const qreal gap = scale;
  const qreal totalWidth = nominalTotal * scale;
  qreal left = displayRect.right() - totalWidth - 2.0;
  const qreal top = displayRect.top() + 2.0;
  const qreal comparisonTop = top + selectedHeight + gap;
  painter.save();
  painter.setWorldTransform(QTransform());
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);
  QFont font = painter.font();
  font.setBold(true);
  font.setPixelSize(std::max(1, std::min(qRound(height), std::max(7, qRound(height * 0.68)))));
  painter.setFont(font);
  const auto drawBadge
      = [&](const QColor& color, const QString& text, const bool check = false, const bool selected = false) {
          const qreal badgeHeight = selected ? selectedHeight : height;
          const qreal badgeW = selected ? selectedWidth : width;
          const QRectF badge(left, top, badgeW, badgeHeight);
          painter.setPen(selected ? QPen(Qt::white, 1.5) : QPen(Qt::NoPen));
          painter.setBrush(color);
          painter.drawRoundedRect(badge, 2.0, 2.0);
          if (check) {
            QPen pen(Qt::white, std::max<qreal>(1.2, badgeHeight * 0.1), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            painter.setPen(pen);
            painter.drawLine(QPointF(badge.left() + badgeW * 0.25, badge.top() + badgeHeight * 0.52),
                             QPointF(badge.left() + badgeW * 0.43, badge.top() + badgeHeight * 0.7));
            painter.drawLine(QPointF(badge.left() + badgeW * 0.43, badge.top() + badgeHeight * 0.7),
                             QPointF(badge.left() + badgeW * 0.76, badge.top() + badgeHeight * 0.32));
          } else {
            painter.setPen(Qt::white);
            painter.drawText(badge, Qt::AlignCenter, text);
          }
          left += badgeW + gap;
        };
  if (m_status.tesseract) {
    drawBadge(QColor(0x15, 0x65, 0xc0), QStringLiteral("T"), false, m_status.tesseractSelectedForOutput);
  } else if (missingTesseractOutput) {
    drawBadge(QColor(0x75, 0x75, 0x75), QStringLiteral("T"), false, true);
  }
  if (m_status.doctr) {
    drawBadge(QColor(0x6a, 0x1b, 0x9a), QStringLiteral("D"), false, m_status.doctrSelectedForOutput);
  } else if (missingDoctrOutput) {
    drawBadge(QColor(0x75, 0x75, 0x75), QStringLiteral("D"), false, true);
  }
  if (m_status.pero) {
    drawBadge(QColor(0x00, 0x79, 0x78), QStringLiteral("P"), false, m_status.peroSelectedForOutput);
  } else if (missingPeroOutput) {
    drawBadge(QColor(0x75, 0x75, 0x75), QStringLiteral("P"), false, true);
  }
  if (m_status.chandra) {
    drawBadge(QColor(0xb4, 0x53, 0x09), QStringLiteral("C"));
  }
  if (m_status.otherOcr) {
    drawBadge(QColor(0x54, 0x6e, 0x7a), QStringLiteral("?"));
  }
  if (m_status.confirmed) {
    drawBadge(QColor(0x2e, 0x7d, 0x32), QString(), true);
  }
  const qreal comparisonHeight = height * 2.0;
  if (showComparisonBadge && comparisonTop + comparisonHeight <= displayRect.bottom() - 1.0) {
    const qreal comparisonWidth = std::min<qreal>(40.0, height * 2.8);
    const QRectF badge(displayRect.right() - comparisonWidth - 2.0, comparisonTop, comparisonWidth, comparisonHeight);
    painter.setPen(Qt::NoPen);
    painter.setBrush(m_status.ocrComparisonNeeded ? QColor(0x45, 0x5a, 0xa6) : QColor(0xff, 0x8f, 0x00));
    painter.drawRoundedRect(badge, 2.0, 2.0);
    const QPen documentPen(Qt::white, std::max<qreal>(1.5, comparisonHeight * 0.08), Qt::SolidLine, Qt::SquareCap,
                           Qt::MiterJoin);
    painter.setPen(documentPen);
    painter.setBrush(Qt::NoBrush);
    const QRectF backPage(badge.left() + comparisonWidth * 0.17, badge.top() + comparisonHeight * 0.2,
                          comparisonWidth * 0.43, comparisonHeight * 0.62);
    const QRectF frontPage(badge.left() + comparisonWidth * 0.38, badge.top() + comparisonHeight * 0.16,
                           comparisonWidth * 0.43, comparisonHeight * 0.62);
    painter.drawRect(backPage);
    painter.drawRect(frontPage);
    for (const qreal line : {0.4, 0.51, 0.62}) {
      painter.drawLine(QPointF(frontPage.left() + frontPage.width() * 0.2, badge.top() + comparisonHeight * line),
                       QPointF(frontPage.right() - frontPage.width() * 0.2, badge.top() + comparisonHeight * line));
    }
  }
  painter.restore();
}

void ThumbnailBase::setThumbnailStatus(const ThumbnailStatus status) {
  if (m_status.tesseract == status.tesseract && m_status.doctr == status.doctr && m_status.pero == status.pero
      && m_status.chandra == status.chandra && m_status.otherOcr == status.otherOcr
      && m_status.confirmed == status.confirmed
      && m_status.tesseractSelectedForOutput == status.tesseractSelectedForOutput
      && m_status.doctrSelectedForOutput == status.doctrSelectedForOutput
      && m_status.peroSelectedForOutput == status.peroSelectedForOutput
      && m_status.ocrComparisonNeeded == status.ocrComparisonNeeded
      && m_status.pendingOcrDifferences == status.pendingOcrDifferences) {
    return;
  }
  m_status = status;
  QStringList labels;
  if (status.tesseract) {
    labels.append(status.tesseractSelectedForOutput
                      ? QCoreApplication::translate("ThumbnailBase", "Tesseract OCR (selected for output)")
                      : QCoreApplication::translate("ThumbnailBase", "Tesseract OCR"));
  } else if (status.tesseractSelectedForOutput) {
    labels.append(QCoreApplication::translate("ThumbnailBase", "Tesseract selected for output (no saved result)"));
  }
  if (status.doctr) {
    labels.append(status.doctrSelectedForOutput
                      ? QCoreApplication::translate("ThumbnailBase", "docTR OCR (selected for output)")
                      : QCoreApplication::translate("ThumbnailBase", "docTR OCR"));
  } else if (status.doctrSelectedForOutput) {
    labels.append(QCoreApplication::translate("ThumbnailBase", "docTR selected for output (no saved result)"));
  }
  if (status.pero) {
    labels.append(status.peroSelectedForOutput
                      ? QCoreApplication::translate("ThumbnailBase", "PERO OCR (selected for output)")
                      : QCoreApplication::translate("ThumbnailBase", "PERO OCR"));
  } else if (status.peroSelectedForOutput) {
    labels.append(QCoreApplication::translate("ThumbnailBase", "PERO selected for output (no saved result)"));
  }
  if (status.chandra) {
    labels.append(QCoreApplication::translate("ThumbnailBase", "Chandra OCR"));
  }
  if (status.otherOcr) {
    labels.append(QCoreApplication::translate("ThumbnailBase", "OCR engine not identified"));
  }
  if (status.confirmed) {
    labels.append(QCoreApplication::translate("ThumbnailBase", "Page confirmed"));
  }
  if (status.ocrComparisonNeeded) {
    labels.append(QCoreApplication::translate("ThumbnailBase", "OCR comparison needed"));
  } else if (status.pendingOcrDifferences > 0) {
    labels.append(QCoreApplication::translate("ThumbnailBase", "%n OCR difference(s) awaiting review", nullptr,
                                              status.pendingOcrDifferences));
  } else if (status.pendingOcrDifferences == 0) {
    labels.append(QCoreApplication::translate("ThumbnailBase", "OCR comparison complete"));
  }
  setToolTip(labels.join(QLatin1Char('\n')));
  update();
}

void ThumbnailBase::setUnsavedSettings(const bool unsaved) {
  if (m_unsavedSettings != unsaved) {
    m_unsavedSettings = unsaved;
    update();
  }
}

void ThumbnailBase::paintUnsavedSettings(QPainter& painter, const QRectF& displayRect) const {
  if (!m_unsavedSettings || displayRect.width() < 12.0 || displayRect.height() < 12.0) {
    return;
  }

  const qreal size = std::min<qreal>(14.0, displayRect.height() * 0.18);
  const QRectF badge(displayRect.left() + 2.0, displayRect.top() + 2.0, size, size);
  painter.save();
  painter.setWorldTransform(QTransform());
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(QColor(0x6d, 0x4c, 0x00), 1.0));
  painter.setBrush(QColor(0xff, 0xc1, 0x07));
  painter.drawEllipse(badge);
  QFont font = painter.font();
  font.setBold(true);
  font.setPixelSize(std::max(7, qRound(size * 0.9)));
  painter.setFont(font);
  painter.setPen(QColor(0x3e, 0x2d, 0x00));
  painter.drawText(badge, Qt::AlignCenter, QStringLiteral("*"));
  painter.restore();
}

void ThumbnailBase::paintCaption(QPainter& painter, const QTransform& thumbToDisplay) const {
  if (m_caption.isEmpty()) {
    return;
  }

  const QRectF captionRect(
      thumbToDisplay.map(QRectF(0.0, 0.0, m_boundingRect.width(), m_captionHeight)).boundingRect());
  painter.save();
  painter.setWorldTransform(QTransform());
  painter.fillRect(captionRect, QColor(0x20, 0x20, 0x20, 210));
  painter.setPen(Qt::white);
  QFont font = painter.font();
  font.setBold(true);
  font.setPixelSize(std::max(1, qRound(captionRect.height() * 0.72)));
  painter.setFont(font);
  painter.drawText(captionRect, Qt::AlignCenter, m_caption);
  painter.restore();
}

void ThumbnailBase::paintDeviant(QPainter& painter) {
  if (!ApplicationSettings::getInstance().isHighlightDeviationEnabled()) {
    return;
  }

  const qreal size = std::min(boundingRect().width(), boundingRect().height()) * 0.42;
  QRectF marker(0.0, 0.0, size, size);
  marker.moveCenter(boundingRect().center());

  QPainterPath warning;
  warning.moveTo(marker.center().x(), marker.top());
  warning.lineTo(marker.right(), marker.bottom());
  warning.lineTo(marker.left(), marker.bottom());
  warning.closeSubpath();

  painter.save();
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(QColor(0x6d, 0x4c, 0x00), 2.0));
  painter.setBrush(QColor(0xff, 0xc1, 0x07, 0xf2));
  painter.drawPath(warning);
  painter.setPen(QPen(QColor(0x3e, 0x2d, 0x00), 2.0));
  const qreal stemTop = marker.top() + size * 0.34;
  painter.drawLine(QPointF(marker.center().x(), stemTop), QPointF(marker.center().x(), marker.top() + size * 0.64));
  painter.setBrush(QColor(0x3e, 0x2d, 0x00));
  painter.drawEllipse(QPointF(marker.center().x(), marker.top() + size * 0.78), size * 0.035, size * 0.035);
  painter.restore();
}

void ThumbnailBase::setImageXform(const ImageTransformation& imageXform) {
  m_imageXform = imageXform;
  const QSizeF unscaledSize(m_displayArea.size().expandedTo(QSizeF(1, 1)));
  QSizeF scaledSize(unscaledSize);
  const QSizeF imageMaxSize(m_maxSize.width(), std::max(1.0, m_maxSize.height() - m_captionHeight));
  scaledSize.scale(imageMaxSize, Qt::KeepAspectRatio);

  m_boundingRect = QRectF(QPointF(0.0, 0.0), QSizeF(scaledSize.width(), scaledSize.height() + m_captionHeight));

  const double xPostScale = scaledSize.width() / unscaledSize.width();
  const double yPostScale = scaledSize.height() / unscaledSize.height();
  m_postScaleXform.reset();
  m_postScaleXform.scale(xPostScale, yPostScale);
  m_postScaleXform.translate(0.0, m_captionHeight / yPostScale);
}

void ThumbnailBase::handleLoadResult(const ThumbnailLoadResult& result) {
  m_completionHandler.reset();

  if (result.status() != ThumbnailLoadResult::LOAD_FAILED) {
    // Note that we don't store result.pixmap() in
    // this object, because we may have already went
    // out of view, so we may never receive a paint event.
    update();
  }
}
