// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "CacheDrivenTask.h"

#include <core/ApplicationSettings.h>

#include <utility>

#include "AbstractFilterDataCollector.h"
#include "IncompleteThumbnail.h"
#include "PageInfo.h"
#include "Settings.h"
#include "Thumbnail.h"
#include "ThumbnailCollector.h"
#include "core/FilterStatusCollector.h"
#include "filters/select_content/CacheDrivenTask.h"

namespace deskew {
CacheDrivenTask::CacheDrivenTask(std::shared_ptr<Settings> settings,
                                 std::shared_ptr<select_content::CacheDrivenTask> nextTask)
    : m_nextTask(std::move(nextTask)), m_settings(std::move(settings)) {}

CacheDrivenTask::~CacheDrivenTask() = default;

void CacheDrivenTask::process(const PageInfo& pageInfo,
                              AbstractFilterDataCollector* collector,
                              const ImageTransformation& xform) {
  const Dependencies deps(xform.preCropArea(), xform.preRotation(), m_settings->algoContentBased());
  std::unique_ptr<Params> params(m_settings->getPageParams(pageInfo.id()));
  const bool dependenciesCurrent = params && deps.matches(params->dependencies());
  const bool automatic = params && (params->mode() == MODE_AUTO || params->obliqueMode() == MODE_AUTO);
  const bool blocking = !params || (!dependenciesCurrent && automatic);
  const QString staleReason = filterStatusText("Deskew or oblique parameters are missing or stale.");
  recordFilterStatus(
      collector, FilterStatusCollector::Stage::Deskew, pageInfo.id(),
      params && dependenciesCurrent ? FilterStatusCollector::Level::Ready : FilterStatusCollector::Level::Attention,
      params && dependenciesCurrent ? QString() : staleReason, blocking);

  if (blocking) {
    if (auto* thumbCol = dynamic_cast<ThumbnailCollector*>(collector)) {
      thumbCol->processThumbnail(std::unique_ptr<QGraphicsItem>(new IncompleteThumbnail(
          thumbCol->thumbnailCache(), thumbCol->maxLogicalThumbSize(), pageInfo.imageId(), xform)));
    }
    return;
  }

  ImageTransformation newXform(xform);
  newXform.setPostRotation(params->deskewAngle());
  newXform.setPostOblique(params->obliqueAngle());

  if (m_nextTask) {
    m_nextTask->process(pageInfo, collector, newXform);
    return;
  }

  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const double deviationCoef = settings.getDeskewDeviationCoef();
  const double deviationThreshold = settings.getDeskewDeviationThreshold();

  if (auto* thumbCol = dynamic_cast<ThumbnailCollector*>(collector)) {
    thumbCol->processThumbnail(std::unique_ptr<QGraphicsItem>(
        new Thumbnail(thumbCol->thumbnailCache(), thumbCol->maxLogicalThumbSize(), pageInfo.imageId(), newXform,
                      m_settings->deviationProvider().isDeviant(pageInfo.id(), deviationCoef, deviationThreshold))));
  }
}  // CacheDrivenTask::process
}  // namespace deskew