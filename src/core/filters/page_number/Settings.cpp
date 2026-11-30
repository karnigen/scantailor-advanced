// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Settings.h"

#include <QMutexLocker>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <unordered_set>

#include "AbstractRelinker.h"
#include "OcrEngine.h"
#include "PageSequence.h"
#include "RegionCoordinates.h"
#include "RelinkablePath.h"
#include "SequenceAnalyzer.h"

namespace page_number {
namespace {

QRectF initialDefaultRegion() {
  return QRectF(0.25, 0.035, 0.5, 0.05);
}

}  // namespace

Settings::Settings()
    : m_language(QStringLiteral("eng")),
      m_ocrBackend(OcrBackend::Ollama),
      m_ollamaModel(QStringLiteral("qwen3-vl:4b")),
      m_ollamaHost(QStringLiteral("127.0.0.1")),
      m_filteredCharacters(OcrEngine::defaultFilteredCharacters()),
      m_ollamaPort(11434),
      m_defaultRegion(initialDefaultRegion()),
      m_configurationRevision(1),
      m_thumbnailRevision(1) {}

Settings::OcrActivity::OcrActivity(Settings& settings) : m_settings(settings) {
  m_settings.startOcr();
}

Settings::OcrActivity::~OcrActivity() {
  m_settings.finishOcr();
}

bool Settings::ocrActive() const {
  QMutexLocker locker(&m_mutex);
  return m_activeOcr != 0;
}

void Settings::startOcr() {
  {
    QMutexLocker locker(&m_mutex);
    ++m_activeOcr;
  }
  emit ocrActivityChanged();
}

void Settings::finishOcr() {
  {
    QMutexLocker locker(&m_mutex);
    Q_ASSERT(m_activeOcr > 0);
    --m_activeOcr;
  }
  emit ocrActivityChanged();
}

void Settings::clear() {
  QMutexLocker locker(&m_mutex);
  m_language = QStringLiteral("eng");
  m_ocrBackend = OcrBackend::Ollama;
  m_ollamaModel = QStringLiteral("qwen3-vl:4b");
  m_ollamaHost = QStringLiteral("127.0.0.1");
  m_filteredCharacters = OcrEngine::defaultFilteredCharacters();
  m_ollamaPort = 11434;
  m_automaticRecognitionEnabled = false;
  m_defaultRegion = initialDefaultRegion();
  m_legacySectionRegions.clear();
  m_pageRegions.clear();
  m_pendingFilteredRegions.clear();
  m_regionRevisions.clear();
  m_recognitionRequests.clear();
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

  std::unordered_map<PageId, QRectF> newSectionRegions;
  newSectionRegions.reserve(m_legacySectionRegions.size());
  for (const auto& [oldPageId, region] : m_legacySectionRegions) {
    const RelinkablePath oldPath(oldPageId.imageId().filePath(), RelinkablePath::File);
    PageId newPageId(oldPageId);
    newPageId.imageId().setFilePath(relinker.substitutionPathFor(oldPath));
    newSectionRegions.emplace(std::move(newPageId), region);
  }
  std::unordered_map<PageId, QPolygonF> newPageRegions;
  newPageRegions.reserve(m_pageRegions.size());
  for (const auto& [oldPageId, region] : m_pageRegions) {
    const RelinkablePath oldPath(oldPageId.imageId().filePath(), RelinkablePath::File);
    PageId newPageId(oldPageId);
    newPageId.imageId().setFilePath(relinker.substitutionPathFor(oldPath));
    newPageRegions.emplace(std::move(newPageId), region);
  }
  std::unordered_map<PageId, QRectF> newPendingFilteredRegions;
  newPendingFilteredRegions.reserve(m_pendingFilteredRegions.size());
  for (const auto& [oldPageId, region] : m_pendingFilteredRegions) {
    const RelinkablePath oldPath(oldPageId.imageId().filePath(), RelinkablePath::File);
    PageId newPageId(oldPageId);
    newPageId.imageId().setFilePath(relinker.substitutionPathFor(oldPath));
    newPendingFilteredRegions.emplace(std::move(newPageId), region);
  }
  std::unordered_map<PageId, std::uint64_t> newRegionRevisions;
  newRegionRevisions.reserve(m_regionRevisions.size());
  for (const auto& [oldPageId, revision] : m_regionRevisions) {
    const RelinkablePath oldPath(oldPageId.imageId().filePath(), RelinkablePath::File);
    PageId newPageId(oldPageId);
    newPageId.imageId().setFilePath(relinker.substitutionPathFor(oldPath));
    newRegionRevisions.emplace(std::move(newPageId), revision);
  }
  std::unordered_set<PageId> newRecognitionRequests;
  newRecognitionRequests.reserve(m_recognitionRequests.size());
  for (const PageId& oldPageId : m_recognitionRequests) {
    const RelinkablePath oldPath(oldPageId.imageId().filePath(), RelinkablePath::File);
    PageId newPageId(oldPageId);
    newPageId.imageId().setFilePath(relinker.substitutionPathFor(oldPath));
    newRecognitionRequests.insert(std::move(newPageId));
  }

  m_pageResults.swap(newResults);
  m_legacySectionRegions.swap(newSectionRegions);
  m_pageRegions.swap(newPageRegions);
  m_pendingFilteredRegions.swap(newPendingFilteredRegions);
  m_regionRevisions.swap(newRegionRevisions);
  m_recognitionRequests.swap(newRecognitionRequests);
  ++m_thumbnailRevision;
}

void Settings::removePagesMissingFrom(const PageSequence& pages) {
  std::unordered_set<PageId> existingPages;
  for (const auto& page : pages) {
    existingPages.insert(page.id());
  }

  QMutexLocker locker(&m_mutex);
  bool changed = false;
  for (auto it = m_pageResults.begin(); it != m_pageResults.end();) {
    if (existingPages.find(it->first) == existingPages.end()) {
      it = m_pageResults.erase(it);
      changed = true;
    } else {
      ++it;
    }
  }
  for (auto it = m_legacySectionRegions.begin(); it != m_legacySectionRegions.end();) {
    if (existingPages.find(it->first) == existingPages.end()) {
      it = m_legacySectionRegions.erase(it);
      changed = true;
    } else {
      ++it;
    }
  }
  for (auto it = m_pageRegions.begin(); it != m_pageRegions.end();) {
    if (existingPages.find(it->first) == existingPages.end()) {
      it = m_pageRegions.erase(it);
      changed = true;
    } else {
      ++it;
    }
  }
  for (auto it = m_regionRevisions.begin(); it != m_regionRevisions.end();) {
    if (existingPages.find(it->first) == existingPages.end()) {
      it = m_regionRevisions.erase(it);
      changed = true;
    } else {
      ++it;
    }
  }
  for (auto it = m_pendingFilteredRegions.begin(); it != m_pendingFilteredRegions.end();) {
    if (existingPages.find(it->first) == existingPages.end()) {
      it = m_pendingFilteredRegions.erase(it);
      changed = true;
    } else {
      ++it;
    }
  }
  for (auto it = m_recognitionRequests.begin(); it != m_recognitionRequests.end();) {
    if (existingPages.find(*it) == existingPages.end()) {
      it = m_recognitionRequests.erase(it);
      changed = true;
    } else {
      ++it;
    }
  }
  if (changed) {
    ++m_thumbnailRevision;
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

OcrBackend Settings::ocrBackend() const {
  QMutexLocker locker(&m_mutex);
  return m_ocrBackend;
}

bool Settings::setOcrBackend(const OcrBackend backend) {
  QMutexLocker locker(&m_mutex);
  if (m_ocrBackend != backend) {
    m_ocrBackend = backend;
    ++m_configurationRevision;
    ++m_thumbnailRevision;
  }
  return true;
}

void Settings::invalidateOcrConfiguration() {
  QMutexLocker locker(&m_mutex);
  ++m_configurationRevision;
  ++m_thumbnailRevision;
}

QString Settings::ollamaModel() const {
  QMutexLocker locker(&m_mutex);
  return m_ollamaModel;
}

bool Settings::setOllamaModel(const QString& model) {
  static const QRegularExpression modelPattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._:/-]{0,255}$"));
  if (!modelPattern.match(model).hasMatch()) {
    return false;
  }

  QMutexLocker locker(&m_mutex);
  if (m_ollamaModel != model) {
    m_ollamaModel = model;
    ++m_configurationRevision;
    ++m_thumbnailRevision;
  }
  return true;
}

bool Settings::setOllamaEndpoint(const QString& host, const int port) {
  const QString normalizedHost = host.trimmed();
  static const QRegularExpression hostPattern(QStringLiteral("^[A-Za-z0-9._:-]+$"));
  if (!hostPattern.match(normalizedHost).hasMatch() || port < 1 || port > 65535) {
    return false;
  }

  QMutexLocker locker(&m_mutex);
  if (m_ollamaHost != normalizedHost || m_ollamaPort != port) {
    m_ollamaHost = normalizedHost;
    m_ollamaPort = port;
    ++m_configurationRevision;
    ++m_thumbnailRevision;
  }
  return true;
}

QString Settings::filteredCharacters() const {
  QMutexLocker locker(&m_mutex);
  return m_filteredCharacters;
}

void Settings::setFilteredCharacters(const QString& characters) {
  QMutexLocker locker(&m_mutex);
  if (m_filteredCharacters != characters) {
    m_filteredCharacters = characters;
    ++m_configurationRevision;
    ++m_thumbnailRevision;
  }
}

bool Settings::automaticRecognitionEnabled() const {
  QMutexLocker locker(&m_mutex);
  return m_automaticRecognitionEnabled;
}

void Settings::setAutomaticRecognitionEnabled(const bool enabled) {
  QMutexLocker locker(&m_mutex);
  m_automaticRecognitionEnabled = enabled;
}

void Settings::requestRecognition(const PageId& pageId) {
  QMutexLocker locker(&m_mutex);
  const auto resultIt = m_pageResults.find(pageId);
  if (resultIt != m_pageResults.end() && resultIt->second.confirmedNoNumber) {
    return;
  }
  m_recognitionRequests.insert(pageId);
}

void Settings::clearRecognitionRequest(const PageId& pageId) {
  QMutexLocker locker(&m_mutex);
  m_recognitionRequests.erase(pageId);
}

bool Settings::shouldRunOcr(const PageId& pageId,
                            const std::uint64_t configurationRevision,
                            const std::uint64_t regionRevision,
                            const bool batch) const {
  QMutexLocker locker(&m_mutex);
  const auto resultIt = m_pageResults.find(pageId);
  if (resultIt != m_pageResults.end() && (resultIt->second.confirmedNumber || resultIt->second.confirmedNoNumber)) {
    return false;
  }
  if (m_recognitionRequests.find(pageId) != m_recognitionRequests.end()) {
    return true;
  }

  const bool resultIsCurrent = resultIt != m_pageResults.end() && resultIt->second.processed
                               && resultIt->second.configurationRevision == configurationRevision
                               && resultIt->second.regionRevision == regionRevision;
  return !resultIsCurrent && (batch || m_automaticRecognitionEnabled);
}

QRectF Settings::defaultRegion() const {
  QMutexLocker locker(&m_mutex);
  return m_defaultRegion;
}

bool Settings::setDefaultRegion(const QRectF& region) {
  if (!isValidRegion(region)) {
    return false;
  }

  QMutexLocker locker(&m_mutex);
  if (m_defaultRegion != region) {
    m_defaultRegion = region;
    ++m_configurationRevision;
    ++m_thumbnailRevision;
  }
  return true;
}

QRectF Settings::regionForPage(const PageId& pageId, const PageSequence& pages) const {
  return regionPolygonForPage(pageId, pages).boundingRect();
}

QPolygonF Settings::regionPolygonForPage(const PageId& pageId, const PageSequence& pages) const {
  QMutexLocker locker(&m_mutex);
  const auto pageRegion = m_pageRegions.find(pageId);
  if (pageRegion != m_pageRegions.end()) {
    return pageRegion->second;
  }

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

  const auto sectionIt = m_legacySectionRegions.find(activeSection);
  return regionPolygon(sectionIt == m_legacySectionRegions.end() ? m_defaultRegion : sectionIt->second);
}

bool Settings::setRegionForPage(const PageId& pageId, const QRectF& region) {
  return isValidRegion(region) && setRegionForPage(pageId, regionPolygon(region));
}

bool Settings::setRegionForPage(const PageId& pageId, const QPolygonF& region) {
  if (pageId.isNull() || !isValidRegion(region)) {
    return false;
  }

  QMutexLocker locker(&m_mutex);
  auto regionIt = m_pageRegions.find(pageId);
  const bool pendingRegion = m_pendingFilteredRegions.erase(pageId) != 0;
  if (pendingRegion || regionIt == m_pageRegions.end() || regionIt->second != region) {
    m_pageRegions[pageId] = region;
    const std::uint64_t regionRevision = ++m_regionRevisions[pageId];
    PageResult& result = m_pageResults[pageId];
    result.processed = false;
    result.configurationRevision = 0;
    result.regionRevision = regionRevision;
    ++m_thumbnailRevision;
  }
  return true;
}

bool Settings::setPendingFilteredRegionForPage(const PageId& pageId, const QRectF& region) {
  if (pageId.isNull() || !isValidRegion(region)) {
    return false;
  }

  QMutexLocker locker(&m_mutex);
  const auto pendingIt = m_pendingFilteredRegions.find(pageId);
  if (pendingIt == m_pendingFilteredRegions.end() || pendingIt->second != region) {
    m_pendingFilteredRegions[pageId] = region;
    PageResult& result = m_pageResults[pageId];
    result.processed = false;
    result.configurationRevision = 0;
    result.regionRevision = ++m_regionRevisions[pageId];
    ++m_thumbnailRevision;
  }
  return true;
}

std::optional<QRectF> Settings::pendingFilteredRegionForPage(const PageId& pageId) const {
  QMutexLocker locker(&m_mutex);
  const auto it = m_pendingFilteredRegions.find(pageId);
  return it == m_pendingFilteredRegions.end() ? std::nullopt : std::optional<QRectF>(it->second);
}

bool Settings::resolvePendingFilteredRegionForPage(const PageId& pageId,
                                                   const QRectF& filteredRegion,
                                                   const QRectF& originalRegion) {
  return isValidRegion(originalRegion)
         && resolvePendingFilteredRegionForPage(pageId, filteredRegion, regionPolygon(originalRegion));
}

bool Settings::resolvePendingFilteredRegionForPage(const PageId& pageId,
                                                   const QRectF& filteredRegion,
                                                   const QPolygonF& originalRegion) {
  if (pageId.isNull() || !isValidRegion(originalRegion)) {
    return false;
  }

  QMutexLocker locker(&m_mutex);
  const auto pendingIt = m_pendingFilteredRegions.find(pageId);
  if (pendingIt == m_pendingFilteredRegions.end() || pendingIt->second != filteredRegion) {
    return false;
  }

  m_pendingFilteredRegions.erase(pendingIt);
  m_pageRegions[pageId] = originalRegion;
  PageResult& result = m_pageResults[pageId];
  result.processed = false;
  result.configurationRevision = 0;
  result.regionRevision = ++m_regionRevisions[pageId];
  ++m_thumbnailRevision;
  return true;
}

bool Settings::setLegacySectionRegion(const PageId& sectionStartPageId, const QRectF& region) {
  if (sectionStartPageId.isNull() || !isValidRegion(region)) {
    return false;
  }

  QMutexLocker locker(&m_mutex);
  auto sectionIt = m_legacySectionRegions.find(sectionStartPageId);
  if (sectionIt == m_legacySectionRegions.end() || sectionIt->second != region) {
    m_legacySectionRegions[sectionStartPageId] = region;
    ++m_configurationRevision;
    ++m_thumbnailRevision;
  }
  return true;
}

std::unordered_map<PageId, QRectF> Settings::legacySectionRegionsSnapshot() const {
  QMutexLocker locker(&m_mutex);
  return m_legacySectionRegions;
}

std::unordered_map<PageId, QPolygonF> Settings::pageRegionsSnapshot() const {
  QMutexLocker locker(&m_mutex);
  return m_pageRegions;
}

std::unordered_map<PageId, QRectF> Settings::pendingFilteredRegionsSnapshot() const {
  QMutexLocker locker(&m_mutex);
  return m_pendingFilteredRegions;
}

std::uint64_t Settings::configurationRevision() const {
  QMutexLocker locker(&m_mutex);
  return m_configurationRevision;
}

std::uint64_t Settings::regionRevision(const PageId& pageId) const {
  QMutexLocker locker(&m_mutex);
  const auto it = m_regionRevisions.find(pageId);
  return it == m_regionRevisions.end() ? 0 : it->second;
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
  const auto regionRevisionIt = m_regionRevisions.find(pageId);
  const std::uint64_t regionRevision = regionRevisionIt == m_regionRevisions.end() ? 0 : regionRevisionIt->second;
  if (it->second.confirmedNumber
      || (it->second.processed && it->second.configurationRevision == m_configurationRevision
          && it->second.regionRevision == regionRevision)) {
    return it->second.recognizedNumber;
  }
  return {};
}

std::unordered_map<PageId, ThumbnailNumber> Settings::thumbnailNumbers(
    const std::vector<PageId>& orderedPageIds) const {
  std::unordered_map<PageId, PageResult> pageResults;
  std::unordered_map<PageId, std::uint64_t> regionRevisions;
  std::uint64_t configurationRevision = 0;
  {
    QMutexLocker locker(&m_mutex);
    pageResults = m_pageResults;
    regionRevisions = m_regionRevisions;
    configurationRevision = m_configurationRevision;
  }

  std::unordered_map<PageId, ThumbnailNumber> numbers;
  std::vector<PageObservation> observations;
  std::vector<bool> currentResults;
  observations.reserve(orderedPageIds.size());
  currentResults.reserve(orderedPageIds.size());
  for (const PageId& pageId : orderedPageIds) {
    const auto resultIt = pageResults.find(pageId);
    const PageResult result = resultIt == pageResults.end() ? PageResult() : resultIt->second;
    const auto regionRevisionIt = regionRevisions.find(pageId);
    const std::uint64_t regionRevision = regionRevisionIt == regionRevisions.end() ? 0 : regionRevisionIt->second;
    const bool currentResult = result.processed && result.configurationRevision == configurationRevision
                               && result.regionRevision == regionRevision;

    ThumbnailNumber thumbnail;
    if (result.confirmedNoNumber) {
      thumbnail.text = QStringLiteral("-");
      thumbnail.state = ThumbnailState::NoNumber;
    } else if (!result.manualNumber.isEmpty()) {
      thumbnail.text = result.manualNumber;
      thumbnail.state = result.confirmedNumber ? ThumbnailState::Confirmed : ThumbnailState::Manual;
    } else if (!result.recognizedNumber.isEmpty()) {
      thumbnail.text = result.recognizedNumber;
      thumbnail.state = result.confirmedNumber ? ThumbnailState::Confirmed
                        : currentResult        ? ThumbnailState::CurrentOcr
                                               : ThumbnailState::StaleOcr;
    } else {
      thumbnail.text = QStringLiteral("?");
    }
    thumbnail.warning = currentResult && !result.errorMessage.isEmpty() && !result.confirmedNumber
                        && result.manualNumber.isEmpty() && !result.confirmedNoNumber;
    numbers.emplace(pageId, std::move(thumbnail));
    currentResults.push_back(currentResult);

    observations.push_back({currentResult || result.confirmedNumber ? result.recognizedNumber : QString(),
                            currentResult && !result.confirmedNumber ? result.confidence : -1.0, result.manualNumber,
                            result.confirmedSectionStart, result.confirmedNoNumber,
                            currentResult ? result.bounds.bottom() : 0.0, currentResult && !result.bounds.isNull()});
  }

  for (const PageWarning& warning : SequenceAnalyzer::analyze(observations)) {
    if (warning.pageIndex >= orderedPageIds.size() || warning.kind == WarningKind::BaselineOutlier) {
      continue;
    }
    if (warning.kind == WarningKind::NoNumber && !currentResults[warning.pageIndex]) {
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
                            const std::uint64_t configurationRevision,
                            const std::uint64_t regionRevision,
                            const QByteArray& pageWarpKey) {
  QMutexLocker locker(&m_mutex);
  const auto regionRevisionIt = m_regionRevisions.find(pageId);
  const std::uint64_t currentRegionRevision
      = regionRevisionIt == m_regionRevisions.end() ? 0 : regionRevisionIt->second;
  if (configurationRevision != m_configurationRevision || regionRevision != currentRegionRevision) {
    return;
  }

  PageResult& result = m_pageResults[pageId];
  if (result.confirmedNumber || result.confirmedNoNumber) {
    return;
  }
  result.recognizedNumber = number;
  result.confidence = confidence;
  result.bounds = bounds;
  result.errorMessage = errorMessage;
  result.processed = true;
  result.configurationRevision = configurationRevision;
  result.regionRevision = regionRevision;
  result.pageWarpKey = pageWarpKey;
  ++m_thumbnailRevision;
}

bool Settings::setManualNumber(const PageId& pageId, const QString& number) {
  if (!number.isEmpty() && !isValidNumber(number)) {
    return false;
  }

  QMutexLocker locker(&m_mutex);
  PageResult& result = m_pageResults[pageId];
  const bool changed = result.manualNumber != number || (!number.isEmpty() && !result.confirmedNumber)
                       || (!number.isEmpty() && result.confirmedNoNumber);
  result.manualNumber = number;
  if (!number.isEmpty()) {
    result.confirmedNoNumber = false;
    result.confirmedNumber = true;
    m_recognitionRequests.erase(pageId);
  } else {
    result.confirmedNumber = false;
  }
  if (changed) {
    ++m_thumbnailRevision;
  }
  return true;
}

bool Settings::setNumberConfirmed(const PageId& pageId, const bool confirmed) {
  QMutexLocker locker(&m_mutex);
  PageResult& result = m_pageResults[pageId];
  if (confirmed && result.manualNumber.isEmpty() && result.recognizedNumber.isEmpty()) {
    return false;
  }
  if (result.confirmedNumber != confirmed || (confirmed && result.confirmedNoNumber)) {
    result.confirmedNumber = confirmed;
    if (confirmed) {
      result.confirmedNoNumber = false;
      m_recognitionRequests.erase(pageId);
    }
    ++m_thumbnailRevision;
  }
  return true;
}

void Settings::setConfirmedSectionStart(const PageId& pageId, const bool confirmed) {
  QMutexLocker locker(&m_mutex);
  PageResult& result = m_pageResults[pageId];
  if (result.confirmedSectionStart != confirmed) {
    result.confirmedSectionStart = confirmed;
    if (!m_legacySectionRegions.empty()) {
      ++m_configurationRevision;
    }
    ++m_thumbnailRevision;
  }
}

void Settings::setConfirmedNoNumber(const PageId& pageId, const bool confirmed) {
  QMutexLocker locker(&m_mutex);
  PageResult& result = m_pageResults[pageId];
  const bool changed = result.confirmedNoNumber != confirmed
                       || (confirmed && (!result.manualNumber.isEmpty() || result.confirmedNumber));
  result.confirmedNoNumber = confirmed;
  if (confirmed) {
    result.manualNumber.clear();
    result.confirmedNumber = false;
    m_recognitionRequests.erase(pageId);
  }
  if (changed) {
    ++m_thumbnailRevision;
  }
}

void Settings::invalidateRecognition(const PageId& pageId) {
  QMutexLocker locker(&m_mutex);
  const auto it = m_pageResults.find(pageId);
  if (it == m_pageResults.end() || it->second.confirmedNumber || it->second.confirmedNoNumber) {
    return;
  }
  PageResult& result = it->second;
  result.processed = false;
  result.configurationRevision = 0;
  ++m_thumbnailRevision;
}

bool Settings::isValidRegion(const QRectF& region) {
  return std::isfinite(region.x()) && std::isfinite(region.y()) && std::isfinite(region.width())
         && std::isfinite(region.height()) && region.x() >= 0.0 && region.y() >= 0.0 && region.width() > 0.0
         && region.height() > 0.0 && region.right() <= 1.0 && region.bottom() <= 1.0;
}

bool Settings::isValidRegion(const QPolygonF& region) {
  if (region.size() != 4) {
    return false;
  }
  double twiceArea = 0.0;
  for (int i = 0; i < region.size(); ++i) {
    const QPointF& point = region[i];
    const QPointF& next = region[(i + 1) % region.size()];
    if (!std::isfinite(point.x()) || !std::isfinite(point.y())) {
      return false;
    }
    twiceArea += point.x() * next.y() - next.x() * point.y();
  }
  return std::isfinite(twiceArea) && std::abs(twiceArea) > 1e-12;
}

bool Settings::isValidNumber(const QString& number) {
  static const QRegularExpression pattern(QStringLiteral("^[\\p{L}\\p{N}\\p{M}\\p{P}\\p{S}]{1,32}$"));
  return pattern.match(number).hasMatch();
}

}  // namespace page_number
