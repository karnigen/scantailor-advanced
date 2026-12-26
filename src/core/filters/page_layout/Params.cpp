// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "Params.h"

#include "XmlMarshaller.h"
#include "XmlUnmarshaller.h"

namespace page_layout {
Params::Params(const Margins& hardMarginsMm,
               const QRectF& pageRect,
               const QRectF& contentRect,
               const QSizeF& contentSizeMm,
               const Alignment& alignment,
               const bool autoMargins,
               const bool pageBoundaryEnabled,
               const QSizeF& pageBoundarySizeMm,
               const bool placementWarning)
    : m_hardMarginsMM(hardMarginsMm),
      m_contentRect(contentRect),
      m_pageRect(pageRect),
      m_contentSizeMM(contentSizeMm),
      m_alignment(alignment),
      m_autoMargins(autoMargins),
      m_pageBoundaryEnabled(pageBoundaryEnabled),
      m_pageBoundarySizeMM(pageBoundarySizeMm),
      m_placementWarning(placementWarning) {}

Params::Params(const QDomElement& el)
    : m_hardMarginsMM(el.namedItem("hardMarginsMM").toElement()),
      m_contentRect(XmlUnmarshaller::rectF(el.namedItem("contentRect").toElement())),
      m_pageRect(XmlUnmarshaller::rectF(el.namedItem("pageRect").toElement())),
      m_contentSizeMM(XmlUnmarshaller::sizeF(el.namedItem("contentSizeMM").toElement())),
      m_alignment(el.namedItem("alignment").toElement()),
      m_autoMargins(el.attribute("autoMargins") == "1"),
      m_pageBoundaryEnabled(el.attribute("pageBoundaryEnabled") == "1"),
      m_pageBoundarySizeMM(XmlUnmarshaller::sizeF(el.namedItem("pageBoundarySizeMM").toElement())),
      m_placementWarning(el.attribute("placementWarning") == "1") {}

QDomElement Params::toXml(QDomDocument& doc, const QString& name) const {
  XmlMarshaller marshaller(doc);

  QDomElement el(doc.createElement(name));
  el.appendChild(m_hardMarginsMM.toXml(doc, "hardMarginsMM"));
  el.appendChild(marshaller.rectF(m_pageRect, "pageRect"));
  el.appendChild(marshaller.rectF(m_contentRect, "contentRect"));
  el.appendChild(marshaller.sizeF(m_contentSizeMM, "contentSizeMM"));
  el.appendChild(m_alignment.toXml(doc, "alignment"));
  el.appendChild(marshaller.sizeF(m_pageBoundarySizeMM, "pageBoundarySizeMM"));
  el.setAttribute("autoMargins", m_autoMargins ? "1" : "0");
  el.setAttribute("pageBoundaryEnabled", m_pageBoundaryEnabled ? "1" : "0");
  if (m_placementWarning) {
    el.setAttribute("placementWarning", "1");
  }
  return el;
}
}  // namespace page_layout
