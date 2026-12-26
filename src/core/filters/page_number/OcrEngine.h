// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QByteArray>
#include <QImage>
#include <QRect>
#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

namespace page_number {

struct OcrCandidate {
  QString number;
  double confidence;
  QRect bounds;
};

class OcrEngine {
 public:
  static QString defaultFilteredCharacters();
  static std::vector<OcrCandidate> parseTsv(const QByteArray& tsv,
                                            const QString& filteredCharacters = defaultFilteredCharacters());

  static QStringList availableLanguages(QString* errorMessage = nullptr);

  static bool recognize(const QImage& image,
                        const QString& language,
                        std::vector<OcrCandidate>* candidates,
                        QString* errorMessage,
                        const std::function<void()>& checkCancelled = {},
                        const QString& filteredCharacters = defaultFilteredCharacters());

  static bool recognizeOllama(const QImage& image,
                              const QString& model,
                              std::vector<OcrCandidate>* candidates,
                              QString* errorMessage,
                              const std::function<void()>& checkCancelled = {},
                              const QString& filteredCharacters = defaultFilteredCharacters());

  static bool parseOllamaResponse(const QByteArray& response,
                                  std::vector<OcrCandidate>* candidates,
                                  QString* errorMessage,
                                  const QString& filteredCharacters = defaultFilteredCharacters());
};

}  // namespace page_number
