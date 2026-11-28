// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Settings.h"

#include <QMutexLocker>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <unordered_set>

#include "AbstractRelinker.h"
#include "PageSequence.h"
#include "RelinkablePath.h"
#include "SequenceAnalyzer.h"

namespace page_number {
namespace {

const std::vector<QRectF>& defaultRegions() {
  static const std::vector<QRectF> regions{QRectF(0.25, 0.035, 0.5, 0.05)};
  return regions;
}

}  // namespace

Settings::Settings()
    : m_language(QStringLiteral("eng")),
      m_regions(defaultRegions()),
      m_configurationRevision(1),
      m_thumbnailRevision(1) {}

void Settings::clear() {
  QMutexLocker locker(&m_mutex);
  m_language = QStringLiteral("eng");
  m_regions = defaultRegions();
  m_sectionRegions.clear();
  m_configurationRevision = 1;
  ++m_thumbnailRevision;
  m_pageResults.clear();
}

void Settings::performRelinking(const AbstractRelinker& relinker) {
  QMutexLocker locker(&m_mutex);
  std::unordered_map<PageId, PageResult> newResults;
  newResults.reserve(m_pageResults.size());

  for (const auto& [oldPageId, result] : m_pageResults) {
    const RelinkablePath oldPath(oldPageId.imageId().filePath(), RelinkablePath::File);
    PageId newPageId(oldPageId);
    newPageId.imageId().setFilePath(relinker.substitutionPathFor(oldPath));
    newResults.emplace(std::move(newPageId), result);
  }

  std::unordered_map<PageId, std::vector<QRectF>> newSectionRegions;
  newSectionRegions.reserve(m_sectionRegions.size());
  for (const auto& [oldPageId, regions] : m_sectionRegions) {
    const RelinkablePath oldPath(oldPageId.imageId().filePath(), RelinkablePath::File);
    PageId newPageId(oldPageId);
    newPageId.imageId().setFilePath(relinker.substitutionPathFor(oldPath));
    newSectionRegions.emplace(std::move(newPageId), regions);
  }

  m_pageResults.swap(newResults);
  m_sectionRegions.swap(newSectionRegions);
  ++m_thumbnailRevision;
}

void Settings::removePagesMissingFrom(const PageSequence& pages) {
  std::unordered_set<PageId> existingPages;
  for (const auto& page : pages) {
    existingPages.insert(page.id());
  }

  QMutexLocker locker(&m_mutex);
  for (auto it = m_pageResults.begin(); it != m_pageResults.end();) {
    if (existingPages.find(it->first) == existingPages.end()) {
      it = m_pageResults.erase(it);
    } else {
      ++it;
    }
    for (auto it = m_sectionRegions.begin(); it != m_sectionRegions.end();) {
      if (existingPages.find(it->first) == existingPages.end()) {
        it = m_sectionRegions.erase(it);
      } else {
        ++it;
      }
    }
  }
}

QString Settings::language() const {
  QMutexLocker locker(&m_mutex);
  return m_language;
}

bool Settings::setLanguage(const QString& language) {
  static const QRegularExpression languagePattern(QStringLiteral("^[A-Za-z0-9_+]+$"));
  const QString normalized = language.trimmed();
  if (!languagePattern.match(normalized).hasMatch()) {
    return false;
  }

  QMutexLocker locker(&m_mutex);
  if (m_language != normalized) {
    m_language = normalized;
    ++m_configurationRevision;
    ++m_thumbnailRevision;
  }
  return true;
}

std::vector<QRectF> Settings::regions() const {
  QMutexLocker locker(&m_mutex);
  return m_regions;
}

bool Settings::setRegions(const std::vector<QRectF>& regions) {
  if (!std::all_of(regions.begin(), regions.end(), isValidRegion)) {
    return false;
  }

  QMutexLocker locker(&m_mutex);
  if (m_regions != regions) {
    m_regions = regions;
    ++m_configurationRevision;
    ++m_thumbnailRevision;
  }
  return true;
}

std::vector<QRectF> Settings::regionsForPage(const PageId& pageId, const PageSequence& pages) const {
  QMutexLocker locker(&m_mutex);
  PageId activeSection;
  for (const PageInfo& page : pages) {
    const auto resultIt = m_pageResults.find(page.id());
    if (resultIt != m_pageResults.end() && resultIt->second.confirmedSectionStart) {
      activeSection = page.id();
    }
    if (page.id() == pageId) {
      break;
    }
  }

  const auto sectionIt = m_sectionRegions.find(activeSection);
  return sectionIt == m_sectionRegions.end() ? m_regions : sectionIt->second;
}

bool Settings::setRegionsForPage(const PageId& pageId, const PageSequence& pages, const std::vector<QRectF>& regions) {
  if (!std::all_of(regions.begin(), regions.end(), isValidRegion)) {
    return false;
  }

  QMutexLocker locker(&m_mutex);
  PageId activeSection;
  for (const PageInfo& page : pages) {
    const auto resultIt = m_pageResults.find(page.id());
    if (resultIt != m_pageResults.end() && resultIt->second.confirmedSectionStart) {
      activeSection = page.id();
    }
    if (page.id() == pageId) {
      break;
    }
  }

  if (activeSection.isNull()) {
    if (m_regions != regions) {
      m_regions = regions;
      ++m_configurationRevision;
      ++m_thumbnailRevision;
    }
  } else {
    auto sectionIt = m_sectionRegions.find(activeSection);
    if (sectionIt == m_sectionRegions.end() || sectionIt->second != regions) {
      m_sectionRegions[activeSection] = regions;
      ++m_configurationRevision;
      ++m_thumbnailRevision;
    }
  }
  return true;
}

bool Settings::setSectionRegions(const PageId& sectionStartPageId, const std::vector<QRectF>& regions) {
  if (sectionStartPageId.isNull() || !std::all_of(regions.begin(), regions.end(), isValidRegion)) {
    return false;
  }

  QMutexLocker locker(&m_mutex);
  auto sectionIt = m_sectionRegions.find(sectionStartPageId);
  if (sectionIt == m_sectionRegions.end() || sectionIt->second != regions) {
    m_sectionRegions[sectionStartPageId] = regions;
    ++m_configurationRevision;
    ++m_thumbnailRevision;
  }
  return true;
}

std::unordered_map<PageId, std::vector<QRectF>> Settings::sectionRegionsSnapshot() const {
  QMutexLocker locker(&m_mutex);
  return m_sectionRegions;
}

std::uint64_t Settings::configurationRevision() const {
  QMutexLocker locker(&m_mutex);
  return m_configurationRevision;
}

std::uint64_t Settings::thumbnailRevision() const {
  QMutexLocker locker(&m_mutex);
  return m_thumbnailRevision;
}

PageResult Settings::pageResult(const PageId& pageId) const {
  QMutexLocker locker(&m_mutex);
  const auto it = m_pageResults.find(pageId);
  return it == m_pageResults.end() ? PageResult() : it->second;
}

QString Settings::displayNumberForPage(const PageId& pageId) const {
  QMutexLocker locker(&m_mutex);
  const auto it = m_pageResults.find(pageId);
  if (it == m_pageResults.end()) {
    return {};
  }
  if (it->second.confirmedNoNumber) {
    return {};
  }
  if (!it->second.manualNumber.isEmpty()) {
    return it->second.manualNumber;
  }
  if (it->second.processed && it->second.configurationRevision == m_configurationRevision) {
    return it->second.recognizedNumber;
  }
  return {};
}

std::unordered_map<PageId, ThumbnailNumber> Settings::thumbnailNumbers(
    const std::vector<PageId>& orderedPageIds) const {
  std::unordered_map<PageId, PageResult> pageResults;
  std::uint64_t configurationRevision = 0;
  {
    QMutexLocker locker(&m_mutex);
    pageResults = m_pageResults;
    configurationRevision = m_configurationRevision;
  }

  std::unordered_map<PageId, ThumbnailNumber> numbers;
  std::vector<PageObservation> observations;
  observations.reserve(orderedPageIds.size());
  for (const PageId& pageId : orderedPageIds) {
    const auto resultIt = pageResults.find(pageId);
    const PageResult result = resultIt == pageResults.end() ? PageResult() : resultIt->second;
    const bool currentResult = result.processed && result.configurationRevision == configurationRevision;

    ThumbnailNumber thumbnail;
    if (result.confirmedNoNumber) {
      thumbnail.text = QStringLiteral("-");
    } else if (!result.manualNumber.isEmpty()) {
      thumbnail.text = result.manualNumber;
    } else if (result.processed && !result.recognizedNumber.isEmpty()) {
      thumbnail.text = result.recognizedNumber;
      thumbnail.warning = !currentResult;
    } else {
      thumbnail.text = QStringLiteral("?");
      thumbnail.warning = true;
    }
    numbers.emplace(pageId, std::move(thumbnail));

    observations.push_back({currentResult ? result.recognizedNumber : QString(),
                            currentResult ? result.confidence : -1.0, result.manualNumber, result.confirmedSectionStart,
                            result.confirmedNoNumber, currentResult ? result.bounds.bottom() : 0.0});
  }

  for (const PageWarning& warning : SequenceAnalyzer::analyze(observations)) {
    if (warning.pageIndex >= orderedPageIds.size() || warning.kind == WarningKind::BaselineOutlier) {
      continue;
    }
    numbers[orderedPageIds[warning.pageIndex]].warning = true;
  }
  return numbers;
}

std::unordered_map<PageId, PageResult> Settings::pageResultsSnapshot() const {
  QMutexLocker locker(&m_mutex);
  return m_pageResults;
}

void Settings::setOcrResult(const PageId& pageId,
                            const QString& number,
                            const double confidence,
                            const QRectF& bounds,
                            const QString& errorMessage,
                            const std::uint64_t configurationRevision) {
  QMutexLocker locker(&m_mutex);
  PageResult& result = m_pageResults[pageId];
  result.recognizedNumber = number;
  result.confidence = confidence;
  result.bounds = bounds;
  result.errorMessage = errorMessage;
  result.processed = true;
  result.configurationRevision = configurationRevision;
  ++m_thumbnailRevision;
}

bool Settings::setManualNumber(const PageId& pageId, const QString& number) {
  static const QRegularExpression numberPattern(QStringLiteral("^[0-9]*$"));
  if (!numberPattern.match(number).hasMatch()) {
    return false;
  }

  QMutexLocker locker(&m_mutex);
  PageResult& result = m_pageResults[pageId];
  const bool changed = result.manualNumber != number || (!number.isEmpty() && result.confirmedNoNumber);
  result.manualNumber = number;
  if (!number.isEmpty()) {
    result.confirmedNoNumber = false;
  }
  if (changed) {
    ++m_thumbnailRevision;
  }
  return true;
}

void Settings::setConfirmedSectionStart(const PageId& pageId, const bool confirmed) {
  QMutexLocker locker(&m_mutex);
  PageResult& result = m_pageResults[pageId];
  if (result.confirmedSectionStart != confirmed) {
    result.confirmedSectionStart = confirmed;
    ++m_configurationRevision;
    ++m_thumbnailRevision;
  }
}

void Settings::setConfirmedNoNumber(const PageId& pageId, const bool confirmed) {
  QMutexLocker locker(&m_mutex);
  PageResult& result = m_pageResults[pageId];
  const bool changed = result.confirmedNoNumber != confirmed || (confirmed && !result.manualNumber.isEmpty());
  result.confirmedNoNumber = confirmed;
  if (confirmed) {
    result.manualNumber.clear();
  }
  if (changed) {
    ++m_thumbnailRevision;
  }
}

void Settings::invalidateRecognition(const PageId& pageId) {
  QMutexLocker locker(&m_mutex);
  PageResult& result = m_pageResults[pageId];
  result.processed = false;
  result.configurationRevision = 0;
  ++m_thumbnailRevision;
}

bool Settings::isValidRegion(const QRectF& region) {
  return std::isfinite(region.x()) && std::isfinite(region.y()) && std::isfinite(region.width())
         && std::isfinite(region.height()) && region.x() >= 0.0 && region.y() >= 0.0 && region.width() > 0.0
         && region.height() > 0.0 && region.right() <= 1.0 && region.bottom() <= 1.0;
}

}  // namespace page_number
