// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "SaveDialog.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>

#include "PageSelectionAccessor.h"

namespace page_number {

SaveDialog::SaveDialog(QWidget* parent,
                       const PageId& currentPage,
                       const PageSelectionAccessor& pageSelectionAccessor,
                       const QString& outputDirectoryDescription)
    : QDialog(parent),
      m_pages(pageSelectionAccessor.allPages()),
      m_currentPage(currentPage),
      m_selectedPages(pageSelectionAccessor.selectedPages()),
      m_scopeGroup(new QButtonGroup(this)) {
  setupUi(this);
  setObjectName(QStringLiteral("savePageNumberRegionsDialog"));
  outputDirectoryLabel->setText(outputDirectoryDescription);
  outputDirectoryLabel->setToolTip(outputDirectoryDescription);
  outputDirectoryLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
  m_scopeGroup->addButton(thisPageRB);
  m_scopeGroup->addButton(allPagesRB);
  m_scopeGroup->addButton(thisPageAndFollowersRB);
  m_scopeGroup->addButton(thisEveryOtherRB);
  m_scopeGroup->addButton(everyOtherRB);
  m_scopeGroup->addButton(selectedPagesRB);
  m_scopeGroup->addButton(everyOtherSelectedRB);
  if (m_selectedPages.size() <= 1) {
    selectedPagesRB->setEnabled(false);
    selectedPagesHint->setEnabled(false);
    everyOtherSelectedRB->setEnabled(false);
    everyOtherSelectedHint->setEnabled(false);
  } else {
    selectedPagesRB->setChecked(true);
  }
  buttonBox->button(QDialogButtonBox::Ok)->setText(tr("Save"));
  connect(buttonBox, &QDialogButtonBox::accepted, this, &SaveDialog::onSubmit);
}

void SaveDialog::onSubmit() {
  std::set<PageId> pages;
  if (thisPageRB->isChecked()) {
    pages.insert(m_currentPage);
  } else if (allPagesRB->isChecked()) {
    pages = m_pages.selectAll();
  } else if (thisPageAndFollowersRB->isChecked()) {
    pages = m_pages.selectPagePlusFollowers(m_currentPage);
  } else if (thisEveryOtherRB->isChecked()) {
    pages = m_pages.selectThisPageAndFollowingEveryOther(m_currentPage);
  } else if (everyOtherRB->isChecked()) {
    pages = m_pages.selectEveryOther(m_currentPage);
  } else if (selectedPagesRB->isChecked()) {
    pages = m_selectedPages;
  } else if (everyOtherSelectedRB->isChecked()) {
    pages = m_pages.selectEveryOtherInSubsetFromPage(m_currentPage, m_selectedPages);
  }

  emit saveRequested(pages, clearOutputDirectoryCheckBox->isChecked());
  accept();
}

}  // namespace page_number
