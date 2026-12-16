// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QSizeF>
#include <functional>
#include <memory>

#include "NonCopyable.h"
#include "PageId.h"
#include "ThumbnailBase.h"
#include "ThumbnailPixmapCache.h"

class PageInfo;
class CompositeCacheDrivenTask;
class QGraphicsItem;

class ThumbnailFactory {
  DECLARE_NON_COPYABLE(ThumbnailFactory)

 public:
  ThumbnailFactory(std::shared_ptr<ThumbnailPixmapCache> pixmapCache,
                   const QSizeF& maxSize,
                   std::shared_ptr<CompositeCacheDrivenTask> task,
                   std::function<ThumbnailStatus(const PageId&)> statusProvider = {},
                   std::function<bool(const PageId&)> settingsChangedProvider = {});

  virtual ~ThumbnailFactory();

  std::unique_ptr<QGraphicsItem> get(const PageInfo& pageInfo);

 private:
  class Collector;

  std::shared_ptr<ThumbnailPixmapCache> m_pixmapCache;
  QSizeF m_maxSize;
  std::shared_ptr<CompositeCacheDrivenTask> m_task;
  std::function<ThumbnailStatus(const PageId&)> m_statusProvider;
  std::function<bool(const PageId&)> m_settingsChangedProvider;
};
