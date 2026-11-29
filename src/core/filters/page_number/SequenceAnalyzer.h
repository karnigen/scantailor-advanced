// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QString>

#include <cstddef>
#include <vector>

namespace page_number {

enum class WarningKind { NoNumber, LowConfidence, Gap, Duplicate, OutOfOrder, SuggestedSectionStart, BaselineOutlier };

struct PageObservation {
  QString recognizedNumber;
  double confidence = -1.0;
  QString manualNumber;
  bool confirmedSectionStart = false;
  bool confirmedNoNumber = false;
  double baseline = 0.0;
  bool baselineReliable = true;
};

struct PageWarning {
  std::size_t pageIndex;
  WarningKind kind;
  std::size_t missingNumberCount = 0;
};

class SequenceAnalyzer {
 public:
  static std::vector<PageWarning> analyze(const std::vector<PageObservation>& pages,
                                          double minimumConfidence = 50.0,
                                          double baselineTolerance = 0.015);
};

}  // namespace page_number
