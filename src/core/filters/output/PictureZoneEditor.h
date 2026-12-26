// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only


#pragma once

#include <BinaryImage.h>

#include <QPixmap>
#include <QPoint>
#include <QTimer>
#include <QTransform>
#include <memory>

#include "DragHandler.h"
#include "EditableSpline.h"
#include "EditableZoneSet.h"
#include "ImagePixmapUnion.h"
#include "NonCopyable.h"
#include "PageId.h"
#include "ZoneEditorBase.h"
#include "ZoneInteractionContext.h"
#include "ZoomHandler.h"

class ImageTransformation;
class InteractionState;
class QPainter;
class QMenu;

namespace dewarp {
class PageWarp;
}

namespace output {
class Settings;


class PictureZoneEditor : public ZoneEditorBase {
  Q_OBJECT
 public:
  PictureZoneEditor(const QImage& image,
                    const ImagePixmapUnion& downscaledImage,
                    const imageproc::BinaryImage& pictureMask,
                    const QTransform& imageToVirt,
                    const QPolygonF& virtDisplayArea,
                    const PageId& pageId,
                    std::shared_ptr<Settings> settings,
                    std::shared_ptr<const dewarp::PageWarp> warp = nullptr);

  ~PictureZoneEditor() override;

 signals:

  void invalidateThumbnail(const PageId& pageId);

 protected:
  void onPaint(QPainter& painter, const InteractionState& interaction) override;

 private slots:

  void advancePictureMaskAnimation();

  void initiateBuildingScreenPictureMask();

  void commitZones();

  void updateRequested();

 private:
  class MaskTransformTask;

  bool validateScreenPictureMask() const;

  void schedulePictureMaskRebuild();

  void screenPictureMaskBuilt(const QPoint& origin, const QImage& mask);
  void screenPictureMaskBuildFailed(MaskTransformTask* task, const QTransform& xform);

  void paintOverPictureMask(QPainter& painter);

  void showPropertiesDialog(const EditableZoneSet::Zone& zone);

  DragHandler m_dragHandler;
  ZoomHandler m_zoomHandler;

  imageproc::BinaryImage m_origPictureMask;
  QPixmap m_screenPictureMask;
  QPoint m_screenPictureMaskOrigin;
  QTransform m_screenPictureMaskXform;
  QTransform m_potentialPictureMaskXform;
  QTransform m_failedPictureMaskXform;
  bool m_pictureMaskBuildFailed = false;
  QTimer m_pictureMaskRebuildTimer;
  QTimer m_pictureMaskAnimateTimer;
  int m_pictureMaskAnimationPhase;  // degrees
  std::shared_ptr<MaskTransformTask> m_maskTransformTask;

  PageId m_pageId;
  std::shared_ptr<Settings> m_settings;
  std::shared_ptr<const dewarp::PageWarp> m_warp;
};
}  // namespace output
