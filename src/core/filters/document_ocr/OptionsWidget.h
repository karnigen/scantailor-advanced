// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "FilterOptionsWidget.h"

class QLabel;
class QProgressBar;
class QPushButton;

namespace document_ocr {
class OptionsWidget : public FilterOptionsWidget {
  Q_OBJECT

 public:
  OptionsWidget();

  void setRecognitionActive(bool active);
  bool recognitionActive() const { return m_recognitionActive; }
  void setProgress(const QString& text, int completed = -1, int total = -1);
  void clearProgress();

 signals:
  void recognitionDialogRequested();
  void confirmationDialogRequested();

 private:
  QPushButton* m_recognize;
  QPushButton* m_applyConfirmation;
  QLabel* m_progressLabel;
  QProgressBar* m_progressBar;
  bool m_recognitionActive = false;
};
}  // namespace document_ocr
