// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QMetaObject>
#include <QStringList>

#include <cstddef>
#include <map>
#include <vector>

#include "FilterOptionsWidget.h"
#include "Model.h"

class QLabel;
class QButtonGroup;
class QCheckBox;
class QProgressBar;
class QPushButton;
class QRadioButton;
class CollapsibleGroupBox;

namespace document_ocr {
struct StatisticsPage {
  PageId id;
  std::size_t pageNumber = 0;
};

struct ModelStatistics {
  std::vector<StatisticsPage> pagesWithText;
  std::vector<StatisticsPage> pagesWithoutText;
  std::vector<StatisticsPage> pagesNotRun;
  std::vector<StatisticsPage> pagesFoundNoText;
  std::vector<StatisticsPage> failedPagesWithoutText;
  std::vector<StatisticsPage> noTextAttemptsWithText;
  std::vector<StatisticsPage> failedAttemptsWithText;
};

struct ProjectStatistics {
  std::size_t totalPages = 0;
  std::vector<StatisticsPage> pagesUsingTesseractOutput;
  std::vector<StatisticsPage> pagesUsingDoctrOutput;
  std::vector<StatisticsPage> pagesUsingPeroOutput;
  std::vector<StatisticsPage> confirmedPages;
  std::vector<StatisticsPage> pagesAwaitingReview;
  std::vector<StatisticsPage> pagesNeedingComparison;
  std::vector<StatisticsPage> pagesWithPendingDifferences;
  std::map<QString, ModelStatistics> modelStatistics;
};

class OptionsWidget : public FilterOptionsWidget {
  Q_OBJECT

 public:
  OptionsWidget();

  void setRecognitionActive(bool active);
  void setRecognitionCancelable(bool active, const QString& modelName = {});
  bool recognitionActive() const { return m_recognitionActive; }
  void setProgress(const QString& text, int completed = -1, int total = -1);
  void clearProgress();
  void setProjectStatistics(ProjectStatistics statistics);
  void setSelectedParagraph(int selectedParagraph, QString selectedModel);
  void setPageContext(Page page,
                      QString projectLanguages,
                      QStringList installedLanguages,
                      int selectedParagraph,
                      QString selectedModel,
                      bool hasImage,
                      QString statusMessage);
  void clearPageContext();

 signals:
  void recognitionDialogRequested();
  void doctrBatchRecognitionRequested();
  void peroBatchRecognitionRequested();
  void chandraBatchRecognitionRequested();
  void applyDialogRequested();
  void outputModelChanged(OutputModel model);
  void projectLanguagesRequested();
  void pageRecognitionRequested();
  void doctrRecognitionRequested();
  void peroRecognitionRequested();
  void chandraRecognitionRequested();
  void cancelRecognitionRequested();
  void paragraphLanguagesRequested();
  void paragraphRecognitionRequested();
  void confirmationChanged(bool confirmed);
  void rasterExportRequested();

 private:
  void refreshPageControls();
  void refreshParagraphControls();
  bool available(const QString& languages) const;
  void showStatisticsPages(const QString& category);

  CollapsibleGroupBox* m_pageGroup;
  CollapsibleGroupBox* m_paragraphGroup;
  CollapsibleGroupBox* m_reviewGroup;
  CollapsibleGroupBox* m_statisticsGroup;
  QPushButton* m_recognize;
  QPushButton* m_recognizeDoctrPages;
  QPushButton* m_recognizePeroPages;
  QPushButton* m_recognizeChandraPages;
  QPushButton* m_projectLanguagesButton;
  QPushButton* m_recognizePage;
  QPushButton* m_recognizeDoctr;
  QPushButton* m_recognizePero;
  QPushButton* m_recognizeChandra;
  QPushButton* m_cancelRecognition;
  QPushButton* m_paragraphLanguages;
  QPushButton* m_recognizeParagraph;
  QPushButton* m_exportRasters;
  QLabel* m_confirmationStats;
  QButtonGroup* m_outputModelGroup;
  QRadioButton* m_outputModelTesseract;
  QRadioButton* m_outputModelDoctr;
  QRadioButton* m_outputModelPero;
  QCheckBox* m_confirm;
  QPushButton* m_applyParameters;
  QLabel* m_status;
  QLabel* m_review;
  QLabel* m_runStats;
  QLabel* m_paragraphInfo;
  QLabel* m_progressLabel;
  QProgressBar* m_progressBar;
  Page m_page;
  QString m_projectLanguages;
  QStringList m_installedLanguages;
  QString m_statusMessage;
  ProjectStatistics m_projectStatistics;
  int m_selectedParagraph = -1;
  QString m_selectedModel{QStringLiteral("tesseract")};
  bool m_hasImage = false;
  bool m_hasPageContext = false;
  bool m_recognitionActive = false;
};
}  // namespace document_ocr
