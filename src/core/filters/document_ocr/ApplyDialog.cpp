// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "ApplyDialog.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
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
                         const bool currentConfirmation,
                         QString rasterExportDirectory,
                         const RecognitionMethod recognitionMethod,
                         const OutputModel outputModel)
    : QDialog(parent),
      m_pages(pageSelectionAccessor.allPages()),
      m_currentPage(currentPage),
      m_selectedPages(pageSelectionAccessor.selectedPages()),
      m_scopeGroup(new QButtonGroup(this)),
      m_currentConfirmation(currentConfirmation),
      m_outputModel(outputModel) {
  setWindowModality(Qt::WindowModal);
  const bool recognition = purpose == Purpose::Recognition;
  const bool confirmation = purpose == Purpose::Confirmation;
  const bool rasterExport = purpose == Purpose::RasterExport;
  const bool outputModelSelection = purpose == Purpose::OutputModel;
  setWindowTitle(recognition            ? tr("Run Document OCR")
                 : confirmation         ? tr("Apply page confirmation")
                 : outputModelSelection ? tr("Apply OCR result to pages")
                                        : tr("Export OCR input images"));

  auto* layout = new QVBoxLayout(this);
  auto* scopeBox = new QGroupBox(confirmation || outputModelSelection ? tr("Apply to") : tr("Pages"), this);
  scopeBox->setToolTip(confirmation           ? tr("Choose which pages receive the current page's confirmation state.")
                       : outputModelSelection ? tr("Choose which pages should use the current OCR result for output.")
                                              : tr("Choose the pages to process."));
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
  const std::array<QString, 7> descriptions{
      tr("Process only the current page."),
      tr("Process every page in the project."),
      tr("Process the current page and all later pages."),
      tr("Process the current page, then every other later page."),
      tr("Process every other page, starting with the current page."),
      tr("Process the pages currently selected in the thumbnail list."),
      tr("Process every other selected page, starting with the current page."),
  };
  for (int i = 0; i < static_cast<int>(m_scopeButtons.size()); ++i) {
    auto* button = new QRadioButton(labels.at(i), scopeBox);
    button->setObjectName(QStringLiteral("documentOcrScope%1").arg(i));
    button->setToolTip(descriptions.at(i));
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
    selectedHint->setToolTip(tr("Select multiple thumbnails before opening this dialog."));
    scopeLayout->insertWidget(6, selectedHint);
    auto* everyOtherHint = new QLabel(tr("The current page will be included."), scopeBox);
    everyOtherHint->setToolTip(tr("Alternating selections begin with the current page."));
    scopeLayout->insertWidget(8, everyOtherHint);
  } else {
    m_scopeButtons.at(SelectedPages)->setEnabled(false);
    m_scopeButtons.at(EveryOtherSelectedPage)->setEnabled(false);
  }

  if (rasterExport) {
    auto* outputPath
        = new QLabel(tr("PNG files will be saved to: %1").arg(QDir::toNativeSeparators(rasterExportDirectory)), this);
    outputPath->setObjectName(QStringLiteral("documentOcrRasterExportOutputPath"));
    outputPath->setTextInteractionFlags(Qt::TextSelectableByMouse);
    outputPath->setWordWrap(true);
    outputPath->setToolTip(tr("Destination folder for the exported Project-DPI PNG images."));
    layout->addWidget(outputPath);

    m_clearExistingRasterPngs = new QCheckBox(tr("Delete existing PNG files in this folder before exporting"), this);
    m_clearExistingRasterPngs->setObjectName(QStringLiteral("documentOcrClearRasterExportPngs"));
    m_clearExistingRasterPngs->setToolTip(
        tr("Remove existing .png files from out/ocr_input before exporting.\n"
           "Other file types and subfolders are kept."));
    layout->addWidget(m_clearExistingRasterPngs);
  }

  if (recognition) {
    const QString method = recognitionMethod == RecognitionMethod::DocTR ? tr("docTR") : tr("Tesseract");
    m_skipExistingOcrResults = new QCheckBox(tr("Skip pages with an existing current %1 result").arg(method), this);
    m_skipExistingOcrResults->setObjectName(QStringLiteral("documentOcrSkipExistingResults"));
    m_skipExistingOcrResults->setChecked(true);
    m_skipExistingOcrResults->setToolTip(
        tr("Pages with a current result from %1 are skipped. Pages whose OCR no longer matches the current page "
           "image are recognized again. Uncheck to replace existing results.")
            .arg(method));
    layout->addWidget(m_skipExistingOcrResults);
  }

  if (confirmation || outputModelSelection) {
    auto* applyParametersBox = new QGroupBox(tr("Apply parameters"), this);
    auto* applyParametersLayout = new QVBoxLayout(applyParametersBox);
    if (confirmation) {
      m_applyConfirmationState = new QCheckBox(tr("Confirmation state"), applyParametersBox);
      m_applyConfirmationState->setObjectName(QStringLiteral("documentOcrApplyConfirmationState"));
      m_applyConfirmationState->setChecked(true);
      m_applyConfirmationState->setToolTip(
          tr("Copy this page's confirmed or unconfirmed state to the target pages.\n"
             "Pages without current OCR text remain unconfirmed."));
      applyParametersLayout->addWidget(m_applyConfirmationState);
    } else {
      auto* selectedOutput = new QLabel(tr("Use the %1 OCR result for output.")
                                            .arg(outputModel == OutputModel::DocTR ? tr("docTR") : tr("Tesseract")),
                                        applyParametersBox);
      selectedOutput->setObjectName(QStringLiteral("documentOcrOutputModelDescription"));
      selectedOutput->setWordWrap(true);
      selectedOutput->setToolTip(
          tr("Pages without a saved result from the selected OCR engine will have no text layer until OCR is run."));
      applyParametersLayout->addWidget(selectedOutput);
    }
    layout->addWidget(applyParametersBox);
  }

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  buttons->button(QDialogButtonBox::Ok)
      ->setText(recognition                            ? tr("Recognize")
                : confirmation || outputModelSelection ? tr("Apply")
                                                       : tr("Export"));
  buttons->button(QDialogButtonBox::Ok)
      ->setToolTip(recognition                            ? tr("Start OCR on the selected pages.")
                   : confirmation || outputModelSelection ? tr("Copy the selected parameters to the target pages.")
                                                          : tr("Export the selected OCR input PNG images."));
  buttons->button(QDialogButtonBox::Cancel)->setToolTip(tr("Close without applying changes or starting the export."));
  layout->addWidget(buttons);
  if (confirmation) {
    connect(m_applyConfirmationState, &QCheckBox::toggled, buttons->button(QDialogButtonBox::Ok),
            &QPushButton::setEnabled);
  }
  connect(buttons, &QDialogButtonBox::accepted, this, &ApplyDialog::submit);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

std::set<PageId> ApplyDialog::selectedPages() const {
  return m_pagesToApply;
}

bool ApplyDialog::confirmationValue() const {
  return m_currentConfirmation;
}

bool ApplyDialog::shouldApplyConfirmation() const {
  return m_applyConfirmationState && m_applyConfirmationState->isChecked();
}

OutputModel ApplyDialog::outputModel() const {
  return m_outputModel;
}

bool ApplyDialog::clearExistingRasterPngs() const {
  return m_clearExistingRasterPngs && m_clearExistingRasterPngs->isChecked();
}

bool ApplyDialog::skipExistingOcrResults() const {
  return m_skipExistingOcrResults && m_skipExistingOcrResults->isChecked();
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
