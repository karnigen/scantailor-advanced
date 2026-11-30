// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QCoreApplication>
#include <QPolygonF>
#include <map>

#include "AbstractFilter.h"
#include "FilterResult.h"
#include "Model.h"
#include "PageId.h"
#include "SafeDeletingQObjectPtr.h"

class FilterData;
class FilterOptionsWidget;
class TaskStatus;
namespace output {
class Task;
}
namespace document_ocr {
class Task;
class Filter final : public AbstractFilter {
  Q_DECLARE_TR_FUNCTIONS(document_ocr::Filter)

 public:
  Filter();
  ~Filter() override;
  QString getName() const override { return tr("Document OCR"); }
  PageView getView() const override { return PAGE_VIEW; }
  void performRelinking(const AbstractRelinker& relinker) override;
  void preUpdateUI(FilterUiInterface* ui, const PageInfo& page) override;
  QDomElement saveSettings(const ProjectWriter& writer, QDomDocument& doc) const override;
  void loadSettings(const ProjectReader& reader, const QDomElement& filters) override;
  void loadDefaultSettings(const PageInfo&) override {}
  std::shared_ptr<Task> createTask(const PageId& id, std::shared_ptr<output::Task> next, bool batch);

 private:
  friend class Task;
  struct Request {
    PageId id;
    int paragraph;
    QString languages;
    QByteArray geometry;
  };
  std::map<PageId, Page> m_pages;
  QString m_languages{"ces"};
  std::optional<Request> m_request;
  SafeDeletingQObjectPtr<FilterOptionsWidget> m_options;
};

class Task {
 public:
  FilterResultPtr process(const TaskStatus& status, const FilterData& data, const QPolygonF& content);

 private:
  friend class Filter;
  class Result;
  std::shared_ptr<Filter> m_filter;
  std::shared_ptr<output::Task> m_next;
  PageId m_id;
  Page m_page;
  std::optional<Filter::Request> m_request;
  bool m_batch = false;
};
}  // namespace document_ocr
