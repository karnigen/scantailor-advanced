// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "ApplyDialog.h"

#include <cassert>

#include "PageSelectionAccessor.h"
#include "ui_ApplyDialog.h"

namespace fix_orientation {
ApplyDialog::ApplyDialog(QWidget* parent, const PageId& curPage, const PageSelectionAccessor& pageSelectionAccessor)
    : QDialog(parent),
      m_ui(std::make_unique<Ui::ApplyDialog>()),
      m_pages(pageSelectionAccessor.allPages()),
      m_selectedPages(pageSelectionAccessor.selectedPages()),
      m_selectedRanges(pageSelectionAccessor.selectedRanges()),
      m_curPage(curPage),
      m_btnGroup(new QButtonGroup(this)) {
  m_ui->setupUi(this);
  m_btnGroup->addButton(m_ui->thisPageOnlyRB);
  m_btnGroup->addButton(m_ui->allPagesRB);
  m_btnGroup->addButton(m_ui->thisPageAndFollowersRB);
  m_btnGroup->addButton(m_ui->selectedPagesRB);
  m_btnGroup->addButton(m_ui->everyOtherRB);
  m_btnGroup->addButton(m_ui->thisEveryOtherRB);
  m_btnGroup->addButton(m_ui->everyOtherSelectedRB);
  if (m_selectedPages.size() <= 1) {
    m_ui->selectedPagesRB->setEnabled(false);
    m_ui->selectedPagesHint->setEnabled(false);
  } else {
    m_ui->selectedPagesRB->setChecked(true);
  }
  const bool contiguousSelection = m_selectedPages.size() > 1 && m_selectedRanges.size() == 1;
  m_ui->everyOtherSelectedRB->setEnabled(contiguousSelection);
  m_ui->everyOtherSelectedHint->setEnabled(contiguousSelection);

  connect(m_ui->buttonBox, SIGNAL(accepted()), this, SLOT(onSubmit()));
}

ApplyDialog::~ApplyDialog() = default;

void ApplyDialog::onSubmit() {
  std::set<PageId> pages;

  // thisPageOnlyRB is intentionally not handled.
  if (m_ui->allPagesRB->isChecked()) {
    m_pages.selectAll().swap(pages);
    emit appliedToAllPages(pages);
    accept();
    return;
  } else if (m_ui->thisPageAndFollowersRB->isChecked()) {
    m_pages.selectPagePlusFollowers(m_curPage).swap(pages);
  } else if (m_ui->selectedPagesRB->isChecked()) {
    emit appliedTo(m_selectedPages);
    accept();
    return;
  } else if (m_ui->everyOtherRB->isChecked()) {
    m_pages.selectEveryOther(m_curPage).swap(pages);
  } else if (m_ui->thisEveryOtherRB->isChecked()) {
    m_pages.selectThisPageAndFollowingEveryOther(m_curPage).swap(pages);
  } else if (m_ui->everyOtherSelectedRB->isChecked()) {
    assert(m_selectedRanges.size() == 1);
    const PageRange& range = m_selectedRanges.front();
    range.selectEveryOther(m_curPage).swap(pages);
  }

  emit appliedTo(pages);

  // We assume the default connection from accept() to accepted() was removed.
  accept();
}  // ApplyDialog::onSubmit
}  // namespace fix_orientation