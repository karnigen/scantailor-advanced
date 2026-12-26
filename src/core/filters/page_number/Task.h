// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QPolygonF>
#include <QRectF>
#include <QString>

#include <vector>

#include "FilterResult.h"
#include "NonCopyable.h"
#include "PageId.h"

class FilterData;
class TaskStatus;

namespace document_ocr {
class Task;
}

namespace output {
class Task;
}

namespace page_number {
class Filter;
class Settings;

class Task {
  DECLARE_NON_COPYABLE(Task)

 public:
  Task(std::shared_ptr<Filter> filter,
       std::shared_ptr<output::Task> nextTask,
       std::shared_ptr<Settings> settings,
       const PageId& pageId,
       bool batch,
       QPolygonF region,
       QString regionImageOutputPath = {},
       bool forceRecognition = false);
  ~Task();

  FilterResultPtr process(const TaskStatus& status,
                          const FilterData& data,
                          const QPolygonF& contentRectPhys,
                          const FilterData* sourceData = nullptr);

 private:
  class UiUpdater;

  std::shared_ptr<Filter> m_filter;
  std::shared_ptr<output::Task> m_nextTask;
  std::shared_ptr<Settings> m_settings;
  PageId m_pageId;
  bool m_batchProcessing;
  QPolygonF m_region;
  QString m_regionImageOutputPath;
  bool m_forceRecognition;
};

}  // namespace page_number
