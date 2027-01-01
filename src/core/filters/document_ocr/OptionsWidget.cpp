// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "OptionsWidget.h"

#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCursor>
#include <QDebug>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPalette>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

#include <core/PathUtils.h>
#include "CollapsibleGroupBox.h"

namespace document_ocr {
namespace {
QString formatDuration(const qint64 milliseconds) {
  return milliseconds < 1000 ? OptionsWidget::tr("%1 ms").arg(milliseconds)
                             : OptionsWidget::tr("%1 s").arg(double(milliseconds) / 1000.0, 0, 'f', 1);
}

int wordBoxCount(const OcrModelResult& result) {
  int count = 0;
  for (const Paragraph& paragraph : result.paragraphs) {
    for (const Line& line : paragraph.lines) {
      count += line.words.size();
    }
  }
  return count;
}

const std::vector<StatisticsPage>* modelStatisticsPages(const ProjectStatistics& statistics,
                                                        const QString& model,
                                                        const QString& category) {
  const auto engine = statistics.modelStatistics.find(model);
  if (engine == statistics.modelStatistics.end()) {
    return nullptr;
  }
  const ModelStatistics& values = engine->second;
  if (category == QStringLiteral("text")) {
    return &values.pagesWithText;
  }
  if (category == QStringLiteral("no-text")) {
    return &values.pagesWithoutText;
  }
  if (category == QStringLiteral("not-run")) {
    return &values.pagesNotRun;
  }
  if (category == QStringLiteral("no-text-found")) {
    return &values.pagesFoundNoText;
  }
  if (category == QStringLiteral("failed")) {
    return &values.failedPagesWithoutText;
  }
  if (category == QStringLiteral("no-text-retained")) {
    return &values.noTextAttemptsWithText;
  }
  if (category == QStringLiteral("failed-retained")) {
    return &values.failedAttemptsWithText;
  }
  return nullptr;
}
}  // namespace

OptionsWidget::OptionsWidget()
    : m_pageGroup(new CollapsibleGroupBox(tr("Page OCR"), this)),
      m_paragraphGroup(new CollapsibleGroupBox(tr("Paragraph OCR"), this)),
      m_reviewGroup(new CollapsibleGroupBox(tr("Confirmation and export"), this)),
      m_statisticsGroup(new CollapsibleGroupBox(tr("Statistics"), this)),
      m_recognize(new QPushButton(tr("Tesseract"), this)),
      m_recognizeDoctrPages(new QPushButton(tr("docTR"), this)),
      m_recognizePeroPages(new QPushButton(tr("PERO"), this)),
      m_recognizeChandraPages(new QPushButton(tr("Chandra"), this)),
      m_projectLanguagesButton(new QPushButton(this)),
      m_recognizePage(new QPushButton(tr("Tesseract"), this)),
      m_recognizeDoctr(new QPushButton(tr("docTR"), this)),
      m_recognizePero(new QPushButton(tr("PERO"), this)),
      m_recognizeChandra(new QPushButton(tr("Chandra"), this)),
      m_cancelRecognition(new QPushButton(tr("Cancel OCR"), this)),
      m_paragraphLanguages(new QPushButton(tr("Paragraph OCR languages…"), this)),
      m_recognizeParagraph(new QPushButton(tr("Recognize this paragraph"), this)),
      m_exportRasters(new QPushButton(tr("Export PNG…"), this)),
      m_confirmationStats(new QLabel(this)),
      m_outputModelGroup(new QButtonGroup(this)),
      m_outputModelTesseract(new QRadioButton(tr("Tesseract"), this)),
      m_outputModelDoctr(new QRadioButton(tr("docTR"), this)),
      m_outputModelPero(new QRadioButton(tr("PERO"), this)),
      m_confirm(new QCheckBox(tr("Confirmed page"), this)),
      m_applyParameters(new QPushButton(tr("Apply…"), this)),
      m_status(new QLabel(this)),
      m_review(new QLabel(this)),
      m_runStats(new QLabel(this)),
      m_paragraphInfo(new QLabel(this)),
      m_progressLabel(new QLabel(this)),
      m_progressBar(new QProgressBar(this)) {
  auto* layout = new QVBoxLayout(this);

  m_pageGroup->setObjectName(QStringLiteral("documentOcrPageGroup"));
  m_pageGroup->setToolTip(tr("Run full-page OCR or manage Tesseract languages."));
  auto* pageLayout = new QVBoxLayout(m_pageGroup);
  auto* hint = new QLabel(tr("Tesseract OCR uses one local pass with Otsu thresholding."));
  hint->setWordWrap(true);
  hint->setToolTip(tr("Chandra runs on the configured SSH host; confirmed pages are skipped by the batch action."));
  pageLayout->addWidget(hint);

  m_recognize->setObjectName(QStringLiteral("documentOcrBatchRecognize"));
  m_recognize->setToolTip(
      tr("Choose pages for Tesseract.\n"
         "Confirmed pages and pages with current Tesseract OCR are skipped by default."));
  m_recognizeDoctrPages->setObjectName(QStringLiteral("documentOcrBatchRecognizeDoctr"));
  m_recognizeDoctrPages->setToolTip(
      tr("Choose pages for docTR.\n"
         "Confirmed pages and pages with current docTR results are skipped by default."));
  m_recognizePeroPages->setObjectName(QStringLiteral("documentOcrBatchRecognizePero"));
  m_recognizePeroPages->setToolTip(
      tr("Choose pages for PERO.\n"
         "Confirmed pages and pages with current PERO results are skipped by default."));
  m_recognizeChandraPages->setObjectName(QStringLiteral("documentOcrBatchRecognizeChandra"));
  m_recognizeChandraPages->setToolTip(tr("Choose pages for Chandra OCR on the configured SSH host."));
  m_status->setObjectName(QStringLiteral("documentOcrStatus"));
  m_status->setTextFormat(Qt::PlainText);
  m_status->setWordWrap(true);
  m_status->setMinimumHeight(2 * m_status->fontMetrics().lineSpacing() + 4);
  m_status->setToolTip(tr("Current OCR status for this page."));
  m_review->setObjectName(QStringLiteral("documentOcrReviewStatus"));
  m_review->setTextFormat(Qt::PlainText);
  m_review->setWordWrap(true);
  m_review->setMinimumHeight(2 * m_review->fontMetrics().lineSpacing() + 4);
  m_review->setToolTip(tr("Review warnings about stale or missing OCR text before editing."));
  m_projectLanguagesButton->setObjectName(QStringLiteral("documentOcrProjectLanguages"));
  m_projectLanguagesButton->setToolTip(tr("Choose the installed Tesseract languages for full-page OCR."));
  m_recognizePage->setObjectName(QStringLiteral("documentOcrRecognizePage"));
  m_recognizePage->setToolTip(tr("Run full-page OCR on this page."));
  m_recognizeDoctr->setObjectName(QStringLiteral("documentOcrRecognizeDoctr"));
  m_recognizeDoctr->setToolTip(tr("Run full-page docTR OCR independently of Tesseract."));
  m_recognizePero->setObjectName(QStringLiteral("documentOcrRecognizePero"));
  m_recognizePero->setToolTip(tr("Run full-page PERO OCR independently of Tesseract."));
  m_recognizeChandra->setObjectName(QStringLiteral("documentOcrRecognizeChandra"));
  m_recognizeChandra->setToolTip(tr("Run Chandra OCR on the configured SSH host for this page."));
  m_runStats->setObjectName(QStringLiteral("documentOcrRunStatistics"));
  m_runStats->setAccessibleName(tr("OCR run statistics"));
  m_runStats->setTextFormat(Qt::PlainText);
  m_runStats->setWordWrap(true);
  m_runStats->setMinimumHeight(3 * m_runStats->fontMetrics().lineSpacing() + 4);
  m_runStats->setToolTip(
      tr("Statistics from the latest full-page OCR run.\n"
         "Chandra time includes cache lookup and transfer.\n"
         "Cache hits do not rerun OCR."));
  pageLayout->addWidget(m_projectLanguagesButton);
  auto* currentPageLabel = new QLabel(tr("This page:"), m_pageGroup);
  currentPageLabel->setObjectName(QStringLiteral("documentOcrThisPageLabel"));
  pageLayout->addWidget(currentPageLabel);
  auto* pageRecognitionButtons = new QGridLayout;
  pageRecognitionButtons->setObjectName(QStringLiteral("documentOcrPageRecognitionButtons"));
  pageRecognitionButtons->setContentsMargins(0, 0, 0, 0);
  pageRecognitionButtons->setSpacing(6);
  pageRecognitionButtons->addWidget(m_recognizePage, 0, 0);
  pageRecognitionButtons->addWidget(m_recognizeDoctr, 0, 1);
  pageRecognitionButtons->addWidget(m_recognizePero, 0, 2);
  pageRecognitionButtons->addWidget(m_recognizeChandra, 1, 0);
  pageLayout->addLayout(pageRecognitionButtons);
  auto* batchPagesLabel = new QLabel(tr("Choose pages:"), m_pageGroup);
  batchPagesLabel->setObjectName(QStringLiteral("documentOcrBatchPagesLabel"));
  pageLayout->addWidget(batchPagesLabel);
  auto* pageBatchRecognitionButtons = new QGridLayout;
  pageBatchRecognitionButtons->setObjectName(QStringLiteral("documentOcrBatchRecognitionButtons"));
  pageBatchRecognitionButtons->setContentsMargins(0, 0, 0, 0);
  pageBatchRecognitionButtons->setSpacing(6);
  pageBatchRecognitionButtons->addWidget(m_recognize, 0, 0);
  pageBatchRecognitionButtons->addWidget(m_recognizeDoctrPages, 0, 1);
  pageBatchRecognitionButtons->addWidget(m_recognizePeroPages, 0, 2);
  pageBatchRecognitionButtons->addWidget(m_recognizeChandraPages, 1, 0);
  pageLayout->addLayout(pageBatchRecognitionButtons);
  m_cancelRecognition->setObjectName(QStringLiteral("documentOcrCancelRecognition"));
  m_cancelRecognition->hide();
  pageLayout->addWidget(m_status);
  pageLayout->addWidget(m_review);
  pageLayout->addWidget(m_runStats);
  layout->addWidget(m_pageGroup);
  layout->addWidget(m_cancelRecognition);

  m_paragraphGroup->setObjectName(QStringLiteral("documentOcrParagraphGroup"));
  m_paragraphGroup->setToolTip(tr("Choose OCR languages or rerun OCR for the selected paragraph."));
  auto* paragraphLayout = new QVBoxLayout(m_paragraphGroup);
  m_paragraphInfo->setTextFormat(Qt::PlainText);
  m_paragraphInfo->setWordWrap(true);
  m_paragraphInfo->setMinimumHeight(2 * m_paragraphInfo->fontMetrics().lineSpacing() + 4);
  m_paragraphInfo->setToolTip(tr("OCR languages and model used for the selected paragraph."));
  paragraphLayout->addWidget(m_paragraphInfo);
  m_paragraphLanguages->setObjectName(QStringLiteral("documentOcrParagraphLanguages"));
  m_paragraphLanguages->setToolTip(tr("Choose a language override for the selected paragraph."));
  m_recognizeParagraph->setObjectName(QStringLiteral("documentOcrRecognizeParagraph"));
  m_recognizeParagraph->setToolTip(tr("Rerun OCR for this paragraph; other paragraphs are preserved."));
  paragraphLayout->addWidget(m_paragraphLanguages);
  paragraphLayout->addWidget(m_recognizeParagraph);
  layout->addWidget(m_paragraphGroup);

  m_reviewGroup->setObjectName(QStringLiteral("documentOcrReviewGroup"));
  m_reviewGroup->setToolTip(tr("Choose the default PDF text result, confirm to lock OCR text, or export OCR images."));
  auto* reviewLayout = new QVBoxLayout(m_reviewGroup);

  m_statisticsGroup->setObjectName(QStringLiteral("documentOcrStatisticsGroup"));
  m_statisticsGroup->setToolTip(tr("Project-wide Document OCR statistics."));
  auto* statisticsLayout = new QVBoxLayout(m_statisticsGroup);
  m_confirmationStats->setObjectName(QStringLiteral("documentOcrConfirmationStats"));
  m_confirmationStats->setAccessibleName(tr("Document OCR page statistics"));
  m_confirmationStats->setTextFormat(Qt::RichText);
  m_confirmationStats->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
  m_confirmationStats->setWordWrap(true);
  m_confirmationStats->setToolTip(
      tr("Saved text and latest attempt status are shown separately for each engine.\n"
         "An empty or failed rerun may leave previous text available.\n"
         "Chandra produces Markdown and cannot be selected as PDF output.\n"
         "Confirmation and review counts apply to the selected output.\n"
         "Click a category or count to choose a page."));
  statisticsLayout->addWidget(m_confirmationStats);
  m_statisticsGroup->hide();

  m_outputModelGroup->setObjectName(QStringLiteral("documentOcrOutputModelGroup"));
  m_outputModelGroup->addButton(m_outputModelTesseract, 0);
  m_outputModelGroup->addButton(m_outputModelDoctr, 1);
  m_outputModelGroup->addButton(m_outputModelPero, 2);
  m_outputModelTesseract->setObjectName(QStringLiteral("documentOcrOutputTesseract"));
  m_outputModelTesseract->setToolTip(tr("Use the Tesseract OCR result as this page's default for the PDF text layer."));
  m_outputModelDoctr->setObjectName(QStringLiteral("documentOcrOutputDoctr"));
  m_outputModelDoctr->setToolTip(tr("Use the docTR OCR result as this page's default for the PDF text layer."));
  m_outputModelPero->setObjectName(QStringLiteral("documentOcrOutputPero"));
  m_outputModelPero->setToolTip(tr("Use the PERO OCR result as this page's default for the PDF text layer."));
  auto* outputModelLayout = new QHBoxLayout;
  outputModelLayout->setObjectName(QStringLiteral("documentOcrOutputModelButtons"));
  outputModelLayout->setContentsMargins(0, 0, 0, 0);
  outputModelLayout->addWidget(m_outputModelTesseract, 1);
  outputModelLayout->addWidget(m_outputModelDoctr, 1);
  outputModelLayout->addWidget(m_outputModelPero, 1);
  reviewLayout->addLayout(outputModelLayout);

  m_confirm->setObjectName(QStringLiteral("documentOcrConfirmed"));
  m_confirm->setToolTip(tr("Confirmed pages are locked against OCR and text edits. Uncheck to unlock this page."));
  reviewLayout->addWidget(m_confirm);
  m_applyParameters->setObjectName(QStringLiteral("documentOcrApplyParameters"));
  m_applyParameters->setToolTip(tr("Choose a page scope and which settings to apply from this page."));
  reviewLayout->addWidget(m_applyParameters);
  m_exportRasters->setObjectName(QStringLiteral("documentOcrExportRasters"));
  m_exportRasters->setToolTip(
      tr("Export selected pages as PNG images at Project DPI for external OCR.\n"
         "Files go to the output directory's ocr_input subfolder (out/ocr_input by default)."));
  reviewLayout->addWidget(m_exportRasters);
  layout->addWidget(m_reviewGroup);

  m_progressLabel->setObjectName(QStringLiteral("documentOcrProgressLabel"));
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
  layout->addWidget(m_statisticsGroup);
  layout->addStretch();

  connect(m_recognize, &QPushButton::clicked, this, &OptionsWidget::recognitionDialogRequested);
  connect(m_recognizeDoctrPages, &QPushButton::clicked, this, &OptionsWidget::doctrBatchRecognitionRequested);
  connect(m_recognizePeroPages, &QPushButton::clicked, this, &OptionsWidget::peroBatchRecognitionRequested);
  connect(m_recognizeChandraPages, &QPushButton::clicked, this, &OptionsWidget::chandraBatchRecognitionRequested);
  connect(m_applyParameters, &QPushButton::clicked, this, &OptionsWidget::applyDialogRequested);
  connect(m_outputModelGroup, &QButtonGroup::idToggled, this, [this](const int id, const bool checked) {
    if (checked) {
      emit outputModelChanged(id == 1 ? OutputModel::DocTR : id == 2 ? OutputModel::Pero : OutputModel::Tesseract);
    }
  });
  connect(m_projectLanguagesButton, &QPushButton::clicked, this, &OptionsWidget::projectLanguagesRequested);
  connect(m_recognizePage, &QPushButton::clicked, this, &OptionsWidget::pageRecognitionRequested);
  connect(m_recognizeDoctr, &QPushButton::clicked, this, &OptionsWidget::doctrRecognitionRequested);
  connect(m_recognizePero, &QPushButton::clicked, this, &OptionsWidget::peroRecognitionRequested);
  connect(m_recognizeChandra, &QPushButton::clicked, this, &OptionsWidget::chandraRecognitionRequested);
  connect(m_cancelRecognition, &QPushButton::clicked, this, &OptionsWidget::cancelRecognitionRequested);
  connect(m_paragraphLanguages, &QPushButton::clicked, this, &OptionsWidget::paragraphLanguagesRequested);
  connect(m_recognizeParagraph, &QPushButton::clicked, this, &OptionsWidget::paragraphRecognitionRequested);
  connect(m_confirm, &QCheckBox::toggled, this, &OptionsWidget::confirmationChanged);
  connect(m_exportRasters, &QPushButton::clicked, this, &OptionsWidget::rasterExportRequested);
  connect(m_confirmationStats, &QLabel::linkActivated, this, &OptionsWidget::showStatisticsPages);
  refreshPageControls();
}

void OptionsWidget::setRecognitionActive(const bool active) {
  m_recognitionActive = active;
  m_recognize->setEnabled(!active);
  m_recognizeDoctrPages->setEnabled(!active);
  m_recognizePeroPages->setEnabled(!active);
  m_recognizeChandraPages->setEnabled(!active);
  m_exportRasters->setEnabled(!active);
  refreshPageControls();
}

void OptionsWidget::setRecognitionCancelable(const bool active, const QString& modelName) {
  m_cancelRecognition->setText(modelName.isEmpty() ? tr("Cancel OCR") : tr("Cancel %1").arg(modelName));
  m_cancelRecognition->setToolTip(
      tr("Stop recognition and keep completed results.\n"
         "A remote or shared server may finish its current request."));
  m_cancelRecognition->setVisible(active);
  m_cancelRecognition->setEnabled(active);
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

void OptionsWidget::setProjectStatistics(ProjectStatistics statistics) {
  m_projectStatistics = std::move(statistics);
  const ProjectStatistics& stats = m_projectStatistics;
  const QString linkColor = QApplication::palette().color(QPalette::Link).name();
  const QStringList modelIds{QStringLiteral("tesseract"), QStringLiteral("doctr"), QStringLiteral("pero"),
                             QStringLiteral("chandra")};
  const QStringList modelNames{tr("Tesseract"), tr("docTR"), tr("PERO"), tr("Chandra")};
  const auto outputPages = [&stats](const QString& model) -> const std::vector<StatisticsPage>& {
    if (model == QStringLiteral("tesseract")) {
      return stats.pagesUsingTesseractOutput;
    }
    if (model == QStringLiteral("doctr")) {
      return stats.pagesUsingDoctrOutput;
    }
    return stats.pagesUsingPeroOutput;
  };
  const auto linkedCount = [&linkColor](const std::vector<StatisticsPage>& pages, const QString& category) {
    QString count = QString::number(static_cast<qulonglong>(pages.size())).toHtmlEscaped();
    if (!pages.empty()) {
      count = QStringLiteral("<a href=\"%1\" style=\"color:%2;\">%3</a>").arg(category, linkColor, count);
    }
    return count;
  };
  const auto modelRow = [&](const QString& label, const QString& category) {
    QStringList cells{QStringLiteral("<td>%1</td>").arg(label.toHtmlEscaped())};
    for (const QString& model : modelIds) {
      if (category == QStringLiteral("output") && model == QStringLiteral("chandra")) {
        cells.append(QStringLiteral("<td align=\"right\">&#8212;</td>"));
        continue;
      }
      const auto* pages
          = category == QStringLiteral("output") ? &outputPages(model) : modelStatisticsPages(stats, model, category);
      const std::vector<StatisticsPage> empty;
      cells.append(QStringLiteral("<td align=\"right\">%1</td>")
                       .arg(linkedCount(pages ? *pages : empty, category == QStringLiteral("output")
                                                                    ? QStringLiteral("output-%1").arg(model)
                                                                    : QStringLiteral("%1-%2").arg(category, model))));
    }
    return QStringLiteral("<tr>%1</tr>").arg(cells.join(QString()));
  };
  const auto sharedRow = [&](const QString& label, const std::vector<StatisticsPage>& pages, const QString& category) {
    return QStringLiteral("<tr><td>%1</td><td colspan=\"4\" align=\"right\">%2</td></tr>")
        .arg(label.toHtmlEscaped(), linkedCount(pages, category));
  };

  QStringList rows{
      QStringLiteral("<tr><th align=\"left\">%1</th><th align=\"right\">%2</th>"
                     "<th align=\"right\">%3</th><th align=\"right\">%4</th>"
                     "<th align=\"right\">%5</th></tr>")
          .arg(tr("Metric").toHtmlEscaped(), modelNames[0].toHtmlEscaped(), modelNames[1].toHtmlEscaped(),
               modelNames[2].toHtmlEscaped(), modelNames[3].toHtmlEscaped()),
      modelRow(tr("Output"), QStringLiteral("output")),
      modelRow(tr("Text"), QStringLiteral("text")),
      modelRow(tr("No text"), QStringLiteral("no-text")),
      modelRow(tr("Not run"), QStringLiteral("not-run")),
      modelRow(tr("Found none"), QStringLiteral("no-text-found")),
      modelRow(tr("Failed"), QStringLiteral("failed")),
      modelRow(tr("No-text rerun; earlier text retained"), QStringLiteral("no-text-retained")),
      modelRow(tr("Failed rerun; earlier text retained"), QStringLiteral("failed-retained")),
      sharedRow(tr("Confirmed"), stats.confirmedPages, QStringLiteral("confirmed")),
      sharedRow(tr("To review"), stats.pagesAwaitingReview, QStringLiteral("review")),
      sharedRow(tr("OCR comparison needed"), stats.pagesNeedingComparison, QStringLiteral("comparison-needed")),
      sharedRow(tr("OCR differences awaiting review"), stats.pagesWithPendingDifferences,
                QStringLiteral("comparison-pending"))};
  m_confirmationStats->setText(
      QStringLiteral("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"1\">%1</table>").arg(rows.join(QString())));
  m_statisticsGroup->setVisible(stats.totalPages > 0);
}

void OptionsWidget::showStatisticsPages(const QString& category) {
  const std::vector<StatisticsPage>* pages = nullptr;
  if (category == QStringLiteral("output-tesseract")) {
    pages = &m_projectStatistics.pagesUsingTesseractOutput;
  } else if (category == QStringLiteral("output-doctr")) {
    pages = &m_projectStatistics.pagesUsingDoctrOutput;
  } else if (category == QStringLiteral("output-pero")) {
    pages = &m_projectStatistics.pagesUsingPeroOutput;
  } else if (category == QStringLiteral("confirmed")) {
    pages = &m_projectStatistics.confirmedPages;
  } else if (category == QStringLiteral("review")) {
    pages = &m_projectStatistics.pagesAwaitingReview;
  } else if (category == QStringLiteral("comparison-needed")) {
    pages = &m_projectStatistics.pagesNeedingComparison;
  } else if (category == QStringLiteral("comparison-pending")) {
    pages = &m_projectStatistics.pagesWithPendingDifferences;
  } else {
    const QStringList modelIds{QStringLiteral("tesseract"), QStringLiteral("doctr"), QStringLiteral("pero"),
                               QStringLiteral("chandra")};
    bool recognized = false;
    for (const QString& model : modelIds) {
      const QString suffix = QStringLiteral("-") + model;
      if (!category.endsWith(suffix)) {
        continue;
      }
      const QString metric = category.left(category.size() - suffix.size());
      pages = modelStatisticsPages(m_projectStatistics, model, metric);
      recognized = pages != nullptr;
      break;
    }
    if (!recognized) {
      qWarning("Unknown Document OCR statistics category");
      return;
    }
  }
  if (pages->empty()) {
    return;
  }

  auto* menu = new QMenu(this);
  menu->setObjectName(QStringLiteral("documentOcrStatisticsPages"));
  menu->setToolTipsVisible(true);
  connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
  for (const StatisticsPage& page : *pages) {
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
    QAction* action = menu->addAction(tr("%1. %2").arg(static_cast<qulonglong>(page.pageNumber)).arg(name));
    action->setToolTip(path);
    connect(action, &QAction::triggered, this, [this, page] { emit goToPage(page.id); });
  }
  menu->popup(QCursor::pos());
}

void OptionsWidget::setPageContext(Page page,
                                   QString projectLanguages,
                                   QStringList installedLanguages,
                                   const int selectedParagraph,
                                   QString selectedModel,
                                   const bool hasImage,
                                   QString statusMessage) {
  m_page = std::move(page);
  m_projectLanguages = std::move(projectLanguages);
  m_installedLanguages = std::move(installedLanguages);
  m_selectedParagraph = selectedParagraph;
  m_selectedModel = std::move(selectedModel);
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
  m_selectedModel = QStringLiteral("tesseract");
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

void OptionsWidget::setSelectedParagraph(const int selectedParagraph, QString selectedModel) {
  m_selectedParagraph = selectedParagraph;
  m_selectedModel = std::move(selectedModel);
  refreshParagraphControls();
}

void OptionsWidget::refreshPageControls() {
  m_projectLanguagesButton->setText(
      tr("Tesseract languages: %1…").arg(m_projectLanguages.isEmpty() ? tr("not set") : m_projectLanguages));
  m_projectLanguagesButton->setEnabled(m_hasPageContext && !m_recognitionActive && !m_installedLanguages.isEmpty());
  const bool locked = m_hasPageContext && m_page.confirmed;
  const OutputModel outputModel = m_hasPageContext ? outputModelForPage(m_page) : OutputModel::Tesseract;
  {
    const QSignalBlocker blocker(m_outputModelGroup);
    m_outputModelGroup->button(static_cast<int>(outputModel))->setChecked(true);
  }
  m_outputModelTesseract->setEnabled(m_hasPageContext && !locked && !m_recognitionActive);
  m_outputModelDoctr->setEnabled(m_hasPageContext && !locked && !m_recognitionActive);
  m_outputModelPero->setEnabled(m_hasPageContext && !locked && !m_recognitionActive);
  m_applyParameters->setEnabled(m_hasPageContext && !m_recognitionActive);
  m_recognizePage->setEnabled(m_hasPageContext && m_hasImage && !locked && !m_recognitionActive
                              && available(m_projectLanguages));
  m_recognizePage->setToolTip(locked                          ? tr("Unconfirm this page before rerunning OCR.")
                              : available(m_projectLanguages) ? tr("Run full-page OCR on the current page.")
                                                              : tr("Select installed project OCR languages first."));
  m_recognizeDoctr->setEnabled(m_hasPageContext && m_hasImage && !locked && !m_recognitionActive);
  m_recognizeDoctr->setToolTip(locked ? tr("Unconfirm this page before running docTR.")
                                      : tr("Run full-page docTR OCR independently of Tesseract."));
  m_recognizePero->setEnabled(m_hasPageContext && m_hasImage && !locked && !m_recognitionActive);
  m_recognizePero->setToolTip(locked ? tr("Unconfirm this page before running PERO.")
                                     : tr("Run full-page PERO OCR independently of Tesseract."));
  m_recognizeChandra->setEnabled(m_hasPageContext && m_hasImage && !locked && !m_recognitionActive);
  m_recognizeChandra->setToolTip(locked ? tr("Unconfirm this page before running Chandra.")
                                        : tr("Run Chandra OCR on the configured SSH host for this page."));
  m_confirm->setEnabled(m_hasPageContext && m_hasImage && !m_recognitionActive
                        && (locked || hasCurrentOutputText(m_page)));
  {
    const QSignalBlocker blocker(m_confirm);
    m_confirm->setChecked(m_hasPageContext && m_page.confirmed);
  }
  m_exportRasters->setEnabled(m_hasPageContext && !m_recognitionActive);

  m_status->setText(m_statusMessage);
  m_status->setVisible(!m_statusMessage.isEmpty());
  const bool tesseractFoundNoText = m_page.paragraphs.isEmpty() && m_page.lastOcrAttempt == OcrAttemptStatus::NoText;
  const QString reviewMessage
      = !m_hasPageContext ? QString()
        : m_page.stale    ? tr("Stale OCR: page geometry changed. Recognize the page again to align the text.")
        : unresolvedOcrCorrections(m_page) > 0
            ? tr("Some approved corrections cannot be matched to the selected OCR output. Review them before export.")
        : tesseractFoundNoText               ? tr("Tesseract found no text.")
        : outputParagraphs(m_page).isEmpty() ? tr("No text from the selected OCR result.")
                                             : QString();
  m_review->setText(reviewMessage);
  m_review->setVisible(!reviewMessage.isEmpty());

  QStringList statistics;
  if (m_hasPageContext && m_page.hasRecognitionStatistics && m_page.recognitionStatistics.otsuAttempted) {
    const RecognitionStatistics& run = m_page.recognitionStatistics;
    statistics.append(
        tr("Tesseract: %1 word boxes; %2.").arg(run.otsuBoxes).arg(formatDuration(run.totalMilliseconds)));
  }
  const auto doctr = m_page.modelResults.find(QStringLiteral("doctr"));
  if (m_hasPageContext && doctr != m_page.modelResults.end()) {
    const OcrModelResult& result = doctr->second;
    const int boxes = wordBoxCount(result);
    const QString boxLabel = boxes == 1 ? tr("word box") : tr("word boxes");
    QString line = tr("docTR: %1 %2; %3.").arg(boxes).arg(boxLabel, formatDuration(result.elapsedMilliseconds));
    if (result.geometryKey != m_page.geometryKey) {
      line += tr(" (saved for a different OCR input)");
    }
    statistics.append(line);
  }
  const auto pero = m_page.modelResults.find(QStringLiteral("pero"));
  if (m_hasPageContext && pero != m_page.modelResults.end()) {
    const OcrModelResult& result = pero->second;
    const int boxes = wordBoxCount(result);
    const QString boxLabel = boxes == 1 ? tr("word box") : tr("word boxes");
    QString line = tr("PERO: %1 %2; %3.").arg(boxes).arg(boxLabel, formatDuration(result.elapsedMilliseconds));
    if (result.geometryKey != m_page.geometryKey) {
      line += tr(" (saved for a different OCR input)");
    }
    statistics.append(line);
  }
  const auto chandra = m_page.modelResults.find(QStringLiteral("chandra"));
  if (m_hasPageContext && chandra != m_page.modelResults.end()) {
    const OcrModelResult& result = chandra->second;
    QString line = tr("Chandra: %1.").arg(formatDuration(result.elapsedMilliseconds));
    if (result.geometryKey != m_page.geometryKey) {
      line += tr(" (saved for a different OCR input)");
    }
    statistics.append(line);
  }
  const QString runStatistics = statistics.join(QLatin1Char('\n'));
  m_runStats->setText(runStatistics);
  m_runStats->setVisible(!runStatistics.isEmpty());

  refreshParagraphControls();
}

void OptionsWidget::refreshParagraphControls() {
  const bool tesseractSelected = m_selectedModel == QStringLiteral("tesseract");
  const auto selectedResult = m_page.modelResults.find(m_selectedModel);
  const bool alternateCurrent = selectedResult != m_page.modelResults.end()
                                && selectedResult->second.geometryKey == m_page.geometryKey && !m_page.stale
                                && !selectedResult->second.paragraphs.isEmpty();
  const int paragraphCount
      = tesseractSelected
            ? m_page.paragraphs.size()
            : (selectedResult == m_page.modelResults.end() ? 0 : selectedResult->second.paragraphs.size());
  const bool selected = m_hasPageContext && m_selectedParagraph >= 0 && m_selectedParagraph < paragraphCount;
  const QString languages
      = selected && tesseractSelected && !m_page.paragraphs[m_selectedParagraph].languageOverride.isEmpty()
            ? m_page.paragraphs[m_selectedParagraph].languageOverride
            : m_projectLanguages;
  const bool locked = m_hasPageContext && m_page.confirmed;
  m_paragraphLanguages->setEnabled(selected && tesseractSelected && !locked && !m_recognitionActive);
  m_recognizeParagraph->setText(tesseractSelected                            ? tr("Recognize Tesseract paragraph")
                                : m_selectedModel == QStringLiteral("doctr") ? tr("Recognize docTR paragraph")
                                                                             : tr("PERO paragraph OCR unavailable"));
  m_recognizeParagraph->setEnabled(selected && m_hasImage && !m_page.stale && !m_recognitionActive && !locked
                                   && (tesseractSelected
                                           ? m_page.model == QStringLiteral("tesseract") && available(languages)
                                           : m_selectedModel == QStringLiteral("doctr") && alternateCurrent));
  m_recognizeParagraph->setToolTip(locked              ? tr("Unconfirm this page before rerunning OCR.")
                                   : tesseractSelected ? tr("Rerun Tesseract on the selected paragraph.")
                                   : m_selectedModel == QStringLiteral("doctr")
                                       ? tr("Run docTR on the selected docTR paragraph.")
                                       : tr("PERO supports full-page recognition only."));
  if (selected) {
    if (!tesseractSelected) {
      const QString modelName = m_selectedModel == QStringLiteral("doctr") ? tr("docTR") : tr("PERO");
      m_paragraphInfo->setText(tr("%1 paragraph %2.").arg(modelName).arg(m_selectedParagraph + 1));
    } else {
      const Paragraph& paragraph = m_page.paragraphs[m_selectedParagraph];
      m_paragraphInfo->setText(
          tr("OCR languages: %1\nRecognized with: %2")
              .arg(paragraph.languageOverride.isEmpty() ? tr("project (%1)").arg(m_projectLanguages) : languages,
                   paragraph.recognizedWith));
    }
  } else {
    m_paragraphInfo->clear();
  }
}
}  // namespace document_ocr
