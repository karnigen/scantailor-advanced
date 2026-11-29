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
#include <core/PathUtils.h>
#include <core/SettingsStore.h>
#include <filters/page_number/OptionsWidget.h>
#include <filters/page_number/Settings.h>

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QToolButton>
#include <QWidget>
#include <QtTest/QtTest>

#include <filesystem>
#include <memory>

#include "PageSelectionAccessor.h"
#include "ProjectPages.h"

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
  const QStringList originalModels = settings.getOllamaModels();
  settings.setOllamaModels({QStringLiteral("qwen3-vl:2b"), QStringLiteral("qwen3-vl:4b")});

  SettingsDialog dialog;
  auto* modelBox = dialog.findChild<QComboBox*>(QStringLiteral("pageNumberOcrModelBox"));
  auto* hostEdit = dialog.findChild<QLineEdit*>(QStringLiteral("ollamaHostEdit"));
  auto* portBox = dialog.findChild<QSpinBox*>(QStringLiteral("ollamaPortSB"));
  QVERIFY(modelBox);
  QVERIFY(hostEdit);
  QVERIFY(portBox);
  QCOMPARE(modelBox->currentData().toString(), originalModel);
  QCOMPARE(hostEdit->text(), originalHost);
  QCOMPARE(portBox->value(), originalPort);

  const int modelIndex = modelBox->findData(QStringLiteral("qwen3-vl:4b"));
  QVERIFY(modelIndex >= 0);
  modelBox->setCurrentIndex(modelIndex);
  hostEdit->setText(QStringLiteral("localhost"));
  portBox->setValue(11435);
  dialog.accept();
  QCOMPARE(settings.getPageNumberOcrModel(), QStringLiteral("qwen3-vl:4b"));
  QCOMPARE(settings.getOllamaHost(), QStringLiteral("localhost"));
  QCOMPARE(settings.getOllamaPort(), 11435);

  QVERIFY(settings.setPageNumberOcrModel(originalModel));
  QVERIFY(settings.setOllamaHost(originalHost));
  QVERIFY(settings.setOllamaPort(originalPort));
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

  auto* manualNumber = widget.findChild<QLineEdit*>();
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
  const PageSelectionAccessor pageSelectionAccessor(nullptr);
  const PageId pageId;
  page_number::OptionsWidget widget(settings, pages, pageSelectionAccessor);
  widget.preUpdateUI(pageId);

  auto* autoRecognition = widget.findChild<QCheckBox*>(QStringLiteral("automaticPageNumberRecognition"));
  auto* recognizeButton = widget.findChild<QPushButton*>(QStringLiteral("recognizeCurrentPage"));
  QVERIFY(autoRecognition);
  QVERIFY(recognizeButton);
  QVERIFY(!autoRecognition->isChecked());
  QVERIFY(!settings->automaticRecognitionEnabled());
  QSignalSpy settingsChangedSpy(&widget, &FilterOptionsWidget::projectSettingsChanged);
  QVERIFY(settingsChangedSpy.isValid());

  autoRecognition->setChecked(true);
  QVERIFY(settings->automaticRecognitionEnabled());
  autoRecognition->setChecked(false);
  QVERIFY(!settings->automaticRecognitionEnabled());
  QCOMPARE(settingsChangedSpy.count(), 2);

  QTest::mouseClick(recognizeButton, Qt::LeftButton);
  QVERIFY(settings->shouldRunOcr(pageId, settings->configurationRevision(), settings->regionRevision(pageId), false));
}

void TestUxQt::testPageNumberRegionImageCanBeSavedWithoutOcr() {
  auto settings = std::make_shared<page_number::Settings>();
  auto pages = std::make_shared<ProjectPages>();
  const PageSelectionAccessor pageSelectionAccessor(nullptr);
  const PageId pageId(ImageId(std::filesystem::path("region-export.tif")));
  QVERIFY(settings->setRegionForPage(pageId, QRectF(0.25, 0.25, 0.5, 0.5)));

  page_number::OptionsWidget widget(settings, pages, pageSelectionAccessor);
  widget.preUpdateUI(pageId);
  QImage sourceImage(8, 8, QImage::Format_RGB32);
  sourceImage.fill(Qt::white);
  sourceImage.setPixelColor(2, 2, QColor(Qt::red));
  widget.setCurrentImageTransform(sourceImage, QTransform(), QRectF(0.0, 0.0, 8.0, 8.0));

  QImage savedRegion;
  connect(&widget, &page_number::OptionsWidget::saveRegionImageRequested, &widget,
          [&savedRegion](const PageId&, const QImage& image) { savedRegion = image; });
  auto* saveButton = widget.findChild<QPushButton*>(QStringLiteral("savePageNumberRegion"));
  QVERIFY(saveButton);
  QVERIFY(saveButton->isEnabled());
  saveButton->click();

  QCOMPARE(savedRegion.size(), QSize(4, 4));
  QCOMPARE(savedRegion.pixelColor(0, 0), QColor(Qt::red));
  QVERIFY(!settings->pageResult(pageId).processed);
}
