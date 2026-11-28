// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QRectF>

#include <vector>

#include "DragHandler.h"
#include "ImageTransformation.h"
#include "ImageViewBase.h"
#include "ZoomHandler.h"

namespace page_number {
class OptionsWidget;

class ImageView : public ImageViewBase, private InteractionHandler {
  Q_OBJECT

 public:
  ImageView(const QImage& image,
            const QImage& downscaledImage,
            const ImageTransformation& xform,
            const QRectF& resultBounds,
            const OptionsWidget& optionsWidget);

 public slots:
  void regionsChanged();

 private:
  void onPaint(QPainter& painter, const InteractionState& interaction) override;

  const OptionsWidget& m_optionsWidget;
  QRectF m_virtualImageRect;
  std::vector<QRectF> m_regions;
  QRectF m_resultBounds;
  DragHandler m_dragHandler;
  ZoomHandler m_zoomHandler;
};

}  // namespace page_number
