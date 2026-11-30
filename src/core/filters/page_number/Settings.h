// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QByteArray>
#include <QMutex>
#include <QObject>
#include <QPolygonF>
#include <QRectF>
#include <QString>

#include <cstdint>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "PageId.h"

class AbstractRelinker;
class PageSequence;

namespace page_number {

enum class OcrBackend {
  Ollama,
  Tesseract,
};

struct PageResult {
  QString recognizedNumber;
  double confidence = -1.0;
  QRectF bounds;
  QString manualNumber;
  bool confirmedSectionStart = false;
  bool confirmedNoNumber = false;
  bool confirmedNumber = false;
  bool processed = false;
  std::uint64_t configurationRevision = 0;
  std::uint64_t regionRevision = 0;
  QString errorMessage;
  QByteArray pageWarpKey;
};

enum class ThumbnailState { NoOcr, CurrentOcr, StaleOcr, Manual, Confirmed, NoNumber };

struct ThumbnailNumber {
  QString text;
  ThumbnailState state = ThumbnailState::NoOcr;
  bool warning = false;
};

class Settings : public QObject {
  Q_OBJECT

 public:
  class OcrActivity {
   public:
    explicit OcrActivity(Settings& settings);
    ~OcrActivity();
    OcrActivity(const OcrActivity&) = delete;
    OcrActivity& operator=(const OcrActivity&) = delete;

   private:
    Settings& m_settings;
  };

  Settings();

  bool ocrActive() const;
  void clear();
  void performRelinking(const AbstractRelinker& relinker);
  void removePagesMissingFrom(const PageSequence& pages);

  QString language() const;
  bool setLanguage(const QString& language);
  OcrBackend ocrBackend() const;
  bool setOcrBackend(OcrBackend backend);
  void invalidateOcrConfiguration();
  QString ollamaModel() const;
  bool setOllamaModel(const QString& model);
  bool setOllamaEndpoint(const QString& host, int port);
  QString filteredCharacters() const;
  void setFilteredCharacters(const QString& characters);
  bool automaticRecognitionEnabled() const;
  void setAutomaticRecognitionEnabled(bool enabled);
  void requestRecognition(const PageId& pageId);
  void clearRecognitionRequest(const PageId& pageId);
  bool shouldRunOcr(const PageId& pageId,
                    std::uint64_t configurationRevision,
                    std::uint64_t regionRevision,
                    bool batch) const;

  QRectF defaultRegion() const;
  bool setDefaultRegion(const QRectF& region);
  QRectF regionForPage(const PageId& pageId, const PageSequence& pages) const;
  QPolygonF regionPolygonForPage(const PageId& pageId, const PageSequence& pages) const;
  bool setRegionForPage(const PageId& pageId, const QRectF& region);
  bool setRegionForPage(const PageId& pageId, const QPolygonF& region);
  bool setPendingFilteredRegionForPage(const PageId& pageId, const QRectF& region);
  std::optional<QRectF> pendingFilteredRegionForPage(const PageId& pageId) const;
  bool resolvePendingFilteredRegionForPage(const PageId& pageId,
                                           const QRectF& filteredRegion,
                                           const QRectF& originalRegion);
  bool resolvePendingFilteredRegionForPage(const PageId& pageId,
                                           const QRectF& filteredRegion,
                                           const QPolygonF& originalRegion);
  bool setLegacySectionRegion(const PageId& sectionStartPageId, const QRectF& region);
  std::unordered_map<PageId, QRectF> legacySectionRegionsSnapshot() const;
  std::unordered_map<PageId, QPolygonF> pageRegionsSnapshot() const;
  std::unordered_map<PageId, QRectF> pendingFilteredRegionsSnapshot() const;

  std::uint64_t configurationRevision() const;
  std::uint64_t regionRevision(const PageId& pageId) const;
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
                    std::uint64_t configurationRevision,
                    std::uint64_t regionRevision = 0,
                    const QByteArray& pageWarpKey = {});
  bool setManualNumber(const PageId& pageId, const QString& number);
  bool setNumberConfirmed(const PageId& pageId, bool confirmed);
  void setConfirmedSectionStart(const PageId& pageId, bool confirmed);
  void setConfirmedNoNumber(const PageId& pageId, bool confirmed);
  void invalidateRecognition(const PageId& pageId);

  static bool isValidRegion(const QRectF& region);
  static bool isValidRegion(const QPolygonF& region);
  static bool isValidNumber(const QString& number);

 signals:
  void ocrActivityChanged();

 private:
  void startOcr();
  void finishOcr();
  mutable QMutex m_mutex;
  std::size_t m_activeOcr = 0;
  QString m_language;
  OcrBackend m_ocrBackend;
  QString m_ollamaModel;
  QString m_ollamaHost;
  QString m_filteredCharacters;
  int m_ollamaPort;
  bool m_automaticRecognitionEnabled = false;
  QRectF m_defaultRegion;
  std::unordered_map<PageId, QRectF> m_legacySectionRegions;
  std::unordered_map<PageId, QPolygonF> m_pageRegions;
  std::unordered_map<PageId, QRectF> m_pendingFilteredRegions;
  std::unordered_map<PageId, std::uint64_t> m_regionRevisions;
  std::uint64_t m_configurationRevision;
  std::uint64_t m_thumbnailRevision;
  std::unordered_map<PageId, PageResult> m_pageResults;
  std::unordered_set<PageId> m_recognitionRequests;
};

}  // namespace page_number
