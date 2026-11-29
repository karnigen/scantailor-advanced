// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Task.h"

#include <QImage>
#include <QPainter>
#include <QtMath>

#include <algorithm>
#include <optional>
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
#include "filters/output/Task.h"

namespace page_number {
namespace {

QImage transformForOcr(const FilterData& data) {
  const QRectF& resultingRect = data.xform().resultingRect();
  const QSize transformedSize(qCeil(resultingRect.width()), qCeil(resultingRect.height()));
  if (transformedSize.isEmpty()) {
    return {};
  }

  QImage transformed(transformedSize, QImage::Format_ARGB32);
  transformed.setDotsPerMeterX(data.origImage().dotsPerMeterX());
  transformed.setDotsPerMeterY(data.origImage().dotsPerMeterY());
  transformed.fill(Qt::white);

  QTransform transform = data.xform().transform();
  transform.setMatrix(transform.m11(), transform.m12(), transform.m13(), transform.m21(), transform.m22(),
                      transform.m23(), transform.m31() - resultingRect.left(), transform.m32() - resultingRect.top(),
                      transform.m33());
  QPainter painter(&transformed);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  painter.setWorldTransform(transform);
  painter.drawImage(QPointF(0.0, 0.0), data.origImage());
  return transformed;
}

QRect regionInPixels(const QRectF& region, const QSize& imageSize) {
  const int left = qFloor(region.x());
  const int top = qFloor(region.y());
  const int right = qCeil(region.right());
  const int bottom = qCeil(region.bottom());
  return QRect(QPoint(left, top), QPoint(right - 1, bottom - 1))
      .intersected(QRect(0, 0, imageSize.width(), imageSize.height()));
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
            const bool batch)
      : m_filter(std::move(filter)),
        m_pageId(pageId),
        m_image(image),
        m_downscaledImage(downscaledImage),
        m_xform(xform),
        m_resultBounds(resultBounds),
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

    auto* view = new ImageView(m_image, m_downscaledImage, m_xform, m_resultBounds, *optionsWidget);
    ui->setImageWidget(view, ui->TRANSFER_OWNERSHIP);
    QObject::connect(optionsWidget, &OptionsWidget::regionsChanged, view, &ImageView::regionsChanged);
  }

  std::shared_ptr<AbstractFilter> filter() override { return m_filter; }

 private:
  std::shared_ptr<Filter> m_filter;
  PageId m_pageId;
  QImage m_image;
  QImage m_downscaledImage;
  ImageTransformation m_xform;
  QRectF m_resultBounds;
  bool m_batchProcessing;
};

Task::Task(std::shared_ptr<Filter> filter,
           std::shared_ptr<output::Task> nextTask,
           std::shared_ptr<Settings> settings,
           const PageId& pageId,
           const bool batch,
           QRectF region)
    : m_filter(std::move(filter)),
      m_nextTask(std::move(nextTask)),
      m_settings(std::move(settings)),
      m_pageId(pageId),
      m_batchProcessing(batch),
      m_region(std::move(region)) {}

Task::~Task() = default;

FilterResultPtr Task::process(const TaskStatus& status, const FilterData& data, const QPolygonF& contentRectPhys) {
  status.throwIfCancelled();
  if (m_settings->ocrBackend() == OcrBackend::Ollama) {
    const ApplicationSettings& settings = ApplicationSettings::getInstance();
    m_settings->setOllamaModel(settings.getPageNumberOcrModel());
    m_settings->setOllamaEndpoint(settings.getOllamaHost(), settings.getOllamaPort());
  }
  QString pendingRegionError;
  if (const std::optional<QRectF> pendingRegion = m_settings->pendingFilteredRegionForPage(m_pageId)) {
    const std::optional<QRectF> originalRegion = filteredToOriginalRegion(
        *pendingRegion, data.origImage().size(), data.xform().transform(), data.xform().resultingRect());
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

  if (m_settings->shouldRunOcr(m_pageId, revision, regionRevision, m_batchProcessing)) {
    const QString language = m_settings->language();
    const QImage ocrImage = transformForOcr(data);
    QRectF bestBounds;
    QString recognized;
    QString errorMessage = pendingRegionError;
    double bestConfidence = -1.0;

    if (errorMessage.isEmpty() && !Settings::isValidRegion(m_region)) {
      errorMessage = QStringLiteral("No search region is configured.");
    } else if (errorMessage.isEmpty()) {
      const QSize sourceSize = data.origImage().size();
      const QRectF sourceRegion(m_region.x() * sourceSize.width(), m_region.y() * sourceSize.height(),
                                m_region.width() * sourceSize.width(), m_region.height() * sourceSize.height());
      const QRectF transformedRegion
          = data.xform().transform().mapRect(sourceRegion).translated(-data.xform().resultingRect().topLeft());
      const QRect cropRect = regionInPixels(transformedRegion, ocrImage.size());
      if (cropRect.isEmpty()) {
        errorMessage = QStringLiteral("The page number region is outside the visible page area.");
      } else {
        status.throwIfCancelled();
        std::vector<OcrCandidate> candidates;
        const QImage numberImage = ocrImage.copy(cropRect);
        const auto checkCancelled = [&status] { status.throwIfCancelled(); };
        const bool recognizedSuccessfully
            = m_settings->ocrBackend() == OcrBackend::Ollama
                  ? OcrEngine::recognizeOllama(numberImage, m_settings->ollamaModel(), &candidates, &errorMessage,
                                               checkCancelled)
                  : OcrEngine::recognize(numberImage, language, &candidates, &errorMessage, checkCancelled);
        if (recognizedSuccessfully) {
          for (const OcrCandidate& candidate : candidates) {
            if (!recognized.isEmpty() && candidate.confidence <= bestConfidence) {
              continue;
            }
            bestConfidence = candidate.confidence;
            recognized = candidate.number;
            const QRect absoluteBounds
                = candidate.bounds.isEmpty() ? cropRect : candidate.bounds.translated(cropRect.topLeft());
            bestBounds = QRectF(static_cast<double>(absoluteBounds.x()) / ocrImage.width(),
                                static_cast<double>(absoluteBounds.y()) / ocrImage.height(),
                                static_cast<double>(absoluteBounds.width()) / ocrImage.width(),
                                static_cast<double>(absoluteBounds.height()) / ocrImage.height());
          }
        }
      }
    }

    m_settings->setOcrResult(m_pageId, recognized, bestConfidence, bestBounds, errorMessage, revision, regionRevision);
    m_settings->clearRecognitionRequest(m_pageId);
    pageResult = m_settings->pageResult(m_pageId);
  }

  if (m_nextTask) {
    return m_nextTask->process(status, data, contentRectPhys);
  }

  const QImage downscaledImage = m_batchProcessing ? QImage() : ImageViewBase::createDownscaledImage(data.origImage());
  return std::make_shared<UiUpdater>(m_filter, m_pageId, data.origImage(), downscaledImage, data.xform(),
                                     pageResult.bounds, m_batchProcessing);
}

}  // namespace page_number
