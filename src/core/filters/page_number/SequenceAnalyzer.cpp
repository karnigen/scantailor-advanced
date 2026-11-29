// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "SequenceAnalyzer.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace page_number {
namespace {

struct ReliablePage {
  std::size_t index;
  int number;
  double baseline;
};

std::optional<int> parseNumber(const QString& text) {
  if (text.isEmpty()) {
    return std::nullopt;
  }
  for (const QChar ch : text) {
    if (ch < QLatin1Char('0') || ch > QLatin1Char('9')) {
      return std::nullopt;
    }
  }

  bool ok = false;
  const int number = text.toInt(&ok);
  return ok ? std::optional<int>(number) : std::nullopt;
}

void appendBaselineWarnings(const std::vector<ReliablePage>& segment,
                            const double tolerance,
                            std::vector<PageWarning>& warnings) {
  if (segment.size() < 3) {
    return;
  }

  std::vector<double> baselines;
  baselines.reserve(segment.size());
  for (const ReliablePage& page : segment) {
    baselines.push_back(page.baseline);
  }
  std::sort(baselines.begin(), baselines.end());
  const std::size_t middle = baselines.size() / 2;
  const double median
      = baselines.size() % 2 == 0 ? (baselines[middle - 1] + baselines[middle]) / 2.0 : baselines[middle];

  for (const ReliablePage& page : segment) {
    if (std::abs(page.baseline - median) > tolerance) {
      warnings.push_back({page.index, WarningKind::BaselineOutlier});
    }
  }
}

}  // namespace

std::vector<PageWarning> SequenceAnalyzer::analyze(const std::vector<PageObservation>& pages,
                                                   const double minimumConfidence,
                                                   const double baselineTolerance) {
  std::vector<PageWarning> warnings;
  std::optional<int> previousNumber;
  std::vector<ReliablePage> baselineSegment;

  auto finishSegment = [&]() {
    appendBaselineWarnings(baselineSegment, baselineTolerance, warnings);
    baselineSegment.clear();
  };

  for (std::size_t index = 0; index < pages.size(); ++index) {
    const PageObservation& page = pages[index];
    std::optional<int> number;
    bool reliable = false;

    if (page.confirmedNoNumber) {
      continue;
    } else if (!page.manualNumber.isEmpty()) {
      number = parseNumber(page.manualNumber);
      reliable = number.has_value();
    } else if (page.recognizedNumber.isEmpty()) {
      warnings.push_back({index, WarningKind::NoNumber});
    } else if (page.confidence >= 0.0 && page.confidence < minimumConfidence) {
      warnings.push_back({index, WarningKind::LowConfidence});
    } else {
      number = parseNumber(page.recognizedNumber);
      reliable = number.has_value();
      if (!reliable) {
        warnings.push_back({index, WarningKind::NoNumber});
      }
    }

    if (!reliable || !number) {
      continue;
    }

    if (page.confirmedSectionStart) {
      finishSegment();
      previousNumber.reset();
    } else if (previousNumber) {
      if (*number == *previousNumber) {
        warnings.push_back({index, WarningKind::Duplicate});
      } else if (*number == 1 && *previousNumber > 1) {
        warnings.push_back({index, WarningKind::SuggestedSectionStart});
        finishSegment();
      } else if (*number < *previousNumber) {
        warnings.push_back({index, WarningKind::OutOfOrder});
      } else if (*number > *previousNumber && *number - *previousNumber > 1) {
        warnings.push_back({index, WarningKind::Gap, static_cast<std::size_t>(*number - *previousNumber - 1)});
      }
    }

    previousNumber = number;
    baselineSegment.push_back({index, *number, page.baseline});
  }
  finishSegment();
  return warnings;
}

}  // namespace page_number
