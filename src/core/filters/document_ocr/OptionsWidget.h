// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QMetaObject>
#include <QStringList>

#include <cstddef>

#include "FilterOptionsWidget.h"
#include "Model.h"

class QLabel;
class QCheckBox;
class QComboBox;
class QIntValidator;
class QProgressBar;
class QPushButton;
class CollapsibleGroupBox;

namespace document_ocr {
class OptionsWidget : public FilterOptionsWidget {
  Q_OBJECT

 public:
  OptionsWidget();

  void setRecognitionActive(bool active);
  bool recognitionActive() const { return m_recognitionActive; }
  void setProgress(const QString& text, int completed = -1, int total = -1);
  void clearProgress();
  void setConfirmationStats(std::size_t unconfirmedPages, std::size_t totalPages);
  void setPageContext(Page page,
                      QString projectLanguages,
                      QStringList installedLanguages,
                      int selectedParagraph,
                      bool hasImage,
                      QString statusMessage);
  void clearPageContext();

 signals:
  void recognitionDialogRequested();
  void confirmationDialogRequested();
  void projectLanguagesRequested();
  void pageRecognitionRequested();
  void paragraphLanguagesRequested();
  void textLanguageRequested();
  void paragraphRecognitionRequested();
  void confirmationChanged(bool confirmed);
  void pdfExportRequested(int dpi);

 private:
  void refreshPageControls();
  bool available(const QString& languages) const;

  CollapsibleGroupBox* m_pageGroup;
  CollapsibleGroupBox* m_paragraphGroup;
  CollapsibleGroupBox* m_reviewGroup;
  QPushButton* m_recognize;
  QPushButton* m_applyConfirmation;
  QPushButton* m_projectLanguagesButton;
  QPushButton* m_recognizePage;
  QPushButton* m_paragraphLanguages;
  QPushButton* m_textLanguage;
  QPushButton* m_recognizeParagraph;
  QPushButton* m_export;
  QLabel* m_confirmationStats;
  QCheckBox* m_confirm;
  QComboBox* m_dpi;
  QLabel* m_status;
  QLabel* m_review;
  QLabel* m_runStats;
  QLabel* m_paragraphInfo;
  QLabel* m_progressLabel;
  QProgressBar* m_progressBar;
  QIntValidator* m_dpiValidator;
  int m_customDpiItemIndex = -1;
  QString m_customDpiString{QStringLiteral("300")};
  QMetaObject::Connection m_dpiEditConnection;
  Page m_page;
  QString m_projectLanguages;
  QStringList m_installedLanguages;
  QString m_statusMessage;
  int m_selectedParagraph = -1;
  bool m_hasImage = false;
  bool m_hasPageContext = false;
  bool m_recognitionActive = false;
};
}  // namespace document_ocr
