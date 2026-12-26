// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QCoreApplication>
#include <QString>
#include <array>
#include <cstddef>
#include <map>

#include "AbstractFilterDataCollector.h"
#include "PageId.h"

inline QString filterStatusText(const char* source) {
  return QCoreApplication::translate("FilterStatusCollector", source);
}

class FilterStatusCollector final : public AbstractFilterDataCollector {
 public:
  enum class Stage : std::size_t {
    FixOrientation,
    PageSplit,
    Deskew,
    SelectContent,
    Margins,
    Dewarp,
    PageNumber,
    Output,
    DocumentOcr,
    Count,
  };

  enum class Level { Ready, Attention, Error };

  struct Summary {
    Level level = Level::Ready;
    std::size_t totalPages = 0;
    std::size_t readyPages = 0;
    std::size_t attentionPages = 0;
    std::size_t errorPages = 0;
    std::map<QString, std::size_t> reasons;
  };

  using Summaries = std::array<Summary, static_cast<std::size_t>(Stage::Count)>;

  void record(Stage stage, const PageId& page, Level level, const QString& reason = {}, bool blocksDownstream = false) {
    PageStatus& status = m_pages[static_cast<std::size_t>(stage)][page];
    if (!status.recorded || static_cast<int>(level) > static_cast<int>(status.level)) {
      status.level = level;
      status.reason = reason;
    } else if (status.reason.isEmpty() && !reason.isEmpty()) {
      status.reason = reason;
    }
    status.recorded = true;
    status.blocksDownstream = status.blocksDownstream || blocksDownstream;
  }

  void finishCacheDrivenPage(const PageId& page) {
    constexpr std::array cacheStages{Stage::FixOrientation, Stage::PageSplit, Stage::Deskew, Stage::SelectContent,
                                     Stage::Margins,        Stage::Dewarp,    Stage::Output};
    bool blocked = false;
    bool pageNumberNeedsReview = false;
    bool documentOcrNeedsReview = false;
    const QString blockedReason = filterStatusText("Blocked by an earlier filter.");
    for (const Stage stage : cacheStages) {
      PageStatus& status = m_pages[static_cast<std::size_t>(stage)][page];
      if (!status.recorded) {
        record(stage, page, Level::Attention, blockedReason, true);
        blocked = true;
        documentOcrNeedsReview = true;
        if (stage != Stage::Output) {
          pageNumberNeedsReview = true;
        }
      } else {
        if (status.level != Level::Ready) {
          documentOcrNeedsReview = true;
          if (stage != Stage::Output) {
            pageNumberNeedsReview = true;
          }
        }
        if (status.blocksDownstream || status.level == Level::Error) {
          blocked = true;
        }
      }
      if (blocked && stage != Stage::Output) {
        pageNumberNeedsReview = true;
      }
    }
    if (pageNumberNeedsReview) {
      record(Stage::PageNumber, page, Level::Attention, blockedReason);
    }
    if (documentOcrNeedsReview) {
      record(Stage::DocumentOcr, page, Level::Attention, blockedReason);
    }
  }

  Summaries summaries() const {
    Summaries result;
    for (std::size_t stage = 0; stage < result.size(); ++stage) {
      Summary& summary = result[stage];
      for (const auto& [page, status] : m_pages[stage]) {
        ++summary.totalPages;
        switch (status.level) {
          case Level::Ready:
            ++summary.readyPages;
            break;
          case Level::Attention:
            ++summary.attentionPages;
            break;
          case Level::Error:
            ++summary.errorPages;
            break;
        }
        if (!status.reason.isEmpty()) {
          ++summary.reasons[status.reason];
        }
      }
      summary.level = summary.errorPages > 0       ? Level::Error
                      : summary.attentionPages > 0 ? Level::Attention
                                                   : Level::Ready;
    }
    return result;
  }

 private:
  struct PageStatus {
    Level level = Level::Ready;
    QString reason;
    bool recorded = false;
    bool blocksDownstream = false;
  };

  std::array<std::map<PageId, PageStatus>, static_cast<std::size_t>(Stage::Count)> m_pages;
};

inline void recordFilterStatus(AbstractFilterDataCollector* collector,
                               const FilterStatusCollector::Stage stage,
                               const PageId& page,
                               const FilterStatusCollector::Level level,
                               const QString& reason = {},
                               const bool blocksDownstream = false) {
  if (auto* statuses = dynamic_cast<FilterStatusCollector*>(collector)) {
    statuses->record(stage, page, level, reason, blocksDownstream);
  }
}
