// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Filter.h"

#include <QDebug>
#include <QDomDocument>
#include <QDomElement>

#include <cmath>
#include <optional>
#include <utility>

#include "FilterUiInterface.h"
#include "OptionsWidget.h"
#include "ProjectPages.h"
#include "ProjectReader.h"
#include "ProjectWriter.h"
#include "Settings.h"
#include "Task.h"
#include "filters/dewarp/Filter.h"

namespace page_number {
namespace {

bool readDouble(const QDomElement& element, const QString& name, double* value) {
  bool ok = false;
  const double parsed = element.attribute(name).toDouble(&ok);
  if (!ok || !std::isfinite(parsed)) {
    return false;
  }
  *value = parsed;
  return true;
}

std::optional<QRectF> readRegion(const QDomElement& parent, bool* hasMultipleRegions = nullptr) {
  std::optional<QRectF> region;
  for (QDomNode node = parent.firstChild(); !node.isNull(); node = node.nextSibling()) {
    if (!node.isElement() || node.nodeName() != QLatin1String("region")) {
      continue;
    }

    const QDomElement regionEl = node.toElement();
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
    if (!readDouble(regionEl, "x", &x) || !readDouble(regionEl, "y", &y) || !readDouble(regionEl, "width", &width)
        || !readDouble(regionEl, "height", &height)) {
      continue;
    }

    const QRectF candidate(x, y, width, height);
    if (Settings::isValidRegion(candidate)) {
      if (region && hasMultipleRegions) {
        *hasMultipleRegions = true;
      } else if (!region) {
        region = candidate;
      }
    }
  }
  return region;
}

void appendRegion(QDomDocument& doc, QDomElement& parent, const QRectF& region) {
  QDomElement regionEl(doc.createElement("region"));
  regionEl.setAttribute("x", QString::number(region.x(), 'g', 12));
  regionEl.setAttribute("y", QString::number(region.y(), 'g', 12));
  regionEl.setAttribute("width", QString::number(region.width(), 'g', 12));
  regionEl.setAttribute("height", QString::number(region.height(), 'g', 12));
  parent.appendChild(regionEl);
}

void appendRegion(QDomDocument& doc, QDomElement& parent, const QPolygonF& region) {
  appendRegion(doc, parent, region.boundingRect());
  QDomElement regionEl = parent.lastChildElement(QStringLiteral("region"));
  for (const QPointF& point : region) {
    QDomElement pointEl = doc.createElement(QStringLiteral("point"));
    pointEl.setAttribute(QStringLiteral("x"), QString::number(point.x(), 'g', 16));
    pointEl.setAttribute(QStringLiteral("y"), QString::number(point.y(), 'g', 16));
    regionEl.appendChild(pointEl);
  }
}

std::optional<QPolygonF> readRegionPolygon(const QDomElement& parent, bool* hasPoints) {
  const QDomElement regionEl = parent.firstChildElement(QStringLiteral("region"));
  *hasPoints = !regionEl.firstChildElement(QStringLiteral("point")).isNull();
  if (!*hasPoints) {
    return std::nullopt;
  }
  QPolygonF points;
  for (QDomElement pointEl = regionEl.firstChildElement(QStringLiteral("point")); !pointEl.isNull();
       pointEl = pointEl.nextSiblingElement(QStringLiteral("point"))) {
    double x = 0.0;
    double y = 0.0;
    if (!readDouble(pointEl, QStringLiteral("x"), &x) || !readDouble(pointEl, QStringLiteral("y"), &y)) {
      return std::nullopt;
    }
    points.push_back(QPointF(x, y));
  }
  return Settings::isValidRegion(points) ? std::optional<QPolygonF>(points) : std::nullopt;
}

}  // namespace

Filter::Filter(std::shared_ptr<ProjectPages> pages, const PageSelectionAccessor& pageSelectionAccessor)
    : m_pages(std::move(pages)), m_settings(std::make_shared<Settings>()) {
  m_optionsWidget.reset(new OptionsWidget(m_settings, m_pages, pageSelectionAccessor));
}

Filter::~Filter() = default;

QString Filter::getName() const {
  return tr("Page Number Check");
}

PageView Filter::getView() const {
  return PAGE_VIEW;
}

void Filter::selected() {
  m_settings->removePagesMissingFrom(m_pages->toPageSequence(getView()));
}

void Filter::performRelinking(const AbstractRelinker& relinker) {
  m_settings->performRelinking(relinker);
}

void Filter::preUpdateUI(FilterUiInterface* ui, const PageInfo& pageInfo) {
  m_optionsWidget->preUpdateUI(pageInfo.id());
  ui->setOptionsWidget(m_optionsWidget.get(), ui->KEEP_OWNERSHIP);
}

QDomElement Filter::saveSettings(const ProjectWriter& writer, QDomDocument& doc) const {
  QDomElement filterEl(doc.createElement("page-number-check"));
  filterEl.setAttribute("language", m_settings->language());
  filterEl.setAttribute("ocr-engine", m_settings->ocrBackend() == OcrBackend::Ollama ? "ollama" : "tesseract");
  filterEl.setAttribute("ollama-model", m_settings->ollamaModel());
  filterEl.setAttribute("filtered-characters", m_settings->filteredCharacters());
  filterEl.setAttribute("automatic-recognition", m_settings->automaticRecognitionEnabled() ? "1" : "0");

  appendRegion(doc, filterEl, m_settings->defaultRegion());

  const auto sectionRegions = m_settings->legacySectionRegionsSnapshot();
  const auto pageRegions = m_settings->pageRegionsSnapshot();
  const auto pendingFilteredRegions = m_settings->pendingFilteredRegionsSnapshot();
  writer.enumPages([&](const PageId& pageId, const int numericId) {
    const auto sectionIt = sectionRegions.find(pageId);
    if (sectionIt != sectionRegions.end()) {
      QDomElement sectionEl(doc.createElement("section"));
      sectionEl.setAttribute("id", numericId);
      appendRegion(doc, sectionEl, sectionIt->second);
      filterEl.appendChild(sectionEl);
    }

    const PageResult result = m_settings->pageResult(pageId);
    const auto regionIt = pageRegions.find(pageId);
    const auto pendingRegionIt = pendingFilteredRegions.find(pageId);
    if (!result.processed && result.recognizedNumber.isEmpty() && result.manualNumber.isEmpty()
        && !result.confirmedSectionStart && !result.confirmedNoNumber && regionIt == pageRegions.end()
        && pendingRegionIt == pendingFilteredRegions.end()) {
      return;
    }

    QDomElement pageEl(doc.createElement("page"));
    pageEl.setAttribute("id", numericId);
    pageEl.setAttribute("recognized", result.recognizedNumber);
    pageEl.setAttribute("confidence", QString::number(result.confidence, 'g', 12));
    pageEl.setAttribute("manual", result.manualNumber);
    pageEl.setAttribute("section-start", result.confirmedSectionStart ? "1" : "0");
    pageEl.setAttribute("no-number", result.confirmedNoNumber ? "1" : "0");
    pageEl.setAttribute("confirmed-number", result.confirmedNumber ? "1" : "0");
    const bool current = result.processed && result.configurationRevision == m_settings->configurationRevision()
                         && result.regionRevision == m_settings->regionRevision(pageId);
    pageEl.setAttribute("processed", current ? "1" : "0");
    pageEl.setAttribute("error", result.errorMessage);
    if (!result.pageWarpKey.isEmpty()) {
      pageEl.setAttribute("page-warp-key", QString::fromLatin1(result.pageWarpKey));
    }
    if (pendingRegionIt != pendingFilteredRegions.end()) {
      pageEl.setAttribute("region-space", "filtered");
      appendRegion(doc, pageEl, pendingRegionIt->second);
    } else if (regionIt != pageRegions.end()) {
      appendRegion(doc, pageEl, regionIt->second);
    }
    if (!result.bounds.isNull()) {
      pageEl.setAttribute("box-x", QString::number(result.bounds.x(), 'g', 12));
      pageEl.setAttribute("box-y", QString::number(result.bounds.y(), 'g', 12));
      pageEl.setAttribute("box-width", QString::number(result.bounds.width(), 'g', 12));
      pageEl.setAttribute("box-height", QString::number(result.bounds.height(), 'g', 12));
    }
    filterEl.appendChild(pageEl);
  });
  return filterEl;
}

void Filter::loadSettings(const ProjectReader& reader, const QDomElement& filtersEl) {
  m_settings->clear();

  const QDomElement filterEl = filtersEl.namedItem("page-number-check").toElement();
  if (filterEl.isNull()) {
    return;
  }

  m_settings->setAutomaticRecognitionEnabled(filterEl.attribute("automatic-recognition") == QLatin1String("1"));
  if (filterEl.hasAttribute("filtered-characters")) {
    m_settings->setFilteredCharacters(filterEl.attribute("filtered-characters"));
  }
  const QString language = filterEl.attribute("language");
  if (!language.isEmpty()) {
    m_settings->setLanguage(language);
  }
  const QString ocrEngine = filterEl.attribute("ocr-engine");
  const bool hasStoredOcrEngine = filterEl.hasAttribute("ocr-engine");
  if (ocrEngine == QLatin1String("tesseract")) {
    m_settings->setOcrBackend(OcrBackend::Tesseract);
  } else if (ocrEngine == QLatin1String("ollama")) {
    m_settings->setOcrBackend(OcrBackend::Ollama);
  }
  const QString ollamaModel = filterEl.attribute("ollama-model");
  if (!ollamaModel.isEmpty()) {
    m_settings->setOllamaModel(ollamaModel);
  }

  bool hasDefaultRegion = false;
  bool hasMultipleLegacyRegions = false;
  for (QDomNode node = filterEl.firstChild(); !node.isNull(); node = node.nextSibling()) {
    if (!node.isElement()) {
      continue;
    }
    if (node.nodeName() == QLatin1String("region")) {
      hasDefaultRegion = true;
    } else if (node.nodeName() == QLatin1String("section")) {
      const QDomElement sectionEl = node.toElement();
      bool idOk = false;
      const int numericId = sectionEl.attribute("id").toInt(&idOk);
      if (idOk) {
        const PageId sectionStartPageId = reader.pageId(numericId);
        if (!sectionStartPageId.isNull()) {
          if (const std::optional<QRectF> region = readRegion(sectionEl, &hasMultipleLegacyRegions)) {
            m_settings->setLegacySectionRegion(sectionStartPageId, *region);
          }
        }
      }
    }
  }
  if (hasDefaultRegion || filterEl.hasAttribute("language")) {
    if (const std::optional<QRectF> region = readRegion(filterEl, &hasMultipleLegacyRegions)) {
      m_settings->setDefaultRegion(*region);
    }
  }

  struct StoredOcrResult {
    PageId pageId;
    QString number;
    double confidence;
    QRectF bounds;
    QString errorMessage;
    QByteArray pageWarpKey;
    QString manual;
    bool confirmed;
    bool noNumber;
    bool current;
  };
  std::vector<StoredOcrResult> storedOcrResults;
  for (QDomNode node = filterEl.firstChild(); !node.isNull(); node = node.nextSibling()) {
    if (!node.isElement() || node.nodeName() != QLatin1String("page")) {
      continue;
    }
    const QDomElement pageEl = node.toElement();
    bool idOk = false;
    const int numericId = pageEl.attribute("id").toInt(&idOk);
    if (!idOk) {
      continue;
    }

    const PageId pageId = reader.pageId(numericId);
    if (pageId.isNull()) {
      continue;
    }

    QString recognized = pageEl.attribute("recognized");
    const QString manual = pageEl.attribute("manual");
    const std::optional<QRectF> region = readRegion(pageEl);
    const bool pendingFilteredRegion = region && pageEl.attribute("region-space") == QLatin1String("filtered");
    bool hasRegionPoints = false;
    const std::optional<QPolygonF> regionPoints = readRegionPolygon(pageEl, &hasRegionPoints);
    if (pendingFilteredRegion) {
      m_settings->setPendingFilteredRegionForPage(pageId, *region);
    } else if (regionPoints) {
      m_settings->setRegionForPage(pageId, *regionPoints);
    } else if (hasRegionPoints) {
      qWarning() << "Invalid page number region points for page" << numericId;
    } else if (region) {
      m_settings->setRegionForPage(pageId, *region);
    }
    if (!recognized.isEmpty() && !Settings::isValidNumber(recognized)) {
      qWarning() << "Invalid recognized page number for page" << numericId;
      recognized.clear();
    }
    {
      double confidence = -1.0;
      readDouble(pageEl, "confidence", &confidence);
      double boxX = 0.0;
      double boxY = 0.0;
      double boxWidth = 0.0;
      double boxHeight = 0.0;
      QRectF bounds;
      if (readDouble(pageEl, "box-x", &boxX) && readDouble(pageEl, "box-y", &boxY)
          && readDouble(pageEl, "box-width", &boxWidth) && readDouble(pageEl, "box-height", &boxHeight)) {
        const QRectF candidateBounds(boxX, boxY, boxWidth, boxHeight);
        if (Settings::isValidRegion(candidateBounds)) {
          bounds = candidateBounds;
        }
      }
      const bool current = hasStoredOcrEngine && !pendingFilteredRegion && (!hasRegionPoints || regionPoints)
                           && !hasMultipleLegacyRegions && pageEl.attribute("processed") == QLatin1String("1");
      const bool confirmed = pageEl.hasAttribute("confirmed-number")
                                 ? pageEl.attribute("confirmed-number") == QLatin1String("1")
                                 : !manual.isEmpty();
      storedOcrResults.push_back({pageId, recognized, confidence, bounds, pageEl.attribute("error"),
                                  pageEl.attribute("page-warp-key").toLatin1(), manual, confirmed,
                                  pageEl.attribute("no-number") == QLatin1String("1"), current});
    }

    m_settings->setConfirmedSectionStart(pageId, pageEl.attribute("section-start") == QLatin1String("1"));
  }

  const std::uint64_t configurationRevision = m_settings->configurationRevision();
  for (const StoredOcrResult& result : storedOcrResults) {
    m_settings->setOcrResult(result.pageId, result.number, result.confidence, result.bounds, result.errorMessage,
                             configurationRevision, m_settings->regionRevision(result.pageId), result.pageWarpKey);
    if (!result.current) {
      m_settings->invalidateRecognition(result.pageId);
    }
    if (!result.manual.isEmpty() && !m_settings->setManualNumber(result.pageId, result.manual)) {
      qWarning() << "Invalid manual page number in project";
    }
    m_settings->setConfirmedNoNumber(result.pageId, result.noNumber);
    if (!result.noNumber && !m_settings->setNumberConfirmed(result.pageId, result.confirmed)) {
      qWarning() << "Confirmed page number is missing in project";
    }
  }
}

void Filter::loadDefaultSettings(const PageInfo&) {}

std::shared_ptr<Task> Filter::createTask(const PageId& pageId,
                                         std::shared_ptr<document_ocr::Task> nextTask,
                                         const bool batch,
                                         QString regionImageOutputPath,
                                         const bool forceRecognition) {
  return std::make_shared<Task>(std::static_pointer_cast<Filter>(shared_from_this()), std::move(nextTask), m_settings,
                                pageId, batch,
                                m_settings->regionPolygonForPage(pageId, m_pages->toPageSequence(PAGE_VIEW)),
                                std::move(regionImageOutputPath), forceRecognition);
}

OptionsWidget* Filter::optionsWidget() {
  return m_optionsWidget.get();
}

}  // namespace page_number
