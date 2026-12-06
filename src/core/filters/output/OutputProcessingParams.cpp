// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "OutputProcessingParams.h"

#include <QDomDocument>

#include "BlackWhiteOptions.h"

namespace output {

OutputProcessingParams::OutputProcessingParams()
    : m_autoZonesFound(false),
      m_polarityMode(POLARITY_AUTO),
      m_hasPolarityMode(true),
      m_blackOnWhiteSetManually(false) {}

OutputProcessingParams::OutputProcessingParams(const QDomElement& el)
    : m_autoZonesFound(el.attribute("autoZonesFound") == "1"),
      m_polarityMode(POLARITY_AUTO),
      m_hasPolarityMode(false),
      m_blackOnWhiteSetManually(el.attribute("blackOnWhiteSetManually") == "1") {
  const QString polarityMode(el.attribute("polarityMode"));
  if (!polarityMode.isEmpty()) {
    if (polarityMode == "black-on-white") {
      m_polarityMode = POLARITY_BLACK_ON_WHITE;
    } else if (polarityMode == "white-on-black") {
      m_polarityMode = POLARITY_WHITE_ON_BLACK;
    } else {
      m_polarityMode = POLARITY_AUTO;
    }
    m_hasPolarityMode = true;
  }
}

QDomElement OutputProcessingParams::toXml(QDomDocument& doc, const QString& name) const {
  QDomElement el(doc.createElement(name));
  el.setAttribute("autoZonesFound", m_autoZonesFound ? "1" : "0");
  el.setAttribute("blackOnWhiteSetManually", m_blackOnWhiteSetManually ? "1" : "0");
  switch (m_polarityMode) {
    case POLARITY_BLACK_ON_WHITE:
      el.setAttribute("polarityMode", "black-on-white");
      break;
    case POLARITY_WHITE_ON_BLACK:
      el.setAttribute("polarityMode", "white-on-black");
      break;
    case POLARITY_AUTO:
    default:
      el.setAttribute("polarityMode", "auto");
      break;
  }
  return el;
}

bool OutputProcessingParams::operator==(const OutputProcessingParams& other) const {
  return (m_autoZonesFound == other.m_autoZonesFound) && (m_polarityMode == other.m_polarityMode)
         && (m_hasPolarityMode == other.m_hasPolarityMode)
         && (m_blackOnWhiteSetManually == other.m_blackOnWhiteSetManually);
}

bool OutputProcessingParams::operator!=(const OutputProcessingParams& other) const {
  return !(*this == other);
}
}  // namespace output