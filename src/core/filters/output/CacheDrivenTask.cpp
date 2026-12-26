// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "CacheDrivenTask.h"

#include <QDir>
#include <QFileInfo>
#include <utility>

#include "FillZoneComparator.h"
#include "IncompleteThumbnail.h"
#include "OutputGenerator.h"
#include "OutputParams.h"
#include "PageInfo.h"
#include "Params.h"
#include "PictureZoneComparator.h"
#include "RenderParams.h"
#include "Settings.h"
#include "Thumbnail.h"
#include "Utils.h"
#include "core/AbstractFilterDataCollector.h"
#include "core/FilterStatusCollector.h"
#include "core/PathUtils.h"
#include "core/ThumbnailCollector.h"
#include "filters/dewarp/PageWarp.h"

namespace output {
CacheDrivenTask::CacheDrivenTask(std::shared_ptr<Settings> settings, const OutputFileNameGenerator& outFileNameGen)
    : m_settings(std::move(settings)), m_outFileNameGen(outFileNameGen) {}

CacheDrivenTask::~CacheDrivenTask() = default;

void CacheDrivenTask::process(const PageInfo& pageInfo,
                              AbstractFilterDataCollector* collector,
                              const ImageTransformation& xform,
                              const QPolygonF& contentRectPhys,
                              const dewarp::PageWarp* warp) {
  auto* thumbCol = dynamic_cast<ThumbnailCollector*>(collector);
  const QFileInfo sourceFileInfo(core::toQString(pageInfo.id().imageId().filePath()));
  const std::filesystem::path outFilePath(m_outFileNameGen.filePathFor(pageInfo.id()));
  const QFileInfo outFileInfo(core::toQString(outFilePath));
  const std::filesystem::path outputDir(m_outFileNameGen.outDir());
  const std::filesystem::path foregroundDir(Utils::foregroundDir(outputDir));
  const std::filesystem::path backgroundDir(Utils::backgroundDir(outputDir));
  const std::filesystem::path originalBackgroundDir(Utils::originalBackgroundDir(outputDir));
  const std::filesystem::path outputFileName(core::toFileSystemPath(outFileInfo.fileName()));
  const std::filesystem::path foregroundFilePath(foregroundDir / outputFileName);
  const QFileInfo foregroundFileInfo(core::toQString(foregroundFilePath));
  const std::filesystem::path backgroundFilePath(backgroundDir / outputFileName);
  const QFileInfo backgroundFileInfo(core::toQString(backgroundFilePath));
  const std::filesystem::path originalBackgroundFilePath(originalBackgroundDir / outputFileName);
  const QFileInfo originalBackgroundFileInfo(core::toQString(originalBackgroundFilePath));

  const Params params(m_settings->getParams(pageInfo.id()));
  RenderParams renderParams(params.colorParams(), params.splittingOptions());

  ImageTransformation newXform(warp ? warp->xform() : xform);
  newXform.postScaleToDpi(params.outputDpi());

  bool needReprocess = false;

  do {
    std::unique_ptr<OutputParams> storedOutputParams(m_settings->getOutputParams(pageInfo.id()));

    if (!storedOutputParams) {
      needReprocess = true;
      break;
    }

    const OutputGenerator generator(newXform, warp ? warp->content() : contentRectPhys);
    OutputImageParams newOutputImageParams(
        generator.outputImageSize(), generator.outputContentRect(), newXform, params.outputDpi(), params.colorParams(),
        params.splittingOptions(), params.dewarpingOptions(), params.distortionModel(), params.depthPerception(),
        params.despeckleLevel(), params.pictureShapeOptions(), m_settings->getOutputProcessingParams(pageInfo.id()),
        params.isBlackOnWhite());
    if (warp) {
      newOutputImageParams.setPageWarpKey(warp->key());
    }

    if (!storedOutputParams->outputImageParams().matches(newOutputImageParams)) {
      needReprocess = true;
      break;
    }

    const ZoneSet newPictureZones(m_settings->pictureZonesForPage(pageInfo.id()));
    if (!PictureZoneComparator::equal(storedOutputParams->pictureZones(), newPictureZones)) {
      needReprocess = true;
      break;
    }

    const ZoneSet newFillZones(m_settings->fillZonesForPage(pageInfo.id()));
    if (!FillZoneComparator::equal(storedOutputParams->fillZones(), newFillZones)) {
      needReprocess = true;
      break;
    }

    if (!storedOutputParams->sourceFileParams().matches(OutputFileParams(sourceFileInfo))) {
      needReprocess = true;
      break;
    }
    if (!renderParams.splitOutput()) {
      if (!outFileInfo.exists()) {
        needReprocess = true;
        break;
      }
      if (!storedOutputParams->outputFileParams().matches(OutputFileParams(outFileInfo))) {
        needReprocess = true;
        break;
      }
    } else {
      if (!foregroundFileInfo.exists() || !backgroundFileInfo.exists()) {
        needReprocess = true;
        break;
      }
      if (!(storedOutputParams->foregroundFileParams().matches(OutputFileParams(foregroundFileInfo)))
          || !(storedOutputParams->backgroundFileParams().matches(OutputFileParams(backgroundFileInfo)))) {
        needReprocess = true;
        break;
      }
      if (renderParams.originalBackground()) {
        if (!originalBackgroundFileInfo.exists()) {
          needReprocess = true;
          break;
        }
        if (!(storedOutputParams->originalBackgroundFileParams().matches(
                OutputFileParams(originalBackgroundFileInfo)))) {
          needReprocess = true;
          break;
        }
      }
    }
  } while (false);

  recordFilterStatus(collector, FilterStatusCollector::Stage::Output, pageInfo.id(),
                     needReprocess ? FilterStatusCollector::Level::Attention : FilterStatusCollector::Level::Ready,
                     needReprocess ? filterStatusText("Output files are missing or out of date.") : QString(),
                     needReprocess);

  if (thumbCol) {
    if (needReprocess) {
      thumbCol->processThumbnail(std::unique_ptr<QGraphicsItem>(new IncompleteThumbnail(
          thumbCol->thumbnailCache(), thumbCol->maxLogicalThumbSize(), pageInfo.imageId(), xform)));
    } else {
      const ImageTransformation outXform(newXform.resultingRect(), params.outputDpi());

      thumbCol->processThumbnail(std::unique_ptr<QGraphicsItem>(
          new Thumbnail(thumbCol->thumbnailCache(), thumbCol->maxLogicalThumbSize(), ImageId(outFilePath), outXform)));
    }
  }
}  // CacheDrivenTask::process
}  // namespace output