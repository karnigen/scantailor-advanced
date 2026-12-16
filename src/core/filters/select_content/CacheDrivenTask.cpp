// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "CacheDrivenTask.h"

#include <core/ApplicationSettings.h>

#include <iostream>
#include <utility>

#include "IncompleteThumbnail.h"
#include "PageInfo.h"
#include "Settings.h"
#include "Thumbnail.h"
#include "core/AbstractFilterDataCollector.h"
#include "core/ContentBoxCollector.h"
#include "core/FilterStatusCollector.h"
#include "core/ThumbnailCollector.h"
#include "filters/page_layout/CacheDrivenTask.h"

namespace select_content {
CacheDrivenTask::CacheDrivenTask(std::shared_ptr<Settings> settings,
                                 std::shared_ptr<page_layout::CacheDrivenTask> nextTask)
    : m_settings(std::move(settings)), m_nextTask(std::move(nextTask)) {}

CacheDrivenTask::~CacheDrivenTask() = default;

void CacheDrivenTask::process(const PageInfo& pageInfo,
                              AbstractFilterDataCollector* collector,
                              const ImageTransformation& xform) {
  std::unique_ptr<Params> params(m_settings->getPageParams(pageInfo.id()));
  const Dependencies deps = (params) ? Dependencies(xform.resultingPreCropArea(), params->contentDetectionMode(),
                                                    params->pageDetectionMode(), params->isFineTuningEnabled())
                                     : Dependencies(xform.resultingPreCropArea());

  const bool ready = params && deps.compatibleWith(params->dependencies());
  recordFilterStatus(collector, FilterStatusCollector::Stage::SelectContent, pageInfo.id(),
                     ready ? FilterStatusCollector::Level::Ready : FilterStatusCollector::Level::Attention,
                     ready ? QString() : filterStatusText("Content selection is missing or stale."), !ready);

  if (!ready) {
    if (auto* thumbCol = dynamic_cast<ThumbnailCollector*>(collector)) {
      thumbCol->processThumbnail(std::unique_ptr<QGraphicsItem>(new IncompleteThumbnail(
          thumbCol->thumbnailCache(), thumbCol->maxLogicalThumbSize(), pageInfo.imageId(), xform)));
    }
    return;
  }

  const bool pageRectEnabled = params->pageDetectionMode() != MODE_DISABLED;
  const QRectF contentRect
      = pageRectEnabled ? params->contentRect().intersected(params->pageRect()) : params->contentRect();
  if (auto* col = dynamic_cast<ContentBoxCollector*>(collector)) {
    col->process(xform, params->pageRect(), contentRect, pageRectEnabled);
  }

  if (m_nextTask) {
    m_nextTask->process(pageInfo, collector, xform, params->pageRect(), contentRect, pageRectEnabled);
    return;
  }

  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const double deviationCoef = settings.getSelectContentDeviationCoef();
  const double deviationThreshold = settings.getSelectContentDeviationThreshold();

  if (auto* thumbCol = dynamic_cast<ThumbnailCollector*>(collector)) {
    thumbCol->processThumbnail(std::unique_ptr<QGraphicsItem>(new Thumbnail(
        thumbCol->thumbnailCache(), thumbCol->maxLogicalThumbSize(), pageInfo.imageId(), xform, contentRect,
        params->pageRect(), pageRectEnabled,
        m_settings->deviationProvider().isDeviant(pageInfo.id(), deviationCoef, deviationThreshold, true))));
  }
}  // CacheDrivenTask::process
}  // namespace select_content