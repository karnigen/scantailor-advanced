// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QTransform>

class QImage;
class QSize;
class QRectF;
class QColor;
class TaskStatus;

namespace dewarping {
class CylindricalSurfaceDewarper;

class RasterDewarper {
 public:
  static QImage dewarp(const QImage& src,
                       const QSize& dstSize,
                       const CylindricalSurfaceDewarper& distortionModel,
                       const QRectF& modelDomain,
                       const QColor& backgroundColor,
                       const TaskStatus* status = nullptr,
                       const QTransform& sourceTransform = {});
};
}  // namespace dewarping
