// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QDialog>
#include <QStringList>

#include "ui_SettingsDialog.h"

class QNetworkAccessManager;
class QNetworkReply;

class SettingsDialog : public QDialog {
  Q_OBJECT
 public:
  explicit SettingsDialog(QWidget* parent = nullptr);

  ~SettingsDialog() override;

 public slots:
  void accept() override;

 signals:
  void settingsChanged();

 private:
  bool commitChanges();
  void refreshOllamaModels();
  void updateOllamaModels(const QStringList& models, const QString& status);

 private slots:
  void blackOnWhiteDetectionToggled(bool checked);

 private:
  Ui::SettingsDialog ui;
  QNetworkAccessManager* m_ollamaNetworkManager = nullptr;
  QNetworkReply* m_ollamaModelReply = nullptr;
};
