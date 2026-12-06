// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "ApplyDialog.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

#include "PageSelectionAccessor.h"

namespace document_ocr {
namespace {
enum Scope {
  ThisPage,
  AllPages,
  ThisPageAndFollowing,
  ThisPageAndFollowingEveryOther,
  EveryOtherPage,
  SelectedPages,
  EveryOtherSelectedPage,
};
}

ApplyDialog::ApplyDialog(QWidget* parent,
                         const PageId& currentPage,
                         const PageSelectionAccessor& pageSelectionAccessor,
                         const Purpose purpose,
                         const bool currentConfirmation)
    : QDialog(parent),
      m_pages(pageSelectionAccessor.allPages()),
      m_currentPage(currentPage),
      m_selectedPages(pageSelectionAccessor.selectedPages()),
      m_scopeGroup(new QButtonGroup(this)) {
  setWindowModality(Qt::WindowModal);
  const bool recognition = purpose == Purpose::Recognition;
  const bool confirmation = purpose == Purpose::Confirmation;
  setWindowTitle(recognition    ? tr("Run Document OCR")
                 : confirmation ? tr("Apply page confirmation")
                                : tr("Export OCR input images"));

  auto* layout = new QVBoxLayout(this);
  auto* scopeBox = new QGroupBox(confirmation ? tr("Apply to") : tr("Pages"), this);
  layout->addWidget(scopeBox);
  auto* scopeLayout = new QVBoxLayout(scopeBox);
  const std::array<QString, 7> labels{
      tr("This page only"),
      tr("All pages"),
      tr("This page and the following ones"),
      tr("This page and the following every other page"),
      tr("Every other page"),
      tr("Selected pages"),
      tr("Every other selected page"),
  };
  for (int i = 0; i < static_cast<int>(m_scopeButtons.size()); ++i) {
    auto* button = new QRadioButton(labels.at(i), scopeBox);
    button->setObjectName(QStringLiteral("documentOcrScope%1").arg(i));
    m_scopeButtons.at(i) = button;
    scopeLayout->addWidget(button);
    m_scopeGroup->addButton(button, i);
  }
  m_scopeButtons.at(ThisPage)->setChecked(true);
  if (m_selectedPages.size() > 1) {
    m_scopeButtons.at(SelectedPages)->setEnabled(true);
    m_scopeButtons.at(EveryOtherSelectedPage)->setEnabled(true);
    m_scopeButtons.at(SelectedPages)->setChecked(true);
    auto* selectedHint = new QLabel(tr("Use Ctrl+Click / Shift+Click to select multiple pages."), scopeBox);
    scopeLayout->insertWidget(6, selectedHint);
    auto* everyOtherHint = new QLabel(tr("The current page will be included."), scopeBox);
    scopeLayout->insertWidget(8, everyOtherHint);
  } else {
    m_scopeButtons.at(SelectedPages)->setEnabled(false);
    m_scopeButtons.at(EveryOtherSelectedPage)->setEnabled(false);
  }

  if (confirmation) {
    m_confirmed = new QCheckBox(tr("Confirmed page"), this);
    m_confirmed->setObjectName(QStringLiteral("documentOcrConfirmationValue"));
    m_confirmed->setChecked(currentConfirmation);
    layout->addWidget(m_confirmed);
  }

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  buttons->button(QDialogButtonBox::Ok)
      ->setText(recognition    ? tr("Recognize")
                : confirmation ? tr("Apply")
                               : tr("Export"));
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::accepted, this, &ApplyDialog::submit);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

std::set<PageId> ApplyDialog::selectedPages() const {
  return m_pagesToApply;
}

bool ApplyDialog::confirmationValue() const {
  return m_confirmed && m_confirmed->isChecked();
}

void ApplyDialog::submit() {
  m_pagesToApply = resolveSelection();
  accept();
}

std::set<PageId> ApplyDialog::resolveSelection() const {
  std::set<PageId> pages;
  switch (m_scopeGroup->checkedId()) {
    case AllPages:
      pages = m_pages.selectAll();
      break;
    case ThisPageAndFollowing:
      pages = m_pages.selectPagePlusFollowers(m_currentPage);
      break;
    case ThisPageAndFollowingEveryOther:
      pages = m_pages.selectThisPageAndFollowingEveryOther(m_currentPage);
      break;
    case EveryOtherPage:
      pages = m_pages.selectEveryOther(m_currentPage);
      break;
    case SelectedPages:
      pages = m_selectedPages;
      break;
    case EveryOtherSelectedPage:
      pages = m_pages.selectEveryOtherInSubsetFromPage(m_currentPage, m_selectedPages);
      break;
    case ThisPage:
    default:
      pages.insert(m_currentPage);
      break;
  }
  return pages;
}
}  // namespace document_ocr
