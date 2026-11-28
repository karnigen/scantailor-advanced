// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Task.h"

#include <QImage>
#include <QPainter>
#include <QtMath>

#include <algorithm>
#include <utility>

#include "Filter.h"
#include "FilterData.h"
#include "FilterUiInterface.h"
#include "ImageView.h"
#include "OcrEngine.h"
#include "OptionsWidget.h"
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

QRect regionInPixels(const QRectF& normalized, const QSize& imageSize) {
  const int left = qFloor(normalized.x() * imageSize.width());
  const int top = qFloor(normalized.y() * imageSize.height());
  const int right = qCeil(normalized.right() * imageSize.width());
  const int bottom = qCeil(normalized.bottom() * imageSize.height());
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
    ui->invalidateThumbnail(m_pageId);
    if (m_batchProcessing) {
      return;
    }

    OptionsWidget* const optionsWidget = m_filter->optionsWidget();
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
           std::vector<QRectF> regions)
    : m_filter(std::move(filter)),
      m_nextTask(std::move(nextTask)),
      m_settings(std::move(settings)),
      m_pageId(pageId),
      m_batchProcessing(batch),
      m_regions(std::move(regions)) {}

Task::~Task() = default;

FilterResultPtr Task::process(const TaskStatus& status, const FilterData& data, const QPolygonF& contentRectPhys) {
  status.throwIfCancelled();
  const std::uint64_t revision = m_settings->configurationRevision();
  PageResult pageResult = m_settings->pageResult(m_pageId);

  if (!pageResult.processed || pageResult.configurationRevision != revision) {
    const QString language = m_settings->language();
    const QImage ocrImage = transformForOcr(data);
    std::vector<OcrCandidate> bestCandidates;
    QRectF bestBounds;
    QString errorMessage;
    double bestConfidence = -1.0;

    if (m_regions.empty()) {
      errorMessage = QStringLiteral("No search region is configured.");
    } else {
      for (const QRectF& region : m_regions) {
        status.throwIfCancelled();
        const QRect cropRect = regionInPixels(region, ocrImage.size());
        if (cropRect.isEmpty()) {
          continue;
        }

        std::vector<OcrCandidate> candidates;
        if (!OcrEngine::recognize(ocrImage.copy(cropRect), language, &candidates, &errorMessage,
                                  [&status] { status.throwIfCancelled(); })) {
          break;
        }

        for (const OcrCandidate& candidate : candidates) {
          if (candidate.confidence <= bestConfidence) {
            continue;
          }
          bestConfidence = candidate.confidence;
          const QRect absoluteBounds = candidate.bounds.translated(cropRect.topLeft());
          bestBounds = QRectF(static_cast<double>(absoluteBounds.x()) / ocrImage.width(),
                              static_cast<double>(absoluteBounds.y()) / ocrImage.height(),
                              static_cast<double>(absoluteBounds.width()) / ocrImage.width(),
                              static_cast<double>(absoluteBounds.height()) / ocrImage.height());
          bestCandidates = {candidate};
        }
      }
    }

    const QString recognized = bestCandidates.empty() ? QString() : bestCandidates.front().number;
    m_settings->setOcrResult(m_pageId, recognized, bestConfidence, bestBounds, errorMessage, revision);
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
