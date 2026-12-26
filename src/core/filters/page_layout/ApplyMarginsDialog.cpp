// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "ApplyMarginsDialog.h"

#include <cassert>

#include "PageSelectionAccessor.h"

namespace page_layout {
ApplyMarginsDialog::ApplyMarginsDialog(QWidget* parent,
                                       const PageId& curPage,
                                       const PageSelectionAccessor& pageSelectionAccessor,
                                       const bool canCopyDpiX,
                                       const bool canCopyDpiY)
    : QDialog(parent),
      m_pages(pageSelectionAccessor.allPages()),
      m_selectedPages(pageSelectionAccessor.selectedPages()),
      m_selectedRanges(pageSelectionAccessor.selectedRanges()),
      m_curPage(curPage),
      m_scopeGroup(new QButtonGroup(this)) {
  setupUi(this);
  applyDpiXCB->setEnabled(canCopyDpiX);
  applyDpiYCB->setEnabled(canCopyDpiY);
  m_scopeGroup->addButton(thisPageRB);
  m_scopeGroup->addButton(allPagesRB);
  m_scopeGroup->addButton(thisPageAndFollowersRB);
  m_scopeGroup->addButton(selectedPagesRB);
  m_scopeGroup->addButton(everyOtherRB);
  m_scopeGroup->addButton(thisEveryOtherRB);
  m_scopeGroup->addButton(everyOtherSelectedRB);

  if (m_selectedPages.size() <= 1) {
    selectedPagesRB->setEnabled(false);
    selectedPagesHint->setEnabled(false);
    everyOtherSelectedRB->setEnabled(false);
    everyOtherSelectedHint->setEnabled(false);
  } else {
    selectedPagesRB->setChecked(true);
  }

  connect(buttonBox, SIGNAL(accepted()), this, SLOT(onSubmit()));
}

ApplyMarginsDialog::~ApplyMarginsDialog() = default;

void ApplyMarginsDialog::onSubmit() {
  std::set<PageId> pages;

  const bool applyLeft = applyLeftCB->isChecked();
  const bool applyRight = applyRightCB->isChecked();
  const bool applyTop = applyTopCB->isChecked();
  const bool applyBottom = applyBottomCB->isChecked();
  const bool applyDpiX = applyDpiXCB->isChecked();
  const bool applyDpiY = applyDpiYCB->isChecked();

  // thisPageRB is intentionally not handled.
  if (allPagesRB->isChecked()) {
    m_pages.selectAll().swap(pages);
  } else if (thisPageAndFollowersRB->isChecked()) {
    m_pages.selectPagePlusFollowers(m_curPage).swap(pages);
  } else if (selectedPagesRB->isChecked()) {
    emit accepted(m_selectedPages, applyLeft, applyRight, applyTop, applyBottom, applyDpiX, applyDpiY);
    accept();
    return;
  } else if (everyOtherRB->isChecked()) {
    m_pages.selectEveryOther(m_curPage).swap(pages);
  } else if (thisEveryOtherRB->isChecked()) {
    m_pages.selectThisPageAndFollowingEveryOther(m_curPage).swap(pages);
  } else if (everyOtherSelectedRB->isChecked()) {
    assert(m_selectedRanges.size() == 1);
    const PageRange& range = m_selectedRanges.front();
    range.selectEveryOther(m_curPage).swap(pages);
  }

  emit accepted(pages, applyLeft, applyRight, applyTop, applyBottom, applyDpiX, applyDpiY);
  accept();
}
}  // namespace page_layout
