// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <core/ApplicationSettings.h>

#include <QObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>

#include <functional>

class ExternalToolCheck : public QObject {
 public:
  enum class Tool { Tesseract, Doctr, DoctrStop, Pero, PdfImages, PdfToCairo };
  using Callback = std::function<void(bool, const QString&)>;

  ExternalToolCheck(Tool tool, const ExternalToolSettings& settings, Callback callback, QObject* parent);
  ~ExternalToolCheck() override;
  void start();

 private:
  enum class Stage { Version, Languages, Functional };
  void run(const QStringList& arguments);
  void processFinished(int exitCode, QProcess::ExitStatus exitStatus);
  void finish(bool success, const QString& detail);
  bool createSample();

  Tool m_tool;
  Callback m_callback;
  QTemporaryDir m_directory;
  QProcess m_process;
  QTimer m_timer;
  QString m_program;
  QString m_modelConfig;
  QString m_device;
  QString m_version;
  QString m_language;
  Stage m_stage = Stage::Version;
  bool m_finished = false;
};
