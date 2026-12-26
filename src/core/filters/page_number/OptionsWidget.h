// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QRectF>
#include <QSize>
#include <QString>
#include <QTransform>
#include <QWidget>

#include <array>
#include <memory>
#include <set>
#include <vector>

#include "FilterOptionsWidget.h"
#include "PageId.h"
#include "PageSelectionAccessor.h"

class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTimer;
class ProjectPages;

namespace page_number {
class Settings;
class ElidedLabel;

class OptionsWidget : public FilterOptionsWidget {
  Q_OBJECT

 public:
  OptionsWidget(std::shared_ptr<Settings> settings,
                std::shared_ptr<ProjectPages> pages,
                const PageSelectionAccessor& pageSelectionAccessor);

  void preUpdateUI(const PageId& pageId);
  void postUpdateUI();
  void refreshPageNumberOcrModel();
  void setOutputDirectory(const QString& outputDirectory, const QString& projectDirectory);
  void setManualRecognitionActive(bool active);
  void setCurrentImageTransform(const QSize& originalImageSize,
                                const QTransform& imageToFiltered,
                                const QRectF& filteredBounds);
  QRectF region() const;
  void setRegionFromView(const QRectF& region);

 public slots:
  void recognizeCurrentPage();
  void saveCurrentPageRegion();

 signals:
  void regionsChanged();
  void resultChanged(const QRectF& bounds, const QString& number, bool manuallySet);
  void pageNumberOcrSettingsRequested();
  void saveRegionImagesRequested(const std::set<PageId>& pages, bool clearOutputDirectory);
  void pageNumberRecognitionRequested(const PageId& pageId);
  void pageNumberRecognitionCanceled();

 private:
  enum StatisticsCategory { Recognized, Manual, Unknown, Errors, Warnings, Missing, StatisticsCategoryCount };

  struct StatisticsPage {
    PageId id;
    std::size_t pageNumber;
    std::size_t missingNumberCount = 0;
  };

  void updateOcrIndicator();
  void updateRegionControls();
  void saveCurrentRegion();
  void saveRegion(const QRectF& region);
  void updateResultMessage();
  void showTemporaryResultMessage(const QString& message, const QString& toolTip);
  void updateSummary();
  void showStatisticsPages(const QString& category);
  void showRecognitionFeedback();
  void showApplyToDialog();
  void showRecognitionDialog();
  void showSaveDialog();
  void applyToPages(const std::set<PageId>& pages, bool applyRegion, bool applyNoNumber, bool applyValidNumber);
  void appliedTo(const std::set<PageId>& pages, bool applyRegion, bool applyNoNumber, bool applyValidNumber);
  void appliedToAllPages(const std::set<PageId>& pages, bool applyRegion, bool applyNoNumber, bool applyValidNumber);

  std::shared_ptr<Settings> m_settings;
  std::shared_ptr<ProjectPages> m_pages;
  PageSelectionAccessor m_pageSelectionAccessor;
  PageId m_pageId;
  QString m_regionOutputDirectoryDescription;
  QSize m_originalImageSize;
  QTransform m_imageToFiltered;
  QRectF m_filteredBounds;
  bool m_hasImageTransform = false;
  QCheckBox* m_autoRecognitionCheckBox;
  QLabel* m_processingIndicator;
  QLineEdit* m_filteredCharacters;
  QDoubleSpinBox* m_xSpin;
  QDoubleSpinBox* m_ySpin;
  QDoubleSpinBox* m_widthSpin;
  QDoubleSpinBox* m_heightSpin;
  QPushButton* m_applyToButton;
  QPushButton* m_changeOcrModelButton;
  ElidedLabel* m_engineMessage;
  QLabel* m_resultMessage;
  QTimer* m_resultMessageTimer;
  QLabel* m_warningMessage;
  QLabel* m_statisticsMessage;
  std::array<std::vector<StatisticsPage>, StatisticsCategoryCount> m_statisticsPages;
  QLineEdit* m_manualNumber;
  QCheckBox* m_validNumber;
  QCheckBox* m_sectionStart;
  QCheckBox* m_confirmNoNumber;
  QPushButton* m_recognizeButton;
  QPushButton* m_cancelRecognitionButton;
  QPushButton* m_saveRegionButton;
};

}  // namespace page_number
