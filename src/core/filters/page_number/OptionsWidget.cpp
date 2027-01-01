// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "OptionsWidget.h"

#include <QApplication>
#include <QCheckBox>
#include <QCursor>
#include <QDir>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPalette>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>

#include "ApplicationSettings.h"
#include "ApplyDialog.h"
#include "CollapsibleGroupBox.h"
#include "OcrEngine.h"
#include "PageSequence.h"
#include "PathUtils.h"
#include "ProjectPages.h"
#include "RegionCoordinates.h"
#include "SaveDialog.h"
#include "SequenceAnalyzer.h"
#include "Settings.h"

namespace page_number {

class ElidedLabel final : public QLabel {
 public:
  explicit ElidedLabel(QWidget* parent) : QLabel(parent) {}

  void setFullText(const QString& text, const bool elide) {
    m_fullText = text;
    m_elide = elide;
    setWordWrap(!elide);
    updateDisplayedText();
  }

 protected:
  void resizeEvent(QResizeEvent* event) override {
    QLabel::resizeEvent(event);
    updateDisplayedText();
  }

  void changeEvent(QEvent* event) override {
    QLabel::changeEvent(event);
    if (event->type() == QEvent::FontChange) {
      updateDisplayedText();
    }
  }

 private:
  void updateDisplayedText() {
    const QString displayedText
        = m_elide ? fontMetrics().elidedText(m_fullText, Qt::ElideMiddle, contentsRect().width()) : m_fullText;
    if (QLabel::text() != displayedText) {
      QLabel::setText(displayedText);
    }
  }

  QString m_fullText;
  bool m_elide = false;
};

OptionsWidget::OptionsWidget(std::shared_ptr<Settings> settings,
                             std::shared_ptr<ProjectPages> pages,
                             const PageSelectionAccessor& pageSelectionAccessor)
    : m_settings(std::move(settings)),
      m_pages(std::move(pages)),
      m_pageSelectionAccessor(pageSelectionAccessor),
      m_autoRecognitionCheckBox(new QCheckBox(tr("Automatic OCR"), this)),
      m_processingIndicator(new QLabel(this)),
      m_filteredCharacters(new QLineEdit(this)),
      m_xSpin(new QDoubleSpinBox(this)),
      m_ySpin(new QDoubleSpinBox(this)),
      m_widthSpin(new QDoubleSpinBox(this)),
      m_heightSpin(new QDoubleSpinBox(this)),
      m_applyToButton(new QPushButton(tr("Apply to ..."), this)),
      m_changeOcrModelButton(new QPushButton(tr("Change..."), this)),
      m_engineMessage(new ElidedLabel(this)),
      m_resultMessage(new QLabel(this)),
      m_resultMessageTimer(new QTimer(this)),
      m_warningMessage(new QLabel(this)),
      m_statisticsMessage(new QLabel(this)),
      m_manualNumber(new QLineEdit(this)),
      m_validNumber(new QCheckBox(tr("Valid number"), this)),
      m_sectionStart(new QCheckBox(tr("New section"), this)),
      m_confirmNoNumber(new QCheckBox(tr("No number"), this)),
      m_recognizeButton(new QPushButton(tr("Recognize ..."), this)),
      m_cancelRecognitionButton(new QPushButton(tr("Cancel OCR"), this)),
      m_saveRegionButton(new QPushButton(tr("Save region..."), this)) {
  auto* layout = new QVBoxLayout(this);

  auto* recognitionGroup = new CollapsibleGroupBox(tr("Recognition"), this);
  recognitionGroup->setObjectName(QStringLiteral("pageNumberRecognitionGroup"));
  recognitionGroup->setToolTip(tr("Page number recognition and OCR controls."));
  auto* recognitionLayout = new QVBoxLayout(recognitionGroup);
  m_autoRecognitionCheckBox->setObjectName(QStringLiteral("automaticPageNumberRecognition"));
  m_recognizeButton->setObjectName(QStringLiteral("recognizePages"));
  m_cancelRecognitionButton->setObjectName(QStringLiteral("cancelPageNumberRecognition"));
  m_cancelRecognitionButton->setVisible(false);
  m_autoRecognitionCheckBox->setToolTip(
      tr("Run OCR when opening pages with no current result.\n"
         "Batch processing still recognizes pages without a current result.\n"
         "Leave this off while editing regions to keep page navigation responsive."));
  auto* recognitionForm = new QFormLayout;
  recognitionForm->setRowWrapPolicy(QFormLayout::WrapLongRows);
  recognitionLayout->addLayout(recognitionForm);

  auto* modelSelectorLayout = new QHBoxLayout;
  modelSelectorLayout->setContentsMargins(0, 0, 0, 0);
  modelSelectorLayout->setSpacing(6);
  m_engineMessage->setObjectName(QStringLiteral("pageNumberEngineMessage"));
  m_engineMessage->setTextFormat(Qt::PlainText);
  m_engineMessage->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  m_engineMessage->setMinimumWidth(0);
  modelSelectorLayout->addStretch(1);
  m_changeOcrModelButton->setObjectName(QStringLiteral("changePageNumberOcrModel"));
  m_changeOcrModelButton->setToolTip(tr("Change the page-number OCR model in Settings."));
  modelSelectorLayout->addWidget(m_changeOcrModelButton);
  m_processingIndicator->setObjectName(QStringLiteral("pageNumberProcessingIndicator"));
  m_processingIndicator->setFixedSize(12, 12);
  m_processingIndicator->setAccessibleName(tr("OCR status"));
  modelSelectorLayout->addWidget(m_processingIndicator, 0, Qt::AlignVCenter);
  recognitionForm->addRow(tr("Model"), modelSelectorLayout);
  connect(m_settings.get(), &Settings::ocrActivityChanged, this, &OptionsWidget::updateOcrIndicator,
          Qt::QueuedConnection);
  updateOcrIndicator();

  m_filteredCharacters->setObjectName(QStringLiteral("pageNumberFilteredCharacters"));
  m_filteredCharacters->setToolTip(
      tr("Project-wide filter: removes characters wherever they appear in OCR results.\n"
         "Leave empty to keep all characters.\n"
         "Manual page numbers are not filtered."));
  auto* filteredCharactersLayout = new QHBoxLayout;
  filteredCharactersLayout->setContentsMargins(0, 0, 0, 0);
  filteredCharactersLayout->setSpacing(6);
  filteredCharactersLayout->addWidget(m_filteredCharacters, 1);
  auto* defaultFilteredCharactersButton = new QPushButton(tr("Use default"), this);
  defaultFilteredCharactersButton->setObjectName(QStringLiteral("pageNumberFilteredCharactersDefault"));
  defaultFilteredCharactersButton->setToolTip(tr("Restore the default project-wide character filter."));
  filteredCharactersLayout->addWidget(defaultFilteredCharactersButton);
  recognitionForm->addRow(tr("Filter (all pages)"), filteredCharactersLayout);
  m_engineMessage->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  m_engineMessage->setMinimumWidth(0);
  auto* recognitionActionsLayout = new QHBoxLayout;
  recognitionActionsLayout->setContentsMargins(0, 0, 0, 0);
  recognitionActionsLayout->setSpacing(6);
  recognitionActionsLayout->addWidget(m_autoRecognitionCheckBox);
  recognitionActionsLayout->addWidget(m_engineMessage, 1);
  recognitionActionsLayout->addWidget(m_recognizeButton);
  recognitionActionsLayout->addWidget(m_cancelRecognitionButton);
  recognitionLayout->addLayout(recognitionActionsLayout);
  layout->addWidget(recognitionGroup);

  auto* regionGroup = new CollapsibleGroupBox(tr("Search region"), this);
  regionGroup->setObjectName(QStringLiteral("pageNumberSearchRegionGroup"));
  regionGroup->setToolTip(tr("Search region on the displayed page after margins, in percentages."));
  auto* regionLayout = new QVBoxLayout(regionGroup);
  auto* regionLabel = new QLabel(tr("Region (%):"), this);
  regionLabel->setToolTip(
      tr("Coordinates are percentages of the displayed page after margins.\n"
         "Drag inside the region to move it; drag a corner or edge to resize it.\n"
         "Focus the image and use arrow keys to move the region.\n"
         "Shift+arrow resizes it; Ctrl uses finer steps."));
  regionLayout->addWidget(regionLabel);
  auto* regionForm = new QFormLayout;
  regionForm->setRowWrapPolicy(QFormLayout::WrapLongRows);
  regionLayout->addLayout(regionForm);
  const auto configurePercentSpin = [](QDoubleSpinBox* spin) {
    spin->setMinimumWidth(160);
    spin->setRange(0.0, 100.0);
    spin->setDecimals(2);
    spin->setSingleStep(0.1);
    spin->setSuffix(QStringLiteral("%"));
  };
  configurePercentSpin(m_xSpin);
  configurePercentSpin(m_ySpin);
  configurePercentSpin(m_widthSpin);
  configurePercentSpin(m_heightSpin);
  m_xSpin->setObjectName(QStringLiteral("pageNumberRegionX"));
  m_ySpin->setObjectName(QStringLiteral("pageNumberRegionY"));
  m_widthSpin->setObjectName(QStringLiteral("pageNumberRegionWidth"));
  m_heightSpin->setObjectName(QStringLiteral("pageNumberRegionHeight"));
  m_widthSpin->setMinimum(0.1);
  m_heightSpin->setMinimum(0.1);
  regionForm->addRow(tr("X"), m_xSpin);
  regionForm->addRow(tr("Y"), m_ySpin);
  auto* widthLabel = new QLabel(tr("Width"), this);
  widthLabel->setObjectName(QStringLiteral("pageNumberRegionWidthLabel"));
  widthLabel->setToolTip(tr("Width of the search region, as a percentage of the page."));
  m_widthSpin->setToolTip(widthLabel->toolTip());
  regionForm->addRow(widthLabel, m_widthSpin);
  auto* heightLabel = new QLabel(tr("Height"), this);
  heightLabel->setObjectName(QStringLiteral("pageNumberRegionHeightLabel"));
  heightLabel->setToolTip(tr("Height of the search region, as a percentage of the page."));
  m_heightSpin->setToolTip(heightLabel->toolTip());
  regionForm->addRow(heightLabel, m_heightSpin);
  m_saveRegionButton->setObjectName(QStringLiteral("savePageNumberRegion"));
  m_regionOutputDirectoryDescription = tr("Output folder: not configured");
  m_saveRegionButton->setToolTip(
      tr("Save page-number region images without running OCR.\n%1").arg(m_regionOutputDirectoryDescription));
  m_saveRegionButton->setEnabled(false);
  m_applyToButton->setObjectName(QStringLiteral("applyPageNumberRegion"));
  auto* regionActionsLayout = new QHBoxLayout;
  regionActionsLayout->addWidget(m_saveRegionButton, 1);
  regionActionsLayout->addWidget(m_applyToButton, 1);
  regionLayout->addLayout(regionActionsLayout);
  layout->addWidget(regionGroup);

  auto* verificationGroup = new CollapsibleGroupBox(tr("Verify"), this);
  verificationGroup->setObjectName(QStringLiteral("pageNumberVerificationGroup"));
  verificationGroup->setToolTip(
      tr("Thumbnail colors:\n"
         "Green = confirmed; blue = current OCR; gray = old OCR.\n"
         "Red = unconfirmed manual number; purple = no OCR result.\n"
         "! = warning."));
  auto* verificationLayout = new QVBoxLayout(verificationGroup);
  m_resultMessage->setWordWrap(true);
  m_resultMessage->setObjectName(QStringLiteral("pageNumberResultMessage"));
  m_resultMessage->setTextFormat(Qt::RichText);
  m_resultMessageTimer->setObjectName(QStringLiteral("pageNumberResultMessageTimer"));
  m_resultMessageTimer->setSingleShot(true);
  m_resultMessageTimer->setInterval(1500);
  connect(m_resultMessageTimer, &QTimer::timeout, this, &OptionsWidget::updateResultMessage);
  m_resultMessage->setToolTip(
      tr("Tesseract confidence is an OCR score from 0 to 100, not a calibrated probability.\n"
         "Ollama does not provide a confidence score.\n"
         "Low-confidence results are reported as text warnings.\n"
         "The toolbar's six-spoked icon separately highlights statistical outliers."));
  verificationLayout->addWidget(m_resultMessage);
  m_manualNumber->setObjectName(QStringLiteral("confirmedPageNumberEdit"));
  m_manualNumber->setValidator(new QRegularExpressionValidator(
      QRegularExpression(QStringLiteral("[\\p{L}\\p{N}\\p{M}\\p{P}\\p{S}]{0,32}")), m_manualNumber));
  auto* verificationForm = new QFormLayout;
  verificationLayout->addLayout(verificationForm);
  verificationForm->addRow(tr("Page number"), m_manualNumber);
  m_manualNumber->setToolTip(tr("Confirm or manually enter this page's printed number."));
  m_validNumber->setObjectName(QStringLiteral("validPageNumber"));
  m_validNumber->setToolTip(
      tr("Confirm this page's number.\n"
         "Confirmed numbers are not replaced by OCR, even if the search region or OCR settings change."));
  verificationLayout->addWidget(m_validNumber);
  m_confirmNoNumber->setObjectName(QStringLiteral("confirmedNoPageNumber"));
  verificationLayout->addWidget(m_confirmNoNumber);
  m_sectionStart->setToolTip(
      tr("Treat this page as the beginning of a new numbering section.\n"
         "This suppresses a sequence warning here and checks following page numbers from this number."));
  m_confirmNoNumber->setToolTip(tr("Confirm that this page intentionally has no printed page number. OCR skips it."));
  verificationLayout->addWidget(m_sectionStart);
  m_warningMessage->setObjectName(QStringLiteral("pageNumberWarningMessage"));
  m_warningMessage->setWordWrap(true);
  verificationLayout->addWidget(m_warningMessage);
  layout->addWidget(verificationGroup);

  auto* statisticsGroup = new CollapsibleGroupBox(tr("Stats"), this);
  statisticsGroup->setObjectName(QStringLiteral("pageNumberStatisticsGroup"));
  statisticsGroup->setToolTip(tr("Page-number recognition and verification statistics."));
  auto* statisticsLayout = new QVBoxLayout(statisticsGroup);
  m_statisticsMessage->setObjectName(QStringLiteral("pageNumberStatistics"));
  m_statisticsMessage->setTextFormat(Qt::RichText);
  m_statisticsMessage->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
  m_statisticsMessage->setWordWrap(true);
  statisticsLayout->addWidget(m_statisticsMessage);
  layout->addWidget(statisticsGroup);

  layout->addStretch(1);

  connect(m_statisticsMessage, &QLabel::linkActivated, this, &OptionsWidget::showStatisticsPages);
  connect(m_changeOcrModelButton, &QPushButton::clicked, this, &OptionsWidget::pageNumberOcrSettingsRequested);
  const auto finishFilteredCharactersChange = [this](const QString& previousValue) {
    const QString currentValue = m_settings->filteredCharacters();
    {
      const QSignalBlocker blocker(m_filteredCharacters);
      m_filteredCharacters->setText(currentValue);
    }
    if (previousValue == currentValue) {
      return;
    }
    updateResultMessage();
    updateSummary();
    emit projectSettingsChanged();
    emit invalidateAllThumbnails();
  };
  connect(m_filteredCharacters, &QLineEdit::editingFinished, this, [this, finishFilteredCharactersChange] {
    const QString previousValue = m_settings->filteredCharacters();
    m_settings->setFilteredCharacters(m_filteredCharacters->text());
    finishFilteredCharactersChange(previousValue);
  });
  connect(defaultFilteredCharactersButton, &QPushButton::clicked, this, [this, finishFilteredCharactersChange] {
    const QString previousValue = m_settings->filteredCharacters();
    m_settings->setFilteredCharacters(OcrEngine::defaultFilteredCharacters());
    finishFilteredCharactersChange(previousValue);
  });
  connect(m_autoRecognitionCheckBox, &QCheckBox::toggled, this, [this](const bool enabled) {
    m_settings->setAutomaticRecognitionEnabled(enabled);
    emit projectSettingsChanged();
    emit reloadRequested();
  });
  connect(m_xSpin, &QDoubleSpinBox::valueChanged, this, [this] { saveCurrentRegion(); });
  connect(m_ySpin, &QDoubleSpinBox::valueChanged, this, [this] { saveCurrentRegion(); });
  connect(m_widthSpin, &QDoubleSpinBox::valueChanged, this, [this] { saveCurrentRegion(); });
  connect(m_heightSpin, &QDoubleSpinBox::valueChanged, this, [this] { saveCurrentRegion(); });
  connect(m_applyToButton, &QPushButton::clicked, this, &OptionsWidget::showApplyToDialog);
  connect(m_manualNumber, &QLineEdit::editingFinished, this, [this] {
    if (m_settings->pageResult(m_pageId).manualNumber == m_manualNumber->text()) {
      return;
    }
    if (m_settings->setManualNumber(m_pageId, m_manualNumber->text())) {
      if (!m_manualNumber->text().isEmpty()) {
        const QSignalBlocker noNumberBlocker(m_confirmNoNumber);
        m_confirmNoNumber->setChecked(false);
      }
      const QSignalBlocker validBlocker(m_validNumber);
      m_validNumber->setChecked(m_settings->pageResult(m_pageId).confirmedNumber);
      updateResultMessage();
      updateSummary();
      emit invalidateAllThumbnails();
    }
  });
  connect(m_validNumber, &QCheckBox::toggled, this, [this](const bool confirmed) {
    if (!m_settings->setNumberConfirmed(m_pageId, confirmed)) {
      const QSignalBlocker blocker(m_validNumber);
      m_validNumber->setChecked(false);
      m_resultMessageTimer->stop();
      m_resultMessage->setText(tr("No number to confirm"));
      m_resultMessage->setToolTip(tr("Enter a page number or recognize one before confirming it."));
      return;
    }
    if (confirmed) {
      const QSignalBlocker blocker(m_confirmNoNumber);
      m_confirmNoNumber->setChecked(false);
    }
    updateResultMessage();
    updateSummary();
    emit projectSettingsChanged();
    emit invalidateAllThumbnails();
  });
  connect(m_sectionStart, &QCheckBox::toggled, this, [this](const bool confirmed) {
    m_settings->setConfirmedSectionStart(m_pageId, confirmed);
    updateRegionControls();
    emit regionsChanged();
    updateResultMessage();
    updateSummary();
    emit invalidateAllThumbnails();
  });
  connect(m_confirmNoNumber, &QCheckBox::toggled, this, [this](const bool confirmed) {
    m_settings->setConfirmedNoNumber(m_pageId, confirmed);
    if (confirmed) {
      const QSignalBlocker manualBlocker(m_manualNumber);
      const QSignalBlocker validBlocker(m_validNumber);
      m_manualNumber->clear();
      m_validNumber->setChecked(false);
    }
    updateResultMessage();
    updateSummary();
    emit invalidateAllThumbnails();
  });
  connect(m_recognizeButton, &QPushButton::clicked, this, &OptionsWidget::showRecognitionDialog);
  connect(m_cancelRecognitionButton, &QPushButton::clicked, this, &OptionsWidget::pageNumberRecognitionCanceled);
  connect(m_saveRegionButton, &QPushButton::clicked, this, &OptionsWidget::showSaveDialog);
}

void OptionsWidget::preUpdateUI(const PageId& pageId) {
  m_pageId = pageId;
  m_hasImageTransform = false;
  m_saveRegionButton->setEnabled(false);
  for (QDoubleSpinBox* spin : {m_xSpin, m_ySpin, m_widthSpin, m_heightSpin}) {
    spin->setEnabled(false);
  }
  {
    const QSignalBlocker blocker(m_autoRecognitionCheckBox);
    m_autoRecognitionCheckBox->setChecked(m_settings->automaticRecognitionEnabled());
  }
  {
    const QSignalBlocker blocker(m_filteredCharacters);
    m_filteredCharacters->setText(m_settings->filteredCharacters());
  }
  updateRegionControls();
  postUpdateUI();
}

void OptionsWidget::refreshPageNumberOcrModel() {
  updateResultMessage();
  updateSummary();
}

void OptionsWidget::setOutputDirectory(const QString& outputDirectory, const QString& projectDirectory) {
  if (outputDirectory.isEmpty()) {
    m_regionOutputDirectoryDescription = tr("Output folder: not configured");
  } else {
    const QString regionOutputDirectory = QDir(outputDirectory).absoluteFilePath(QStringLiteral("num_reg"));
    QString displayPath = QDir::toNativeSeparators(regionOutputDirectory);
    bool relativeToProject = false;
    if (!projectDirectory.isEmpty()) {
      const QString relativePath = QDir(QDir(projectDirectory).absolutePath()).relativeFilePath(regionOutputDirectory);
      const QString nativeRelativePath = QDir::toNativeSeparators(relativePath);
      if (!nativeRelativePath.isEmpty() && nativeRelativePath.size() < displayPath.size()) {
        displayPath = nativeRelativePath;
        relativeToProject = true;
      }
    }
    m_regionOutputDirectoryDescription = relativeToProject
                                             ? tr("Output folder (relative to project): %1").arg(displayPath)
                                             : tr("Output folder: %1").arg(displayPath);
  }
  m_saveRegionButton->setToolTip(
      tr("Save page-number region images without running OCR.\n%1").arg(m_regionOutputDirectoryDescription));
}

void OptionsWidget::postUpdateUI() {
  updateRegionControls();
  const PageResult result = m_settings->pageResult(m_pageId);
  {
    const QSignalBlocker manualBlocker(m_manualNumber);
    const QSignalBlocker sectionBlocker(m_sectionStart);
    const QSignalBlocker noNumberBlocker(m_confirmNoNumber);
    const QSignalBlocker validBlocker(m_validNumber);
    m_manualNumber->setText(result.manualNumber);
    m_sectionStart->setChecked(result.confirmedSectionStart);
    m_confirmNoNumber->setChecked(result.confirmedNoNumber);
    m_validNumber->setChecked(result.confirmedNumber);
  }

  updateResultMessage();
  updateSummary();
}

void OptionsWidget::updateOcrIndicator() {
  const bool active = m_settings->ocrActive();
  m_processingIndicator->setStyleSheet(
      active ? QStringLiteral("QLabel { background-color: #ff9f1c; border: 1px solid #e67e00; border-radius: 6px; }")
             : QStringLiteral("QLabel { background-color: #b0b0b0; border: 1px solid #777777; border-radius: 6px; }"));
  m_processingIndicator->setToolTip(active ? tr("OCR is running.") : tr("OCR is not running."));
  m_processingIndicator->setAccessibleDescription(m_processingIndicator->toolTip());
}

void OptionsWidget::setManualRecognitionActive(const bool active) {
  m_recognizeButton->setEnabled(!active);
  m_recognizeButton->setText(active ? tr("OCR running...") : tr("Recognize ..."));
  m_recognizeButton->setToolTip(active ? tr("Page number OCR is running or queued. Please wait.") : QString());
  m_cancelRecognitionButton->setToolTip(
      tr("Page number OCR is running or queued. Cancel the current and queued requests."));
  m_cancelRecognitionButton->setVisible(active);
}

void OptionsWidget::setCurrentImageTransform(const QSize& originalImageSize,
                                             const QTransform& imageToFiltered,
                                             const QRectF& filteredBounds) {
  m_originalImageSize = originalImageSize;
  m_imageToFiltered = imageToFiltered;
  m_filteredBounds = filteredBounds;
  m_hasImageTransform = !originalImageSize.isEmpty() && !filteredBounds.isEmpty();
  m_saveRegionButton->setEnabled(m_hasImageTransform);
  for (QDoubleSpinBox* spin : {m_xSpin, m_ySpin, m_widthSpin, m_heightSpin}) {
    spin->setEnabled(m_hasImageTransform);
  }
  updateRegionControls();
}

QRectF OptionsWidget::region() const {
  if (!m_hasImageTransform) {
    return {};
  }
  const QPolygonF originalRegion = m_settings->regionPolygonForPage(m_pageId, m_pages->toPageSequence(PAGE_VIEW));
  return originalToFilteredRegion(originalRegion, m_originalImageSize, m_imageToFiltered, m_filteredBounds)
      .value_or(QRectF());
}

void OptionsWidget::setRegionFromView(const QRectF& region) {
  saveRegion(region);
}

void OptionsWidget::updateRegionControls() {
  const QRectF pageRegion = region();
  const QSignalBlocker xBlocker(m_xSpin);
  const QSignalBlocker yBlocker(m_ySpin);
  const QSignalBlocker widthBlocker(m_widthSpin);
  const QSignalBlocker heightBlocker(m_heightSpin);
  m_xSpin->setValue(pageRegion.x() * 100.0);
  m_ySpin->setValue(pageRegion.y() * 100.0);
  m_widthSpin->setValue(pageRegion.width() * 100.0);
  m_heightSpin->setValue(pageRegion.height() * 100.0);
}

void OptionsWidget::saveCurrentRegion() {
  const double x = std::clamp(m_xSpin->value() / 100.0, 0.0, 0.999);
  const double y = std::clamp(m_ySpin->value() / 100.0, 0.0, 0.999);
  const double width = std::clamp(m_widthSpin->value() / 100.0, 0.001, 1.0 - x);
  const double height = std::clamp(m_heightSpin->value() / 100.0, 0.001, 1.0 - y);
  saveRegion(QRectF(x, y, width, height));
}

void OptionsWidget::saveRegion(const QRectF& region) {
  if (m_pageId.isNull() || !m_hasImageTransform || !Settings::isValidRegion(region) || this->region() == region) {
    return;
  }
  const std::optional<QPolygonF> originalRegion
      = filteredToOriginalRegion(region, m_originalImageSize, m_imageToFiltered, m_filteredBounds);
  if (!originalRegion || !m_settings->setRegionForPage(m_pageId, *originalRegion)) {
    QMessageBox::warning(this, tr("Page number region"), tr("The region could not be mapped to the original page."));
    updateRegionControls();
    return;
  }
  updateRegionControls();
  emit regionsChanged();
  updateResultMessage();
  updateSummary();
  emit invalidateAllThumbnails();
}

void OptionsWidget::updateResultMessage() {
  m_resultMessageTimer->stop();
  const PageResult result = m_settings->pageResult(m_pageId);
  const bool current = result.processed && result.configurationRevision == m_settings->configurationRevision()
                       && result.regionRevision == m_settings->regionRevision(m_pageId);
  const bool ocrFailed = current && !result.confirmedNoNumber && !result.errorMessage.isEmpty();
  QFont engineFont = m_engineMessage->font();
  engineFont.setBold(ocrFailed);
  m_engineMessage->setFont(engineFont);
  m_engineMessage->setFrameShape(ocrFailed ? QFrame::StyledPanel : QFrame::NoFrame);
  m_engineMessage->setMargin(ocrFailed ? 6 : 0);
  const QString model = ApplicationSettings::getInstance().getPageNumberOcrModel();
  const QString modelName = model.section(QLatin1Char('/'), -1);
  const QString displayName = model.contains(QLatin1Char('/')) ? QStringLiteral(".../%1").arg(modelName) : modelName;
  m_changeOcrModelButton->setText(displayName);
  m_changeOcrModelButton->setToolTip(tr("Change the page-number OCR model in Settings. Current model: %1").arg(model));
  if (ocrFailed) {
    m_engineMessage->setFullText(tr("OCR failed: %1").arg(result.errorMessage), false);
    m_engineMessage->setToolTip(
        QStringLiteral("<p>%1</p>").arg(tr("OCR could not run: %1").arg(result.errorMessage).toHtmlEscaped()));
  } else {
    m_engineMessage->setFullText(QString(), false);
    m_engineMessage->setToolTip(QString());
  }
  const bool manuallySet = !result.manualNumber.isEmpty();
  const QString displayNumber = result.confirmedNoNumber ? QString()
                                : manuallySet            ? result.manualNumber
                                                         : result.recognizedNumber;
  emit resultChanged(current && !result.confirmedNoNumber ? result.bounds : QRectF(), displayNumber, manuallySet);
  if (result.confirmedNoNumber) {
    m_resultMessage->setText(tr("No number confirmed"));
    m_resultMessage->setToolTip(tr("This page is marked as having no number and will be skipped by OCR."));
  } else if (!current && !result.recognizedNumber.isEmpty()) {
    const QString number = QStringLiteral("<b><big>%1</big></b>").arg(result.recognizedNumber.toHtmlEscaped());
    m_resultMessage->setText(result.confirmedNumber ? tr("Confirmed: %1").arg(number) : tr("Old OCR: %1").arg(number));
    m_resultMessage->setToolTip(result.confirmedNumber
                                    ? tr("The confirmed number remains valid after search settings change.")
                                    : tr("This OCR candidate is from older search settings. Confirm it or rerun OCR."));
  } else if (!result.processed) {
    m_resultMessage->setText(tr("No OCR result"));
    m_resultMessage->setToolTip(tr("Recognize this page or run batch processing to get a current OCR result."));
  } else if (result.configurationRevision != m_settings->configurationRevision()
             || result.regionRevision != m_settings->regionRevision(m_pageId)) {
    m_resultMessage->setText(tr("Settings changed"));
    m_resultMessage->setToolTip(tr("Search settings changed. Recognize this page or run batch processing."));
  } else if (ocrFailed) {
    m_resultMessage->setText(tr("OCR failed"));
    m_resultMessage->setToolTip(m_engineMessage->toolTip());
  } else if (result.recognizedNumber.isEmpty()) {
    m_resultMessage->setText(tr("No number detected"));
    m_resultMessage->setToolTip(tr("OCR did not detect a page number in the selected region."));
  } else if (result.confidence < 0.0) {
    const QString emphasizedNumber
        = QStringLiteral("<b><big>%1</big></b>").arg(result.recognizedNumber.toHtmlEscaped());
    m_resultMessage->setText(tr("OCR candidate: %1").arg(emphasizedNumber));
    m_resultMessage->setToolTip(tr("Review the OCR candidate and confirm or correct the page number."));
  } else {
    const QString emphasizedNumber
        = QStringLiteral("<b><big>%1</big></b>").arg(result.recognizedNumber.toHtmlEscaped());
    m_resultMessage->setText(
        tr("OCR candidate: %1 (confidence %2%)").arg(emphasizedNumber).arg(result.confidence, 0, 'f', 1));
    m_resultMessage->setToolTip(
        tr("Review the OCR candidate and confidence, then confirm or correct the page number."));
  }
}

void OptionsWidget::showTemporaryResultMessage(const QString& message, const QString& toolTip) {
  m_resultMessage->setText(message);
  m_resultMessage->setToolTip(toolTip);
  m_resultMessageTimer->start();
}

void OptionsWidget::updateSummary() {
  std::vector<PageObservation> observations;
  const PageSequence pageSequence = m_pages->toPageSequence(PAGE_VIEW);
  const std::uint64_t configurationRevision = m_settings->configurationRevision();
  std::size_t currentPageIndex = 0;
  bool currentPageFound = false;
  int recognizedCount = 0;
  int manualCount = 0;
  int undeterminedCount = 0;
  int errorCount = 0;
  bool currentPageHasOcrError = false;
  std::array<std::vector<StatisticsPage>, StatisticsCategoryCount> statisticsPages;
  observations.reserve(static_cast<std::size_t>(std::distance(pageSequence.begin(), pageSequence.end())));
  for (const PageInfo& page : pageSequence) {
    if (page.id() == m_pageId) {
      currentPageIndex = observations.size();
      currentPageFound = true;
    }
    const PageResult result = m_settings->pageResult(page.id());
    const bool currentResult = result.processed && result.configurationRevision == configurationRevision
                               && result.regionRevision == m_settings->regionRevision(page.id());
    if (page.id() == m_pageId) {
      currentPageHasOcrError = currentResult && !result.errorMessage.isEmpty();
    }
    if (!result.confirmedNoNumber) {
      const StatisticsPage statisticsPage{page.id(), observations.size() + 1};
      if (!result.manualNumber.isEmpty()) {
        ++manualCount;
        statisticsPages[Manual].push_back(statisticsPage);
      } else if (currentResult && !result.errorMessage.isEmpty()) {
        ++errorCount;
        statisticsPages[Errors].push_back(statisticsPage);
      } else if ((currentResult || result.confirmedNumber) && !result.recognizedNumber.isEmpty()) {
        ++recognizedCount;
        statisticsPages[Recognized].push_back(statisticsPage);
      } else {
        ++undeterminedCount;
        statisticsPages[Unknown].push_back(statisticsPage);
      }
    }
    observations.push_back({currentResult || result.confirmedNumber ? result.recognizedNumber : QString(),
                            currentResult && !result.confirmedNumber ? result.confidence : -1.0, result.manualNumber,
                            result.confirmedSectionStart, result.confirmedNoNumber,
                            currentResult ? result.bounds.bottom() : 0.0, currentResult && !result.bounds.isNull()});
  }

  QStringList messages;
  QStringList warningDetails;
  const std::vector<PageWarning> warnings = SequenceAnalyzer::analyze(observations);
  std::vector<bool> warningPages(observations.size(), false);
  std::size_t missingNumberCount = 0;
  for (const PageWarning& warning : warnings) {
    if (warning.pageIndex < warningPages.size()) {
      warningPages[warning.pageIndex] = true;
      if (warning.kind == WarningKind::Gap && warning.missingNumberCount > 0) {
        statisticsPages[Missing].push_back(
            {pageSequence.pageAt(warning.pageIndex).id(), warning.pageIndex + 1, warning.missingNumberCount});
      }
    }
    missingNumberCount += warning.missingNumberCount;
    if (!currentPageFound || warning.pageIndex != currentPageIndex) {
      continue;
    }
    switch (warning.kind) {
      case WarningKind::NoNumber:
        if (currentPageHasOcrError) {
          messages.push_back(tr("OCR failed"));
          warningDetails.push_back(tr("OCR failed; see the error in Recognition."));
        } else {
          messages.push_back(tr("No number"));
          warningDetails.push_back(tr("No number detected; confirm if this page is intentionally unnumbered."));
        }
        break;
      case WarningKind::LowConfidence:
        messages.push_back(tr("Low confidence"));
        warningDetails.push_back(tr("Low OCR confidence; review or enter the page number."));
        break;
      case WarningKind::Gap:
        messages.push_back(tr("Sequence gap"));
        warningDetails.push_back(tr("Possible missing number in the sequence."));
        break;
      case WarningKind::Duplicate:
        messages.push_back(tr("Duplicate number"));
        warningDetails.push_back(tr("Repeated page number."));
        break;
      case WarningKind::OutOfOrder:
        messages.push_back(tr("Out of order"));
        warningDetails.push_back(tr("Page number is out of sequence."));
        break;
      case WarningKind::SuggestedSectionStart:
        messages.push_back(tr("Possible new section"));
        warningDetails.push_back(tr("Possible new numbering section; confirm the section start if correct."));
        break;
      case WarningKind::BaselineOutlier:
        messages.push_back(tr("Baseline differs"));
        warningDetails.push_back(tr("Page number baseline differs from neighboring pages."));
        break;
    }
  }
  m_warningMessage->setText(messages.join(QLatin1Char('\n')));
  m_warningMessage->setToolTip(warningDetails.join(QLatin1Char('\n')));
  for (std::size_t index = 0; index < warningPages.size(); ++index) {
    if (warningPages[index]) {
      statisticsPages[Warnings].push_back({pageSequence.pageAt(index).id(), index + 1});
    }
  }
  m_statisticsPages = std::move(statisticsPages);
  const int warningPageCount = static_cast<int>(std::count(warningPages.begin(), warningPages.end(), true));
  const QString linkColor = QApplication::palette().color(QPalette::Link).name();
  const auto statisticsRow = [&](const QString& label, const QString& count, const QString& category,
                                 const bool hasPages, const bool prominent = false) {
    QString labelHtml = label.toHtmlEscaped();
    QString countHtml = count.toHtmlEscaped();
    if (prominent) {
      labelHtml = QStringLiteral("<b><big>%1</big></b>").arg(labelHtml);
      countHtml = QStringLiteral("<b><big>%1</big></b>").arg(countHtml);
    }
    if (hasPages) {
      labelHtml = QStringLiteral("<a href=\"%1\" style=\"color:%2;\">%3</a>").arg(category, linkColor, labelHtml);
      countHtml = QStringLiteral("<a href=\"%1\" style=\"color:%2;\">%3</a>").arg(category, linkColor, countHtml);
    }
    return QStringLiteral("<tr><td>%1</td><td align=\"right\">%2</td></tr>").arg(labelHtml, countHtml);
  };
  const QStringList rows{
      statisticsRow(tr("Missing pages"), QString::number(static_cast<qulonglong>(missingNumberCount)),
                    QStringLiteral("missing"), !m_statisticsPages[Missing].empty(), true),
      statisticsRow(tr("Recognized"), QString::number(recognizedCount), QStringLiteral("recognized"),
                    recognizedCount > 0),
      statisticsRow(tr("Manual"), QString::number(manualCount), QStringLiteral("manual"), manualCount > 0),
      statisticsRow(tr("Unknown"), QString::number(undeterminedCount), QStringLiteral("unknown"),
                    undeterminedCount > 0),
      statisticsRow(tr("Errors"), QString::number(errorCount), QStringLiteral("errors"), errorCount > 0),
      statisticsRow(tr("Warnings"), QString::number(warningPageCount), QStringLiteral("warnings"),
                    warningPageCount > 0)};
  const QString tableHeader = QStringLiteral("<tr><th align=\"left\">%1</th><th align=\"right\">%2</th></tr>")
                                  .arg(tr("Category").toHtmlEscaped(), tr("Count").toHtmlEscaped());
  m_statisticsMessage->setText(QStringLiteral("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"1\">%1%2</table>")
                                   .arg(tableHeader, rows.join(QString())));
  m_statisticsMessage->setToolTip(tr("OCR recognized: %1; manually set: %2; undetermined: %3.\n"
                                     "OCR errors: %4; pages with warnings: %5.\n"
                                     "Missing pages (estimated from numbering gaps): %6.\n"
                                     "Click a category to choose a page.\n"
                                     "Missing entries open the first page after each gap.")
                                      .arg(recognizedCount)
                                      .arg(manualCount)
                                      .arg(undeterminedCount)
                                      .arg(errorCount)
                                      .arg(warningPageCount)
                                      .arg(static_cast<qulonglong>(missingNumberCount)));
}

void OptionsWidget::showStatisticsPages(const QString& category) {
  const std::array<QString, StatisticsCategoryCount> categoryNames{
      QStringLiteral("recognized"), QStringLiteral("manual"),   QStringLiteral("unknown"),
      QStringLiteral("errors"),     QStringLiteral("warnings"), QStringLiteral("missing")};
  const auto it = std::find(categoryNames.begin(), categoryNames.end(), category);
  if (it == categoryNames.end()) {
    qWarning("Unknown page-number statistics category");
    return;
  }
  const auto index = static_cast<std::size_t>(std::distance(categoryNames.begin(), it));
  if (m_statisticsPages[index].empty()) {
    return;
  }

  auto* menu = new QMenu(this);
  menu->setObjectName(QStringLiteral("pageNumberStatisticsPages"));
  menu->setToolTipsVisible(true);
  connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
  for (const StatisticsPage& page : m_statisticsPages[index]) {
    const QString path = core::toQString(page.id.imageId().filePath());
    QString name = QFileInfo(path).fileName().replace(QLatin1Char('&'), QStringLiteral("&&"));
    if (page.id.imageId().isMultiPageFile()) {
      name += tr(" (page %1)").arg(page.id.imageId().page());
    }
    if (page.id.subPage() == PageId::LEFT_PAGE) {
      name += tr(" [left]");
    } else if (page.id.subPage() == PageId::RIGHT_PAGE) {
      name += tr(" [right]");
    }
    QString label = tr("%1. %2").arg(static_cast<qulonglong>(page.pageNumber)).arg(name);
    if (page.missingNumberCount > 0) {
      label += tr(" (%1 missing before)").arg(static_cast<qulonglong>(page.missingNumberCount));
    }
    QAction* action = menu->addAction(label);
    action->setToolTip(path);
    connect(action, &QAction::triggered, this, [this, page] {
      if (m_pages->toPageSequence(PAGE_VIEW).pageNo(page.id) < 0) {
        QMessageBox::warning(this, tr("Page number statistics"), tr("This page is no longer in the project."));
        return;
      }
      emit goToPage(page.id);
    });
  }
  menu->popup(QCursor::pos());
}

void OptionsWidget::recognizeCurrentPage() {
  const PageResult result = m_settings->pageResult(m_pageId);
  if (result.confirmedNumber) {
    showTemporaryResultMessage(tr("Confirmed; OCR skipped"), tr("Uncheck Valid number to recognize this page again."));
    return;
  }
  if (result.confirmedNoNumber) {
    showTemporaryResultMessage(tr("No number; OCR skipped"), tr("Uncheck No number to recognize this page."));
    return;
  }
  m_resultMessageTimer->stop();
  m_resultMessage->setText(tr("Page number recognition queued."));
  emit pageNumberRecognitionRequested(m_pageId);
  showRecognitionFeedback();
}

void OptionsWidget::showRecognitionFeedback() {
  const QPoint position = m_recognizeButton->mapToGlobal(m_recognizeButton->rect().center());
  if (ApplicationSettings::getInstance().isToolTipsEnabled()) {
    QToolTip::showText(position, tr("Page number OCR queued. You can continue working while it runs."), this, QRect(),
                       1500);
  }
}

void OptionsWidget::showRecognitionDialog() {
  auto* dialog = new ApplyDialog(this, m_pageId, m_pageSelectionAccessor, ApplyDialog::Mode::RecognizePages);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  connect(dialog, &ApplyDialog::recognitionRequested, this, [this](const std::set<PageId>& pages) {
    if (pages.empty()) {
      return;
    }
    int skipped = 0;
    int noNumberSkipped = 0;
    int queued = 0;
    for (const PageId& pageId : pages) {
      const PageResult result = m_settings->pageResult(pageId);
      if (result.confirmedNoNumber) {
        ++noNumberSkipped;
        continue;
      }
      if (result.confirmedNumber) {
        ++skipped;
        continue;
      }
      emit pageNumberRecognitionRequested(pageId);
      ++queued;
    }
    if (noNumberSkipped) {
      showTemporaryResultMessage(tr("OCR queued: %1; confirmed skipped: %2; no number skipped: %3")
                                     .arg(queued)
                                     .arg(skipped)
                                     .arg(noNumberSkipped),
                                 tr("Confirmed and unnumbered pages are skipped. Uncheck Valid number or No number "
                                    "to recognize them again."));
    } else if (skipped) {
      showTemporaryResultMessage(tr("OCR queued: %1; confirmed skipped: %2").arg(queued).arg(skipped),
                                 tr("Confirmed numbers are skipped. Uncheck Valid number to recognize them again."));
    } else {
      m_resultMessageTimer->stop();
      m_resultMessage->setText(tr("Page number recognition queued."));
      showRecognitionFeedback();
    }
  });
  dialog->show();
}

void OptionsWidget::saveCurrentPageRegion() {
  emit saveRegionImagesRequested({m_pageId}, false);
}

void OptionsWidget::showApplyToDialog() {
  auto* dialog = new ApplyDialog(this, m_pageId, m_pageSelectionAccessor);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  connect(dialog, &ApplyDialog::appliedTo, this, &OptionsWidget::appliedTo);
  connect(dialog, &ApplyDialog::appliedToAllPages, this, &OptionsWidget::appliedToAllPages);
  dialog->show();
}

void OptionsWidget::showSaveDialog() {
  auto* dialog = new SaveDialog(this, m_pageId, m_pageSelectionAccessor, m_regionOutputDirectoryDescription);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  connect(dialog, &SaveDialog::saveRequested, this, &OptionsWidget::saveRegionImagesRequested);
  dialog->show();
}

void OptionsWidget::applyToPages(const std::set<PageId>& pages,
                                 const bool applyRegion,
                                 const bool applyNoNumber,
                                 const bool applyValidNumber) {
  if (pages.empty() || (!applyRegion && !applyNoNumber && !applyValidNumber)) {
    return;
  }

  std::optional<QRectF> filteredRegion;
  if (applyRegion) {
    if (!m_hasImageTransform) {
      QMessageBox::warning(this, tr("Apply page number region"),
                           tr("The current page image is not ready. Try applying the region again."));
      return;
    }
    const QRectF visibleRegion = region();
    if (!Settings::isValidRegion(visibleRegion)) {
      QMessageBox::warning(this, tr("Apply page number region"),
                           tr("The current page number region is outside the visible page area."));
      return;
    }
    filteredRegion = visibleRegion;
  }

  const bool confirmedNoNumber = m_confirmNoNumber->isChecked();
  const bool confirmedNumber = m_validNumber->isChecked();
  int skipped = 0;
  bool currentPageAffected = false;
  for (const PageId& pageId : pages) {
    if (applyRegion && pageId != m_pageId) {
      m_settings->setPendingFilteredRegionForPage(pageId, *filteredRegion);
    }
    if (applyNoNumber) {
      m_settings->setConfirmedNoNumber(pageId, confirmedNoNumber);
      currentPageAffected = currentPageAffected || pageId == m_pageId;
    }
    if (applyValidNumber) {
      if (!m_settings->setNumberConfirmed(pageId, confirmedNumber)) {
        ++skipped;
      }
      currentPageAffected = currentPageAffected || pageId == m_pageId;
    }
  }
  if (currentPageAffected) {
    emit reloadRequested();
  }
  updateResultMessage();
  updateSummary();
  emit invalidateAllThumbnails();
  if (skipped) {
    QMessageBox::information(this, tr("Apply valid number"),
                             tr("%1 page(s) had no number and could not be confirmed.").arg(skipped));
  }
}

void OptionsWidget::appliedTo(const std::set<PageId>& pages,
                              const bool applyRegion,
                              const bool applyNoNumber,
                              const bool applyValidNumber) {
  applyToPages(pages, applyRegion, applyNoNumber, applyValidNumber);
}

void OptionsWidget::appliedToAllPages(const std::set<PageId>& pages,
                                      const bool applyRegion,
                                      const bool applyNoNumber,
                                      const bool applyValidNumber) {
  applyToPages(pages, applyRegion, applyNoNumber, applyValidNumber);
}

}  // namespace page_number
