// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "filters/dewarp/PageWarp.h"

#include <DistortionModelBuilder.h>
#include <QDomDocument>
#include <QPainter>

#include <algorithm>
#include <limits>
#include <stdexcept>

#include <catch2/catch_test_macros.hpp>

#include "NullTaskStatus.h"
#include "SerializableSpline.h"

namespace {
const QSize scanSize(720, 780);
const QRectF contentRect(30, 45, 660, 690);

dewarping::DistortionModel curledModel() {
  std::vector<QPointF> top;
  std::vector<QPointF> bottom;
  for (int x = 35; x <= 685; x += 5) {
    const double t = (685.0 - x) / 650;
    const double rise = 55.0 * t * t * t;
    top.emplace_back(x, 100 + rise);
    bottom.emplace_back(x, 650 + rise);
  }
  dewarping::DistortionModel model;
  model.setTopCurve(dewarping::Curve(top));
  model.setBottomCurve(dewarping::Curve(bottom));
  return model;
}

QImage curvedScan(const dewarping::DistortionModel& model, bool simulatedText = false) {
  const dewarping::CylindricalSurfaceDewarper geometry(model.topCurve().polyline(), model.bottomCurve().polyline(),
                                                       2.0);
  QImage image(scanSize, QImage::Format_RGB32);
  image.fill(Qt::white);
  QPainter painter(&image);
  if (simulatedText) {
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::black);
    for (int row = 0; row < 17; ++row) {
      for (int col = 0; col < 76; ++col) {
        if ((col + 2 * row) % 9 == 0) {
          continue;
        }
        const QPointF point = geometry.mapToWarpedSpace(QPointF(0.04 + col * 0.012, row / 16.0));
        const int height = 8 + (col * 5 + row * 3) % 7;
        painter.drawRect(QRectF(point.x(), point.y() - height, 3 + col % 3, height));
      }
    }
  } else {
    painter.setPen(QPen(Qt::black, 4));
    QPolygonF line;
    for (int i = 0; i <= 200; ++i) {
      line << geometry.mapToWarpedSpace(QPointF(i / 200.0, 0.45));
    }
    painter.drawPolyline(line);
  }
  return image;
}

int inkSpread(const QImage& image, int firstColumn, int lastColumn) {
  int minInk = image.height();
  int maxInk = -1;
  for (int x = firstColumn; x < lastColumn; ++x) {
    for (int y = 0; y < image.height(); ++y) {
      if (qGray(image.pixel(x, y)) < 128) {
        minInk = std::min(minInk, y);
        maxInk = std::max(maxInk, y);
      }
    }
  }
  REQUIRE(maxInk >= minInk);
  return maxInk - minInk + 1;
}
}  // namespace

TEST_CASE("Dewarp straightens raster ink and maps the same locations in both directions", "[dewarp]") {
  const auto model = curledModel();
  const ImageTransformation input(QRectF(QPointF(), scanSize), Dpi(300, 300));
  const dewarp::PageWarp warp(input, QPolygonF(contentRect), model, 2.0);
  const QImage scan = curvedScan(model);
  const QImage flattened = warp.render(scan, scanSize);
  CHECK(flattened.size() == scanSize);
  CHECK(inkSpread(scan, 75, 640) > 40);
  CHECK(inkSpread(flattened, 75, 640) <= 6);

  const dewarping::CylindricalSurfaceDewarper groundTruth(model.topCurve().polyline(), model.bottomCurve().polyline(),
                                                          2.0);
  for (const double x : {0.1, 0.4, 0.7, 0.95}) {
    const QPointF source = groundTruth.mapToWarpedSpace(QPointF(x, 0.45));
    const QPointF page = warp.toPage(source);
    CHECK(QLineF(source, warp.toSource(page)).length() < 0.05);
    CHECK(qGray(flattened.pixel(page.toPoint())) < 64);
  }

  const QPolygonF outline(QRectF(60, 160, 580, 280));
  const QPolygonF mapped = dewarp::PageWarp::mapOutline(outline, [&](const QPointF& pt) { return warp.toPage(pt); });
  CHECK(mapped.size() > outline.size());
  const QPointF mappedEdge = warp.toPage(QPointF(350, 160));
  CHECK(std::any_of(mapped.begin(), mapped.end(),
                    [&](const QPointF& p) { return QLineF(p, mappedEdge).length() < 0.1; }));
}

TEST_CASE("Dewarp detects curved text and declines a blank scan", "[dewarp]") {
  const ImageTransformation input(QRectF(QPointF(), scanSize), Dpi(200, 200));
  const NullTaskStatus status;
  QImage blank(scanSize, QImage::Format_RGB32);
  blank.fill(Qt::white);
  CHECK_FALSE(dewarp::detect(blank, input, QPolygonF(contentRect), 2.0, status).isValid());

  const auto truth = curledModel();
  const QImage scan = curvedScan(truth, true);
  const auto detected = dewarp::detect(scan, input, QPolygonF(contentRect), 2.0, status);
  REQUIRE(detected.isValid());
  const dewarp::PageWarp warp(input, QPolygonF(contentRect), detected, 2.0);
  const QImage guide = curvedScan(truth);
  const QImage corrected = warp.render(guide, guide.size());
  CHECK(inkSpread(corrected, 100, 620) < inkSpread(guide, 100, 620) / 2);
}

TEST_CASE("Dewarp can choose another pair when the best fitting guides are rejected", "[dewarp]") {
  const auto truth = curledModel();
  const dewarping::CylindricalSurfaceDewarper geometry(truth.topCurve().polyline(), truth.bottomCurve().polyline(),
                                                       2.0);
  dewarping::DistortionModelBuilder builder(Vec2d(0, 1));
  builder.setVerticalBounds(QLineF(45, 0, 45, 780), QLineF(675, 0, 675, 780));
  for (int row = 0; row <= 6; ++row) {
    std::vector<QPointF> line;
    for (int col = 1; col < 80; ++col) {
      line.push_back(geometry.mapToWarpedSpace(QPointF(col / 80.0, row / 6.0)));
    }
    builder.addHorizontalCurve(line);
  }

  const auto best = builder.tryBuildModel();
  REQUIRE(best.isValid());
  const auto isBest = [&best](const dewarping::DistortionModel& model) {
    return model.topCurve().polyline() == best.topCurve().polyline()
           && model.bottomCurve().polyline() == best.bottomCurve().polyline();
  };
  const auto alternative = builder.tryBuildModel(nullptr, nullptr, [&](const dewarping::DistortionModel& candidate) {
    return candidate.isValid() && !isBest(candidate);
  });
  REQUIRE(alternative.isValid());
  CHECK_FALSE(isBest(alternative));
  CHECK_FALSE(builder.tryBuildModel(nullptr, nullptr, [](const auto&) { return false; }).isValid());
}

TEST_CASE("Dewarp retains the source crop and rejects crossed guides", "[dewarp]") {
  const QRectF frame(QPointF(), scanSize);
  ImageTransformation input(frame, Dpi(300, 300));
  input.setPreCropArea(QPolygonF(QRectF(0, 0, 500, frame.height())));
  input.setPostCropArea(QPolygonF(QRectF(0, 0, 525, frame.height())));

  QImage spread(scanSize, QImage::Format_RGB32);
  spread.fill(Qt::white);
  QPainter painter(&spread);
  painter.fillRect(QRect(500, 0, 220, 780), Qt::red);
  painter.end();

  const QRectF selected(30, 45, 455, 690);
  const auto model = curledModel();
  const dewarp::PageWarp warp(input, QPolygonF(selected), model, 2.0);
  const QImage rendered = warp.render(spread, QSize(525, 780));
  CHECK(rendered.pixelColor(510, 100) == QColor(Qt::white));

  QDomDocument doc;
  const dewarping::DistortionModel restored(model.toXml(doc, "curves"));
  CHECK(dewarp::PageWarp(input, QPolygonF(selected), restored, 2.0).key() == warp.key());
  CHECK(dewarp::PageWarp(input, QPolygonF(selected), restored, 1.6).key() != warp.key());

  dewarping::DistortionModel crossing;
  crossing.setTopCurve(dewarping::Curve({QPointF(30, 100), QPointF(250, 600), QPointF(470, 100)}));
  crossing.setBottomCurve(dewarping::Curve({QPointF(30, 550), QPointF(250, 500), QPointF(470, 550)}));
  CHECK_THROWS(dewarp::PageWarp(input, QPolygonF(selected), crossing, 2.0));
}
