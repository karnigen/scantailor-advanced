// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "ImageView.h"

#include <QColor>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>

#include <algorithm>

#include "ImagePresentation.h"
#include "OptionsWidget.h"

namespace page_number {

ImageView::ImageView(const QImage& image,
                     const QImage& downscaledImage,
                     const ImageTransformation& xform,
                     const QRectF& resultBounds,
                     OptionsWidget& optionsWidget,
                     const QString& resultNumber,
                     const bool resultNumberManuallySet)
    : ImageViewBase(image,
                    downscaledImage,
                    ImagePresentation(xform.transform(), xform.resultingPreCropArea(), xform.resultingRect())),
      m_optionsWidget(optionsWidget),
      m_virtualImageRect(xform.resultingRect()),
      m_region(optionsWidget.region()),
      m_resultBounds(resultBounds),
      m_resultNumber(resultNumber),
      m_resultNumberManuallySet(resultNumberManuallySet),
      m_dragHandler(*this),
      m_zoomHandler(*this) {
  setFocusPolicy(Qt::StrongFocus);
  setContextMenuPolicy(Qt::DefaultContextMenu);
  rootInteractionHandler().makeLastFollower(*this);
  rootInteractionHandler().makeLastFollower(m_dragHandler);
  rootInteractionHandler().makeLastFollower(m_zoomHandler);
}

void ImageView::regionsChanged() {
  m_region = m_optionsWidget.region();
  update();
}

void ImageView::setResult(const QRectF& bounds, const QString& number, const bool manuallySet) {
  m_resultBounds = bounds;
  m_resultNumber = number;
  m_resultNumberManuallySet = manuallySet;
  update();
}

void ImageView::onPaint(QPainter& painter, const InteractionState&) {
  painter.save();
  QRectF widgetResultRect;
  const QRectF virtualRegion = regionInVirtualCoordinates();
  QPen regionPen(QColor(0x00, 0x9d, 0x9f), 2.0);
  regionPen.setCosmetic(true);
  painter.setPen(regionPen);
  painter.setBrush(Qt::NoBrush);
  painter.drawRect(virtualRegion);

  if (!m_resultBounds.isNull()) {
    QPen resultPen(QColor(0xd0, 0x32, 0x32), 2.0);
    resultPen.setCosmetic(true);
    painter.setPen(resultPen);
    painter.setBrush(QColor(0xd0, 0x32, 0x32, 35));
    const QRectF virtualRect(m_virtualImageRect.x() + m_resultBounds.x() * m_virtualImageRect.width(),
                             m_virtualImageRect.y() + m_resultBounds.y() * m_virtualImageRect.height(),
                             m_resultBounds.width() * m_virtualImageRect.width(),
                             m_resultBounds.height() * m_virtualImageRect.height());
    widgetResultRect = virtualToWidget().mapRect(virtualRect);
    painter.drawRect(virtualRect);
  }

  painter.resetTransform();
  painter.setPen(regionPen);
  painter.setBrush(QColor(0x00, 0x9d, 0x9f));
  const QRectF widgetRegion = virtualToWidget().mapRect(virtualRegion);
  constexpr double handleRadius = 4.0;
  const QPointF corners[]
      = {widgetRegion.topLeft(), widgetRegion.topRight(), widgetRegion.bottomLeft(), widgetRegion.bottomRight()};
  for (const QPointF& corner : corners) {
    painter.drawRect(
        QRectF(corner.x() - handleRadius, corner.y() - handleRadius, handleRadius * 2.0, handleRadius * 2.0));
  }

  if (!m_resultNumber.isEmpty() && !widgetResultRect.isEmpty()) {
    const QString displayNumber = m_resultNumberManuallySet ? m_resultNumber + QLatin1Char('*') : m_resultNumber;
    QFont font = painter.font();
    font.setBold(true);
    font.setPixelSize(15);
    painter.setFont(font);
    const QFontMetricsF metrics(font);
    constexpr double horizontalPadding = 6.0;
    constexpr double verticalPadding = 4.0;
    const double badgeWidth = metrics.horizontalAdvance(displayNumber) + horizontalPadding * 2.0;
    const double badgeHeight = metrics.height() + verticalPadding * 2.0;
    double badgeX = widgetResultRect.right() + 4.0;
    double badgeY = widgetResultRect.top() - badgeHeight - 4.0;
    if (badgeX + badgeWidth > width() - 2.0) {
      badgeX = widgetResultRect.left() - badgeWidth - 4.0;
    }
    if (badgeY < 2.0) {
      badgeY = widgetResultRect.bottom() + 4.0;
    }
    badgeX = std::clamp(badgeX, 2.0, std::max(2.0, width() - badgeWidth - 2.0));
    badgeY = std::clamp(badgeY, 2.0, std::max(2.0, height() - badgeHeight - 2.0));
    const QRectF badgeRect(badgeX, badgeY, badgeWidth, badgeHeight);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0xd0, 0x32, 0x32, 230));
    painter.drawRoundedRect(badgeRect, 3.0, 3.0);
    painter.setPen(Qt::white);
    painter.drawText(badgeRect, Qt::AlignCenter, displayNumber);
  }
  painter.restore();
}

void ImageView::contextMenuEvent(QContextMenuEvent* event) {
  const QPoint globalPosition = event->globalPos();
  event->accept();

  auto* const menu = new QMenu(window());
  connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
  QAction* const recognizeAction = menu->addAction(tr("Recognize this page"));
  recognizeAction->setShortcut(QKeySequence(Qt::Key_Space));
  QAction* const saveAction = menu->addAction(tr("Save this page"));
  saveAction->setToolTip(tr("Save only this page's region."));
  connect(recognizeAction, &QAction::triggered, menu, &QMenu::close);
  connect(saveAction, &QAction::triggered, menu, &QMenu::close);
  connect(recognizeAction, &QAction::triggered, &m_optionsWidget, &OptionsWidget::recognizeCurrentPage,
          Qt::QueuedConnection);
  connect(saveAction, &QAction::triggered, &m_optionsWidget, &OptionsWidget::saveCurrentPageRegion,
          Qt::QueuedConnection);
  menu->popup(globalPosition);
}

QPointF ImageView::normalizedViewPoint(const QPointF& widgetPoint) const {
  const QPointF virtualPoint = widgetToVirtual().map(widgetPoint);
  return QPointF((virtualPoint.x() - m_virtualImageRect.x()) / m_virtualImageRect.width(),
                 (virtualPoint.y() - m_virtualImageRect.y()) / m_virtualImageRect.height());
}

QRectF ImageView::regionInVirtualCoordinates() const {
  return QRectF(m_virtualImageRect.x() + m_region.x() * m_virtualImageRect.width(),
                m_virtualImageRect.y() + m_region.y() * m_virtualImageRect.height(),
                m_region.width() * m_virtualImageRect.width(), m_region.height() * m_virtualImageRect.height());
}

void ImageView::updateDraggedRegion(const QPointF& widgetPoint) {
  const QPointF currentPoint = normalizedViewPoint(widgetPoint);
  const QPointF delta = currentPoint - m_dragStartPoint;
  QRectF region = m_dragStartRegion;
  constexpr double minimumExtent = 0.001;

  if (m_dragEdges == 0) {
    region.translate(delta);
    region.moveLeft(std::clamp(region.left(), 0.0, 1.0 - region.width()));
    region.moveTop(std::clamp(region.top(), 0.0, 1.0 - region.height()));
  } else {
    if (m_dragEdges & LEFT) {
      region.setLeft(std::clamp(m_dragStartRegion.left() + delta.x(), 0.0, m_dragStartRegion.right() - minimumExtent));
    } else if (m_dragEdges & RIGHT) {
      region.setRight(std::clamp(m_dragStartRegion.right() + delta.x(), m_dragStartRegion.left() + minimumExtent, 1.0));
    }
    if (m_dragEdges & TOP) {
      region.setTop(std::clamp(m_dragStartRegion.top() + delta.y(), 0.0, m_dragStartRegion.bottom() - minimumExtent));
    } else if (m_dragEdges & BOTTOM) {
      region.setBottom(
          std::clamp(m_dragStartRegion.bottom() + delta.y(), m_dragStartRegion.top() + minimumExtent, 1.0));
    }
  }

  m_region = region;
  update();
}

void ImageView::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Space && event->modifiers() == Qt::NoModifier) {
    if (!event->isAutoRepeat()) {
      m_optionsWidget.recognizeCurrentPage();
    }
    event->accept();
    return;
  }

  double step = event->modifiers().testFlag(Qt::ControlModifier) ? 0.001 : 0.005;
  QPointF delta;
  switch (event->key()) {
    case Qt::Key_Left:
      delta.setX(-step);
      break;
    case Qt::Key_Right:
      delta.setX(step);
      break;
    case Qt::Key_Up:
      delta.setY(-step);
      break;
    case Qt::Key_Down:
      delta.setY(step);
      break;
    default:
      ImageViewBase::keyPressEvent(event);
      return;
  }

  if (event->modifiers().testFlag(Qt::ShiftModifier)) {
    if (delta.x() < 0.0) {
      m_region.setWidth(std::max(0.001, m_region.width() + delta.x()));
    } else if (delta.x() > 0.0) {
      m_region.setWidth(std::min(1.0 - m_region.x(), m_region.width() + delta.x()));
    }
    if (delta.y() < 0.0) {
      m_region.setHeight(std::max(0.001, m_region.height() + delta.y()));
    } else if (delta.y() > 0.0) {
      m_region.setHeight(std::min(1.0 - m_region.y(), m_region.height() + delta.y()));
    }
  } else {
    m_region.translate(delta);
    m_region.moveLeft(std::clamp(m_region.left(), 0.0, 1.0 - m_region.width()));
    m_region.moveTop(std::clamp(m_region.top(), 0.0, 1.0 - m_region.height()));
  }

  m_optionsWidget.setRegionFromView(m_region);
  event->accept();
}

void ImageView::mousePressEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton) {
    const QPointF widgetPoint = event->position();
    const QRectF widgetRegion = virtualToWidget().mapRect(regionInVirtualCoordinates());
    constexpr double edgeHitRadius = 8.0;
    m_dragEdges = 0;
    if (widgetRegion.adjusted(-edgeHitRadius, -edgeHitRadius, edgeHitRadius, edgeHitRadius).contains(widgetPoint)) {
      if (std::abs(widgetPoint.x() - widgetRegion.left()) <= edgeHitRadius) {
        m_dragEdges |= LEFT;
      } else if (std::abs(widgetPoint.x() - widgetRegion.right()) <= edgeHitRadius) {
        m_dragEdges |= RIGHT;
      }
      if (std::abs(widgetPoint.y() - widgetRegion.top()) <= edgeHitRadius) {
        m_dragEdges |= TOP;
      } else if (std::abs(widgetPoint.y() - widgetRegion.bottom()) <= edgeHitRadius) {
        m_dragEdges |= BOTTOM;
      }
    }
    if (widgetRegion.contains(widgetPoint) || m_dragEdges != 0) {
      m_regionDragging = true;
      m_dragStartPoint = normalizedViewPoint(widgetPoint);
      m_dragStartRegion = m_region;
      setFocus(Qt::MouseFocusReason);
      event->accept();
      return;
    }
  }
  ImageViewBase::mousePressEvent(event);
}

void ImageView::mouseMoveEvent(QMouseEvent* event) {
  if (m_regionDragging) {
    updateDraggedRegion(event->position());
    event->accept();
    return;
  }
  ImageViewBase::mouseMoveEvent(event);
}

void ImageView::mouseReleaseEvent(QMouseEvent* event) {
  if (m_regionDragging && event->button() == Qt::LeftButton) {
    updateDraggedRegion(event->position());
    m_regionDragging = false;
    m_optionsWidget.setRegionFromView(m_region);
    event->accept();
    return;
  }
  ImageViewBase::mouseReleaseEvent(event);
}

}  // namespace page_number
