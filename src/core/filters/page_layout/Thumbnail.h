// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QCoreApplication>
#include <QRectF>
#include <QString>
#include <QTransform>
#include <memory>

#include "ImageTransformation.h"
#include "Params.h"
#include "ThumbnailBase.h"
#include "filters/page_number/Settings.h"

class ThumbnailPixmapCache;
class ImageId;

namespace page_layout {
class Thumbnail : public ThumbnailBase {
  Q_DECLARE_TR_FUNCTIONS(page_layout::Thumbnail)

 public:
  Thumbnail(std::shared_ptr<ThumbnailPixmapCache> thumbnailCache,
            const QSizeF& maxSize,
            const ImageId& imageId,
            const Params& params,
            const ImageTransformation& xform,
            const QPolygonF& physContentRect,
            bool deviant,
            const page_number::ThumbnailNumber& pageNumber = {});

  void paintOverImage(QPainter& painter, const QTransform& imageToDisplay, const QTransform& thumbToDisplay) override;

 private:
  Params m_params;
  QRectF m_virtContentRect;
  QRectF m_virtOuterRect;
  bool m_deviant;
  page_number::ThumbnailNumber m_pageNumber;
};
}  // namespace page_layout
