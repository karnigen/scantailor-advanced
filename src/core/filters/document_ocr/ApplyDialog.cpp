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
  const bool applyParameters = purpose == Purpose::ApplyParameters;
  const bool rasterExport = purpose == Purpose::RasterExport;
  setWindowTitle(recognition       ? tr("Run Document OCR")
                 : applyParameters ? tr("Apply OCR settings")
                                   : tr("Export OCR input images"));

  auto* layout = new QVBoxLayout(this);
  auto* scopeBox = new QGroupBox(applyParameters ? tr("Apply to") : tr("Pages"), this);
  scopeBox->setToolTip(applyParameters ? tr("Choose which pages receive settings from the current page.")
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
    const QString method = recognitionMethod == RecognitionMethod::DocTR     ? tr("docTR")
                           : recognitionMethod == RecognitionMethod::Pero    ? tr("PERO")
                           : recognitionMethod == RecognitionMethod::Chandra ? tr("Chandra")
                                                                             : tr("Tesseract");
    m_skipExistingOcrResults = new QCheckBox(tr("Skip pages with an existing current %1 result").arg(method), this);
    m_skipExistingOcrResults->setObjectName(QStringLiteral("documentOcrSkipExistingResults"));
    m_skipExistingOcrResults->setChecked(true);
    if (recognitionMethod == RecognitionMethod::Chandra) {
      m_skipExistingOcrResults->setToolTip(
          tr("Skip pages with a Chandra result for this image without contacting the remote host.\n"
             "Changes to the remote model are not checked.\n"
             "Uncheck to retry; unchanged pages may still use the remote cache."));
    } else {
      m_skipExistingOcrResults->setToolTip(tr("Pages with a current result from %1 are skipped.\n"
                                              "Outdated pages are recognized again.\n"
                                              "Uncheck to replace existing results.")
                                               .arg(method));
    }
    layout->addWidget(m_skipExistingOcrResults);
    if (recognitionMethod == RecognitionMethod::Chandra) {
      auto* cacheHint = new QLabel(tr("Unchanged pages may be loaded from the remote Chandra cache."), this);
      cacheHint->setWordWrap(true);
      layout->addWidget(cacheHint);
    }
  }

  if (applyParameters) {
    auto* applyParametersBox = new QGroupBox(tr("Apply parameters"), this);
    auto* applyParametersLayout = new QVBoxLayout(applyParametersBox);
    m_applyOutputModel = new QCheckBox(tr("OCR output selection"), applyParametersBox);
    m_applyOutputModel->setObjectName(QStringLiteral("documentOcrApplyOutputModel"));
    m_applyOutputModel->setChecked(true);
    m_applyOutputModel->setToolTip(tr("Copy this page's OCR output choice to the target pages."));
    applyParametersLayout->addWidget(m_applyOutputModel);

    m_applyConfirmationState = new QCheckBox(tr("Confirmed state"), applyParametersBox);
    m_applyConfirmationState->setObjectName(QStringLiteral("documentOcrApplyConfirmationState"));
    m_applyConfirmationState->setToolTip(
        tr("Copy this page's confirmed or unconfirmed state to the target pages.\n"
           "Pages without current OCR text cannot be confirmed."));
    applyParametersLayout->addWidget(m_applyConfirmationState);
    layout->addWidget(applyParametersBox);
  }

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  buttons->button(QDialogButtonBox::Ok)
      ->setText(recognition       ? tr("Recognize")
                : applyParameters ? tr("Apply")
                                  : tr("Export"));
  buttons->button(QDialogButtonBox::Ok)
      ->setToolTip(recognition       ? tr("Start OCR on the selected pages.")
                   : applyParameters ? tr("Copy the selected parameters to the target pages.")
                                     : tr("Export the selected OCR input PNG images."));
  buttons->button(QDialogButtonBox::Cancel)->setToolTip(tr("Close without applying changes or starting the export."));
  layout->addWidget(buttons);
  if (applyParameters) {
    const auto updateApplyEnabled = [this, buttons] {
      buttons->button(QDialogButtonBox::Ok)
          ->setEnabled(m_applyConfirmationState->isChecked() || m_applyOutputModel->isChecked());
    };
    connect(m_applyConfirmationState, &QCheckBox::toggled, this, updateApplyEnabled);
    connect(m_applyOutputModel, &QCheckBox::toggled, this, updateApplyEnabled);
    updateApplyEnabled();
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

bool ApplyDialog::shouldApplyOutputModel() const {
  return m_applyOutputModel && m_applyOutputModel->isChecked();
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
