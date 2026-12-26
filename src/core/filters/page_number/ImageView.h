// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QRectF>
#include <QSize>
#include <QString>

#include "DragHandler.h"
#include "ImageTransformation.h"
#include "ImageViewBase.h"
#include "ZoomHandler.h"

class QContextMenuEvent;

namespace page_number {
class OptionsWidget;

class ImageView : public ImageViewBase, private InteractionHandler {
  Q_OBJECT

 public:
  ImageView(const QImage& image,
            const QImage& downscaledImage,
            const ImageTransformation& xform,
            const QRectF& resultBounds,
            OptionsWidget& optionsWidget,
            const QString& resultNumber = QString(),
            bool resultNumberManuallySet = false);

 public slots:
  void regionsChanged();
  void setResult(const QRectF& bounds, const QString& number, bool manuallySet);

 private:
  enum RegionEdge { LEFT = 1, RIGHT = 2, TOP = 4, BOTTOM = 8 };

  void onPaint(QPainter& painter, const InteractionState& interaction) override;
  void contextMenuEvent(QContextMenuEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  QPointF normalizedViewPoint(const QPointF& widgetPoint) const;
  QRectF regionInVirtualCoordinates() const;
  void updateDraggedRegion(const QPointF& widgetPoint);

  OptionsWidget& m_optionsWidget;
  QRectF m_virtualImageRect;
  QRectF m_region;
  QRectF m_resultBounds;
  QString m_resultNumber;
  bool m_resultNumberManuallySet;
  DragHandler m_dragHandler;
  ZoomHandler m_zoomHandler;
  QPointF m_dragStartPoint;
  QRectF m_dragStartRegion;
  int m_dragEdges = 0;
  bool m_regionDragging = false;
};

}  // namespace page_number
