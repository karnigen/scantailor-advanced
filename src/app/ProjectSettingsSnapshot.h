// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <Margins.h>
#include <filters/page_layout/Alignment.h>
#include <filters/select_content/Params.h>
#include <QByteArray>

#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "AbstractFilter.h"
#include "PageId.h"

class ProjectWriter;

class ProjectSettingsSnapshot {
 public:
  struct PageLayoutValues {
    Margins hardMargins;
    page_layout::Alignment alignment;
    bool autoMargins = false;
  };

  struct Difference {
    std::vector<bool> changedFilters;
    std::unordered_set<PageId> changedPages;
  };

  static ProjectSettingsSnapshot capture(const ProjectWriter& writer,
                                         const std::vector<std::shared_ptr<AbstractFilter>>& filters);

  Difference differenceFrom(const ProjectSettingsSnapshot& saved) const;

  std::optional<PageLayoutValues> pageLayoutValues(const PageId& pageId) const;

  std::optional<select_content::Params> selectContentPageParams(const PageId& pageId) const;

  bool hasPage(const PageId& pageId) const;

  const std::unordered_set<PageId>& pageIds() const { return m_pages; }

 private:
  struct FilterValues {
    QByteArray global;
    std::unordered_map<PageId, QByteArray> pages;
  };

  std::vector<FilterValues> m_filters;
  std::unordered_set<PageId> m_pages;
  std::unordered_map<PageId, PageLayoutValues> m_pageLayoutValues;
  std::unordered_map<PageId, select_content::Params> m_selectContentPageParams;
};
