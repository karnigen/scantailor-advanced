// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>
#include <QPolygonF>
#include <atomic>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>

#include "AbstractFilter.h"
#include "Engine.h"
#include "FilterResult.h"
#include "PageId.h"
#include "SafeDeletingQObjectPtr.h"
#include "ThumbnailBase.h"

class FilterData;
class TaskStatus;
namespace output {
class Task;
}
namespace document_ocr {
class Task;
class Editor;
class OptionsWidget;
class Filter final : public AbstractFilter {
  Q_DECLARE_TR_FUNCTIONS(document_ocr::Filter)

 public:
  struct ConfirmationUpdate {
    bool changed = false;
    std::size_t skippedWithoutCurrentOcr = 0;
  };
  struct OutputModelUpdate {
    bool changed = false;
    std::size_t pagesWithoutSelectedResult = 0;
    std::size_t skippedConfirmed = 0;
  };

  Filter();
  ~Filter() override;
  QString getName() const override { return tr("Document OCR"); }
  PageView getView() const override { return PAGE_VIEW; }
  void performRelinking(const AbstractRelinker& relinker) override;
  void preUpdateUI(FilterUiInterface* ui, const PageInfo& page) override;
  QDomElement saveSettings(const ProjectWriter& writer, QDomDocument& doc) const override;
  void loadSettings(const ProjectReader& reader, const QDomElement& filters) override;
  void loadDefaultSettings(const PageInfo&) override {}
  std::shared_ptr<Task> createTask(const PageId& id,
                                   bool batch,
                                   bool forceRecognition = false,
                                   QString outputRasterPath = {},
                                   QString rasterExportPath = {},
                                   bool forceDoctrRecognition = false,
                                   bool skipExistingResults = false);
  static QByteArray outputRasterFileSignature(const QString& path);
  FilterResultPtr cachedSkipResult(const PageId& id,
                                   const QString& model,
                                   const QString& sourceFilePath,
                                   const QString& outputRasterPath);
  ThumbnailStatus thumbnailStatus(const PageId& id) const;
  static ThumbnailStatus thumbnailStatus(const Page& page);
  std::optional<Page> pageData(const PageId& id) const;
  bool pageConfirmed(const PageId& id) const;
  ConfirmationUpdate setConfirmedPages(const std::set<PageId>& ids, bool confirmed);
  OutputModelUpdate setOutputModelPages(const std::set<PageId>& ids, OutputModel model);
  OptionsWidget* optionsWidget() const { return m_options.get(); }

 private:
  friend class Task;
  struct Request {
    PageId id;
    int paragraph;
    QString languages;
    QByteArray geometry;
    RecognitionProgressCallback progress;
    std::shared_ptr<std::atomic_bool> progressActive;
    bool doctr = false;
  };
  std::map<PageId, Page> m_pages;
  std::map<PageId, std::pair<QByteArray, QByteArray>> m_outputRasterFileSignatures;
  QString m_languages{"ces"};
  std::optional<Request> m_request;
  QPointer<Editor> m_editor;
  std::vector<QMetaObject::Connection> m_editorPageConnections;
  QMetaObject::Connection m_pageContextConnection;
  QMetaObject::Connection m_selectionConnection;
  SafeDeletingQObjectPtr<OptionsWidget> m_options;
};

class Task {
 public:
  FilterResultPtr process(const TaskStatus& status, const FilterData& data, const QPolygonF& content);
  FilterResultPtr processOutputRaster(const TaskStatus& status);

 private:
  friend class Filter;
  class Result;
  std::shared_ptr<Filter> m_filter;
  QString m_outputRasterPath;
  PageId m_id;
  Page m_page;
  QString m_rasterExportPath;
  std::optional<Filter::Request> m_request;
  QString m_forceLanguages;
  bool m_batch = false;
  bool m_forceRecognition = false;
  bool m_forceDoctrRecognition = false;
  bool m_skipExistingResults = false;
};
}  // namespace document_ocr
