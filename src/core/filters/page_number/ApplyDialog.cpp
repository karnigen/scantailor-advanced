// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "ApplyDialog.h"

#include <QPushButton>

#include "PageSelectionAccessor.h"

namespace page_number {

ApplyDialog::ApplyDialog(QWidget* parent,
                         const PageId& currentPage,
                         const PageSelectionAccessor& pageSelectionAccessor,
                         const Mode mode)
    : QDialog(parent),
      m_pages(pageSelectionAccessor.allPages()),
      m_currentPage(currentPage),
      m_selectedPages(pageSelectionAccessor.selectedPages()),
      m_scopeGroup(new QButtonGroup(this)),
      m_mode(mode) {
  setupUi(this);
  if (m_mode == Mode::RecognizePages) {
    setObjectName(QStringLiteral("pageNumberRecognitionDialog"));
    setWindowTitle(tr("Recognize page numbers"));
    scopeGroupBox->setTitle(tr("Recognize"));
    thisPageRB->setText(tr("This page only"));
    applyPartsGroupBox->hide();
    buttonBox->button(QDialogButtonBox::Ok)->setText(tr("Recognize"));
  }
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
  if (m_mode == Mode::ApplySettings) {
    auto* ok = buttonBox->button(QDialogButtonBox::Ok);
    const auto updateOk = [this, ok] {
      ok->setEnabled(applyRegionCheckBox->isChecked() || applyNoNumberCheckBox->isChecked()
                     || applyValidNumberCheckBox->isChecked());
    };
    for (QCheckBox* checkbox : {applyRegionCheckBox, applyNoNumberCheckBox, applyValidNumberCheckBox}) {
      connect(checkbox, &QCheckBox::toggled, this, updateOk);
    }
    updateOk();
  }
  connect(buttonBox, &QDialogButtonBox::accepted, this, &ApplyDialog::onSubmit);
}

void ApplyDialog::onSubmit() {
  const bool applyRegion = applyRegionCheckBox->isChecked();
  const bool applyNoNumber = applyNoNumberCheckBox->isChecked();
  const bool applyValidNumber = applyValidNumberCheckBox->isChecked();
  std::set<PageId> pages;
  bool allPages = false;

  if (allPagesRB->isChecked()) {
    m_pages.selectAll().swap(pages);
    allPages = true;
  } else if (thisPageAndFollowersRB->isChecked()) {
    m_pages.selectPagePlusFollowers(m_currentPage).swap(pages);
  } else if (selectedPagesRB->isChecked()) {
    pages = m_selectedPages;
  } else if (thisPageRB->isChecked()) {
    pages.insert(m_currentPage);
  } else if (thisEveryOtherRB->isChecked()) {
    m_pages.selectThisPageAndFollowingEveryOther(m_currentPage).swap(pages);
  } else if (everyOtherRB->isChecked()) {
    m_pages.selectEveryOther(m_currentPage).swap(pages);
  } else if (everyOtherSelectedRB->isChecked()) {
    m_pages.selectEveryOtherInSubsetFromPage(m_currentPage, m_selectedPages).swap(pages);
  }

  if (m_mode == Mode::RecognizePages) {
    if (!pages.empty()) {
      emit recognitionRequested(pages);
    }
  } else if (allPages) {
    emit appliedToAllPages(pages, applyRegion, applyNoNumber, applyValidNumber);
  } else if (!thisPageRB->isChecked()) {
    emit appliedTo(pages, applyRegion, applyNoNumber, applyValidNumber);
  }
  accept();
}

}  // namespace page_number
