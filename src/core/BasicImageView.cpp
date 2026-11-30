// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "BasicImageView.h"

#include "Dpm.h"
#include "ImagePresentation.h"
#include "ImageTransformation.h"

BasicImageView::BasicImageView(const QImage& image, const ImagePixmapUnion& downscaledImage, const Margins& margins)
    : BasicImageView(image, downscaledImage, ImagePresentation(QTransform(), QRectF(image.rect())), margins) {}

BasicImageView::~BasicImageView() = default;

BasicImageView::BasicImageView(const QImage& image,
                               const ImagePixmapUnion& downscaledImage,
                               const ImagePresentation& presentation,
                               const Margins& margins)
    : ImageViewBase(image, downscaledImage, presentation, margins), m_dragHandler(*this), m_zoomHandler(*this) {
  rootInteractionHandler().makeLastFollower(m_dragHandler);
  rootInteractionHandler().makeLastFollower(m_zoomHandler);
}
