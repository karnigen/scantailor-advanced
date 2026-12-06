// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QStringList>
#include <QWidget>

#include <memory>

#include "Model.h"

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
               const QString& status);

 signals:
  void recognizePage(QString languages);
  void recognizeParagraph(int index, QString languages);
  void recognizeGptPage(QString languages);
  void edited(document_ocr::Page page);
  void projectLanguagesChanged(QString languages);
  void exportPdf(int dpi);

 private:
  class Impl;
  std::unique_ptr<Impl> m_impl;
};
}  // namespace document_ocr
