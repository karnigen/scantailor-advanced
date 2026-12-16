// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <DistortionModel.h>

#include <QByteArray>
#include <QCoreApplication>
#include <QPolygonF>

#include <map>
#include <memory>
#include <mutex>

#include "AbstractFilter.h"
#include "FilterResult.h"
#include "PageId.h"
#include "SafeDeletingQObjectPtr.h"

class AbstractFilterDataCollector;
class FilterData;
class ImageTransformation;
class PageSelectionAccessor;
class TaskStatus;

namespace output {
class CacheDrivenTask;
}  // namespace output

namespace page_number {
class Settings;
class Task;
}  // namespace page_number

namespace dewarp {
class OptionsWidget;
class Task;
class CacheDrivenTask;

class Filter final : public AbstractFilter {
  Q_DECLARE_TR_FUNCTIONS(dewarp::Filter)

 public:
  Filter(const PageSelectionAccessor& pageSelection, std::shared_ptr<page_number::Settings> pageNumberSettings);
  ~Filter() override;

  QString getName() const override;
  PageView getView() const override;
  void performRelinking(const AbstractRelinker& relinker) override;
  void preUpdateUI(FilterUiInterface* ui, const PageInfo& pageInfo) override;
  QDomElement saveSettings(const ProjectWriter& writer, QDomDocument& doc) const override;
  void loadSettings(const ProjectReader& reader, const QDomElement& filtersEl) override;
  void loadDefaultSettings(const PageInfo&) override {}

  std::shared_ptr<Task> createTask(const PageId& page, std::shared_ptr<page_number::Task> next, bool batch);
  std::shared_ptr<CacheDrivenTask> createCacheDrivenTask(std::shared_ptr<output::CacheDrivenTask> next);

 private:
  friend class Task;
  friend class CacheDrivenTask;
  friend class OptionsWidget;

  enum class Mode { Off, Auto, Manual };
  struct Params {
    Mode mode = Mode::Off;
    double depth = 2.0;
    dewarping::DistortionModel model;
    QByteArray autoKey;
    QByteArray manualKey;
  };

  Params params(const PageId& page) const;
  void setParams(const PageId& page, const Params& params);

  mutable std::mutex m_mutex;
  std::map<PageId, Params> m_pages;
  std::shared_ptr<page_number::Settings> m_pageNumberSettings;
  SafeDeletingQObjectPtr<OptionsWidget> m_options;
};

class Task {
 public:
  Task(std::shared_ptr<Filter> filter, const PageId& page, std::shared_ptr<page_number::Task> next, bool batch);

  FilterResultPtr process(const TaskStatus& status, const FilterData& data, const QPolygonF& sourceContent);

 private:
  class Result;
  std::shared_ptr<Filter> m_filter;
  PageId m_page;
  std::shared_ptr<page_number::Task> m_next;
  bool m_batch;
};

class CacheDrivenTask {
 public:
  CacheDrivenTask(std::shared_ptr<Filter> filter, std::shared_ptr<output::CacheDrivenTask> next);

  void process(const PageInfo& page,
               AbstractFilterDataCollector* collector,
               const ImageTransformation& input,
               const QPolygonF& sourceContent);

 private:
  std::shared_ptr<Filter> m_filter;
  std::shared_ptr<output::CacheDrivenTask> m_next;
};
}  // namespace dewarp
