// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QButtonGroup>
#include <QDialog>
#include <QString>

#include <set>

#include "PageId.h"
#include "PageSequence.h"
#include "ui_SaveDialog.h"

class PageSelectionAccessor;

namespace page_number {

class SaveDialog : public QDialog, private Ui::SaveDialog {
  Q_OBJECT

 public:
  SaveDialog(QWidget* parent,
             const PageId& currentPage,
             const PageSelectionAccessor& pageSelectionAccessor,
             const QString& outputDirectoryDescription);

 signals:
  void saveRequested(const std::set<PageId>& pages, bool clearOutputDirectory);

 private slots:
  void onSubmit();

 private:
  PageSequence m_pages;
  PageId m_currentPage;
  std::set<PageId> m_selectedPages;
  QButtonGroup* m_scopeGroup;
};

}  // namespace page_number
