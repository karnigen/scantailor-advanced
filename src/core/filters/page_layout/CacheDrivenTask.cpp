// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "CacheDrivenTask.h"

#include <core/ApplicationSettings.h>

#include <utility>

#include "IncompleteThumbnail.h"
#include "PageInfo.h"
#include "Params.h"
#include "Settings.h"
#include "Thumbnail.h"
#include "Utils.h"
#include "core/AbstractFilterDataCollector.h"
#include "core/FilterStatusCollector.h"
#include "core/ThumbnailCollector.h"
#include "filters/dewarp/Filter.h"
#include "filters/page_number/Settings.h"

namespace page_layout {
CacheDrivenTask::CacheDrivenTask(std::shared_ptr<dewarp::CacheDrivenTask> nextTask,
                                 std::shared_ptr<Settings> settings,
                                 const bool highlightMarginDeviation,
                                 std::shared_ptr<page_number::Settings> pageNumberSettings,
                                 std::vector<PageId> orderedPageIds)
    : m_nextTask(std::move(nextTask)),
      m_settings(std::move(settings)),
      m_highlightMarginDeviation(highlightMarginDeviation),
      m_pageNumberSettings(std::move(pageNumberSettings)),
      m_orderedPageIds(std::move(orderedPageIds)) {}

CacheDrivenTask::~CacheDrivenTask() = default;

page_number::ThumbnailNumber CacheDrivenTask::thumbnailNumber(const PageId& pageId) const {
  if (!m_pageNumberSettings) {
    return {};
  }

  std::lock_guard<std::mutex> locker(m_thumbnailNumbersMutex);
  const std::uint64_t revision = m_pageNumberSettings->thumbnailRevision();
  if (revision != m_thumbnailNumbersRevision) {
    m_thumbnailNumbers = m_pageNumberSettings->thumbnailNumbers(m_orderedPageIds);
    m_thumbnailNumbersRevision = revision;
  }
  const auto it = m_thumbnailNumbers.find(pageId);
  return it == m_thumbnailNumbers.end() ? page_number::ThumbnailNumber() : it->second;
}

void CacheDrivenTask::process(const PageInfo& pageInfo,
                              AbstractFilterDataCollector* collector,
                              const ImageTransformation& xform,
                              const QRectF& pageRect,
                              const QRectF& contentRect,
                              const bool pageBoundaryEnabled) {
  const std::unique_ptr<Params> params(m_settings->getPageParams(pageInfo.id()));
  const bool ready = params && params->contentSizeMM().isValid();
  const bool placementWarning = ready && params->hasPlacementWarning();
  recordFilterStatus(
      collector, FilterStatusCollector::Stage::Margins, pageInfo.id(),
      ready && !placementWarning ? FilterStatusCollector::Level::Ready : FilterStatusCollector::Level::Attention,
      !ready             ? filterStatusText("Margins are not ready for output.")
      : placementWarning ? filterStatusText("The previous content position could not be preserved. Check the margins.")
                         : QString(),
      !ready);

  if (!params || (params->contentSizeMM().isEmpty() && !contentRect.isEmpty())) {
    if (auto* thumbCol = dynamic_cast<ThumbnailCollector*>(collector)) {
      thumbCol->processThumbnail(std::unique_ptr<QGraphicsItem>(new IncompleteThumbnail(
          thumbCol->thumbnailCache(), thumbCol->maxLogicalThumbSize(), pageInfo.imageId(), xform)));
    }
    return;
  }

  const QSizeF pageBoundarySizeMM = pageBoundaryEnabled ? Utils::calcRectSizeMM(xform, pageRect) : QSizeF();
  const Params newParams(params->hardMarginsMM(), pageRect, contentRect, params->contentSizeMM(), params->alignment(),
                         params->isAutoMarginsEnabled(), pageBoundaryEnabled, pageBoundarySizeMM);

  const QRectF adaptedContentRect(Utils::adaptContentRect(xform, contentRect));
  const QPolygonF contentRectPhys(xform.transformBack().map(adaptedContentRect));
  const QPolygonF pageRectPhys(
      Utils::calcPageRectPhys(xform, contentRectPhys, newParams, m_settings->getAggregateHardSizeMM()));

  ImageTransformation newXform(xform);
  newXform.setPostCropArea(Utils::shiftToRoundedOrigin(newXform.transform().map(pageRectPhys)));

  if (m_nextTask) {
    m_nextTask->process(pageInfo, collector, newXform, contentRectPhys);
    return;
  }

  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const double deviationCoef = settings.getMarginsDeviationCoef();
  const double deviationThreshold = settings.getMarginsDeviationThreshold();

  if (auto* thumbCol = dynamic_cast<ThumbnailCollector*>(collector)) {
    const page_number::ThumbnailNumber pageNumber = thumbnailNumber(pageInfo.id());
    thumbCol->processThumbnail(std::unique_ptr<QGraphicsItem>(new Thumbnail(
        thumbCol->thumbnailCache(), thumbCol->maxLogicalThumbSize(), pageInfo.imageId(), newParams, newXform,
        contentRectPhys,
        m_highlightMarginDeviation
            && m_settings->deviationProvider().isDeviant(pageInfo.id(), deviationCoef, deviationThreshold),
        pageNumber)));
  }
}
}  // namespace page_layout