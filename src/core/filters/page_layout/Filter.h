// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QCoreApplication>
#include <memory>
#include <set>
#include <vector>

#include "AbstractFilter.h"
#include "Alignment.h"
#include "FilterResult.h"
#include "NonCopyable.h"
#include "PageOrderOption.h"
#include "PageView.h"
#include "SafeDeletingQObjectPtr.h"
#include "Settings.h"

class ProjectPages;
class PageSelectionAccessor;
class ImageTransformation;
class QString;
class QRectF;

namespace dewarp {
class CacheDrivenTask;
class Task;
}  // namespace dewarp

namespace page_number {
class Settings;
}

namespace page_layout {
class OptionsWidget;
class Task;
class CacheDrivenTask;

class Filter : public AbstractFilter {
  DECLARE_NON_COPYABLE(Filter)

  Q_DECLARE_TR_FUNCTIONS(page_layout::Filter)
 public:
  Filter(std::shared_ptr<ProjectPages> pageSequence, const PageSelectionAccessor& pageSelectionAccessor);

  ~Filter() override;

  QString getName() const override;

  PageView getView() const override;

  void selected() override;

  int selectedPageOrder() const override;

  void selectPageOrder(int option) override;

  std::vector<PageOrderOption> pageOrderOptions() const override;

  void performRelinking(const AbstractRelinker& relinker) override;

  void preUpdateUI(FilterUiInterface* ui, const PageInfo& pageInfo) override;

  QDomElement saveSettings(const ProjectWriter& writer, QDomDocument& doc) const override;

  void loadSettings(const ProjectReader& reader, const QDomElement& filtersEl) override;

  void loadDefaultSettings(const PageInfo& pageInfo) override;

  void setContentBox(const PageId& pageId,
                     const ImageTransformation& xform,
                     const QRectF& pageRect,
                     const QRectF& contentRect,
                     bool pageBoundaryEnabled = false);

  void invalidateContentBox(const PageId& pageId);

  bool checkReadyForOutput(const ProjectPages& pages, const PageId* ignore = nullptr);

  std::shared_ptr<Task> createTask(const PageId& pageId,
                                   std::shared_ptr<dewarp::Task> nextTask,
                                   bool batch,
                                   bool debug);

  std::shared_ptr<CacheDrivenTask> createCacheDrivenTask(std::shared_ptr<dewarp::CacheDrivenTask> nextTask,
                                                         bool highlightMarginDeviation = true,
                                                         std::shared_ptr<page_number::Settings> pageNumberSettings
                                                         = nullptr,
                                                         std::vector<PageId> orderedPageIds = {});

  OptionsWidget* optionsWidget();

  struct SavedPageSettings {
    Margins hardMargins;
    Alignment alignment;
    bool autoMargins;
  };

  SavedPageSettings savedPageSettings(const PageId& pageId) const;

  void restorePageSettings(const PageId& pageId, const SavedPageSettings& settings);

  void setRestoreSavedPageIds(const std::set<PageId>& savedPageIds, const std::set<PageId>& changedPageIds);

 private:
  void writePageSettings(QDomDocument& doc, QDomElement& filterEl, const PageId& pageId, int numericId) const;

  std::shared_ptr<ProjectPages> m_pages;
  std::shared_ptr<Settings> m_settings;
  SafeDeletingQObjectPtr<OptionsWidget> m_optionsWidget;
  std::vector<PageOrderOption> m_pageOrderOptions;
  int m_selectedPageOrder;
};
}  // namespace page_layout
