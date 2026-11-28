// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QButtonGroup>
#include <QDialog>

#include <set>

#include "PageId.h"
#include "PageSequence.h"
#include "ui_ApplyDialog.h"

class PageSelectionAccessor;

namespace page_number {

class ApplyDialog : public QDialog, private Ui::ApplyDialog {
  Q_OBJECT

 public:
  ApplyDialog(QWidget* parent, const PageId& currentPage, const PageSelectionAccessor& pageSelectionAccessor);

 signals:
  void appliedTo(const std::set<PageId>& pages, bool applyRegion, bool applyNoNumber, bool applyDocumentNumber);
  void appliedToAllPages(const std::set<PageId>& pages, bool applyRegion, bool applyNoNumber, bool applyDocumentNumber);

 private slots:
  void onSubmit();

 private:
  PageSequence m_pages;
  PageId m_currentPage;
  std::set<PageId> m_selectedPages;
  QButtonGroup* m_scopeGroup;
};

}  // namespace page_number
