// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "PictureZoneEditor.h"

#include <Constants.h>
#include <GrayImage.h>
#include <Transform.h>

#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <functional>
#include <utility>

#include "BackgroundExecutor.h"
#include "ImagePresentation.h"
#include "ImageTransformation.h"
#include "OutputMargins.h"
#include "PictureLayerProperty.h"
#include "PictureZonePropDialog.h"
#include "PixmapRenderer.h"
#include "Settings.h"
#include "Zone.h"
#include "ZoneSet.h"
#include "filters/dewarp/PageWarp.h"

namespace output {
static const QRgb maskColor = 0xff587ff4;

using namespace imageproc;

class PictureZoneEditor::MaskTransformTask : public BackgroundExecutor::Task, public QObject {
  DECLARE_NON_COPYABLE(MaskTransformTask)

 public:
  MaskTransformTask(PictureZoneEditor* zoneEditor,
                    const BinaryImage& mask,
                    const QTransform& xform,
                    const QSize& targetSize);

  void cancel() { m_result->cancel(); }

  bool isCancelled() const { return m_result->isCancelled(); }

  std::shared_ptr<AbstractCommand<void>> operator()() override;

  void handleException(const QString&) override;

 private:
  class Result : public AbstractCommand<void> {
   public:
    explicit Result(PictureZoneEditor* zoneEditor);

    void setData(const QPoint& origin, const QImage& mask);

    void cancel() { m_cancelFlag.fetchAndStoreRelaxed(1); }

    bool isCancelled() const { return m_cancelFlag.fetchAndAddRelaxed(0) != 0; }

    void operator()() override;

   private:
    QPointer<PictureZoneEditor> m_zoneEditor;
    QPoint m_origin;
    QImage m_mask;
    mutable QAtomicInt m_cancelFlag;
  };

  QPointer<PictureZoneEditor> m_zoneEditor;
  std::shared_ptr<Result> m_result;
  BinaryImage m_origMask;
  QTransform m_xform;
  QSize m_targetSize;
};


PictureZoneEditor::PictureZoneEditor(const QImage& image,
                                     const ImagePixmapUnion& downscaledImage,
                                     const imageproc::BinaryImage& pictureMask,
                                     const QTransform& imageToVirt,
                                     const QPolygonF& virtDisplayArea,
                                     const PageId& pageId,
                                     std::shared_ptr<Settings> settings,
                                     std::shared_ptr<const dewarp::PageWarp> warp)
    : ZoneEditorBase(image, downscaledImage, ImagePresentation(imageToVirt, virtDisplayArea), OutputMargins()),
      m_dragHandler(*this),
      m_zoomHandler(*this),
      m_origPictureMask(pictureMask),
      m_pictureMaskAnimationPhase(270),
      m_pageId(pageId),
      m_settings(std::move(settings)),
      m_warp(std::move(warp)) {
  zones().setDefaultProperties(m_settings->defaultPictureZoneProperties());

  setMouseTracking(true);

  context().setShowPropertiesCommand(std::bind(&PictureZoneEditor::showPropertiesDialog, this, std::placeholders::_1));

  connect(&zones(), SIGNAL(committed()), SLOT(commitZones()));

  makeLastFollower(*context().createDefaultInteraction());

  rootInteractionHandler().makeLastFollower(*this);

  // We want these handlers after zone interaction handlers,
  // as some of those have their own drag and zoom handlers,
  // which need to get events before these standard ones.
  rootInteractionHandler().makeLastFollower(m_dragHandler);
  rootInteractionHandler().makeLastFollower(m_zoomHandler);

  connect(&m_pictureMaskAnimateTimer, SIGNAL(timeout()), SLOT(advancePictureMaskAnimation()));
  m_pictureMaskAnimateTimer.setSingleShot(true);
  m_pictureMaskAnimateTimer.setInterval(120);

  connect(&m_pictureMaskRebuildTimer, SIGNAL(timeout()), SLOT(initiateBuildingScreenPictureMask()));
  m_pictureMaskRebuildTimer.setSingleShot(true);
  m_pictureMaskRebuildTimer.setInterval(150);

  for (const Zone& zone : m_settings->pictureZonesForPage(pageId)) {
    auto spline = std::make_shared<EditableSpline>(
        m_warp
            ? dewarp::PageWarp::mapZone(zone.spline(), [this](const QPointF& point) { return m_warp->toPage(point); })
            : zone.spline());
    zones().addZone(spline, zone.properties());
  }
}

PictureZoneEditor::~PictureZoneEditor() {
  m_settings->setDefaultPictureZoneProperties(zones().defaultProperties());
}

void PictureZoneEditor::onPaint(QPainter& painter, const InteractionState& interaction) {
  painter.setWorldTransform(QTransform());
  painter.setRenderHint(QPainter::Antialiasing);

  if (!validateScreenPictureMask()) {
    schedulePictureMaskRebuild();
  } else {
    const double sn = std::sin(constants::DEG2RAD * m_pictureMaskAnimationPhase);
    const double scale = 0.5 * (sn + 1.0);  // 0 .. 1
    const double opacity = 0.35 * scale + 0.15;

    QPixmap mask(m_screenPictureMask.rect().size());
    mask.fill(Qt::transparent);

    {
      QPainter maskPainter(&mask);
      maskPainter.drawPixmap(QPoint(0, 0), m_screenPictureMask);
      maskPainter.translate(-m_screenPictureMaskOrigin);
      paintOverPictureMask(maskPainter);
    }

    painter.setOpacity(opacity);
    painter.drawPixmap(m_screenPictureMaskOrigin, mask);
    painter.setOpacity(1.0);

    if (!m_pictureMaskAnimateTimer.isActive()) {
      m_pictureMaskAnimateTimer.start();
    }
  }
}

void PictureZoneEditor::advancePictureMaskAnimation() {
  m_pictureMaskAnimationPhase = (m_pictureMaskAnimationPhase + 40) % 360;
  update();
}

bool PictureZoneEditor::validateScreenPictureMask() const {
  return !m_screenPictureMask.isNull() && m_screenPictureMaskXform == virtualToWidget();
}

void PictureZoneEditor::schedulePictureMaskRebuild() {
  const QTransform xform(virtualToWidget());
  if (m_pictureMaskBuildFailed) {
    if (m_failedPictureMaskXform == xform) {
      return;
    }
    m_pictureMaskBuildFailed = false;
  }

  if (!m_pictureMaskRebuildTimer.isActive() || (m_potentialPictureMaskXform != virtualToWidget())) {
    if (m_maskTransformTask) {
      m_maskTransformTask->cancel();
      m_maskTransformTask.reset();
    }
    m_potentialPictureMaskXform = virtualToWidget();
  }
  m_pictureMaskRebuildTimer.start();
}

void PictureZoneEditor::initiateBuildingScreenPictureMask() {
  if (validateScreenPictureMask()) {
    return;
  }

  m_screenPictureMask = QPixmap();

  if (m_maskTransformTask) {
    m_maskTransformTask->cancel();
    m_maskTransformTask.reset();
  }

  const QTransform xform(virtualToWidget());
  const auto task = std::make_shared<MaskTransformTask>(this, m_origPictureMask, xform, viewport()->size());

  backgroundExecutor().enqueueTask(task);

  m_screenPictureMask = QPixmap();
  m_maskTransformTask = task;
  m_screenPictureMaskXform = xform;
}

void PictureZoneEditor::screenPictureMaskBuilt(const QPoint& origin, const QImage& mask) {
  m_screenPictureMask = QPixmap::fromImage(mask);
  m_screenPictureMaskOrigin = origin;
  m_pictureMaskAnimationPhase = 270;

  m_maskTransformTask.reset();
  m_pictureMaskBuildFailed = false;
  update();
}

void PictureZoneEditor::screenPictureMaskBuildFailed(MaskTransformTask* task, const QTransform& xform) {
  if (m_maskTransformTask.get() == task) {
    m_maskTransformTask.reset();
    m_failedPictureMaskXform = xform;
    m_pictureMaskBuildFailed = true;
  }
}

void PictureZoneEditor::paintOverPictureMask(QPainter& painter) {
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setTransform(imageToVirtual() * virtualToWidget(), true);
  painter.setPen(Qt::NoPen);
  painter.setBrush(QColor(maskColor));

  using PLP = PictureLayerProperty;

  // Pass 1: ZONEERASER1
  painter.setCompositionMode(QPainter::CompositionMode_Clear);

  for (const EditableZoneSet::Zone& zone : zones()) {
    if (zone.properties()->locateOrDefault<PLP>()->layer() == PLP::ZONEERASER1) {
      painter.drawPolygon(zone.spline()->toPolygon(), Qt::WindingFill);
    }
  }

  // Pass 2: ZONEFG
  painter.setCompositionMode(QPainter::CompositionMode_SourceOver);

  for (const EditableZoneSet::Zone& zone : zones()) {
    if (zone.properties()->locateOrDefault<PLP>()->layer() == PLP::ZONEFG) {
      painter.drawPolygon(zone.spline()->toPolygon(), Qt::WindingFill);
    }
  }

  // Pass 3: ZONEBG
  painter.setCompositionMode(QPainter::CompositionMode_SourceOver);

  for (const EditableZoneSet::Zone& zone : zones()) {
    if (zone.properties()->locateOrDefault<PLP>()->layer() == PLP::ZONEBG) {
      painter.drawPolygon(zone.spline()->toPolygon(), Qt::WindingFill);
    }
  }

  // Pass 4: ZONEPAINTER2
  painter.setCompositionMode(QPainter::CompositionMode_SourceOver);

  for (const EditableZoneSet::Zone& zone : zones()) {
    if (zone.properties()->locateOrDefault<PLP>()->layer() == PLP::ZONEPAINTER2) {
      painter.drawPolygon(zone.spline()->toPolygon(), Qt::WindingFill);
    }
  }

  // Pass 5: ZONEERASER3
  painter.setCompositionMode(QPainter::CompositionMode_Clear);

  for (const EditableZoneSet::Zone& zone : zones()) {
    if (zone.properties()->locateOrDefault<PLP>()->layer() == PLP::ZONEERASER3) {
      painter.drawPolygon(zone.spline()->toPolygon(), Qt::WindingFill);
    }
  }
}  // PictureZoneEditor::paintOverPictureMask

void PictureZoneEditor::showPropertiesDialog(const EditableZoneSet::Zone& zone) {
  PropertySet savedProperties;
  zone.properties()->swap(savedProperties);
  *zone.properties() = savedProperties;

  PictureZonePropDialog dialog(zone.properties(), this);
  // We can't connect to the update() slot directly, as since some time,
  // Qt ignores such update requests on inactive windows.  Updating
  // it through a proxy slot does work though.
  connect(&dialog, SIGNAL(updated()), SLOT(updateRequested()));

  if (dialog.exec() == QDialog::Accepted) {
    zones().setDefaultProperties(*zone.properties());
    zones().commit();
    m_settings->setDefaultPictureZoneProperties(zones().defaultProperties());
  } else {
    zone.properties()->swap(savedProperties);
    update();
  }
}

void PictureZoneEditor::commitZones() {
  ZoneSet zones;

  try {
    for (const EditableZoneSet::Zone& zone : this->zones()) {
      if (m_warp) {
        zones.add(Zone(dewarp::PageWarp::mapZone(SerializableSpline(*zone.spline()),
                                                 [this](const QPointF& point) { return m_warp->toSource(point); }),
                       *zone.properties()));
      } else {
        zones.add(Zone(*zone.spline(), *zone.properties()));
      }
    }
  } catch (const std::invalid_argument&) {
    QMessageBox::warning(this, tr("Picture Zones"),
                         tr("The zone extends beyond the valid dewarp area. Move it inside the page."));
    return;
  }

  m_settings->setPictureZones(m_pageId, zones);

  emit invalidateThumbnail(m_pageId);
}

void PictureZoneEditor::updateRequested() {
  update();
}

/*============================= MaskTransformTask ===============================*/

PictureZoneEditor::MaskTransformTask::MaskTransformTask(PictureZoneEditor* zoneEditor,
                                                        const BinaryImage& mask,
                                                        const QTransform& xform,
                                                        const QSize& targetSize)
    : m_zoneEditor(zoneEditor),
      m_result(std::make_shared<Result>(zoneEditor)),
      m_origMask(mask),
      m_xform(xform),
      m_targetSize(targetSize) {}

std::shared_ptr<AbstractCommand<void>> PictureZoneEditor::MaskTransformTask::operator()() {
  if (isCancelled()) {
    return nullptr;
  }

  const QRect targetRect(
      m_xform.map(QRectF(m_origMask.rect())).boundingRect().toRect().intersected(QRect(QPoint(0, 0), m_targetSize)));

  QImage grayMask(transformToGray(m_origMask.toQImage(), m_xform, targetRect, OutsidePixels::assumeWeakColor(Qt::black),
                                  QSizeF(0.0, 0.0)));

  QImage mask(grayMask.size(), QImage::Format_ARGB32_Premultiplied);
  mask.fill(maskColor);
  mask.setAlphaChannel(grayMask);

  m_result->setData(targetRect.topLeft(), mask);
  return m_result;
}

void PictureZoneEditor::MaskTransformTask::handleException(const QString&) {
  if (m_zoneEditor) {
    m_zoneEditor->screenPictureMaskBuildFailed(this, m_xform);
  }
}

/*===================== MaskTransformTask::Result ===================*/

PictureZoneEditor::MaskTransformTask::Result::Result(PictureZoneEditor* zoneEditor) : m_zoneEditor(zoneEditor) {}

void PictureZoneEditor::MaskTransformTask::Result::setData(const QPoint& origin, const QImage& mask) {
  m_mask = mask;
  m_origin = origin;
}

void PictureZoneEditor::MaskTransformTask::Result::operator()() {
  if (m_zoneEditor && !isCancelled()) {
    m_zoneEditor->screenPictureMaskBuilt(m_origin, m_mask);
  }
}
}  // namespace output
