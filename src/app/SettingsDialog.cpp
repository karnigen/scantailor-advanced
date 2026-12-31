// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "SettingsDialog.h"

#include <core/ApplicationSettings.h>
#include <core/ColorSchemeManager.h>
#include <core/ImageAllocationLimit.h>
#include <core/SettingsStore.h>
#include <tiff.h>

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QStyle>
#include <QTransform>
#include <QUrl>
#include <QVBoxLayout>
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
  setupExternalTools();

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

  ui.ollamaHostEdit->setText(settings.getOllamaHost());
  ui.ollamaPortSB->setValue(settings.getOllamaPort());
  ui.pageNumberOcrTimeoutSB->setValue(settings.getPageNumberOcrTimeoutSeconds());
  ui.pageNumberOcrLocalOnlyCheckBox->setChecked(settings.isPageNumberOcrLocalOnly());
  const QStringList cachedOllamaModels = settings.getOllamaModels();
  const QStringList cachedLocalOllamaModels = settings.getOllamaLocalModels();
  updateOllamaModels(cachedOllamaModels, cachedLocalOllamaModels,
                     cachedOllamaModels.isEmpty() ? tr("No cached model list. Open this tab to query Ollama.")
                                                  : tr("Showing the cached model list; refresh to update it."));
  connect(ui.pageNumberOcrLocalOnlyCheckBox, &QCheckBox::toggled, this, [this] {
    const ApplicationSettings& currentSettings = ApplicationSettings::getInstance();
    updateOllamaModels(currentSettings.getOllamaModels(), currentSettings.getOllamaLocalModels(),
                       ui.ollamaModelsStatusLabel->text());
  });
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

void SettingsDialog::selectPageNumberOcrTab() {
  ui.tabWidget->setCurrentWidget(ui.pageNumberOcrTab);
}

void SettingsDialog::setupExternalTools() {
  m_originalToolSettings = ApplicationSettings::getInstance().getExternalToolSettings();
  const auto setPlaceholderPalette = [](QLineEdit* edit) {
    QPalette palette = edit->palette();
    const QColor base = palette.color(QPalette::Base);
    palette.setColor(QPalette::PlaceholderText,
                     base.lightness() < 128 ? QColor(QStringLiteral("#B8B8B8")) : QColor(QStringLiteral("#707070")));
    edit->setPalette(palette);
  };
  m_externalToolsTab = new QWidget(ui.tabWidget);
  m_externalToolsTab->setObjectName(QStringLiteral("externalToolsTab"));
  auto* layout = new QVBoxLayout(m_externalToolsTab);
  auto* explanation = new QLabel(tr("Leave paths empty to use the environment and PATH. Checks run a small test."),
                                 m_externalToolsTab);
  explanation->setWordWrap(true);
  layout->addWidget(explanation);

  const auto addTool = [this, layout, &setPlaceholderPalette](const QString& name, const QString& id,
                                                              ExternalToolCheck::Tool tool, ToolWidgets& widgets) {
    auto* group = new QGroupBox(name, m_externalToolsTab);
    auto* groupLayout = new QVBoxLayout(group);
    auto* pathLayout = new QHBoxLayout;
    widgets.executable = new QLineEdit(group);
    widgets.executable->setObjectName(id + QStringLiteral("ExecutableEdit"));
    widgets.executable->setPlaceholderText(tr("Automatic (environment / PATH)"));
    setPlaceholderPalette(widgets.executable);
    auto* browse = new QPushButton(tr("Browse…"), group);
    pathLayout->addWidget(widgets.executable, 1);
    pathLayout->addWidget(browse);
    groupLayout->addLayout(pathLayout);
    connect(browse, &QPushButton::clicked, this, [this, edit = widgets.executable]() {
      const QString path = QFileDialog::getOpenFileName(this, tr("Select executable"), edit->text());
      if (!path.isEmpty()) {
        edit->setText(path);
      }
    });

    if (tool == ExternalToolCheck::Tool::Tesseract) {
      auto* dataLayout = new QHBoxLayout;
      auto* dataLabel = new QLabel(tr("Language data:"), group);
      m_tessdataEdit = new QLineEdit(group);
      m_tessdataEdit->setObjectName(QStringLiteral("tessdataDirectoryEdit"));
      m_tessdataEdit->setPlaceholderText(tr("Automatic (TESSDATA_PREFIX / default)"));
      setPlaceholderPalette(m_tessdataEdit);
      m_tessdataEdit->setToolTip(tr("Select the directory containing the .traineddata files."));
      dataLabel->setBuddy(m_tessdataEdit);
      auto* dataBrowse = new QPushButton(tr("Browse…"), group);
      dataLayout->addWidget(dataLabel);
      dataLayout->addWidget(m_tessdataEdit, 1);
      dataLayout->addWidget(dataBrowse);
      groupLayout->addLayout(dataLayout);
      connect(dataBrowse, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getExistingDirectory(this, tr("Select Tesseract language data directory"),
                                                               m_tessdataEdit->text());
        if (!path.isEmpty()) {
          m_tessdataEdit->setText(path);
        }
      });
    }

    auto* statusLayout = new QHBoxLayout;
    widgets.status = new QLabel(tr("Not checked."), group);
    widgets.status->setObjectName(id + QStringLiteral("StatusLabel"));
    widgets.status->setTextFormat(Qt::PlainText);
    widgets.status->setWordWrap(true);
    widgets.statusIcon = new QLabel(group);
    widgets.statusIcon->setObjectName(id + QStringLiteral("StatusIcon"));
    widgets.statusIcon->setFixedSize(20, 20);
    widgets.statusIcon->setAlignment(Qt::AlignCenter);
    widgets.statusIcon->setAccessibleName(tr("Status"));
    statusLayout->addWidget(widgets.statusIcon);
    widgets.check = new QPushButton(tr("Check"), group);
    widgets.check->setObjectName(id + QStringLiteral("CheckButton"));
    statusLayout->addWidget(widgets.status, 1);
    statusLayout->addWidget(widgets.check);
    groupLayout->addLayout(statusLayout);
    layout->addWidget(group);
    connect(widgets.check, &QPushButton::clicked, this, [this, tool]() { checkExternalTool(tool); });
    ToolWidgets* const toolWidgets = &widgets;
    connect(widgets.executable, &QLineEdit::textChanged, this, [this, toolWidgets]() {
      setExternalToolStatus(*toolWidgets, tr("Settings changed; check again."), ToolStatus::Neutral);
    });
  };

  addTool(tr("Tesseract OCR"), QStringLiteral("tesseract"), ExternalToolCheck::Tool::Tesseract, m_tesseractWidgets);
  addTool(tr("docTR OCR (optional)"), QStringLiteral("doctr"), ExternalToolCheck::Tool::Doctr, m_doctrWidgets);
  m_doctrWidgets.executable->setPlaceholderText(tr("Automatic (PATH: doctr)"));
  m_doctrWidgets.executable->setToolTip(
      tr("Path to the docTR launcher. The model configuration remains in the docTR project."));
  m_doctrWidgets.check->setText(tr("Test OCR"));
  m_doctrWidgets.check->setToolTip(tr("Run OCR on a test image. This loads the docTR models."));
  m_doctrStop = new QPushButton(tr("Stop docTR server"), m_doctrWidgets.check->parentWidget());
  m_doctrStop->setObjectName(QStringLiteral("doctrStopServerButton"));
  m_doctrStop->setToolTip(tr("Stop the server if no other ScanTailor instance or OCR request is using it."));
  m_doctrWidgets.check->parentWidget()->layout()->addWidget(m_doctrStop);
  connect(m_doctrStop, &QPushButton::clicked, this, &SettingsDialog::stopDoctrServer);
  addTool(tr("PERO OCR (optional)"), QStringLiteral("pero"), ExternalToolCheck::Tool::Pero, m_peroWidgets);
  m_peroWidgets.executable->setPlaceholderText(tr("Path to the PERO launcher"));
  m_peroWidgets.executable->setToolTip(tr("Path to the external PERO OCR launcher (for example, pero.sh)."));
  m_peroWidgets.check->setText(tr("Test OCR"));
  m_peroWidgets.check->setToolTip(tr("Run PERO OCR on a test image using the selected model and device."));
  auto* peroGroup = m_peroWidgets.check->parentWidget();
  auto* peroLayout = qobject_cast<QVBoxLayout*>(peroGroup->layout());
  auto* configLayout = new QHBoxLayout;
  auto* configLabel = new QLabel(tr("Model config:"), peroGroup);
  m_peroConfigEdit = new QLineEdit(peroGroup);
  m_peroConfigEdit->setObjectName(QStringLiteral("peroConfigEdit"));
  m_peroConfigEdit->setPlaceholderText(tr("Select the PERO config.ini file"));
  setPlaceholderPalette(m_peroConfigEdit);
  configLabel->setBuddy(m_peroConfigEdit);
  auto* configBrowse = new QPushButton(tr("Browse…"), peroGroup);
  configLayout->addWidget(configLabel);
  configLayout->addWidget(m_peroConfigEdit, 1);
  configLayout->addWidget(configBrowse);
  peroLayout->addLayout(configLayout);
  connect(configBrowse, &QPushButton::clicked, this, [this]() {
    const QString path
        = QFileDialog::getOpenFileName(this, tr("Select PERO model configuration"), m_peroConfigEdit->text(),
                                       tr("Configuration files (*.ini);;All files (*)"));
    if (!path.isEmpty()) {
      m_peroConfigEdit->setText(path);
    }
  });
  auto* deviceLayout = new QHBoxLayout;
  auto* deviceLabel = new QLabel(tr("Device:"), peroGroup);
  m_peroDevice = new QComboBox(peroGroup);
  m_peroDevice->setObjectName(QStringLiteral("peroDeviceCombo"));
  m_peroDevice->addItem(tr("CPU"), QStringLiteral("cpu"));
  m_peroDevice->addItem(tr("GPU"), QStringLiteral("gpu"));
  deviceLabel->setBuddy(m_peroDevice);
  deviceLayout->addWidget(deviceLabel);
  deviceLayout->addWidget(m_peroDevice);
  deviceLayout->addStretch();
  peroLayout->addLayout(deviceLayout);
  auto* chandraGroup = new QGroupBox(tr("Chandra OCR over SSH (optional)"), m_externalToolsTab);
  auto* chandraLayout = new QVBoxLayout(chandraGroup);
  auto* chandraHostLayout = new QHBoxLayout;
  auto* chandraHostLabel = new QLabel(tr("SSH host:"), chandraGroup);
  m_chandraHostEdit = new QLineEdit(chandraGroup);
  m_chandraHostEdit->setObjectName(QStringLiteral("chandraHostEdit"));
  m_chandraHostEdit->setPlaceholderText(tr("SSH configuration host name"));
  m_chandraHostEdit->setToolTip(tr("The SSH host must support non-interactive key authentication."));
  chandraHostLabel->setBuddy(m_chandraHostEdit);
  chandraHostLayout->addWidget(chandraHostLabel);
  chandraHostLayout->addWidget(m_chandraHostEdit);
  chandraLayout->addLayout(chandraHostLayout);
  auto* chandraProjectLayout = new QHBoxLayout;
  auto* chandraProjectLabel = new QLabel(tr("Remote project:"), chandraGroup);
  m_chandraProjectEdit = new QLineEdit(chandraGroup);
  m_chandraProjectEdit->setObjectName(QStringLiteral("chandraProjectEdit"));
  m_chandraProjectEdit->setPlaceholderText(tr("Absolute path to the remote Chandra project"));
  chandraProjectLabel->setBuddy(m_chandraProjectEdit);
  chandraProjectLayout->addWidget(chandraProjectLabel);
  chandraProjectLayout->addWidget(m_chandraProjectEdit);
  chandraLayout->addLayout(chandraProjectLayout);
  layout->addWidget(chandraGroup);
  addTool(tr("PDF image extraction (pdfimages)"), QStringLiteral("pdfImages"), ExternalToolCheck::Tool::PdfImages,
          m_pdfImagesWidgets);
  addTool(tr("PDF page rendering (pdftocairo)"), QStringLiteral("pdfToCairo"), ExternalToolCheck::Tool::PdfToCairo,
          m_pdfToCairoWidgets);
  layout->addStretch();
  ui.tabWidget->addTab(m_externalToolsTab, tr("External tools"));

  m_tesseractWidgets.executable->setText(m_originalToolSettings.tesseract);
  m_doctrWidgets.executable->setText(m_originalToolSettings.doctr);
  m_peroWidgets.executable->setText(m_originalToolSettings.pero);
  m_peroConfigEdit->setText(m_originalToolSettings.peroConfig);
  m_peroDevice->setCurrentIndex(qMax(0, m_peroDevice->findData(m_originalToolSettings.peroDevice)));
  m_chandraHostEdit->setText(m_originalToolSettings.chandraHost);
  m_chandraProjectEdit->setText(m_originalToolSettings.chandraProject);
  connect(m_doctrWidgets.executable, &QLineEdit::textChanged, this, [this] { checkDoctrLauncher(); });
  checkDoctrLauncher();
  m_tessdataEdit->setText(m_originalToolSettings.tessdata);
  m_pdfImagesWidgets.executable->setText(m_originalToolSettings.pdfImages);
  m_pdfToCairoWidgets.executable->setText(m_originalToolSettings.pdfToCairo);
  connect(m_tessdataEdit, &QLineEdit::textChanged, this, [this]() {
    setExternalToolStatus(m_tesseractWidgets, tr("Settings changed; check again."), ToolStatus::Neutral);
  });
  const auto markPeroSettingsChanged
      = [this]() { setExternalToolStatus(m_peroWidgets, tr("Settings changed; check again."), ToolStatus::Neutral); };
  connect(m_peroConfigEdit, &QLineEdit::textChanged, this, markPeroSettingsChanged);
  connect(m_peroDevice, QOverload<int>::of(&QComboBox::currentIndexChanged), this, markPeroSettingsChanged);
  connect(ui.tabWidget, &QTabWidget::currentChanged, this, [this](int index) {
    if (ui.tabWidget->widget(index) == m_externalToolsTab && !m_externalToolsChecked) {
      m_externalToolsChecked = true;
      checkExternalTool(ExternalToolCheck::Tool::Tesseract);
      checkExternalTool(ExternalToolCheck::Tool::PdfImages);
      checkExternalTool(ExternalToolCheck::Tool::PdfToCairo);
    }
  });
}

ExternalToolSettings SettingsDialog::externalToolSettings() const {
  return {m_tesseractWidgets.executable->text().trimmed(),
          m_tessdataEdit->text().trimmed(),
          m_pdfImagesWidgets.executable->text().trimmed(),
          m_pdfToCairoWidgets.executable->text().trimmed(),
          m_doctrWidgets.executable->text().trimmed(),
          m_peroWidgets.executable->text().trimmed(),
          m_peroConfigEdit->text().trimmed(),
          m_peroDevice->currentData().toString(),
          m_chandraHostEdit->text().trimmed(),
          m_chandraProjectEdit->text().trimmed()};
}

void SettingsDialog::checkDoctrLauncher() {
  const QString executable = externalToolSettings().doctrExecutable();
  const QString resolved = QStandardPaths::findExecutable(executable);
  if (resolved.isEmpty()) {
    setExternalToolStatus(m_doctrWidgets, tr("Launcher not found or not executable: %1").arg(executable),
                          ToolStatus::Error);
  } else {
    setExternalToolStatus(m_doctrWidgets, tr("Launcher found: %1. OCR model not tested.").arg(resolved),
                          ToolStatus::Success);
  }
}

void SettingsDialog::stopDoctrServer() {
  const ExternalToolSettings checked = externalToolSettings();
  m_doctrStop->setEnabled(false);
  setExternalToolStatus(m_doctrWidgets, tr("Stopping docTR server…"), ToolStatus::Checking);
  auto* check = new ExternalToolCheck(
      ExternalToolCheck::Tool::DoctrStop, checked,
      [this, checked](bool success, const QString& detail) {
        m_doctrStop->setEnabled(true);
        if (externalToolSettings().doctr != checked.doctr) {
          checkDoctrLauncher();
        } else {
          setExternalToolStatus(m_doctrWidgets, success ? tr("OK: %1").arg(detail) : tr("Failed: %1").arg(detail),
                                success ? ToolStatus::Success : ToolStatus::Error);
        }
      },
      this);
  check->start();
}

void SettingsDialog::setExternalToolStatus(ToolWidgets& widgets, const QString& text, ToolStatus status) {
  QStyle::StandardPixmap icon = QStyle::SP_MessageBoxInformation;
  QColor foreground;
  switch (status) {
    case ToolStatus::Neutral:
      icon = QStyle::SP_MessageBoxInformation;
      foreground = widgets.status->palette().color(QPalette::WindowText);
      break;
    case ToolStatus::Checking:
      icon = QStyle::SP_BrowserReload;
      foreground = widgets.status->palette().color(QPalette::WindowText);
      break;
    case ToolStatus::Success:
      icon = QStyle::SP_DialogApplyButton;
      foreground = widgets.status->palette().color(QPalette::Window).lightness() < 128
                       ? QColor(QStringLiteral("#72d68a"))
                       : QColor(QStringLiteral("#16803c"));
      break;
    case ToolStatus::Error:
      icon = QStyle::SP_MessageBoxCritical;
      foreground = widgets.status->palette().color(QPalette::Window).lightness() < 128
                       ? QColor(QStringLiteral("#ffaaaa"))
                       : QColor(QStringLiteral("#b42318"));
      break;
  }
  widgets.statusIcon->setPixmap(style()->standardIcon(icon).pixmap(18, 18));
  widgets.status->setText(text);
  QPalette palette = widgets.status->palette();
  palette.setColor(QPalette::WindowText, foreground);
  widgets.status->setPalette(palette);
}

void SettingsDialog::checkExternalTool(ExternalToolCheck::Tool tool) {
  ToolWidgets* widgets = tool == ExternalToolCheck::Tool::Tesseract   ? &m_tesseractWidgets
                         : tool == ExternalToolCheck::Tool::Doctr     ? &m_doctrWidgets
                         : tool == ExternalToolCheck::Tool::Pero      ? &m_peroWidgets
                         : tool == ExternalToolCheck::Tool::PdfImages ? &m_pdfImagesWidgets
                                                                      : &m_pdfToCairoWidgets;
  if (!widgets->check->isEnabled()) {
    return;
  }
  const ExternalToolSettings checked = externalToolSettings();
  widgets->check->setEnabled(false);
  setExternalToolStatus(*widgets, tr("Checking…"), ToolStatus::Checking);
  auto* check = new ExternalToolCheck(
      tool, checked,
      [this, widgets, checked, tool](bool success, const QString& detail) {
        widgets->check->setEnabled(true);
        const ExternalToolSettings current = externalToolSettings();
        const bool changed = tool == ExternalToolCheck::Tool::Tesseract
                                 ? current.tesseract != checked.tesseract || current.tessdata != checked.tessdata
                             : tool == ExternalToolCheck::Tool::Doctr ? current.doctr != checked.doctr
                             : tool == ExternalToolCheck::Tool::Pero
                                 ? current.pero != checked.pero || current.peroConfig != checked.peroConfig
                                       || current.peroDevice != checked.peroDevice
                             : tool == ExternalToolCheck::Tool::PdfImages ? current.pdfImages != checked.pdfImages
                                                                          : current.pdfToCairo != checked.pdfToCairo;
        if (changed) {
          setExternalToolStatus(*widgets, tr("Settings changed; check again."), ToolStatus::Neutral);
        } else {
          setExternalToolStatus(*widgets, success ? tr("OK: %1").arg(detail) : tr("Failed: %1").arg(detail),
                                success ? ToolStatus::Success : ToolStatus::Error);
        }
      },
      this);
  check->start();
}

void SettingsDialog::accept() {
  if (commitChanges()) {
    QDialog::accept();
  }
}

bool SettingsDialog::commitChanges() {
  ApplicationSettings& settings = ApplicationSettings::getInstance();

  const ExternalToolSettings tools = externalToolSettings();
  if (!settings.setImageAllocationLimitMb(ui.imageAllocationLimitSB->value())) {
    QMessageBox::warning(this, tr("Settings"),
                         tr("The image size limit could not be saved. Check application settings and try again."));
    return false;
  }

  settings.setOpenGlEnabled(ui.enableOpenglCb->isChecked());
  settings.setAutoSaveProjectEnabled(ui.autoSaveProjectCB->isChecked());
  settings.setProjectBackupCount(ui.projectBackupCountSB->value());
  settings.setHighlightDeviationEnabled(ui.highlightDeviationCB->isChecked());
  if (!settings.setOllamaHost(ui.ollamaHostEdit->text())) {
    QMessageBox::warning(this, tr("Settings"), tr("The Ollama server address is invalid."));
    return false;
  }
  if (!settings.setOllamaPort(ui.ollamaPortSB->value())) {
    QMessageBox::warning(this, tr("Settings"), tr("The Ollama server port is invalid."));
    return false;
  }
  if (ui.pageNumberOcrLocalOnlyCheckBox->isChecked() && ui.pageNumberOcrModelBox->currentIndex() < 0) {
    QMessageBox::warning(this, tr("Settings"),
                         tr("Select an installed local Ollama model or turn off the local-model filter."));
    return false;
  }
  if (!settings.setPageNumberOcrModel(ui.pageNumberOcrModelBox->currentData().toString())) {
    QMessageBox::warning(this, tr("Settings"), tr("The page number OCR model selection is invalid."));
    return false;
  }
  if (!settings.setPageNumberOcrLocalOnly(ui.pageNumberOcrLocalOnlyCheckBox->isChecked())) {
    QMessageBox::warning(this, tr("Settings"), tr("The page number OCR model filter could not be saved."));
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

  if (!settings.setExternalToolSettings(tools)) {
    QMessageBox::warning(this, tr("Settings"), tr("The external tool settings could not be saved."));
    return false;
  }
  const QString colorScheme = ui.colorSchemeBox->currentData().toString();
  if (settings.getColorScheme() != colorScheme) {
    ColorSchemeManager::instance().setColorScheme(colorScheme);
    settings.setColorScheme(colorScheme);
  }
  if (tools.tesseract != m_originalToolSettings.tesseract || tools.tessdata != m_originalToolSettings.tessdata) {
    emit tesseractSettingsChanged();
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
    const ApplicationSettings& settings = ApplicationSettings::getInstance();
    updateOllamaModels(settings.getOllamaModels(), settings.getOllamaLocalModels(),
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
      updateOllamaModels(settings.getOllamaModels(), settings.getOllamaLocalModels(),
                         tr("Could not load models from Ollama: %1").arg(reply->errorString()));
      reply->deleteLater();
      return;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(reply->readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()
        || !document.object().value(QStringLiteral("models")).isArray()) {
      updateOllamaModels(settings.getOllamaModels(), settings.getOllamaLocalModels(),
                         tr("Ollama returned an invalid model list."));
      reply->deleteLater();
      return;
    }

    QStringList models;
    QStringList localModels;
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
      if (!name.isEmpty() && modelObject.value(QStringLiteral("remote_host")).toString().trimmed().isEmpty()
          && !localModels.contains(name)) {
        localModels.push_back(name);
      }
    }
    models.sort(Qt::CaseInsensitive);
    localModels.sort(Qt::CaseInsensitive);
    settings.setOllamaModels(models);
    settings.setOllamaLocalModels(localModels);
    const QStringList validModels = settings.getOllamaModels();
    const QStringList validLocalModels = settings.getOllamaLocalModels();
    const bool localOnly = ui.pageNumberOcrLocalOnlyCheckBox->isChecked();
    const int displayedModelCount = localOnly ? validLocalModels.size() : validModels.size();
    const QString status = validModels.isEmpty() ? tr("Ollama is reachable, but no models are installed.")
                           : localOnly           ? tr("Found %1 local model(s).").arg(displayedModelCount)
                                                 : tr("Found %1 installed model(s).").arg(displayedModelCount);
    updateOllamaModels(validModels, validLocalModels, status);
    reply->deleteLater();
  });
}

void SettingsDialog::updateOllamaModels(const QStringList& models,
                                        const QStringList& localModels,
                                        const QString& status) {
  QString selectedModel = ui.pageNumberOcrModelBox->currentData().toString();
  if (selectedModel.isEmpty()) {
    selectedModel = ApplicationSettings::getInstance().getPageNumberOcrModel();
  }
  const QSignalBlocker blocker(ui.pageNumberOcrModelBox);
  ui.pageNumberOcrModelBox->clear();
  const QStringList& displayedModels = ui.pageNumberOcrLocalOnlyCheckBox->isChecked() ? localModels : models;
  for (const QString& model : displayedModels) {
    ui.pageNumberOcrModelBox->addItem(model, model);
  }
  if (!ui.pageNumberOcrLocalOnlyCheckBox->isChecked() && ui.pageNumberOcrModelBox->findData(selectedModel) < 0) {
    ui.pageNumberOcrModelBox->addItem(tr("%1 (not in Ollama list)").arg(selectedModel), selectedModel);
  }
  ui.pageNumberOcrModelBox->setCurrentIndex(ui.pageNumberOcrModelBox->findData(selectedModel));
  ui.ollamaModelsStatusLabel->setText(status);
}

void SettingsDialog::blackOnWhiteDetectionToggled(bool checked) {
  ui.blackOnWhiteDetectionAtOutputCB->setEnabled(checked);
}
