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
  bool saveAuxiliaryData(const ProjectWriter& writer,
                         const std::filesystem::path& projectFilePath,
                         QString* errorMessage) const override;
  void loadSettings(const ProjectReader& reader, const QDomElement& filters) override;
  void loadDefaultSettings(const PageInfo&) override {}
  std::shared_ptr<Task> createTask(const PageId& id,
                                   bool batch,
                                   std::optional<OutputModel> forcedModel = std::nullopt,
                                   QString outputRasterPath = {},
                                   QString rasterExportPath = {},
                                   bool skipExistingResults = false,
                                   bool forceChandra = false,
                                   QStringList chandraMergePages = {},
                                   bool chandraFullProject = false);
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
  bool interactiveRecognitionActive() const { return bool(m_interactiveRecognition); }
  void finishInteractiveRecognition();

 private:
  friend class Task;
  struct Request {
    PageId id;
    int paragraph;
    QString languages;
    QByteArray geometry;
    RecognitionProgressCallback progress;
    std::shared_ptr<std::atomic_bool> progressActive;
    OutputModel model = OutputModel::Tesseract;
  };
  std::map<PageId, Page> m_pages;
  bool m_ocrStoreUnavailable = false;
  std::map<PageId, std::pair<QByteArray, QByteArray>> m_outputRasterFileSignatures;
  QString m_languages{"ces"};
  std::optional<Request> m_request;
  std::shared_ptr<std::atomic_bool> m_interactiveRecognition;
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
  std::optional<OutputModel> m_forcedModel;
  bool m_skipExistingResults = false;
  bool m_forceChandra = false;
  QStringList m_chandraMergePages;
  bool m_chandraFullProject = false;
};
}  // namespace document_ocr
