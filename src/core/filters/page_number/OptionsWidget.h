// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QRectF>
#include <QString>
#include <QWidget>

#include <memory>
#include <vector>

#include "FilterOptionsWidget.h"
#include "PageId.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class ProjectPages;

namespace page_number {
class Settings;

class OptionsWidget : public FilterOptionsWidget {
  Q_OBJECT

 public:
  OptionsWidget(std::shared_ptr<Settings> settings, std::shared_ptr<ProjectPages> pages);

  void preUpdateUI(const PageId& pageId);
  void postUpdateUI();
  std::vector<QRectF> regions() const;

 signals:
  void regionsChanged();

 private:
  void populateRegions(int selectedRow);
  void updateRegionControls();
  void saveCurrentRegion();
  void updateResultMessage();
  void addRegion();
  void removeRegion();
  void updateSummary();
  void retryRecognition();

  std::shared_ptr<Settings> m_settings;
  std::shared_ptr<ProjectPages> m_pages;
  PageId m_pageId;
  QString m_languageDiscoveryError;
  QComboBox* m_languageCombo;
  QListWidget* m_regionList;
  QDoubleSpinBox* m_xSpin;
  QDoubleSpinBox* m_ySpin;
  QDoubleSpinBox* m_widthSpin;
  QDoubleSpinBox* m_heightSpin;
  QPushButton* m_addRegionButton;
  QPushButton* m_removeRegionButton;
  QLabel* m_engineMessage;
  QLabel* m_resultMessage;
  QLabel* m_warningMessage;
  QLineEdit* m_manualNumber;
  QCheckBox* m_sectionStart;
  QCheckBox* m_confirmNoNumber;
  QPushButton* m_retryButton;
};

}  // namespace page_number
