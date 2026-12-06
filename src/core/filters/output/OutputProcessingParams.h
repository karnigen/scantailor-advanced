// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

class QString;
class QDomDocument;
class QDomElement;

namespace output {
class OutputProcessingParams {
 public:
  enum PolarityMode { POLARITY_AUTO, POLARITY_BLACK_ON_WHITE, POLARITY_WHITE_ON_BLACK };

  OutputProcessingParams();

  explicit OutputProcessingParams(const QDomElement& el);

  QDomElement toXml(QDomDocument& doc, const QString& name) const;

  bool operator==(const OutputProcessingParams& other) const;

  bool operator!=(const OutputProcessingParams& other) const;

  bool isAutoZonesFound() const;

  void setAutoZonesFound(bool autoZonesFound);

  bool isBlackOnWhiteSetManually() const;

  void setBlackOnWhiteSetManually(bool blackOnWhiteSetManually);

  PolarityMode getPolarityMode() const;

  void setPolarityMode(PolarityMode polarityMode);

  bool hasPolarityMode() const;

 private:
  bool m_autoZonesFound;
  PolarityMode m_polarityMode;
  bool m_hasPolarityMode;
  bool m_blackOnWhiteSetManually;
};


inline bool output::OutputProcessingParams::isAutoZonesFound() const {
  return m_autoZonesFound;
}

inline void output::OutputProcessingParams::setAutoZonesFound(bool autoZonesFound) {
  OutputProcessingParams::m_autoZonesFound = autoZonesFound;
}

inline bool OutputProcessingParams::isBlackOnWhiteSetManually() const {
  return m_blackOnWhiteSetManually;
}

inline void OutputProcessingParams::setBlackOnWhiteSetManually(bool blackOnWhiteSetManually) {
  OutputProcessingParams::m_blackOnWhiteSetManually = blackOnWhiteSetManually;
}

inline OutputProcessingParams::PolarityMode OutputProcessingParams::getPolarityMode() const {
  return m_polarityMode;
}

inline void OutputProcessingParams::setPolarityMode(PolarityMode polarityMode) {
  m_polarityMode = polarityMode;
  m_hasPolarityMode = true;
  m_blackOnWhiteSetManually = polarityMode != POLARITY_AUTO;
}

inline bool OutputProcessingParams::hasPolarityMode() const {
  return m_hasPolarityMode;
}
}  // namespace output
