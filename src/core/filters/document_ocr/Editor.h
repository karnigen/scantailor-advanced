// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QStringList>
#include <QWidget>

#include <memory>

#include "Model.h"
#include "PageId.h"

class QImage;

namespace document_ocr {
class Editor : public QWidget {
  Q_OBJECT

 public:
  explicit Editor(QWidget* parent = nullptr);
  ~Editor() override;

  void display(const QImage& image,
               const Page& page,
               const QByteArray& geometryKey,
               const QString& projectLanguages,
               const QStringList& installedLanguages,
               const QString& status,
               const QString& chandraMarkdownPath = {},
               const PageId& pageId = {});
  void refreshChandraPage(const PageId& pageId, const Page& page, const QByteArray& geometryKey);
  void editProjectLanguages();
  void setActiveModel(const QString& model);
  void recognizePageFromOptions();
  void recognizeDoctrFromOptions();
  void recognizePeroFromOptions();
  void editSelectedParagraphLanguages();
  void recognizeSelectedParagraph();
  void setPageConfirmed(bool confirmed);

 signals:
  void recognizePage(QString languages);
  void recognizeDoctr();
  void recognizePero();
  void recognizeParagraph(int index, QString languages);
  void recognizeDoctrParagraph(int index);
  void edited(document_ocr::Page page);
  void comparisonReviewChanged(const std::optional<ComparisonReview>& review);
  void projectLanguagesChanged(QString languages);
  void selectionChanged(int selectedParagraph, QString selectedModel);
  void pageControlsChanged(document_ocr::Page page,
                           QString projectLanguages,
                           QStringList installedLanguages,
                           int selectedParagraph,
                           QString selectedModel,
                           bool hasImage,
                           QString statusMessage);

 private:
  class Impl;
  std::unique_ptr<Impl> m_impl;
};
}  // namespace document_ocr
