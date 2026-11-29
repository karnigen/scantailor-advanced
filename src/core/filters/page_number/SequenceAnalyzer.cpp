// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "SequenceAnalyzer.h"

#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace page_number {
namespace {

struct ReliablePage {
  std::size_t index;
  double baseline;
};

struct NumberForms {
  std::optional<int> decimal;
  std::optional<int> roman;
  std::optional<int> letter;
};

enum class NumberKind { Decimal, Roman, Letter };

std::optional<int> valueFor(const NumberForms& forms, const NumberKind kind) {
  switch (kind) {
    case NumberKind::Decimal:
      return forms.decimal;
    case NumberKind::Roman:
      return forms.roman;
    case NumberKind::Letter:
      return forms.letter;
  }
  return std::nullopt;
}

std::optional<NumberKind> commonKind(const NumberForms& a, const NumberForms& b) {
  std::optional<NumberKind> match;
  int count = 0;
  for (const NumberKind kind : {NumberKind::Decimal, NumberKind::Roman, NumberKind::Letter}) {
    if (valueFor(a, kind) && valueFor(b, kind)) {
      match = kind;
      ++count;
    }
  }
  return count == 1 ? match : std::nullopt;
}

NumberForms parseNumber(const QString& text) {
  NumberForms forms;
  int decimal = 0;
  bool digits = !text.isEmpty();
  for (const QChar ch : text) {
    const int digit = ch.digitValue();
    if (ch.category() != QChar::Number_DecimalDigit || digit < 0
        || decimal > (std::numeric_limits<int>::max() - digit) / 10) {
      digits = false;
      break;
    }
    decimal = decimal * 10 + digit;
  }
  if (digits) {
    forms.decimal = decimal;
  }
  const QString upper = text.toUpper();
  if (upper.size() == 1 && upper[0] >= QLatin1Char('A') && upper[0] <= QLatin1Char('Z')) {
    forms.letter = upper[0].unicode() - QLatin1Char('A').unicode() + 1;
  }
  static const QRegularExpression romanPattern(
      QStringLiteral("^M{0,3}(CM|CD|D?C{0,3})(XC|XL|L?X{0,3})(IX|IV|V?I{0,3})$"));
  if (!upper.isEmpty() && romanPattern.match(upper).hasMatch()) {
    const auto value = [](const QChar ch) {
      switch (ch.unicode()) {
        case 'I':
          return 1;
        case 'V':
          return 5;
        case 'X':
          return 10;
        case 'L':
          return 50;
        case 'C':
          return 100;
        case 'D':
          return 500;
        case 'M':
          return 1000;
        default:
          return 0;
      }
    };
    int total = 0;
    for (int i = 0; i < upper.size(); ++i) {
      const int current = value(upper[i]);
      total += i + 1 < upper.size() && current < value(upper[i + 1]) ? -current : current;
    }
    forms.roman = total;
  }
  return forms;
}

bool hasForm(const NumberForms& forms) {
  return forms.decimal || forms.roman || forms.letter;
}

bool sharesForm(const NumberForms& a, const NumberForms& b) {
  return (a.decimal && b.decimal) || (a.roman && b.roman) || (a.letter && b.letter);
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
  std::optional<NumberForms> previousNumber;
  std::optional<NumberKind> activeKind;
  std::vector<ReliablePage> baselineSegment;

  auto finishSegment = [&]() {
    appendBaselineWarnings(baselineSegment, baselineTolerance, warnings);
    baselineSegment.clear();
  };

  for (std::size_t index = 0; index < pages.size(); ++index) {
    const PageObservation& page = pages[index];
    NumberForms number;
    bool reliable = false;

    if (page.confirmedNoNumber) {
      continue;
    } else if (!page.manualNumber.isEmpty()) {
      number = parseNumber(page.manualNumber);
      reliable = true;
    } else if (page.recognizedNumber.isEmpty()) {
      warnings.push_back({index, WarningKind::NoNumber});
    } else if (page.confidence >= 0.0 && page.confidence < minimumConfidence) {
      warnings.push_back({index, WarningKind::LowConfidence});
    } else {
      number = parseNumber(page.recognizedNumber);
      reliable = true;
    }

    if (!reliable) {
      continue;
    }
    if (!hasForm(number)) {
      previousNumber.reset();
      activeKind.reset();
      finishSegment();
      continue;
    }

    if (page.confirmedSectionStart) {
      finishSegment();
      previousNumber.reset();
      activeKind.reset();
    } else if (previousNumber
               && ((!sharesForm(*previousNumber, number)) || (activeKind && !valueFor(number, *activeKind)))) {
      finishSegment();
      previousNumber.reset();
      activeKind.reset();
    } else if (previousNumber) {
      if (!activeKind) {
        activeKind = commonKind(*previousNumber, number);
      }
      const auto values = activeKind ? std::optional<std::pair<int, int>>(std::make_pair(
                                           *valueFor(*previousNumber, *activeKind), *valueFor(number, *activeKind)))
                                     : std::nullopt;
      if (values && values->second == values->first) {
        warnings.push_back({index, WarningKind::Duplicate});
      } else if (values && values->second == 1 && values->first > 1) {
        warnings.push_back({index, WarningKind::SuggestedSectionStart});
        finishSegment();
      } else if (values && values->second < values->first) {
        warnings.push_back({index, WarningKind::OutOfOrder});
      } else if (values && values->second > values->first && values->second - values->first > 1) {
        warnings.push_back({index, WarningKind::Gap, static_cast<std::size_t>(values->second - values->first - 1)});
      }
    }

    previousNumber = number;
    if (!activeKind) {
      activeKind = commonKind(number, number);
    }
    if (page.baselineReliable) {
      baselineSegment.push_back({index, page.baseline});
    }
  }
  finishSegment();
  return warnings;
}

}  // namespace page_number
