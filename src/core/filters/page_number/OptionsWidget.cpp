// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "OptionsWidget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>

#include "OcrEngine.h"
#include "PageSequence.h"
#include "ProjectPages.h"
#include "SequenceAnalyzer.h"
#include "Settings.h"

namespace page_number {

OptionsWidget::OptionsWidget(std::shared_ptr<Settings> settings, std::shared_ptr<ProjectPages> pages)
    : m_settings(std::move(settings)),
      m_pages(std::move(pages)),
      m_languageCombo(new QComboBox(this)),
      m_regionList(new QListWidget(this)),
      m_xSpin(new QDoubleSpinBox(this)),
      m_ySpin(new QDoubleSpinBox(this)),
      m_widthSpin(new QDoubleSpinBox(this)),
      m_heightSpin(new QDoubleSpinBox(this)),
      m_addRegionButton(new QPushButton(tr("Add region"), this)),
      m_removeRegionButton(new QPushButton(tr("Remove region"), this)),
      m_engineMessage(new QLabel(this)),
      m_resultMessage(new QLabel(this)),
      m_warningMessage(new QLabel(this)),
      m_manualNumber(new QLineEdit(this)),
      m_sectionStart(new QCheckBox(tr("Intentional numbering change (start a new section)"), this)),
      m_confirmNoNumber(new QCheckBox(tr("This page intentionally has no number"), this)),
      m_retryButton(new QPushButton(tr("Recognize this page again"), this)) {
  auto* layout = new QVBoxLayout(this);
  auto* form = new QFormLayout;
  layout->addLayout(form);

  QStringList languages = OcrEngine::availableLanguages(&m_languageDiscoveryError);
  if (!languages.contains(QStringLiteral("eng"))) {
    languages.prepend(QStringLiteral("eng"));
  }
  m_languageCombo->addItems(languages);
  form->addRow(tr("OCR language"), m_languageCombo);
  m_engineMessage->setWordWrap(true);
  layout->addWidget(m_engineMessage);

  m_regionList->setMaximumHeight(90);
  layout->addWidget(new QLabel(tr("Search regions (coordinates are percentages of the page):"), this));
  layout->addWidget(m_regionList);

  auto* regionButtons = new QHBoxLayout;
  regionButtons->addWidget(m_addRegionButton);
  regionButtons->addWidget(m_removeRegionButton);
  layout->addLayout(regionButtons);

  const auto configurePercentSpin = [](QDoubleSpinBox* spin) {
    spin->setRange(0.0, 100.0);
    spin->setDecimals(1);
    spin->setSingleStep(0.5);
    spin->setSuffix(QStringLiteral("%"));
  };
  configurePercentSpin(m_xSpin);
  configurePercentSpin(m_ySpin);
  configurePercentSpin(m_widthSpin);
  configurePercentSpin(m_heightSpin);
  m_widthSpin->setMinimum(0.1);
  m_heightSpin->setMinimum(0.1);
  form->addRow(tr("X"), m_xSpin);
  form->addRow(tr("Y"), m_ySpin);
  form->addRow(tr("Width"), m_widthSpin);
  form->addRow(tr("Height"), m_heightSpin);

  m_resultMessage->setWordWrap(true);
  m_resultMessage->setToolTip(
      tr("Confidence is Tesseract's OCR score from 0 to 100, not a calibrated probability. Low-confidence results are "
         "reported as text warnings; the toolbar's asterisk is a separate statistical-outlier highlight."));
  layout->addWidget(m_resultMessage);
  m_manualNumber->setValidator(new QIntValidator(0, 999999, m_manualNumber));
  form->addRow(tr("Confirmed page number"), m_manualNumber);
  layout->addWidget(m_confirmNoNumber);
  m_sectionStart->setToolTip(
      tr("Treat this page as the beginning of a new numbering section. This suppresses a sequence warning here and "
         "checks following page numbers from this number."));
  layout->addWidget(m_sectionStart);
  m_warningMessage->setWordWrap(true);
  layout->addWidget(m_warningMessage);
  layout->addWidget(m_retryButton);
  layout->addStretch(1);

  connect(m_languageCombo, &QComboBox::activated, this, [this](const int index) {
    const QString language = m_languageCombo->itemText(index);
    if (m_settings->setLanguage(language)) {
      emit reloadRequested();
    }
  });
  connect(m_regionList, &QListWidget::currentRowChanged, this, [this](const int) { updateRegionControls(); });
  connect(m_xSpin, &QDoubleSpinBox::valueChanged, this, [this] { saveCurrentRegion(); });
  connect(m_ySpin, &QDoubleSpinBox::valueChanged, this, [this] { saveCurrentRegion(); });
  connect(m_widthSpin, &QDoubleSpinBox::valueChanged, this, [this] { saveCurrentRegion(); });
  connect(m_heightSpin, &QDoubleSpinBox::valueChanged, this, [this] { saveCurrentRegion(); });
  connect(m_addRegionButton, &QPushButton::clicked, this, [this] { addRegion(); });
  connect(m_removeRegionButton, &QPushButton::clicked, this, [this] { removeRegion(); });
  connect(m_manualNumber, &QLineEdit::editingFinished, this, [this] {
    if (m_settings->setManualNumber(m_pageId, m_manualNumber->text())) {
      if (!m_manualNumber->text().isEmpty()) {
        const QSignalBlocker blocker(m_confirmNoNumber);
        m_confirmNoNumber->setChecked(false);
      }
      updateSummary();
      emit invalidateAllThumbnails();
    }
  });
  connect(m_sectionStart, &QCheckBox::toggled, this, [this](const bool confirmed) {
    m_settings->setConfirmedSectionStart(m_pageId, confirmed);
    populateRegions(m_regionList->currentRow());
    emit regionsChanged();
    updateResultMessage();
    updateSummary();
    emit invalidateAllThumbnails();
  });
  connect(m_confirmNoNumber, &QCheckBox::toggled, this, [this](const bool confirmed) {
    m_settings->setConfirmedNoNumber(m_pageId, confirmed);
    if (confirmed) {
      const QSignalBlocker blocker(m_manualNumber);
      m_manualNumber->clear();
    }
    updateSummary();
    emit invalidateAllThumbnails();
  });
  connect(m_retryButton, &QPushButton::clicked, this, [this] { retryRecognition(); });

  populateRegions(0);
}

void OptionsWidget::preUpdateUI(const PageId& pageId) {
  m_pageId = pageId;

  {
    const QSignalBlocker blocker(m_languageCombo);
    const QString language = m_settings->language();
    int index = m_languageCombo->findText(language);
    if (index < 0) {
      m_languageCombo->addItem(language);
      index = m_languageCombo->count() - 1;
    }
    m_languageCombo->setCurrentIndex(index);
  }
  populateRegions(m_regionList->currentRow());
  postUpdateUI();
}

void OptionsWidget::postUpdateUI() {
  const PageResult result = m_settings->pageResult(m_pageId);
  {
    const QSignalBlocker manualBlocker(m_manualNumber);
    const QSignalBlocker sectionBlocker(m_sectionStart);
    const QSignalBlocker noNumberBlocker(m_confirmNoNumber);
    m_manualNumber->setText(result.manualNumber);
    m_sectionStart->setChecked(result.confirmedSectionStart);
    m_confirmNoNumber->setChecked(result.confirmedNoNumber);
  }

  if (!result.errorMessage.isEmpty()) {
    m_engineMessage->setText(tr("OCR could not run: %1").arg(result.errorMessage));
  } else {
    m_engineMessage->setText(m_languageDiscoveryError.isEmpty()
                                 ? QString()
                                 : tr("Tesseract OCR is unavailable: %1").arg(m_languageDiscoveryError));
  }
  updateResultMessage();
  updateSummary();
}

std::vector<QRectF> OptionsWidget::regions() const {
  if (m_pageId.isNull()) {
    return m_settings->regions();
  }
  return m_settings->regionsForPage(m_pageId, m_pages->toPageSequence(PAGE_VIEW));
}

void OptionsWidget::populateRegions(const int selectedRow) {
  const std::vector<QRectF> currentRegions = regions();
  {
    const QSignalBlocker blocker(m_regionList);
    m_regionList->clear();
    for (std::size_t i = 0; i < currentRegions.size(); ++i) {
      const QRectF& region = currentRegions[i];
      m_regionList->addItem(tr("Region %1: %2%, %3%")
                                .arg(static_cast<int>(i + 1))
                                .arg(region.x() * 100.0, 0, 'f', 1)
                                .arg(region.y() * 100.0, 0, 'f', 1));
    }
    if (!currentRegions.empty()) {
      m_regionList->setCurrentRow(std::clamp(selectedRow, 0, static_cast<int>(currentRegions.size()) - 1));
    }
  }
  updateRegionControls();
}

void OptionsWidget::updateRegionControls() {
  const std::vector<QRectF> currentRegions = regions();
  const int row = m_regionList->currentRow();
  const bool hasSelection = row >= 0 && row < static_cast<int>(currentRegions.size());
  m_xSpin->setEnabled(hasSelection);
  m_ySpin->setEnabled(hasSelection);
  m_widthSpin->setEnabled(hasSelection);
  m_heightSpin->setEnabled(hasSelection);
  m_removeRegionButton->setEnabled(hasSelection);
  if (!hasSelection) {
    return;
  }

  const QRectF& region = currentRegions[static_cast<std::size_t>(row)];
  const QSignalBlocker xBlocker(m_xSpin);
  const QSignalBlocker yBlocker(m_ySpin);
  const QSignalBlocker widthBlocker(m_widthSpin);
  const QSignalBlocker heightBlocker(m_heightSpin);
  m_xSpin->setValue(region.x() * 100.0);
  m_ySpin->setValue(region.y() * 100.0);
  m_widthSpin->setValue(region.width() * 100.0);
  m_heightSpin->setValue(region.height() * 100.0);
}

void OptionsWidget::saveCurrentRegion() {
  std::vector<QRectF> currentRegions = regions();
  const int row = m_regionList->currentRow();
  if (row < 0 || row >= static_cast<int>(currentRegions.size())) {
    return;
  }

  const double x = std::clamp(m_xSpin->value() / 100.0, 0.0, 0.999);
  const double y = std::clamp(m_ySpin->value() / 100.0, 0.0, 0.999);
  const double width = std::clamp(m_widthSpin->value() / 100.0, 0.001, 1.0 - x);
  const double height = std::clamp(m_heightSpin->value() / 100.0, 0.001, 1.0 - y);
  const QRectF region(x, y, width, height);
  if (currentRegions[static_cast<std::size_t>(row)] == region) {
    return;
  }
  currentRegions[static_cast<std::size_t>(row)] = region;
  if (m_settings->setRegionsForPage(m_pageId, m_pages->toPageSequence(PAGE_VIEW), currentRegions)) {
    if (QListWidgetItem* item = m_regionList->item(row)) {
      item->setText(
          tr("Region %1: %2%, %3%").arg(row + 1).arg(region.x() * 100.0, 0, 'f', 1).arg(region.y() * 100.0, 0, 'f', 1));
    }
    emit regionsChanged();
    updateResultMessage();
    updateSummary();
    emit invalidateAllThumbnails();
  }
}

void OptionsWidget::addRegion() {
  std::vector<QRectF> currentRegions = regions();
  QRectF region(0.25, 0.035, 0.5, 0.05);
  if (!currentRegions.empty()) {
    region = currentRegions.back();
    region.moveTop(std::min(0.9, region.y() + region.height() + 0.02));
    region.setHeight(std::min(region.height(), 1.0 - region.y()));
  }
  currentRegions.push_back(region);
  if (m_settings->setRegionsForPage(m_pageId, m_pages->toPageSequence(PAGE_VIEW), currentRegions)) {
    populateRegions(static_cast<int>(currentRegions.size()) - 1);
    emit regionsChanged();
    updateResultMessage();
    updateSummary();
    emit invalidateAllThumbnails();
  }
}

void OptionsWidget::removeRegion() {
  std::vector<QRectF> currentRegions = regions();
  const int row = m_regionList->currentRow();
  if (row < 0 || row >= static_cast<int>(currentRegions.size())) {
    return;
  }
  currentRegions.erase(currentRegions.begin() + row);
  if (m_settings->setRegionsForPage(m_pageId, m_pages->toPageSequence(PAGE_VIEW), currentRegions)) {
    populateRegions(std::max(0, row - 1));
    emit regionsChanged();
    updateResultMessage();
    updateSummary();
    emit invalidateAllThumbnails();
  }
}

void OptionsWidget::updateResultMessage() {
  const PageResult result = m_settings->pageResult(m_pageId);
  if (!result.processed) {
    m_resultMessage->setText(tr("No current OCR result. Recognize this page to update it."));
  } else if (result.configurationRevision != m_settings->configurationRevision()) {
    m_resultMessage->setText(tr("Search settings changed. Recognize this page again to update the result."));
  } else if (result.recognizedNumber.isEmpty()) {
    m_resultMessage->setText(tr("No OCR number detected."));
  } else {
    m_resultMessage->setText(
        tr("OCR candidate: %1 (confidence %2%)").arg(result.recognizedNumber).arg(result.confidence, 0, 'f', 1));
  }
}

void OptionsWidget::updateSummary() {
  std::vector<PageObservation> observations;
  const PageSequence pageSequence = m_pages->toPageSequence(PAGE_VIEW);
  const std::uint64_t configurationRevision = m_settings->configurationRevision();
  std::size_t currentPageIndex = 0;
  bool currentPageFound = false;
  observations.reserve(static_cast<std::size_t>(std::distance(pageSequence.begin(), pageSequence.end())));
  for (const PageInfo& page : pageSequence) {
    if (page.id() == m_pageId) {
      currentPageIndex = observations.size();
      currentPageFound = true;
    }
    const PageResult result = m_settings->pageResult(page.id());
    const bool currentResult = result.processed && result.configurationRevision == configurationRevision;
    observations.push_back({currentResult ? result.recognizedNumber : QString(),
                            currentResult ? result.confidence : -1.0, result.manualNumber, result.confirmedSectionStart,
                            result.confirmedNoNumber, currentResult ? result.bounds.bottom() : 0.0});
  }

  QStringList messages;
  const std::vector<PageWarning> warnings = SequenceAnalyzer::analyze(observations);
  for (const PageWarning& warning : warnings) {
    if (!currentPageFound || warning.pageIndex != currentPageIndex) {
      continue;
    }
    switch (warning.kind) {
      case WarningKind::NoNumber:
        messages.push_back(tr("No number detected; confirm if this page is intentionally unnumbered."));
        break;
      case WarningKind::LowConfidence:
        messages.push_back(tr("Low OCR confidence; review or enter the page number."));
        break;
      case WarningKind::Gap:
        messages.push_back(tr("Possible missing number in the sequence."));
        break;
      case WarningKind::Duplicate:
        messages.push_back(tr("Repeated page number."));
        break;
      case WarningKind::OutOfOrder:
        messages.push_back(tr("Page number is out of sequence."));
        break;
      case WarningKind::SuggestedSectionStart:
        messages.push_back(tr("Possible new numbering section; confirm the section start if correct."));
        break;
      case WarningKind::BaselineOutlier:
        messages.push_back(tr("Page number baseline differs from neighboring pages."));
        break;
    }
  }
  m_warningMessage->setText(messages.join(QLatin1Char('\n')));
}

void OptionsWidget::retryRecognition() {
  m_settings->invalidateRecognition(m_pageId);
  updateResultMessage();
  emit reloadRequested();
}

}  // namespace page_number
