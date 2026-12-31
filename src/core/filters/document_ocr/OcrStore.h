// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "Model.h"
#include "PageId.h"

#include <QString>
#include <filesystem>
#include <optional>
#include <vector>

namespace document_ocr {
struct StoreEntry {
  QString key;
  Page page;
};

QString pageStorageKey(const PageId& pageId, const std::filesystem::path& projectFilePath);
bool saveSidecar(const std::filesystem::path& projectFilePath,
                 const std::vector<StoreEntry>& pages,
                 QString* errorMessage);
std::optional<Page> loadSidecarPage(const std::filesystem::path& projectFilePath,
                                    const QString& key,
                                    qint64 expectedRevision,
                                    QString* errorMessage);
}  // namespace document_ocr
