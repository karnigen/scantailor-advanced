// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "ProjectSettingsSnapshot.h"

#include <QDomDocument>
#include <QTextStream>

#include <algorithm>
#include <utility>

#include "ProjectWriter.h"
#include "filters/page_layout/Filter.h"
#include "filters/select_content/Filter.h"

namespace {
QByteArray serializeElement(const QDomElement& element) {
  QString serialized;
  QTextStream stream(&serialized);
  element.save(stream, 0);
  return serialized.toUtf8();
}

bool isPageEntry(const QString& name) {
  return name == QStringLiteral("page") || name == QStringLiteral("section");
}

bool isTrackedEntry(const QString& name) {
  return isPageEntry(name) || name == QStringLiteral("image");
}

void appendEntry(QByteArray& target, const QByteArray& entry) {
  if (!target.isEmpty()) {
    target.append('\n');
  }
  target.append(entry);
}
}  // namespace

ProjectSettingsSnapshot ProjectSettingsSnapshot::capture(const ProjectWriter& writer,
                                                         const std::vector<std::shared_ptr<AbstractFilter>>& filters) {
  ProjectSettingsSnapshot snapshot;
  std::unordered_map<int, PageId> pageIdsByNumber;
  std::unordered_map<int, ImageId> imageIdsByNumber;
  std::unordered_map<ImageId, std::vector<PageId>> pagesByImage;

  writer.enumPages([&](const PageId& pageId, const int numericId) {
    snapshot.m_pages.insert(pageId);
    pageIdsByNumber.emplace(numericId, pageId);
    pagesByImage[pageId.imageId()].push_back(pageId);
  });
  writer.enumImages([&](const ImageId& imageId, const int numericId) { imageIdsByNumber.emplace(numericId, imageId); });

  snapshot.m_filters.reserve(filters.size());
  QDomDocument doc;
  for (const auto& filter : filters) {
    const QDomElement filterElement = filter->saveSettings(writer, doc);
    QDomElement globalElement = filterElement.cloneNode(true).toElement();
    for (QDomElement child = globalElement.firstChildElement(); !child.isNull();) {
      const QDomElement next = child.nextSiblingElement();
      if (isTrackedEntry(child.tagName())) {
        globalElement.removeChild(child);
      }
      child = next;
    }

    FilterValues values;
    values.global = serializeElement(globalElement);
    for (QDomElement child = filterElement.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
      if (!isTrackedEntry(child.tagName())) {
        continue;
      }

      bool idOk = false;
      const int numericId = child.attribute(QStringLiteral("id")).toInt(&idOk);
      if (!idOk) {
        continue;
      }
      std::vector<PageId> targetPages;
      if (isPageEntry(child.tagName())) {
        const auto page = pageIdsByNumber.find(numericId);
        if (page != pageIdsByNumber.end()) {
          targetPages.push_back(page->second);
        }
      } else {
        const auto image = imageIdsByNumber.find(numericId);
        if (image != imageIdsByNumber.end()) {
          const auto pages = pagesByImage.find(image->second);
          if (pages != pagesByImage.end()) {
            targetPages = pages->second;
          }
        }
      }

      QDomElement normalizedEntry = child.cloneNode(true).toElement();
      normalizedEntry.removeAttribute(QStringLiteral("id"));
      const QByteArray entry = serializeElement(normalizedEntry);
      for (const PageId& pageId : targetPages) {
        appendEntry(values.pages[pageId], entry);
      }
    }

    if (const auto* pageLayoutFilter = dynamic_cast<const page_layout::Filter*>(filter.get())) {
      for (const PageId& pageId : snapshot.m_pages) {
        const auto values = pageLayoutFilter->savedPageSettings(pageId);
        snapshot.m_pageLayoutValues[pageId] = {values.hardMargins, values.alignment, values.autoMargins};
      }
    }
    if (const auto* selectContentFilter = dynamic_cast<const select_content::Filter*>(filter.get())) {
      for (const PageId& pageId : snapshot.m_pages) {
        const auto params = selectContentFilter->pageParams(pageId);
        if (params) {
          snapshot.m_selectContentPageParams.emplace(pageId, *params);
        }
      }
    }
    snapshot.m_filters.push_back(std::move(values));
  }
  return snapshot;
}

ProjectSettingsSnapshot::Difference ProjectSettingsSnapshot::differenceFrom(
    const ProjectSettingsSnapshot& saved) const {
  Difference difference;
  const std::size_t count = std::max(m_filters.size(), saved.m_filters.size());
  difference.changedFilters.resize(count, false);
  const FilterValues emptyValues;

  for (const PageId& pageId : m_pages) {
    if (saved.m_pages.find(pageId) == saved.m_pages.end()) {
      difference.changedPages.insert(pageId);
    }
  }
  for (const PageId& pageId : saved.m_pages) {
    if (m_pages.find(pageId) == m_pages.end()) {
      difference.changedPages.insert(pageId);
    }
  }

  for (std::size_t index = 0; index < count; ++index) {
    const FilterValues& currentValues = index < m_filters.size() ? m_filters[index] : emptyValues;
    const FilterValues& savedValues = index < saved.m_filters.size() ? saved.m_filters[index] : emptyValues;
    const bool globalChanged = currentValues.global != savedValues.global;
    bool filterChanged = globalChanged;
    if (globalChanged) {
      difference.changedPages.insert(m_pages.begin(), m_pages.end());
    }

    for (const PageId& pageId : m_pages) {
      const auto current = currentValues.pages.find(pageId);
      const auto previous = savedValues.pages.find(pageId);
      const QByteArray currentPage = current == currentValues.pages.end() ? QByteArray() : current->second;
      const QByteArray savedPage = previous == savedValues.pages.end() ? QByteArray() : previous->second;
      if (currentPage != savedPage) {
        filterChanged = true;
        difference.changedPages.insert(pageId);
      }
    }
    difference.changedFilters[index] = filterChanged;
  }
  return difference;
}

std::optional<ProjectSettingsSnapshot::PageLayoutValues> ProjectSettingsSnapshot::pageLayoutValues(
    const PageId& pageId) const {
  const auto it = m_pageLayoutValues.find(pageId);
  if (it == m_pageLayoutValues.end()) {
    return std::nullopt;
  }
  return it->second;
}

std::optional<select_content::Params> ProjectSettingsSnapshot::selectContentPageParams(const PageId& pageId) const {
  const auto it = m_selectContentPageParams.find(pageId);
  if (it == m_selectContentPageParams.end()) {
    return std::nullopt;
  }
  return it->second;
}

bool ProjectSettingsSnapshot::hasPage(const PageId& pageId) const {
  return m_pages.find(pageId) != m_pages.end();
}
