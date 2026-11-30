// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Task.h"

#include <QImage>
#include <QSaveFile>

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <utility>
#include "ApplicationSettings.h"

#include "Filter.h"
#include "FilterData.h"
#include "FilterUiInterface.h"
#include "ImageView.h"
#include "OcrEngine.h"
#include "OptionsWidget.h"
#include "RegionCoordinates.h"
#include "Settings.h"
#include "TaskStatus.h"
#include "filters/dewarp/PageWarp.h"
#include "filters/document_ocr/Filter.h"

namespace page_number {
namespace {
struct NumberCrop {
  QImage image;
  QRect pixels;
  bool warped = false;
};

NumberCrop cropNumber(const FilterData& data, const FilterData& source, const QPolygonF& region) {
  const QPolygonF sourcePixels = originalRegionPixels(region, source.origImage().size());
  if (const auto& warp = data.pageWarp()) {
    try {
      const QRectF mapped = dewarp::PageWarp::mapOutline(sourcePixels, [&warp](const QPointF& point) {
                              return warp->toPage(point);
                            }).boundingRect();
      if (!mapped.isEmpty() && QRectF(data.origImage().rect()).contains(mapped)) {
        return {data.origImage(), regionInPixels(mapped, data.origImage().size()), true};
      }
      qInfo() << "Page number region extends outside the dewarped page; using the original geometry.";
    } catch (const std::invalid_argument& error) {
      qWarning() << "Could not map page number region with dewarp; using the original geometry:" << error.what();
    }
  }

  const QRectF sourceFrame = source.xform().resultingRect();
  QImage image = transformPageForNumberRegion(source.origImage(), source.xform().transform(), sourceFrame);
  const QRectF mapped = source.xform().transform().map(sourcePixels).boundingRect().translated(-sourceFrame.topLeft());
  const QRect pixels = regionInPixels(mapped, image.size());
  return {std::move(image), pixels, false};
}

QRectF resultBounds(const QRect& absoluteBounds,
                    const NumberCrop& crop,
                    const FilterData& data,
                    const FilterData& source) {
  if (!crop.warped) {
    return QTransform::fromScale(1.0 / crop.image.width(), 1.0 / crop.image.height()).mapRect(QRectF(absoluteBounds));
  }
  try {
    const auto& warp = data.pageWarp();
    const QPolygonF original = dewarp::PageWarp::mapOutline(
        regionPolygon(QRectF(absoluteBounds)), [&warp](const QPointF& point) { return warp->toSource(point); });
    const QPolygonF normalized
        = QTransform::fromScale(1.0 / source.origImage().width(), 1.0 / source.origImage().height()).map(original);
    return originalToFilteredRegion(normalized, source.origImage().size(), source.xform().transform(),
                                    source.xform().resultingRect())
        .value_or(QRectF());
  } catch (const std::invalid_argument& error) {
    qWarning() << "Could not display dewarped OCR bounds on the page number preview:" << error.what();
    return {};
  }
}
}  // namespace

class Task::UiUpdater : public FilterResult {
 public:
  UiUpdater(std::shared_ptr<Filter> filter,
            const PageId& pageId,
            const QImage& image,
            const QImage& downscaledImage,
            const ImageTransformation& xform,
            const QRectF& resultBounds,
            const QString& resultNumber,
            const bool resultNumberManuallySet,
            const bool batch)
      : m_filter(std::move(filter)),
        m_pageId(pageId),
        m_image(image),
        m_downscaledImage(downscaledImage),
        m_xform(xform),
        m_resultBounds(resultBounds),
        m_resultNumber(resultNumber),
        m_resultNumberManuallySet(resultNumberManuallySet),
        m_batchProcessing(batch) {}

  void updateUI(FilterUiInterface* ui) override {
    ui->invalidateAllThumbnails();
    if (m_batchProcessing) {
      return;
    }

    OptionsWidget* const optionsWidget = m_filter->optionsWidget();
    optionsWidget->setCurrentImageTransform(m_image.size(), m_xform.transform(), m_xform.resultingRect());
    optionsWidget->postUpdateUI();
    ui->setOptionsWidget(optionsWidget, ui->KEEP_OWNERSHIP);

    auto* view = new ImageView(m_image, m_downscaledImage, m_xform, m_resultBounds, *optionsWidget, m_resultNumber,
                               m_resultNumberManuallySet);
    ui->setImageWidget(view, ui->TRANSFER_OWNERSHIP);
    QObject::connect(optionsWidget, &OptionsWidget::regionsChanged, view, &ImageView::regionsChanged);
    QObject::connect(optionsWidget, &OptionsWidget::resultChanged, view, &ImageView::setResult);
  }

  std::shared_ptr<AbstractFilter> filter() override { return m_filter; }

 private:
  std::shared_ptr<Filter> m_filter;
  PageId m_pageId;
  QImage m_image;
  QImage m_downscaledImage;
  ImageTransformation m_xform;
  QRectF m_resultBounds;
  QString m_resultNumber;
  bool m_resultNumberManuallySet;
  bool m_batchProcessing;
};

Task::Task(std::shared_ptr<Filter> filter,
           std::shared_ptr<document_ocr::Task> nextTask,
           std::shared_ptr<Settings> settings,
           const PageId& pageId,
           const bool batch,
           QPolygonF region,
           QString regionImageOutputPath,
           const bool forceRecognition)
    : m_filter(std::move(filter)),
      m_nextTask(std::move(nextTask)),
      m_settings(std::move(settings)),
      m_pageId(pageId),
      m_batchProcessing(batch),
      m_region(std::move(region)),
      m_regionImageOutputPath(std::move(regionImageOutputPath)),
      m_forceRecognition(forceRecognition) {}

Task::~Task() = default;

FilterResultPtr Task::process(const TaskStatus& status,
                              const FilterData& data,
                              const QPolygonF& contentRectPhys,
                              const FilterData* sourceData) {
  status.throwIfCancelled();
  const FilterData& source = sourceData ? *sourceData : data;
  const QByteArray warpKey = data.pageWarp() ? data.pageWarp()->key() : QByteArray();
  if (m_regionImageOutputPath.isEmpty() && m_settings->ocrBackend() == OcrBackend::Ollama) {
    const ApplicationSettings& settings = ApplicationSettings::getInstance();
    m_settings->setOllamaModel(settings.getPageNumberOcrModel());
    m_settings->setOllamaEndpoint(settings.getOllamaHost(), settings.getOllamaPort());
  }
  QString pendingRegionError;
  if (const std::optional<QRectF> pendingRegion = m_settings->pendingFilteredRegionForPage(m_pageId)) {
    const std::optional<QPolygonF> originalRegion = filteredToOriginalRegion(
        *pendingRegion, source.origImage().size(), source.xform().transform(), source.xform().resultingRect());
    if (!originalRegion) {
      pendingRegionError = QStringLiteral("The copied page number region could not be mapped to this page.");
    } else if (m_settings->resolvePendingFilteredRegionForPage(m_pageId, *pendingRegion, *originalRegion)) {
      m_region = *originalRegion;
    } else {
      pendingRegionError = QStringLiteral("The copied page number region changed while the page was processing.");
    }
  }

  const std::uint64_t revision = m_settings->configurationRevision();
  const std::uint64_t regionRevision = m_settings->regionRevision(m_pageId);
  PageResult pageResult = m_settings->pageResult(m_pageId);
  if (pageResult.processed && !pageResult.confirmedNumber && !pageResult.confirmedNoNumber
      && pageResult.pageWarpKey != warpKey) {
    m_settings->invalidateRecognition(m_pageId);
    pageResult = m_settings->pageResult(m_pageId);
  }

  if (!m_regionImageOutputPath.isEmpty()) {
    const auto failExport = [](const QString& message) { throw std::runtime_error(message.toUtf8().constData()); };
    if (!pendingRegionError.isEmpty()) {
      failExport(pendingRegionError);
    }
    if (!Settings::isValidRegion(m_region)) {
      failExport(QStringLiteral("No search region is configured."));
    }

    const NumberCrop crop = cropNumber(data, source, m_region);
    if (crop.image.isNull()) {
      failExport(QStringLiteral("Could not transform the page image."));
    }
    if (crop.pixels.isEmpty()) {
      failExport(QStringLiteral("The page number region is outside the visible page area."));
    }

    status.throwIfCancelled();
    const QImage numberImage = crop.image.copy(crop.pixels);
    QSaveFile outputFile(m_regionImageOutputPath);
    if (!outputFile.open(QIODevice::WriteOnly)) {
      failExport(QStringLiteral("Could not save region image to %1: %2")
                     .arg(m_regionImageOutputPath, outputFile.errorString()));
    }
    if (!numberImage.save(&outputFile, "PNG")) {
      outputFile.cancelWriting();
      failExport(QStringLiteral("Could not encode the region image as PNG."));
    }
    if (!outputFile.commit()) {
      failExport(QStringLiteral("Could not save region image to %1: %2")
                     .arg(m_regionImageOutputPath, outputFile.errorString()));
    }

    const bool manuallySet = !pageResult.manualNumber.isEmpty();
    const QString resultNumber = pageResult.confirmedNoNumber ? QString()
                                 : manuallySet                ? pageResult.manualNumber
                                                              : pageResult.recognizedNumber;
    const bool current = pageResult.processed && pageResult.configurationRevision == revision
                         && pageResult.regionRevision == regionRevision;
    return std::make_shared<UiUpdater>(m_filter, m_pageId, source.origImage(), QImage(), source.xform(),
                                       current && !pageResult.confirmedNoNumber ? pageResult.bounds : QRectF(),
                                       resultNumber, manuallySet, m_batchProcessing);
  }

  if (!pageResult.confirmedNumber && !pageResult.confirmedNoNumber
      && (m_forceRecognition || m_settings->shouldRunOcr(m_pageId, revision, regionRevision, m_batchProcessing))) {
    const QString language = m_settings->language();
    const QString filteredCharacters = m_settings->filteredCharacters();
    QRectF bestBounds;
    QString recognized;
    QString errorMessage = pendingRegionError;
    double bestConfidence = -1.0;

    if (errorMessage.isEmpty() && !Settings::isValidRegion(m_region)) {
      errorMessage = QStringLiteral("No search region is configured.");
    } else if (errorMessage.isEmpty()) {
      const NumberCrop crop = cropNumber(data, source, m_region);
      if (crop.pixels.isEmpty()) {
        errorMessage = QStringLiteral("The page number region is outside the visible page area.");
      } else {
        status.throwIfCancelled();
        std::vector<OcrCandidate> candidates;
        const QImage numberImage = crop.image.copy(crop.pixels);
        const auto checkCancelled = [&status] { status.throwIfCancelled(); };
        bool recognizedSuccessfully;
        {
          Settings::OcrActivity activity(*m_settings);
          recognizedSuccessfully = m_settings->ocrBackend() == OcrBackend::Ollama
                                       ? OcrEngine::recognizeOllama(numberImage, m_settings->ollamaModel(), &candidates,
                                                                    &errorMessage, checkCancelled, filteredCharacters)
                                       : OcrEngine::recognize(numberImage, language, &candidates, &errorMessage,
                                                              checkCancelled, filteredCharacters);
        }
        if (recognizedSuccessfully) {
          for (const OcrCandidate& candidate : candidates) {
            if (!recognized.isEmpty() && candidate.confidence <= bestConfidence) {
              continue;
            }
            bestConfidence = candidate.confidence;
            recognized = candidate.number;
            const QRect absoluteBounds
                = candidate.bounds.isEmpty() ? crop.pixels : candidate.bounds.translated(crop.pixels.topLeft());
            bestBounds = resultBounds(absoluteBounds, crop, data, source);
          }
        }
      }
    }

    status.throwIfCancelled();
    m_settings->setOcrResult(m_pageId, recognized, bestConfidence, bestBounds, errorMessage, revision, regionRevision,
                             warpKey);
    m_settings->clearRecognitionRequest(m_pageId);
    pageResult = m_settings->pageResult(m_pageId);
  }

  if (m_nextTask) {
    return m_nextTask->process(status, data, contentRectPhys);
  }

  const QImage downscaledImage
      = m_batchProcessing ? QImage() : ImageViewBase::createDownscaledImage(source.origImage());
  const bool manuallySet = !pageResult.manualNumber.isEmpty();
  const QString resultNumber = pageResult.confirmedNoNumber ? QString()
                               : manuallySet                ? pageResult.manualNumber
                                                            : pageResult.recognizedNumber;
  const bool current = pageResult.processed && pageResult.configurationRevision == m_settings->configurationRevision()
                       && pageResult.regionRevision == m_settings->regionRevision(m_pageId);
  return std::make_shared<UiUpdater>(m_filter, m_pageId, source.origImage(), downscaledImage, source.xform(),
                                     current && !pageResult.confirmedNoNumber ? pageResult.bounds : QRectF(),
                                     resultNumber, manuallySet, m_batchProcessing);
}

}  // namespace page_number
