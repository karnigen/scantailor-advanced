// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "SettingsDialog.h"

#include <core/ApplicationSettings.h>
#include <core/ImageAllocationLimit.h>
#include <core/SettingsStore.h>
#include <tiff.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSignalBlocker>
#include <QStyle>
#include <QTransform>
#include <QUrl>
#include <QtCore/QDir>
#include <QtWidgets/QMessageBox>
#include <cmath>

#include "Application.h"
#include "CompletionSound.h"
#include "OpenGLSupport.h"

SettingsDialog::SettingsDialog(QWidget* parent) : QDialog(parent) {
  ui.setupUi(this);
  m_ollamaNetworkManager = new QNetworkAccessManager(this);

  ApplicationSettings& settings = ApplicationSettings::getInstance();

  if (!OpenGLSupport::supported()) {
    ui.enableOpenglCb->setChecked(false);
    ui.enableOpenglCb->setEnabled(false);
    ui.openglDeviceLabel->setEnabled(false);
    ui.openglDeviceLabel->setText(tr("Your hardware / driver don't provide the necessary features"));
  } else {
    ui.enableOpenglCb->setChecked(settings.isOpenGlEnabled());
    const QString openglDevicePattern = ui.openglDeviceLabel->text();
    ui.openglDeviceLabel->setText(openglDevicePattern.arg(OpenGLSupport::deviceName()));
  }

  ui.colorSchemeBox->addItem(tr("Dark"), "dark");
  ui.colorSchemeBox->addItem(tr("Light"), "light");
  ui.colorSchemeBox->addItem(tr("Native"), "native");
  ui.colorSchemeBox->setCurrentIndex(ui.colorSchemeBox->findData(settings.getColorScheme()));
  connect(ui.colorSchemeBox, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), [this](int) {
    QMessageBox::information(this, tr("Information"),
                             tr("ScanTailor need to be restarted to apply the color scheme changes."));
  });

  ui.ollamaHostEdit->setText(settings.getOllamaHost());
  ui.ollamaPortSB->setValue(settings.getOllamaPort());
  ui.pageNumberOcrTimeoutSB->setValue(settings.getPageNumberOcrTimeoutSeconds());
  const QStringList cachedOllamaModels = settings.getOllamaModels();
  updateOllamaModels(cachedOllamaModels, cachedOllamaModels.isEmpty()
                                             ? tr("No cached model list. Open this tab to query Ollama.")
                                             : tr("Showing the cached model list; refresh to update it."));
  connect(ui.refreshOllamaModelsButton, &QPushButton::clicked, this, &SettingsDialog::refreshOllamaModels);
  connect(ui.tabWidget, &QTabWidget::currentChanged, this, [this](const int index) {
    if (ui.tabWidget->widget(index) == ui.pageNumberOcrTab) {
      refreshOllamaModels();
    }
  });

  ui.tiffCompressionBWBox->addItem(tr("None"), COMPRESSION_NONE);
  ui.tiffCompressionBWBox->addItem(tr("LZW"), COMPRESSION_LZW);
  ui.tiffCompressionBWBox->addItem(tr("Deflate"), COMPRESSION_DEFLATE);
  ui.tiffCompressionBWBox->addItem(tr("CCITT G4"), COMPRESSION_CCITTFAX4);
  ui.tiffCompressionBWBox->setCurrentIndex(ui.tiffCompressionBWBox->findData(settings.getTiffBwCompression()));

  ui.tiffCompressionColorBox->addItem(tr("None"), COMPRESSION_NONE);
  ui.tiffCompressionColorBox->addItem(tr("LZW"), COMPRESSION_LZW);
  ui.tiffCompressionColorBox->addItem(tr("Deflate"), COMPRESSION_DEFLATE);
  ui.tiffCompressionColorBox->addItem(tr("JPEG"), COMPRESSION_JPEG);
  ui.tiffCompressionColorBox->setCurrentIndex(ui.tiffCompressionColorBox->findData(settings.getTiffColorCompression()));

  QPixmap restorePixmap = style()->standardIcon(QStyle::SP_BrowserReload).pixmap(QSize(16, 16));
  QTransform reverseDirection;
  reverseDirection.scale(-1.0, 1.0);
  const QIcon restoreIcon(restorePixmap.transformed(reverseDirection));
  ui.restoreTiffCompressionBWButton->setIcon(restoreIcon);
  ui.restoreTiffCompressionBWButton->setToolTip(tr("CCITT G4: lossless and compact for 1-bit text and line art."));
  ui.restoreTiffCompressionBWButton->setAccessibleName(tr("Restore recommended B&W compression"));
  connect(ui.restoreTiffCompressionBWButton, &QToolButton::clicked, this, [this]() {
    ui.tiffCompressionBWBox->setCurrentIndex(
        ui.tiffCompressionBWBox->findData(ApplicationSettings::DEFAULT_TIFF_BW_COMPRESSION));
  });

  ui.restoreTiffCompressionColorButton->setIcon(restoreIcon);
  ui.restoreTiffCompressionColorButton->setToolTip(tr("LZW: lossless compression for color images."));
  ui.restoreTiffCompressionColorButton->setAccessibleName(tr("Restore recommended color compression"));
  connect(ui.restoreTiffCompressionColorButton, &QToolButton::clicked, this, [this]() {
    ui.tiffCompressionColorBox->setCurrentIndex(
        ui.tiffCompressionColorBox->findData(ApplicationSettings::DEFAULT_TIFF_COLOR_COMPRESSION));
  });

  {
    auto* app = static_cast<Application*>(qApp);
    for (const QString& locale : app->getLanguagesList()) {
      QString languageName = QLocale::languageToString(QLocale(locale).language());
      ui.languageBox->addItem(languageName, locale);
    }
    ui.languageBox->setCurrentIndex(ui.languageBox->findData(app->getCurrentLocale()));
    ui.languageBox->setEnabled(ui.languageBox->count() > 1);
  }

  ui.blackOnWhiteDetectionCB->setChecked(settings.isBlackOnWhiteDetectionEnabled());
  ui.blackOnWhiteDetectionAtOutputCB->setEnabled(ui.blackOnWhiteDetectionCB->isChecked());
  ui.blackOnWhiteDetectionAtOutputCB->setChecked(settings.isBlackOnWhiteDetectionOutputEnabled());
  connect(ui.blackOnWhiteDetectionCB, SIGNAL(clicked(bool)), SLOT(blackOnWhiteDetectionToggled(bool)));

  ui.highlightDeviationCB->setChecked(settings.isHighlightDeviationEnabled());

  ui.deskewDeviationCoefSB->setValue(settings.getDeskewDeviationCoef());
  ui.deskewDeviationThresholdSB->setValue(settings.getDeskewDeviationThreshold());
  ui.selectContentDeviationCoefSB->setValue(settings.getSelectContentDeviationCoef());
  ui.selectContentDeviationThresholdSB->setValue(settings.getSelectContentDeviationThreshold());
  ui.marginsDeviationCoefSB->setValue(settings.getMarginsDeviationCoef());
  ui.marginsDeviationThresholdSB->setValue(settings.getMarginsDeviationThreshold());

  ui.autoSaveProjectCB->setChecked(settings.isAutoSaveProjectEnabled());
  ui.projectBackupCountSB->setValue(settings.getProjectBackupCount());
  ui.imageAllocationLimitSB->setMaximum(image_allocation_limit::kMaxLimitMb);
  const int defaultImageAllocationLimitMb = ImageAllocationLimit::defaultLimitMb();
  if (ImageAllocationLimit::hasEnvironmentOverride()) {
    ui.imageAllocationLimitSB->setSpecialValueText(tr("Default"));
  } else if (defaultImageAllocationLimitMb > 0) {
    ui.imageAllocationLimitSB->setSpecialValueText(tr("Default (%1 MiB)").arg(defaultImageAllocationLimitMb));
  } else {
    ui.imageAllocationLimitSB->setSpecialValueText(tr("Default (unlimited)"));
  }
  const int imageAllocationLimitAtOpen = settings.getImageAllocationLimitMb();
  ui.imageAllocationLimitSB->setValue(imageAllocationLimitAtOpen);
  ui.imageAllocationLimitHelpContainer->setVisible(false);
  connect(ui.imageAllocationLimitSB, &QSpinBox::valueChanged, this, [this, imageAllocationLimitAtOpen](int value) {
    ui.imageAllocationLimitHelpContainer->setVisible(value != imageAllocationLimitAtOpen);
  });

  ui.thumbnailQualitySB->setValue(settings.getThumbnailQuality().width());
  ui.thumbnailSizeSB->setValue(settings.getMaxLogicalThumbnailSize().toSize().width());

  ui.singleColumnThumbnailsCB->setChecked(settings.isSingleColumnThumbnailDisplayEnabled());
  ui.cancelingSelectionQuestionCB->setChecked(settings.isCancelingSelectionQuestionEnabled());

  ui.externalAlarmCommandEdit->setText(SettingsStore().stringValue("main_window/external_alarm_cmd"));
  connect(ui.testCompletionSoundButton, &QPushButton::clicked, this, [this]() {
    if (!CompletionSound::play(ui.externalAlarmCommandEdit->text())) {
      QMessageBox::warning(
          this, tr("Completion sound"),
          tr("No sound player could be started. Enter a working command or install a Linux desktop sound player."));
    }
  });
}

SettingsDialog::~SettingsDialog() = default;

void SettingsDialog::accept() {
  if (commitChanges()) {
    QDialog::accept();
  }
}

bool SettingsDialog::commitChanges() {
  ApplicationSettings& settings = ApplicationSettings::getInstance();

  if (!settings.setImageAllocationLimitMb(ui.imageAllocationLimitSB->value())) {
    QMessageBox::warning(this, tr("Settings"),
                         tr("The image size limit could not be saved. Check application settings and try again."));
    return false;
  }

  settings.setOpenGlEnabled(ui.enableOpenglCb->isChecked());
  settings.setAutoSaveProjectEnabled(ui.autoSaveProjectCB->isChecked());
  settings.setProjectBackupCount(ui.projectBackupCountSB->value());
  settings.setHighlightDeviationEnabled(ui.highlightDeviationCB->isChecked());
  settings.setColorScheme(ui.colorSchemeBox->currentData().toString());
  if (!settings.setOllamaHost(ui.ollamaHostEdit->text())) {
    QMessageBox::warning(this, tr("Settings"), tr("The Ollama server address is invalid."));
    return false;
  }
  if (!settings.setOllamaPort(ui.ollamaPortSB->value())) {
    QMessageBox::warning(this, tr("Settings"), tr("The Ollama server port is invalid."));
    return false;
  }
  if (!settings.setPageNumberOcrModel(ui.pageNumberOcrModelBox->currentData().toString())) {
    QMessageBox::warning(this, tr("Settings"), tr("The page number OCR model selection is invalid."));
    return false;
  }
  if (!settings.setPageNumberOcrTimeoutSeconds(ui.pageNumberOcrTimeoutSB->value())) {
    QMessageBox::warning(this, tr("Settings"), tr("The page number OCR timeout is invalid."));
    return false;
  }

  settings.setTiffBwCompression(ui.tiffCompressionBWBox->currentData().toInt());
  settings.setTiffColorCompression(ui.tiffCompressionColorBox->currentData().toInt());
  settings.setLanguage(ui.languageBox->currentData().toString());

  settings.setDeskewDeviationCoef(ui.deskewDeviationCoefSB->value());
  settings.setDeskewDeviationThreshold(ui.deskewDeviationThresholdSB->value());
  settings.setSelectContentDeviationCoef(ui.selectContentDeviationCoefSB->value());
  settings.setSelectContentDeviationThreshold(ui.selectContentDeviationThresholdSB->value());
  settings.setMarginsDeviationCoef(ui.marginsDeviationCoefSB->value());
  settings.setMarginsDeviationThreshold(ui.marginsDeviationThresholdSB->value());

  settings.setBlackOnWhiteDetectionEnabled(ui.blackOnWhiteDetectionCB->isChecked());
  settings.setBlackOnWhiteDetectionOutputEnabled(ui.blackOnWhiteDetectionAtOutputCB->isChecked());

  {
    const int quality = ui.thumbnailQualitySB->value();
    settings.setThumbnailQuality(QSize(quality, quality));
  }
  {
    const double width = ui.thumbnailSizeSB->value();
    const double height = std::round((width * (16.0 / 25.0)) * 100) / 100;
    settings.setMaxLogicalThumbnailSize(QSizeF(width, height));
  }

  settings.setSingleColumnThumbnailDisplayEnabled(ui.singleColumnThumbnailsCB->isChecked());
  settings.setCancelingSelectionQuestionEnabled(ui.cancelingSelectionQuestionCB->isChecked());

  SettingsStore config;
  const QString alarmCommand = ui.externalAlarmCommandEdit->text().trimmed();
  if (alarmCommand.isEmpty()) {
    config.remove("main_window/external_alarm_cmd");
  } else {
    config.setValue("main_window/external_alarm_cmd", alarmCommand);
  }
  if (config.hasError()) {
    QMessageBox::warning(
        this, tr("Settings"),
        tr("The completion sound command could not be saved. Check application settings and try again."));
    return false;
  }

  emit settingsChanged();
  return true;
}

void SettingsDialog::refreshOllamaModels() {
  if (m_ollamaModelReply) {
    m_ollamaModelReply->abort();
    m_ollamaModelReply = nullptr;
  }
  ui.refreshOllamaModelsButton->setEnabled(true);

  QUrl endpoint;
  endpoint.setScheme(QStringLiteral("http"));
  endpoint.setHost(ui.ollamaHostEdit->text().trimmed());
  endpoint.setPort(ui.ollamaPortSB->value());
  endpoint.setPath(QStringLiteral("/api/tags"));
  if (!endpoint.isValid() || endpoint.host().isEmpty()) {
    updateOllamaModels(ApplicationSettings::getInstance().getOllamaModels(),
                       tr("Invalid Ollama server address or port."));
    return;
  }

  QNetworkRequest request(endpoint);
  request.setTransferTimeout(3000);
  ui.ollamaModelsStatusLabel->setText(tr("Loading installed models from Ollama..."));
  ui.refreshOllamaModelsButton->setEnabled(false);
  QNetworkReply* const reply = m_ollamaNetworkManager->get(request);
  m_ollamaModelReply = reply;
  connect(reply, &QNetworkReply::finished, this, [this, reply] {
    if (m_ollamaModelReply != reply) {
      reply->deleteLater();
      return;
    }
    m_ollamaModelReply = nullptr;
    ui.refreshOllamaModelsButton->setEnabled(true);

    ApplicationSettings& settings = ApplicationSettings::getInstance();
    if (reply->error() != QNetworkReply::NoError) {
      updateOllamaModels(settings.getOllamaModels(),
                         tr("Could not load models from Ollama: %1").arg(reply->errorString()));
      reply->deleteLater();
      return;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(reply->readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()
        || !document.object().value(QStringLiteral("models")).isArray()) {
      updateOllamaModels(settings.getOllamaModels(), tr("Ollama returned an invalid model list."));
      reply->deleteLater();
      return;
    }

    QStringList models;
    for (const QJsonValue& value : document.object().value(QStringLiteral("models")).toArray()) {
      if (!value.isObject()) {
        continue;
      }
      const QJsonObject modelObject = value.toObject();
      QString name = modelObject.value(QStringLiteral("name")).toString().trimmed();
      if (name.isEmpty()) {
        name = modelObject.value(QStringLiteral("model")).toString().trimmed();
      }
      if (!name.isEmpty() && !models.contains(name)) {
        models.push_back(name);
      }
    }
    models.sort(Qt::CaseInsensitive);
    settings.setOllamaModels(models);
    const QStringList validModels = settings.getOllamaModels();
    updateOllamaModels(validModels, validModels.isEmpty() ? tr("Ollama is reachable, but no models are installed.")
                                                          : tr("Found %1 installed model(s).").arg(validModels.size()));
    reply->deleteLater();
  });
}

void SettingsDialog::updateOllamaModels(const QStringList& models, const QString& status) {
  const QString selectedModel = ApplicationSettings::getInstance().getPageNumberOcrModel();
  const QSignalBlocker blocker(ui.pageNumberOcrModelBox);
  ui.pageNumberOcrModelBox->clear();
  for (const QString& model : models) {
    ui.pageNumberOcrModelBox->addItem(model, model);
  }
  if (ui.pageNumberOcrModelBox->findData(selectedModel) < 0) {
    ui.pageNumberOcrModelBox->addItem(tr("%1 (not in Ollama list)").arg(selectedModel), selectedModel);
  }
  ui.pageNumberOcrModelBox->setCurrentIndex(ui.pageNumberOcrModelBox->findData(selectedModel));
  ui.ollamaModelsStatusLabel->setText(status);
}

void SettingsDialog::blackOnWhiteDetectionToggled(bool checked) {
  ui.blackOnWhiteDetectionAtOutputCB->setEnabled(checked);
}
