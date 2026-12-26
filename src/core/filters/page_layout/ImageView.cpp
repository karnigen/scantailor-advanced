// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "ImageView.h"

#include <NullTaskStatus.h>
#include <PageSizePresets.h>
#include <PolygonUtils.h>
#include <UnitsConverter.h>
#include <imageproc/GrayImage.h>
#include <imageproc/Transform.h>

#include <QColor>
#include <QComboBox>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFontMetrics>
#include <QFormLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPen>
#include <QPixmap>
#include <QStringList>
#include <QToolTip>
#include <cmath>
#include <functional>

#include "ImagePresentation.h"
#include "OptionsWidget.h"
#include "Params.h"
#include "Settings.h"
#include "Units.h"
#include "UnitsProvider.h"
#include "Utils.h"

using namespace imageproc;

namespace page_layout {
namespace {
QIcon guideActionIcon(const Qt::Orientation orientation) {
  QPixmap pixmap(16, 16);
  pixmap.fill(Qt::transparent);

  QPainter painter(&pixmap);
  QPen pen(QColor(0x00, 0x9d, 0x9f));
  pen.setWidth(2);
  pen.setCapStyle(Qt::RoundCap);
  painter.setPen(pen);
  if (orientation == Qt::Horizontal) {
    painter.drawLine(2, 8, 14, 8);
  } else {
    painter.drawLine(8, 2, 8, 14);
  }
  return QIcon(pixmap);
}

bool marginsEqual(const Margins& lhs, const Margins& rhs) {
  return lhs.left() == rhs.left() && lhs.top() == rhs.top() && lhs.right() == rhs.right()
         && lhs.bottom() == rhs.bottom();
}
}  // namespace

ImageView::ImageView(const std::shared_ptr<Settings>& settings,
                     const PageId& pageId,
                     const QImage& image,
                     const QImage& downscaledImage,
                     const ContentMask& contentMask,
                     const ImageTransformation& xform,
                     const QRectF& adaptedContentRect,
                     const OptionsWidget& optWidget)
    : ImageViewBase(image,
                    downscaledImage,
                    ImagePresentation(xform.transform(), xform.resultingPreCropArea()),
                    Margins(5, 5, 5, 5)),
      m_dragHandler(*this),
      m_zoomHandler(*this),
      m_settings(settings),
      m_pageId(pageId),
      m_pixelsToMmXform(UnitsConverter(xform.origDpi()).transform(PIXELS, MILLIMETRES)),
      m_mmToPixelsXform(m_pixelsToMmXform.inverted()),
      m_xform(xform),
      m_innerRect(adaptedContentRect),
      m_aggregateHardSizeMM(settings->getAggregateHardSizeMM()),
      m_committedAggregateHardSizeMM(m_aggregateHardSizeMM),
      m_alignment(optWidget.alignment()),
      m_leftRightLinked(optWidget.leftRightLinked()),
      m_topBottomLinked(optWidget.topBottomLinked()),
      m_guidesFreeIndex(0),
      m_contextMenu(new QMenu(this)),
      m_guideUnderMouse(-1),
      m_innerRectVerticalDragModifier(Qt::ControlModifier),
      m_innerRectHorizontalDragModifier(Qt::ShiftModifier),
      m_nullContentRect((m_innerRect.width() < 1) && (m_innerRect.height() < 1)),
      m_contentMask(contentMask) {
  setMouseTracking(true);

  interactionState().setDefaultStatusTip(tr("Resize margins by dragging any of the solid lines."));

  // Setup interaction stuff.
  static const int masks_by_edge[] = {TOP, RIGHT, BOTTOM, LEFT};
  static const int masks_by_corner[] = {TOP | LEFT, TOP | RIGHT, BOTTOM | RIGHT, BOTTOM | LEFT};
  for (int i = 0; i < 4; ++i) {
    // Proximity priority - inner rect higher than middle, corners higher than edges.
    m_innerCorners[i].setProximityPriorityCallback([] { return 4; });
    m_innerEdges[i].setProximityPriorityCallback([] { return 3; });
    m_middleCorners[i].setProximityPriorityCallback([] { return 2; });
    m_middleEdges[i].setProximityPriorityCallback([] { return 1; });

    // Proximity.
    m_innerCorners[i].setProximityCallback(
        std::bind(&ImageView::cornerProximity, this, masks_by_corner[i], &m_innerRect, std::placeholders::_1));
    m_middleCorners[i].setProximityCallback(
        std::bind(&ImageView::cornerProximity, this, masks_by_corner[i], &m_middleRect, std::placeholders::_1));
    m_innerEdges[i].setProximityCallback(
        std::bind(&ImageView::edgeProximity, this, masks_by_edge[i], &m_innerRect, std::placeholders::_1));
    m_middleEdges[i].setProximityCallback(
        std::bind(&ImageView::edgeProximity, this, masks_by_edge[i], &m_middleRect, std::placeholders::_1));
    // Drag initiation.
    m_innerCorners[i].setDragInitiatedCallback(std::bind(&ImageView::dragInitiated, this, std::placeholders::_1));
    m_middleCorners[i].setDragInitiatedCallback(std::bind(&ImageView::dragInitiated, this, std::placeholders::_1));
    m_innerEdges[i].setDragInitiatedCallback(std::bind(&ImageView::dragInitiated, this, std::placeholders::_1));
    m_middleEdges[i].setDragInitiatedCallback(std::bind(&ImageView::dragInitiated, this, std::placeholders::_1));

    // Drag continuation.
    m_innerCorners[i].setDragContinuationCallback(
        std::bind(&ImageView::innerRectDragContinuation, this, masks_by_corner[i], std::placeholders::_1));
    m_middleCorners[i].setDragContinuationCallback(
        std::bind(&ImageView::middleRectDragContinuation, this, masks_by_corner[i], std::placeholders::_1));
    m_innerEdges[i].setDragContinuationCallback(
        std::bind(&ImageView::innerRectDragContinuation, this, masks_by_edge[i], std::placeholders::_1));
    m_middleEdges[i].setDragContinuationCallback(
        std::bind(&ImageView::middleRectDragContinuation, this, masks_by_edge[i], std::placeholders::_1));
    // Drag finishing.
    m_innerCorners[i].setDragFinishedCallback(std::bind(&ImageView::dragFinished, this));
    m_middleCorners[i].setDragFinishedCallback(std::bind(&ImageView::dragFinished, this));
    m_innerEdges[i].setDragFinishedCallback(std::bind(&ImageView::dragFinished, this));
    m_middleEdges[i].setDragFinishedCallback(std::bind(&ImageView::dragFinished, this));

    m_innerCornerHandlers[i].setObject(&m_innerCorners[i]);
    m_middleCornerHandlers[i].setObject(&m_middleCorners[i]);
    m_innerEdgeHandlers[i].setObject(&m_innerEdges[i]);
    m_middleEdgeHandlers[i].setObject(&m_middleEdges[i]);

    Qt::CursorShape cornerCursor = (i & 1) ? Qt::SizeBDiagCursor : Qt::SizeFDiagCursor;
    m_innerCornerHandlers[i].setProximityCursor(cornerCursor);
    m_innerCornerHandlers[i].setInteractionCursor(cornerCursor);
    m_middleCornerHandlers[i].setProximityCursor(cornerCursor);
    m_middleCornerHandlers[i].setInteractionCursor(cornerCursor);

    Qt::CursorShape edgeCursor = (i & 1) ? Qt::SizeHorCursor : Qt::SizeVerCursor;
    m_innerEdgeHandlers[i].setProximityCursor(edgeCursor);
    m_innerEdgeHandlers[i].setInteractionCursor(edgeCursor);
    m_middleEdgeHandlers[i].setProximityCursor(edgeCursor);
    m_middleEdgeHandlers[i].setInteractionCursor(edgeCursor);

    if (isShowingMiddleRectEnabled()) {
      makeLastFollower(m_middleCornerHandlers[i]);
      makeLastFollower(m_middleEdgeHandlers[i]);
    }
    if (!m_nullContentRect) {
      makeLastFollower(m_innerCornerHandlers[i]);
      makeLastFollower(m_innerEdgeHandlers[i]);
    }
  }

  {
    m_innerRectArea.setProximityCallback(
        std::bind(&ImageView::rectProximity, this, std::ref(m_innerRect), std::placeholders::_1));
    m_innerRectArea.setDragInitiatedCallback(std::bind(&ImageView::dragInitiated, this, std::placeholders::_1));
    m_innerRectArea.setDragContinuationCallback(
        std::bind(&ImageView::innerRectMoveRequest, this, std::placeholders::_1, std::placeholders::_2));
    m_innerRectArea.setDragFinishedCallback(std::bind(&ImageView::dragFinished, this));
    m_innerRectAreaHandler.setObject(&m_innerRectArea);
    m_innerRectAreaHandler.setProximityStatusTip(tr("Hold left mouse button to drag the page content."));
    m_innerRectAreaHandler.setInteractionStatusTip(tr("Release left mouse button to finish dragging."));
    m_innerRectAreaHandler.setKeyboardModifiers({m_innerRectVerticalDragModifier, m_innerRectHorizontalDragModifier,
                                                 m_innerRectVerticalDragModifier | m_innerRectHorizontalDragModifier});
    Qt::CursorShape cursor = Qt::DragMoveCursor;
    m_innerRectAreaHandler.setProximityCursor(cursor);
    m_innerRectAreaHandler.setInteractionCursor(cursor);
    makeLastFollower(m_innerRectAreaHandler);
  }

  rootInteractionHandler().makeLastFollower(*this);
  rootInteractionHandler().makeLastFollower(m_dragHandler);
  rootInteractionHandler().makeLastFollower(m_zoomHandler);

  setupContextMenuInteraction();
  setupGuides();

  recalcBoxesAndFit(optWidget.marginsMM());
  addDefaultGuidesIfNeeded();
}

ImageView::~ImageView() = default;

void ImageView::marginsSetExternally(const Margins& marginsMm) {
  const AggregateSizeChanged changed = commitHardMargins(marginsMm);

  recalcBoxesAndFit(marginsMm);

  invalidateThumbnails(changed);
}

void ImageView::leftRightLinkToggled(const bool linked) {
  m_leftRightLinked = linked;
  if (linked) {
    Margins marginsMm(calcHardMarginsMM());
    if (marginsMm.left() != marginsMm.right()) {
      const double newMargin = std::min(marginsMm.left(), marginsMm.right());
      marginsMm.setLeft(newMargin);
      marginsMm.setRight(newMargin);

      const AggregateSizeChanged changed = commitHardMargins(marginsMm);

      recalcBoxesAndFit(marginsMm);
      emit marginsSetLocally(marginsMm);

      invalidateThumbnails(changed);
    }
  }
}

void ImageView::topBottomLinkToggled(const bool linked) {
  m_topBottomLinked = linked;
  if (linked) {
    Margins marginsMm(calcHardMarginsMM());
    if (marginsMm.top() != marginsMm.bottom()) {
      const double newMargin = std::min(marginsMm.top(), marginsMm.bottom());
      marginsMm.setTop(newMargin);
      marginsMm.setBottom(newMargin);

      const AggregateSizeChanged changed = commitHardMargins(marginsMm);

      recalcBoxesAndFit(marginsMm);
      emit marginsSetLocally(marginsMm);

      invalidateThumbnails(changed);
    }
  }
}

void ImageView::alignmentChanged(const Alignment& alignment) {
  m_alignment = alignment;

  const Settings::AggregateSizeChanged sizeChanged = m_settings->setPageAlignment(m_pageId, alignment);

  recalcBoxesAndFit(calcHardMarginsMM());
  addDefaultGuidesIfNeeded();

  enableGuidesInteraction(!m_alignment.isNull());
  forceInscribeGuides();

  enableMiddleRectInteraction(isShowingMiddleRectEnabled());

  if (sizeChanged == Settings::AGGREGATE_SIZE_CHANGED) {
    emit invalidateAllThumbnails();
  } else {
    emit invalidateThumbnail(m_pageId);
  }
}

void ImageView::aggregateHardSizeChanged() {
  m_aggregateHardSizeMM = m_settings->getAggregateHardSizeMM();
  m_committedAggregateHardSizeMM = m_aggregateHardSizeMM;
  recalcOuterRect();
  updatePresentationTransform(FIT);
}

void ImageView::onPaint(QPainter& painter, const InteractionState& interaction) {
  const std::unique_ptr<Params> pageParams(m_settings->getPageParams(m_pageId));
  QColor bgColor;
  QColor fgColor;
  if (m_alignment.isNull()) {
    // "Align with other pages" is turned off.
    // Different color is useful on a thumbnail list to
    // distinguish "safe" pages from potentially problematic ones.
    bgColor = QColor(0x58, 0x7f, 0xf4, 70);
    fgColor = QColor(0x00, 0x52, 0xff);
  } else {
    bgColor = QColor(0xbb, 0x00, 0xff, 40);
    fgColor = QColor(0xbe, 0x5b, 0xec);
  }

  QPainterPath outerOutline;
  outerOutline.addPolygon(PolygonUtils::round(m_alignment.isNull() ? m_middleRect : m_outerRect));

  QPainterPath contentOutline;
  contentOutline.addPolygon(PolygonUtils::round(m_innerRect));

  painter.setRenderHint(QPainter::Antialiasing, false);

  painter.setPen(Qt::NoPen);
  painter.setBrush(bgColor);

  if (!m_nullContentRect) {
    painter.drawPath(outerOutline.subtracted(contentOutline));
  } else {
    painter.drawPath(outerOutline);
  }

  QPen pen(fgColor);
  pen.setCosmetic(true);
  pen.setWidthF(2.0);
  painter.setPen(pen);
  painter.setBrush(Qt::NoBrush);

  if (isShowingMiddleRectEnabled()) {
    painter.drawRect(m_middleRect);
  }
  if (!m_nullContentRect) {
    QPen contentPen(QColor(0x00, 0x00, 0xff));
    contentPen.setStyle(Qt::DotLine);
    contentPen.setCosmetic(true);
    contentPen.setWidthF(2.0);
    painter.setPen(contentPen);
    painter.drawRect(m_innerRect);
  }

  if (pageParams && pageParams->isPageBoundaryEnabled()) {
    QPen boundaryPen(QColor(0xff, 0x7f, 0x00));
    boundaryPen.setStyle(Qt::DotLine);
    boundaryPen.setCosmetic(true);
    boundaryPen.setWidthF(2.0);
    painter.setPen(boundaryPen);
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(pageParams->pageRect());
  }

  if (!m_alignment.isNull()) {
    QPen commonSizePen(QColor(0x00, 0x86, 0x66));
    commonSizePen.setCosmetic(true);
    commonSizePen.setWidthF(2.0);
    painter.setPen(commonSizePen);
    painter.drawRect(m_outerRect);

    // Draw guides.
    if (!m_guides.empty()) {
      painter.setWorldTransform(QTransform());

      QPen pen(QColor(0x00, 0x9d, 0x9f));
      pen.setStyle(Qt::DashLine);
      pen.setCosmetic(true);
      pen.setWidthF(2.0);
      painter.setPen(pen);
      painter.setBrush(Qt::NoBrush);

      for (const auto& idxAndGuide : m_guides) {
        const QLineF guide(widgetGuideLine(idxAndGuide.first));
        painter.drawLine(guide);
      }
    }
    drawCommonSizeLabel(painter);
  }
  drawGuideMeasurement(painter);
}  // ImageView::onPaint

void ImageView::keyPressEvent(QKeyEvent* event) {
  QPointF delta;
  switch (event->key()) {
    case Qt::Key_Left:
      delta.setX(-1.0);
      break;
    case Qt::Key_Right:
      delta.setX(1.0);
      break;
    case Qt::Key_Up:
      delta.setY(-1.0);
      break;
    case Qt::Key_Down:
      delta.setY(1.0);
      break;
    default:
      ImageViewBase::keyPressEvent(event);
      return;
  }

  if (event->modifiers().testFlag(Qt::AltModifier)) {
    delta *= 0.1;
  }

  dragInitiated(QPointF(0.0, 0.0));
  innerRectMoveRequest(delta);
  dragFinished();
  event->accept();
}

Proximity ImageView::cornerProximity(const int edgeMask, const QRectF* box, const QPointF& mousePos) const {
  const QRectF r(virtualToWidget().mapRect(*box));
  QPointF pt;

  if (edgeMask & TOP) {
    pt.setY(r.top());
  } else if (edgeMask & BOTTOM) {
    pt.setY(r.bottom());
  }

  if (edgeMask & LEFT) {
    pt.setX(r.left());
  } else if (edgeMask & RIGHT) {
    pt.setX(r.right());
  }
  return Proximity(pt, mousePos);
}

Proximity ImageView::edgeProximity(const int edgeMask, const QRectF* box, const QPointF& mousePos) const {
  const QRectF r(virtualToWidget().mapRect(*box));
  QLineF line;

  switch (edgeMask) {
    case TOP:
      line.setP1(r.topLeft());
      line.setP2(r.topRight());
      break;
    case BOTTOM:
      line.setP1(r.bottomLeft());
      line.setP2(r.bottomRight());
      break;
    case LEFT:
      line.setP1(r.topLeft());
      line.setP2(r.bottomLeft());
      break;
    case RIGHT:
      line.setP1(r.topRight());
      line.setP2(r.bottomRight());
      break;
    default:
      assert(!"Unreachable");
  }
  return Proximity::pointAndLineSegment(mousePos, line);
}

void ImageView::dragInitiated(const QPointF& mousePos) {
  m_beforeResizing.middleWidgetRect = virtualToWidget().mapRect(m_middleRect);
  m_beforeResizing.virtToWidget = virtualToWidget();
  m_beforeResizing.widgetToVirt = widgetToVirtual();
  m_beforeResizing.mousePos = mousePos;
  m_beforeResizing.focalPoint = getWidgetFocalPoint();
}

void ImageView::innerRectDragContinuation(int edgeMask, const QPointF& mousePos) {
  // What really happens when we resize the inner box is resizing
  // the middle box in the opposite direction and moving the scene
  // on screen so that the object being dragged is still under mouse.

  const QPointF delta(mousePos - m_beforeResizing.mousePos);
  qreal leftAdjust = 0;
  qreal rightAdjust = 0;
  qreal topAdjust = 0;
  qreal bottomAdjust = 0;

  if (edgeMask & LEFT) {
    leftAdjust = delta.x();
    if (m_leftRightLinked) {
      rightAdjust = -leftAdjust;
    }
  } else if (edgeMask & RIGHT) {
    rightAdjust = delta.x();
    if (m_leftRightLinked) {
      leftAdjust = -rightAdjust;
    }
  }
  if (edgeMask & TOP) {
    topAdjust = delta.y();
    if (m_topBottomLinked) {
      bottomAdjust = -topAdjust;
    }
  } else if (edgeMask & BOTTOM) {
    bottomAdjust = delta.y();
    if (m_topBottomLinked) {
      topAdjust = -bottomAdjust;
    }
  }

  QRectF widgetRect(m_beforeResizing.middleWidgetRect);
  widgetRect.adjust(-leftAdjust, -topAdjust, -rightAdjust, -bottomAdjust);

  m_middleRect = m_beforeResizing.widgetToVirt.mapRect(widgetRect);
  forceNonNegativeHardMargins(m_middleRect);
  widgetRect = m_beforeResizing.virtToWidget.mapRect(m_middleRect);

  qreal effectiveDx = 0;
  qreal effectiveDy = 0;

  const QRectF& oldWidgetRect = m_beforeResizing.middleWidgetRect;
  if (edgeMask & LEFT) {
    effectiveDx = oldWidgetRect.left() - widgetRect.left();
  } else if (edgeMask & RIGHT) {
    effectiveDx = oldWidgetRect.right() - widgetRect.right();
  }
  if (edgeMask & TOP) {
    effectiveDy = oldWidgetRect.top() - widgetRect.top();
  } else if (edgeMask & BOTTOM) {
    effectiveDy = oldWidgetRect.bottom() - widgetRect.bottom();
  }

  // Updating the focal point is what makes the image move
  // as we drag an inner edge.
  QPointF fp(m_beforeResizing.focalPoint);
  fp += QPointF(effectiveDx, effectiveDy);
  setWidgetFocalPoint(fp);

  recalcOuterRect();

  updatePresentationTransform(DONT_FIT);

  emit marginsSetLocally(calcHardMarginsMM());
}  // ImageView::innerRectDragContinuation

void ImageView::middleRectDragContinuation(const int edgeMask, const QPointF& mousePos) {
  const QPointF delta(mousePos - m_beforeResizing.mousePos);
  qreal leftAdjust = 0;
  qreal rightAdjust = 0;
  qreal topAdjust = 0;
  qreal bottomAdjust = 0;

  const QRectF bounds(maxViewportRect());
  const QRectF oldMiddleRect(m_beforeResizing.middleWidgetRect);

  if (edgeMask & LEFT) {
    leftAdjust = delta.x();
    if (oldMiddleRect.left() + leftAdjust < bounds.left()) {
      leftAdjust = bounds.left() - oldMiddleRect.left();
    }
    if (m_leftRightLinked) {
      rightAdjust = -leftAdjust;
    }
  } else if (edgeMask & RIGHT) {
    rightAdjust = delta.x();
    if (oldMiddleRect.right() + rightAdjust > bounds.right()) {
      rightAdjust = bounds.right() - oldMiddleRect.right();
    }
    if (m_leftRightLinked) {
      leftAdjust = -rightAdjust;
    }
  }
  if (edgeMask & TOP) {
    topAdjust = delta.y();
    if (oldMiddleRect.top() + topAdjust < bounds.top()) {
      topAdjust = bounds.top() - oldMiddleRect.top();
    }
    if (m_topBottomLinked) {
      bottomAdjust = -topAdjust;
    }
  } else if (edgeMask & BOTTOM) {
    bottomAdjust = delta.y();
    if (oldMiddleRect.bottom() + bottomAdjust > bounds.bottom()) {
      bottomAdjust = bounds.bottom() - oldMiddleRect.bottom();
    }
    if (m_topBottomLinked) {
      topAdjust = -bottomAdjust;
    }
  }

  {
    QRectF widgetRect(oldMiddleRect);
    widgetRect.adjust(leftAdjust, topAdjust, rightAdjust, bottomAdjust);

    m_middleRect = m_beforeResizing.widgetToVirt.mapRect(widgetRect);
    forceNonNegativeHardMargins(m_middleRect);  // invalidates widgetRect
  }

  recalcOuterRect();

  updatePresentationTransform(DONT_FIT);

  emit marginsSetLocally(calcHardMarginsMM());
}  // ImageView::middleRectDragContinuation

void ImageView::dragFinished() {
  const AggregateSizeChanged aggSizeChanged(commitHardMargins(calcHardMarginsMM()));

  const QRectF extendedViewport(maxViewportRect().adjusted(-0.5, -0.5, 0.5, 0.5));
  if (extendedViewport.contains(m_beforeResizing.middleWidgetRect)) {
    updatePresentationTransform(FIT);
  } else {
    updatePresentationTransform(DONT_FIT);
  }

  invalidateThumbnails(aggSizeChanged);
}

/**
 * Updates m_middleRect and m_outerRect based on \p marginsMm,
 * m_aggregateHardSizeMM and m_alignment, updates the displayed area.
 */
void ImageView::recalcBoxesAndFit(const Margins& marginsMm) {
  const QTransform virtToMm(virtualToImage() * m_pixelsToMmXform);
  const QTransform mmToVirt(m_mmToPixelsXform * imageToVirtual());

  const QPolygonF contentPolyMm(virtToMm.map(m_innerRect));
  const std::unique_ptr<Params> params(m_settings->getPageParams(m_pageId));
  Margins hardMarginsMm(constrainHardMarginsMM(marginsMm, *params, contentPolyMm));
  if (!marginsEqual(hardMarginsMm, marginsMm)) {
    m_settings->setHardMarginsMM(m_pageId, hardMarginsMm, false);
    m_aggregateHardSizeMM = m_settings->getAggregateHardSizeMM();
    emit marginsSetLocally(hardMarginsMm);
  }

  QPolygonF polyMm(contentPolyMm);
  Utils::extendPolyRectWithMargins(polyMm, hardMarginsMm);
  const QRectF middleRect(mmToVirt.map(polyMm).boundingRect());

  const QSizeF hardSizeMm(QLineF(polyMm[0], polyMm[1]).length(), QLineF(polyMm[0], polyMm[3]).length());
  const Margins softMarginsMm(Utils::calcSoftMarginsMM(hardSizeMm, m_aggregateHardSizeMM, m_alignment,
                                                       params->contentRect(), params->contentSizeMM(),
                                                       params->pageRect()));

  Utils::extendPolyRectWithMargins(polyMm, softMarginsMm);

  const QRectF outerRect(mmToVirt.map(polyMm).boundingRect());
  updateTransformAndFixFocalPoint(
      ImagePresentation(imageToVirtual(), m_xform.resultingPreCropArea().intersected(outerRect), outerRect),
      CENTER_IF_FITS);

  m_middleRect = middleRect;
  m_outerRect = outerRect;

  updatePhysSize();

  forceInscribeGuides();
}

Margins ImageView::constrainHardMarginsMM(const Margins& marginsMm,
                                          const Params& params,
                                          const QPolygonF& contentRectMm) const {
  if (m_alignment.isNull() || (!params.isPageBoundaryEnabled() && params.contentSizeMM().isEmpty())) {
    return marginsMm;
  }

  return Utils::constrainHardMarginsMM(contentRectMm, marginsMm, m_aggregateHardSizeMM);
}

/**
 * Updates the virtual image area to be displayed by ImageViewBase,
 * optionally ensuring that this area completely fits into the view.
 *
 * \note virtualToImage() and imageToVirtual() are not affected by this.
 */
void ImageView::updatePresentationTransform(const FitMode fitMode) {
  if (fitMode == DONT_FIT) {
    updateTransformPreservingScale(
        ImagePresentation(imageToVirtual(), m_xform.resultingPreCropArea().intersected(m_outerRect), m_outerRect));
  } else {
    setZoomLevel(1.0);
    updateTransformAndFixFocalPoint(
        ImagePresentation(imageToVirtual(), m_xform.resultingPreCropArea().intersected(m_outerRect), m_outerRect),
        CENTER_IF_FITS);
  }
}

void ImageView::forceNonNegativeHardMargins(QRectF& middleRect) const {
  if (middleRect.left() > m_innerRect.left()) {
    middleRect.setLeft(m_innerRect.left());
  }
  if (middleRect.right() < m_innerRect.right()) {
    middleRect.setRight(m_innerRect.right());
  }
  if (middleRect.top() > m_innerRect.top()) {
    middleRect.setTop(m_innerRect.top());
  }
  if (middleRect.bottom() < m_innerRect.bottom()) {
    middleRect.setBottom(m_innerRect.bottom());
  }
}

/**
 * \brief Calculates margins in millimeters between m_innerRect and m_middleRect.
 */
Margins ImageView::calcHardMarginsMM() const {
  const QPointF center(m_innerRect.center());

  const QLineF topMarginLine(QPointF(center.x(), m_middleRect.top()), QPointF(center.x(), m_innerRect.top()));

  const QLineF bottomMarginLine(QPointF(center.x(), m_innerRect.bottom()), QPointF(center.x(), m_middleRect.bottom()));

  const QLineF leftMarginLine(QPointF(m_middleRect.left(), center.y()), QPointF(m_innerRect.left(), center.y()));

  const QLineF rightMarginLine(QPointF(m_innerRect.right(), center.y()), QPointF(m_middleRect.right(), center.y()));

  const QTransform virtToMm(virtualToImage() * m_pixelsToMmXform);

  Margins margins;
  margins.setTop(virtToMm.map(topMarginLine).length());
  margins.setBottom(virtToMm.map(bottomMarginLine).length());
  margins.setLeft(virtToMm.map(leftMarginLine).length());
  margins.setRight(virtToMm.map(rightMarginLine).length());
  return margins;
}  // ImageView::calcHardMarginsMM

/**
 * \brief Recalculates m_outerRect based on m_middleRect, m_aggregateHardSizeMM
 *        and m_alignment.
 */
void ImageView::recalcOuterRect() {
  const QTransform virtToMm(virtualToImage() * m_pixelsToMmXform);
  const QTransform mmToVirt(m_mmToPixelsXform * imageToVirtual());

  const std::unique_ptr<Params> params(m_settings->getPageParams(m_pageId));
  const QPolygonF contentRectMm(virtToMm.map(m_innerRect));
  const Margins hardMarginsMm(constrainHardMarginsMM(calcHardMarginsMM(), *params, contentRectMm));
  if (!marginsEqual(hardMarginsMm, calcHardMarginsMM())) {
    recalcBoxesAndFit(hardMarginsMm);
    return;
  }

  QPolygonF polyMm(virtToMm.map(m_middleRect));

  const QSizeF hardSizeMm(QLineF(polyMm[0], polyMm[1]).length(), QLineF(polyMm[0], polyMm[3]).length());
  const Margins softMarginsMm(Utils::calcSoftMarginsMM(hardSizeMm, m_aggregateHardSizeMM, m_alignment,
                                                       params->contentRect(), params->contentSizeMM(),
                                                       params->pageRect()));

  Utils::extendPolyRectWithMargins(polyMm, softMarginsMm);

  m_outerRect = mmToVirt.map(polyMm).boundingRect();
  updatePhysSize();

  forceInscribeGuides();
}

ImageView::AggregateSizeChanged ImageView::commitHardMargins(const Margins& marginsMm) {
  m_settings->setHardMarginsMM(m_pageId, marginsMm);
  emit placementWarningAcknowledged();
  m_aggregateHardSizeMM = m_settings->getAggregateHardSizeMM();

  AggregateSizeChanged changed = AGGREGATE_SIZE_UNCHANGED;
  if (m_committedAggregateHardSizeMM != m_aggregateHardSizeMM) {
    changed = AGGREGATE_SIZE_CHANGED;
  }

  m_committedAggregateHardSizeMM = m_aggregateHardSizeMM;
  return changed;
}

void ImageView::invalidateThumbnails(const AggregateSizeChanged aggSizeChanged) {
  if (aggSizeChanged == AGGREGATE_SIZE_CHANGED) {
    emit invalidateAllThumbnails();
  } else {
    emit invalidateThumbnail(m_pageId);
  }
}

void ImageView::updatePhysSize() {
  if (m_outerRect.isValid()) {
    infoProvider().setPhysSize(m_outerRect.size());
  } else {
    ImageViewBase::updatePhysSize();
  }
}

void ImageView::setupContextMenuInteraction() {
  m_setGuidePositionAction = m_contextMenu->addAction(tr("Set position"));
  m_addHorizontalGuideAction = m_contextMenu->addAction(guideActionIcon(Qt::Horizontal), tr("Add guide"));
  m_addVerticalGuideAction = m_contextMenu->addAction(guideActionIcon(Qt::Vertical), tr("Add guide"));
  m_removeAllGuidesAction = m_contextMenu->addAction(tr("Remove all guides from the project"));
  m_removeGuideUnderMouseAction = m_contextMenu->addAction(tr("Remove this guide"));
  m_addHorizontalGuideAction->setToolTip(tr("Add a horizontal alignment guide at the cursor position."));
  m_addVerticalGuideAction->setToolTip(tr("Add a vertical alignment guide at the cursor position."));
  m_removeAllGuidesAction->setToolTip(tr("Remove every alignment guide from the project."));
  m_removeGuideUnderMouseAction->setToolTip(tr("Remove the alignment guide under the cursor."));
  m_setGuidePositionAction->setToolTip(tr("Set the position of this guide precisely."));
  m_guideActionsSeparator = m_contextMenu->addSeparator();
  m_showMiddleRectAction = m_contextMenu->addAction(tr("Show hard margins rectangle"));
  m_showMiddleRectAction->setToolTip(tr("Show or hide the detected hard-margins boundary."));
  m_showMiddleRectAction->setCheckable(true);
  m_showMiddleRectAction->setChecked(m_settings->isShowingMiddleRectEnabled());

  connect(m_addHorizontalGuideAction, &QAction::triggered,
          [this]() { addHorizontalGuide(widgetToGuideCs().map(m_lastContextMenuPos).y()); });
  connect(m_addVerticalGuideAction, &QAction::triggered,
          [this]() { addVerticalGuide(widgetToGuideCs().map(m_lastContextMenuPos).x()); });
  connect(m_removeAllGuidesAction, &QAction::triggered, std::bind(&ImageView::removeAllGuides, this));
  connect(m_removeGuideUnderMouseAction, &QAction::triggered, [this]() { removeGuide(m_guideUnderMouse); });
  connect(m_setGuidePositionAction, &QAction::triggered, [this]() { setGuidePosition(m_guideUnderMouse); });
  connect(m_showMiddleRectAction, &QAction::toggled, [this](bool checked) {
    if (!m_alignment.isNull() && !m_nullContentRect) {
      enableMiddleRectInteraction(checked);
      m_settings->enableShowingMiddleRect(checked);
    }
  });
}

void ImageView::onContextMenuEvent(QContextMenuEvent* event, InteractionState& interaction) {
  if (interaction.captured()) {
    // No context menus during resizing.
    return;
  }

  const QPointF eventPos = QPointF(0.5, 0.5) + event->pos();
  m_lastContextMenuPos = eventPos;
  const QPointF guidePos(widgetToGuideCs().map(eventPos));
  const bool hasGuideArea = !m_outerRect.isEmpty();
  m_addHorizontalGuideAction->setEnabled(!m_alignment.isNull() && hasGuideArea
                                         && std::abs(guidePos.y()) <= m_outerRect.height() / 2.0);
  m_addVerticalGuideAction->setEnabled(!m_alignment.isNull() && hasGuideArea
                                       && std::abs(guidePos.x()) <= m_outerRect.width() / 2.0);

  m_guideUnderMouse = m_alignment.isNull() ? -1 : getGuideUnderMouse(eventPos, interaction);
  m_removeAllGuidesAction->setEnabled(!m_alignment.isNull());
  m_removeGuideUnderMouseAction->setEnabled(!m_alignment.isNull());
  m_showMiddleRectAction->setEnabled(!m_alignment.isNull());
  if (m_guideUnderMouse == -1) {
    m_removeAllGuidesAction->setVisible(!m_guides.empty());
    m_removeGuideUnderMouseAction->setVisible(false);
    m_setGuidePositionAction->setVisible(false);
    m_guideActionsSeparator->setVisible(!m_nullContentRect);
    m_showMiddleRectAction->setVisible(!m_nullContentRect);
  } else {
    m_removeAllGuidesAction->setVisible(false);
    m_removeGuideUnderMouseAction->setVisible(true);
    m_setGuidePositionAction->setVisible(true);
    m_guideActionsSeparator->setVisible(false);
    m_showMiddleRectAction->setVisible(false);
  }

  m_contextMenu->popup(event->globalPos());
}

void ImageView::setupGuides() {
  if (m_settings->guides().empty()) {
    return;
  }

  m_settings->setGuidesInitialized(true);
  for (const Guide& guide : m_settings->guides()) {
    m_guides[m_guidesFreeIndex] = m_mmToPixelsXform.map(guide);
    setupGuideInteraction(m_guidesFreeIndex++);
  }
}

void ImageView::addDefaultGuidesIfNeeded() {
  if (m_alignment.isNull() || m_settings->guidesInitialized() || !m_settings->guides().empty()) {
    return;
  }

  m_settings->setGuidesInitialized(true);
  const QPointF pageCenter(m_xform.resultingPreCropArea().boundingRect().center());
  const QPointF guideCenter(pageCenter - m_outerRect.center());
  addHorizontalGuide(guideCenter.y());
  addVerticalGuide(guideCenter.x());
}

void ImageView::setGuidePosition(const int index) {
  const auto guideIt = m_guides.find(index);
  if (guideIt == m_guides.end()) {
    return;
  }

  const Guide& guide = guideIt->second;
  const bool horizontalGuide = guide.getOrientation() == Qt::Horizontal;
  const double extent = horizontalGuide ? m_outerRect.height() : m_outerRect.width();
  if (extent <= 0.0) {
    return;
  }

  const Units units = UnitsProvider::getInstance().getUnits();
  const Dpi& dpi = m_xform.origDpi();
  const auto pixelsToUnits = [this, horizontalGuide, &dpi](const double pixels) {
    const QPointF pixelVector = horizontalGuide ? QPointF(0.0, pixels) : QPointF(pixels, 0.0);
    const QPointF mmVector = m_pixelsToMmXform.map(pixelVector) - m_pixelsToMmXform.map(QPointF());
    double horizontal = mmVector.x();
    double vertical = mmVector.y();
    UnitsProvider::getInstance().convertFrom(horizontal, vertical, MILLIMETRES, dpi);
    return std::abs(horizontalGuide ? vertical : horizontal);
  };
  const auto unitsToPixels = [this, horizontalGuide, &dpi](const double value) {
    double horizontal = horizontalGuide ? 0.0 : value;
    double vertical = horizontalGuide ? value : 0.0;
    UnitsProvider::getInstance().convertTo(horizontal, vertical, MILLIMETRES, dpi);
    const QPointF mmVector(horizontal, vertical);
    const QPointF pixelVector = m_mmToPixelsXform.map(mmVector) - m_mmToPixelsXform.map(QPointF());
    return std::abs(horizontalGuide ? pixelVector.y() : pixelVector.x());
  };

  QDialog dialog(this);
  dialog.setObjectName(QStringLiteral("setGuidePositionDialog"));
  dialog.setWindowTitle(tr("Set guide position"));

  auto* sideCombo = new QComboBox(&dialog);
  sideCombo->setObjectName(QStringLiteral("guidePositionSideCombo"));
  sideCombo->addItem(horizontalGuide ? tr("Top") : tr("Left"), true);
  sideCombo->addItem(horizontalGuide ? tr("Bottom") : tr("Right"), false);

  const double halfExtent = extent / 2.0;
  const double firstDistance = halfExtent + guide.getPosition();
  const double secondDistance = extent - firstDistance;
  const QString firstSide = horizontalGuide ? tr("Top") : tr("Left");
  const QString secondSide = horizontalGuide ? tr("Bottom") : tr("Right");
  const auto currentSideText = [&](const QString& side, const double distance) {
    return tr("%1: %2 %3 (%4%)")
        .arg(side, QLocale().toString(pixelsToUnits(distance), 'f', 2), unitsToLocalizedString(units),
             QLocale().toString(distance / extent * 100.0, 'f', 2));
  };
  auto* currentPositionLabel = new QLabel(&dialog);
  currentPositionLabel->setObjectName(QStringLiteral("guidePositionCurrentValues"));
  currentPositionLabel->setWordWrap(false);
  currentPositionLabel->setText(currentSideText(firstSide, firstDistance) + QLatin1Char('\n')
                                + currentSideText(secondSide, secondDistance));

  auto* unitsCombo = new QComboBox(&dialog);
  unitsCombo->setObjectName(QStringLiteral("guidePositionUnitsCombo"));
  unitsCombo->addItem(tr("Units (%1)").arg(unitsToLocalizedString(units)), false);
  unitsCombo->addItem(tr("Percent (%)"), true);

  auto* valueSpinBox = new QDoubleSpinBox(&dialog);
  valueSpinBox->setObjectName(QStringLiteral("guidePositionSpinBox"));
  valueSpinBox->setDecimals(3);
  valueSpinBox->setSingleStep(0.1);

  QFormLayout* formLayout = new QFormLayout(&dialog);
  formLayout->addRow(tr("Current position:"), currentPositionLabel);
  formLayout->addRow(tr("Measure from:"), sideCombo);
  formLayout->addRow(tr("Value type:"), unitsCombo);
  formLayout->addRow(tr("Distance:"), valueSpinBox);

  auto* buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  formLayout->addRow(buttonBox);
  connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

  sideCombo->setCurrentIndex(firstDistance <= halfExtent ? 0 : 1);
  const auto updateValue = [&, this]() {
    const bool fromFirstSide = sideCombo->currentData().toBool();
    const double currentDistance = fromFirstSide ? firstDistance : extent - firstDistance;
    const bool usePercent = unitsCombo->currentData().toBool();
    const double maxValue = usePercent ? 100.0 : pixelsToUnits(extent);
    valueSpinBox->setRange(0.0, maxValue);
    valueSpinBox->setSuffix(usePercent ? QStringLiteral(" %") : QStringLiteral(" ") + unitsToLocalizedString(units));
    valueSpinBox->setValue(usePercent ? currentDistance / extent * 100.0 : pixelsToUnits(currentDistance));
  };
  connect(sideCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, updateValue);
  connect(unitsCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, updateValue);
  updateValue();

  if (dialog.exec() != QDialog::Accepted) {
    return;
  }

  const double distance = unitsCombo->currentData().toBool() ? valueSpinBox->value() / 100.0 * extent
                                                             : unitsToPixels(valueSpinBox->value());
  const bool fromFirstSide = sideCombo->currentData().toBool();
  guideIt->second.setPosition(fromFirstSide ? distance - halfExtent : halfExtent - distance);
  update();
  syncGuidesSettings();
}

void ImageView::addHorizontalGuide(double y) {
  if (m_alignment.isNull()) {
    return;
  }

  m_guides[m_guidesFreeIndex] = Guide(Qt::Horizontal, y);
  setupGuideInteraction(m_guidesFreeIndex++);

  update();
  syncGuidesSettings();
}

void ImageView::addVerticalGuide(double x) {
  if (m_alignment.isNull()) {
    return;
  }

  m_guides[m_guidesFreeIndex] = Guide(Qt::Vertical, x);
  setupGuideInteraction(m_guidesFreeIndex++);

  update();
  syncGuidesSettings();
}

void ImageView::removeAllGuides() {
  if (m_alignment.isNull()) {
    return;
  }

  m_draggableGuideHandlers.clear();
  m_draggableGuides.clear();

  m_guides.clear();
  m_guidesFreeIndex = 0;

  update();
  syncGuidesSettings();
}

void ImageView::removeGuide(const int index) {
  if (m_alignment.isNull()) {
    return;
  }
  if (m_guides.find(index) == m_guides.end()) {
    return;
  }

  m_draggableGuideHandlers.erase(index);
  m_draggableGuides.erase(index);

  m_guides.erase(index);

  update();
  syncGuidesSettings();
}

QTransform ImageView::widgetToGuideCs() const {
  QTransform xform(widgetToVirtual());
  xform *= QTransform().translate(-m_outerRect.center().x(), -m_outerRect.center().y());
  return xform;
}

QTransform ImageView::guideToWidgetCs() const {
  return widgetToGuideCs().inverted();
}

void ImageView::syncGuidesSettings() {
  m_settings->guides().clear();
  for (const auto& idxAndGuide : m_guides) {
    m_settings->guides().emplace_back(m_pixelsToMmXform.map(idxAndGuide.second));
  }
}

void ImageView::setupGuideInteraction(const int index) {
  m_draggableGuides[index].setProximityPriority(1);
  m_draggableGuides[index].setPositionCallback(std::bind(&ImageView::guidePosition, this, index));
  m_draggableGuides[index].setMoveRequestCallback(
      std::bind(&ImageView::guideMoveRequest, this, index, std::placeholders::_1));
  m_draggableGuides[index].setDragFinishedCallback(std::bind(&ImageView::guideDragFinished, this));

  const Qt::CursorShape cursorShape
      = (m_guides[index].getOrientation() == Qt::Horizontal) ? Qt::SplitVCursor : Qt::SplitHCursor;
  m_draggableGuideHandlers[index].setObject(&m_draggableGuides[index]);
  m_draggableGuideHandlers[index].setProximityCursor(cursorShape);
  m_draggableGuideHandlers[index].setInteractionCursor(cursorShape);
  m_draggableGuideHandlers[index].setProximityStatusTip(tr("Drag the guide."));
  m_draggableGuideHandlers[index].setKeyboardModifiers({Qt::ControlModifier | Qt::AltModifier});

  if (!m_alignment.isNull()) {
    makeLastFollower(m_draggableGuideHandlers[index]);
  }
}

QLineF ImageView::guidePosition(const int index) const {
  return widgetGuideLine(index);
}

void ImageView::guideMoveRequest(const int index, QLineF line) {
  const QRectF validArea(virtualToWidget().mapRect(m_outerRect));

  // Limit movement.
  if (m_guides[index].getOrientation() == Qt::Horizontal) {
    const double linePos = line.y1();
    const double top = validArea.top() - linePos;
    const double bottom = linePos - validArea.bottom();
    if (top > 0.0) {
      line.translate(0.0, top);
    } else if (bottom > 0.0) {
      line.translate(0.0, -bottom);
    }
  } else {
    const double linePos = line.x1();
    const double left = validArea.left() - linePos;
    const double right = linePos - validArea.right();
    if (left > 0.0) {
      line.translate(left, 0.0);
    } else if (right > 0.0) {
      line.translate(-right, 0.0);
    }
  }

  m_guides[index] = widgetToGuideCs().map(line);
  m_guideDragCursorPos = viewport()->mapFromGlobal(QCursor::pos());
  updateGuideMeasurement(index);
  update();
}

void ImageView::guideDragFinished() {
  m_guideMeasurementText.clear();
  update();
  syncGuidesSettings();
}

void ImageView::updateGuideMeasurement(const int index) {
  const Guide& guide = m_guides.at(index);
  const bool horizontalGuide = guide.getOrientation() == Qt::Horizontal;
  const double extent = horizontalGuide ? m_outerRect.height() : m_outerRect.width();
  if (extent <= 0.0) {
    m_guideMeasurementText.clear();
    return;
  }

  const double halfExtent = extent / 2.0;
  const double firstDistance = halfExtent + guide.getPosition();
  const double secondDistance = halfExtent - guide.getPosition();
  const Units units = UnitsProvider::getInstance().getUnits();
  const auto formatDistance = [this, horizontalGuide, units](const double distance) {
    const QPointF millimetres
        = m_pixelsToMmXform.map(horizontalGuide ? QPointF(0.0, distance) : QPointF(distance, 0.0));
    double horizontal = millimetres.x();
    double vertical = millimetres.y();
    UnitsProvider::getInstance().convertFrom(horizontal, vertical, MILLIMETRES, m_xform.origDpi());
    const double value = horizontalGuide ? vertical : horizontal;
    return QStringLiteral("%1 %2").arg(QLocale().toString(value, 'f', 2), unitsToLocalizedString(units));
  };
  const QString firstPercent = QLocale().toString(firstDistance / extent * 100.0, 'f', 2);
  const QString secondPercent = QLocale().toString(secondDistance / extent * 100.0, 'f', 2);
  if (horizontalGuide) {
    m_guideMeasurementText
        = tr("Top: %1 (%2%)\nBottom: %3 (%4%)")
              .arg(formatDistance(firstDistance), firstPercent, formatDistance(secondDistance), secondPercent);
  } else {
    m_guideMeasurementText
        = tr("Left: %1 (%2%)\nRight: %3 (%4%)")
              .arg(formatDistance(firstDistance), firstPercent, formatDistance(secondDistance), secondPercent);
  }
}

void ImageView::drawGuideMeasurement(QPainter& painter) const {
  if (m_guideMeasurementText.isEmpty()) {
    return;
  }

  const QFont font(QToolTip::font());
  const QFontMetrics fontMetrics(font);
  const QStringList lines(m_guideMeasurementText.split(QLatin1Char('\n')));
  int textWidth = 0;
  for (const QString& line : lines) {
    textWidth = qMax(textWidth, fontMetrics.horizontalAdvance(line));
  }

  constexpr int kMargin = 5;
  constexpr int kBorder = 1;
  const QSize labelSize(textWidth + 2 * kMargin + 2 * kBorder,
                        lines.size() * fontMetrics.height() + 2 * kMargin + 2 * kBorder);
  const QRect bounds(viewport()->rect());
  QPoint labelPos = m_guideDragCursorPos + QPoint(14, 14);
  if (labelPos.x() + labelSize.width() > bounds.right() + 1) {
    labelPos.rx() = m_guideDragCursorPos.x() - labelSize.width() - 14;
  }
  if (labelPos.y() + labelSize.height() > bounds.bottom() + 1) {
    labelPos.ry() = m_guideDragCursorPos.y() - labelSize.height() - 14;
  }
  const int maxX = qMax(bounds.left(), bounds.right() - labelSize.width() + 1);
  const int maxY = qMax(bounds.top(), bounds.bottom() - labelSize.height() + 1);
  labelPos.setX(qBound(bounds.left(), labelPos.x(), maxX));
  labelPos.setY(qBound(bounds.top(), labelPos.y(), maxY));

  painter.save();
  painter.setWorldTransform(QTransform());
  painter.setFont(font);
  painter.setPen(QToolTip::palette().color(QPalette::Mid));
  painter.setBrush(QToolTip::palette().color(QPalette::ToolTipBase));
  const QRect labelRect(labelPos, labelSize);
  painter.drawRect(labelRect.adjusted(0, 0, -1, -1));
  painter.setPen(QToolTip::palette().color(QPalette::ToolTipText));
  for (int index = 0; index < lines.size(); ++index) {
    const QRect textRect(labelRect.left() + kMargin + kBorder,
                         labelRect.top() + kMargin + kBorder + index * fontMetrics.height(), textWidth,
                         fontMetrics.height());
    painter.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, lines.at(index));
  }
  painter.restore();
}

void ImageView::drawCommonSizeLabel(QPainter& painter) const {
  const QLocale locale;
  const auto formatMillimetres = [&locale](const double value) {
    QString formatted(locale.toString(value, 'f', 1));
    if (formatted.size() >= 2 && formatted.at(formatted.size() - 2) == locale.decimalPoint()
        && formatted.endsWith(QLatin1Char('0'))) {
      formatted.chop(2);
    }
    return formatted;
  };

  const QString dimensions
      = tr("%1 × %2 mm")
            .arg(formatMillimetres(m_aggregateHardSizeMM.width()), formatMillimetres(m_aggregateHardSizeMM.height()));
  const QString presetName(page_sizes::matchingName(m_aggregateHardSizeMM));
  const QString text(presetName.isEmpty() ? dimensions : tr("%1 - %2").arg(presetName, dimensions));

  const QFont font(QToolTip::font());
  const QFontMetrics fontMetrics(font);
  constexpr int padding = 4;
  const QSize labelSize(fontMetrics.horizontalAdvance(text) + 2 * padding, fontMetrics.height() + 2 * padding);
  const QRect bounds(viewport()->rect());
  if (bounds.isEmpty()) {
    return;
  }

  const QRectF frameRect(virtualToWidget().mapRect(m_outerRect));
  QRect labelRect;
  const auto tryPosition = [&](const int x, const int y) {
    const QRect candidate(QPoint(x, y), labelSize);
    if (!bounds.contains(candidate)) {
      return false;
    }
    labelRect = candidate;
    return true;
  };
  const int frameLeft = qFloor(frameRect.left());
  const int frameTop = qFloor(frameRect.top());
  const int frameRight = qCeil(frameRect.right());
  const int frameBottom = qCeil(frameRect.bottom());
  if (labelSize.width() > bounds.width() || labelSize.height() > bounds.height()) {
    return;
  }
  const int maxX = bounds.right() - labelSize.width() + 1;
  const int maxY = bounds.bottom() - labelSize.height() + 1;
  const int centeredX = qBound(bounds.left(), qRound(frameRect.center().x() - labelSize.width() / 2.0), maxX);
  const int centeredY = qBound(bounds.top(), qRound(frameRect.center().y() - labelSize.height() / 2.0), maxY);
  if (!tryPosition(frameRight - labelSize.width() + 1, frameTop - labelSize.height() - padding)
      && !tryPosition(frameRight + padding, frameTop) && !tryPosition(frameRight + padding, centeredY)
      && !tryPosition(centeredX, frameTop - labelSize.height() - padding)
      && !tryPosition(frameLeft - labelSize.width() - padding, frameTop)
      && !tryPosition(frameLeft - labelSize.width() - padding, centeredY)
      && !tryPosition(frameRight - labelSize.width() + 1, frameBottom + padding)
      && !tryPosition(centeredX, frameBottom + padding)) {
    return;
  }

  painter.save();
  painter.setWorldTransform(QTransform());
  painter.setFont(font);
  painter.setPen(Qt::NoPen);
  QColor background(QToolTip::palette().color(QPalette::ToolTipBase));
  background.setAlpha(220);
  painter.setBrush(background);
  painter.drawRect(labelRect);
  painter.setPen(QToolTip::palette().color(QPalette::ToolTipText));
  painter.drawText(labelRect.adjusted(padding, 0, -padding, 0), Qt::AlignCenter, text);
  painter.restore();
}

QLineF ImageView::widgetGuideLine(const int index) const {
  const QRectF widgetRect(viewport()->rect());
  const Guide& guide = m_guides.at(index);
  QLineF guideLine = guideToWidgetCs().map(guide);
  if (guide.getOrientation() == Qt::Horizontal) {
    guideLine = QLineF(widgetRect.left(), guideLine.y1(), widgetRect.right(), guideLine.y2());
  } else {
    guideLine = QLineF(guideLine.x1(), widgetRect.top(), guideLine.x2(), widgetRect.bottom());
  }
  return guideLine;
}

int ImageView::getGuideUnderMouse(const QPointF& screenMousePos, const InteractionState& state) const {
  for (const auto& idxAndGuide : m_guides) {
    const QLineF guide(widgetGuideLine(idxAndGuide.first));
    if (Proximity::pointAndLineSegment(screenMousePos, guide) <= state.proximityThreshold()) {
      return idxAndGuide.first;
    }
  }
  return -1;
}

void ImageView::enableGuidesInteraction(const bool state) {
  if (state) {
    for (auto& idxAndGuideHandler : m_draggableGuideHandlers) {
      makeLastFollower(idxAndGuideHandler.second);
    }
  } else {
    for (auto& idxAndGuideHandler : m_draggableGuideHandlers) {
      idxAndGuideHandler.second.unlink();
    }
  }
}

void ImageView::forceInscribeGuides() {
  if (m_alignment.isNull()) {
    return;
  }

  bool needSync = false;
  for (const auto& idxAndGuide : m_guides) {
    const Guide& guide = idxAndGuide.second;
    const double pos = guide.getPosition();
    if (guide.getOrientation() == Qt::Vertical) {
      if (std::abs(pos) > (m_outerRect.width() / 2)) {
        m_guides[idxAndGuide.first].setPosition(std::copysign(m_outerRect.width() / 2, pos));
        needSync = true;
      }
    } else {
      if (std::abs(pos) > (m_outerRect.height() / 2)) {
        m_guides[idxAndGuide.first].setPosition(std::copysign(m_outerRect.height() / 2, pos));
        needSync = true;
      }
    }
  }

  if (needSync) {
    syncGuidesSettings();
  }
}

void ImageView::innerRectMoveRequest(const QPointF& mousePos, const Qt::KeyboardModifiers mask) {
  QPointF delta(mousePos - m_beforeResizing.mousePos);
  if (mask == m_innerRectVerticalDragModifier) {
    delta.setX(0);
  } else if (mask == m_innerRectHorizontalDragModifier) {
    delta.setY(0);
  }

  QRectF widgetRect(m_beforeResizing.middleWidgetRect);
  widgetRect.translate(-delta);
  m_middleRect = m_beforeResizing.widgetToVirt.mapRect(widgetRect);
  forceNonNegativeHardMargins(m_middleRect);

  // Updating the focal point is what makes the image move
  // as we drag an inner edge.
  QPointF fp(m_beforeResizing.focalPoint);
  fp += delta;
  setWidgetFocalPoint(fp);

  recalcOuterRect();

  updatePresentationTransform(DONT_FIT);

  emit marginsSetLocally(calcHardMarginsMM());
}

Proximity ImageView::rectProximity(const QRectF& box, const QPointF& mousePos) const {
  double value = virtualToWidget().mapRect(box).contains(mousePos) ? 0 : std::numeric_limits<double>::max();
  return Proximity::fromSqDist(value);
}

void ImageView::onMouseDoubleClickEvent(QMouseEvent* event, InteractionState& interaction) {
  if (event->button() == Qt::LeftButton) {
    if (!m_alignment.isNull() && !m_guides.empty()) {
      attachContentToNearestGuide(QPointF(0.5, 0.5) + event->pos(), event->modifiers());
    }
  }
}

void ImageView::attachContentToNearestGuide(const QPointF& pos, const Qt::KeyboardModifiers mask) {
  const QTransform widgetToContentImage(widgetToImage() * m_contentMask.originalToContentXform());
  const QTransform contentImageToVirtual(m_contentMask.contentToOriginalXform() * imageToVirtual());

  const QPointF contentPos = widgetToContentImage.map(pos);
  QRect findingArea((contentPos - QPointF(15, 15)).toPoint(), QSize(30, 30));
  QRect foundArea = m_contentMask.findContentInArea(findingArea);
  if (foundArea.isEmpty()) {
    return;
  }

  const QRectF foundAreaInVirtual = contentImageToVirtual.mapRect(QRectF(foundArea)).intersected(m_innerRect);
  if (foundAreaInVirtual.isEmpty()) {
    return;
  }

  QPointF delta;
  {
    const bool onlyHorizontalDirection = (mask == m_innerRectHorizontalDragModifier);
    const bool onlyVerticalDirection = (mask == m_innerRectVerticalDragModifier);
    const bool bothDirections = (mask == (m_innerRectVerticalDragModifier | m_innerRectHorizontalDragModifier));

    double minDistX = std::numeric_limits<int>::max();
    double minDistY = std::numeric_limits<int>::max();
    for (const auto& idxAndGuide : m_guides) {
      const Guide& guide = idxAndGuide.second;
      if (guide.getOrientation() == Qt::Vertical) {
        if (onlyVerticalDirection) {
          continue;
        }

        const double guidePosInVirtual = guide.getPosition() + m_outerRect.center().x();
        const double diffLeft = guidePosInVirtual - foundAreaInVirtual.left();
        const double diffRight = guidePosInVirtual - foundAreaInVirtual.right();
        const double diff = std::abs(diffLeft) <= std::abs(diffRight) ? diffLeft : diffRight;
        const double dist = std::abs(diff);
        const double minDist = (bothDirections) ? minDistX : std::min(minDistX, minDistY);
        if (dist < minDist) {
          minDistX = dist;
          delta.setX(diff);
          if (!bothDirections) {
            delta.setY(0.0);
          }
        }
      } else {
        if (onlyHorizontalDirection) {
          continue;
        }

        const double guidePosInVirtual = guide.getPosition() + m_outerRect.center().y();
        const double diffTop = guidePosInVirtual - foundAreaInVirtual.top();
        const double diffBottom = guidePosInVirtual - foundAreaInVirtual.bottom();
        const double diff = std::abs(diffTop) <= std::abs(diffBottom) ? diffTop : diffBottom;
        const double dist = std::abs(diff);
        const double minDist = (bothDirections) ? minDistY : std::min(minDistX, minDistY);
        if (dist < minDist) {
          minDistY = dist;
          delta.setY(diff);
          if (!bothDirections) {
            delta.setX(0.0);
          }
        }
      }
    }
  }
  if (delta.isNull()) {
    return;
  }

  {
    QRectF correctedMiddleRect = m_middleRect;
    correctedMiddleRect.translate(-delta);
    correctedMiddleRect |= m_innerRect;

    {
      // Correct the delta in case of the middle rect size changed.
      // It means that the center is shifted resulting
      // the guide will change its position, so we need an extra addition to delta.
      const double xCorrection
          = std::copysign(std::max(0.0, correctedMiddleRect.width() - m_middleRect.width()), delta.x());
      const double yCorrection
          = std::copysign(std::max(0.0, correctedMiddleRect.height() - m_middleRect.height()), delta.y());
      delta.setX(delta.x() + xCorrection);
      delta.setY(delta.y() + yCorrection);

      correctedMiddleRect.translate(-xCorrection, -yCorrection);
      correctedMiddleRect |= m_innerRect;
    }

    {
      // Restrict the delta value in order not to be out of the outer rect.
      const double xCorrection
          = std::copysign(std::max(0.0, correctedMiddleRect.width() - m_outerRect.width()), delta.x());
      const double yCorrection
          = std::copysign(std::max(0.0, correctedMiddleRect.height() - m_outerRect.height()), delta.y());
      delta.setX(delta.x() - xCorrection);
      delta.setY(delta.y() - yCorrection);
    }
  }

  // Move the page content.
  dragInitiated(virtualToWidget().map(QPointF(0, 0)));
  innerRectMoveRequest(virtualToWidget().map(delta));
  dragFinished();
}

void ImageView::enableMiddleRectInteraction(const bool state) {
  bool internalState = m_middleCornerHandlers[0].is_linked();
  if (state == internalState) {
    // Don't enable or disable the interaction if that's already done.
    return;
  }

  if (state) {
    for (int i = 0; i < 4; ++i) {
      makeLastFollower(m_middleCornerHandlers[i]);
      makeLastFollower(m_middleEdgeHandlers[i]);
    }
  } else {
    for (int i = 0; i < 4; ++i) {
      m_middleCornerHandlers[i].unlink();
      m_middleEdgeHandlers[i].unlink();
    }
  }

  update();
}

bool ImageView::isShowingMiddleRectEnabled() const {
  return (!m_nullContentRect && m_settings->isShowingMiddleRectEnabled()) || m_alignment.isNull();
}
}  // namespace page_layout
