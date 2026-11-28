// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QMutex>
#include <QRectF>
#include <QString>

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "PageId.h"

class AbstractRelinker;
class PageSequence;

namespace page_number {

struct PageResult {
  QString recognizedNumber;
  double confidence = -1.0;
  QRectF bounds;
  QString manualNumber;
  bool confirmedSectionStart = false;
  bool confirmedNoNumber = false;
  bool processed = false;
  std::uint64_t configurationRevision = 0;
  QString errorMessage;
};

struct ThumbnailNumber {
  QString text;
  bool warning = false;
};

class Settings {
 public:
  Settings();

  void clear();
  void performRelinking(const AbstractRelinker& relinker);
  void removePagesMissingFrom(const PageSequence& pages);

  QString language() const;
  bool setLanguage(const QString& language);

  std::vector<QRectF> regions() const;
  bool setRegions(const std::vector<QRectF>& regions);
  std::vector<QRectF> regionsForPage(const PageId& pageId, const PageSequence& pages) const;
  bool setRegionsForPage(const PageId& pageId, const PageSequence& pages, const std::vector<QRectF>& regions);
  bool setSectionRegions(const PageId& sectionStartPageId, const std::vector<QRectF>& regions);
  std::unordered_map<PageId, std::vector<QRectF>> sectionRegionsSnapshot() const;

  std::uint64_t configurationRevision() const;
  std::uint64_t thumbnailRevision() const;
  PageResult pageResult(const PageId& pageId) const;
  QString displayNumberForPage(const PageId& pageId) const;
  std::unordered_map<PageId, ThumbnailNumber> thumbnailNumbers(const std::vector<PageId>& orderedPageIds) const;
  std::unordered_map<PageId, PageResult> pageResultsSnapshot() const;

  void setOcrResult(const PageId& pageId,
                    const QString& number,
                    double confidence,
                    const QRectF& bounds,
                    const QString& errorMessage,
                    std::uint64_t configurationRevision);
  bool setManualNumber(const PageId& pageId, const QString& number);
  void setConfirmedSectionStart(const PageId& pageId, bool confirmed);
  void setConfirmedNoNumber(const PageId& pageId, bool confirmed);
  void invalidateRecognition(const PageId& pageId);

  static bool isValidRegion(const QRectF& region);

 private:
  mutable QMutex m_mutex;
  QString m_language;
  std::vector<QRectF> m_regions;
  std::unordered_map<PageId, std::vector<QRectF>> m_sectionRegions;
  std::uint64_t m_configurationRevision;
  std::uint64_t m_thumbnailRevision;
  std::unordered_map<PageId, PageResult> m_pageResults;
};

}  // namespace page_number
