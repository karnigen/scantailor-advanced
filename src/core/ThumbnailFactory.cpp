// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "ThumbnailFactory.h"

#include <QGraphicsItem>
#include <utility>

#include "CompositeCacheDrivenTask.h"
#include "PageInfo.h"
#include "ThumbnailCollector.h"

class ThumbnailFactory::Collector : public ThumbnailCollector {
 public:
  Collector(std::shared_ptr<ThumbnailPixmapCache> cache, const QSizeF& maxSize);

  void processThumbnail(std::unique_ptr<QGraphicsItem> thumbnail) override;

  std::shared_ptr<ThumbnailPixmapCache> thumbnailCache() override;

  QSizeF maxLogicalThumbSize() const override;

  std::unique_ptr<QGraphicsItem> retrieveThumbnail() { return std::move(m_thumbnail); }

 private:
  std::shared_ptr<ThumbnailPixmapCache> m_cache;
  QSizeF m_maxSize;
  std::unique_ptr<QGraphicsItem> m_thumbnail;
};


ThumbnailFactory::ThumbnailFactory(std::shared_ptr<ThumbnailPixmapCache> pixmapCache,
                                   const QSizeF& maxSize,
                                   std::shared_ptr<CompositeCacheDrivenTask> task,
                                   std::function<ThumbnailStatus(const PageId&)> statusProvider,
                                   std::function<bool(const PageId&)> settingsChangedProvider)
    : m_pixmapCache(std::move(pixmapCache)),
      m_maxSize(maxSize),
      m_task(std::move(task)),
      m_statusProvider(std::move(statusProvider)),
      m_settingsChangedProvider(std::move(settingsChangedProvider)) {}

ThumbnailFactory::~ThumbnailFactory() = default;

std::unique_ptr<QGraphicsItem> ThumbnailFactory::get(const PageInfo& pageInfo) {
  Collector collector(m_pixmapCache, m_maxSize);
  m_task->process(pageInfo, &collector);
  auto thumbnail = collector.retrieveThumbnail();
  if (thumbnail && m_statusProvider) {
    if (auto* base = dynamic_cast<ThumbnailBase*>(thumbnail.get())) {
      base->setThumbnailStatus(m_statusProvider(pageInfo.id()));
    }
  }
  if (thumbnail && m_settingsChangedProvider) {
    if (auto* base = dynamic_cast<ThumbnailBase*>(thumbnail.get())) {
      base->setUnsavedSettings(m_settingsChangedProvider(pageInfo.id()));
    }
  }
  return thumbnail;
}

/*======================= ThumbnailFactory::Collector ======================*/

ThumbnailFactory::Collector::Collector(std::shared_ptr<ThumbnailPixmapCache> cache, const QSizeF& maxSize)
    : m_cache(std::move(cache)), m_maxSize(maxSize) {}

void ThumbnailFactory::Collector::processThumbnail(std::unique_ptr<QGraphicsItem> thumbnail) {
  m_thumbnail = std::move(thumbnail);
}

std::shared_ptr<ThumbnailPixmapCache> ThumbnailFactory::Collector::thumbnailCache() {
  return m_cache;
}

QSizeF ThumbnailFactory::Collector::maxLogicalThumbSize() const {
  return m_maxSize;
}
