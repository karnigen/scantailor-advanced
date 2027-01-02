// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#pragma once


#include <foundation/NonCopyable.h>

#include <QPointF>
#include <QProcessEnvironment>
#include <QSize>
#include <QSizeF>
#include <QString>
#include <QStringList>

#include "SettingsStore.h"

struct ExternalToolSettings {
  QString tesseract;
  QString tessdata;
  QString pdfImages;
  QString pdfToCairo;
  QString doctr;
  QString pero;
  QString peroConfig;
  QString peroDevice;
  QString chandraHost;
  QString chandraProject;

  QString tesseractExecutable() const;
  QString doctrExecutable() const;
  QString peroExecutable() const;
  QProcessEnvironment tesseractEnvironment() const;
  QProcessEnvironment pdfEnvironment() const;
};

class ApplicationSettings {
  DECLARE_NON_COPYABLE(ApplicationSettings)
 private:
  ApplicationSettings();

 public:
  static ApplicationSettings& getInstance();

  bool isOpenGlEnabled() const;

  void setOpenGlEnabled(bool enabled);

  QString getColorScheme() const;

  void setColorScheme(const QString& scheme);

  bool isAutoSaveProjectEnabled() const;

  void setAutoSaveProjectEnabled(bool enabled);

  bool isToolTipsEnabled() const;

  void setToolTipsEnabled(bool enabled);

  int getTiffBwCompression() const;

  void setTiffBwCompression(int compression);

  int getTiffColorCompression() const;

  void setTiffColorCompression(int compression);

  static const int DEFAULT_TIFF_BW_COMPRESSION;
  static const int DEFAULT_TIFF_COLOR_COMPRESSION;

  bool isBlackOnWhiteDetectionEnabled() const;

  void setBlackOnWhiteDetectionEnabled(bool enabled);

  bool isBlackOnWhiteDetectionOutputEnabled() const;

  void setBlackOnWhiteDetectionOutputEnabled(bool enabled);

  bool isHighlightDeviationEnabled() const;

  void setHighlightDeviationEnabled(bool enabled);

  double getDeskewDeviationCoef() const;

  void setDeskewDeviationCoef(double value);

  double getDeskewDeviationThreshold() const;

  void setDeskewDeviationThreshold(double value);

  double getSelectContentDeviationCoef() const;

  void setSelectContentDeviationCoef(double value);

  double getSelectContentDeviationThreshold() const;

  void setSelectContentDeviationThreshold(double value);

  double getMarginsDeviationCoef() const;

  void setMarginsDeviationCoef(double value);

  double getMarginsDeviationThreshold() const;

  void setMarginsDeviationThreshold(double value);

  QSize getThumbnailQuality() const;

  void setThumbnailQuality(const QSize& quality);

  QSizeF getMaxLogicalThumbnailSize() const;

  void setMaxLogicalThumbnailSize(const QSizeF& size);

  bool isSingleColumnThumbnailDisplayEnabled() const;

  void setSingleColumnThumbnailDisplayEnabled(bool enabled);

  QString getLanguage() const;

  void setLanguage(const QString& language);

  QString getPageNumberOcrModel() const;

  bool setPageNumberOcrModel(const QString& model);

  int getPageNumberOcrTimeoutSeconds() const;

  bool setPageNumberOcrTimeoutSeconds(int timeoutSeconds);

  bool isPageNumberOcrLocalOnly() const;

  bool setPageNumberOcrLocalOnly(bool enabled);

  QString getOllamaHost() const;

  bool setOllamaHost(const QString& host);

  int getOllamaPort() const;

  bool setOllamaPort(int port);

  QStringList getOllamaModels() const;

  void setOllamaModels(const QStringList& models);

  QStringList getOllamaLocalModels() const;

  void setOllamaLocalModels(const QStringList& models);

  ExternalToolSettings getExternalToolSettings() const;
  bool setExternalToolSettings(const ExternalToolSettings& tools);

  QString getUnits() const;

  void setUnits(const QString& units);

  QString getCurrentProfile() const;

  void setCurrentProfile(const QString& profile);

  bool isCancelingSelectionQuestionEnabled();

  void setCancelingSelectionQuestionEnabled(bool enabled);

  /** Default zone creation mode: 0=polygonal (Z), 1=lasso (X), 2=rectangular (C). Issue #15. */
  int getDefaultZoneCreationMode() const;

  void setDefaultZoneCreationMode(int mode);

  /** Show center guides in Output view. Issue #82. */
  bool isOutputShowGuidesEnabled() const;

  void setOutputShowGuidesEnabled(bool enabled);

  QPointF getDocumentOcrOutputTextOffsetRatio() const;

  void setDocumentOcrOutputTextOffsetRatio(const QPointF& offsetRatio);

  int getImageAllocationLimitMb() const;

  bool setImageAllocationLimitMb(int limitMb);

  int getProjectBackupCount() const;

  void setProjectBackupCount(int count);

 private:
  static inline QString getKey(const QString& keyName);

  static const bool DEFAULT_OPENGL_STATE;
  static const QString DEFAULT_COLOR_SCHEME;
  static const bool DEFAULT_AUTO_SAVE_PROJECT;
  static const bool DEFAULT_TOOL_TIPS_ENABLED;
  static const bool DEFAULT_BLACK_ON_WHITE_DETECTION;
  static const bool DEFAULT_BLACK_ON_WHITE_DETECTION_OUTPUT;
  static const bool DEFAULT_HIGHLIGHT_DEVIATION;
  static const double DEFAULT_DESKEW_DEVIATION_COEF;
  static const double DEFAULT_DESKEW_DEVIATION_THRESHOLD;
  static const double DEFAULT_SELECT_CONTENT_DEVIATION_COEF;
  static const double DEFAULT_SELECT_CONTENT_DEVIATION_THRESHOLD;
  static const double DEFAULT_MARGINS_DEVIATION_COEF;
  static const double DEFAULT_MARGINS_DEVIATION_THRESHOLD;
  static const QSize DEFAULT_THUMBNAIL_QUALITY;
  static const QSizeF DEFAULT_MAX_LOGICAL_THUMBNAIL_SIZE;
  static const bool DEFAULT_SINGLE_COLUMN_THUMBNAIL_DISPLAY;
  static const QString DEFAULT_LANGUAGE;
  static const QString DEFAULT_PAGE_NUMBER_OCR_MODEL;
  static const int DEFAULT_PAGE_NUMBER_OCR_TIMEOUT_SECONDS;
  static const bool DEFAULT_PAGE_NUMBER_OCR_LOCAL_ONLY;
  static const QString DEFAULT_OLLAMA_HOST;
  static const QString DEFAULT_UNITS;
  static const QString DEFAULT_PROFILE;
  static const bool DEFAULT_SHOW_CANCELING_SELECTION_QUESTION;

  static const QString ROOT_KEY;
  static const QString OPENGL_STATE_KEY;
  static const QString AUTO_SAVE_PROJECT_KEY;
  static const QString TOOL_TIPS_ENABLED_KEY;
  static const QString COLOR_SCHEME_KEY;
  static const QString TIFF_BW_COMPRESSION_KEY;
  static const QString TIFF_COLOR_COMPRESSION_KEY;
  static const QString BLACK_ON_WHITE_DETECTION_KEY;
  static const QString BLACK_ON_WHITE_DETECTION_OUTPUT_KEY;
  static const QString HIGHLIGHT_DEVIATION_KEY;
  static const QString DESKEW_DEVIATION_COEF_KEY;
  static const QString DESKEW_DEVIATION_THRESHOLD_KEY;
  static const QString SELECT_CONTENT_DEVIATION_COEF_KEY;
  static const QString SELECT_CONTENT_DEVIATION_THRESHOLD_KEY;
  static const QString MARGINS_DEVIATION_COEF_KEY;
  static const QString MARGINS_DEVIATION_THRESHOLD_KEY;
  static const QString THUMBNAIL_QUALITY_KEY;
  static const QString MAX_LOGICAL_THUMBNAIL_SIZE_KEY;
  static const QString SINGLE_COLUMN_THUMBNAIL_DISPLAY_KEY;
  static const QString LANGUAGE_KEY;
  static const QString PAGE_NUMBER_OCR_MODEL_KEY;
  static const QString PAGE_NUMBER_OCR_TIMEOUT_SECONDS_KEY;
  static const QString PAGE_NUMBER_OCR_LOCAL_ONLY_KEY;
  static const QString OLLAMA_HOST_KEY;
  static const QString OLLAMA_PORT_KEY;
  static const QString OLLAMA_MODELS_KEY;
  static const QString OLLAMA_LOCAL_MODELS_KEY;
  static const QString UNITS_KEY;
  static const QString CURRENT_PROFILE_KEY;
  static const QString SHOW_CANCELING_SELECTION_QUESTION_KEY;
  static const QString DEFAULT_ZONE_CREATION_MODE_KEY;
  static const QString OUTPUT_SHOW_GUIDES_KEY;
  static const QString DOCUMENT_OCR_OUTPUT_TEXT_OFFSET_RATIO_X_KEY;
  static const QString DOCUMENT_OCR_OUTPUT_TEXT_OFFSET_RATIO_Y_KEY;
  static const QString IMAGE_ALLOCATION_LIMIT_MB_KEY;
  static const QString PROJECT_BACKUP_COUNT_KEY;

  static const int DEFAULT_ZONE_CREATION_MODE;  // 0 = polygonal
  static const bool DEFAULT_OUTPUT_SHOW_GUIDES;
  static const int DEFAULT_PROJECT_BACKUP_COUNT;

  SettingsStore m_settings;
};
