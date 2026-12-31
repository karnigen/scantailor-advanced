// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QDialog>
#include <QStringList>

#include "ExternalToolCheck.h"
#include "ui_SettingsDialog.h"

class QLabel;
class QComboBox;
class QLineEdit;
class QNetworkAccessManager;
class QNetworkReply;
class QPushButton;
class QWidget;

class SettingsDialog : public QDialog {
  Q_OBJECT
 public:
  explicit SettingsDialog(QWidget* parent = nullptr);

  ~SettingsDialog() override;

  void selectPageNumberOcrTab();

 public slots:
  void accept() override;

 signals:
  void settingsChanged();
  void tesseractSettingsChanged();

 private:
  struct ToolWidgets {
    QLineEdit* executable = nullptr;
    QLabel* statusIcon = nullptr;
    QLabel* status = nullptr;
    QPushButton* check = nullptr;
  };
  enum class ToolStatus { Neutral, Checking, Success, Error };

  bool commitChanges();
  void setupExternalTools();
  void checkExternalTool(ExternalToolCheck::Tool tool);
  void checkDoctrLauncher();
  void stopDoctrServer();
  void setExternalToolStatus(ToolWidgets& widgets, const QString& text, ToolStatus status);
  ExternalToolSettings externalToolSettings() const;
  void refreshOllamaModels();
  void updateOllamaModels(const QStringList& models, const QStringList& localModels, const QString& status);

 private slots:
  void blackOnWhiteDetectionToggled(bool checked);

 private:
  Ui::SettingsDialog ui;
  QNetworkAccessManager* m_ollamaNetworkManager = nullptr;
  QNetworkReply* m_ollamaModelReply = nullptr;
  QWidget* m_externalToolsTab = nullptr;
  ToolWidgets m_tesseractWidgets;
  ToolWidgets m_doctrWidgets;
  ToolWidgets m_peroWidgets;
  ToolWidgets m_pdfImagesWidgets;
  ToolWidgets m_pdfToCairoWidgets;
  QLineEdit* m_tessdataEdit = nullptr;
  QLineEdit* m_peroConfigEdit = nullptr;
  QComboBox* m_peroDevice = nullptr;
  QLineEdit* m_chandraHostEdit = nullptr;
  QLineEdit* m_chandraProjectEdit = nullptr;
  QPushButton* m_doctrStop = nullptr;
  ExternalToolSettings m_originalToolSettings;
  bool m_externalToolsChecked = false;
};
