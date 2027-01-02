// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "ApplicationSettings.h"

#include <tiff.h>
#include "ImageAllocationLimit.h"

#include <QDebug>
#include <QLocale>
#include <QRegularExpression>

#include <cmath>

const bool ApplicationSettings::DEFAULT_OPENGL_STATE = false;
const QString ApplicationSettings::DEFAULT_COLOR_SCHEME = "dark";
const bool ApplicationSettings::DEFAULT_AUTO_SAVE_PROJECT = false;
const bool ApplicationSettings::DEFAULT_TOOL_TIPS_ENABLED = true;
const int ApplicationSettings::DEFAULT_TIFF_BW_COMPRESSION = COMPRESSION_CCITTFAX4;
const int ApplicationSettings::DEFAULT_TIFF_COLOR_COMPRESSION = COMPRESSION_LZW;
const bool ApplicationSettings::DEFAULT_BLACK_ON_WHITE_DETECTION = true;
const bool ApplicationSettings::DEFAULT_BLACK_ON_WHITE_DETECTION_OUTPUT = true;
const bool ApplicationSettings::DEFAULT_HIGHLIGHT_DEVIATION = true;
const double ApplicationSettings::DEFAULT_DESKEW_DEVIATION_COEF = 1.5;
const double ApplicationSettings::DEFAULT_DESKEW_DEVIATION_THRESHOLD = 1.0;
const double ApplicationSettings::DEFAULT_SELECT_CONTENT_DEVIATION_COEF = 0.35;
const double ApplicationSettings::DEFAULT_SELECT_CONTENT_DEVIATION_THRESHOLD = 1.0;
const double ApplicationSettings::DEFAULT_MARGINS_DEVIATION_COEF = 0.35;
const double ApplicationSettings::DEFAULT_MARGINS_DEVIATION_THRESHOLD = 1.0;
const QSize ApplicationSettings::DEFAULT_THUMBNAIL_QUALITY = QSize(200, 200);
const QSizeF ApplicationSettings::DEFAULT_MAX_LOGICAL_THUMBNAIL_SIZE = QSizeF(250, 160);
const bool ApplicationSettings::DEFAULT_SINGLE_COLUMN_THUMBNAIL_DISPLAY = false;
const QString ApplicationSettings::DEFAULT_LANGUAGE = QLocale::system().name();
const QString ApplicationSettings::DEFAULT_PAGE_NUMBER_OCR_MODEL = "hf.co/michalland/OvisOCR3-GGUF:Q8_0";
const int ApplicationSettings::DEFAULT_PAGE_NUMBER_OCR_TIMEOUT_SECONDS = 20;
const bool ApplicationSettings::DEFAULT_PAGE_NUMBER_OCR_LOCAL_ONLY = false;
const QString ApplicationSettings::DEFAULT_OLLAMA_HOST = "127.0.0.1";
const QString ApplicationSettings::DEFAULT_UNITS = "mm";
const QString ApplicationSettings::DEFAULT_PROFILE = "Default";
const bool ApplicationSettings::DEFAULT_SHOW_CANCELING_SELECTION_QUESTION = true;

const QString ApplicationSettings::ROOT_KEY = "settings";
const QString ApplicationSettings::OPENGL_STATE_KEY = "enable_opengl";
const QString ApplicationSettings::AUTO_SAVE_PROJECT_KEY = "auto_save_project";
const QString ApplicationSettings::TOOL_TIPS_ENABLED_KEY = "tooltips_enabled";
const QString ApplicationSettings::COLOR_SCHEME_KEY = "color_scheme";
const QString ApplicationSettings::TIFF_BW_COMPRESSION_KEY = "bw_compression";
const QString ApplicationSettings::TIFF_COLOR_COMPRESSION_KEY = "color_compression";
const QString ApplicationSettings::BLACK_ON_WHITE_DETECTION_KEY = "black_on_white_detection";
const QString ApplicationSettings::BLACK_ON_WHITE_DETECTION_OUTPUT_KEY = "black_on_white_detection_at_output";
const QString ApplicationSettings::HIGHLIGHT_DEVIATION_KEY = "highlight_deviation";
const QString ApplicationSettings::DESKEW_DEVIATION_COEF_KEY = "deskew_deviation_coef";
const QString ApplicationSettings::DESKEW_DEVIATION_THRESHOLD_KEY = "deskew_deviation_threshold";
const QString ApplicationSettings::SELECT_CONTENT_DEVIATION_COEF_KEY = "select_content_deviation_coef";
const QString ApplicationSettings::SELECT_CONTENT_DEVIATION_THRESHOLD_KEY = "select_content_deviation_threshold";
const QString ApplicationSettings::MARGINS_DEVIATION_COEF_KEY = "margins_deviation_coef";
const QString ApplicationSettings::MARGINS_DEVIATION_THRESHOLD_KEY = "margins_deviation_threshold";
const QString ApplicationSettings::THUMBNAIL_QUALITY_KEY = "thumbnail_quality";
const QString ApplicationSettings::MAX_LOGICAL_THUMBNAIL_SIZE_KEY = "max_logical_thumb_size";
const QString ApplicationSettings::SINGLE_COLUMN_THUMBNAIL_DISPLAY_KEY = "single_column_thumbnail_display";
const QString ApplicationSettings::LANGUAGE_KEY = "language";
const QString ApplicationSettings::PAGE_NUMBER_OCR_MODEL_KEY = "page_number_ocr_model";
const QString ApplicationSettings::PAGE_NUMBER_OCR_TIMEOUT_SECONDS_KEY = "page_number_ocr_timeout_seconds";
const QString ApplicationSettings::PAGE_NUMBER_OCR_LOCAL_ONLY_KEY = "page_number_ocr_local_only";
const QString ApplicationSettings::OLLAMA_HOST_KEY = "ollama_host";
const QString ApplicationSettings::OLLAMA_PORT_KEY = "ollama_port";
const QString ApplicationSettings::OLLAMA_MODELS_KEY = "ollama_models";
const QString ApplicationSettings::OLLAMA_LOCAL_MODELS_KEY = "ollama_local_models";
const QString ApplicationSettings::UNITS_KEY = "units";
const QString ApplicationSettings::CURRENT_PROFILE_KEY = "current_profile";
const QString ApplicationSettings::SHOW_CANCELING_SELECTION_QUESTION_KEY = "selection_canceling_question";
const QString ApplicationSettings::DEFAULT_ZONE_CREATION_MODE_KEY = "default_zone_creation_mode";
const QString ApplicationSettings::OUTPUT_SHOW_GUIDES_KEY = "output_show_guides";
const QString ApplicationSettings::DOCUMENT_OCR_OUTPUT_TEXT_OFFSET_RATIO_X_KEY
    = "document_ocr_output_text_offset_ratio_x";
const QString ApplicationSettings::DOCUMENT_OCR_OUTPUT_TEXT_OFFSET_RATIO_Y_KEY
    = "document_ocr_output_text_offset_ratio_y";
const QString ApplicationSettings::IMAGE_ALLOCATION_LIMIT_MB_KEY = "image_allocation_limit_mb";
const QString ApplicationSettings::PROJECT_BACKUP_COUNT_KEY = "project_backup_count";
const int ApplicationSettings::DEFAULT_ZONE_CREATION_MODE = 0;  // POLYGONAL
const bool ApplicationSettings::DEFAULT_OUTPUT_SHOW_GUIDES = false;
const int ApplicationSettings::DEFAULT_PROJECT_BACKUP_COUNT = 10;

QString ApplicationSettings::getKey(const QString& keyName) {
  return ApplicationSettings::ROOT_KEY + '/' + keyName;
}

ApplicationSettings::ApplicationSettings() = default;

ApplicationSettings& ApplicationSettings::getInstance() {
  static ApplicationSettings instance;
  return instance;
}

QString ExternalToolSettings::tesseractExecutable() const {
  return tesseract.isEmpty() ? QStringLiteral("tesseract") : tesseract;
}

QString ExternalToolSettings::doctrExecutable() const {
  return doctr.isEmpty() ? QStringLiteral("doctr") : doctr;
}

QString ExternalToolSettings::peroExecutable() const {
  return pero;
}

QProcessEnvironment ExternalToolSettings::tesseractEnvironment() const {
  QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
  if (!tessdata.isEmpty()) {
    environment.insert(QStringLiteral("TESSDATA_PREFIX"), tessdata);
  }
  return environment;
}

QProcessEnvironment ExternalToolSettings::pdfEnvironment() const {
  QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
  if (!pdfImages.isEmpty()) {
    environment.insert(QStringLiteral("PDFIMAGES"), pdfImages);
  }
  if (!pdfToCairo.isEmpty()) {
    environment.insert(QStringLiteral("PDFTOCAIRO"), pdfToCairo);
  }
  return environment;
}

ExternalToolSettings ApplicationSettings::getExternalToolSettings() const {
  SettingsStore settings;
  ExternalToolSettings tools{settings.stringValue(getKey("tesseract_executable")),
                             settings.stringValue(getKey("tesseract_data_directory")),
                             settings.stringValue(getKey("pdfimages_executable")),
                             settings.stringValue(getKey("pdftocairo_executable")),
                             settings.stringValue(getKey("doctr_executable")),
                             settings.stringValue(getKey("pero_executable")),
                             settings.stringValue(getKey("pero_config")),
                             settings.stringValue(getKey("pero_device"), QStringLiteral("cpu")),
                             settings.stringValue(getKey("chandra_host")),
                             settings.stringValue(getKey("chandra_project"))};
  if (settings.hasError()) {
    qWarning() << "Unable to read external tool settings.";
  }
  return tools;
}

bool ApplicationSettings::setExternalToolSettings(const ExternalToolSettings& tools) {
  SettingsStore settings;
  settings.setValue(getKey("tesseract_executable"), tools.tesseract.trimmed());
  settings.setValue(getKey("tesseract_data_directory"), tools.tessdata.trimmed());
  settings.setValue(getKey("pdfimages_executable"), tools.pdfImages.trimmed());
  settings.setValue(getKey("pdftocairo_executable"), tools.pdfToCairo.trimmed());
  settings.setValue(getKey("doctr_executable"), tools.doctr.trimmed());
  settings.setValue(getKey("pero_executable"), tools.pero.trimmed());
  settings.setValue(getKey("pero_config"), tools.peroConfig.trimmed());
  settings.setValue(getKey("pero_device"),
                    tools.peroDevice == QStringLiteral("gpu") ? QStringLiteral("gpu") : QStringLiteral("cpu"));
  settings.setValue(getKey("chandra_host"), tools.chandraHost.trimmed());
  settings.setValue(getKey("chandra_project"), tools.chandraProject.trimmed());
  settings.sync();
  if (settings.hasError()) {
    qWarning() << "Unable to save external tool settings.";
    return false;
  }
  return true;
}

bool ApplicationSettings::isOpenGlEnabled() const {
  return m_settings.boolValue(getKey(OPENGL_STATE_KEY), DEFAULT_OPENGL_STATE);
}

void ApplicationSettings::setOpenGlEnabled(bool enabled) {
  m_settings.setValue(getKey(OPENGL_STATE_KEY), enabled);
}

QString ApplicationSettings::getColorScheme() const {
  return m_settings.stringValue(getKey(COLOR_SCHEME_KEY), DEFAULT_COLOR_SCHEME);
}

void ApplicationSettings::setColorScheme(const QString& scheme) {
  m_settings.setValue(getKey(COLOR_SCHEME_KEY), scheme);
}

bool ApplicationSettings::isAutoSaveProjectEnabled() const {
  return m_settings.boolValue(getKey(AUTO_SAVE_PROJECT_KEY), DEFAULT_AUTO_SAVE_PROJECT);
}

void ApplicationSettings::setAutoSaveProjectEnabled(bool enabled) {
  m_settings.setValue(getKey(AUTO_SAVE_PROJECT_KEY), enabled);
}

bool ApplicationSettings::isToolTipsEnabled() const {
  return m_settings.boolValue(getKey(TOOL_TIPS_ENABLED_KEY), DEFAULT_TOOL_TIPS_ENABLED);
}

void ApplicationSettings::setToolTipsEnabled(bool enabled) {
  m_settings.setValue(getKey(TOOL_TIPS_ENABLED_KEY), enabled);
}

int ApplicationSettings::getTiffBwCompression() const {
  return m_settings.intValue(getKey(TIFF_BW_COMPRESSION_KEY), DEFAULT_TIFF_BW_COMPRESSION);
}

void ApplicationSettings::setTiffBwCompression(int compression) {
  m_settings.setValue(getKey(TIFF_BW_COMPRESSION_KEY), compression);
}

int ApplicationSettings::getTiffColorCompression() const {
  return m_settings.intValue(getKey(TIFF_COLOR_COMPRESSION_KEY), DEFAULT_TIFF_COLOR_COMPRESSION);
}

void ApplicationSettings::setTiffColorCompression(int compression) {
  m_settings.setValue(getKey(TIFF_COLOR_COMPRESSION_KEY), compression);
}

bool ApplicationSettings::isBlackOnWhiteDetectionEnabled() const {
  return m_settings.boolValue(getKey(BLACK_ON_WHITE_DETECTION_KEY), DEFAULT_BLACK_ON_WHITE_DETECTION);
}

void ApplicationSettings::setBlackOnWhiteDetectionEnabled(bool enabled) {
  m_settings.setValue(getKey(BLACK_ON_WHITE_DETECTION_KEY), enabled);
}

bool ApplicationSettings::isBlackOnWhiteDetectionOutputEnabled() const {
  return m_settings.boolValue(getKey(BLACK_ON_WHITE_DETECTION_OUTPUT_KEY), DEFAULT_BLACK_ON_WHITE_DETECTION_OUTPUT);
}

void ApplicationSettings::setBlackOnWhiteDetectionOutputEnabled(bool enabled) {
  m_settings.setValue(getKey(BLACK_ON_WHITE_DETECTION_OUTPUT_KEY), enabled);
}

bool ApplicationSettings::isHighlightDeviationEnabled() const {
  return m_settings.boolValue(getKey(HIGHLIGHT_DEVIATION_KEY), DEFAULT_HIGHLIGHT_DEVIATION);
}

void ApplicationSettings::setHighlightDeviationEnabled(bool enabled) {
  m_settings.setValue(getKey(HIGHLIGHT_DEVIATION_KEY), enabled);
}

double ApplicationSettings::getDeskewDeviationCoef() const {
  return m_settings.doubleValue(getKey(DESKEW_DEVIATION_COEF_KEY), DEFAULT_DESKEW_DEVIATION_COEF);
}

void ApplicationSettings::setDeskewDeviationCoef(double value) {
  m_settings.setValue(getKey(DESKEW_DEVIATION_COEF_KEY), value);
}

double ApplicationSettings::getDeskewDeviationThreshold() const {
  return m_settings.doubleValue(getKey(DESKEW_DEVIATION_THRESHOLD_KEY), DEFAULT_DESKEW_DEVIATION_THRESHOLD);
}

void ApplicationSettings::setDeskewDeviationThreshold(double value) {
  m_settings.setValue(getKey(DESKEW_DEVIATION_THRESHOLD_KEY), value);
}

double ApplicationSettings::getSelectContentDeviationCoef() const {
  return m_settings.doubleValue(getKey(SELECT_CONTENT_DEVIATION_COEF_KEY), DEFAULT_SELECT_CONTENT_DEVIATION_COEF);
}

void ApplicationSettings::setSelectContentDeviationCoef(double value) {
  m_settings.setValue(getKey(SELECT_CONTENT_DEVIATION_COEF_KEY), value);
}

double ApplicationSettings::getSelectContentDeviationThreshold() const {
  return m_settings.doubleValue(getKey(SELECT_CONTENT_DEVIATION_THRESHOLD_KEY),
                                DEFAULT_SELECT_CONTENT_DEVIATION_THRESHOLD);
}

void ApplicationSettings::setSelectContentDeviationThreshold(double value) {
  m_settings.setValue(getKey(SELECT_CONTENT_DEVIATION_THRESHOLD_KEY), value);
}

double ApplicationSettings::getMarginsDeviationCoef() const {
  return m_settings.doubleValue(getKey(MARGINS_DEVIATION_COEF_KEY), DEFAULT_MARGINS_DEVIATION_COEF);
}

void ApplicationSettings::setMarginsDeviationCoef(double value) {
  m_settings.setValue(getKey(MARGINS_DEVIATION_COEF_KEY), value);
}

double ApplicationSettings::getMarginsDeviationThreshold() const {
  return m_settings.doubleValue(getKey(MARGINS_DEVIATION_THRESHOLD_KEY), DEFAULT_MARGINS_DEVIATION_THRESHOLD);
}

void ApplicationSettings::setMarginsDeviationThreshold(double value) {
  m_settings.setValue(getKey(MARGINS_DEVIATION_THRESHOLD_KEY), value);
}

QSize ApplicationSettings::getThumbnailQuality() const {
  return m_settings.sizeValue(getKey(THUMBNAIL_QUALITY_KEY), DEFAULT_THUMBNAIL_QUALITY);
}

void ApplicationSettings::setThumbnailQuality(const QSize& quality) {
  m_settings.setValue(getKey(THUMBNAIL_QUALITY_KEY), quality);
}

QSizeF ApplicationSettings::getMaxLogicalThumbnailSize() const {
  return m_settings.sizeFValue(getKey(MAX_LOGICAL_THUMBNAIL_SIZE_KEY), DEFAULT_MAX_LOGICAL_THUMBNAIL_SIZE);
}

void ApplicationSettings::setMaxLogicalThumbnailSize(const QSizeF& size) {
  m_settings.setValue(getKey(MAX_LOGICAL_THUMBNAIL_SIZE_KEY), size);
}

bool ApplicationSettings::isSingleColumnThumbnailDisplayEnabled() const {
  return m_settings.boolValue(getKey(SINGLE_COLUMN_THUMBNAIL_DISPLAY_KEY), DEFAULT_SINGLE_COLUMN_THUMBNAIL_DISPLAY);
}

void ApplicationSettings::setSingleColumnThumbnailDisplayEnabled(bool enabled) {
  m_settings.setValue(getKey(SINGLE_COLUMN_THUMBNAIL_DISPLAY_KEY), enabled);
}

QString ApplicationSettings::getLanguage() const {
  return m_settings.stringValue(getKey(LANGUAGE_KEY), DEFAULT_LANGUAGE);
}

void ApplicationSettings::setLanguage(const QString& language) {
  m_settings.setValue(getKey(LANGUAGE_KEY), language);
}

QString ApplicationSettings::getPageNumberOcrModel() const {
  const QString model = m_settings.stringValue(getKey(PAGE_NUMBER_OCR_MODEL_KEY), DEFAULT_PAGE_NUMBER_OCR_MODEL);
  static const QRegularExpression modelPattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._:/-]{0,255}$"));
  return modelPattern.match(model).hasMatch() ? model : DEFAULT_PAGE_NUMBER_OCR_MODEL;
}

bool ApplicationSettings::setPageNumberOcrModel(const QString& model) {
  static const QRegularExpression modelPattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._:/-]{0,255}$"));
  const QString normalizedModel = model.trimmed();
  if (!modelPattern.match(normalizedModel).hasMatch()) {
    return false;
  }
  m_settings.setValue(getKey(PAGE_NUMBER_OCR_MODEL_KEY), normalizedModel);
  return true;
}

int ApplicationSettings::getPageNumberOcrTimeoutSeconds() const {
  const int timeoutSeconds
      = m_settings.intValue(getKey(PAGE_NUMBER_OCR_TIMEOUT_SECONDS_KEY), DEFAULT_PAGE_NUMBER_OCR_TIMEOUT_SECONDS);
  return timeoutSeconds >= 1 && timeoutSeconds <= 300 ? timeoutSeconds : DEFAULT_PAGE_NUMBER_OCR_TIMEOUT_SECONDS;
}

bool ApplicationSettings::setPageNumberOcrTimeoutSeconds(const int timeoutSeconds) {
  if (timeoutSeconds < 1 || timeoutSeconds > 300) {
    return false;
  }
  m_settings.setValue(getKey(PAGE_NUMBER_OCR_TIMEOUT_SECONDS_KEY), timeoutSeconds);
  return true;
}

bool ApplicationSettings::isPageNumberOcrLocalOnly() const {
  return m_settings.boolValue(getKey(PAGE_NUMBER_OCR_LOCAL_ONLY_KEY), DEFAULT_PAGE_NUMBER_OCR_LOCAL_ONLY);
}

bool ApplicationSettings::setPageNumberOcrLocalOnly(const bool enabled) {
  SettingsStore settings;
  settings.setValue(getKey(PAGE_NUMBER_OCR_LOCAL_ONLY_KEY), enabled);
  if (settings.hasError()) {
    qWarning() << "Unable to save page number OCR model filter.";
    return false;
  }
  return true;
}

QString ApplicationSettings::getOllamaHost() const {
  const QString host = m_settings.stringValue(getKey(OLLAMA_HOST_KEY), DEFAULT_OLLAMA_HOST);
  static const QRegularExpression hostPattern(QStringLiteral("^[A-Za-z0-9._:-]+$"));
  return hostPattern.match(host).hasMatch() ? host : DEFAULT_OLLAMA_HOST;
}

bool ApplicationSettings::setOllamaHost(const QString& host) {
  const QString normalizedHost = host.trimmed();
  static const QRegularExpression hostPattern(QStringLiteral("^[A-Za-z0-9._:-]+$"));
  if (!hostPattern.match(normalizedHost).hasMatch()) {
    return false;
  }
  m_settings.setValue(getKey(OLLAMA_HOST_KEY), normalizedHost);
  return true;
}

int ApplicationSettings::getOllamaPort() const {
  const int port = m_settings.intValue(getKey(OLLAMA_PORT_KEY), 11434);
  return port >= 1 && port <= 65535 ? port : 11434;
}

bool ApplicationSettings::setOllamaPort(const int port) {
  if (port < 1 || port > 65535) {
    return false;
  }
  m_settings.setValue(getKey(OLLAMA_PORT_KEY), port);
  return true;
}

QStringList ApplicationSettings::getOllamaModels() const {
  QStringList models;
  static const QRegularExpression modelPattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._:/-]{0,255}$"));
  for (const QString& model : m_settings.stringList(getKey(OLLAMA_MODELS_KEY))) {
    if (modelPattern.match(model).hasMatch() && !models.contains(model)) {
      models.push_back(model);
    }
  }
  return models;
}

void ApplicationSettings::setOllamaModels(const QStringList& models) {
  QStringList validModels;
  static const QRegularExpression modelPattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._:/-]{0,255}$"));
  for (const QString& model : models) {
    if (modelPattern.match(model).hasMatch() && !validModels.contains(model)) {
      validModels.push_back(model);
    }
  }
  m_settings.setStringList(getKey(OLLAMA_MODELS_KEY), validModels);
}

QStringList ApplicationSettings::getOllamaLocalModels() const {
  QStringList models;
  static const QRegularExpression modelPattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._:/-]{0,255}$"));
  for (const QString& model : m_settings.stringList(getKey(OLLAMA_LOCAL_MODELS_KEY))) {
    if (modelPattern.match(model).hasMatch() && !models.contains(model)) {
      models.push_back(model);
    }
  }
  return models;
}

void ApplicationSettings::setOllamaLocalModels(const QStringList& models) {
  QStringList validModels;
  static const QRegularExpression modelPattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._:/-]{0,255}$"));
  for (const QString& model : models) {
    if (modelPattern.match(model).hasMatch() && !validModels.contains(model)) {
      validModels.push_back(model);
    }
  }
  m_settings.setStringList(getKey(OLLAMA_LOCAL_MODELS_KEY), validModels);
}

QString ApplicationSettings::getUnits() const {
  return m_settings.stringValue(getKey(UNITS_KEY), DEFAULT_UNITS);
}

void ApplicationSettings::setUnits(const QString& units) {
  m_settings.setValue(getKey(UNITS_KEY), units);
}

QString ApplicationSettings::getCurrentProfile() const {
  return m_settings.stringValue(getKey(CURRENT_PROFILE_KEY), DEFAULT_PROFILE);
}

void ApplicationSettings::setCurrentProfile(const QString& profile) {
  m_settings.setValue(getKey(CURRENT_PROFILE_KEY), profile);
}

bool ApplicationSettings::isCancelingSelectionQuestionEnabled() {
  return m_settings.boolValue(getKey(SHOW_CANCELING_SELECTION_QUESTION_KEY), DEFAULT_SHOW_CANCELING_SELECTION_QUESTION);
}

void ApplicationSettings::setCancelingSelectionQuestionEnabled(bool enabled) {
  m_settings.setValue(getKey(SHOW_CANCELING_SELECTION_QUESTION_KEY), enabled);
}

int ApplicationSettings::getDefaultZoneCreationMode() const {
  const int v = m_settings.intValue(getKey(DEFAULT_ZONE_CREATION_MODE_KEY), DEFAULT_ZONE_CREATION_MODE);
  return (v >= 0 && v <= 2) ? v : DEFAULT_ZONE_CREATION_MODE;
}

void ApplicationSettings::setDefaultZoneCreationMode(const int mode) {
  if (mode >= 0 && mode <= 2) {
    m_settings.setValue(getKey(DEFAULT_ZONE_CREATION_MODE_KEY), mode);
  }
}

bool ApplicationSettings::isOutputShowGuidesEnabled() const {
  return m_settings.boolValue(getKey(OUTPUT_SHOW_GUIDES_KEY), DEFAULT_OUTPUT_SHOW_GUIDES);
}

void ApplicationSettings::setOutputShowGuidesEnabled(bool enabled) {
  m_settings.setValue(getKey(OUTPUT_SHOW_GUIDES_KEY), enabled);
}

QPointF ApplicationSettings::getDocumentOcrOutputTextOffsetRatio() const {
  const double x = m_settings.doubleValue(getKey(DOCUMENT_OCR_OUTPUT_TEXT_OFFSET_RATIO_X_KEY), 0.0);
  const double y = m_settings.doubleValue(getKey(DOCUMENT_OCR_OUTPUT_TEXT_OFFSET_RATIO_Y_KEY), 0.0);
  if (!std::isfinite(x) || !std::isfinite(y)) {
    qWarning() << "Invalid saved document OCR text offset; using zero.";
    return {};
  }
  return QPointF(x, y);
}

void ApplicationSettings::setDocumentOcrOutputTextOffsetRatio(const QPointF& offsetRatio) {
  if (!std::isfinite(offsetRatio.x()) || !std::isfinite(offsetRatio.y())) {
    qWarning() << "Ignoring non-finite document OCR text offset.";
    return;
  }
  m_settings.setValue(getKey(DOCUMENT_OCR_OUTPUT_TEXT_OFFSET_RATIO_X_KEY), offsetRatio.x());
  m_settings.setValue(getKey(DOCUMENT_OCR_OUTPUT_TEXT_OFFSET_RATIO_Y_KEY), offsetRatio.y());
}

int ApplicationSettings::getImageAllocationLimitMb() const {
  SettingsStore settings;
  bool valueOk = false;
  const int limitMb = settings.intValue(getKey(IMAGE_ALLOCATION_LIMIT_MB_KEY), 0, &valueOk);
  if (settings.hasError()) {
    qWarning() << "Unable to read the saved image allocation limit; using Qt's default.";
    return 0;
  }
  if (!valueOk || limitMb < 0 || limitMb > image_allocation_limit::kMaxLimitMb) {
    if (settings.contains(getKey(IMAGE_ALLOCATION_LIMIT_MB_KEY))) {
      qWarning() << "Invalid saved image allocation limit; using Qt's default.";
    }
    return 0;
  }
  return limitMb;
}

bool ApplicationSettings::setImageAllocationLimitMb(int limitMb) {
  if (limitMb < 0 || limitMb > image_allocation_limit::kMaxLimitMb) {
    qWarning() << "Ignoring invalid image allocation limit:" << limitMb;
    return false;
  }
  SettingsStore settings;
  settings.setValue(getKey(IMAGE_ALLOCATION_LIMIT_MB_KEY), limitMb);
  settings.sync();
  if (settings.hasError()) {
    qWarning() << "Unable to save the image allocation limit.";
    return false;
  }
  return true;
}

int ApplicationSettings::getProjectBackupCount() const {
  const int count = m_settings.intValue(getKey(PROJECT_BACKUP_COUNT_KEY), DEFAULT_PROJECT_BACKUP_COUNT);
  return qBound(0, count, 100);
}

void ApplicationSettings::setProjectBackupCount(int count) {
  if (count < 0 || count > 100) {
    qWarning() << "Ignoring invalid project backup count:" << count;
    return;
  }
  m_settings.setValue(getKey(PROJECT_BACKUP_COUNT_KEY), count);
}
