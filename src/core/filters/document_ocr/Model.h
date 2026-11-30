// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QByteArray>
#include <QDomDocument>
#include <QList>
#include <QRect>
#include <QString>

#include <optional>

namespace document_ocr {
struct Word {
  QString text;
  QRect box;
};
struct Line {
  QRect box;
  double slope = 0;
  double intercept = 0;
  QList<Word> words;
};
struct Paragraph {
  QRect box;
  QString languageOverride;
  QString recognizedWith;
  QString textLanguage;
  QList<Line> lines;
  int block = 0;
};
struct Page {
  QList<Paragraph> paragraphs;
  QByteArray geometryKey;
  bool confirmed = false;
  bool stale = false;
};

QDomElement toXml(const Page& page, QDomDocument& doc);
std::optional<Page> fromXml(const QDomElement& element);
}  // namespace document_ocr
