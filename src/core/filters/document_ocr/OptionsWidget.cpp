// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "OptionsWidget.h"

#include <QCheckBox>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

#include "CollapsibleGroupBox.h"

namespace document_ocr {
OptionsWidget::OptionsWidget()
    : m_pageGroup(new CollapsibleGroupBox(tr("Page OCR"), this)),
      m_paragraphGroup(new CollapsibleGroupBox(tr("Paragraph OCR"), this)),
      m_reviewGroup(new CollapsibleGroupBox(tr("Confirmation and export"), this)),
      m_recognize(new QPushButton(tr("Run OCR on pages…"), this)),
      m_applyConfirmation(new QPushButton(tr("Apply confirmation to…"), this)),
      m_projectLanguagesButton(new QPushButton(this)),
      m_recognizePage(new QPushButton(tr("OCR this page"), this)),
      m_paragraphLanguages(new QPushButton(tr("Paragraph OCR languages…"), this)),
      m_textLanguage(new QPushButton(tr("Set text language…"), this)),
      m_recognizeParagraph(new QPushButton(tr("Recognize this paragraph"), this)),
      m_exportRasters(new QPushButton(tr("Export OCR input PNGs…"), this)),
      m_confirmationStats(new QLabel(this)),
      m_confirm(new QCheckBox(tr("Confirmed page"), this)),
      m_status(new QLabel(this)),
      m_review(new QLabel(this)),
      m_runStats(new QLabel(this)),
      m_paragraphInfo(new QLabel(this)),
      m_progressLabel(new QLabel(this)),
      m_progressBar(new QProgressBar(this)) {
  auto* layout = new QVBoxLayout(this);

  m_pageGroup->setObjectName(QStringLiteral("documentOcrPageGroup"));
  m_pageGroup->setToolTip(tr("Run full-page OCR or manage the language settings used for recognition."));
  auto* pageLayout = new QVBoxLayout(m_pageGroup);
  auto* hint = new QLabel(tr("Document OCR runs one local Tesseract pass using Otsu thresholding."));
  hint->setWordWrap(true);
  hint->setToolTip(tr("OCR is run locally; confirmed pages are skipped by the batch action."));
  pageLayout->addWidget(hint);

  m_recognize->setObjectName(QStringLiteral("documentOcrBatchRecognize"));
  m_recognize->setToolTip(tr("Choose which pages to run OCR on. Confirmed pages are skipped."));
  pageLayout->addWidget(m_status);
  pageLayout->addWidget(m_review);
  m_status->setTextFormat(Qt::PlainText);
  m_status->setWordWrap(true);
  m_status->setToolTip(tr("Current OCR status for this page."));
  m_review->setObjectName(QStringLiteral("documentOcrReviewStatus"));
  m_review->setTextFormat(Qt::PlainText);
  m_review->setWordWrap(true);
  m_review->setToolTip(tr("Review warnings about stale or missing OCR text before editing."));
  m_projectLanguagesButton->setObjectName(QStringLiteral("documentOcrProjectLanguages"));
  m_projectLanguagesButton->setToolTip(tr("Choose the installed Tesseract languages for full-page OCR."));
  m_recognizePage->setObjectName(QStringLiteral("documentOcrRecognizePage"));
  m_recognizePage->setToolTip(tr("Run full-page OCR on this page."));
  m_runStats->setObjectName(QStringLiteral("documentOcrRunStatistics"));
  m_runStats->setAccessibleName(tr("OCR run statistics"));
  m_runStats->setWordWrap(true);
  m_runStats->setToolTip(tr("Statistics from the latest full-page OCR run."));
  pageLayout->addWidget(m_projectLanguagesButton);
  pageLayout->addWidget(m_recognizePage);
  pageLayout->addWidget(m_runStats);
  pageLayout->addWidget(m_recognize);
  layout->addWidget(m_pageGroup);

  m_paragraphGroup->setObjectName(QStringLiteral("documentOcrParagraphGroup"));
  m_paragraphGroup->setToolTip(tr("Set paragraph language metadata or rerun OCR for the selected paragraph."));
  auto* paragraphLayout = new QVBoxLayout(m_paragraphGroup);
  m_paragraphInfo->setTextFormat(Qt::PlainText);
  m_paragraphInfo->setWordWrap(true);
  m_paragraphInfo->setToolTip(tr("Language and model metadata for the selected paragraph."));
  paragraphLayout->addWidget(m_paragraphInfo);
  m_paragraphLanguages->setObjectName(QStringLiteral("documentOcrParagraphLanguages"));
  m_paragraphLanguages->setToolTip(tr("Choose a language override for the selected paragraph."));
  m_textLanguage->setObjectName(QStringLiteral("documentOcrTextLanguage"));
  m_textLanguage->setToolTip(tr("Set the language tag for the selected paragraph's text."));
  m_recognizeParagraph->setObjectName(QStringLiteral("documentOcrRecognizeParagraph"));
  m_recognizeParagraph->setToolTip(tr("Rerun OCR for this paragraph; other paragraphs are preserved."));
  paragraphLayout->addWidget(m_paragraphLanguages);
  paragraphLayout->addWidget(m_textLanguage);
  paragraphLayout->addWidget(m_recognizeParagraph);
  layout->addWidget(m_paragraphGroup);

  m_reviewGroup->setObjectName(QStringLiteral("documentOcrReviewGroup"));
  m_reviewGroup->setToolTip(tr("Confirm pages to lock their OCR text, or export OCR input images."));
  auto* reviewLayout = new QVBoxLayout(m_reviewGroup);
  m_confirmationStats->setObjectName(QStringLiteral("documentOcrConfirmationStats"));
  m_confirmationStats->setAccessibleName(tr("Document OCR page statistics"));
  m_confirmationStats->setWordWrap(true);
  m_confirmationStats->setToolTip(
      tr("Pages without saved Tesseract text are split into not run, no text found, and failed.\n"
         "A failed rerun can leave previous Tesseract text available."));
  reviewLayout->addWidget(m_confirmationStats);
  m_confirm->setObjectName(QStringLiteral("documentOcrConfirmed"));
  m_confirm->setToolTip(tr("Confirmed pages are locked against OCR and text edits. Uncheck to unlock this page."));
  reviewLayout->addWidget(m_confirm);
  m_applyConfirmation->setObjectName(QStringLiteral("documentOcrApplyConfirmation"));
  m_applyConfirmation->setToolTip(tr("Choose a page scope and mark those pages confirmed or unconfirmed."));
  reviewLayout->addWidget(m_applyConfirmation);
  m_exportRasters->setObjectName(QStringLiteral("documentOcrExportRasters"));
  m_exportRasters->setToolTip(
      tr("Export the selected pages as PNG images at Project DPI for use with external OCR tools."));
  reviewLayout->addWidget(m_exportRasters);
  layout->addWidget(m_reviewGroup);

  m_progressLabel->setAccessibleName(tr("OCR progress"));
  m_progressLabel->setWordWrap(true);
  m_progressLabel->setTextFormat(Qt::PlainText);
  m_progressLabel->setToolTip(tr("Progress and current status of an OCR operation."));
  m_progressLabel->hide();
  layout->addWidget(m_progressLabel);

  m_progressBar->setAccessibleName(tr("OCR progress"));
  m_progressBar->setTextVisible(false);
  m_progressBar->setToolTip(tr("Progress of the current OCR operation."));
  m_progressBar->hide();
  layout->addWidget(m_progressBar);
  layout->addStretch();

  connect(m_recognize, &QPushButton::clicked, this, &OptionsWidget::recognitionDialogRequested);
  connect(m_applyConfirmation, &QPushButton::clicked, this, &OptionsWidget::confirmationDialogRequested);
  connect(m_projectLanguagesButton, &QPushButton::clicked, this, &OptionsWidget::projectLanguagesRequested);
  connect(m_recognizePage, &QPushButton::clicked, this, &OptionsWidget::pageRecognitionRequested);
  connect(m_paragraphLanguages, &QPushButton::clicked, this, &OptionsWidget::paragraphLanguagesRequested);
  connect(m_textLanguage, &QPushButton::clicked, this, &OptionsWidget::textLanguageRequested);
  connect(m_recognizeParagraph, &QPushButton::clicked, this, &OptionsWidget::paragraphRecognitionRequested);
  connect(m_confirm, &QCheckBox::toggled, this, &OptionsWidget::confirmationChanged);
  connect(m_exportRasters, &QPushButton::clicked, this, &OptionsWidget::rasterExportRequested);
  refreshPageControls();
}

void OptionsWidget::setRecognitionActive(const bool active) {
  m_recognitionActive = active;
  m_recognize->setEnabled(!active);
  m_applyConfirmation->setEnabled(!active);
  m_exportRasters->setEnabled(!active);
  refreshPageControls();
}

void OptionsWidget::setProgress(const QString& text, const int completed, const int total) {
  m_progressLabel->setText(text);
  m_progressLabel->setVisible(!text.isEmpty());
  if (total >= 0) {
    m_progressBar->setRange(0, total);
    m_progressBar->setValue(std::clamp(completed, 0, total));
  } else {
    m_progressBar->setRange(0, 0);
  }
  m_progressBar->setVisible(!text.isEmpty());
}

void OptionsWidget::clearProgress() {
  setProgress(QString());
}

void OptionsWidget::setProjectStatistics(const ProjectStatistics& statistics) {
  QString text = tr("Tesseract text: %1 page(s) (%2 confirmed, %3 to review).\n"
                    "No Tesseract text: %4 not run, %5 found none, %6 failed.")
                     .arg(static_cast<qulonglong>(statistics.pagesWithText))
                     .arg(static_cast<qulonglong>(statistics.confirmedPages))
                     .arg(static_cast<qulonglong>(statistics.pagesAwaitingReview))
                     .arg(static_cast<qulonglong>(statistics.pagesNotRun))
                     .arg(static_cast<qulonglong>(statistics.pagesWithoutText))
                     .arg(static_cast<qulonglong>(statistics.failedPagesWithoutText));
  if (statistics.failedAttemptsWithText > 0) {
    text.append(tr("\nA failed rerun retained earlier Tesseract text on %1 page(s).")
                    .arg(static_cast<qulonglong>(statistics.failedAttemptsWithText)));
  }
  if (statistics.noTextAttemptsWithText > 0) {
    text.append(tr("\nTesseract returned no text on %1 page(s) with earlier text retained.")
                    .arg(static_cast<qulonglong>(statistics.noTextAttemptsWithText)));
  }
  m_confirmationStats->setText(text);
  m_confirmationStats->setVisible(statistics.totalPages > 0);
}

void OptionsWidget::setPageContext(Page page,
                                   QString projectLanguages,
                                   QStringList installedLanguages,
                                   const int selectedParagraph,
                                   const bool hasImage,
                                   QString statusMessage) {
  m_page = std::move(page);
  m_projectLanguages = std::move(projectLanguages);
  m_installedLanguages = std::move(installedLanguages);
  m_selectedParagraph = selectedParagraph;
  m_hasImage = hasImage;
  m_statusMessage = std::move(statusMessage);
  m_hasPageContext = true;
  refreshPageControls();
}

void OptionsWidget::clearPageContext() {
  m_page = {};
  m_projectLanguages.clear();
  m_installedLanguages.clear();
  m_statusMessage.clear();
  m_selectedParagraph = -1;
  m_hasImage = false;
  m_hasPageContext = false;
  refreshPageControls();
}

bool OptionsWidget::available(const QString& languages) const {
  const QStringList codes = languages.split(QLatin1Char('+'), Qt::SkipEmptyParts);
  return !codes.isEmpty() && std::all_of(codes.cbegin(), codes.cend(), [this](const QString& code) {
    return m_installedLanguages.contains(code);
  });
}

void OptionsWidget::refreshPageControls() {
  const bool selected = m_hasPageContext && m_selectedParagraph >= 0 && m_selectedParagraph < m_page.paragraphs.size();
  const QString languages = selected && !m_page.paragraphs[m_selectedParagraph].languageOverride.isEmpty()
                                ? m_page.paragraphs[m_selectedParagraph].languageOverride
                                : m_projectLanguages;
  m_projectLanguagesButton->setText(
      tr("Project OCR languages: %1…").arg(m_projectLanguages.isEmpty() ? tr("not set") : m_projectLanguages));
  m_projectLanguagesButton->setEnabled(m_hasPageContext && !m_recognitionActive && !m_installedLanguages.isEmpty());
  const bool locked = m_hasPageContext && m_page.confirmed;
  m_recognizePage->setEnabled(m_hasPageContext && m_hasImage && !locked && !m_recognitionActive
                              && available(m_projectLanguages));
  m_recognizePage->setToolTip(locked                          ? tr("Unconfirm this page before rerunning OCR.")
                              : available(m_projectLanguages) ? tr("Run full-page OCR on the current page.")
                                                              : tr("Select installed project OCR languages first."));
  m_paragraphLanguages->setEnabled(selected && !locked && !m_recognitionActive);
  m_textLanguage->setEnabled(selected && !locked && !m_recognitionActive);
  m_recognizeParagraph->setEnabled(selected && m_hasImage && !m_page.stale && !m_recognitionActive && !locked
                                   && m_page.model == QStringLiteral("tesseract") && available(languages));
  m_recognizeParagraph->setToolTip(locked ? tr("Unconfirm this page before rerunning OCR.")
                                          : tr("Rerun OCR for the selected paragraph."));
  m_confirm->setEnabled(m_hasPageContext && m_hasImage && !m_recognitionActive
                        && (locked || (!m_page.stale && !m_page.paragraphs.isEmpty())));
  {
    const QSignalBlocker blocker(m_confirm);
    m_confirm->setChecked(m_hasPageContext && m_page.confirmed);
  }
  m_exportRasters->setEnabled(m_hasPageContext && !m_recognitionActive);

  m_status->setText(m_statusMessage);
  m_status->setVisible(!m_statusMessage.isEmpty());
  const QString reviewMessage
      = !m_hasPageContext ? QString()
        : m_page.stale    ? tr("Stale OCR: page geometry changed. Recognize the page again to align the text.")
        : m_page.paragraphs.isEmpty() ? tr("No OCR paragraphs.")
                                      : QString();
  m_review->setText(reviewMessage);
  m_review->setVisible(!reviewMessage.isEmpty());

  QStringList statistics;
  if (m_hasPageContext && m_page.hasRecognitionStatistics && m_page.recognitionStatistics.otsuAttempted) {
    const RecognitionStatistics& run = m_page.recognitionStatistics;
    const QString duration = run.totalMilliseconds < 1000
                                 ? tr("%1 ms").arg(run.totalMilliseconds)
                                 : tr("%1 s").arg(double(run.totalMilliseconds) / 1000.0, 0, 'f', 1);
    statistics.append(
        tr("Tesseract (%1): %2 word boxes; %3.").arg(m_page.model, QString::number(run.otsuBoxes), duration));
  }
  m_runStats->setText(statistics.join(QLatin1Char('\n')));
  m_runStats->setVisible(!statistics.isEmpty());

  m_paragraphInfo->setVisible(selected);
  if (selected) {
    const Paragraph& paragraph = m_page.paragraphs[m_selectedParagraph];
    m_paragraphInfo->setText(
        tr("OCR: %1\nRecognized with: %2\nText language: %3")
            .arg(paragraph.languageOverride.isEmpty() ? tr("project (%1)").arg(m_projectLanguages) : languages,
                 paragraph.recognizedWith, paragraph.textLanguage));
  } else {
    m_paragraphInfo->clear();
  }
}
}  // namespace document_ocr
