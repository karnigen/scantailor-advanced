// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "PageWarp.h"

#include <BackgroundColorCalculator.h>
#include <DistortionModelBuilder.h>
#include <GrayImage.h>
#include <RasterDewarper.h>
#include <TaskStatus.h>
#include <TextLineTracer.h>
#include <Transform.h>

#include <QColorSpace>
#include <QCryptographicHash>
#include <QDataStream>
#include <QIODevice>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "Dpm.h"
#include "SerializableSpline.h"

namespace dewarp {
namespace {
bool finite(const QPointF& point) {
  return std::isfinite(point.x()) && std::isfinite(point.y());
}

double distanceFromSegment(const QPointF& point, const QPointF& a, const QPointF& b) {
  const QPointF ab = b - a;
  const double lengthSquared = QPointF::dotProduct(ab, ab);
  const double t = lengthSquared > 0.0 ? std::clamp(QPointF::dotProduct(point - a, ab) / lengthSquared, 0.0, 1.0) : 0.0;
  return QLineF(point, a + ab * t).length();
}

QByteArray digest(const QByteArray& bytes) {
  return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}

bool validCurve(const dewarping::Curve& curve) {
  const auto& points = curve.polyline();
  return points.size() >= 2 && std::all_of(points.begin(), points.end(), finite);
}

dewarping::CylindricalSurfaceDewarper makeDewarper(const dewarping::DistortionModel& model, double depth) {
  if (!validCurve(model.topCurve()) || !validCurve(model.bottomCurve()) || !model.isValid() || !std::isfinite(depth)
      || depth < 1.0 || depth > 3.0) {
    throw std::invalid_argument("Invalid dewarp curves or depth.");
  }
  return {model.topCurve().polyline(), model.bottomCurve().polyline(), depth};
}

QPolygonF sampledBounds(const QPolygonF& poly, const PageWarp::PointMap& map) {
  QPolygonF samples;
  for (qsizetype i = 0; i < poly.size(); ++i) {
    const QLineF edge(poly[i], poly[(i + 1) % poly.size()]);
    for (int step = 0; step < 128; ++step) {
      const QPointF pt = map(edge.pointAt(step / 128.0));
      if (!finite(pt)) {
        throw std::invalid_argument("Dewarp mapping is not finite.");
      }
      samples << pt;
    }
  }
  return samples;
}

void appendEdge(QPolygonF& out,
                const PageWarp::PointMap& map,
                const QPointF& a,
                const QPointF& b,
                const QPointF& mappedA,
                const QPointF& mappedB,
                int remaining) {
  const QPointF mid = (a + b) * 0.5;
  const QPointF mappedMid = map(mid);
  if (!finite(mappedMid) || !finite(mappedA) || !finite(mappedB)) {
    throw std::invalid_argument("A zone extends outside the valid dewarp mapping.");
  }
  if (remaining > 0
      && (distanceFromSegment(mappedMid, mappedA, mappedB) > 0.35
          || distanceFromSegment(map((a + mid) * 0.5), mappedA, mappedB) > 0.35
          || distanceFromSegment(map((b + mid) * 0.5), mappedA, mappedB) > 0.35)) {
    appendEdge(out, map, a, mid, mappedA, mappedMid, remaining - 1);
    appendEdge(out, map, mid, b, mappedMid, mappedB, remaining - 1);
  } else {
    out << mappedB;
  }
}

QTransform pageScale(const ImageTransformation& input, int resolution) {
  const Dpi dpi = input.origDpi();
  const Dpi preScaled = input.preScaledDpi();
  if (dpi.isNull() || preScaled.isNull() || resolution <= 0) {
    throw std::invalid_argument("Dewarp requires a valid scan resolution.");
  }
  return QTransform::fromScale(double(resolution) / preScaled.horizontal(), double(resolution) / preScaled.vertical());
}
}  // namespace

PageWarp::PageWarp(const ImageTransformation& input,
                   const QPolygonF& sourceContent,
                   const dewarping::DistortionModel& model,
                   double depth)
    : m_dewarper(makeDewarper(model, depth)),
      m_xform(input),
      m_sourceCrop(input.transformBack().map(input.resultingPreCropArea())),
      m_sourceSize(input.origRect().size()) {
  const int resolution = std::max(input.origDpi().horizontal(), input.origDpi().vertical());
  const QTransform scale = pageScale(input, resolution);
  const QTransform toNative = input.transform() * scale;
  const QRect frame = scale.mapRect(input.resultingRect()).toAlignedRect();
  const QRectF targetContent = toNative.map(sourceContent).boundingRect().translated(-frame.topLeft());
  if (frame.isEmpty() || targetContent.isEmpty() || m_sourceCrop.isEmpty() || m_sourceSize.isEmpty()) {
    throw std::invalid_argument("Dewarp requires a non-empty page and content area.");
  }
  const auto& top = model.topCurve().polyline();
  const auto& bottom = model.bottomCurve().polyline();
  const QPointF topLeft = toNative.map(top.front());
  const QPointF topRight = toNative.map(top.back());
  const QPointF bottomLeft = toNative.map(bottom.front());
  const QPointF bottomRight = toNative.map(bottom.back());
  if (topLeft.x() >= topRight.x() || bottomLeft.x() >= bottomRight.x() || topLeft.y() >= bottomLeft.y()
      || topRight.y() >= bottomRight.y()) {
    throw std::invalid_argument("Dewarp guides do not match the page orientation.");
  }

  // Fit the uncurled content into the layout's existing content box, without moving the margins.
  const QRectF normalizedContent = sampledBounds(sourceContent, [this](const QPointF& pt) {
                                     return m_dewarper.mapToDewarpedSpace(pt);
                                   }).boundingRect();
  if (normalizedContent.isEmpty()) {
    throw std::invalid_argument("Dewarp collapsed the selected content.");
  }
  const double sx = targetContent.width() / normalizedContent.width();
  const double sy = targetContent.height() / normalizedContent.height();
  m_domain
      = QRectF(targetContent.x() - normalizedContent.x() * sx, targetContent.y() - normalizedContent.y() * sy, sx, sy);
  m_content = QPolygonF(targetContent);
  m_xform = ImageTransformation(QRectF(QPointF(), frame.size()), Dpi(resolution, resolution));

  // Reject folded or singular surfaces, including extrapolation into the page margins.
  const QRectF page = m_xform.resultingRect();
  const double step = 0.25;
  for (int j = 0; j <= 16; ++j) {
    for (int i = 0; i <= 128; ++i) {
      const QPointF pt(page.width() * i / 128.0, page.height() * j / 16.0);
      const QPointF back = toSource(pt);
      const QPointF dx = toSource(pt + QPointF(step, 0)) - back;
      const QPointF dy = toSource(pt + QPointF(0, step)) - back;
      const double jacobian = dx.x() * dy.y() - dx.y() * dy.x();
      const QPointF roundTrip = toPage(back);
      if (!finite(back) || !finite(roundTrip) || !std::isfinite(jacobian) || jacobian < 0.00001 || jacobian > 100.0
          || QLineF(pt, roundTrip).length() > 0.25) {
        throw std::invalid_argument("Dewarp surface folds or is unstable inside the page.");
      }
    }
  }
  QByteArray bytes;
  QDataStream stream(&bytes, QIODevice::WriteOnly);
  stream.setVersion(QDataStream::Qt_6_0);
  stream << geometryKey(input, sourceContent) << depth;
  for (const dewarping::Curve* curve : {&model.topCurve(), &model.bottomCurve()}) {
    stream << quint64(curve->polyline().size());
    for (const QPointF& pt : curve->polyline()) {
      // The project's curve format stores single-precision coordinates.
      stream << QPointF(static_cast<float>(pt.x()), static_cast<float>(pt.y()));
    }
  }
  m_key = digest(bytes);
}

QByteArray PageWarp::geometryKey(const ImageTransformation& xform, const QPolygonF& sourceContent) {
  QByteArray bytes;
  QDataStream stream(&bytes, QIODevice::WriteOnly);
  stream.setVersion(QDataStream::Qt_6_0);
  stream << QByteArrayLiteral("page-dewarp-1") << xform.transform() << xform.origRect() << xform.resultingPreCropArea()
         << xform.resultingRect() << sourceContent << xform.origDpi().horizontal() << xform.origDpi().vertical();
  return digest(bytes);
}

QPointF PageWarp::toPage(const QPointF& source) const {
  const QPointF normalized = m_dewarper.mapToDewarpedSpace(source);
  return m_domain.topLeft() + QPointF(normalized.x() * m_domain.width(), normalized.y() * m_domain.height());
}

QPointF PageWarp::toSource(const QPointF& page) const {
  const QPointF delta = page - m_domain.topLeft();
  return m_dewarper.mapToWarpedSpace(QPointF(delta.x() / m_domain.width(), delta.y() / m_domain.height()));
}

QImage PageWarp::render(const QImage& image, const QSize& size, const TaskStatus* status) const {
  if (image.isNull() || size.isEmpty()) {
    throw std::invalid_argument("Cannot render an empty dewarp image.");
  }
  const QTransform toImage
      = QTransform::fromScale(image.width() / m_sourceSize.width(), image.height() / m_sourceSize.height());
  const QPolygonF crop = toImage.map(m_sourceCrop).intersected(QRectF(image.rect()));
  QImage source = image;
  const QImage opaque
      = image.format() == QImage::Format_RGB32 || (image.format() == QImage::Format_Indexed8 && image.isGrayscale())
            ? image
            : image.convertToFormat(QImage::Format_RGB32);
  if (opaque.isNull()) {
    throw std::bad_alloc();
  }
  const QColor background = imageproc::BackgroundColorCalculator::calcDominantBackgroundColor(opaque, crop);
  if (crop.boundingRect() != QRectF(image.rect()) || !crop.containsPoint(QPointF(0.5, 0.5), Qt::OddEvenFill)
      || !crop.containsPoint(QPointF(image.width() - 0.5, 0.5), Qt::OddEvenFill)
      || !crop.containsPoint(QPointF(0.5, image.height() - 0.5), Qt::OddEvenFill)
      || !crop.containsPoint(QPointF(image.width() - 0.5, image.height() - 0.5), Qt::OddEvenFill)) {
    source = QImage(image.size(), QImage::Format_RGB32);
    if (source.isNull()) {
      throw std::bad_alloc();
    }
    source.fill(background);
    QPainter painter(&source);
    QPainterPath clip;
    clip.addPolygon(crop);
    painter.setClipPath(clip);
    painter.drawImage(0, 0, image);
  }
  const QSizeF fullSize = m_xform.resultingRect().size();
  const QRectF domain
      = QTransform::fromScale(size.width() / fullSize.width(), size.height() / fullSize.height()).mapRect(m_domain);
  QImage rendered = dewarping::RasterDewarper::dewarp(source, size, m_dewarper, domain, background, status, toImage);
  rendered.setDotsPerMeterX(Dpm(m_xform.origDpi()).horizontal());
  rendered.setDotsPerMeterY(Dpm(m_xform.origDpi()).vertical());
  rendered.setColorSpace(image.colorSpace());
  return rendered;
}

QPolygonF PageWarp::mapOutline(const QPolygonF& polygon, const PointMap& map) {
  if (polygon.isEmpty()) {
    return {};
  }
  QPolygonF mapped;
  mapped << map(polygon.front());
  for (qsizetype i = 0; i < polygon.size(); ++i) {
    const QPointF b = polygon[(i + 1) % polygon.size()];
    appendEdge(mapped, map, polygon[i], b, mapped.back(), map(b), 10);
  }
  mapped.pop_back();
  return mapped;
}

SerializableSpline PageWarp::mapZone(const SerializableSpline& spline, const PointMap& map) {
  QPolygonF poly = mapOutline(spline.toPolygon(), map);
  std::reverse(poly.begin(), poly.end());
  return SerializableSpline(poly);
}

dewarping::DistortionModel detect(const QImage& gray,
                                  const ImageTransformation& input,
                                  const QPolygonF& sourceContent,
                                  double depth,
                                  const TaskStatus& status) {
  status.throwIfCancelled();
  const int dpi = std::min(200, std::min(input.origDpi().horizontal(), input.origDpi().vertical()));
  if (dpi <= 0) {
    return {};
  }
  const QTransform scale = pageScale(input, dpi);
  const QTransform toAnalysis = input.transform() * scale;
  const QPolygonF analysisCrop = scale.map(input.resultingPreCropArea());
  const QRect crop = analysisCrop.boundingRect().toAlignedRect();
  const QRect content = toAnalysis.map(sourceContent).boundingRect().toAlignedRect().intersected(crop);
  if (content.width() < 32 || content.height() < 32) {
    return {};
  }
  const QImage working
      = imageproc::transformToGray(gray, toAnalysis, crop, imageproc::OutsidePixels::assumeColor(Qt::white));
  status.throwIfCancelled();
  dewarping::DistortionModelBuilder builder(Vec2d(0, 1));
  dewarping::TextLineTracer::trace(imageproc::GrayImage(working), Dpi(dpi, dpi), content.translated(-crop.topLeft()),
                                   builder, status);
  status.throwIfCancelled();
  builder.transform(QTransform::fromTranslate(crop.x(), crop.y()) * toAnalysis.inverted());
  return builder.tryBuildModel(nullptr, nullptr, [&](const dewarping::DistortionModel& candidate) {
    status.throwIfCancelled();
    try {
      const PageWarp validated(input, sourceContent, candidate, depth);
      return true;
    } catch (const std::invalid_argument&) {
      return false;
    } catch (const std::runtime_error&) {
      return false;
    }
  });
}
}  // namespace dewarp
