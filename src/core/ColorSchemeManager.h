// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <foundation/NonCopyable.h>

#include <QBrush>
#include <QColor>
#include <QPalette>
#include <QString>
#include <memory>

#include "ColorScheme.h"

class ColorSchemeManager {
  DECLARE_NON_COPYABLE(ColorSchemeManager)
 private:
  ColorSchemeManager();

 public:
  static ColorSchemeManager& instance();

  void setColorScheme(const ColorScheme& colorScheme);
  void setColorScheme(const QString& name);

  QBrush getColorParam(const QString& colorParam, const QBrush& defaultBrush) const;

  QColor getColorParam(const QString& colorParam, const QColor& defaultColor) const;

 private:
  std::unique_ptr<ColorScheme::ColorParams> m_colorParams;
  QString m_nativeStyleName;
  QPalette m_nativePalette;
  QString m_nativeStyleSheet;
};
