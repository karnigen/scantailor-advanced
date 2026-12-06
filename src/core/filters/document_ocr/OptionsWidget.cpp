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
      m_recognize(new QPushButton(tr("OCR…"), this)),
      m_applyConfirmation(new QPushButton(tr("Apply confirmation to…"), this)),
      m_projectLanguagesButton(new QPushButton(this)),
      m_recognizePage(new QPushButton(tr("Recognize page"), this)),
      m_paragraphLanguages(new QPushButton(tr("Paragraph OCR languages…"), this)),
      m_textLanguage(new QPushButton(tr("Set text language…"), this)),
      m_recognizeParagraph(new QPushButton(tr("Recognize this paragraph"), this)),
      m_exportRasters(new QPushButton(tr("Export OCR input PNGs…"), this)),
      m_cancelRasterExport(new QPushButton(tr("Cancel export"), this)),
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
  auto* pageLayout = new QVBoxLayout(m_pageGroup);
  auto* hint = new QLabel(tr("Document OCR runs one local Tesseract pass using Otsu thresholding."));
  hint->setWordWrap(true);
  pageLayout->addWidget(hint);

  m_recognize->setObjectName(QStringLiteral("documentOcrBatchRecognize"));
  pageLayout->addWidget(m_status);
  pageLayout->addWidget(m_review);
  m_status->setTextFormat(Qt::PlainText);
  m_status->setWordWrap(true);
  m_review->setObjectName(QStringLiteral("documentOcrReviewStatus"));
  m_review->setTextFormat(Qt::PlainText);
  m_review->setWordWrap(true);
  m_projectLanguagesButton->setObjectName(QStringLiteral("documentOcrProjectLanguages"));
  m_recognizePage->setObjectName(QStringLiteral("documentOcrRecognizePage"));
  m_runStats->setObjectName(QStringLiteral("documentOcrRunStatistics"));
  m_runStats->setAccessibleName(tr("OCR run statistics"));
  m_runStats->setWordWrap(true);
  pageLayout->addWidget(m_projectLanguagesButton);
  pageLayout->addWidget(m_recognizePage);
  pageLayout->addWidget(m_runStats);
  pageLayout->addWidget(m_recognize);
  layout->addWidget(m_pageGroup);

  m_paragraphGroup->setObjectName(QStringLiteral("documentOcrParagraphGroup"));
  auto* paragraphLayout = new QVBoxLayout(m_paragraphGroup);
  m_paragraphInfo->setTextFormat(Qt::PlainText);
  m_paragraphInfo->setWordWrap(true);
  paragraphLayout->addWidget(m_paragraphInfo);
  m_paragraphLanguages->setObjectName(QStringLiteral("documentOcrParagraphLanguages"));
  m_textLanguage->setObjectName(QStringLiteral("documentOcrTextLanguage"));
  m_recognizeParagraph->setObjectName(QStringLiteral("documentOcrRecognizeParagraph"));
  paragraphLayout->addWidget(m_paragraphLanguages);
  paragraphLayout->addWidget(m_textLanguage);
  paragraphLayout->addWidget(m_recognizeParagraph);
  layout->addWidget(m_paragraphGroup);

  m_reviewGroup->setObjectName(QStringLiteral("documentOcrReviewGroup"));
  auto* reviewLayout = new QVBoxLayout(m_reviewGroup);
  m_confirmationStats->setObjectName(QStringLiteral("documentOcrConfirmationStats"));
  m_confirmationStats->setAccessibleName(tr("Unconfirmed page count"));
  m_confirmationStats->setWordWrap(true);
  reviewLayout->addWidget(m_confirmationStats);
  m_confirm->setObjectName(QStringLiteral("documentOcrConfirmed"));
  m_confirm->setToolTip(tr("Confirmed pages are locked against OCR and text edits. Uncheck to unlock this page."));
  reviewLayout->addWidget(m_confirm);
  m_applyConfirmation->setObjectName(QStringLiteral("documentOcrApplyConfirmation"));
  reviewLayout->addWidget(m_applyConfirmation);
  m_exportRasters->setObjectName(QStringLiteral("documentOcrExportRasters"));
  reviewLayout->addWidget(m_exportRasters);
  layout->addWidget(m_reviewGroup);

  m_progressLabel->setAccessibleName(tr("OCR progress"));
  m_progressLabel->setWordWrap(true);
  m_progressLabel->setTextFormat(Qt::PlainText);
  m_progressLabel->hide();
  layout->addWidget(m_progressLabel);

  m_progressBar->setAccessibleName(tr("OCR progress"));
  m_progressBar->setTextVisible(false);
  m_progressBar->hide();
  layout->addWidget(m_progressBar);
  m_cancelRasterExport->setObjectName(QStringLiteral("documentOcrCancelRasterExport"));
  m_cancelRasterExport->hide();
  layout->addWidget(m_cancelRasterExport);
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
  connect(m_cancelRasterExport, &QPushButton::clicked, this, &OptionsWidget::rasterExportCancelRequested);
  refreshPageControls();
}

void OptionsWidget::setRecognitionActive(const bool active) {
  m_recognitionActive = active;
  m_recognize->setEnabled(!active);
  m_applyConfirmation->setEnabled(!active);
  m_exportRasters->setEnabled(!active);
  refreshPageControls();
}

void OptionsWidget::setRasterExportActive(const bool active, const bool cancelling) {
  m_cancelRasterExport->setVisible(active);
  m_cancelRasterExport->setEnabled(active && !cancelling);
  m_cancelRasterExport->setText(cancelling ? tr("Cancelling…") : tr("Cancel export"));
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

void OptionsWidget::setConfirmationStats(const std::size_t unconfirmedPages, const std::size_t totalPages) {
  m_confirmationStats->setText(tr("Unconfirmed pages: %1 / %2")
                                   .arg(static_cast<qulonglong>(unconfirmedPages))
                                   .arg(static_cast<qulonglong>(totalPages)));
  m_confirmationStats->setVisible(totalPages > 0);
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
                              : available(m_projectLanguages) ? QString()
                                                              : tr("Select installed project OCR languages first."));
  m_paragraphLanguages->setEnabled(selected && !locked && !m_recognitionActive);
  m_textLanguage->setEnabled(selected && !locked && !m_recognitionActive);
  m_recognizeParagraph->setEnabled(selected && m_hasImage && !m_page.stale && !m_recognitionActive && !locked
                                   && m_page.model == QStringLiteral("tesseract") && available(languages));
  m_recognizeParagraph->setToolTip(locked ? tr("Unconfirm this page before rerunning OCR.") : QString());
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
