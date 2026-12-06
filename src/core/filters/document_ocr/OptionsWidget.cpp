// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "OptionsWidget.h"

#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace document_ocr {
OptionsWidget::OptionsWidget()
    : m_recognize(new QPushButton(tr("OCR…"), this)),
      m_applyConfirmation(new QPushButton(tr("Apply confirmation to…"), this)),
      m_progressLabel(new QLabel(this)),
      m_progressBar(new QProgressBar(this)) {
  auto* layout = new QVBoxLayout(this);
  auto* hint = new QLabel(
      tr("Document OCR runs one local Tesseract pass using Otsu thresholding. Select a paragraph to change its OCR "
         "language."));
  hint->setWordWrap(true);
  layout->addWidget(hint);

  m_recognize->setObjectName(QStringLiteral("documentOcrBatchRecognize"));
  m_applyConfirmation->setObjectName(QStringLiteral("documentOcrApplyConfirmation"));
  layout->addWidget(m_recognize);
  layout->addWidget(m_applyConfirmation);

  m_progressLabel->setAccessibleName(tr("OCR progress"));
  m_progressLabel->setWordWrap(true);
  m_progressLabel->setTextFormat(Qt::PlainText);
  m_progressLabel->hide();
  layout->addWidget(m_progressLabel);

  m_progressBar->setAccessibleName(tr("OCR progress"));
  m_progressBar->setTextVisible(false);
  m_progressBar->hide();
  layout->addWidget(m_progressBar);
  layout->addStretch();

  connect(m_recognize, &QPushButton::clicked, this, &OptionsWidget::recognitionDialogRequested);
  connect(m_applyConfirmation, &QPushButton::clicked, this, &OptionsWidget::confirmationDialogRequested);
}

void OptionsWidget::setRecognitionActive(const bool active) {
  m_recognitionActive = active;
  m_recognize->setEnabled(!active);
  m_applyConfirmation->setEnabled(!active);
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
}  // namespace document_ocr
