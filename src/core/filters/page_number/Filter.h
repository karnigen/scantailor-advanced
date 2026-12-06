// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QCoreApplication>
#include <memory>

#include <QString>

#include "AbstractFilter.h"
#include "NonCopyable.h"
#include "PageId.h"
#include "SafeDeletingQObjectPtr.h"

class ProjectPages;
class PageSelectionAccessor;

namespace document_ocr {
class Task;
}

namespace output {
class Task;
}

namespace page_number {
class OptionsWidget;
class Settings;
class Task;

class Filter : public AbstractFilter {
  DECLARE_NON_COPYABLE(Filter)

  Q_DECLARE_TR_FUNCTIONS(page_number::Filter)

 public:
  Filter(std::shared_ptr<ProjectPages> pages, const PageSelectionAccessor& pageSelectionAccessor);
  ~Filter() override;

  QString getName() const override;
  PageView getView() const override;
  void selected() override;
  void performRelinking(const AbstractRelinker& relinker) override;
  void preUpdateUI(FilterUiInterface* ui, const PageInfo& pageInfo) override;
  QDomElement saveSettings(const ProjectWriter& writer, QDomDocument& doc) const override;
  void loadSettings(const ProjectReader& reader, const QDomElement& filtersEl) override;
  void loadDefaultSettings(const PageInfo& pageInfo) override;

  std::shared_ptr<Task> createTask(const PageId& pageId,
                                   std::shared_ptr<output::Task> nextTask,
                                   bool batch,
                                   QString regionImageOutputPath = {},
                                   bool forceRecognition = false);
  OptionsWidget* optionsWidget();
  std::shared_ptr<Settings> settings() const { return m_settings; }

 private:
  std::shared_ptr<ProjectPages> m_pages;
  std::shared_ptr<Settings> m_settings;
  SafeDeletingQObjectPtr<OptionsWidget> m_optionsWidget;
};

}  // namespace page_number
