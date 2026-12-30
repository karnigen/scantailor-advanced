// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "ExternalToolCheck.h"

#include <core/filters/document_ocr/Engine.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QImage>
#include <QPainter>
#include <QPdfWriter>
#include <QStandardPaths>

#include <utility>

ExternalToolCheck::ExternalToolCheck(Tool tool,
                                     const ExternalToolSettings& settings,
                                     Callback callback,
                                     QObject* parent)
    : QObject(parent), m_tool(tool), m_callback(std::move(callback)) {
  if (tool == Tool::Tesseract) {
    m_program = settings.tesseractExecutable();
    m_process.setProcessEnvironment(settings.tesseractEnvironment());
  } else if (tool == Tool::Doctr || tool == Tool::DoctrStop) {
    m_program = settings.doctrExecutable();
  } else if (tool == Tool::Pero) {
    m_program = settings.peroExecutable();
    m_modelConfig = settings.peroConfig;
    m_device = settings.peroDevice;
  } else {
    const QProcessEnvironment environment = settings.pdfEnvironment();
    const QString key = tool == Tool::PdfImages ? QStringLiteral("PDFIMAGES") : QStringLiteral("PDFTOCAIRO");
    const QString fallback = tool == Tool::PdfImages ? QStringLiteral("pdfimages") : QStringLiteral("pdftocairo");
    m_program = environment.value(key, fallback);
    if (m_program.isEmpty()) {
      m_program = fallback;
    }
    m_process.setProcessEnvironment(environment);
  }
  m_timer.setSingleShot(true);
  connect(&m_timer, &QTimer::timeout, this, [this] { finish(false, tr("The check timed out.")); });
  connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) {
      finish(false, tr("Could not start %1: %2").arg(m_program, m_process.errorString()));
    }
  });
  connect(&m_process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
          &ExternalToolCheck::processFinished);
}

ExternalToolCheck::~ExternalToolCheck() {
  if (m_process.state() != QProcess::NotRunning) {
    m_process.kill();
    m_process.waitForFinished();
  }
}

void ExternalToolCheck::start() {
  if (m_tool == Tool::DoctrStop) {
    m_stage = Stage::Functional;
    run({QStringLiteral("--stop-server")});
    return;
  }
  if (!m_directory.isValid() || !createSample()) {
    finish(false, tr("Could not create the temporary test files."));
    return;
  }
  if (m_tool == Tool::Doctr) {
    m_stage = Stage::Functional;
    run({m_directory.filePath(QStringLiteral("sample.png")), QStringLiteral("--output"),
         m_directory.filePath(QStringLiteral("result.json"))});
    return;
  }
  if (m_tool == Tool::Pero) {
    m_stage = Stage::Functional;
    run({m_directory.filePath(QStringLiteral("sample.png")), QStringLiteral("--config"), m_modelConfig,
         QStringLiteral("--device"), m_device, QStringLiteral("--output"),
         m_directory.filePath(QStringLiteral("result.json"))});
    return;
  }
  run({m_tool == Tool::Tesseract ? QStringLiteral("--version") : QStringLiteral("-v")});
}

bool ExternalToolCheck::createSample() {
  QImage image(480, 160, QImage::Format_RGB32);
  image.fill(Qt::white);
  {
    QPainter painter(&image);
    QFont font = painter.font();
    font.setPixelSize(100);
    painter.setFont(font);
    painter.setPen(Qt::black);
    painter.drawText(image.rect(), Qt::AlignCenter, QStringLiteral("123"));
  }
  if (!image.save(m_directory.filePath(QStringLiteral("sample.png")), "PNG")) {
    return false;
  }
  if (m_tool == Tool::Tesseract || m_tool == Tool::Doctr || m_tool == Tool::Pero) {
    return true;
  }
  QPdfWriter pdf(m_directory.filePath(QStringLiteral("sample.pdf")));
  pdf.setResolution(72);
  QPainter painter(&pdf);
  if (!painter.isActive()) {
    return false;
  }
  painter.drawImage(QPoint(0, 0), image);
  return painter.end();
}

void ExternalToolCheck::run(const QStringList& arguments) {
  m_process.start(m_program, arguments);
  m_timer.start(m_tool == Tool::Pero ? 1800000 : m_tool == Tool::Doctr ? 180000 : 10000);
}

void ExternalToolCheck::processFinished(int exitCode, QProcess::ExitStatus exitStatus) {
  if (m_finished) {
    return;
  }
  m_timer.stop();
  const QString output = QString::fromLocal8Bit(m_process.readAllStandardOutput()).trimmed();
  const QString errors = QString::fromLocal8Bit(m_process.readAllStandardError()).trimmed();
  if (exitStatus != QProcess::NormalExit || exitCode != 0) {
    finish(false, errors.isEmpty() ? tr("The check exited with code %1.").arg(exitCode) : errors);
    return;
  }

  if (m_tool == Tool::DoctrStop) {
    if (output != QLatin1String("The docTR server was stopped.")
        && output != QLatin1String("The docTR server is not running.")) {
      finish(false, tr("The launcher did not confirm that the docTR server was stopped."));
    } else {
      finish(true, output);
    }
    return;
  }

  if (m_stage == Stage::Version) {
    m_version = (output.isEmpty() ? errors : output).section(QLatin1Char('\n'), 0, 0).trimmed();
    if (m_version.isEmpty()) {
      finish(false, tr("The program did not report a version."));
    } else if (m_tool == Tool::Tesseract) {
      m_stage = Stage::Languages;
      run({QStringLiteral("--list-langs")});
    } else {
      m_stage = Stage::Functional;
      const QString pdf = m_directory.filePath(QStringLiteral("sample.pdf"));
      const QString destination = m_directory.filePath(QStringLiteral("result"));
      if (m_tool == Tool::PdfImages) {
        run({QStringLiteral("-all"), pdf, destination});
      } else {
        run({QStringLiteral("-png"), QStringLiteral("-singlefile"), pdf, destination});
      }
    }
    return;
  }

  if (m_stage == Stage::Languages) {
    QStringList languages;
    for (const QString& line : output.split(QLatin1Char('\n'))) {
      const QString language = line.trimmed();
      if (!language.isEmpty() && !language.startsWith(QLatin1String("List of available languages"))
          && language != QLatin1String("osd")) {
        languages.append(language);
      }
    }
    if (languages.isEmpty()) {
      finish(false, tr("No usable Tesseract language data was found.") + QLatin1Char(' ') + errors);
      return;
    }
    m_language = languages.contains(QStringLiteral("eng")) ? QStringLiteral("eng") : languages.first();
    m_stage = Stage::Functional;
    run({m_directory.filePath(QStringLiteral("sample.png")), QStringLiteral("stdout"), QStringLiteral("-l"), m_language,
         QStringLiteral("--psm"), QStringLiteral("7"), QStringLiteral("-c"), QStringLiteral("tessedit_create_tsv=1")});
    return;
  }

  if (m_tool == Tool::Tesseract) {
    if (!output.startsWith(QLatin1String("level\tpage_num\t"))) {
      finish(false, tr("Tesseract did not produce valid TSV output."));
      return;
    }
  } else if (m_tool == Tool::Doctr || m_tool == Tool::Pero) {
    QFile file(m_directory.filePath(QStringLiteral("result.json")));
    if (!file.open(QIODevice::ReadOnly)) {
      finish(false, tr("Could not read the OCR test result: %1").arg(file.errorString()));
      return;
    }
    document_ocr::OcrModelResult result;
    QString error;
    const bool parsed = m_tool == Tool::Doctr
                            ? document_ocr::parseDoctrJson(file.readAll(), QSize(480, 160), result, error)
                            : document_ocr::parsePeroJson(file.readAll(), QSize(480, 160), result, error);
    if (!parsed) {
      finish(false, error);
      return;
    }
    if (result.paragraphs.isEmpty()) {
      finish(false, tr("%1 did not recognize text in the test image.")
                        .arg(m_tool == Tool::Doctr ? QStringLiteral("docTR") : QStringLiteral("PERO")));
      return;
    }
    finish(true, tr("%1 OCR test succeeded%2.")
                     .arg(m_tool == Tool::Doctr ? QStringLiteral("docTR") : QStringLiteral("PERO"),
                          result.engineVersion.isEmpty() ? QString() : tr(" (version %1)").arg(result.engineVersion)));
    return;
  } else if (m_tool == Tool::PdfImages) {
    const QStringList images = QDir(m_directory.path()).entryList({QStringLiteral("result-*")}, QDir::Files);
    if (images.isEmpty() || QFileInfo(m_directory.filePath(images.first())).size() <= 0) {
      finish(false, tr("No image was extracted from the test PDF."));
      return;
    }
  } else if (QImage(m_directory.filePath(QStringLiteral("result.png"))).isNull()) {
    finish(false, tr("The test PDF did not produce a readable PNG."));
    return;
  }

  const QString resolved = QStandardPaths::findExecutable(m_program);
  QString detail = tr("%1 — %2").arg(m_version, resolved.isEmpty() ? m_program : QDir::toNativeSeparators(resolved));
  if (!m_language.isEmpty()) {
    detail += tr(" (test language: %1)").arg(m_language);
  }
  finish(true, detail);
}

void ExternalToolCheck::finish(bool success, const QString& detail) {
  if (m_finished) {
    return;
  }
  m_finished = true;
  m_timer.stop();
  if (m_process.state() != QProcess::NotRunning) {
    m_process.kill();
  }
  m_callback(success, detail);
  deleteLater();
}
