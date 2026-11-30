// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "StageSequence.h"

#include "ProjectPages.h"

StageSequence::StageSequence(const std::shared_ptr<ProjectPages>& pages,
                             const PageSelectionAccessor& pageSelectionAccessor)
    : m_fixOrientationFilter(std::make_shared<fix_orientation::Filter>(pageSelectionAccessor)),
      m_pageSplitFilter(std::make_shared<page_split::Filter>(pages, pageSelectionAccessor)),
      m_deskewFilter(std::make_shared<deskew::Filter>(pageSelectionAccessor)),
      m_selectContentFilter(std::make_shared<select_content::Filter>(pageSelectionAccessor)),
      m_pageLayoutFilter(std::make_shared<page_layout::Filter>(pages, pageSelectionAccessor)),
      m_pageNumberFilter(std::make_shared<page_number::Filter>(pages, pageSelectionAccessor)),
      m_dewarpFilter(std::make_shared<dewarp::Filter>(pageSelectionAccessor, m_pageNumberFilter->settings())),
      m_documentOcrFilter(std::make_shared<document_ocr::Filter>()),
      m_outputFilter(std::make_shared<output::Filter>(pageSelectionAccessor)) {
  m_fixOrientationFilterIdx = static_cast<int>(m_filters.size());
  m_filters.emplace_back(m_fixOrientationFilter);

  m_pageSplitFilterIdx = static_cast<int>(m_filters.size());
  m_filters.emplace_back(m_pageSplitFilter);

  m_deskewFilterIdx = static_cast<int>(m_filters.size());
  m_filters.emplace_back(m_deskewFilter);

  m_selectContentFilterIdx = static_cast<int>(m_filters.size());
  m_filters.emplace_back(m_selectContentFilter);

  m_pageLayoutFilterIdx = static_cast<int>(m_filters.size());
  m_filters.emplace_back(m_pageLayoutFilter);

  m_dewarpFilterIdx = static_cast<int>(m_filters.size());
  m_filters.emplace_back(m_dewarpFilter);

  m_pageNumberFilterIdx = static_cast<int>(m_filters.size());
  m_filters.emplace_back(m_pageNumberFilter);

  m_documentOcrFilterIdx = static_cast<int>(m_filters.size());
  m_filters.emplace_back(m_documentOcrFilter);

  m_outputFilterIdx = static_cast<int>(m_filters.size());
  m_filters.emplace_back(m_outputFilter);
}

void StageSequence::performRelinking(const AbstractRelinker& relinker) {
  for (FilterPtr& filter : m_filters) {
    filter->performRelinking(relinker);
  }
}

int StageSequence::findFilter(const FilterPtr& filter) const {
  int idx = 0;
  for (const FilterPtr& f : m_filters) {
    if (f == filter) {
      return idx;
    }
    ++idx;
  }
  return -1;
}
