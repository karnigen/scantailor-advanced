// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Model.h"

#include <cmath>
#include <limits>

namespace document_ocr {
namespace {
QDomElement boxElement(QDomDocument& doc, const QString& tag, const QRect& box) {
  auto element = doc.createElement(tag);
  element.setAttribute("x", box.x());
  element.setAttribute("y", box.y());
  element.setAttribute("w", box.width());
  element.setAttribute("h", box.height());
  return element;
}

QRect readBox(const QDomElement& element) {
  bool okX, okY, okW, okH;
  const int x = element.attribute("x").toInt(&okX), y = element.attribute("y").toInt(&okY);
  const int w = element.attribute("w").toInt(&okW), h = element.attribute("h").toInt(&okH);
  if (!okX || !okY || !okW || !okH || x < 0 || y < 0 || w <= 0 || h <= 0 || x > std::numeric_limits<int>::max() - w
      || y > std::numeric_limits<int>::max() - h) {
    return {};
  }
  return {x, y, w, h};
}
}  // namespace

QDomElement toXml(const Page& page, QDomDocument& doc) {
  auto root = doc.createElement("page");
  root.setAttribute("geometry", QString::fromLatin1(page.geometryKey));
  root.setAttribute("confirmed", page.confirmed ? 1 : 0);
  for (const Paragraph& p : page.paragraphs) {
    auto par = boxElement(doc, "paragraph", p.box);
    par.setAttribute("block", p.block);
    par.setAttribute("ocr-language", p.recognizedWith);
    if (!p.languageOverride.isEmpty()) {
      par.setAttribute("language-override", p.languageOverride);
    }
    if (!p.textLanguage.isEmpty()) {
      par.setAttribute("text-language", p.textLanguage);
    }
    for (const Line& l : p.lines) {
      auto line = boxElement(doc, "line", l.box);
      line.setAttribute("slope", QString::number(l.slope, 'g', 17));
      line.setAttribute("intercept", QString::number(l.intercept, 'g', 17));
      for (const Word& w : l.words) {
        auto word = boxElement(doc, "word", w.box);
        word.appendChild(doc.createTextNode(w.text));
        line.appendChild(word);
      }
      par.appendChild(line);
    }
    root.appendChild(par);
  }
  return root;
}

std::optional<Page> fromXml(const QDomElement& root) {
  Page page;
  page.geometryKey = root.attribute("geometry").toLatin1();
  if (page.geometryKey.isEmpty()) {
    return std::nullopt;
  }
  page.confirmed = root.attribute("confirmed") == "1";
  for (auto par = root.firstChildElement("paragraph"); !par.isNull(); par = par.nextSiblingElement("paragraph")) {
    Paragraph p;
    p.box = readBox(par);
    if (p.box.isEmpty()) {
      return std::nullopt;
    }
    p.block = par.attribute("block").toInt();
    p.recognizedWith = par.attribute("ocr-language");
    p.languageOverride = par.attribute("language-override");
    p.textLanguage = par.attribute("text-language");
    for (auto line = par.firstChildElement("line"); !line.isNull(); line = line.nextSiblingElement("line")) {
      Line l;
      l.box = readBox(line);
      bool okSlope, okIntercept;
      l.slope = line.attribute("slope").toDouble(&okSlope);
      l.intercept = line.attribute("intercept").toDouble(&okIntercept);
      if (l.box.isEmpty() || !okSlope || !okIntercept || !std::isfinite(l.slope) || !std::isfinite(l.intercept)) {
        return std::nullopt;
      }
      for (auto word = line.firstChildElement("word"); !word.isNull(); word = word.nextSiblingElement("word")) {
        const QRect box = readBox(word);
        if (box.isEmpty()) {
          return std::nullopt;
        }
        l.words.append({word.text(), box});
      }
      p.lines.append(std::move(l));
    }
    page.paragraphs.append(std::move(p));
  }
  return page;
}
}  // namespace document_ocr
