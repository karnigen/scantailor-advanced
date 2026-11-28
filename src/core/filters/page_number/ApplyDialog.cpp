// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "ApplyDialog.h"

#include "PageSelectionAccessor.h"

namespace page_number {

ApplyDialog::ApplyDialog(QWidget* parent, const PageId& currentPage, const PageSelectionAccessor& pageSelectionAccessor)
    : QDialog(parent),
      m_pages(pageSelectionAccessor.allPages()),
      m_currentPage(currentPage),
      m_selectedPages(pageSelectionAccessor.selectedPages()),
      m_scopeGroup(new QButtonGroup(this)) {
  setupUi(this);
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
  }
  connect(buttonBox, &QDialogButtonBox::accepted, this, &ApplyDialog::onSubmit);
}

void ApplyDialog::onSubmit() {
  const bool applyRegion = applyRegionCheckBox->isChecked();
  const bool applyNoNumber = applyNoNumberCheckBox->isChecked();
  const bool applyDocumentNumber = applyDocumentNumberCheckBox->isChecked();
  std::set<PageId> pages;

  if (allPagesRB->isChecked()) {
    m_pages.selectAll().swap(pages);
    emit appliedToAllPages(pages, applyRegion, applyNoNumber, applyDocumentNumber);
  } else if (thisPageAndFollowersRB->isChecked()) {
    m_pages.selectPagePlusFollowers(m_currentPage).swap(pages);
    emit appliedTo(pages, applyRegion, applyNoNumber, applyDocumentNumber);
  } else if (selectedPagesRB->isChecked()) {
    emit appliedTo(m_selectedPages, applyRegion, applyNoNumber, applyDocumentNumber);
  } else if (thisEveryOtherRB->isChecked()) {
    m_pages.selectThisPageAndFollowingEveryOther(m_currentPage).swap(pages);
    emit appliedTo(pages, applyRegion, applyNoNumber, applyDocumentNumber);
  } else if (everyOtherRB->isChecked()) {
    m_pages.selectEveryOther(m_currentPage).swap(pages);
    emit appliedTo(pages, applyRegion, applyNoNumber, applyDocumentNumber);
  } else if (everyOtherSelectedRB->isChecked()) {
    m_pages.selectEveryOtherInSubsetFromPage(m_currentPage, m_selectedPages).swap(pages);
    emit appliedTo(pages, applyRegion, applyNoNumber, applyDocumentNumber);
  }
  accept();
}

}  // namespace page_number
