// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <CylindricalSurfaceDewarper.h>
#include <DistortionModel.h>

#include <QByteArray>
#include <QImage>
#include <QPolygonF>

#include <functional>

#include "ImageTransformation.h"

class TaskStatus;
class SerializableSpline;

namespace dewarp {
class PageWarp {
 public:
  using PointMap = std::function<QPointF(const QPointF&)>;

  PageWarp(const ImageTransformation& input,
           const QPolygonF& sourceContent,
           const dewarping::DistortionModel& model,
           double depth);

  const ImageTransformation& xform() const { return m_xform; }
  const QPolygonF& content() const { return m_content; }
  const QByteArray& key() const { return m_key; }

  QPointF toPage(const QPointF& source) const;
  QPointF toSource(const QPointF& page) const;
  QImage render(const QImage& image, const QSize& size, const TaskStatus* status = nullptr) const;

  static QPolygonF mapOutline(const QPolygonF& polygon, const PointMap& map);
  static SerializableSpline mapZone(const SerializableSpline& spline, const PointMap& map);
  static QByteArray geometryKey(const ImageTransformation& xform, const QPolygonF& sourceContent);

 private:
  dewarping::CylindricalSurfaceDewarper m_dewarper;
  ImageTransformation m_xform;
  QPolygonF m_sourceCrop;
  QSizeF m_sourceSize;
  QRectF m_domain;
  QPolygonF m_content;
  QByteArray m_key;
};

dewarping::DistortionModel detect(const QImage& gray,
                                  const ImageTransformation& input,
                                  const QPolygonF& sourceContent,
                                  double depth,
                                  const TaskStatus& status);
}  // namespace dewarp
