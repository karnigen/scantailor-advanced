// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "ProjectBackup.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include "PathUtils.h"

std::filesystem::path projectOcrSidecarPath(const std::filesystem::path& projectFilePath) {
  std::filesystem::path sidecarPath(projectFilePath);
  sidecarPath += ".ocr.sqlite";
  return sidecarPath;
}

namespace {
bool copyFile(QFile& source, QSaveFile& destination, QString* errorMessage) {
  if (!destination.open(QIODevice::WriteOnly)) {
    if (errorMessage) {
      *errorMessage = destination.errorString();
    }
    return false;
  }
  while (!source.atEnd()) {
    const QByteArray contents = source.read(1024 * 1024);
    if (contents.isEmpty() && source.error() != QFileDevice::NoError) {
      destination.cancelWriting();
      if (errorMessage) {
        *errorMessage = source.errorString();
      }
      return false;
    }
    if (destination.write(contents) != contents.size()) {
      destination.cancelWriting();
      if (errorMessage) {
        *errorMessage = destination.errorString();
      }
      return false;
    }
  }
  if (source.error() != QFileDevice::NoError) {
    destination.cancelWriting();
    if (errorMessage) {
      *errorMessage = source.errorString();
    }
    return false;
  }
  if (!destination.commit()) {
    if (errorMessage) {
      *errorMessage = destination.errorString();
    }
    return false;
  }
  return true;
}
}  // namespace

bool createProjectBackup(const std::filesystem::path& projectFilePath, const int backupCount, QString* errorMessage) {
  if (errorMessage) {
    errorMessage->clear();
  }
  if (backupCount <= 0) {
    return true;
  }

  const QString qtProjectFilePath(core::toQString(projectFilePath));
  QFile source(qtProjectFilePath);
  if (!source.open(QIODevice::ReadOnly)) {
    if (errorMessage) {
      *errorMessage = source.errorString();
    }
    return false;
  }
  const std::filesystem::path sourceSidecarPath(projectOcrSidecarPath(projectFilePath));
  QFile sourceSidecar(core::toQString(sourceSidecarPath));
  const bool hasSidecar = QFileInfo::exists(core::toQString(sourceSidecarPath));
  if (hasSidecar && !sourceSidecar.open(QIODevice::ReadOnly)) {
    if (errorMessage) {
      *errorMessage = sourceSidecar.errorString();
    }
    return false;
  }

  std::filesystem::path backupDirectoryPath(projectFilePath);
  backupDirectoryPath += ".backups";
  const QString qtBackupDirectoryPath(core::toQString(backupDirectoryPath));
  if (!QDir().mkpath(qtBackupDirectoryPath)) {
    if (errorMessage) {
      *errorMessage = QStringLiteral("Unable to create the project backup directory: %1").arg(qtBackupDirectoryPath);
    }
    return false;
  }

  const QDir backupDirectory(qtBackupDirectoryPath);
  const QString timestamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
  std::filesystem::path backupPath;
  for (int suffix = 0; suffix < 1000; ++suffix) {
    const QString suffixText = suffix == 0 ? QString() : QStringLiteral("-%1").arg(suffix, 3, 10, QLatin1Char('0'));
    const QString fileName = timestamp + suffixText + QStringLiteral(".ScanTailor");
    backupPath = backupDirectoryPath / core::toFileSystemPath(fileName);
    std::filesystem::path backupSidecarPath(backupPath);
    backupSidecarPath += ".ocr.sqlite";
    if (!QFileInfo::exists(core::toQString(backupPath))
        && (!hasSidecar || !QFileInfo::exists(core::toQString(backupSidecarPath)))) {
      break;
    }
    backupPath.clear();
  }
  if (backupPath.empty()) {
    if (errorMessage) {
      *errorMessage = QStringLiteral("Unable to choose a unique project backup filename.");
    }
    return false;
  }

  const QString qtBackupPath(core::toQString(backupPath));
  QSaveFile backup(qtBackupPath);
  if (!copyFile(source, backup, errorMessage)) {
    return false;
  }
  if (hasSidecar) {
    std::filesystem::path backupSidecarPath(backupPath);
    backupSidecarPath += ".ocr.sqlite";
    QSaveFile backupSidecar(core::toQString(backupSidecarPath));
    if (!copyFile(sourceSidecar, backupSidecar, errorMessage)) {
      QFile::remove(qtBackupPath);
      return false;
    }
  }

  const QStringList backups = backupDirectory.entryList({QStringLiteral("*.ScanTailor")}, QDir::Files, QDir::Name);
  for (int index = 0; index < backups.size() - backupCount; ++index) {
    const std::filesystem::path oldBackupPath = backupDirectoryPath / core::toFileSystemPath(backups.at(index));
    const QString qtOldBackupPath(core::toQString(oldBackupPath));
    if (!QFile::remove(qtOldBackupPath)) {
      if (errorMessage) {
        *errorMessage = QStringLiteral("Unable to remove an expired project backup: %1").arg(qtOldBackupPath);
      }
      return false;
    }
    std::filesystem::path oldSidecarPath(oldBackupPath);
    oldSidecarPath += ".ocr.sqlite";
    const QString qtOldSidecarPath(core::toQString(oldSidecarPath));
    if (QFileInfo::exists(qtOldSidecarPath) && !QFile::remove(qtOldSidecarPath)) {
      if (errorMessage) {
        *errorMessage = QStringLiteral("Unable to remove an expired OCR sidecar backup: %1").arg(qtOldSidecarPath);
      }
      return false;
    }
  }
  return true;
}
