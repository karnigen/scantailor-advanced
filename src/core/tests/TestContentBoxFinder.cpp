// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include <Dpi.h>
#include <FilterData.h>
#include <ImageTransformation.h>
#include <NullTaskStatus.h>
#include <OrthogonalRotation.h>
#include <filters/select_content/ContentBoxFinder.h>

#include <QImage>
#include <QPainter>
#include <QRectF>
#include <catch2/catch_test_macros.hpp>
#include <cmath>

namespace {
void drawTextBlock(QPainter& painter, const QRect& area, const QTransform& toImage = QTransform()) {
  for (int y = area.top(); y + 24 <= area.bottom(); y += 48) {
    for (int x = area.left(); x + 60 <= area.right(); x += 80) {
      painter.fillRect(toImage.mapRect(QRectF(x, y, 60, 24)), Qt::black);
    }
  }
}

QImage makeImage(const QSize& size, const int horizontalDpi, const int verticalDpi) {
  QImage image(size, QImage::Format_RGB32);
  image.fill(Qt::white);
  image.setDotsPerMeterX(qRound(horizontalDpi / 0.0254));
  image.setDotsPerMeterY(qRound(verticalDpi / 0.0254));
  return image;
}

QRect scaledVertically(const QRect& rect, const int factor) {
  return QRect(rect.left(), rect.top() * factor, rect.width(), rect.height() * factor);
}

void checkContentBox(const QRectF& contentBox, const QRect& text) {
  REQUIRE(!contentBox.isEmpty());
  CHECK(std::abs(contentBox.left() - text.left()) <= 40);
  CHECK(std::abs(contentBox.top() - text.top()) <= 40);
  CHECK(std::abs(contentBox.right() - text.right()) <= 40);
  CHECK(std::abs(contentBox.bottom() - text.bottom()) <= 40);
}
}  // namespace

TEST_CASE("ContentBoxFinder masks text outside a page box") {
  QImage image = makeImage(QSize(2400, 2400), 300, 300);
  const QRect pageRect(600, 400, 1000, 1400);
  const QRect text(700, 600, 800, 900);
  const QRect outside(1700, 700, 400, 600);
  {
    QPainter painter(&image);
    drawTextBlock(painter, text);
    drawTextBlock(painter, outside);
  }

  const FilterData data(image);
  checkContentBox(select_content::ContentBoxFinder::findContentBox(NullTaskStatus(), data, QRectF(pageRect)), text);
}

TEST_CASE("ContentBoxFinder maps page boxes with different axis DPI") {
  QImage image = makeImage(QSize(2400, 4800), 300, 600);
  const QRect pageRect(600, 400, 1000, 1400);
  const QRect text(700, 600, 800, 900);
  const QRect outside(700, 1900, 800, 250);
  {
    QPainter painter(&image);
    drawTextBlock(painter, scaledVertically(text, 2));
    drawTextBlock(painter, scaledVertically(outside, 2));
  }

  const FilterData data(image);
  checkContentBox(select_content::ContentBoxFinder::findContentBox(NullTaskStatus(), data, QRectF(pageRect)), text);
}

TEST_CASE("ContentBoxFinder maps page boxes on rotated images") {
  QImage image = makeImage(QSize(3000, 2400), 300, 300);
  OrthogonalRotation rotation;
  rotation.nextClockwiseDirection();
  ImageTransformation xform(QRectF(image.rect()), Dpi(300, 300));
  xform.setPreRotation(rotation);
  const QRect pageRect(600, 700, 1000, 1400);
  const QRect text(700, 900, 800, 900);
  const QRect outsideLeft(50, 1000, 400, 600);
  const QRect outsideRight(1700, 1000, 400, 600);
  {
    const QTransform toImage(xform.transform().inverted());
    QPainter painter(&image);
    drawTextBlock(painter, text, toImage);
    drawTextBlock(painter, outsideLeft, toImage);
    drawTextBlock(painter, outsideRight, toImage);
  }

  const FilterData data(FilterData(image), xform);
  checkContentBox(select_content::ContentBoxFinder::findContentBox(NullTaskStatus(), data, QRectF(pageRect)), text);
}

TEST_CASE("ContentBoxFinder retains content next to the page-box edge") {
  QImage image = makeImage(QSize(2400, 2400), 300, 300);
  const QRect pageRect(600, 400, 1000, 1400);
  const QRect text(738, 600, 861, 900);
  {
    QPainter painter(&image);
    drawTextBlock(painter, text);
  }

  const FilterData data(image);
  checkContentBox(select_content::ContentBoxFinder::findContentBox(NullTaskStatus(), data, QRectF(pageRect)), text);
}
