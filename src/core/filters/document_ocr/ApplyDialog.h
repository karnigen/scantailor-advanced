// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QDialog>
#include <QString>

#include <array>
#include <set>

#include "PageId.h"
#include "PageSequence.h"

class QButtonGroup;
class QCheckBox;
class QRadioButton;
class PageSelectionAccessor;

namespace document_ocr {
class ApplyDialog : public QDialog {
  Q_OBJECT

 public:
  enum class Purpose { Recognition, Confirmation, RasterExport };
  enum class RecognitionMethod { Tesseract, DocTR };

  ApplyDialog(QWidget* parent,
              const PageId& currentPage,
              const PageSelectionAccessor& pageSelectionAccessor,
              Purpose purpose,
              bool currentConfirmation = false,
              QString rasterExportDirectory = {},
              RecognitionMethod recognitionMethod = RecognitionMethod::Tesseract);

  std::set<PageId> selectedPages() const;
  bool shouldApplyConfirmation() const;
  bool confirmationValue() const;
  bool clearExistingRasterPngs() const;
  bool skipExistingOcrResults() const;

 private slots:
  void submit();

 private:
  std::set<PageId> resolveSelection() const;

  PageSequence m_pages;
  PageId m_currentPage;
  std::set<PageId> m_selectedPages;
  QButtonGroup* m_scopeGroup;
  const bool m_currentConfirmation;
  QCheckBox* m_applyConfirmationState = nullptr;
  QCheckBox* m_clearExistingRasterPngs = nullptr;
  QCheckBox* m_skipExistingOcrResults = nullptr;
  std::array<QRadioButton*, 7> m_scopeButtons{};
  std::set<PageId> m_pagesToApply;
};
}  // namespace document_ocr
