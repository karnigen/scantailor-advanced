// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "ColorSchemeManager.h"

#include <QApplication>
#include <QStyle>
#include <QStyleFactory>

#include "ColorSchemeFactory.h"

ColorSchemeManager::ColorSchemeManager() {
  m_nativeStyleName = qApp->style()->objectName();
  m_nativePalette = qApp->palette();
  m_nativeStyleSheet = qApp->styleSheet();
}

ColorSchemeManager& ColorSchemeManager::instance() {
  static ColorSchemeManager instance;
  return instance;
}

void ColorSchemeManager::setColorScheme(const ColorScheme& colorScheme) {
  if (QStyle* style = colorScheme.getStyle()) {
    qApp->setStyle(style);
  } else if (QStyle* nativeStyle = QStyleFactory::create(m_nativeStyleName)) {
    qApp->setStyle(nativeStyle);
  }
  if (const QPalette* palette = colorScheme.getPalette()) {
    qApp->setPalette(*palette);
  } else {
    qApp->setPalette(m_nativePalette);
  }
  if (const QString* styleSheet = colorScheme.getStyleSheet()) {
    qApp->setStyleSheet(*styleSheet);
  } else {
    qApp->setStyleSheet(m_nativeStyleSheet);
  }
  if (const ColorScheme::ColorParams* colorParams = colorScheme.getColorParams()) {
    m_colorParams = std::make_unique<ColorScheme::ColorParams>(*colorParams);
  }
}

void ColorSchemeManager::setColorScheme(const QString& name) {
  const auto colorScheme = ColorSchemeFactory().create(name);
  setColorScheme(*colorScheme);
}

QBrush ColorSchemeManager::getColorParam(const QString& colorParam, const QBrush& defaultBrush) const {
  if (!m_colorParams) {
    return defaultBrush;
  }

  const auto it = m_colorParams->find(colorParam);
  if (it != m_colorParams->end()) {
    return QBrush(it->second, defaultBrush.style());
  } else {
    return defaultBrush;
  }
}

QColor ColorSchemeManager::getColorParam(const QString& colorParam, const QColor& defaultColor) const {
  if (!m_colorParams) {
    return defaultColor;
  }

  const auto it = m_colorParams->find(colorParam);
  if (it != m_colorParams->end()) {
    return it->second;
  } else {
    return defaultColor;
  }
}
