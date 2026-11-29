// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "tst_ux_qt.h"

#include <CollapsibleGroupBox.h>
#include <ConfigurationDialog.h>
#include <ErrorWidget.h>
#include <SettingsDialog.h>
#include <ThumbnailViewMode.h>
#include <core/ApplicationSettings.h>
#include <core/ImageTransformation.h>
#include <core/PathUtils.h>
#include <core/SettingsStore.h>
#include <filters/page_number/ImageView.h>
#include <filters/page_number/OcrEngine.h>
#include <filters/page_number/OptionsWidget.h>
#include <filters/page_number/Settings.h>
#include <imageproc/Dpi.h>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QImage>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWidget>
#include <QtTest/QtTest>

#include <filesystem>
#include <memory>

#include "ImageInfo.h"
#include "ImageMetadata.h"
#include "PageRange.h"
#include "PageSelectionAccessor.h"
#include "PageSelectionProvider.h"
#include "PageSequence.h"
#include "ProjectPages.h"

namespace {

class EmptyPageSelectionProvider : public PageSelectionProvider {
 public:
  PageSequence allPages() const override { return {}; }
  std::set<PageId> selectedPages() const override { return {}; }
  std::vector<PageRange> selectedRanges() const override { return {}; }
};

}  // namespace

void TestUxQt::testButtonClickEmitsSignal() {
  QPushButton button("Click me");
  QSignalSpy spy(&button, &QPushButton::clicked);
  QVERIFY(spy.isValid());

  QTest::mouseClick(&button, Qt::LeftButton);
  QCOMPARE(spy.count(), 1);

  QTest::mouseClick(&button, Qt::LeftButton);
  QCOMPARE(spy.count(), 2);
}

void TestUxQt::testCheckBoxToggleChangesState() {
  QCheckBox box("Option");
  QVERIFY(!box.isChecked());

  box.setChecked(true);
  QVERIFY(box.isChecked());

  box.setChecked(false);
  QVERIFY(!box.isChecked());

  QSignalSpy spy(&box, &QCheckBox::toggled);
  box.setChecked(true);
  QCOMPARE(spy.count(), 1);
  QVERIFY(box.isChecked());
}

void TestUxQt::testLineEditAcceptsInput() {
  QLineEdit edit;
  QCOMPARE(edit.text(), QString());

  QTest::keyClicks(&edit, "Hello UX");
  QCOMPARE(edit.text(), QString("Hello UX"));

  edit.clear();
  QTest::keyClicks(&edit, "123");
  QCOMPARE(edit.text(), QString("123"));
}

void TestUxQt::testCollapsibleGroupBoxStateAndSignal() {
  CollapsibleGroupBox group("Options");
  QSignalSpy spy(&group, &CollapsibleGroupBox::collapsedStateChanged);
  QVERIFY(spy.isValid());

  QVERIFY(!group.isCollapsed());

  group.setCollapsed(true);
  QVERIFY(group.isCollapsed());
  QCOMPARE(spy.count(), 1);
  QCOMPARE(spy.at(0).at(0).toBool(), true);

  group.setCollapsed(false);
  QVERIFY(!group.isCollapsed());
  QCOMPARE(spy.count(), 2);
  QCOMPARE(spy.at(1).at(0).toBool(), false);

  group.setCollapsed(true);
  auto* collapseButton = group.findChild<QToolButton*>(QStringLiteral("collapseButton"));
  QVERIFY(collapseButton);
  group.show();
  QTRY_VERIFY(collapseButton->isVisible());
  QTest::mouseClick(collapseButton, Qt::LeftButton);
  QVERIFY(!group.isCollapsed());
}

void TestUxQt::testErrorWidgetCreation() {
  ErrorWidget widget("Error de prueba", Qt::PlainText);
  QVERIFY(widget.findChildren<QWidget*>().size() >= 1);
}

void TestUxQt::testConfigurationDialogShowsPathsAndReloadsSettings() {
  SettingsStore settings;
  settings.setValue(QStringLiteral("testing/dialog"), QStringLiteral("before reload"));

  ConfigurationDialog dialog;
  const auto* filePath = dialog.findChild<QLabel*>(QStringLiteral("configurationFilePath"));
  const auto* profilesPath = dialog.findChild<QLabel*>(QStringLiteral("configurationProfilesPath"));
  const auto* directoryStatus = dialog.findChild<QLabel*>(QStringLiteral("configurationDirectoryStatus"));
  auto* contents = dialog.findChild<QPlainTextEdit*>(QStringLiteral("configurationContents"));
  auto* copyButton = dialog.findChild<QPushButton*>(QStringLiteral("configurationCopyPathButton"));
  auto* reloadButton = dialog.findChild<QPushButton*>(QStringLiteral("configurationReloadButton"));

  QVERIFY(filePath);
  QVERIFY(filePath->text().contains(core::toQString(SettingsStore::configFilePath())));
  QVERIFY(profilesPath);
  QVERIFY(profilesPath->text().contains(core::toQString(SettingsStore::profilesDirectory())));
  QVERIFY(directoryStatus);
  QVERIFY(directoryStatus->text().contains(QStringLiteral("writable")));
  QVERIFY(contents);
  QVERIFY(contents->isReadOnly());
  QVERIFY(contents->toPlainText().contains(QStringLiteral("before reload")));
  QVERIFY(copyButton);
  QVERIFY(reloadButton);

  QTest::mouseClick(copyButton, Qt::LeftButton);
  QCOMPARE(QApplication::clipboard()->text(), core::toQString(SettingsStore::configFilePath()));

  settings.setValue(QStringLiteral("testing/dialog"), QStringLiteral("after reload"));
  QTest::mouseClick(reloadButton, Qt::LeftButton);
  QVERIFY(contents->toPlainText().contains(QStringLiteral("after reload")));
}

void TestUxQt::testSingleColumnSettingUpdatesButtonState() {
  QToolButton button;
  button.setCheckable(true);
  QVERIFY(!button.isChecked());

  setSingleColumnViewButtonState(button, true);
  QVERIFY(button.isChecked());

  setSingleColumnViewButtonState(button, false);
  QVERIFY(!button.isChecked());
}

void TestUxQt::testSettingsDialogRestoresTiffCompressionDefaults() {
  SettingsDialog dialog;
  auto* bwCompression = dialog.findChild<QComboBox*>(QStringLiteral("tiffCompressionBWBox"));
  auto* colorCompression = dialog.findChild<QComboBox*>(QStringLiteral("tiffCompressionColorBox"));
  auto* restoreBwButton = dialog.findChild<QToolButton*>(QStringLiteral("restoreTiffCompressionBWButton"));
  auto* restoreColorButton = dialog.findChild<QToolButton*>(QStringLiteral("restoreTiffCompressionColorButton"));

  QVERIFY(bwCompression);
  QVERIFY(colorCompression);
  QVERIFY(restoreBwButton);
  QVERIFY(restoreColorButton);

  bwCompression->setCurrentIndex(0);
  colorCompression->setCurrentIndex(0);
  QTest::mouseClick(restoreBwButton, Qt::LeftButton);
  QTest::mouseClick(restoreColorButton, Qt::LeftButton);

  QCOMPARE(bwCompression->currentData().toInt(), ApplicationSettings::DEFAULT_TIFF_BW_COMPRESSION);
  QCOMPARE(colorCompression->currentData().toInt(), ApplicationSettings::DEFAULT_TIFF_COLOR_COMPRESSION);
}

void TestUxQt::testSettingsDialogSelectsPageNumberOcrModel() {
  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const QString originalModel = settings.getPageNumberOcrModel();
  const QString originalHost = settings.getOllamaHost();
  const int originalPort = settings.getOllamaPort();
  const int originalTimeout = settings.getPageNumberOcrTimeoutSeconds();
  const QStringList originalModels = settings.getOllamaModels();
  settings.setOllamaModels({QStringLiteral("qwen3-vl:2b"), QStringLiteral("qwen3-vl:4b")});

  SettingsDialog dialog;
  auto* modelBox = dialog.findChild<QComboBox*>(QStringLiteral("pageNumberOcrModelBox"));
  auto* hostEdit = dialog.findChild<QLineEdit*>(QStringLiteral("ollamaHostEdit"));
  auto* portBox = dialog.findChild<QSpinBox*>(QStringLiteral("ollamaPortSB"));
  auto* timeoutBox = dialog.findChild<QSpinBox*>(QStringLiteral("pageNumberOcrTimeoutSB"));
  QVERIFY(modelBox);
  QVERIFY(hostEdit);
  QVERIFY(portBox);
  QVERIFY(timeoutBox);
  QCOMPARE(modelBox->currentData().toString(), originalModel);
  QCOMPARE(hostEdit->text(), originalHost);
  QCOMPARE(portBox->value(), originalPort);
  QCOMPARE(timeoutBox->value(), originalTimeout);

  const int modelIndex = modelBox->findData(QStringLiteral("qwen3-vl:4b"));
  QVERIFY(modelIndex >= 0);
  modelBox->setCurrentIndex(modelIndex);
  hostEdit->setText(QStringLiteral("localhost"));
  portBox->setValue(11435);
  timeoutBox->setValue(25);
  dialog.accept();
  QCOMPARE(settings.getPageNumberOcrModel(), QStringLiteral("qwen3-vl:4b"));
  QCOMPARE(settings.getOllamaHost(), QStringLiteral("localhost"));
  QCOMPARE(settings.getOllamaPort(), 11435);
  QCOMPARE(settings.getPageNumberOcrTimeoutSeconds(), 25);

  QVERIFY(settings.setPageNumberOcrModel(originalModel));
  QVERIFY(settings.setOllamaHost(originalHost));
  QVERIFY(settings.setOllamaPort(originalPort));
  QVERIFY(settings.setPageNumberOcrTimeoutSeconds(originalTimeout));
  settings.setOllamaModels(originalModels);
}

void TestUxQt::testSettingsDialogDiscoversOllamaModels() {
  QTcpServer server;
  QVERIFY(server.listen(QHostAddress::LocalHost, 0));
  const QByteArray responseBody = R"({"models":[{"name":"qwen3-vl:8b"}]})";
  connect(&server, &QTcpServer::newConnection, &server, [&server, responseBody] {
    QTcpSocket* const socket = server.nextPendingConnection();
    connect(socket, &QTcpSocket::readyRead, socket, [socket, responseBody] {
      socket->readAll();
      QByteArray response = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: ";
      response += QByteArray::number(responseBody.size());
      response += "\r\nConnection: close\r\n\r\n";
      response += responseBody;
      socket->write(response);
      socket->disconnectFromHost();
    });
  });

  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const QStringList originalModels = settings.getOllamaModels();
  SettingsDialog dialog;
  auto* hostEdit = dialog.findChild<QLineEdit*>(QStringLiteral("ollamaHostEdit"));
  auto* portBox = dialog.findChild<QSpinBox*>(QStringLiteral("ollamaPortSB"));
  auto* tabWidget = dialog.findChild<QTabWidget*>(QStringLiteral("tabWidget"));
  auto* modelBox = dialog.findChild<QComboBox*>(QStringLiteral("pageNumberOcrModelBox"));
  auto* statusLabel = dialog.findChild<QLabel*>(QStringLiteral("ollamaModelsStatusLabel"));
  QVERIFY(hostEdit);
  QVERIFY(portBox);
  QVERIFY(tabWidget);
  QVERIFY(modelBox);
  QVERIFY(statusLabel);

  hostEdit->setText(QStringLiteral("127.0.0.1"));
  portBox->setValue(server.serverPort());
  tabWidget->setCurrentWidget(dialog.findChild<QWidget*>(QStringLiteral("pageNumberOcrTab")));
  QTRY_VERIFY(statusLabel->text().contains(QStringLiteral("Found 1 installed model")));
  QCOMPARE(modelBox->findData(QStringLiteral("qwen3-vl:8b")) >= 0, true);
  QCOMPARE(settings.getOllamaModels(), QStringList{QStringLiteral("qwen3-vl:8b")});
  settings.setOllamaModels(originalModels);
}

void TestUxQt::testPageNumberOcrUsesConfiguredTimeout() {
  QTcpServer server;
  QVERIFY(server.listen(QHostAddress::LocalHost, 0));
  connect(&server, &QTcpServer::newConnection, &server, [&server] {
    QTcpSocket* const socket = server.nextPendingConnection();
    connect(socket, &QTcpSocket::readyRead, socket, [socket] { socket->readAll(); });
  });

  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const QString originalHost = settings.getOllamaHost();
  const int originalPort = settings.getOllamaPort();
  const int originalTimeout = settings.getPageNumberOcrTimeoutSeconds();
  struct RestoreOllamaSettings {
    ApplicationSettings& settings;
    QString host;
    int port;
    int timeout;
    ~RestoreOllamaSettings() {
      settings.setOllamaHost(host);
      settings.setOllamaPort(port);
      settings.setPageNumberOcrTimeoutSeconds(timeout);
    }
  } restore{settings, originalHost, originalPort, originalTimeout};

  QVERIFY(settings.setOllamaHost(QStringLiteral("127.0.0.1")));
  QVERIFY(settings.setOllamaPort(server.serverPort()));
  QVERIFY(settings.setPageNumberOcrTimeoutSeconds(1));

  QImage image(8, 8, QImage::Format_RGB32);
  image.fill(Qt::white);
  std::vector<page_number::OcrCandidate> candidates;
  QString errorMessage;
  QElapsedTimer timer;
  timer.start();
  QVERIFY(!page_number::OcrEngine::recognizeOllama(image, QStringLiteral("qwen3-vl:2b"), &candidates, &errorMessage));
  QVERIFY(errorMessage.contains(QStringLiteral("timed out after 1 seconds")));
  QVERIFY(timer.elapsed() >= 900);
}

void TestUxQt::testPageNumberManualOverrideCanBeCleared() {
  auto settings = std::make_shared<page_number::Settings>();
  auto pages = std::make_shared<ProjectPages>();
  const PageSelectionAccessor pageSelectionAccessor(nullptr);
  const PageId pageId;
  settings->setOcrResult(pageId, QStringLiteral("8"), 90.0, QRectF(), QString(), settings->configurationRevision());
  QVERIFY(settings->setManualNumber(pageId, QStringLiteral("7")));

  page_number::OptionsWidget widget(settings, pages, pageSelectionAccessor);
  widget.preUpdateUI(pageId);
  widget.show();

  auto* manualNumber = widget.findChild<QLineEdit*>(QStringLiteral("confirmedPageNumberEdit"));
  QVERIFY(manualNumber);
  QCOMPARE(manualNumber->text(), QStringLiteral("7"));
  manualNumber->setFocus();
  manualNumber->selectAll();
  QTest::keyClick(manualNumber, Qt::Key_Backspace);
  QCOMPARE(manualNumber->text(), QString());
  QTest::keyClick(manualNumber, Qt::Key_Return);

  QVERIFY(settings->pageResult(pageId).manualNumber.isEmpty());
  QCOMPARE(settings->displayNumberForPage(pageId), QStringLiteral("8"));
}

void TestUxQt::testPageNumberRecognitionIsManualByDefaultAndCanBeRequested() {
  auto settings = std::make_shared<page_number::Settings>();
  auto pages = std::make_shared<ProjectPages>();
  const PageSelectionAccessor pageSelectionAccessor(std::make_shared<EmptyPageSelectionProvider>());
  const PageId pageId;
  page_number::OptionsWidget widget(settings, pages, pageSelectionAccessor);
  widget.preUpdateUI(pageId);
  widget.resize(270, 700);
  widget.show();
  QApplication::processEvents();

  auto* recognitionGroup = widget.findChild<CollapsibleGroupBox*>(QStringLiteral("pageNumberRecognitionGroup"));
  auto* autoRecognition = widget.findChild<QCheckBox*>(QStringLiteral("automaticPageNumberRecognition"));
  auto* recognizeButton = widget.findChild<QPushButton*>(QStringLiteral("recognizePages"));
  auto* cancelButton = widget.findChild<QPushButton*>(QStringLiteral("cancelPageNumberRecognition"));
  auto* recognitionStatus = widget.findChild<QLabel*>(QStringLiteral("pageNumberRecognitionStatus"));
  auto* processingIndicator = widget.findChild<QLabel*>(QStringLiteral("pageNumberProcessingIndicator"));
  QVERIFY(recognitionGroup);
  QVERIFY(autoRecognition);
  QVERIFY(recognizeButton);
  QVERIFY(cancelButton);
  QVERIFY(recognitionStatus);
  QVERIFY(processingIndicator);
  auto* regionGroup = widget.findChild<CollapsibleGroupBox*>(QStringLiteral("pageNumberSearchRegionGroup"));
  QVERIFY(regionGroup);
  recognitionGroup->setCollapsed(false);
  regionGroup->setCollapsed(false);
  QApplication::processEvents();
  QCOMPARE(widget.width(), 270);
  QVERIFY(processingIndicator->isVisible());
  const QPoint indicatorBottomRight = processingIndicator->mapTo(&widget, processingIndicator->rect().bottomRight());
  QVERIFY(indicatorBottomRight.x() <= widget.rect().right());
  const QList<QDoubleSpinBox*> regionSpins = widget.findChildren<QDoubleSpinBox*>();
  QCOMPARE(regionSpins.size(), 4);
  for (const QDoubleSpinBox* spin : regionSpins) {
    QVERIFY(spin->width() >= 160);
    QCOMPARE(spin->decimals(), 2);
    const QPoint spinBottomRight = spin->mapTo(&widget, spin->rect().bottomRight());
    QVERIFY(spinBottomRight.x() <= widget.rect().right());
  }
  auto* widthLabel = widget.findChild<QLabel*>(QStringLiteral("pageNumberRegionWidthLabel"));
  auto* widthSpin = widget.findChild<QDoubleSpinBox*>(QStringLiteral("pageNumberRegionWidth"));
  auto* heightLabel = widget.findChild<QLabel*>(QStringLiteral("pageNumberRegionHeightLabel"));
  auto* heightSpin = widget.findChild<QDoubleSpinBox*>(QStringLiteral("pageNumberRegionHeight"));
  QVERIFY(widthLabel);
  QVERIFY(widthSpin);
  QVERIFY(heightLabel);
  QVERIFY(heightSpin);
  QCOMPARE(widthLabel->text(), QStringLiteral("Width"));
  QCOMPARE(heightLabel->text(), QStringLiteral("Height"));
  QVERIFY(widthLabel->toolTip().contains(QStringLiteral("Width")));
  QVERIFY(heightLabel->toolTip().contains(QStringLiteral("Height")));
  for (const auto& pair : {qMakePair(widthLabel, widthSpin), qMakePair(heightLabel, heightSpin)}) {
    const int labelCenterY = pair.first->mapTo(&widget, pair.first->rect().center()).y();
    const int spinTopY = pair.second->mapTo(&widget, pair.second->rect().topLeft()).y();
    const int spinBottomY = pair.second->mapTo(&widget, pair.second->rect().bottomLeft()).y();
    QVERIFY(labelCenterY >= spinTopY);
    QVERIFY(labelCenterY <= spinBottomY);
  }
  const QString idleTooltip = processingIndicator->toolTip();
  QVERIFY(!idleTooltip.isEmpty());
  widget.setProcessingActive(true);
  QVERIFY(processingIndicator->toolTip() != idleTooltip);
  widget.setProcessingActive(false);
  QCOMPARE(processingIndicator->toolTip(), idleTooltip);
  QVERIFY(recognizeButton->parentWidget() == recognitionGroup);
  QCOMPARE(recognizeButton->text(), QStringLiteral("Recognize ..."));
  QVERIFY(cancelButton->isHidden());
  QVERIFY(!autoRecognition->isChecked());
  QVERIFY(!settings->automaticRecognitionEnabled());
  QSignalSpy settingsChangedSpy(&widget, &FilterOptionsWidget::projectSettingsChanged);
  QVERIFY(settingsChangedSpy.isValid());
  int recognitionRequestCount = 0;
  connect(&widget, &page_number::OptionsWidget::pageNumberRecognitionRequested, &widget,
          [&recognitionRequestCount, &pageId](const PageId& requestedPage) {
            QCOMPARE(requestedPage, pageId);
            ++recognitionRequestCount;
          });

  autoRecognition->setChecked(true);
  QVERIFY(settings->automaticRecognitionEnabled());
  autoRecognition->setChecked(false);
  QVERIFY(!settings->automaticRecognitionEnabled());
  QCOMPARE(settingsChangedSpy.count(), 2);

  QSignalSpy cancelSpy(&widget, &page_number::OptionsWidget::pageNumberRecognitionCanceled);
  QVERIFY(cancelSpy.isValid());
  recognizeButton->click();
  auto* recognitionDialog = widget.findChild<QDialog*>(QStringLiteral("pageNumberRecognitionDialog"));
  QVERIFY(recognitionDialog);
  auto* buttonBox = recognitionDialog->findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"));
  QVERIFY(buttonBox);
  auto* recognizeDialogButton = buttonBox->button(QDialogButtonBox::Ok);
  QVERIFY(recognizeDialogButton);
  recognizeDialogButton->click();
  QCOMPARE(recognitionRequestCount, 1);
  QCOMPARE(QToolTip::text(), QStringLiteral("Page number OCR queued. You can continue working while it runs."));
  widget.setManualRecognitionActive(true);
  QVERIFY(!recognizeButton->isEnabled());
  QCOMPARE(recognizeButton->text(), QStringLiteral("OCR running..."));
  QVERIFY(!recognitionStatus->isHidden());
  QCOMPARE(recognitionStatus->text(), QStringLiteral("OCR queued or running"));
  QVERIFY(recognitionStatus->toolTip().contains(QStringLiteral("Please wait")));
  QVERIFY(!cancelButton->isHidden());
  cancelButton->click();
  QCOMPARE(cancelSpy.count(), 1);
  widget.setManualRecognitionActive(false);
  QVERIFY(recognizeButton->isEnabled());
  QCOMPARE(recognizeButton->text(), QStringLiteral("Recognize ..."));
  QVERIFY(recognitionStatus->isHidden());
  QVERIFY(cancelButton->isHidden());
  QVERIFY(!settings->shouldRunOcr(pageId, settings->configurationRevision(), settings->regionRevision(pageId), false));
}

void TestUxQt::testPageNumberCandidateEmphasizesNumberWithoutUnavailableText() {
  auto settings = std::make_shared<page_number::Settings>();
  auto pages = std::make_shared<ProjectPages>();
  const PageSelectionAccessor pageSelectionAccessor(nullptr);
  const PageId pageId;
  settings->setOcrResult(pageId, QStringLiteral("11"), -1.0, QRectF(), QString(), settings->configurationRevision());

  page_number::OptionsWidget widget(settings, pages, pageSelectionAccessor);
  widget.preUpdateUI(pageId);

  auto* resultMessage = widget.findChild<QLabel*>(QStringLiteral("pageNumberResultMessage"));
  QVERIFY(resultMessage);
  QCOMPARE(resultMessage->text(), QStringLiteral("OCR candidate: <b><big>11</big></b>"));
  QVERIFY(!resultMessage->text().contains(QStringLiteral("unavailable")));
}

void TestUxQt::testPageNumberImageViewContextMenuAndSpaceShortcut() {
  auto settings = std::make_shared<page_number::Settings>();
  auto pages = std::make_shared<ProjectPages>();
  const PageSelectionAccessor pageSelectionAccessor(nullptr);
  const PageId pageId(ImageId(std::filesystem::path("page-number-shortcuts.tif")));
  page_number::OptionsWidget optionsWidget(settings, pages, pageSelectionAccessor);
  optionsWidget.preUpdateUI(pageId);
  int recognitionRequestCount = 0;
  connect(&optionsWidget, &page_number::OptionsWidget::pageNumberRecognitionRequested, &optionsWidget,
          [&recognitionRequestCount, &pageId](const PageId& requestedPage) {
            QCOMPARE(requestedPage, pageId);
            ++recognitionRequestCount;
          });

  QImage image(20, 20, QImage::Format_RGB32);
  image.fill(Qt::white);
  optionsWidget.setCurrentImageTransform(image.size(), QTransform(), QRectF(0.0, 0.0, 20.0, 20.0));
  const ImageTransformation transformation(QRectF(0.0, 0.0, 20.0, 20.0), Dpi(300, 300));
  QWidget host;
  QVBoxLayout hostLayout(&host);
  QPointer<page_number::ImageView> imageView
      = new page_number::ImageView(image, image, transformation, QRectF(), optionsWidget);
  hostLayout.addWidget(imageView.data());
  host.resize(240, 240);
  host.show();
  imageView->setFocus();

  QTest::keyClick(imageView.data(), Qt::Key_Space);
  QCOMPARE(recognitionRequestCount, 1);

  std::set<PageId> savedPages;
  bool clearOutputDirectory = true;
  int saveRequestCount = 0;
  connect(&optionsWidget, &page_number::OptionsWidget::saveRegionImagesRequested, &optionsWidget,
          [&savedPages, &clearOutputDirectory, &saveRequestCount, &imageView](const std::set<PageId>& requestedPages,
                                                                              const bool clear) {
            savedPages = requestedPages;
            clearOutputDirectory = clear;
            ++saveRequestCount;
            delete imageView.data();
          });
  const auto openContextMenu = [&host, &imageView] {
    const QPoint localPos(10, 10);
    QContextMenuEvent event(QContextMenuEvent::Mouse, localPos, imageView->viewport()->mapToGlobal(localPos));
    QApplication::sendEvent(imageView->viewport(), &event);
    return host.findChild<QMenu*>();
  };

  QMenu* menu = openContextMenu();
  QVERIFY(menu);
  QCOMPARE(QStringList({menu->actions().at(0)->text(), menu->actions().at(1)->text()}),
           QStringList({QStringLiteral("Recognize this page"), QStringLiteral("Save this page")}));
  QCOMPARE(menu->actions().at(0)->shortcut(), QKeySequence(Qt::Key_Space));
  QPointer<QMenu> menuGuard(menu);
  menu->actions().at(0)->trigger();
  QVERIFY(!menu->isVisible());
  QApplication::processEvents();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  QVERIFY(menuGuard.isNull());
  QCOMPARE(recognitionRequestCount, 2);

  menu = openContextMenu();
  QVERIFY(menu);
  menuGuard = menu;
  menu->actions().at(1)->trigger();
  QVERIFY(!menu->isVisible());
  QApplication::processEvents();
  QCOMPARE(savedPages, std::set<PageId>{pageId});
  QCOMPARE(saveRequestCount, 1);
  QVERIFY(!clearOutputDirectory);
  QVERIFY(imageView.isNull());
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  QVERIFY(menuGuard.isNull());
}

void TestUxQt::testPageNumberRegionSaveDialogCanSaveCurrentPageWithoutOcr() {
  auto settings = std::make_shared<page_number::Settings>();
  auto pages = std::make_shared<ProjectPages>();
  const PageSelectionAccessor pageSelectionAccessor(std::make_shared<EmptyPageSelectionProvider>());
  const PageId pageId(ImageId(std::filesystem::path("region-export.tif")));
  QVERIFY(settings->setRegionForPage(pageId, QRectF(0.25, 0.25, 0.5, 0.5)));

  page_number::OptionsWidget widget(settings, pages, pageSelectionAccessor);
  widget.preUpdateUI(pageId);
  QImage sourceImage(8, 8, QImage::Format_RGB32);
  widget.setCurrentImageTransform(sourceImage.size(), QTransform(), QRectF(0.0, 0.0, 8.0, 8.0));

  std::set<PageId> savedPages;
  bool clearOutputDirectory = false;
  connect(&widget, &page_number::OptionsWidget::saveRegionImagesRequested, &widget,
          [&savedPages, &clearOutputDirectory](const std::set<PageId>& pagesToSave, const bool clear) {
            savedPages = pagesToSave;
            clearOutputDirectory = clear;
          });
  auto* saveButton = widget.findChild<QPushButton*>(QStringLiteral("savePageNumberRegion"));
  auto* regionGroup = widget.findChild<CollapsibleGroupBox*>(QStringLiteral("pageNumberSearchRegionGroup"));
  auto* verificationGroup = widget.findChild<CollapsibleGroupBox*>(QStringLiteral("pageNumberVerificationGroup"));
  QVERIFY(regionGroup);
  QVERIFY(verificationGroup);
  QVERIFY(saveButton);
  QVERIFY(saveButton->parentWidget() == regionGroup);
  QVERIFY(saveButton->isEnabled());
  QCOMPARE(saveButton->text(), QStringLiteral("Save region..."));
  saveButton->click();

  auto* dialog = widget.findChild<QDialog*>(QStringLiteral("savePageNumberRegionsDialog"));
  QVERIFY(dialog);
  auto* clearOutputCheckBox = dialog->findChild<QCheckBox*>(QStringLiteral("clearOutputDirectoryCheckBox"));
  QVERIFY(clearOutputCheckBox);
  clearOutputCheckBox->setChecked(true);
  auto* buttonBox = dialog->findChild<QDialogButtonBox*>();
  QVERIFY(buttonBox);
  buttonBox->button(QDialogButtonBox::Ok)->click();

  QCOMPARE(savedPages, std::set<PageId>{pageId});
  QVERIFY(clearOutputDirectory);
  QVERIFY(!settings->pageResult(pageId).processed);
}

void TestUxQt::testPageNumberStatisticsSummarizeProjectResults() {
  const ImageMetadata metadata(QSize(100, 100), Dpi(300, 300));
  std::vector<ImageInfo> images;
  for (int index = 0; index < 6; ++index) {
    images.emplace_back(ImageId(std::filesystem::path("page-number-statistics-" + std::to_string(index) + ".tif")),
                        metadata, 1, false, false);
  }
  auto pages = std::make_shared<ProjectPages>(images, Qt::LeftToRight);
  const PageSequence pageSequence = pages->toPageSequence(PAGE_VIEW);
  std::vector<PageId> pageIds;
  for (const PageInfo& page : pageSequence) {
    pageIds.push_back(page.id());
  }

  auto settings = std::make_shared<page_number::Settings>();
  const std::uint64_t configurationRevision = settings->configurationRevision();
  settings->setOcrResult(pageIds[0], QStringLiteral("1"), 90.0, QRectF(), QString(), configurationRevision);
  settings->setOcrResult(pageIds[1], QStringLiteral("4"), 90.0, QRectF(), QString(), configurationRevision);
  QVERIFY(settings->setManualNumber(pageIds[2], QStringLiteral("5")));
  settings->setOcrResult(pageIds[4], QString(), -1.0, QRectF(), QStringLiteral("OCR failed"), configurationRevision);
  settings->setConfirmedNoNumber(pageIds[5], true);

  const PageSelectionAccessor pageSelectionAccessor(nullptr);
  page_number::OptionsWidget widget(settings, pages, pageSelectionAccessor);
  widget.preUpdateUI(pageIds[0]);

  auto* statisticsGroup = widget.findChild<CollapsibleGroupBox*>(QStringLiteral("pageNumberStatisticsGroup"));
  auto* statistics = widget.findChild<QLabel*>(QStringLiteral("pageNumberStatistics"));
  QVERIFY(statisticsGroup);
  QVERIFY(statistics);
  const QString text = statistics->text();
  QVERIFY(text.contains(QStringLiteral("Recognized: 2")));
  QVERIFY(text.contains(QStringLiteral("Manual: 1")));
  QVERIFY(text.contains(QStringLiteral("Unknown: 1")));
  QVERIFY(text.contains(QStringLiteral("Errors: 1")));
  QVERIFY(text.contains(QStringLiteral("Warnings: 3")));
  QVERIFY(text.contains(QStringLiteral("Missing: 2")));
  QVERIFY(statistics->toolTip().contains(QStringLiteral("OCR recognized: 2")));
}
