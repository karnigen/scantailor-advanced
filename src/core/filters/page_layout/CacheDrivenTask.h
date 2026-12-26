// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QPolygonF>

#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "NonCopyable.h"
#include "PageId.h"
#include "filters/page_number/Settings.h"

class QRectF;
class PageInfo;
class AbstractFilterDataCollector;
class ImageTransformation;

namespace dewarp {
class CacheDrivenTask;
}

namespace page_number {
class Settings;
}

namespace page_layout {
class Settings;

class CacheDrivenTask {
  DECLARE_NON_COPYABLE(CacheDrivenTask)

 public:
  CacheDrivenTask(std::shared_ptr<dewarp::CacheDrivenTask> nextTask,
                  std::shared_ptr<Settings> settings,
                  bool highlightMarginDeviation = true,
                  std::shared_ptr<page_number::Settings> pageNumberSettings = nullptr,
                  std::vector<PageId> orderedPageIds = {});

  virtual ~CacheDrivenTask();

  void process(const PageInfo& pageInfo,
               AbstractFilterDataCollector* collector,
               const ImageTransformation& xform,
               const QRectF& pageRect,
               const QRectF& contentRect,
               bool pageBoundaryEnabled = false);

 private:
  std::shared_ptr<dewarp::CacheDrivenTask> m_nextTask;
  std::shared_ptr<Settings> m_settings;
  bool m_highlightMarginDeviation;
  std::shared_ptr<page_number::Settings> m_pageNumberSettings;
  std::vector<PageId> m_orderedPageIds;
  mutable std::mutex m_thumbnailNumbersMutex;
  mutable std::uint64_t m_thumbnailNumbersRevision = 0;
  mutable std::unordered_map<PageId, page_number::ThumbnailNumber> m_thumbnailNumbers;

  page_number::ThumbnailNumber thumbnailNumber(const PageId& pageId) const;
};
}  // namespace page_layout
