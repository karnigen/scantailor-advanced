// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "tst_ux_qt.h"

#include <CollapsibleGroupBox.h>
#include <ConfigurationDialog.h>
#include <ErrorWidget.h>
#include <ProcessedPagesExporter.h>
#include <SettingsDialog.h>
#include <ThumbnailBase.h>
#include <ThumbnailPixmapCache.h>
#include <ThumbnailViewMode.h>
#include <TiffWriter.h>
#include <core/ApplicationSettings.h>
#include <core/FilterData.h>
#include <core/ImageTransformation.h>
#include <core/NullTaskStatus.h>
#include <core/PathUtils.h>
#include <core/SettingsStore.h>
#include <filters/document_ocr/ApplyDialog.h>
#include <filters/document_ocr/Editor.h>
#include <filters/document_ocr/Filter.h>
#include <filters/document_ocr/OptionsWidget.h>
#include <filters/output/ApplyColorsDialog.h>
#include <filters/output/ChangeDewarpingDialog.h>
#include <filters/output/ChangeDpiDialog.h>
#include <filters/page_layout/Thumbnail.h>
#include <filters/page_number/Filter.h>
#include <filters/page_number/ImageView.h>
#include <filters/page_number/OcrEngine.h>
#include <filters/page_number/OptionsWidget.h>
#include <filters/page_number/RegionCoordinates.h>
#include <filters/page_number/Settings.h>
#include <filters/page_number/Task.h>
#include <filters/select_content/OptionsWidget.h>
#include <filters/select_content/Settings.h>
#include <imageproc/Dpi.h>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDomDocument>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidget>
#include <QtTest/QtTest>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <future>
#include <memory>
#include <stdexcept>

#include "FileNameDisambiguator.h"
#include "ImageInfo.h"
#include "ImageMetadata.h"
#include "OutputFileNameGenerator.h"
#include "PageRange.h"
#include "PageSelectionAccessor.h"
#include "PageSelectionProvider.h"
#include "PageSequence.h"
#include "ProjectPages.h"
#include "ProjectReader.h"
#include "ProjectWriter.h"
#include "SelectedPage.h"

namespace {

class EmptyPageSelectionProvider : public PageSelectionProvider {
 public:
  PageSequence allPages() const override { return {}; }
  std::set<PageId> selectedPages() const override { return {}; }
  std::vector<PageRange> selectedRanges() const override { return {}; }
};

class FixedPageSelectionProvider : public PageSelectionProvider {
 public:
  explicit FixedPageSelectionProvider(PageSequence pages, std::set<PageId> selected = {})
      : m_pages(std::move(pages)), m_selected(std::move(selected)) {}
  PageSequence allPages() const override { return m_pages; }
  std::set<PageId> selectedPages() const override { return m_selected; }
  std::vector<PageRange> selectedRanges() const override { return {}; }

 private:
  PageSequence m_pages;
  std::set<PageId> m_selected;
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

void TestUxQt::testSelectContentRestoreSavedTargets() {
  const QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const ImageMetadata metadata(QSize(100, 100), Dpi(300, 300));
  std::vector<ImageInfo> images;
  for (int i = 0; i < 3; ++i) {
    images.emplace_back(ImageId(core::toFileSystemPath(directory.filePath(QStringLiteral("%1.png").arg(i)))), metadata,
                        1, false, false);
  }
  const auto projectPages = std::make_shared<ProjectPages>(images, Qt::LeftToRight);
  const PageSequence pages = projectPages->toPageSequence(PAGE_VIEW);
  const PageId first = pages.pageAt(0).id();
  const PageId second = pages.pageAt(1).id();
  const PageId third = pages.pageAt(2).id();
  const std::set<PageId> selected{first, second, third};
  const PageSelectionAccessor selection(std::make_shared<FixedPageSelectionProvider>(pages, selected));
  select_content::OptionsWidget widget(std::make_shared<select_content::Settings>(), selection);
  widget.preUpdateUI(pages.pageAt(0));
  widget.setRestoreSavedPageIds({first, second}, {second, third});

  std::set<PageId> restoredPages;
  int restoreRequestCount = 0;
  connect(&widget, &FilterOptionsWidget::restoreSavedRequested, &widget,
          [&restoredPages, &restoreRequestCount](const std::set<PageId>& requestedPages) {
            restoredPages = requestedPages;
            ++restoreRequestCount;
          });

  auto* restoreButton = widget.findChild<QToolButton*>(QStringLiteral("restoreSavedBtn"));
  QVERIFY(restoreButton);
  QVERIFY(restoreButton->isEnabled());
  QMenu* restoreMenu = restoreButton->menu();
  QVERIFY(restoreMenu);
  QCOMPARE(restoreMenu->actions().size(), 3);

  restoreMenu->actions().at(0)->trigger();
  QCOMPARE(restoredPages, std::set<PageId>{first});
  restoreMenu->actions().at(1)->trigger();
  QCOMPARE(restoredPages, std::set<PageId>({first, second}));
  restoreMenu->actions().at(2)->trigger();
  QCOMPARE(restoredPages, std::set<PageId>{second});
  QCOMPARE(restoreRequestCount, 3);
}

void TestUxQt::testPageNumberThumbnailColorsAndMarkers() {
  using page_number::ThumbnailNumber;
  using page_number::ThumbnailState;
  const QRectF pageRect(0.0, 0.0, 100.0, 160.0);
  const ImageTransformation transform(pageRect, Dpi(300, 300));
  const page_layout::Params params(Margins(0.0, 0.0, 0.0, 0.0), pageRect, pageRect, QSizeF(100.0, 160.0),
                                   page_layout::Alignment(), false);
  auto render = [&](const ThumbnailNumber& number, const QSize& size) {
    page_layout::Thumbnail thumbnail({}, QSizeF(size), ImageId(), params, transform, QPolygonF(pageRect), false,
                                     number);
    QImage image(size, QImage::Format_RGB32);
    image.fill(Qt::black);
    QPainter painter(&image);
    thumbnail.paintOverImage(painter, QTransform(), QTransform());
    painter.end();
    return image;
  };
  auto hasColor = [](const QImage& image, const auto& matches) {
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
      for (int x = 0; x < image.width(); ++x) {
        if (matches(image.pixelColor(x, y))) {
          ++count;
        }
      }
    }
    return count > 20;
  };
  const QSize size(100, 174);
  ThumbnailNumber number;
  number.text = "8";
  number.state = ThumbnailState::CurrentOcr;
  QVERIFY(hasColor(render(number, size), [](const QColor& c) {
    return c.blue() > c.red() * 2 && c.blue() > c.green() && c.blue() > 150 && c.red() < 60;
  }));
  number.state = ThumbnailState::Confirmed;
  QVERIFY(hasColor(render(number, size),
                   [](const QColor& c) { return c.green() > c.red() * 2 && c.green() > c.blue() && c.red() < 60; }));
  number.state = ThumbnailState::Manual;
  QVERIFY(hasColor(render(number, size),
                   [](const QColor& c) { return c.red() > c.green() * 2 && c.red() > c.blue() * 2 && c.red() > 150; }));
  number.state = ThumbnailState::StaleOcr;
  QVERIFY(hasColor(render(number, size), [](const QColor& c) {
    return c.red() >= 80 && c.red() <= 120 && qAbs(c.red() - c.green()) < 10 && qAbs(c.red() - c.blue()) < 15;
  }));
  number.state = ThumbnailState::NoOcr;
  number.text = "?";
  QVERIFY(hasColor(render(number, size), [](const QColor& c) {
    return c.red() > c.green() && c.blue() > c.red() && c.green() < 70 && c.blue() > 140;
  }));

  number.state = ThumbnailState::Confirmed;
  number.text = "8";
  for (const QSize& thumbSize : {QSize(100, 174), QSize(35, 70)}) {
    const QImage plain = render(number, thumbSize);
    number.warning = true;
    const QImage warned = render(number, thumbSize);
    number.warning = false;
    int warningPixels = 0;
    int plainWarningPixels = 0;
    int numberPixels = 0;
    const int lowerHalf = 14 + (thumbSize.height() - 14) / 2;
    for (int y = 0; y < thumbSize.height(); ++y) {
      for (int x = 0; x < thumbSize.width(); ++x) {
        const QColor c = warned.pixelColor(x, y);
        const QColor p = plain.pixelColor(x, y);
        if (c.red() > 200 && c.green() > 180 && c.blue() < 150) {
          QVERIFY(y < lowerHalf);
          ++warningPixels;
        }
        if (p.red() > 200 && p.green() > 180 && p.blue() < 150) {
          ++plainWarningPixels;
        }
        if (y >= lowerHalf && c.red() > 220 && c.green() > 220 && c.blue() > 220) {
          ++numberPixels;
        }
      }
    }
    QVERIFY(warningPixels > 3);
    QCOMPARE(plainWarningPixels, 0);
    QVERIFY(numberPixels > 2);
  }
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

void TestUxQt::testDeviationHighlightTooltipUsesMultipleLines() {
  SettingsDialog dialog;
  const auto* highlightDeviation = dialog.findChild<QCheckBox*>(QStringLiteral("highlightDeviationCB"));
  QVERIFY(highlightDeviation);
  const QString tooltip = highlightDeviation->toolTip();
  QVERIFY(tooltip.contains(QLatin1Char('\n')));
  QVERIFY(tooltip.contains(QStringLiteral("deskew angle")));
  QVERIFY(tooltip.contains(QStringLiteral("not a quality score"), Qt::CaseInsensitive));
}

void TestUxQt::testSettingsDialogSelectsPageNumberOcrModel() {
  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const QString originalModel = settings.getPageNumberOcrModel();
  const QString originalHost = settings.getOllamaHost();
  const int originalPort = settings.getOllamaPort();
  const int originalTimeout = settings.getPageNumberOcrTimeoutSeconds();
  const bool originalLocalOnly = settings.isPageNumberOcrLocalOnly();
  const QStringList originalModels = settings.getOllamaModels();
  const QStringList originalLocalModels = settings.getOllamaLocalModels();
  settings.setOllamaModels({QStringLiteral("qwen3-vl:2b"), QStringLiteral("qwen3-vl:4b")});
  settings.setOllamaLocalModels({QStringLiteral("qwen3-vl:2b"), QStringLiteral("qwen3-vl:4b")});
  QVERIFY(settings.setPageNumberOcrLocalOnly(false));

  SettingsDialog dialog;
  auto* modelBox = dialog.findChild<QComboBox*>(QStringLiteral("pageNumberOcrModelBox"));
  auto* localOnlyCheckBox = dialog.findChild<QCheckBox*>(QStringLiteral("pageNumberOcrLocalOnlyCheckBox"));
  auto* hostEdit = dialog.findChild<QLineEdit*>(QStringLiteral("ollamaHostEdit"));
  auto* portBox = dialog.findChild<QSpinBox*>(QStringLiteral("ollamaPortSB"));
  auto* timeoutBox = dialog.findChild<QSpinBox*>(QStringLiteral("pageNumberOcrTimeoutSB"));
  QVERIFY(modelBox);
  QVERIFY(localOnlyCheckBox);
  QVERIFY(!localOnlyCheckBox->isChecked());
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
  localOnlyCheckBox->setChecked(true);
  dialog.accept();
  QCOMPARE(settings.getPageNumberOcrModel(), QStringLiteral("qwen3-vl:4b"));
  QCOMPARE(settings.getOllamaHost(), QStringLiteral("localhost"));
  QCOMPARE(settings.getOllamaPort(), 11435);
  QCOMPARE(settings.getPageNumberOcrTimeoutSeconds(), 25);
  QVERIFY(settings.isPageNumberOcrLocalOnly());

  SettingsDialog reopened;
  auto* reopenedLocalOnlyCheckBox = reopened.findChild<QCheckBox*>(QStringLiteral("pageNumberOcrLocalOnlyCheckBox"));
  QVERIFY(reopenedLocalOnlyCheckBox);
  QVERIFY(reopenedLocalOnlyCheckBox->isChecked());

  QVERIFY(settings.setPageNumberOcrModel(originalModel));
  QVERIFY(settings.setOllamaHost(originalHost));
  QVERIFY(settings.setOllamaPort(originalPort));
  QVERIFY(settings.setPageNumberOcrTimeoutSeconds(originalTimeout));
  QVERIFY(settings.setPageNumberOcrLocalOnly(originalLocalOnly));
  settings.setOllamaModels(originalModels);
  settings.setOllamaLocalModels(originalLocalModels);
}

void TestUxQt::testSettingsDialogDiscoversOllamaModels() {
  QTcpServer server;
  QVERIFY(server.listen(QHostAddress::LocalHost, 0));
  const QByteArray responseBody
      = R"({"models":[{"name":"qwen3-vl:8b","size":1000},{"name":"beam:cloud","size":300,"remote_host":"https://ollama.com","remote_model":"beam"}]})";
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
  const QStringList originalLocalModels = settings.getOllamaLocalModels();
  const bool originalLocalOnly = settings.isPageNumberOcrLocalOnly();
  struct Restore {
    ApplicationSettings& settings;
    QStringList models;
    QStringList localModels;
    bool localOnly;
    ~Restore() {
      settings.setOllamaModels(models);
      settings.setOllamaLocalModels(localModels);
      settings.setPageNumberOcrLocalOnly(localOnly);
    }
  } restore{settings, originalModels, originalLocalModels, originalLocalOnly};
  QVERIFY(settings.setPageNumberOcrLocalOnly(true));
  SettingsDialog dialog;
  auto* hostEdit = dialog.findChild<QLineEdit*>(QStringLiteral("ollamaHostEdit"));
  auto* portBox = dialog.findChild<QSpinBox*>(QStringLiteral("ollamaPortSB"));
  auto* tabWidget = dialog.findChild<QTabWidget*>(QStringLiteral("tabWidget"));
  auto* modelBox = dialog.findChild<QComboBox*>(QStringLiteral("pageNumberOcrModelBox"));
  auto* localOnlyCheckBox = dialog.findChild<QCheckBox*>(QStringLiteral("pageNumberOcrLocalOnlyCheckBox"));
  auto* statusLabel = dialog.findChild<QLabel*>(QStringLiteral("ollamaModelsStatusLabel"));
  auto* helpLabel = dialog.findChild<QLabel*>(QStringLiteral("pageNumberOcrHelpLabel"));
  QVERIFY(hostEdit);
  QVERIFY(portBox);
  QVERIFY(tabWidget);
  QVERIFY(modelBox);
  QVERIFY(localOnlyCheckBox);
  QVERIFY(statusLabel);
  QVERIFY(helpLabel);
  QVERIFY(helpLabel->text().contains(QStringLiteral("PaddleOCR-VL-1.6")));
  QVERIFY(helpLabel->text().contains(QStringLiteral("OvisOCR3")));
  QVERIFY(helpLabel->text().contains(QStringLiteral("Review page-number gaps manually.")));

  hostEdit->setText(QStringLiteral("127.0.0.1"));
  portBox->setValue(server.serverPort());
  tabWidget->setCurrentWidget(dialog.findChild<QWidget*>(QStringLiteral("pageNumberOcrTab")));
  QTRY_VERIFY(statusLabel->text().contains(QStringLiteral("Found 1 local model")));
  QVERIFY(localOnlyCheckBox->isChecked());
  QCOMPARE(modelBox->findData(QStringLiteral("qwen3-vl:8b")) >= 0, true);
  QCOMPARE(modelBox->findData(QStringLiteral("beam:cloud")), -1);
  QCOMPARE(settings.getOllamaModels(), (QStringList{QStringLiteral("beam:cloud"), QStringLiteral("qwen3-vl:8b")}));
  QCOMPARE(settings.getOllamaLocalModels(), QStringList{QStringLiteral("qwen3-vl:8b")});
  localOnlyCheckBox->setChecked(false);
  QVERIFY(modelBox->findData(QStringLiteral("beam:cloud")) >= 0);
}

void TestUxQt::testDocumentOcrRasterExportControl() {
  document_ocr::OptionsWidget options;
  auto* exportButton = options.findChild<QPushButton*>(QStringLiteral("documentOcrExportRasters"));
  QVERIFY(exportButton);
  QCOMPARE(exportButton->text(), QStringLiteral("Export PNG…"));
  QVERIFY(exportButton->toolTip().contains(QStringLiteral("out/ocr_input")));
  QVERIFY(!options.findChild<QComboBox*>(QStringLiteral("documentOcrPdfResolution")));

  options.setPageContext({}, QStringLiteral("ces"), {}, -1, QStringLiteral("tesseract"), true, {});
  QVERIFY(exportButton->isEnabled());
  QSignalSpy exportRequested(&options, &document_ocr::OptionsWidget::rasterExportRequested);
  QTest::mouseClick(exportButton, Qt::LeftButton);
  QCOMPARE(exportRequested.size(), 1);
}

void TestUxQt::testDocumentOcrRasterExportWritesPngAtProjectDpi() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QImage input(40, 30, QImage::Format_RGB32);
  input.fill(Qt::black);
  input.setDotsPerMeterX(qRound(300 / 0.0254));
  input.setDotsPerMeterY(qRound(300 / 0.0254));
  const QString processedTiffPath = QDir(directory.path()).filePath(QStringLiteral("processed.tif"));
  QImage processed(40, 30, QImage::Format_RGB32);
  processed.fill(QColor(220, 220, 220));
  processed.setDotsPerMeterX(qRound(300 / 0.0254));
  processed.setDotsPerMeterY(qRound(300 / 0.0254));
  QVERIFY(TiffWriter::writeImage(processedTiffPath, processed));
  const QString outputPath = QDir(directory.path()).filePath(QStringLiteral("page.png"));

  auto filter = std::make_shared<document_ocr::Filter>();
  const auto task = filter->createTask(PageId(), false, std::nullopt, processedTiffPath, outputPath);
  const FilterData data(input);
  NullTaskStatus status;
  const auto result = task->process(status, data, {});
  QVERIFY(result);
  QVERIFY2(result->failureDescription().isEmpty(), qPrintable(result->failureDescription()));

  const QImage exported(outputPath);
  QVERIFY(!exported.isNull());
  QCOMPARE(exported.size(), input.size());
  QCOMPARE(exported.dotsPerMeterX(), input.dotsPerMeterX());
  QCOMPARE(exported.dotsPerMeterY(), input.dotsPerMeterY());
  QCOMPARE(exported.pixelColor(0, 0), processed.pixelColor(0, 0));
}

void TestUxQt::testOutputPdfIncludesOcrTextLayer() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString outputDirectory = QDir(directory.path()).filePath(QStringLiteral("processed"));
  QVERIFY(QDir().mkpath(outputDirectory));
  const OutputFileNameGenerator generator(std::make_shared<FileNameDisambiguator>(),
                                          core::toFileSystemPath(outputDirectory), Qt::LeftToRight);
  const QString sourcePath = QDir(directory.path()).filePath(QStringLiteral("page1.tif"));
  QImage image(20, 30, QImage::Format_RGB32);
  image.fill(Qt::white);
  image.setDotsPerMeterX(qRound(150 / 0.0254));
  image.setDotsPerMeterY(qRound(150 / 0.0254));
  const PageInfo page(PageId(ImageId(core::toFileSystemPath(sourcePath)), PageId::SINGLE_PAGE),
                      ImageMetadata(image.size(), Dpi(150, 150)), 1, false, false);
  QVERIFY(TiffWriter::writeImage(core::toQString(generator.filePathFor(page.id())), image));
  PageSequence pages;
  pages.append(page);

  document_ocr::Page ocrPage;
  document_ocr::Paragraph paragraph;
  paragraph.box = QRect(2, 3, 12, 8);
  paragraph.lines.append(document_ocr::Line{paragraph.box, 0, 0, {{QStringLiteral("searchable"), QRect(2, 3, 12, 8)}}});
  ocrPage.paragraphs.append(paragraph);
  const ProcessedPagesExporter::OcrPageProvider pageProvider
      = [id = page.id(), ocrPage](const PageId& requestedId) -> std::optional<document_ocr::Page> {
    return requestedId == id ? std::optional<document_ocr::Page>(ocrPage) : std::nullopt;
  };
  const QString pdfPath = QDir(directory.path()).filePath(QStringLiteral("searchable.pdf"));
  QString errorMessage;

  QVERIFY2(ProcessedPagesExporter::exportPdf(pages, generator, pdfPath, pageProvider, {}, &errorMessage),
           qPrintable(errorMessage));
  QFile pdfFile(pdfPath);
  QVERIFY(pdfFile.open(QIODevice::ReadOnly));
  QVERIFY(pdfFile.readAll().contains("/Font"));
}

void TestUxQt::testDocumentOcrControls() {
  document_ocr::Editor editor;
  document_ocr::OptionsWidget options;
  auto* recognizePage = options.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizePage"));
  auto* recognizeDoctr = options.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizeDoctr"));
  auto* recognizePero = options.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizePero"));
  auto* recognizeChandra = options.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizeChandra"));
  auto* currentPageLabel = options.findChild<QLabel*>(QStringLiteral("documentOcrThisPageLabel"));
  auto* batchPagesLabel = options.findChild<QLabel*>(QStringLiteral("documentOcrBatchPagesLabel"));
  auto* projectLanguages = options.findChild<QPushButton*>(QStringLiteral("documentOcrProjectLanguages"));
  auto* pageRecognitionButtons = options.findChild<QGridLayout*>(QStringLiteral("documentOcrPageRecognitionButtons"));
  QVERIFY(recognizePage && recognizeDoctr && recognizePero && recognizeChandra && currentPageLabel && batchPagesLabel
          && projectLanguages && pageRecognitionButtons);
  QCOMPARE(pageRecognitionButtons->count(), 4);
  QCOMPARE(pageRecognitionButtons->indexOf(recognizePage), 0);
  QCOMPARE(pageRecognitionButtons->indexOf(recognizeDoctr), 1);
  QCOMPARE(pageRecognitionButtons->indexOf(recognizePero), 2);
  QCOMPARE(pageRecognitionButtons->indexOf(recognizeChandra), 3);
  QCOMPARE(currentPageLabel->text(), QStringLiteral("This page:"));
  QCOMPARE(batchPagesLabel->text(), QStringLiteral("Choose pages:"));
  QCOMPARE(projectLanguages->text(), QStringLiteral("Tesseract languages: not set…"));
  QCOMPARE(recognizePage->text(), QStringLiteral("Tesseract"));
  QCOMPARE(recognizeDoctr->text(), QStringLiteral("docTR"));
  QCOMPARE(recognizePero->text(), QStringLiteral("PERO"));
  QCOMPARE(recognizeChandra->text(), QStringLiteral("Chandra"));
  QVERIFY(options.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizeParagraph")));
  QVERIFY(options.findChild<QCheckBox*>(QStringLiteral("documentOcrConfirmed")));
  QVERIFY(!editor.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizePage")));
  QVERIFY(!editor.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizeParagraph")));
  QVERIFY(!editor.findChild<QCheckBox*>(QStringLiteral("documentOcrConfirmed")));
  QVERIFY(editor.findChild<QComboBox*>(QStringLiteral("documentOcrParagraphs")));
  QVERIFY(editor.findChild<QTreeWidget*>(QStringLiteral("documentOcrWords")));
  auto* pageGroup = options.findChild<CollapsibleGroupBox*>(QStringLiteral("documentOcrPageGroup"));
  auto* paragraphGroup = options.findChild<CollapsibleGroupBox*>(QStringLiteral("documentOcrParagraphGroup"));
  auto* reviewGroup = options.findChild<CollapsibleGroupBox*>(QStringLiteral("documentOcrReviewGroup"));
  QVERIFY(pageGroup && paragraphGroup && reviewGroup);
  auto* tesseractBatch = options.findChild<QPushButton*>(QStringLiteral("documentOcrBatchRecognize"));
  auto* doctrBatch = options.findChild<QPushButton*>(QStringLiteral("documentOcrBatchRecognizeDoctr"));
  auto* peroBatch = options.findChild<QPushButton*>(QStringLiteral("documentOcrBatchRecognizePero"));
  auto* chandraBatch = options.findChild<QPushButton*>(QStringLiteral("documentOcrBatchRecognizeChandra"));
  auto* batchButtons = options.findChild<QGridLayout*>(QStringLiteral("documentOcrBatchRecognitionButtons"));
  QVERIFY(tesseractBatch && doctrBatch && peroBatch && chandraBatch && batchButtons);
  QCOMPARE(batchButtons->count(), 4);
  QCOMPARE(batchButtons->indexOf(tesseractBatch), 0);
  QCOMPARE(batchButtons->indexOf(doctrBatch), 1);
  QCOMPARE(batchButtons->indexOf(peroBatch), 2);
  QCOMPARE(batchButtons->indexOf(chandraBatch), 3);
  QCOMPARE(tesseractBatch->text(), QStringLiteral("Tesseract"));
  QCOMPARE(doctrBatch->text(), QStringLiteral("docTR"));
  QCOMPARE(peroBatch->text(), QStringLiteral("PERO"));
  QCOMPARE(chandraBatch->text(), QStringLiteral("Chandra"));
  auto* cancelOcr = options.findChild<QPushButton*>(QStringLiteral("documentOcrCancelRecognition"));
  QVERIFY(cancelOcr && cancelOcr->isHidden());
  QSignalSpy cancelRequested(&options, &document_ocr::OptionsWidget::cancelRecognitionRequested);
  options.setRecognitionCancelable(true, QStringLiteral("docTR"));
  QVERIFY(!cancelOcr->isHidden());
  QCOMPARE(cancelOcr->text(), QStringLiteral("Cancel docTR"));
  cancelOcr->click();
  QCOMPARE(cancelRequested.count(), 1);
  options.setRecognitionCancelable(false);
  pageGroup->setCollapsed(true);
  QVERIFY(pageGroup->isCollapsed());
  QVERIFY(!editor.findChild<QPushButton*>(QStringLiteral("documentOcrGptButton")));
  QVERIFY(!editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareButton")));
  QVERIFY(!editor.findChild<QCheckBox*>(QStringLiteral("documentOcrCompareOverlay")));

  document_ocr::Page statisticsPage;
  statisticsPage.geometryKey = QByteArrayLiteral("current-input");
  statisticsPage.hasRecognitionStatistics = true;
  statisticsPage.recognitionStatistics.otsuAttempted = true;
  statisticsPage.recognitionStatistics.otsuBoxes = 2;
  statisticsPage.recognitionStatistics.totalMilliseconds = 4700;
  document_ocr::Paragraph tesseractParagraph;
  tesseractParagraph.lines.append(document_ocr::Line{
      QRect(0, 0, 20, 10),
      0,
      0,
      {{QStringLiteral("one"), QRect(0, 0, 10, 10)}, {QStringLiteral("two"), QRect(10, 0, 10, 10)}}});
  statisticsPage.paragraphs.append(tesseractParagraph);
  const auto addModelResult = [&statisticsPage](const QString& model, const int wordCount, const qint64 elapsed) {
    document_ocr::OcrModelResult result;
    result.model = model;
    result.geometryKey = statisticsPage.geometryKey;
    result.elapsedMilliseconds = elapsed;
    document_ocr::Paragraph paragraph;
    document_ocr::Line line;
    for (int i = 0; i < wordCount; ++i) {
      line.words.append({QStringLiteral("word"), QRect(i * 10, 0, 10, 10)});
    }
    paragraph.lines.append(line);
    result.paragraphs.append(paragraph);
    statisticsPage.modelResults.emplace(model, std::move(result));
  };
  addModelResult(QStringLiteral("doctr"), 2, 1234);
  addModelResult(QStringLiteral("pero"), 1, 46);
  document_ocr::OcrModelResult chandra;
  chandra.model = QStringLiteral("chandra");
  chandra.geometryKey = statisticsPage.geometryKey;
  chandra.markdown = QStringLiteral("recognized text");
  chandra.elapsedMilliseconds = 2350;
  statisticsPage.modelResults.emplace(chandra.model, chandra);
  auto* runStatistics = options.findChild<QLabel*>(QStringLiteral("documentOcrRunStatistics"));
  QVERIFY(runStatistics);
  options.setPageContext(statisticsPage, QStringLiteral("ces"), {QStringLiteral("ces")}, -1,
                         QStringLiteral("tesseract"), true, {});
  QCOMPARE(runStatistics->text(), QStringLiteral("Tesseract: 2 word boxes; 4.7 s.\n"
                                                 "docTR: 2 word boxes; 1.2 s.\n"
                                                 "PERO: 1 word box; 46 ms.\n"
                                                 "Chandra: 2.4 s."));
  statisticsPage.modelResults.at(QStringLiteral("chandra")).geometryKey = QByteArrayLiteral("old-input");
  options.setPageContext(statisticsPage, QStringLiteral("ces"), {QStringLiteral("ces")}, -1,
                         QStringLiteral("tesseract"), true, {});
  QVERIFY(runStatistics->text().endsWith(QStringLiteral("Chandra: 2.4 s. (saved for a different OCR input)")));
}

void TestUxQt::testDocumentOcrChandraPageRefresh() {
  document_ocr::Editor editor;
  document_ocr::OptionsWidget options;
  connect(&editor, &document_ocr::Editor::pageControlsChanged, &options, &document_ocr::OptionsWidget::setPageContext);
  const PageId pageId(ImageId("page.tif"));
  const PageId otherPageId(ImageId("other.tif"));
  const QByteArray geometry = QByteArrayLiteral("current-input");
  QImage image(100, 100, QImage::Format_RGB32);
  image.fill(Qt::white);
  document_ocr::Page page;
  page.geometryKey = geometry;
  document_ocr::Paragraph paragraph;
  paragraph.box = QRect(5, 5, 80, 30);
  paragraph.lines.append(document_ocr::Line{paragraph.box, 0, 0, {{QStringLiteral("text"), paragraph.box}}});
  page.paragraphs.append(paragraph);
  editor.display(image, page, geometry, QStringLiteral("ces"), {QStringLiteral("ces")}, {}, {}, pageId);
  auto* words = editor.findChild<QTreeWidget*>(QStringLiteral("documentOcrWords"));
  auto* runStatistics = options.findChild<QLabel*>(QStringLiteral("documentOcrRunStatistics"));
  QVERIFY(words && words->topLevelItem(0) && words->topLevelItem(0)->child(0) && runStatistics);
  words->setCurrentItem(words->topLevelItem(0)->child(0));
  document_ocr::Page updated = page;
  document_ocr::OcrModelResult chandra;
  chandra.model = QStringLiteral("chandra");
  chandra.geometryKey = geometry;
  chandra.elapsedMilliseconds = 2350;
  chandra.markdown = QStringLiteral("recognized text");
  updated.modelResults.emplace(chandra.model, chandra);
  editor.refreshChandraPage(otherPageId, updated, geometry);
  QVERIFY(!runStatistics->text().contains(QStringLiteral("Chandra")));
  editor.refreshChandraPage(pageId, updated, QByteArrayLiteral("other-input"));
  QVERIFY(!runStatistics->text().contains(QStringLiteral("Chandra")));
  editor.refreshChandraPage(pageId, updated, geometry);
  QCOMPARE(runStatistics->text(), QStringLiteral("Chandra: 2.4 s."));
  QVERIFY(words->currentItem() && words->currentItem()->text(0) == QStringLiteral("text"));
  document_ocr::Page edited;
  connect(&editor, &document_ocr::Editor::edited, &editor,
          [&edited](const document_ocr::Page& value) { edited = value; });
  editor.setPageConfirmed(true);
  QVERIFY(edited.confirmed);
  QVERIFY(edited.modelResults.find(QStringLiteral("chandra")) != edited.modelResults.end());
}

void TestUxQt::testDocumentOcrComparisonIsReadOnly() {
  document_ocr::Editor editor;
  QImage image(100, 100, QImage::Format_RGB32);
  image.fill(Qt::white);
  const QRect box(5, 5, 80, 30);
  document_ocr::Paragraph paragraph;
  paragraph.box = box;
  paragraph.lines.append(document_ocr::Line{box, 0, 0, {{QStringLiteral("edited"), box}}});
  document_ocr::Page page;
  page.geometryKey = QByteArrayLiteral("current");
  page.paragraphs.append(paragraph);
  auto original = page.paragraphs;
  original.first().lines.first().words.first().text = QStringLiteral("tesseract");
  auto alternative = page.paragraphs;
  alternative.first().lines.first().words.first().text = QStringLiteral("doctr");
  document_ocr::OcrModelResult tesseractResult;
  tesseractResult.geometryKey = page.geometryKey;
  tesseractResult.paragraphs = original;
  document_ocr::OcrModelResult doctrResult;
  doctrResult.geometryKey = page.geometryKey;
  doctrResult.paragraphs = alternative;
  page.modelResults.emplace(QStringLiteral("tesseract"), tesseractResult);
  page.modelResults.emplace(QStringLiteral("doctr"), doctrResult);
  document_ocr::Page changedPage;
  bool changed = false;
  connect(&editor, &document_ocr::Editor::edited, &editor, [&](const document_ocr::Page& edited) {
    changedPage = edited;
    changed = true;
  });
  editor.display(image, page, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {});
  auto* words = editor.findChild<QTreeWidget*>(QStringLiteral("documentOcrWords"));
  auto* compare = editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"));
  QVERIFY(words && words->topLevelItem(0) && words->topLevelItem(0)->child(0));
  QVERIFY(compare && compare->isEnabled());
  words->setCurrentItem(words->topLevelItem(0)->child(0));
  compare->click();
  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* tesseractView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareTesseract"));
  auto* doctrView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareDoctr"));
  auto* editedView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareEdited"));
  auto* issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* apply = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
  QVERIFY(tesseractView && doctrView && editedView && issues && apply);
  QCOMPARE(tesseractView->toPlainText(), QStringLiteral("tesseract"));
  QCOMPARE(doctrView->toPlainText(), QStringLiteral("doctr"));
  QCOMPARE(editedView->toPlainText(), QStringLiteral("edited"));
  QVERIFY(!tesseractView->extraSelections().isEmpty());
  QVERIFY(!doctrView->extraSelections().isEmpty());
  QVERIFY(!editedView->extraSelections().isEmpty());
  QCOMPARE(issues->count(), 1);
  QVERIFY(apply->isEnabled());
  QVERIFY(apply->text().contains(QStringLiteral("Approve current output text")));
  QTextCursor cursor = doctrView->textCursor();
  cursor.select(QTextCursor::Document);
  doctrView->setTextCursor(cursor);
  QVERIFY(apply->isEnabled());
  QVERIFY(!changed);

  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  document_ocr::Page stalePage = page;
  stalePage.modelResults.at(QStringLiteral("doctr")).geometryKey = QByteArrayLiteral("old");
  editor.display(image, stalePage, stalePage.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {});
  words->setCurrentItem(words->topLevelItem(0)->child(0));
  compare->click();
  dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  doctrView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareDoctr"));
  apply = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
  QVERIFY(doctrView && apply);
  cursor = doctrView->textCursor();
  cursor.select(QTextCursor::Document);
  doctrView->setTextCursor(cursor);
  QVERIFY(apply->isEnabled());
  QVERIFY(apply->text().contains(QStringLiteral("Approve current output text")));
}

void TestUxQt::testDocumentOcrComparisonCanInspectUnflaggedWord() {
  document_ocr::Editor editor;
  QImage image(100, 100, QImage::Format_RGB32);
  image.fill(Qt::white);
  const QRect box(10, 10, 50, 25);
  document_ocr::Paragraph paragraph;
  paragraph.box = box;
  paragraph.lines.append(document_ocr::Line{box, 0, 0, {{QStringLiteral("same"), box}}});
  document_ocr::Page page;
  page.geometryKey = QByteArrayLiteral("current");
  page.rasterSize = image.size();
  page.paragraphs.append(paragraph);
  document_ocr::OcrModelResult tesseract;
  tesseract.geometryKey = page.geometryKey;
  tesseract.rasterSize = image.size();
  tesseract.paragraphs = page.paragraphs;
  page.modelResults.emplace(QStringLiteral("tesseract"), tesseract);
  page.modelResults.emplace(QStringLiteral("doctr"), tesseract);

  editor.display(image, page, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {});
  editor.show();
  QCoreApplication::processEvents();
  auto* words = editor.findChild<QTreeWidget*>(QStringLiteral("documentOcrWords"));
  QVERIFY(words && words->topLevelItem(0) && words->topLevelItem(0)->child(0));
  words->topLevelItem(0)->setExpanded(true);
  QCoreApplication::processEvents();
  QCOMPARE(words->contextMenuPolicy(), Qt::CustomContextMenu);
  auto* item = words->topLevelItem(0)->child(0);
  const QPoint point = words->visualItemRect(item).center();
  QVERIFY(words->itemAt(point));
  QVERIFY(words->itemAt(point)->parent());
  bool openedAction = false;
  QTimer::singleShot(0, &editor, [&editor, &openedAction] {
    auto* menu = editor.findChild<QMenu*>(QStringLiteral("documentOcrWordContextMenu"));
    if (menu) {
      if (auto* action = menu->findChild<QAction*>(QStringLiteral("documentOcrCompareSelectedWord"))) {
        openedAction = true;
        action->trigger();
      }
    }
  });
  QVERIFY(QMetaObject::invokeMethod(words, "customContextMenuRequested", Qt::DirectConnection, Q_ARG(QPoint, point)));
  QVERIFY(openedAction);

  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* summary = dialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewSummary"));
  QVERIFY(issues && summary);
  QCOMPARE(issues->count(), 1);
  QVERIFY(issues->item(0)->text().contains(QStringLiteral("Manual inspection")));
  QVERIFY(summary->text().contains(QStringLiteral("Potential differences on this page: 0")));
  QVERIFY(summary->text().contains(QStringLiteral("To review: 0")));

  dialog->accept();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  QCoreApplication::processEvents();
  auto* pageView = editor.findChild<QGraphicsView*>(QStringLiteral("documentOcrPageView"));
  QVERIFY(pageView);
  const QPoint pagePoint = pageView->mapFromScene(QPointF(box.center()));
  openedAction = false;
  QTimer::singleShot(0, &editor, [&editor, &openedAction] {
    auto* menu = editor.findChild<QMenu*>(QStringLiteral("documentOcrWordContextMenu"));
    if (menu) {
      if (auto* action = menu->findChild<QAction*>(QStringLiteral("documentOcrCompareSelectedWord"))) {
        openedAction = true;
        action->trigger();
      }
    }
  });
  QContextMenuEvent contextEvent(QContextMenuEvent::Mouse, pagePoint, pageView->viewport()->mapToGlobal(pagePoint));
  QCoreApplication::sendEvent(pageView->viewport(), &contextEvent);
  QVERIFY(openedAction);
  QVERIFY(editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog")));
}

void TestUxQt::testDocumentOcrComparisonFollowsChandra() {
  document_ocr::Editor editor;
  QImage image(100, 1000, QImage::Format_RGB32);
  image.fill(Qt::white);
  const QRect box(5, 750, 80, 30);
  document_ocr::Paragraph paragraph;
  paragraph.box = image.rect();
  for (int i = 0; i < 60; ++i) {
    const QRect fillerBox(5, 5 + i * 12, 30, 8);
    paragraph.lines.append(document_ocr::Line{fillerBox, 0, 0, {{"filler", fillerBox}}});
  }
  paragraph.lines.append(document_ocr::Line{
      box, 0, 0, {{"do", QRect(5, 750, 20, 20)}, {"wrong", QRect(30, 750, 20, 20)}, {"vody", QRect(55, 750, 20, 20)}}});
  document_ocr::Page page;
  page.geometryKey = QByteArrayLiteral("current");
  page.paragraphs = {paragraph};
  document_ocr::OcrModelResult tesseract;
  tesseract.geometryKey = page.geometryKey;
  tesseract.paragraphs = page.paragraphs;
  page.modelResults.emplace(QStringLiteral("tesseract"), tesseract);
  document_ocr::OcrModelResult doctr = tesseract;
  doctr.paragraphs[0].lines[0].words[0].text = QStringLiteral("different");
  page.modelResults.emplace(QStringLiteral("doctr"), doctr);
  const QString markdown = QStringLiteral("noise recovered\r\n").repeated(80)
                           + QStringLiteral("Do [recovered](https://example.invalid/recovered) vody.");
  document_ocr::OcrModelResult chandra;
  chandra.geometryKey = page.geometryKey;
  chandra.markdown = markdown;
  page.modelResults.emplace(QStringLiteral("chandra"), chandra);
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("page.md"));
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write(markdown.toUtf8()), qint64(markdown.toUtf8().size()));
  file.close();

  editor.display(image, page, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {}, path);
  editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* chandraView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareChandra"));
  auto* outputView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareEdited"));
  auto* status = dialog->findChild<QLabel*>(QStringLiteral("documentOcrChandraStatus"));
  auto* currentOutput = dialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewCurrentOutput"));
  QVERIFY(issues && chandraView && outputView && status && currentOutput);
  QCOMPARE(issues->count(), 2);
  QCOMPARE(currentOutput->property("ocrRawText").toString(), QStringLiteral("filler"));
  QTRY_VERIFY(issues->hasFocus());
  QVERIFY(status->text().contains(QStringLiteral("Could not locate")));
  QVERIFY(!chandraView->textCursor().hasSelection());
  if (const QScreen* screen = dialog->screen()) {
    const QSize available = screen->availableGeometry().size();
    QVERIFY(dialog->width() <= available.width());
    QVERIFY(dialog->height() <= available.height());
    QVERIFY(dialog->width() >= std::min(1600, available.width() * 8 / 10));
    QVERIFY(dialog->height() >= std::min(1000, available.height() * 8 / 10));
  }
  QTest::keyClick(issues, Qt::Key_Down);
  QCOMPARE(issues->currentRow(), 1);
  QCoreApplication::processEvents();
  QCOMPARE(currentOutput->property("ocrRawText").toString(), QStringLiteral("wrong"));
  QVERIFY(!outputView->textCursor().hasSelection());
  QCOMPARE(outputView->extraSelections().last().cursor.selectedText(), QStringLiteral("wrong"));
  QVERIFY(outputView->verticalScrollBar()->value() > 0);
  QVERIFY(!chandraView->textCursor().hasSelection());
  QCOMPARE(chandraView->extraSelections().last().cursor.selectedText(), QStringLiteral("recovered"));
  QCOMPARE(chandraView->extraSelections().last().cursor.selectionStart(),
           int(chandraView->toPlainText().indexOf(QStringLiteral("[recovered]")) + 1));
  QVERIFY(chandraView->verticalScrollBar()->value() > 0);
  QVERIFY(!status->text().contains(QStringLiteral("Could not locate")));
  issues->setCurrentRow(0);
  QCOMPARE(currentOutput->property("ocrRawText").toString(), QStringLiteral("filler"));
  QVERIFY(!chandraView->textCursor().hasSelection());
  QVERIFY(status->text().contains(QStringLiteral("Could not locate")));
  issues->setCurrentRow(-1);
  QVERIFY(currentOutput->property("ocrRawText").toString().isEmpty());

  document_ocr::Editor initialEditor;
  document_ocr::Page initialPage = page;
  initialPage.modelResults.erase(QStringLiteral("doctr"));
  initialEditor.display(image, initialPage, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {}, path);
  initialEditor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* initialDialog = initialEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(initialDialog);
  auto* initialView = initialDialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareChandra"));
  auto* initialOutput = initialDialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareEdited"));
  QVERIFY(initialView && initialOutput);
  QCoreApplication::processEvents();
  QVERIFY(!initialView->textCursor().hasSelection());
  QCOMPARE(initialView->extraSelections().last().cursor.selectedText(), QStringLiteral("recovered"));
  QVERIFY(initialView->verticalScrollBar()->value() > 0);
  QVERIFY(!initialOutput->textCursor().hasSelection());
  QCOMPARE(initialOutput->extraSelections().last().cursor.selectedText(), QStringLiteral("wrong"));
  QVERIFY(initialOutput->verticalScrollBar()->value() > 0);
}

void TestUxQt::testDocumentOcrComparisonRepeatedContext() {
  const QByteArray geometry = QByteArrayLiteral("current");
  QImage image(900, 60, QImage::Format_RGB32);
  image.fill(Qt::white);
  const QStringList words{"určené", "pro",     "vodu",     "a", "přehřátou", "průřez",
                          "pro",    "tepelné", "neutrony", "a", "dobrá"};
  document_ocr::Paragraph paragraph;
  paragraph.box = image.rect();
  document_ocr::Line line;
  line.box = image.rect();
  for (int i = 0; i < words.size(); ++i) {
    line.words.append({words[i], QRect(5 + i * 75, 5, 65, 20)});
  }
  paragraph.lines.append(line);
  document_ocr::Page page;
  page.geometryKey = geometry;
  page.paragraphs = {paragraph};
  document_ocr::OcrModelResult result;
  result.geometryKey = geometry;
  result.paragraphs = {paragraph};
  page.modelResults.emplace(QStringLiteral("tesseract"), result);
  page.modelResults.emplace(QStringLiteral("pero"), result);
  result.paragraphs[0].lines[0].words[0].text = QStringLiteral("urcene");
  page.modelResults.emplace(QStringLiteral("doctr"), result);
  const QString markdown = words.join(QLatin1Char(' '));
  document_ocr::OcrModelResult chandra;
  chandra.geometryKey = geometry;
  chandra.markdown = markdown;
  page.modelResults.emplace(QStringLiteral("chandra"), chandra);
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("page.md"));
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write(markdown.toUtf8()), qint64(markdown.toUtf8().size()));
  file.close();

  document_ocr::Editor editor;
  editor.display(image, page, geometry, QStringLiteral("ces"), {QStringLiteral("ces")}, {}, path);
  editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* output = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareEdited"));
  QVERIFY(issues && output);
  QVERIFY(issues->findItems(QStringLiteral("vodu"), Qt::MatchExactly).isEmpty());
  QVERIFY(issues->findItems(QStringLiteral("tepelné"), Qt::MatchExactly).isEmpty());
  QVERIFY(!issues->findItems(QStringLiteral("určené"), Qt::MatchExactly).isEmpty());
  for (const auto& selection : output->extraSelections()) {
    QVERIFY(selection.cursor.selectedText() != QStringLiteral("vodu"));
  }
}

void TestUxQt::testDocumentOcrComparisonSegmentedReadings() {
  ApplicationSettings& appSettings = ApplicationSettings::getInstance();
  const QPointF originalOverlayOffset = appSettings.getDocumentOcrOutputTextOffsetRatio();
  struct RestoreOverlayOffset {
    ApplicationSettings& settings;
    QPointF offset;
    ~RestoreOverlayOffset() { settings.setDocumentOcrOutputTextOffsetRatio(offset); }
  } restoreOverlayOffset{appSettings, originalOverlayOffset};
  appSettings.setDocumentOcrOutputTextOffsetRatio({});

  const QByteArray geometry = QByteArrayLiteral("current");
  QImage image(1600, 900, QImage::Format_RGB32);
  image.fill(Qt::white);
  const QRect bounds = image.rect();
  document_ocr::Paragraph paragraph;
  paragraph.box = bounds;
  paragraph.lines.append(document_ocr::Line{bounds,
                                            0,
                                            0,
                                            {{"páru", QRect(5, 5, 30, 20)},
                                             {"do", QRect(40, 5, 20, 20)},
                                             {"teplot", QRect(65, 5, 40, 20)},
                                             {"500", QRect(110, 5, 30, 20)},
                                             {"C.", QRect(142, 5, 10, 20)},
                                             {"Preměna", QRect(160, 5, 50, 20)}}});
  document_ocr::Page page;
  page.geometryKey = geometry;
  page.paragraphs = {paragraph};
  document_ocr::OcrModelResult split;
  split.geometryKey = geometry;
  split.paragraphs = {paragraph};
  page.modelResults.emplace(QStringLiteral("tesseract"), split);
  page.modelResults.emplace(QStringLiteral("pero"), split);
  document_ocr::OcrModelResult joined = split;
  auto& joinedWords = joined.paragraphs[0].lines[0].words;
  joinedWords[3] = {QStringLiteral("500°C."), QRect(110, 5, 42, 20)};
  joinedWords.removeAt(4);
  page.modelResults.emplace(QStringLiteral("doctr"), joined);
  const QString markdown = QStringLiteral("páru do teplot 500°C. Preměna");
  document_ocr::OcrModelResult chandra;
  chandra.geometryKey = geometry;
  chandra.markdown = markdown;
  page.modelResults.emplace(QStringLiteral("chandra"), chandra);
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("group.md"));
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write(markdown.toUtf8()), qint64(markdown.toUtf8().size()));
  file.close();

  QWidget host;
  auto* hostLayout = new QHBoxLayout(&host);
  auto* leftPanel = new QWidget;
  leftPanel->setMinimumSize(80, 80);
  leftPanel->setFocusPolicy(Qt::StrongFocus);
  hostLayout->addWidget(leftPanel);
  document_ocr::Editor editor(&host);
  hostLayout->addWidget(&editor);
  editor.display(image, page, geometry, QStringLiteral("ces"), {QStringLiteral("ces")}, {}, path);
  auto* pageView = editor.findChild<QGraphicsView*>(QStringLiteral("documentOcrPageView"));
  auto* overlayToggle = editor.findChild<QCheckBox*>(QStringLiteral("documentOcrOutputTextOverlay"));
  auto* overlayColor = editor.findChild<QPushButton*>(QStringLiteral("documentOcrOutputTextOverlayColor"));
  auto* overlayOpacity = editor.findChild<QSlider*>(QStringLiteral("documentOcrOutputTextOverlayOpacity"));
  auto* overlayReset = editor.findChild<QPushButton*>(QStringLiteral("documentOcrOutputTextOverlayReset"));
  auto* compare = editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"));
  auto* compareShortcut = editor.findChild<QShortcut*>(QStringLiteral("documentOcrCompareShortcut"));
  QVERIFY(pageView && overlayToggle && overlayColor && overlayOpacity && overlayReset && compare && compareShortcut);
  QVERIFY(!overlayToggle->isChecked());
  QCOMPARE(compareShortcut->key(), QKeySequence(Qt::ControlModifier | Qt::ShiftModifier | Qt::Key_C));
  QCOMPARE(compareShortcut->context(), Qt::WindowShortcut);
  host.show();
  host.activateWindow();
  QTRY_VERIFY(host.isActiveWindow());
  const QImage withoutOverlay = pageView->viewport()->grab().toImage();
  overlayToggle->click();
  QVERIFY(overlayToggle->isChecked() && overlayColor->isEnabled() && overlayOpacity->isEnabled());
  QTRY_VERIFY(pageView->viewport()->grab().toImage() != withoutOverlay);
  const QImage beforeMove = pageView->viewport()->grab().toImage();
  const QPoint dragStart = pageView->mapFromScene(QPointF(20, 15));
  QVERIFY(pageView->viewport()->rect().contains(dragStart));
  QTest::mousePress(pageView->viewport(), Qt::LeftButton, Qt::ControlModifier, dragStart);
  const QPoint dragEnd = dragStart + QPoint(24, 12);
  QTest::mouseMove(pageView->viewport(), dragEnd);
  QTest::mouseRelease(pageView->viewport(), Qt::LeftButton, Qt::ControlModifier, dragEnd);
  QTRY_VERIFY(pageView->viewport()->grab().toImage() != beforeMove);
  QVERIFY(!appSettings.getDocumentOcrOutputTextOffsetRatio().isNull());

  const QPointF offsetForNewEditor(0.0, 0.05);
  appSettings.setDocumentOcrOutputTextOffsetRatio(offsetForNewEditor);
  {
    document_ocr::Editor reopenedEditor;
    reopenedEditor.resize(900, 600);
    reopenedEditor.display(image, page, geometry, QStringLiteral("ces"), {QStringLiteral("ces")}, {}, path);
    auto* reopenedView = reopenedEditor.findChild<QGraphicsView*>(QStringLiteral("documentOcrPageView"));
    auto* reopenedOverlayToggle = reopenedEditor.findChild<QCheckBox*>(QStringLiteral("documentOcrOutputTextOverlay"));
    QVERIFY(reopenedView && reopenedOverlayToggle);
    reopenedEditor.show();
    QTRY_VERIFY(reopenedView->isVisible());
    reopenedOverlayToggle->click();
    const QPoint reopenedDragStart
        = reopenedView->mapFromScene(QPointF(20, 15 + image.height() * offsetForNewEditor.y()));
    QVERIFY(reopenedView->viewport()->rect().contains(reopenedDragStart));
    const QPoint reopenedDragEnd = reopenedDragStart + QPoint(24, 12);
    QTest::mousePress(reopenedView->viewport(), Qt::LeftButton, Qt::ControlModifier, reopenedDragStart);
    QTest::mouseMove(reopenedView->viewport(), reopenedDragEnd);
    QTest::mouseRelease(reopenedView->viewport(), Qt::LeftButton, Qt::ControlModifier, reopenedDragEnd);
    QVERIFY(appSettings.getDocumentOcrOutputTextOffsetRatio() != offsetForNewEditor);
  }

  const QImage beforeOpacityChange = pageView->viewport()->grab().toImage();
  overlayOpacity->setValue(35);
  QCOMPARE(overlayOpacity->value(), 35);
  QTRY_VERIFY(pageView->viewport()->grab().toImage() != beforeOpacityChange);
  const QImage beforeColorChange = pageView->viewport()->grab().toImage();
  QTimer::singleShot(0, &editor, [&editor] {
    auto* colorDialog = editor.findChild<QColorDialog*>(QStringLiteral("documentOcrOutputTextOverlayColorDialog"));
    if (colorDialog) {
      colorDialog->setCurrentColor(Qt::magenta);
      colorDialog->accept();
    }
  });
  overlayColor->click();
  QVERIFY(overlayColor->styleSheet().isEmpty());
  QCOMPARE(overlayColor->icon().pixmap(QSize(18, 18)).toImage().pixelColor(8, 8), QColor(Qt::magenta));
  QTRY_VERIFY(pageView->viewport()->grab().toImage() != beforeColorChange);
  const QImage nextPageImage = image.copy();
  QVERIFY(nextPageImage.cacheKey() != image.cacheKey());
  editor.display(nextPageImage, page, geometry, QStringLiteral("ces"), {QStringLiteral("ces")}, {}, path);
  QTRY_VERIFY(overlayToggle->isChecked());
  const QImage afterPageSwitch = pageView->viewport()->grab().toImage();
  overlayReset->click();
  QTRY_VERIFY(pageView->viewport()->grab().toImage() != afterPageSwitch);
  QVERIFY(appSettings.getDocumentOcrOutputTextOffsetRatio().isNull());
  host.activateWindow();
  QTRY_VERIFY(host.isActiveWindow());
  QTest::keyClick(leftPanel, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* readings = dialog->findChild<QComboBox*>(QStringLiteral("documentOcrReviewReadings"));
  auto* suggestion = dialog->findChild<QLabel*>(QStringLiteral("documentOcrConsensusSuggestion"));
  auto* correction = dialog->findChild<QLineEdit*>(QStringLiteral("documentOcrReviewCorrection"));
  auto* currentOutputAgreementCount = dialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewAgreementCount"));
  auto* currentOutputPreview = dialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewCurrentOutput"));
  auto* selectedOutput = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareEdited"));
  auto* tesseractView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareTesseract"));
  auto* peroView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrComparePero"));
  auto* doctrView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareDoctr"));
  auto* chandraView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareChandra"));
  auto* tesseractButton = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrUseTesseract"));
  QVERIFY(issues && readings && suggestion && correction && currentOutputAgreementCount && currentOutputPreview
          && selectedOutput && tesseractView && peroView && doctrView && chandraView && tesseractButton
          && issues->currentItem());
  QCOMPARE(issues->currentItem()->text(), QStringLiteral("500 C."));
  QCOMPARE(correction->text(), QStringLiteral("500 C."));
  QCOMPARE(currentOutputPreview->property("ocrRawText").toString(), QStringLiteral("500 C."));
  QCOMPARE(currentOutputAgreementCount->text(), QStringLiteral("2x"));
  QVERIFY(!currentOutputPreview->text().startsWith(QStringLiteral("2x")));
  QVERIFY(currentOutputPreview->text().contains(QChar(0x0332)));
  const QColor agreementCountColor = currentOutputAgreementCount->palette().color(QPalette::WindowText);
  const bool darkBackground = currentOutputPreview->palette().color(QPalette::Window).lightness() < 128;
  const QColor expectedAgreementCountColor
      = darkBackground ? QColor(QStringLiteral("#8fd694")) : QColor(QStringLiteral("#267a35"));
  QCOMPARE(agreementCountColor, expectedAgreementCountColor);
  QCOMPARE(tesseractButton->property("reading").toString(), QStringLiteral("500 C."));
  QVERIFY(tesseractButton->text().contains(QChar(0x0332)));
  QVERIFY(tesseractButton->text().endsWith(QStringLiteral("(Ctrl+1)")));
  auto* peroButton = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrUsePero"));
  auto* doctrButton = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrUseDoctr"));
  auto* chandraButton = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrUseChandra"));
  QVERIFY(peroButton && doctrButton && chandraButton);
  QVERIFY(!peroButton->text().startsWith(QStringLiteral("2. ")));
  QVERIFY(peroButton->text().endsWith(QStringLiteral("(Ctrl+2)")));
  QVERIFY(!doctrButton->text().startsWith(QStringLiteral("3. ")));
  QVERIFY(doctrButton->text().endsWith(QStringLiteral("(Ctrl+3)")));
  QVERIFY(doctrButton->text().contains(QChar(0x0332)));
  QVERIFY(!chandraButton->text().startsWith(QStringLiteral("4. ")));
  QVERIFY(chandraButton->text().endsWith(QStringLiteral("(Ctrl+4)")));
  const QColor activeWordColor(QStringLiteral("#267a35"));
  const QList<QPlainTextEdit*> reviewViews{selectedOutput, tesseractView, peroView, doctrView, chandraView};
  for (QPlainTextEdit* view : reviewViews) {
    QVERIFY(!view->textCursor().hasSelection());
    QVERIFY(!view->extraSelections().isEmpty());
    QCOMPARE(view->extraSelections().last().format.background().color(), activeWordColor);
    QVERIFY(!view->extraSelections().last().cursor.selectedText().isEmpty());
  }
  const QList<QPushButton*> sourceButtons{tesseractButton, peroButton, doctrButton, chandraButton};
  for (int i = 0; i < sourceButtons.size(); ++i) {
    const QString reading = sourceButtons[i]->property("reading").toString();
    const QString style = sourceButtons[i]->styleSheet();
    QCOMPARE(style.isEmpty(), reading.isEmpty());
    if (!reading.isEmpty()) {
      QVERIFY(style.contains(QStringLiteral("color: #202020;")));
      QVERIFY(style.contains(QStringLiteral("QPushButton:disabled { color: #202020; }")));
    }
    for (int j = i + 1; j < sourceButtons.size(); ++j) {
      const QString otherReading = sourceButtons[j]->property("reading").toString();
      if (!reading.isEmpty() && !otherReading.isEmpty()) {
        QCOMPARE(sourceButtons[i]->styleSheet() == sourceButtons[j]->styleSheet(), reading == otherReading);
      }
    }
  }
  document_ocr::Page singleMatchPage = page;
  singleMatchPage.modelResults.at(QStringLiteral("pero")).paragraphs[0].lines[0].words[4].text = QStringLiteral("D.");
  document_ocr::Editor singleMatchEditor;
  singleMatchEditor.display(image, singleMatchPage, geometry, QStringLiteral("ces"), {QStringLiteral("ces")}, {}, path);
  singleMatchEditor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* singleMatchDialog = singleMatchEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  auto* singleMatchOutput
      = singleMatchDialog ? singleMatchDialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewCurrentOutput"))
                          : nullptr;
  auto* singleMatchCount
      = singleMatchDialog ? singleMatchDialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewAgreementCount"))
                          : nullptr;
  QVERIFY(singleMatchDialog && singleMatchOutput && singleMatchCount);
  QCOMPARE(singleMatchCount->text(), QStringLiteral("1x"));
  QVERIFY(singleMatchCount->palette().color(QPalette::WindowText) != agreementCountColor);
  QVERIFY(selectedOutput->palette().color(QPalette::Inactive, QPalette::Highlight) != activeWordColor);
  QVERIFY(tesseractView->palette().color(QPalette::Inactive, QPalette::Highlight) != activeWordColor);
  QVERIFY(!tesseractView->extraSelections().isEmpty());
  QCOMPARE(tesseractView->extraSelections().last().format.background().color(), activeWordColor);
  auto* crop = dialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewCrop"));
  QVERIFY(crop && !crop->pixmap(Qt::ReturnByValue).isNull());
  QTest::mouseClick(crop, Qt::LeftButton);
  auto* contextPopup = dialog->findChild<QDialog*>(QStringLiteral("documentOcrReviewContextPopup"));
  auto* contextView = contextPopup
                          ? contextPopup->findChild<QGraphicsView*>(QStringLiteral("documentOcrReviewContextImage"))
                          : nullptr;
  QVERIFY(contextPopup && contextPopup->isVisible() && contextView);
  QCOMPARE(contextView->dragMode(), QGraphicsView::ScrollHandDrag);
  QVERIFY(contextView->horizontalScrollBar()->maximum() > contextView->horizontalScrollBar()->minimum());
  const int initialScroll = contextView->horizontalScrollBar()->value();
  const QPoint contextDragStart = contextView->mapFromScene(QPointF(130, 15));
  QVERIFY(contextView->viewport()->rect().contains(contextDragStart));
  QTest::mousePress(contextView->viewport(), Qt::LeftButton, Qt::NoModifier, contextDragStart);
  const QPoint contextDragEnd = contextDragStart - QPoint(60, 0);
  QTest::mouseMove(contextView->viewport(), contextDragEnd);
  QTest::mouseRelease(contextView->viewport(), Qt::LeftButton, Qt::NoModifier, contextDragEnd);
  QVERIFY(contextView->horizontalScrollBar()->value() != initialScroll);
  contextPopup->close();
  auto* latinButton = dialog->findChild<QToolButton*>(QStringLiteral("documentOcrLatinLetters"));
  auto* greekButton = dialog->findChild<QToolButton*>(QStringLiteral("documentOcrGreekSymbols"));
  auto* mathButton = dialog->findChild<QToolButton*>(QStringLiteral("documentOcrMathSymbols"));
  auto* unitsButton = dialog->findChild<QToolButton*>(QStringLiteral("documentOcrUnitSymbols"));
  auto* currencyButton = dialog->findChild<QToolButton*>(QStringLiteral("documentOcrCurrencySymbols"));
  auto* fractionsButton = dialog->findChild<QToolButton*>(QStringLiteral("documentOcrFractionSymbols"));
  QVERIFY(latinButton && latinButton->menu() && greekButton && greekButton->menu() && mathButton && mathButton->menu()
          && unitsButton && unitsButton->menu() && currencyButton && currencyButton->menu() && fractionsButton
          && fractionsButton->menu());
  auto* latinGrid = latinButton->menu()->findChild<QWidget*>(QStringLiteral("documentOcrLatinLettersGrid"));
  auto* greekGrid = greekButton->menu()->findChild<QWidget*>(QStringLiteral("documentOcrGreekSymbolsGrid"));
  auto* mathGrid = mathButton->menu()->findChild<QWidget*>(QStringLiteral("documentOcrMathSymbolsGrid"));
  auto* unitsGrid = unitsButton->menu()->findChild<QWidget*>(QStringLiteral("documentOcrUnitSymbolsGrid"));
  auto* currencyGrid = currencyButton->menu()->findChild<QWidget*>(QStringLiteral("documentOcrCurrencySymbolsGrid"));
  auto* fractionsGrid = fractionsButton->menu()->findChild<QWidget*>(QStringLiteral("documentOcrFractionSymbolsGrid"));
  QVERIFY(latinGrid && greekGrid && mathGrid && unitsGrid && currencyGrid && fractionsGrid);
  const auto findSymbol = [](QWidget* grid, const QString& symbol) -> QToolButton* {
    for (QToolButton* button : grid->findChildren<QToolButton*>()) {
      if (button->text() == symbol) {
        return button;
      }
    }
    return nullptr;
  };
  const auto findVariant = [](QMenu* menu, const QString& variant) -> QPushButton* {
    for (QPushButton* button : menu->findChildren<QPushButton*>()) {
      if (button->text() == variant) {
        return button;
      }
    }
    return nullptr;
  };
  QCOMPARE(greekGrid->findChildren<QToolButton*>().size(), 48);
  QCOMPARE(latinGrid->findChildren<QToolButton*>().size(), 52);
  auto* latinA = findSymbol(latinGrid, QStringLiteral("a"));
  auto* latinCapitalC = findSymbol(latinGrid, QStringLiteral("C"));
  QVERIFY(latinA && latinA->menu() && latinCapitalC && latinCapitalC->menu());
  auto* latinAcuteA = findVariant(latinA->menu(), QStringLiteral("á"));
  auto* latinHachekC = findVariant(latinCapitalC->menu(), QStringLiteral("Č"));
  QVERIFY(latinAcuteA && latinHachekC);
  auto* latinVariantsRow = latinA->menu()->findChild<QWidget*>(latinA->menu()->objectName() + QStringLiteral("Row"));
  auto* latinVariantsLayout = latinVariantsRow ? latinVariantsRow->findChild<QHBoxLayout*>() : nullptr;
  QVERIFY(latinVariantsRow && latinVariantsLayout);
  QCOMPARE(latinVariantsLayout->count(), 11);
  QCOMPARE(latinVariantsRow->findChildren<QPushButton*>().size(), 11);
  QVERIFY(latinAcuteA->font().pointSizeF() >= 16.0);
  QCOMPARE(latinAcuteA->size(), QSize(48, 52));
  QVERIFY(latinAcuteA->styleSheet().contains(QStringLiteral("border: 1px solid")));
  QToolButton* alpha = findSymbol(greekGrid, QStringLiteral("α"));
  QToolButton* capitalAlpha = findSymbol(greekGrid, QStringLiteral("Α"));
  QToolButton* plus = findSymbol(mathGrid, QStringLiteral("+"));
  QToolButton* rightArrow = findSymbol(mathGrid, QStringLiteral("→"));
  QToolButton* overlinedOne = findSymbol(mathGrid, QStringLiteral("1\u0305"));
  QToolButton* angstrom = findSymbol(unitsGrid, QStringLiteral("Å"));
  QToolButton* celsius = findSymbol(unitsGrid, QStringLiteral("°C"));
  QToolButton* fahrenheit = findSymbol(unitsGrid, QStringLiteral("°F"));
  QToolButton* planck = findSymbol(unitsGrid, QStringLiteral("h"));
  QToolButton* reducedPlanck = findSymbol(unitsGrid, QStringLiteral("ħ"));
  QToolButton* euro = findSymbol(currencyGrid, QStringLiteral("€"));
  QToolButton* koruna = findSymbol(currencyGrid, QStringLiteral("Kč"));
  QToolButton* half = findSymbol(fractionsGrid, QStringLiteral("½"));
  QVERIFY(plus && rightArrow && overlinedOne && angstrom && celsius && fahrenheit && planck && reducedPlanck && euro
          && koruna && half);
  QVERIFY(alpha && capitalAlpha);
  QCOMPARE(alpha->parentWidget(), greekGrid);
  QCOMPARE(capitalAlpha->parentWidget(), greekGrid);
  correction->setCursorPosition(3);
  plus->click();
  QCOMPARE(correction->text(), QStringLiteral("500+ C."));
  correction->setText(QStringLiteral("vector"));
  correction->setCursorPosition(3);
  rightArrow->click();
  QCOMPARE(correction->text(), QStringLiteral("vec→tor"));
  correction->clear();
  overlinedOne->click();
  QCOMPARE(correction->text(), QStringLiteral("1\u0305"));
  correction->setText(QStringLiteral("0.25 "));
  correction->setCursorPosition(correction->text().size());
  angstrom->click();
  QCOMPARE(correction->text(), QStringLiteral("0.25 Å"));
  correction->setText(QStringLiteral("100 "));
  correction->setCursorPosition(correction->text().size());
  celsius->click();
  QCOMPARE(correction->text(), QStringLiteral("100 °C"));
  correction->setText(QStringLiteral("32 "));
  correction->setCursorPosition(correction->text().size());
  fahrenheit->click();
  QCOMPARE(correction->text(), QStringLiteral("32 °F"));
  correction->setText(QStringLiteral("100"));
  correction->setCursorPosition(0);
  euro->click();
  QCOMPARE(correction->text(), QStringLiteral("€100"));
  correction->setText(QString());
  half->click();
  QCOMPARE(correction->text(), QStringLiteral("½"));
  correction->setText(QStringLiteral("500 C."));
  correction->setCursorPosition(0);
  alpha->click();
  QCOMPARE(correction->text(), QStringLiteral("α500 C."));
  correction->setText(QStringLiteral("word"));
  correction->setCursorPosition(1);
  latinAcuteA->click();
  QCOMPARE(correction->text(), QStringLiteral("wáord"));
  correction->setText(QStringLiteral("czech"));
  correction->setCursorPosition(0);
  latinHachekC->click();
  QCOMPARE(correction->text(), QStringLiteral("Čczech"));
  QVERIFY(readings->findText(QStringLiteral("Tesseract: 500 C.")) > 0);
  QVERIFY(readings->findText(QStringLiteral("PERO: 500 C.")) > 0);
  QVERIFY(readings->findText(QStringLiteral("docTR: 500°C.")) > 0);
  QVERIFY(readings->findText(QStringLiteral("Chandra (context): 500°C.")) > 0);
  QVERIFY(suggestion->text().contains(QStringLiteral("No majority")));
  QVERIFY(!suggestion->text().contains(QStringLiteral("Could not match")));

  document_ocr::Page hyphenPage;
  hyphenPage.geometryKey = geometry;
  paragraph.lines[0].words = {{"soustavy", QRect(5, 5, 60, 20)},
                              {"zirkonium", QRect(70, 5, 80, 20)},
                              {"-", QRect(152, 5, 10, 20)},
                              {"železo", QRect(170, 5, 50, 20)}};
  hyphenPage.paragraphs = {paragraph};
  split.paragraphs = {paragraph};
  hyphenPage.modelResults.emplace(QStringLiteral("tesseract"), split);
  joined.paragraphs = {paragraph};
  auto& hyphenWords = joined.paragraphs[0].lines[0].words;
  hyphenWords[1] = {QStringLiteral("zirkonium -"), QRect(70, 5, 92, 20)};
  hyphenWords.removeAt(2);
  hyphenPage.modelResults.emplace(QStringLiteral("doctr"), joined);
  hyphenPage.modelResults.emplace(QStringLiteral("pero"), joined);
  const QString hyphenMarkdown = QStringLiteral("soustavy zirkonium - železo");
  chandra.markdown = hyphenMarkdown;
  hyphenPage.modelResults.emplace(QStringLiteral("chandra"), chandra);
  const QString hyphenPath = directory.filePath(QStringLiteral("hyphen.md"));
  QFile hyphenFile(hyphenPath);
  QVERIFY(hyphenFile.open(QIODevice::WriteOnly));
  QCOMPARE(hyphenFile.write(hyphenMarkdown.toUtf8()), qint64(hyphenMarkdown.toUtf8().size()));
  hyphenFile.close();
  document_ocr::Editor hyphenEditor;
  hyphenEditor.display(image, hyphenPage, geometry, QStringLiteral("ces"), {QStringLiteral("ces")}, {}, hyphenPath);
  hyphenEditor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* hyphenDialog = hyphenEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(hyphenDialog);
  auto* hyphenIssues = hyphenDialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* hyphenReadings = hyphenDialog->findChild<QComboBox*>(QStringLiteral("documentOcrReviewReadings"));
  auto* hyphenSuggestion = hyphenDialog->findChild<QLabel*>(QStringLiteral("documentOcrConsensusSuggestion"));
  QVERIFY(hyphenIssues && hyphenReadings && hyphenSuggestion);
  const auto items = hyphenIssues->findItems(QStringLiteral("zirkonium"), Qt::MatchExactly);
  QCOMPARE(items.size(), 1);
  hyphenIssues->setCurrentItem(items.first());
  QVERIFY(hyphenReadings->findText(QStringLiteral("Tesseract: zirkonium")) > 0);
  QVERIFY(hyphenReadings->findText(QStringLiteral("docTR: zirkonium")) > 0);
  QVERIFY(hyphenReadings->findText(QStringLiteral("PERO: zirkonium")) > 0);
  QVERIFY(hyphenReadings->findText(QStringLiteral("Chandra (context): zirkonium")) > 0);
  QVERIFY(hyphenSuggestion->text().contains(QStringLiteral("4 of 4 available sources agree")));

  document_ocr::Page joinedOutputPage = hyphenPage;
  joinedOutputPage.outputModel = document_ocr::OutputModel::DocTR;
  document_ocr::Editor joinedOutputEditor;
  joinedOutputEditor.display(image, joinedOutputPage, geometry, QStringLiteral("ces"), {QStringLiteral("ces")}, {},
                             hyphenPath);
  joinedOutputEditor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* joinedDialog = joinedOutputEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(joinedDialog);
  auto* joinedIssues = joinedDialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* joinedReadings = joinedDialog->findChild<QComboBox*>(QStringLiteral("documentOcrReviewReadings"));
  auto* joinedSuggestion = joinedDialog->findChild<QLabel*>(QStringLiteral("documentOcrConsensusSuggestion"));
  QVERIFY(joinedIssues && joinedReadings && joinedSuggestion);
  const auto joinedItems = joinedIssues->findItems(QStringLiteral("zirkonium -"), Qt::MatchExactly);
  QCOMPARE(joinedItems.size(), 1);
  joinedIssues->setCurrentItem(joinedItems.first());
  QVERIFY(joinedReadings->findText(QStringLiteral("Chandra (context): zirkonium -")) > 0);
  QVERIFY(joinedReadings->findText(QStringLiteral("Tesseract: zirkonium -")) > 0);
  QVERIFY(joinedSuggestion->text().contains(QStringLiteral("4 of 4 available sources agree")));

  document_ocr::Page ambiguousPage = hyphenPage;
  for (const QString& name : {QStringLiteral("doctr"), QStringLiteral("pero")}) {
    ambiguousPage.modelResults.at(name).paragraphs[0].lines[0].words[1].text = QStringLiteral("zirkonium *");
  }
  document_ocr::Editor ambiguousEditor;
  ambiguousEditor.display(image, ambiguousPage, geometry, QStringLiteral("ces"), {QStringLiteral("ces")}, {},
                          hyphenPath);
  ambiguousEditor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* ambiguousDialog = ambiguousEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(ambiguousDialog);
  auto* ambiguousIssues = ambiguousDialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* ambiguousReadings = ambiguousDialog->findChild<QComboBox*>(QStringLiteral("documentOcrReviewReadings"));
  auto* ambiguousSuggestion = ambiguousDialog->findChild<QLabel*>(QStringLiteral("documentOcrConsensusSuggestion"));
  QVERIFY(ambiguousIssues && ambiguousReadings && ambiguousSuggestion);
  const auto ambiguousItems = ambiguousIssues->findItems(QStringLiteral("zirkonium"), Qt::MatchExactly);
  QCOMPARE(ambiguousItems.size(), 1);
  ambiguousIssues->setCurrentItem(ambiguousItems.first());
  const int context
      = ambiguousReadings->findText(QStringLiteral("docTR (different segmentation; not counted): zirkonium *"));
  QVERIFY(context > 0);
  QVERIFY(!(ambiguousReadings->model()->flags(ambiguousReadings->model()->index(context, 0)) & Qt::ItemIsEnabled));
  auto* ambiguousDoctr = ambiguousDialog->findChild<QPushButton*>(QStringLiteral("documentOcrUseDoctr"));
  auto* ambiguousPero = ambiguousDialog->findChild<QPushButton*>(QStringLiteral("documentOcrUsePero"));
  QVERIFY(ambiguousDoctr && !ambiguousDoctr->isEnabled());
  QVERIFY(ambiguousPero && !ambiguousPero->isEnabled());
  QVERIFY(ambiguousSuggestion->text().contains(QStringLiteral("No majority")));
  QVERIFY(ambiguousSuggestion->text().contains(QStringLiteral("Could not match 2 of 4 sources: docTR, PERO")));

  document_ocr::Editor shortcutEditor;
  shortcutEditor.display(image, page, geometry, QStringLiteral("ces"), {QStringLiteral("ces")}, {}, path);
  shortcutEditor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* shortcutDialog = shortcutEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(shortcutDialog);
  auto* shortcutIssues = shortcutDialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* shortcutOutput = shortcutDialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewCurrentOutput"));
  QVERIFY(shortcutIssues && shortcutOutput && shortcutIssues->currentItem());
  QCOMPARE(shortcutOutput->property("ocrRawText").toString(), QStringLiteral("500 C."));
  shortcutDialog->activateWindow();
  QTest::keyClick(shortcutDialog, Qt::Key_3, Qt::ControlModifier);
  QCoreApplication::processEvents();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  shortcutDialog = shortcutEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(shortcutDialog);
  shortcutIssues = shortcutDialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  shortcutOutput = shortcutDialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewCurrentOutput"));
  QVERIFY(shortcutIssues && shortcutOutput && shortcutIssues->currentItem());
  QCOMPARE(shortcutOutput->property("ocrRawText").toString(), QStringLiteral("500 C."));
  QVERIFY(shortcutOutput->text().contains(QChar(0x0332)));
}

void TestUxQt::testDocumentOcrComparisonMatchesContainedBoxes() {
  using namespace document_ocr;
  const QByteArray geometry = QByteArrayLiteral("current");
  const QString chandraMarkdown = QStringLiteral("VÝVOJOVÝ ZAVOD URANOVÉHO");
  QImage image(1600, 300, QImage::Format_RGB32);
  image.fill(Qt::white);
  const QRect selectedBox(740, 114, 251, 105);
  Paragraph paragraph;
  paragraph.box = image.rect();
  Line line;
  line.box = image.rect();
  line.words = {{QStringLiteral("VÝVOJOVÝ"), QRect(265, 114, 450, 105)},
                {QStringLiteral("ZAVOD"), selectedBox},
                {QStringLiteral("URANOVÉHO"), QRect(1051, 114, 543, 105)}};
  paragraph.lines = {line};

  const auto makeResult = [&geometry, &paragraph](const QString& model, const QString& text, const QRect& box) {
    OcrModelResult result;
    result.model = model;
    result.geometryKey = geometry;
    Paragraph source = paragraph;
    source.lines[0].words[1] = {text, box};
    result.paragraphs = {source};
    return result;
  };
  Page page;
  page.geometryKey = geometry;
  page.model = QStringLiteral("pero");
  page.outputModel = OutputModel::Pero;
  page.modelResults.emplace(QStringLiteral("tesseract"),
                            makeResult(QStringLiteral("tesseract"), QStringLiteral("ZÁVOD"), QRect(750, 139, 275, 53)));
  page.modelResults.emplace(QStringLiteral("pero"),
                            makeResult(QStringLiteral("pero"), QStringLiteral("ZAVOD"), selectedBox));
  page.modelResults.emplace(QStringLiteral("doctr"),
                            makeResult(QStringLiteral("doctr"), QStringLiteral("ZÆVOD"), QRect(745, 136, 283, 64)));
  OcrModelResult chandra;
  chandra.model = QStringLiteral("chandra");
  chandra.geometryKey = geometry;
  chandra.markdown = chandraMarkdown;
  page.modelResults.emplace(chandra.model, chandra);

  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("chandra.md"));
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  const QByteArray markdownBytes = chandraMarkdown.toUtf8();
  QCOMPARE(file.write(markdownBytes), qint64(markdownBytes.size()));
  file.close();

  Editor editor;
  editor.display(image, page, geometry, QStringLiteral("ces"), {QStringLiteral("ces")}, {}, path);
  editor.show();
  editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* readings = dialog->findChild<QComboBox*>(QStringLiteral("documentOcrReviewReadings"));
  auto* suggestion = dialog->findChild<QLabel*>(QStringLiteral("documentOcrConsensusSuggestion"));
  auto* tesseract = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrUseTesseract"));
  auto* pero = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrUsePero"));
  auto* doctr = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrUseDoctr"));
  auto* chandraButton = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrUseChandra"));
  QVERIFY(issues && readings && suggestion && tesseract && pero && doctr && chandraButton);
  const auto item = issues->findItems(QStringLiteral("ZAVOD"), Qt::MatchExactly);
  QCOMPARE(item.size(), 1);
  issues->setCurrentItem(item.first());

  QVERIFY(tesseract->isEnabled());
  QVERIFY(pero->isEnabled());
  QVERIFY(doctr->isEnabled());
  QVERIFY(chandraButton->isEnabled());
  QVERIFY(readings->findText(QStringLiteral("Tesseract: ZÁVOD")) > 0);
  QVERIFY(readings->findText(QStringLiteral("docTR: ZÆVOD")) > 0);
  QVERIFY(!suggestion->text().contains(QStringLiteral("Could not match")));
}

void TestUxQt::testDocumentOcrMergesSelectedOutputWords() {
  using namespace document_ocr;
  Page page;
  page.geometryKey = QByteArrayLiteral("current");
  page.model = QStringLiteral("pero");
  page.outputModel = OutputModel::Pero;
  QImage image(320, 80, QImage::Format_RGB32);
  image.fill(Qt::white);
  const QRect firstPart(85, 10, 72, 20);
  const QRect lastPart(159, 10, 17, 20);
  Paragraph paragraph;
  paragraph.box = image.rect();
  paragraph.lines = {{{5, 10, 240, 20},
                      0,
                      0,
                      {{"before", QRect(5, 10, 45, 20)},
                       {"martenzi", firstPart},
                       {"tu", lastPart},
                       {"after", QRect(192, 10, 48, 20)}}},
                     {{5, 45, 45, 20}, 0, 0, {{"next", QRect(5, 45, 45, 20)}}}};
  page.paragraphs = {paragraph};
  OcrModelResult source;
  source.model = page.model;
  source.geometryKey = page.geometryKey;
  source.paragraphs = page.paragraphs;
  page.modelResults.emplace(source.model, source);
  OcrModelResult alternative = source;
  alternative.model = QStringLiteral("doctr");
  auto& alternativeWords = alternative.paragraphs[0].lines[0].words;
  alternativeWords[1] = {QStringLiteral("martenzitu"), firstPart.united(lastPart)};
  alternativeWords.removeAt(2);
  page.modelResults.emplace(alternative.model, alternative);

  Editor editor;
  Page changed;
  connect(&editor, &Editor::edited, &editor, [&](const Page& result) { changed = result; });
  editor.display(image, page, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {});
  editor.show();
  editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* view = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareEdited"));
  auto* list = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* preview = dialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewCurrentOutput"));
  auto* correction = dialog->findChild<QLineEdit*>(QStringLiteral("documentOcrReviewCorrection"));
  auto* apply = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
  auto* omit = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrOmit"));
  QVERIFY(view && list && preview && correction && apply && omit);
  QVERIFY(!dialog->findChild<QPushButton*>(QStringLiteral("documentOcrApprove")));
  const auto firstIssue = list->findItems(QStringLiteral("martenzi"), Qt::MatchExactly);
  QCOMPARE(firstIssue.size(), 1);
  QCOMPARE(list->findItems(QStringLiteral("tu"), Qt::MatchExactly).size(), 1);
  list->setCurrentItem(firstIssue.first());
  QVERIFY(apply->isEnabled());
  QVERIFY(apply->text().contains(QStringLiteral("Approve current output text")));
  QCOMPARE(preview->property("ocrRawText").toString(), QStringLiteral("martenzi"));

  const QString output = view->toPlainText();
  const int start = output.indexOf(QStringLiteral("martenzi"));
  const int end = start + QStringLiteral("martenzi tu").size();
  auto cursor = view->textCursor();
  cursor.setPosition(output.indexOf(QStringLiteral("after")));
  cursor.setPosition(output.size(), QTextCursor::KeepAnchor);
  view->setTextCursor(cursor);
  QVERIFY(!correction->isEnabled());
  QVERIFY(!apply->isEnabled());
  QCOMPARE(list->currentRow(), -1);

  cursor.setPosition(0);
  cursor.setPosition(output.indexOf(QLatin1Char('\n')), QTextCursor::KeepAnchor);
  view->setTextCursor(cursor);
  QVERIFY(!correction->isEnabled());
  QVERIFY(!apply->isEnabled());
  QVERIFY(changed.corrections.isEmpty());

  list->setCurrentItem(firstIssue.first());
  QVERIFY(correction->isEnabled() && apply->isEnabled());
  cursor.setPosition(end);
  view->setTextCursor(cursor);
  view->setFocus();
  QTRY_VERIFY(view->hasFocus());
  for (int i = 0; i < 5; ++i) {
    QTest::keyClick(view, Qt::Key_Left, Qt::ShiftModifier);
  }
  QCOMPARE(view->textCursor().selectedText(), QStringLiteral("zi tu"));
  QCOMPARE(preview->property("ocrRawText").toString(), QStringLiteral("martenzi tu"));
  QVERIFY(correction->isEnabled());
  QVERIFY(!apply->isEnabled());
  QVERIFY(!omit->isEnabled());
  correction->setFocus();
  QVERIFY(correction->hasFocus());
  QCOMPARE(correction->text(), QStringLiteral("martenzi tu"));
  correction->selectAll();
  QTest::keyClicks(correction, QStringLiteral("martenzitu"));
  QVERIFY(apply->isEnabled());
  QVERIFY(apply->text().contains(QStringLiteral("Apply correction to PDF")));
  QPointer<QDialog> guardedDialog = dialog;
  QTimer::singleShot(0, &editor, [guardedDialog] {
    if (guardedDialog) {
      if (auto* warning = guardedDialog->findChild<QMessageBox*>()) {
        warning->reject();
      }
    }
  });
  QTest::keyClick(correction, Qt::Key_Return, Qt::ControlModifier);
  QCOMPARE(changed.corrections.size(), 1);
  QCOMPARE(unresolvedOcrCorrections(changed), 0);
  const auto corrected = outputParagraphs(changed);
  const auto& words = corrected[0].lines[0].words;
  QCOMPARE(words.size(), 3);
  QCOMPARE(words[0].text, QStringLiteral("before"));
  QCOMPARE(words[1].text, QStringLiteral("martenzitu"));
  QCOMPARE(words[1].box, firstPart.united(lastPart));
  QCOMPARE(words[2].text, QStringLiteral("after"));
  const auto& original = changed.modelResults.at(QStringLiteral("pero")).paragraphs[0].lines[0].words;
  QCOMPARE(original.size(), 4);
  QCOMPARE(original[1].text, QStringLiteral("martenzi"));
  QCOMPARE(original[2].text, QStringLiteral("tu"));

  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* undo = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrDiscardCorrection"));
  QVERIFY(issues && undo);
  const auto merged = issues->findItems(QStringLiteral("martenzitu (approved)"), Qt::MatchExactly);
  QCOMPARE(merged.size(), 1);
  issues->setCurrentItem(merged.first());
  QVERIFY(undo->isEnabled());
  QVERIFY(undo->text().startsWith(QStringLiteral("Undo OCR correction")));

  bool confirmationShown = false;
  QTimer::singleShot(0, &editor, [&] {
    if (auto* confirmation = editor.findChild<QMessageBox*>()) {
      confirmationShown = true;
      confirmation->done(QMessageBox::Yes);
    }
  });
  undo->click();
  QCoreApplication::processEvents();
  QVERIFY(confirmationShown);
  QVERIFY(changed.corrections.isEmpty());
  const auto restored = outputParagraphs(changed);
  QCOMPARE(restored[0].lines[0].words.size(), 4);
  QCOMPARE(restored[0].lines[0].words[1].text, QStringLiteral("martenzi"));
  QCOMPARE(restored[0].lines[0].words[1].box, firstPart);
  QCOMPARE(restored[0].lines[0].words[2].text, QStringLiteral("tu"));
  QCOMPARE(restored[0].lines[0].words[2].box, lastPart);
}

void TestUxQt::testDocumentOcrConfirmsReplacingContainedCorrection() {
  using namespace document_ocr;
  const QByteArray geometry = QByteArrayLiteral("current");
  const QRect numberBox(10, 10, 17, 20);
  const QRect phaseBox(53, 10, 137, 20);
  QImage image(240, 60, QImage::Format_RGB32);
  image.fill(Qt::white);
  Paragraph paragraph;
  paragraph.box = image.rect();
  paragraph.lines = {{image.rect(), 0, 0, {{"2", numberBox}, {"-fáze.", phaseBox}}}};

  Page page;
  page.geometryKey = geometry;
  page.rasterSize = image.size();
  page.model = QStringLiteral("pero");
  page.outputModel = OutputModel::Pero;
  OcrModelResult pero;
  pero.model = QStringLiteral("pero");
  pero.geometryKey = geometry;
  pero.paragraphs = {paragraph};
  page.modelResults.emplace(pero.model, pero);
  OcrModelResult doctr = pero;
  doctr.model = QStringLiteral("doctr");
  doctr.paragraphs[0].lines[0].words[1].text = QStringLiteral("beta-fáze.");
  page.modelResults.emplace(doctr.model, doctr);
  OcrCorrection existing{geometry, phaseBox, QStringLiteral("β-fáze.")};
  existing.anchorModel = QStringLiteral("pero");
  existing.anchorSource = QStringLiteral("-fáze.");
  existing.anchorCount = 1;
  page.corrections.append(existing);

  Editor editor;
  Page changed;
  connect(&editor, &Editor::edited, &editor, [&](const Page& result) { changed = result; });
  editor.display(image, page, geometry, QStringLiteral("ces"), {QStringLiteral("ces")}, {});
  editor.show();
  editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* view = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareEdited"));
  auto* correction = dialog->findChild<QLineEdit*>(QStringLiteral("documentOcrReviewCorrection"));
  auto* apply = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
  QVERIFY(view && correction && apply);
  QCOMPARE(view->toPlainText(), QStringLiteral("2 β-fáze."));

  auto cursor = view->textCursor();
  cursor.setPosition(0);
  cursor.setPosition(view->toPlainText().size(), QTextCursor::KeepAnchor);
  view->setTextCursor(cursor);
  QCOMPARE(correction->text(), QStringLiteral("2 β-fáze."));
  correction->setText(QStringLiteral("β-fáze."));
  QVERIFY(apply->isEnabled());
  QVERIFY(apply->text().contains(QStringLiteral("Apply correction to PDF")));

  bool confirmedReplacement = false;
  QTimer::singleShot(0, &editor, [&confirmedReplacement] {
    auto* message = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    if (!message) {
      return;
    }
    if (auto* yes = message->button(QMessageBox::Yes)) {
      confirmedReplacement = true;
      yes->click();
    } else {
      message->accept();
    }
  });
  apply->click();
  QVERIFY(confirmedReplacement);
  QCOMPARE(changed.corrections.size(), 1);
  QCOMPARE(changed.corrections[0].box, numberBox.united(phaseBox));
  QCOMPARE(changed.corrections[0].anchorSource, QStringLiteral("2 -fáze."));
  QCOMPARE(changed.corrections[0].anchorCount, 2);
  QCOMPARE(unresolvedOcrCorrections(changed), 0);
  const auto output = outputParagraphs(changed);
  QCOMPARE(output[0].lines[0].words.size(), 1);
  QCOMPARE(output[0].lines[0].words[0].text, QStringLiteral("β-fáze."));
}

void TestUxQt::testDocumentOcrMergesWordsAcrossSpuriousLineBreak() {
  using namespace document_ocr;
  const QByteArray geometry = QByteArrayLiteral("current");
  QImage image(240, 60, QImage::Format_RGB32);
  image.fill(Qt::white);
  const QRect firstBox(10, 10, 25, 20);
  const QRect secondBox(45, 10, 50, 20);
  Paragraph paragraph;
  paragraph.box = image.rect();
  paragraph.lines = {{QRect(10, 10, 25, 20), 0, 0, {{QStringLiteral("VY"), firstBox}}},
                     {QRect(45, 10, 100, 20),
                      0,
                      0,
                      {{QStringLiteral("OJOVY"), secondBox}, {QStringLiteral("ZAVOD"), QRect(100, 10, 45, 20)}}}};
  OcrModelResult pero;
  pero.model = QStringLiteral("pero");
  pero.geometryKey = geometry;
  pero.paragraphs = {paragraph};
  Page page;
  page.geometryKey = geometry;
  page.outputModel = OutputModel::Pero;
  page.modelResults.emplace(pero.model, pero);

  Editor editor;
  Page changed;
  connect(&editor, &Editor::edited, &editor, [&](const Page& result) { changed = result; });
  editor.display(image, page, geometry, QStringLiteral("ces"), {QStringLiteral("ces")}, {});
  editor.show();
  editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* view = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareEdited"));
  auto* preview = dialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewCurrentOutput"));
  auto* correction = dialog->findChild<QLineEdit*>(QStringLiteral("documentOcrReviewCorrection"));
  auto* apply = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
  QVERIFY(view && preview && correction && apply);

  const QString output = view->toPlainText();
  QCOMPARE(output, QStringLiteral("VY\nOJOVY ZAVOD"));
  auto cursor = view->textCursor();
  cursor.setPosition(output.indexOf(QStringLiteral("VY")));
  cursor.setPosition(output.indexOf(QStringLiteral("OJOVY")) + QStringLiteral("OJOVY").size(), QTextCursor::KeepAnchor);
  view->setTextCursor(cursor);
  QVERIFY(correction->isEnabled());
  QCOMPARE(preview->property("ocrRawText").toString(), QStringLiteral("VY OJOVY"));
  correction->setText(QStringLiteral("VYVOJOVY"));
  QVERIFY(apply->isEnabled());

  QPointer<QDialog> guardedDialog = dialog;
  QTimer::singleShot(0, &editor, [guardedDialog] {
    if (guardedDialog) {
      if (auto* warning = guardedDialog->findChild<QMessageBox*>()) {
        warning->reject();
      }
    }
  });
  QTest::keyClick(correction, Qt::Key_Return, Qt::ControlModifier);
  QCOMPARE(changed.corrections.size(), 1);
  QCOMPARE(unresolvedOcrCorrections(changed), 0);
  const auto corrected = outputParagraphs(changed);
  QCOMPARE(corrected[0].lines[0].words.size(), 1);
  QCOMPARE(corrected[0].lines[0].words[0].text, QStringLiteral("VYVOJOVY"));
  QCOMPARE(corrected[0].lines[0].words[0].box, firstBox.united(secondBox));
  QCOMPARE(corrected[0].lines[1].words.size(), 1);
  QCOMPARE(corrected[0].lines[1].words[0].text, QStringLiteral("ZAVOD"));
}

void TestUxQt::testDocumentOcrComparisonLineEndReadings() {
  using namespace document_ocr;
  const QByteArray geometry = QByteArrayLiteral("current");
  QImage image(250, 80, QImage::Format_RGB32);
  image.fill(Qt::white);
  const QRect prefixBox(185, 5, 25, 20);
  const QRect suffixBox(5, 35, 75, 20);
  Paragraph paragraph;
  paragraph.box = image.rect();
  paragraph.lines = {{QRect(0, 5, 245, 20), 0, 0, {{"jsou", QRect(140, 5, 35, 20)}, {"nej", prefixBox}}},
                     {QRect(0, 35, 245, 20), 0, 0, {{"jednodušší", suffixBox}, {"slitiny", QRect(85, 35, 45, 20)}}}};
  Page page;
  page.geometryKey = geometry;
  page.outputModel = OutputModel::Pero;
  OcrModelResult pero;
  pero.geometryKey = geometry;
  pero.paragraphs = {paragraph};
  page.modelResults.emplace(QStringLiteral("pero"), pero);
  OcrModelResult tesseract = pero;
  tesseract.paragraphs[0].lines[0].words[1] = {QStringLiteral("nej-"), QRect(185, 5, 37, 20)};
  page.modelResults.emplace(QStringLiteral("tesseract"), tesseract);
  OcrModelResult doctr = pero;
  doctr.paragraphs[0].lines[0].words.append({QStringLiteral("-"), QRect(215, 12, 8, 5)});
  page.modelResults.emplace(QStringLiteral("doctr"), doctr);
  OcrModelResult chandra;
  chandra.geometryKey = geometry;
  chandra.markdown = QStringLiteral("Metodou vznikají a jsou nejjednodušší slitiny.");
  page.modelResults.emplace(QStringLiteral("chandra"), chandra);
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("line-break.md"));
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write(chandra.markdown.toUtf8()), qint64(chandra.markdown.toUtf8().size()));
  file.close();

  for (const bool matchingContinuation : {false, true}) {
    Page source = page;
    if (!matchingContinuation) {
      source.modelResults.at(QStringLiteral("tesseract")).paragraphs[0].lines[1].words[0].text
          = QStringLiteral("different");
      source.modelResults.at(QStringLiteral("doctr")).paragraphs[0].lines[1].words[0].text
          = QStringLiteral("different");
    }
    Editor editor;
    Page edited;
    connect(&editor, &Editor::edited, &editor, [&](const Page& changed) { edited = changed; });
    editor.display(image, source, geometry, QStringLiteral("ces"), {QStringLiteral("ces")}, {}, path);
    editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
    auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
    QVERIFY(dialog);
    auto* issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
    QVERIFY(issues);
    const auto candidates = issues->findItems(QStringLiteral("nej"), Qt::MatchExactly);
    QCOMPARE(candidates.size(), 1);
    issues->setCurrentItem(candidates.first());
    auto* readings = dialog->findChild<QComboBox*>(QStringLiteral("documentOcrReviewReadings"));
    auto* useTesseract = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrUseTesseract"));
    auto* useDoctr = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrUseDoctr"));
    auto* useChandra = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrUseChandra"));
    QVERIFY(readings && useTesseract && useDoctr && useChandra);
    QCOMPARE(useTesseract->isEnabled(), matchingContinuation);
    QCOMPARE(useChandra->isEnabled(), matchingContinuation);
    if (matchingContinuation) {
      QVERIFY(useDoctr->isEnabled());
      QVERIFY(readings->findText(QStringLiteral("Tesseract: nej-")) > 0);
      QVERIFY(readings->findText(QStringLiteral("docTR: nej-")) > 0);
      const int chandraIndex = readings->findText(QStringLiteral("Chandra (line break): nejjednodušší → nej"));
      QVERIFY(chandraIndex > 0);
      QCOMPARE(readings->itemData(chandraIndex).toString(), QStringLiteral("nej"));
      auto* chandraView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareChandra"));
      QVERIFY(chandraView);
      QVERIFY(!chandraView->textCursor().hasSelection());
      QCOMPARE(chandraView->extraSelections().last().cursor.selectedText(), QStringLiteral("nejjednodušší"));
      useDoctr->click();
      QCOMPARE(edited.corrections.size(), 1);
      const auto output = outputParagraphs(edited);
      QCOMPARE(output[0].lines[0].words[1].text, QStringLiteral("nej-"));
      QCOMPARE(output[0].lines[1].words[0].text, QStringLiteral("jednodušší"));
    } else {
      QCOMPARE(readings->findText(QStringLiteral("docTR: nej-")), -1);
    }
  }
}

void TestUxQt::testDocumentOcrAppliesChandraContextSuggestion() {
  document_ocr::Editor editor;
  QImage image(100, 100, QImage::Format_RGB32);
  image.fill(Qt::white);
  const QRect paragraphBox(5, 5, 80, 30);
  const QRect beforeBox(5, 5, 20, 20);
  const QRect targetBox(30, 5, 20, 20);
  const QRect afterBox(55, 5, 20, 20);
  document_ocr::Paragraph paragraph;
  paragraph.box = paragraphBox;
  paragraph.lines.append(document_ocr::Line{
      paragraphBox,
      0,
      0,
      {{QStringLiteral("do"), beforeBox}, {QStringLiteral("první"), targetBox}, {QStringLiteral("vody"), afterBox}}});
  document_ocr::Page page;
  page.geometryKey = QByteArrayLiteral("current");
  page.paragraphs.append(paragraph);
  for (const auto& [model, reading] : {std::pair{QStringLiteral("tesseract"), QStringLiteral("první")},
                                       std::pair{QStringLiteral("doctr"), QStringLiteral("druhé")},
                                       std::pair{QStringLiteral("pero"), QStringLiteral("třetí")}}) {
    document_ocr::OcrModelResult result;
    result.model = model;
    result.geometryKey = page.geometryKey;
    result.paragraphs.append(paragraph);
    result.paragraphs.first().lines.first().words[1].text = reading;
    page.modelResults.emplace(model, std::move(result));
  }

  QTemporaryDir temporaryDirectory;
  QVERIFY(temporaryDirectory.isValid());
  const QString markdownPath = temporaryDirectory.filePath(QStringLiteral("scan_0060.md"));
  QFile markdownFile(markdownPath);
  QVERIFY(markdownFile.open(QIODevice::WriteOnly));
  const QByteArray markdownText = QByteArrayLiteral("Do recovered vody.");
  QCOMPARE(markdownFile.write(markdownText), qint64(markdownText.size()));
  markdownFile.close();
  document_ocr::OcrModelResult chandra;
  chandra.model = QStringLiteral("chandra");
  chandra.geometryKey = page.geometryKey;
  chandra.markdown = QString::fromUtf8(markdownText);
  page.modelResults.emplace(chandra.model, chandra);

  document_ocr::Page changedPage;
  bool changed = false;
  connect(&editor, &document_ocr::Editor::edited, &editor, [&](const document_ocr::Page& edited) {
    changedPage = edited;
    changed = true;
  });
  editor.display(image, page, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {}, markdownPath);
  auto* words = editor.findChild<QTreeWidget*>(QStringLiteral("documentOcrWords"));
  auto* compare = editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"));
  QVERIFY(words && words->topLevelItem(0) && words->topLevelItem(0)->child(1));
  QVERIFY(compare);
  words->setCurrentItem(words->topLevelItem(0)->child(1));
  compare->click();

  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* chandraView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareChandra"));
  auto* suggestion = dialog->findChild<QLabel*>(QStringLiteral("documentOcrConsensusSuggestion"));
  auto* apply = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
  QVERIFY(chandraView && suggestion && apply);
  QVERIFY(dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrComparePero")));
  QCOMPARE(chandraView->toPlainText(), QStringLiteral("Do recovered vody."));
  QVERIFY(suggestion->text().contains(QStringLiteral("No majority")));
  auto* readings = dialog->findChild<QComboBox*>(QStringLiteral("documentOcrReviewReadings"));
  QVERIFY(readings);
  const int chandraReading = readings->findData(QStringLiteral("recovered"));
  QVERIFY(chandraReading > 0);
  QVERIFY(apply->isEnabled());
  QVERIFY(apply->text().contains(QStringLiteral("Approve current output text")));
  readings->setCurrentIndex(chandraReading);
  QVERIFY(apply->isEnabled());
  apply->click();
  QVERIFY(changed);
  QCOMPARE(changedPage.paragraphs.first().lines.first().words[1].text, QStringLiteral("první"));
  QCOMPARE(document_ocr::outputParagraphs(changedPage).first().lines.first().words[1].text,
           QStringLiteral("recovered"));
  QCOMPARE(changedPage.corrections.size(), 1);

  document_ocr::Editor doctrOutputEditor;
  document_ocr::Page doctrOutputPage = page;
  doctrOutputPage.outputModel = document_ocr::OutputModel::DocTR;
  doctrOutputEditor.display(image, doctrOutputPage, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")},
                            {}, markdownPath);
  auto* doctrWords = doctrOutputEditor.findChild<QTreeWidget*>(QStringLiteral("documentOcrWords"));
  auto* doctrCompare = doctrOutputEditor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"));
  QVERIFY(doctrWords && doctrWords->topLevelItem(0) && doctrWords->topLevelItem(0)->child(1));
  QVERIFY(doctrCompare);
  doctrWords->setCurrentItem(doctrWords->topLevelItem(0)->child(1));
  doctrCompare->click();
  auto* doctrDialog = doctrOutputEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(doctrDialog);
  auto* doctrApply = doctrDialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
  QVERIFY(doctrApply);
  QVERIFY(doctrApply->isEnabled());
  QVERIFY(doctrApply->text().contains(QStringLiteral("Approve current output text")));
  auto* doctrReadings = doctrDialog->findChild<QComboBox*>(QStringLiteral("documentOcrReviewReadings"));
  QVERIFY(doctrReadings);
  doctrReadings->setCurrentIndex(doctrReadings->findData(QStringLiteral("recovered")));
  QVERIFY(doctrApply->isEnabled());

  document_ocr::Editor staleEditor;
  document_ocr::Page stalePage = page;
  stalePage.modelResults.at(QStringLiteral("chandra")).geometryKey = QByteArrayLiteral("old");
  staleEditor.display(image, stalePage, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {},
                      markdownPath);
  auto* staleWords = staleEditor.findChild<QTreeWidget*>(QStringLiteral("documentOcrWords"));
  auto* staleCompare = staleEditor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"));
  QVERIFY(staleWords && staleWords->topLevelItem(0) && staleWords->topLevelItem(0)->child(1) && staleCompare);
  staleWords->setCurrentItem(staleWords->topLevelItem(0)->child(1));
  staleCompare->click();
  auto* staleDialog = staleEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(staleDialog);
  auto* staleStatus = staleDialog->findChild<QLabel*>(QStringLiteral("documentOcrChandraStatus"));
  auto* staleApply = staleDialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
  QVERIFY(staleStatus && staleApply);
  QVERIFY(staleStatus->text().contains(QStringLiteral("outdated")));
  QVERIFY(staleApply->isEnabled());
  QVERIFY(staleApply->text().contains(QStringLiteral("Approve current output text")));
  auto* staleChandra = staleDialog->findChild<QPushButton*>(QStringLiteral("documentOcrUseChandra"));
  QVERIFY(staleChandra && !staleChandra->isEnabled());
  auto* staleReadings = staleDialog->findChild<QComboBox*>(QStringLiteral("documentOcrReviewReadings"));
  QVERIFY(staleReadings);
  QCOMPARE(staleReadings->findData(QStringLiteral("recovered")), -1);

  document_ocr::Editor missingEngineEditor;
  document_ocr::Page missingEnginePage = page;
  missingEnginePage.modelResults.erase(QStringLiteral("pero"));
  missingEngineEditor.display(image, missingEnginePage, page.geometryKey, QStringLiteral("ces"),
                              {QStringLiteral("ces")}, {}, markdownPath);
  auto* missingWords = missingEngineEditor.findChild<QTreeWidget*>(QStringLiteral("documentOcrWords"));
  auto* missingCompare = missingEngineEditor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"));
  QVERIFY(missingWords && missingWords->topLevelItem(0) && missingWords->topLevelItem(0)->child(1) && missingCompare);
  missingWords->setCurrentItem(missingWords->topLevelItem(0)->child(1));
  missingCompare->click();
  auto* missingDialog = missingEngineEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(missingDialog);
  auto* missingSuggestion = missingDialog->findChild<QLabel*>(QStringLiteral("documentOcrConsensusSuggestion"));
  auto* missingApply = missingDialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
  QVERIFY(missingSuggestion && missingApply);
  QVERIFY(!missingDialog->findChild<QPushButton*>(QStringLiteral("documentOcrUsePero")));
  QVERIFY(missingSuggestion->text().contains(QStringLiteral("No majority")));
  QVERIFY(missingApply->isEnabled());
  QVERIFY(missingApply->text().contains(QStringLiteral("Approve current output text")));

  document_ocr::Editor staleTesseractEditor;
  document_ocr::Page staleTesseractPage = page;
  staleTesseractPage.modelResults.at(QStringLiteral("tesseract")).geometryKey = QByteArrayLiteral("old");
  staleTesseractEditor.display(image, staleTesseractPage, page.geometryKey, QStringLiteral("ces"),
                               {QStringLiteral("ces")}, {}, markdownPath);
  auto* staleTesseractWords = staleTesseractEditor.findChild<QTreeWidget*>(QStringLiteral("documentOcrWords"));
  auto* staleTesseractCompare
      = staleTesseractEditor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"));
  QVERIFY(staleTesseractWords && staleTesseractWords->topLevelItem(0) && staleTesseractWords->topLevelItem(0)->child(1)
          && staleTesseractCompare);
  staleTesseractWords->setCurrentItem(staleTesseractWords->topLevelItem(0)->child(1));
  staleTesseractCompare->click();
  auto* staleTesseractDialog = staleTesseractEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(staleTesseractDialog);
  auto* staleTesseractApply
      = staleTesseractDialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
  QVERIFY(staleTesseractApply && !staleTesseractApply->isEnabled());

  document_ocr::Editor chandraOnlyDifference;
  document_ocr::Page samePage = page;
  samePage.modelResults.erase(QStringLiteral("pero"));
  samePage.modelResults.at(QStringLiteral("doctr")).paragraphs[0].lines[0].words[1].text = QStringLiteral("první");
  chandraOnlyDifference.display(image, samePage, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {},
                                markdownPath);
  chandraOnlyDifference.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* chandraOnlyDialog = chandraOnlyDifference.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(chandraOnlyDialog);
  auto* chandraOnlyIssues = chandraOnlyDialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  QVERIFY(chandraOnlyIssues);
  QCOMPARE(chandraOnlyIssues->count(), 1);
  QVERIFY(chandraOnlyIssues->item(0)->text().contains(QStringLiteral("první")));

  document_ocr::Editor progressionEditor;
  document_ocr::Page progressionPage = samePage;
  progressionPage.modelResults.at(QStringLiteral("doctr")).paragraphs[0].lines[0].words[0].text
      = QStringLiteral("different");
  progressionEditor.display(image, progressionPage, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")},
                            {}, markdownPath);
  progressionEditor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* progressionDialog = progressionEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(progressionDialog);
  progressionDialog->resize(760, 700);
  auto* progressionColumns = progressionDialog->findChild<QSplitter*>();
  QVERIFY(progressionColumns);
  progressionColumns->setSizes({80, 120, 300, 160});
  QCoreApplication::processEvents();
  const QSize reviewSize = progressionDialog->size();
  const QList<int> reviewColumns = progressionColumns->sizes();
  QVERIFY(reviewSize != QSize(1050, 620));
  auto* progressionReadings = progressionDialog->findChild<QComboBox*>(QStringLiteral("documentOcrReviewReadings"));
  auto* progressionApply = progressionDialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
  QVERIFY(progressionReadings && progressionApply);
  const int alternate = progressionReadings->findData(QStringLiteral("do"));
  QVERIFY(alternate > 0);
  progressionReadings->setCurrentIndex(alternate);
  QVERIFY(progressionApply->isEnabled());
  progressionApply->click();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  progressionDialog = progressionEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(progressionDialog);
  QCOMPARE(progressionDialog->size(), reviewSize);
  progressionColumns = progressionDialog->findChild<QSplitter*>();
  QVERIFY(progressionColumns);
  QCOMPARE(progressionColumns->sizes(), reviewColumns);
  auto* progressionIssues = progressionDialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  QVERIFY(progressionIssues && progressionIssues->currentItem());
  QCOMPARE(progressionIssues->currentItem()->text(), QStringLiteral("první"));
  QTRY_VERIFY(progressionIssues->hasFocus());

  progressionDialog->showMaximized();
  QCoreApplication::processEvents();
  QVERIFY(progressionDialog->isMaximized());
  progressionReadings = progressionDialog->findChild<QComboBox*>(QStringLiteral("documentOcrReviewReadings"));
  progressionApply = progressionDialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
  QVERIFY(progressionReadings && progressionApply);
  const int recovered = progressionReadings->findData(QStringLiteral("recovered"));
  QVERIFY(recovered > 0);
  progressionReadings->setCurrentIndex(recovered);
  QVERIFY(progressionApply->isEnabled());
  progressionApply->click();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  progressionDialog = progressionEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(progressionDialog);
  QVERIFY(progressionDialog->isMaximized());

  document_ocr::Editor savedChandraEditor;
  savedChandraEditor.display(image, page, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {},
                             temporaryDirectory.filePath(QStringLiteral("missing.md")));
  savedChandraEditor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* savedDialog = savedChandraEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(savedDialog);
  auto* savedView = savedDialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareChandra"));
  auto* savedReadings = savedDialog->findChild<QComboBox*>(QStringLiteral("documentOcrReviewReadings"));
  QVERIFY(savedView && savedReadings);
  auto* savedChandraButton = savedDialog->findChild<QPushButton*>(QStringLiteral("documentOcrUseChandra"));
  QVERIFY(savedChandraButton && !savedChandraButton->isEnabled());
  QCOMPARE(savedView->toPlainText(), QStringLiteral("Do recovered vody."));
  QCOMPARE(savedReadings->findData(QStringLiteral("recovered")), -1);

  document_ocr::Editor unmatchedEditor;
  document_ocr::Page unmatchedPage = page;
  unmatchedPage.corrections.append({page.geometryKey, QRect(500, 500, 20, 20), QStringLiteral("correction")});
  unmatchedEditor.display(image, unmatchedPage, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {},
                          markdownPath);
  unmatchedEditor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* unmatchedDialog = unmatchedEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(unmatchedDialog);
  auto* unmatchedIssues = unmatchedDialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* unmatchedSummary = unmatchedDialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewSummary"));
  auto* unmatchedCrop = unmatchedDialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewCrop"));
  auto* unmatchedCount = unmatchedDialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewAgreementCount"));
  auto* unmatchedOutputRow = unmatchedDialog->findChild<QWidget*>(QStringLiteral("documentOcrReviewCurrentOutputRow"));
  auto* unmatchedOutput = unmatchedDialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewCurrentOutput"));
  auto* reviewListPanel = unmatchedDialog->findChild<QWidget*>(QStringLiteral("documentOcrReviewListPanel"));
  auto* reviewPreviewPanel = unmatchedDialog->findChild<QWidget*>(QStringLiteral("documentOcrReviewPreviewPanel"));
  QVERIFY(unmatchedIssues && unmatchedSummary && unmatchedCrop && unmatchedCount && unmatchedOutputRow
          && unmatchedOutput && reviewListPanel && reviewPreviewPanel && unmatchedIssues->count() > 0);
  QCOMPARE(unmatchedSummary->parentWidget(), reviewListPanel);
  QCOMPARE(unmatchedIssues->parentWidget(), reviewListPanel);
  QCOMPARE(unmatchedCrop->parentWidget(), reviewPreviewPanel);
  QCOMPARE(unmatchedOutputRow->parentWidget(), reviewPreviewPanel);
  QCOMPARE(unmatchedCount->parentWidget(), unmatchedOutputRow);
  QCOMPARE(unmatchedOutput->parentWidget(), unmatchedOutputRow);
  auto* outputStack = unmatchedOutputRow->findChild<QVBoxLayout*>();
  QVERIFY(outputStack);
  QCOMPARE(outputStack->count(), 2);
  QCOMPARE(outputStack->itemAt(0)->widget(), unmatchedOutput);
  QCOMPARE(outputStack->itemAt(1)->widget(), unmatchedCount);
  unmatchedIssues->setCurrentRow(unmatchedIssues->count() - 1);
  QCOMPARE(unmatchedCrop->text(), QStringLiteral("The scan crop is unavailable."));
  QCOMPARE(unmatchedOutput->text(), QStringLiteral("No matching output word"));
  unmatchedDialog->resize(1100, 800);
  unmatchedDialog->show();
  QTRY_VERIFY(unmatchedDialog->isVisible());
  QTRY_VERIFY(reviewPreviewPanel->width() > reviewListPanel->width());
  QTRY_VERIFY(unmatchedOutput->width() >= unmatchedOutput->fontMetrics().horizontalAdvance(unmatchedOutput->text()));
  QVERIFY2(unmatchedOutput->height() < 2 * unmatchedOutput->fontMetrics().height(),
           qPrintable(QStringLiteral("Output label size %1x%2; font height %3")
                          .arg(unmatchedOutput->width())
                          .arg(unmatchedOutput->height())
                          .arg(unmatchedOutput->fontMetrics().height())));

  document_ocr::Editor groupEditor;
  QImage groupImage(320, 40, QImage::Format_RGB32);
  groupImage.fill(Qt::white);
  document_ocr::Page groupPage;
  groupPage.geometryKey = page.geometryKey;
  document_ocr::Paragraph groupParagraph;
  groupParagraph.box = groupImage.rect();
  groupParagraph.lines.append(document_ocr::Line{groupImage.rect(),
                                                 0,
                                                 0,
                                                 {{"páru", QRect(5, 5, 30, 20)},
                                                  {"do", QRect(40, 5, 20, 20)},
                                                  {"teplot", QRect(65, 5, 40, 20)},
                                                  {"500", QRect(110, 5, 30, 20)},
                                                  {"C.", QRect(142, 5, 10, 20)},
                                                  {"Výhodou", QRect(160, 5, 50, 20)},
                                                  {"je", QRect(215, 5, 15, 20)},
                                                  {"nízký", QRect(235, 5, 35, 20)}}});
  groupPage.paragraphs = {groupParagraph};
  document_ocr::OcrModelResult groupTesseract;
  groupTesseract.model = QStringLiteral("tesseract");
  groupTesseract.geometryKey = page.geometryKey;
  groupTesseract.paragraphs = groupPage.paragraphs;
  groupPage.modelResults.emplace(groupTesseract.model, groupTesseract);
  const QString groupMarkdown = QStringLiteral("páru do teplot 500°C. Výhodou je nízký");
  document_ocr::OcrModelResult groupChandra;
  groupChandra.model = QStringLiteral("chandra");
  groupChandra.geometryKey = page.geometryKey;
  groupChandra.markdown = groupMarkdown;
  groupPage.modelResults.emplace(groupChandra.model, groupChandra);
  const QString groupPath = temporaryDirectory.filePath(QStringLiteral("group.md"));
  QFile groupFile(groupPath);
  QVERIFY(groupFile.open(QIODevice::WriteOnly));
  QCOMPARE(groupFile.write(groupMarkdown.toUtf8()), qint64(groupMarkdown.toUtf8().size()));
  groupFile.close();
  document_ocr::Page groupChanged;
  connect(&groupEditor, &document_ocr::Editor::edited, &groupEditor,
          [&](const document_ocr::Page& changed) { groupChanged = changed; });
  groupEditor.display(groupImage, groupPage, groupPage.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {},
                      groupPath);
  groupEditor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* groupDialog = groupEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(groupDialog);
  auto* groupIssues = groupDialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* groupReadings = groupDialog->findChild<QComboBox*>(QStringLiteral("documentOcrReviewReadings"));
  auto* groupApply = groupDialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
  auto* groupChandraView = groupDialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareChandra"));
  auto* groupCurrentOutput = groupDialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewCurrentOutput"));
  QVERIFY(groupIssues && groupReadings && groupApply && groupChandraView && groupCurrentOutput);
  QCOMPARE(groupIssues->count(), 1);
  QVERIFY(groupIssues->currentItem());
  QCOMPARE(groupIssues->currentItem()->text(), QStringLiteral("500 C."));
  QCOMPARE(groupCurrentOutput->property("ocrRawText").toString(), QStringLiteral("500 C."));
  QVERIFY(!groupChandraView->textCursor().hasSelection());
  QCOMPARE(groupChandraView->extraSelections().last().cursor.selectedText(), QStringLiteral("500°C."));
  const int groupReading = groupReadings->findData(QStringLiteral("500°C."));
  QVERIFY(groupReading > 0);
  groupReadings->setCurrentIndex(groupReading);
  QVERIFY(groupApply->isEnabled());
  groupApply->click();
  QCOMPARE(groupChanged.corrections.size(), 1);
  const auto groupOutput = document_ocr::outputParagraphs(groupChanged);
  QCOMPARE(groupOutput[0].lines[0].words[3].text, QStringLiteral("500°C."));
  QCOMPARE(groupOutput[0].lines[0].words[4].text, QStringLiteral("Výhodou"));
  QCOMPARE(groupChanged.paragraphs[0].lines[0].words[4].text, QStringLiteral("C."));
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  groupDialog = groupEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(groupDialog);
  groupIssues = groupDialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  groupCurrentOutput = groupDialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewCurrentOutput"));
  QVERIFY(groupIssues && groupCurrentOutput);
  const auto approved = groupIssues->findItems(QStringLiteral("500°C. (approved)"), Qt::MatchExactly);
  QCOMPARE(approved.size(), 1);
  groupIssues->setCurrentItem(approved.first());
  QCOMPARE(groupCurrentOutput->property("ocrRawText").toString(), QStringLiteral("500°C."));

  document_ocr::Page punctuationPage;
  punctuationPage.geometryKey = page.geometryKey;
  document_ocr::Paragraph punctuationParagraph;
  punctuationParagraph.box = QRect(0, 0, 400, 40);
  punctuationParagraph.lines.append(document_ocr::Line{punctuationParagraph.box,
                                                       0,
                                                       0,
                                                       {{"Ústavu", QRect(5, 5, 35, 20)},
                                                        {"jaderných", QRect(45, 5, 50, 20)},
                                                        {"paliv", QRect(100, 5, 30, 20)},
                                                        {"-", QRect(135, 5, 4, 20)},
                                                        {"VZUPsměřuje", QRect(141, 5, 100, 20)},
                                                        {"k", QRect(250, 5, 8, 20)},
                                                        {"vytvoření", QRect(265, 5, 50, 20)},
                                                        {"slitin", QRect(320, 5, 40, 20)}}});
  punctuationPage.paragraphs = {punctuationParagraph};
  document_ocr::OcrModelResult punctuationTesseract;
  punctuationTesseract.model = QStringLiteral("tesseract");
  punctuationTesseract.geometryKey = page.geometryKey;
  punctuationTesseract.paragraphs = punctuationPage.paragraphs;
  punctuationPage.modelResults.emplace(punctuationTesseract.model, punctuationTesseract);
  const QString punctuationMarkdown = QStringLiteral("Ústavu jaderných paliv - VZUP směřuje k vytvoření slitin");
  document_ocr::OcrModelResult punctuationChandra;
  punctuationChandra.model = QStringLiteral("chandra");
  punctuationChandra.geometryKey = page.geometryKey;
  punctuationChandra.markdown = punctuationMarkdown;
  punctuationPage.modelResults.emplace(punctuationChandra.model, punctuationChandra);
  const QString punctuationPath = temporaryDirectory.filePath(QStringLiteral("punctuation.md"));
  QFile punctuationFile(punctuationPath);
  QVERIFY(punctuationFile.open(QIODevice::WriteOnly));
  QCOMPARE(punctuationFile.write(punctuationMarkdown.toUtf8()), qint64(punctuationMarkdown.toUtf8().size()));
  punctuationFile.close();
  document_ocr::Editor punctuationEditor;
  document_ocr::Page punctuationChanged;
  connect(&punctuationEditor, &document_ocr::Editor::edited, &punctuationEditor,
          [&](const document_ocr::Page& changed) { punctuationChanged = changed; });
  QImage punctuationImage(400, 40, QImage::Format_RGB32);
  punctuationImage.fill(Qt::white);
  punctuationEditor.display(punctuationImage, punctuationPage, punctuationPage.geometryKey, QStringLiteral("ces"),
                            {QStringLiteral("ces")}, {}, punctuationPath);
  punctuationEditor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* punctuationDialog = punctuationEditor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(punctuationDialog);
  auto* punctuationIssues = punctuationDialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  QVERIFY(punctuationIssues);
  const auto punctuationIssue = punctuationIssues->findItems(QStringLiteral("- VZUPsměřuje"), Qt::MatchExactly);
  QCOMPARE(punctuationIssue.size(), 1);
  punctuationIssues->setCurrentItem(punctuationIssue.first());
  auto* useChandra = punctuationDialog->findChild<QPushButton*>(QStringLiteral("documentOcrUseChandra"));
  QVERIFY(useChandra && useChandra->isEnabled());
  QPointer<QDialog> guardedDialog = punctuationDialog;
  QTimer::singleShot(0, &punctuationEditor, [guardedDialog] {
    if (guardedDialog) {
      if (auto* warning = guardedDialog->findChild<QMessageBox*>()) {
        warning->reject();
      }
    }
  });
  useChandra->click();
  QCOMPARE(punctuationChanged.corrections.size(), 1);
  QCOMPARE(document_ocr::outputParagraphs(punctuationChanged)[0].lines[0].words[3].text,
           QStringLiteral("- VZUP směřuje"));
  QCOMPARE(document_ocr::unresolvedOcrCorrections(punctuationChanged), 0);
}

void TestUxQt::testDocumentOcrReviewShortcutsAndOmission() {
  const QByteArray geometry = QByteArrayLiteral("current");
  QImage image(100, 40, QImage::Format_RGB32);
  image.fill(Qt::white);
  document_ocr::Paragraph paragraph;
  paragraph.box = image.rect();
  paragraph.lines.append(document_ocr::Line{
      paragraph.box,
      0,
      0,
      {{"do", QRect(5, 5, 20, 20)}, {"first", QRect(30, 5, 20, 20)}, {"vody", QRect(55, 5, 20, 20)}}});
  document_ocr::Page page;
  page.geometryKey = geometry;
  page.paragraphs = {paragraph};
  for (const auto& [model, reading] : {std::pair{QStringLiteral("tesseract"), QStringLiteral("first")},
                                       std::pair{QStringLiteral("pero"), QStringLiteral("third")},
                                       std::pair{QStringLiteral("doctr"), QStringLiteral("second")}}) {
    document_ocr::OcrModelResult result;
    result.model = model;
    result.geometryKey = geometry;
    result.paragraphs = {paragraph};
    result.paragraphs[0].lines[0].words[1].text = reading;
    page.modelResults.emplace(model, result);
  }
  page.modelResults.at(QStringLiteral("doctr")).paragraphs[0].lines[0].words[2].text = QStringLiteral("water");
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("page.md"));
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write("do recovered vody"), qint64(17));
  file.close();
  document_ocr::OcrModelResult chandra;
  chandra.model = QStringLiteral("chandra");
  chandra.geometryKey = geometry;
  chandra.markdown = QStringLiteral("do recovered vody");
  page.modelResults.emplace(chandra.model, chandra);

  struct ShortcutCase {
    Qt::Key key;
    QString button;
    QString expected;
  };
  for (const ShortcutCase& test :
       {ShortcutCase{Qt::Key_1, QStringLiteral("documentOcrUseTesseract"), QStringLiteral("first")},
        ShortcutCase{Qt::Key_2, QStringLiteral("documentOcrUsePero"), QStringLiteral("third")},
        ShortcutCase{Qt::Key_3, QStringLiteral("documentOcrUseDoctr"), QStringLiteral("second")},
        ShortcutCase{Qt::Key_4, QStringLiteral("documentOcrUseChandra"), QStringLiteral("recovered")}}) {
    document_ocr::Editor editor;
    document_ocr::Page result;
    bool changed = false;
    connect(&editor, &document_ocr::Editor::edited, &editor, [&](const document_ocr::Page& edited) {
      result = edited;
      changed = true;
    });
    editor.display(image, page, geometry, QStringLiteral("eng"), {QStringLiteral("eng")}, {}, path);
    editor.show();
    editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
    auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
    QVERIFY(dialog);
    auto* issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
    auto* button = dialog->findChild<QPushButton*>(test.button);
    QVERIFY(issues && button && button->isEnabled());
    QTRY_VERIFY(issues->hasFocus());
    QTest::keyClick(issues, test.key, Qt::ControlModifier);
    QTRY_VERIFY(changed);
    QCOMPARE(document_ocr::outputParagraphs(result)[0].lines[0].words[1].text, test.expected);
    QCOMPARE(result.reviewApprovals.size(), test.key == Qt::Key_1 ? 1 : 0);
    QCOMPARE(result.corrections.size(), test.key == Qt::Key_1 ? 0 : 1);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
    QVERIFY(dialog);
    issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
    QVERIFY(issues);
    QVERIFY(issues->currentItem());
    QCOMPARE(issues->currentItem()->text(), test.expected + QStringLiteral(" (approved)"));
    QVERIFY(!issues->findItems(test.expected + QStringLiteral(" (approved)"), Qt::MatchExactly).isEmpty());
  }

  for (const bool prepared : {false, true}) {
    document_ocr::Editor editor;
    document_ocr::Page result;
    bool changed = false;
    connect(&editor, &document_ocr::Editor::edited, &editor, [&](const document_ocr::Page& edited) {
      result = edited;
      changed = true;
    });
    editor.display(image, page, geometry, QStringLiteral("eng"), {QStringLiteral("eng")}, {}, path);
    editor.show();
    editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
    auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
    QVERIFY(dialog);
    auto* issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
    auto* text = dialog->findChild<QLineEdit*>(QStringLiteral("documentOcrReviewCorrection"));
    QVERIFY(issues && text);
    if (prepared) {
      text->setText(QStringLiteral("typed"));
      text->setFocus();
      QTRY_VERIFY(text->hasFocus());
      QTest::keyClick(text, Qt::Key_Enter, Qt::ControlModifier);
    } else {
      QTRY_VERIFY(issues->hasFocus());
      QTest::keyClick(issues, Qt::Key_Return, Qt::ControlModifier);
    }
    QTRY_VERIFY2(changed,
                 prepared ? "Ctrl+keypad Enter with a prepared correction" : "Ctrl+Enter without a correction");
    QCOMPARE(document_ocr::outputParagraphs(result)[0].lines[0].words[1].text,
             prepared ? QStringLiteral("typed") : QStringLiteral("first"));
    QCOMPARE(result.corrections.size(), prepared ? 1 : 0);
    QCOMPARE(result.reviewApprovals.size(), prepared ? 0 : 1);
  }

  document_ocr::Editor editor;
  document_ocr::Page result;
  connect(&editor, &document_ocr::Editor::edited, &editor, [&](const document_ocr::Page& edited) { result = edited; });
  editor.display(image, page, geometry, QStringLiteral("eng"), {QStringLiteral("eng")}, {}, path);
  editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* omit = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrOmit"));
  QVERIFY(omit && omit->isEnabled());
  omit->click();
  QCOMPARE(result.corrections.size(), 1);
  QVERIFY(result.corrections[0].omitted);
  QCOMPARE(document_ocr::outputParagraphs(result)[0].lines[0].words.size(), 2);
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  QVERIFY(issues && issues->currentItem());
  const auto omitted = issues->findItems(QStringLiteral("Omitted from output:"), Qt::MatchStartsWith);
  QCOMPARE(omitted.size(), 1);
  QCOMPARE(issues->currentItem()->text(), omitted.first()->text());
  QVERIFY(omitted.first()->font().strikeOut());
  auto* omittedOutput = dialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewCurrentOutput"));
  QVERIFY(omittedOutput && omittedOutput->font().strikeOut());
  QCOMPARE(omittedOutput->property("ocrRawText").toString(), QStringLiteral("Omitted from output: first"));
  auto* restore = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrDiscardCorrection"));
  QVERIFY(restore && restore->isEnabled());
  QCOMPARE(restore->text(), QStringLiteral("Undo omission"));
  restore->click();
  QVERIFY(!dialog->findChild<QMessageBox*>());
  QVERIFY(result.corrections.isEmpty());
  QCOMPARE(document_ocr::outputParagraphs(result)[0].lines[0].words[1].text, QStringLiteral("first"));

  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* useChandra = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrUseChandra"));
  QVERIFY(useChandra && useChandra->isEnabled());
  useChandra->click();
  QCOMPARE(document_ocr::outputParagraphs(result)[0].lines[0].words[1].text, QStringLiteral("recovered"));
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  const auto corrected = issues->findItems(QStringLiteral("recovered (approved)"), Qt::MatchExactly);
  QCOMPARE(corrected.size(), 1);
  issues->setCurrentItem(corrected.first());
  omit = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrOmit"));
  QVERIFY(omit && omit->isEnabled());
  omit->click();
  QVERIFY(result.corrections[0].omitted && result.corrections[0].restoreCorrection);
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  const auto omittedCorrection = issues->findItems(QStringLiteral("Omitted from output:"), Qt::MatchStartsWith);
  QCOMPARE(omittedCorrection.size(), 1);
  issues->setCurrentItem(omittedCorrection.first());
  restore = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrDiscardCorrection"));
  QVERIFY(restore && restore->isEnabled());
  QCOMPARE(restore->text(), QStringLiteral("Undo omission"));
  restore->click();
  QCOMPARE(result.corrections.size(), 1);
  QVERIFY(!result.corrections[0].omitted);
  QCOMPARE(document_ocr::outputParagraphs(result)[0].lines[0].words[1].text, QStringLiteral("recovered"));
}

void TestUxQt::testDocumentOcrExcludesSelectedDuplicateWordBox() {
  using namespace document_ocr;
  const QByteArray geometry = QByteArrayLiteral("current");
  const QRect duplicateBox(50, 10, 28, 20);
  QImage image(180, 60, QImage::Format_RGB32);
  image.fill(Qt::white);
  Paragraph paragraph;
  paragraph.box = image.rect();
  paragraph.lines = {{image.rect(),
                      0,
                      0,
                      {{"before", QRect(5, 10, 40, 20)},
                       {QStringLiteral("/19/"), duplicateBox},
                       {QStringLiteral("/19/"), duplicateBox},
                       {"after", QRect(90, 10, 40, 20)}}}};

  Page page;
  page.geometryKey = geometry;
  page.rasterSize = image.size();
  page.model = QStringLiteral("pero");
  page.outputModel = OutputModel::Pero;
  OcrModelResult pero;
  pero.model = QStringLiteral("pero");
  pero.geometryKey = geometry;
  pero.paragraphs = {paragraph};
  page.modelResults.emplace(pero.model, pero);
  OcrModelResult tesseract = pero;
  tesseract.model = QStringLiteral("tesseract");
  tesseract.paragraphs[0].lines[0].words[1].text = QStringLiteral("19");
  tesseract.paragraphs[0].lines[0].words[2].text = QStringLiteral("19");
  page.modelResults.emplace(tesseract.model, tesseract);

  Editor editor;
  Page changed;
  connect(&editor, &Editor::edited, &editor, [&](const Page& result) { changed = result; });
  editor.display(image, page, geometry, QStringLiteral("ces"), {QStringLiteral("ces")}, {});
  editor.show();
  editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"))->click();
  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* omit = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrOmit"));
  QVERIFY(issues && omit);
  const auto duplicateIssues = issues->findItems(QStringLiteral("/19/"), Qt::MatchExactly);
  QCOMPARE(duplicateIssues.size(), 2);
  issues->setCurrentItem(duplicateIssues.last());
  QVERIFY(omit->isEnabled());

  bool warningShown = false;
  QTimer::singleShot(0, &editor, [&] {
    if (auto* warning = editor.findChild<QMessageBox*>()) {
      warningShown = true;
      warning->accept();
    }
  });
  omit->click();
  QCoreApplication::processEvents();
  QVERIFY(!warningShown);
  QCOMPARE(changed.corrections.size(), 1);
  QCOMPARE(changed.corrections[0].anchorWordIndex, 2);
  QCOMPARE(unresolvedOcrCorrections(changed), 0);

  const auto output = outputParagraphs(changed);
  QCOMPARE(output[0].lines[0].words.size(), 3);
  QCOMPARE(output[0].lines[0].words[1].text, QStringLiteral("/19/"));
  QCOMPARE(output[0].lines[0].words[1].box, duplicateBox);

  QDomDocument document;
  document.appendChild(toXml(changed, document));
  const auto restored = fromXml(document.documentElement());
  QVERIFY(restored);
  QCOMPARE(restored->corrections[0].anchorWordIndex, 2);
  QCOMPARE(outputParagraphs(*restored)[0].lines[0].words.size(), 3);
  QCOMPARE(outputParagraphs(*restored)[0].lines[0].words[1].text, QStringLiteral("/19/"));
}

void TestUxQt::testDocumentOcrComparisonReviewProgress() {
  using namespace document_ocr;
  Page page;
  page.geometryKey = QByteArrayLiteral("current");
  QImage image(320, 60, QImage::Format_RGB32);
  image.fill(Qt::white);
  Paragraph paragraph;
  paragraph.box = image.rect();
  paragraph.lines = {{paragraph.box, 0, 0, {{"first", QRect(10, 10, 45, 20)}, {"second", QRect(70, 10, 55, 20)}}}};
  page.paragraphs = {paragraph};
  QCOMPARE(comparisonReviewStatus(page), ComparisonReviewStatus::Unavailable);
  OcrModelResult source;
  source.geometryKey = page.geometryKey;
  source.paragraphs = page.paragraphs;
  page.modelResults.emplace(QStringLiteral("tesseract"), source);
  auto& words = source.paragraphs[0].lines[0].words;
  words[0].text = QStringLiteral("other");
  words[1].text = QStringLiteral("different");
  words.append({"source-only", QRect(170, 10, 85, 20)});
  page.modelResults.emplace(QStringLiteral("doctr"), source);
  QCOMPARE(comparisonReviewStatus(page), ComparisonReviewStatus::NotCompared);
  QVERIFY(Filter::thumbnailStatus(page).ocrComparisonNeeded);

  Editor editor;
  int edits = 0;
  connect(&editor, &Editor::comparisonReviewChanged, &editor,
          [&](const std::optional<ComparisonReview>& review) { page.comparisonReview = review; });
  connect(&editor, &Editor::edited, &editor, [&](const Page& changed) {
    page = changed;
    ++edits;
  });
  editor.display(image, page, page.geometryKey, QStringLiteral("eng"), {QStringLiteral("eng")}, {});
  auto* compare = editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"));
  QVERIFY(compare && compare->isEnabled());
  editor.show();
  compare->click();
  QCOMPARE(edits, 0);
  QCOMPARE(comparisonReviewStatus(page), ComparisonReviewStatus::Pending);
  QCOMPARE(Filter::thumbnailStatus(page).pendingOcrDifferences, 2);

  auto* initialDialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(initialDialog);
  auto* initialIssues = initialDialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* initialSuggestion = initialDialog->findChild<QLabel*>(QStringLiteral("documentOcrConsensusSuggestion"));
  auto* initialApply = initialDialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
  QVERIFY(initialIssues && initialSuggestion && initialApply);
  QCOMPARE(initialIssues->currentItem()->text(), QStringLiteral("first"));
  const auto informational
      = initialIssues->findItems(QStringLiteral("docTR only (not in output): source-only"), Qt::MatchExactly);
  QCOMPARE(informational.size(), 1);
  initialIssues->setCurrentItem(informational.first());
  QVERIFY(initialSuggestion->text().contains(QStringLiteral("Check or edit this OCR reading")));
  auto* initialAdd = initialDialog->findChild<QPushButton*>(QStringLiteral("documentOcrAddOutputText"));
  QVERIFY(initialAdd && initialAdd->isEnabled());
  QVERIFY(!initialApply->isEnabled());
  initialIssues->setCurrentItem(initialIssues->findItems(QStringLiteral("first"), Qt::MatchExactly).first());

  for (int remaining : {1, 0}) {
    auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
    QVERIFY(dialog);
    auto* issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
    QVERIFY(issues);
    auto* summary = dialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewSummary"));
    QVERIFY(summary);
    QVERIFY(summary->text().contains(QStringLiteral("Approved: %1").arg(1 - remaining)));
    QVERIFY(summary->text().contains(QStringLiteral("To review: %1").arg(remaining + 1)));
    QTRY_VERIFY(issues->hasFocus());
    if (remaining == 1) {
      QCOMPARE(issues->currentItem()->text(), QStringLiteral("first"));
      QTest::keyClick(issues, Qt::Key_Up, Qt::ControlModifier);
      QCOMPARE(issues->currentItem()->text(), QStringLiteral("first"));
      QTest::keyClick(issues, Qt::Key_Down, Qt::ControlModifier);
      QCOMPARE(issues->currentItem()->text(), QStringLiteral("second"));
      QTest::keyClick(issues, Qt::Key_Up, Qt::ControlModifier);
      QCOMPARE(issues->currentItem()->text(), QStringLiteral("first"));
    } else {
      QCOMPARE(issues->currentItem()->text(), QStringLiteral("second"));
      QTest::keyClick(issues, Qt::Key_Up, Qt::ControlModifier);
      QCOMPARE(issues->currentItem()->text(), QStringLiteral("second"));
    }
    const auto items
        = issues->findItems(remaining ? QStringLiteral("first") : QStringLiteral("second"), Qt::MatchExactly);
    QCOMPARE(items.size(), 1);
    issues->setCurrentItem(items.first());
    auto* approve = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
    QVERIFY(approve && approve->isEnabled());
    approve->click();
    QCOMPARE(Filter::thumbnailStatus(page).pendingOcrDifferences, remaining);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  QCOMPARE(comparisonReviewStatus(page), ComparisonReviewStatus::Complete);
  QCOMPARE(edits, 2);
  QVERIFY(!page.confirmed);
  const auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* summary = dialog->findChild<QLabel*>(QStringLiteral("documentOcrReviewSummary"));
  QVERIFY(summary);
  QVERIFY(summary->text().contains(QStringLiteral("Approved: 2")));
  QVERIFY(summary->text().contains(QStringLiteral("To review: 0")));
  auto* issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  QVERIFY(issues);
  QCOMPARE(issues->findItems(QStringLiteral("docTR only (not in output): source-only"), Qt::MatchExactly).size(), 1);

  page.corrections.append({page.geometryKey, QRect(400, 400, 40, 20), QStringLiteral("unmatched")});
  editor.display(image, page, page.geometryKey, QStringLiteral("eng"), {QStringLiteral("eng")}, {});
  compare->click();
  QCOMPARE(comparisonReviewStatus(page), ComparisonReviewStatus::Pending);
  QCOMPARE(Filter::thumbnailStatus(page).pendingOcrDifferences, 1);
}

void TestUxQt::testDocumentOcrAddsAlternativeTextToOutput() {
  using namespace document_ocr;
  Page page;
  page.geometryKey = QByteArrayLiteral("current");
  page.rasterSize = QSize(200, 60);
  page.outputModel = OutputModel::Pero;
  QImage image(page.rasterSize, QImage::Format_RGB32);
  image.fill(Qt::white);
  Paragraph outputParagraph;
  outputParagraph.box = image.rect();
  outputParagraph.lines = {{outputParagraph.box, 0, 0, {{"base", QRect(10, 10, 45, 20)}}}};
  OcrModelResult pero;
  pero.model = QStringLiteral("pero");
  pero.geometryKey = page.geometryKey;
  pero.rasterSize = page.rasterSize;
  pero.paragraphs = {outputParagraph};
  page.modelResults.emplace(QStringLiteral("pero"), pero);
  OcrModelResult tesseract = pero;
  tesseract.model = QStringLiteral("tesseract");
  tesseract.paragraphs[0].lines[0].words.append({QStringLiteral("->α"), QRect(90, 24, 40, 8)});
  page.paragraphs = tesseract.paragraphs;
  page.modelResults.emplace(QStringLiteral("tesseract"), tesseract);

  Editor editor;
  int edits = 0;
  connect(&editor, &Editor::edited, &editor, [&](const Page& changed) {
    page = changed;
    ++edits;
  });
  editor.display(image, page, page.geometryKey, QStringLiteral("eng"), {QStringLiteral("eng")}, {});
  auto* compare = editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"));
  QVERIFY(compare && compare->isEnabled());
  compare->click();

  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* issues = dialog->findChild<QListWidget*>(QStringLiteral("documentOcrReviewIssues"));
  auto* text = dialog->findChild<QLineEdit*>(QStringLiteral("documentOcrReviewCorrection"));
  auto* add = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrAddOutputText"));
  QVERIFY(issues && text && add);
  const auto sourceOnly = issues->findItems(QStringLiteral("Tesseract only (not in output): ->α"), Qt::MatchExactly);
  QCOMPARE(sourceOnly.size(), 1);
  issues->setCurrentItem(sourceOnly.first());
  QCOMPARE(text->text(), QStringLiteral("->α"));
  QVERIFY(add->isEnabled());
  text->setText(QStringLiteral("alpha"));
  QVERIFY(add->isEnabled());
  add->click();

  QCOMPARE(edits, 1);
  QCOMPARE(page.textAdditions.size(), 1);
  QCOMPARE(page.textAdditions.first().sourceModel, QStringLiteral("tesseract"));
  QCOMPARE(page.textAdditions.first().outputModel, QStringLiteral("pero"));
  QCOMPARE(page.textAdditions.first().text, QStringLiteral("alpha"));
  QCOMPARE(page.textAdditions.first().box.height(), 8);
  const OcrModelResult& unchangedTesseract = page.modelResults.at(QStringLiteral("tesseract"));
  QCOMPARE(unchangedTesseract.paragraphs[0].lines[0].words[1].text, QStringLiteral("->α"));
  const OcrModelResult& unchangedPero = page.modelResults.at(QStringLiteral("pero"));
  QVERIFY(!unchangedPero.paragraphs.isEmpty());
  QVERIFY(!unchangedPero.paragraphs[0].lines.isEmpty());
  const auto addedOutput = outputParagraphs(page);
  QVERIFY(!addedOutput.isEmpty());
  QVERIFY(!addedOutput[0].lines.isEmpty());
  QCOMPARE(addedOutput[0].lines[0].words.size(), 2);
  QCOMPARE(addedOutput[0].lines[0].words[1].text, QStringLiteral("alpha"));
  QCOMPARE(addedOutput[0].lines[0].words[1].box.height(), 20);

  QDomDocument document;
  document.appendChild(toXml(page, document));
  auto restored = fromXml(document.documentElement());
  QVERIFY(restored);
  QCOMPARE(restored->textAdditions.size(), 1);
  QCOMPARE(restored->textAdditions.first().box.height(), 8);
  QVERIFY(restored->outputModel && *restored->outputModel == OutputModel::Pero);
  QVERIFY(restored->modelResults.find(QStringLiteral("pero")) != restored->modelResults.end());
  const OcrModelResult& restoredPero = restored->modelResults.at(QStringLiteral("pero"));
  QVERIFY(!restoredPero.paragraphs.isEmpty());
  QVERIFY(!restoredPero.paragraphs[0].lines.isEmpty());
  const auto restoredPeroOutput = outputParagraphs(*restored);
  QVERIFY(!restoredPeroOutput.isEmpty());
  QVERIFY(!restoredPeroOutput[0].lines.isEmpty());
  QCOMPARE(restoredPeroOutput[0].lines[0].words[1].text, QStringLiteral("alpha"));
  restored->outputModel = OutputModel::Tesseract;
  const auto restoredTesseractOutput = outputParagraphs(*restored);
  QCOMPARE(restoredTesseractOutput[0].lines[0].words[1].text, QStringLiteral("->α"));
  restored->outputModel = OutputModel::Pero;
  const auto restoredPeroOutputAgain = outputParagraphs(*restored);
  QCOMPARE(restoredPeroOutputAgain[0].lines[0].words[1].text, QStringLiteral("alpha"));
}

void TestUxQt::testDocumentOcrCorrectionAnchorsSurviveTextAddition() {
  using namespace document_ocr;
  const QByteArray geometry = QByteArrayLiteral("current");
  const QSize rasterSize(200, 60);
  const auto makePage = [&] {
    Page page;
    page.geometryKey = geometry;
    page.rasterSize = rasterSize;
    page.model = QStringLiteral("pero");
    page.outputModel = OutputModel::Pero;
    Paragraph paragraph;
    paragraph.box = QRect(0, 0, rasterSize.width(), rasterSize.height());
    paragraph.lines
        = {{paragraph.box,
            0,
            0,
            {{"before", QRect(10, 10, 40, 20)}, {"target", QRect(70, 10, 40, 20)}, {"after", QRect(130, 10, 40, 20)}}}};
    OcrModelResult pero;
    pero.model = QStringLiteral("pero");
    pero.geometryKey = geometry;
    pero.rasterSize = rasterSize;
    pero.paragraphs = {paragraph};
    page.modelResults.emplace(pero.model, pero);
    return page;
  };
  const auto addTextBeforeTarget = [&](Page& page) {
    return addOutputText(page, QRect(45, 10, 15, 20), rasterSize, QStringLiteral("inserted"),
                         QStringLiteral("tesseract"), geometry);
  };

  Page page = makePage();
  QVERIFY(correctOutputWord(page, 0, 0, 1, QStringLiteral("corrected"), geometry));
  QCOMPARE(page.corrections.size(), 1);
  QVERIFY(!page.corrections[0].anchorTokenIds.isEmpty());
  const QStringList anchorTokenIds = page.corrections[0].anchorTokenIds;
  QVERIFY(addTextBeforeTarget(page));
  QCOMPARE(page.corrections[0].anchorTokenIds, anchorTokenIds);
  QCOMPARE(unresolvedOcrCorrections(page), 0);
  auto output = outputParagraphs(page);
  QCOMPARE(output[0].lines[0].words.size(), 4);
  QCOMPARE(output[0].lines[0].words[0].text, QStringLiteral("before"));
  QCOMPARE(output[0].lines[0].words[1].text, QStringLiteral("inserted"));
  QCOMPARE(output[0].lines[0].words[2].text, QStringLiteral("corrected"));
  QCOMPARE(output[0].lines[0].words[3].text, QStringLiteral("after"));

  QDomDocument document;
  document.appendChild(toXml(page, document));
  const auto restored = fromXml(document.documentElement());
  QVERIFY(restored);
  QCOMPARE(restored->corrections[0].anchorTokenIds, anchorTokenIds);
  QCOMPARE(restored->textAdditions[0].id, page.textAdditions[0].id);
  QCOMPARE(unresolvedOcrCorrections(*restored), 0);
  QCOMPARE(outputParagraphs(*restored)[0].lines[0].words[2].text, QStringLiteral("corrected"));

  Page legacy = makePage();
  QVERIFY(correctOutputWord(legacy, 0, 0, 1, QStringLiteral("corrected"), geometry));
  legacy.corrections[0].anchorTokenIds.clear();
  QVERIFY(addTextBeforeTarget(legacy));
  QCOMPARE(unresolvedOcrCorrections(legacy), 0);
  QCOMPARE(outputParagraphs(legacy)[0].lines[0].words[2].text, QStringLiteral("corrected"));

  Page ambiguous = makePage();
  auto& duplicateWords = ambiguous.modelResults.at(QStringLiteral("pero")).paragraphs[0].lines[0].words;
  duplicateWords[1].text = QStringLiteral("duplicate");
  duplicateWords[2].text = QStringLiteral("duplicate");
  duplicateWords[2].box = duplicateWords[1].box;
  QVERIFY(correctOutputWord(ambiguous, 0, 0, 2, QStringLiteral("corrected"), geometry));
  ambiguous.corrections[0].anchorTokenIds.clear();
  QVERIFY(addOutputText(ambiguous, QRect(5, 10, 4, 20), rasterSize, QStringLiteral("prefix"),
                        QStringLiteral("tesseract"), geometry));
  QCOMPARE(unresolvedOcrCorrections(ambiguous), 1);
  output = outputParagraphs(ambiguous);
  QCOMPARE(output[0].lines[0].words[0].text, QStringLiteral("prefix"));
  QCOMPARE(output[0].lines[0].words[1].text, QStringLiteral("before"));
  QCOMPARE(output[0].lines[0].words[2].text, QStringLiteral("duplicate"));
  QCOMPARE(output[0].lines[0].words[3].text, QStringLiteral("duplicate"));
}

void TestUxQt::testDocumentOcrAllowsDoctrWithoutTesseract() {
  document_ocr::Editor editor;
  document_ocr::OptionsWidget options;
  connect(&editor, &document_ocr::Editor::pageControlsChanged, &options, &document_ocr::OptionsWidget::setPageContext);
  connect(&editor, &document_ocr::Editor::selectionChanged, &options,
          &document_ocr::OptionsWidget::setSelectedParagraph);
  QImage image(100, 100, QImage::Format_RGB32);
  image.fill(Qt::white);
  document_ocr::Page page;
  page.geometryKey = QByteArrayLiteral("geometry");
  page.lastOcrAttempt = document_ocr::OcrAttemptStatus::NoText;
  editor.display(image, page, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {});

  auto* modelSelector = editor.findChild<QComboBox*>(QStringLiteral("documentOcrModelSelector"));
  auto* doctrButton = options.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizeDoctr"));
  auto* reviewStatus = options.findChild<QLabel*>(QStringLiteral("documentOcrReviewStatus"));
  QVERIFY(modelSelector && doctrButton && reviewStatus);
  editor.setActiveModel(QStringLiteral("doctr"));
  QCOMPARE(modelSelector->currentData().toString(), QStringLiteral("doctr"));
  QVERIFY(doctrButton->isEnabled());
  QVERIFY(!reviewStatus->isHidden());
  QVERIFY(reviewStatus->text().contains(QStringLiteral("Tesseract found no text")));
}

void TestUxQt::testDocumentOcrActiveModelSelection() {
  document_ocr::Editor editor;
  document_ocr::OptionsWidget options;
  connect(&editor, &document_ocr::Editor::pageControlsChanged, &options, &document_ocr::OptionsWidget::setPageContext);
  connect(&editor, &document_ocr::Editor::selectionChanged, &options,
          &document_ocr::OptionsWidget::setSelectedParagraph);
  QSignalSpy pageContextUpdates(&editor, &document_ocr::Editor::pageControlsChanged);
  QSignalSpy selectionUpdates(&editor, &document_ocr::Editor::selectionChanged);
  QSignalSpy pageEdits(&editor, &document_ocr::Editor::edited);
  QImage image(240, 100, QImage::Format_RGB32);
  image.fill(Qt::white);

  const QRect paragraphBox(10, 10, 100, 25);
  const QRect firstWordBox(12, 12, 40, 20);
  const QRect secondWordBox(62, 12, 40, 20);
  document_ocr::Paragraph tesseractParagraph;
  tesseractParagraph.box = paragraphBox;
  tesseractParagraph.lines.append(document_ocr::Line{
      paragraphBox, 0, 0, {{QStringLiteral("manual"), firstWordBox}, {QStringLiteral("other"), secondWordBox}}});
  document_ocr::Paragraph doctrParagraph;
  doctrParagraph.box = paragraphBox;
  doctrParagraph.lines.append(document_ocr::Line{
      paragraphBox,
      0,
      0,
      {{QStringLiteral("docTR-other"), secondWordBox}, {QStringLiteral("docTR-result"), firstWordBox}}});

  document_ocr::Page page;
  page.geometryKey = QByteArrayLiteral("current");
  page.paragraphs = {tesseractParagraph};
  document_ocr::OcrModelResult tesseract;
  tesseract.geometryKey = page.geometryKey;
  tesseract.paragraphs = page.paragraphs;
  page.modelResults.emplace(QStringLiteral("tesseract"), tesseract);
  document_ocr::OcrModelResult doctr;
  doctr.geometryKey = page.geometryKey;
  doctr.paragraphs = {doctrParagraph};
  page.modelResults.emplace(QStringLiteral("doctr"), doctr);
  editor.display(image, page, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {});
  pageContextUpdates.clear();
  selectionUpdates.clear();

  auto* modelSelector = editor.findChild<QComboBox*>(QStringLiteral("documentOcrModelSelector"));
  auto* paragraphSelector = editor.findChild<QComboBox*>(QStringLiteral("documentOcrParagraphs"));
  auto* words = editor.findChild<QTreeWidget*>(QStringLiteral("documentOcrWords"));
  auto* compare = editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"));
  auto* recognizeParagraph = options.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizeParagraph"));
  QVERIFY(modelSelector && paragraphSelector && words && compare && recognizeParagraph);
  QCOMPARE(modelSelector->currentData().toString(), QStringLiteral("tesseract"));
  modelSelector->setCurrentIndex(1);
  QCOMPARE(modelSelector->currentData().toString(), QStringLiteral("doctr"));
  QVERIFY(!selectionUpdates.isEmpty());
  QVERIFY(pageContextUpdates.isEmpty());
  QVERIFY(pageEdits.isEmpty());
  QVERIFY(words->topLevelItem(0));
  QCOMPARE(words->topLevelItem(0)->text(0), QStringLiteral("docTR-other docTR-result"));
  QCOMPARE(recognizeParagraph->text(), QStringLiteral("Recognize docTR paragraph"));
  QVERIFY(recognizeParagraph->isEnabled());

  words->expandAll();
  words->setCurrentItem(words->topLevelItem(0)->child(1));
  selectionUpdates.clear();
  words->setCurrentItem(words->topLevelItem(0)->child(0));
  QVERIFY(!selectionUpdates.isEmpty());
  QVERIFY(pageContextUpdates.isEmpty());
  words->setCurrentItem(words->topLevelItem(0)->child(1));
  compare->click();
  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* doctrView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareDoctr"));
  auto* apply = dialog->findChild<QPushButton*>(QStringLiteral("documentOcrApplyConsensus"));
  QVERIFY(doctrView && apply);
  QTextCursor cursor = doctrView->textCursor();
  const QString selectedText = QStringLiteral("docTR-result");
  const int selectedStart = doctrView->toPlainText().lastIndexOf(selectedText);
  QVERIFY(selectedStart >= 0);
  cursor.setPosition(selectedStart);
  cursor.setPosition(selectedStart + selectedText.size(), QTextCursor::KeepAnchor);
  doctrView->setTextCursor(cursor);
  QVERIFY(apply->isEnabled());
  QVERIFY(apply->text().contains(QStringLiteral("Approve current output text")));
  QVERIFY(pageContextUpdates.isEmpty());

  document_ocr::Page shiftedPage = page;
  shiftedPage.paragraphs.first().box.translate(120, 0);
  editor.display(image, shiftedPage, shiftedPage.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {});
  QCOMPARE(modelSelector->currentData().toString(), QStringLiteral("doctr"));
  pageContextUpdates.clear();
  modelSelector->setCurrentIndex(0);
  QCOMPARE(modelSelector->currentData().toString(), QStringLiteral("tesseract"));
  QVERIFY(pageContextUpdates.isEmpty());
  QVERIFY(pageEdits.isEmpty());
  QVERIFY(paragraphSelector->isEnabled());
  QCOMPARE(paragraphSelector->currentIndex(), 0);
  words->setCurrentItem(words->topLevelItem(0)->child(0));
  selectionUpdates.clear();
  words->setCurrentItem(words->topLevelItem(0)->child(1));
  QVERIFY(!selectionUpdates.isEmpty());
  QVERIFY(pageContextUpdates.isEmpty());
}

void TestUxQt::testDocumentOcrComparisonUsesGeometry() {
  document_ocr::Editor editor;
  QImage image(400, 100, QImage::Format_RGB32);
  image.fill(Qt::white);
  const QRect bounds(0, 0, 400, 100);
  document_ocr::Paragraph originalParagraph;
  originalParagraph.box = bounds;
  originalParagraph.lines.append(document_ocr::Line{bounds,
                                                    0,
                                                    0,
                                                    {{QStringLiteral("same"), QRect(10, 10, 40, 20)},
                                                     {QStringLiteral("spelling"), QRect(60, 10, 40, 20)},
                                                     {QStringLiteral("word"), QRect(110, 10, 40, 20)},
                                                     {QStringLiteral("joined"), QRect(160, 10, 40, 20)},
                                                     {QStringLiteral("moved"), QRect(210, 10, 40, 20)},
                                                     {QStringLiteral("same"), QRect(320, 10, 40, 20)}}});
  document_ocr::Paragraph alternativeParagraph;
  alternativeParagraph.box = bounds;
  alternativeParagraph.lines.append(document_ocr::Line{bounds,
                                                       0,
                                                       0,
                                                       {{QStringLiteral("word"), QRect(111, 11, 38, 18)},
                                                        {QStringLiteral("spell1ng"), QRect(61, 11, 38, 18)},
                                                        {QStringLiteral("same"), QRect(11, 11, 38, 18)},
                                                        {QStringLiteral("join"), QRect(160, 10, 20, 20)},
                                                        {QStringLiteral("ed"), QRect(180, 10, 20, 20)},
                                                        {QStringLiteral("moved"), QRect(270, 10, 40, 20)},
                                                        {QStringLiteral("same"), QRect(320, 10, 40, 20)}}});

  document_ocr::Page page;
  page.geometryKey = QByteArrayLiteral("current");
  page.paragraphs.append(originalParagraph);
  document_ocr::OcrModelResult original;
  original.geometryKey = page.geometryKey;
  original.paragraphs.append(originalParagraph);
  document_ocr::OcrModelResult alternative;
  alternative.geometryKey = page.geometryKey;
  alternative.paragraphs.append(alternativeParagraph);
  page.modelResults.emplace(QStringLiteral("tesseract"), original);
  page.modelResults.emplace(QStringLiteral("doctr"), alternative);
  editor.display(image, page, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {});
  auto* compare = editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"));
  QVERIFY(compare && compare->isEnabled());
  compare->click();
  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* originalView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareTesseract"));
  auto* alternativeView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareDoctr"));
  auto* editedView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareEdited"));
  QVERIFY(originalView && alternativeView && editedView);
  const auto highlighted = [](const QPlainTextEdit* view) {
    QStringList result;
    for (const auto& selection : view->extraSelections()) {
      if (selection.format.background().color().name() == QStringLiteral("#fff0a8")) {
        result.append(selection.cursor.selectedText());
      }
    }
    return result;
  };
  QVERIFY(highlighted(originalView).isEmpty());
  QCOMPARE(originalView->extraSelections().last().format.background().color().name(), QStringLiteral("#267a35"));
  QCOMPARE(highlighted(alternativeView), (QStringList{QStringLiteral("spell1ng"), QStringLiteral("join"),
                                                      QStringLiteral("ed"), QStringLiteral("moved")}));
  QCOMPARE(highlighted(editedView),
           (QStringList{QStringLiteral("spelling"), QStringLiteral("joined"), QStringLiteral("moved")}));
}

void TestUxQt::testDocumentOcrComparisonLargePage() {
  document_ocr::Editor editor;
  QImage image(500, 1100, QImage::Format_RGB32);
  image.fill(Qt::white);
  document_ocr::Paragraph originalParagraph;
  originalParagraph.box = image.rect();
  for (int row = 0; row < 50; ++row) {
    document_ocr::Line line;
    line.box = QRect(0, row * 20, 500, 10);
    for (int column = 0; column < 30; ++column) {
      line.words.append({QStringLiteral("text"), QRect(column * 15, row * 20, 10, 10)});
    }
    originalParagraph.lines.append(line);
  }
  auto alternativeParagraph = originalParagraph;
  alternativeParagraph.lines[25].words[12].text = QStringLiteral("different");
  document_ocr::Page page;
  page.geometryKey = QByteArrayLiteral("current");
  page.paragraphs.append(originalParagraph);
  document_ocr::OcrModelResult original;
  original.geometryKey = page.geometryKey;
  original.paragraphs.append(originalParagraph);
  document_ocr::OcrModelResult alternative;
  alternative.geometryKey = page.geometryKey;
  alternative.paragraphs.append(alternativeParagraph);
  page.modelResults.emplace(QStringLiteral("tesseract"), original);
  page.modelResults.emplace(QStringLiteral("doctr"), alternative);
  editor.display(image, page, page.geometryKey, QStringLiteral("ces"), {QStringLiteral("ces")}, {});
  auto* compare = editor.findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"));
  QVERIFY(compare && compare->isEnabled());
  compare->click();
  auto* dialog = editor.findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(dialog);
  auto* originalView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareTesseract"));
  auto* alternativeView = dialog->findChild<QPlainTextEdit*>(QStringLiteral("documentOcrCompareDoctr"));
  QVERIFY(originalView && alternativeView);
  QVERIFY(!dialog->findChild<QLabel*>(QStringLiteral("documentOcrComparisonWarning")));
  const auto highlightedYellow = [](const QPlainTextEdit* view) {
    QStringList result;
    for (const auto& selection : view->extraSelections()) {
      if (selection.format.background().color().name() == QStringLiteral("#fff0a8")) {
        result.append(selection.cursor.selectedText());
      }
    }
    return result;
  };
  QVERIFY(highlightedYellow(originalView).isEmpty());
  QCOMPARE(originalView->extraSelections().last().format.background().color().name(), QStringLiteral("#267a35"));
  QCOMPARE(highlightedYellow(alternativeView), QStringList{QStringLiteral("different")});
  QCOMPARE(alternativeView->extraSelections().last().format.background().color().name(), QStringLiteral("#267a35"));
}

void TestUxQt::testDocumentOcrConfirmationAndBatchActions() {
  document_ocr::Editor editor;
  document_ocr::OptionsWidget options;
  connect(&editor, &document_ocr::Editor::pageControlsChanged, &options, &document_ocr::OptionsWidget::setPageContext);
  connect(&options, &document_ocr::OptionsWidget::confirmationChanged, &editor,
          &document_ocr::Editor::setPageConfirmed);
  document_ocr::OutputModel selectedOutputModel = document_ocr::OutputModel::Tesseract;
  connect(&options, &document_ocr::OptionsWidget::outputModelChanged, &options,
          [&selectedOutputModel](const document_ocr::OutputModel model) { selectedOutputModel = model; });
  QImage image(100, 100, QImage::Format_RGB32);
  image.fill(Qt::white);
  document_ocr::Page page;
  document_ocr::Paragraph paragraph;
  paragraph.box = QRect(5, 5, 80, 30);
  paragraph.lines.append(document_ocr::Line{paragraph.box, 0, 0, {{QStringLiteral("text"), paragraph.box}}});
  page.paragraphs.append(paragraph);
  editor.display(image, page, QByteArrayLiteral("geometry"), QStringLiteral("ces"), {QStringLiteral("ces")}, {});
  const int initialOptionsHeight = options.sizeHint().height();

  bool confirmed = false;
  connect(&editor, &document_ocr::Editor::edited, &editor,
          [&confirmed](const document_ocr::Page& edited) { confirmed = edited.confirmed; });
  auto* checkbox = options.findChild<QCheckBox*>(QStringLiteral("documentOcrConfirmed"));
  auto* pageStatus = options.findChild<QLabel*>(QStringLiteral("documentOcrStatus"));
  auto* reviewStatus = options.findChild<QLabel*>(QStringLiteral("documentOcrReviewStatus"));
  auto* runStatistics = options.findChild<QLabel*>(QStringLiteral("documentOcrRunStatistics"));
  auto* confirmationStats = options.findChild<QLabel*>(QStringLiteral("documentOcrConfirmationStats"));
  auto* reviewGroup = options.findChild<CollapsibleGroupBox*>(QStringLiteral("documentOcrReviewGroup"));
  auto* statisticsGroup = options.findChild<CollapsibleGroupBox*>(QStringLiteral("documentOcrStatisticsGroup"));
  auto* recognizePage = options.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizePage"));
  auto* recognizeDoctr = options.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizeDoctr"));
  auto* recognizePero = options.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizePero"));
  auto* tesseractOutput = options.findChild<QRadioButton*>(QStringLiteral("documentOcrOutputTesseract"));
  auto* doctrOutput = options.findChild<QRadioButton*>(QStringLiteral("documentOcrOutputDoctr"));
  auto* peroOutput = options.findChild<QRadioButton*>(QStringLiteral("documentOcrOutputPero"));
  auto* applyParameters = options.findChild<QPushButton*>(QStringLiteral("documentOcrApplyParameters"));
  auto* recognizeParagraph = options.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizeParagraph"));
  auto* words = editor.findChild<QTreeWidget*>(QStringLiteral("documentOcrWords"));
  auto* correctWord = editor.findChild<QPushButton*>(QStringLiteral("documentOcrCorrectWord"));
  QVERIFY(words && words->topLevelItem(0) && words->topLevelItem(0)->child(0));
  words->setCurrentItem(words->topLevelItem(0)->child(0));
  QCOMPARE(options.sizeHint().height(), initialOptionsHeight);
  QVERIFY(checkbox && checkbox->isEnabled());
  QVERIFY(pageStatus && pageStatus->isHidden());
  QVERIFY(reviewStatus && reviewStatus->isHidden());
  QVERIFY(runStatistics && runStatistics->isHidden());
  QVERIFY(confirmationStats);
  QVERIFY(reviewGroup && statisticsGroup);
  QVERIFY(options.layout()->indexOf(statisticsGroup) > options.layout()->indexOf(reviewGroup));
  QCOMPARE(options.layout()->indexOf(statisticsGroup), options.layout()->count() - 2);
  QVERIFY(tesseractOutput && doctrOutput && peroOutput && applyParameters);
  QVERIFY(tesseractOutput->isChecked());
  QVERIFY(!doctrOutput->isChecked());
  QVERIFY(reviewStatus && reviewStatus->text().isEmpty());
  QVERIFY(recognizePage && recognizePage->isEnabled());
  QVERIFY(recognizeDoctr && recognizeDoctr->isEnabled());
  QVERIFY(recognizePero && recognizePero->isEnabled());
  QVERIFY(recognizeParagraph && recognizeParagraph->isEnabled());
  QVERIFY(correctWord && correctWord->isHidden() && !correctWord->isEnabled());
  QVERIFY(!checkbox->isChecked());
  doctrOutput->click();
  QVERIFY(selectedOutputModel == document_ocr::OutputModel::DocTR);
  QVERIFY(doctrOutput->isChecked());
  peroOutput->click();
  QVERIFY(selectedOutputModel == document_ocr::OutputModel::Pero);
  QVERIFY(peroOutput->isChecked());
  tesseractOutput->click();
  QVERIFY(selectedOutputModel == document_ocr::OutputModel::Tesseract);
  document_ocr::ProjectStatistics statistics;
  statistics.totalPages = 5;
  const PageId confirmedPage(ImageId("ocr/confirmed.tif"));
  const PageId reviewPage(ImageId("ocr/review.tif"));
  const PageId retainedTextPage(ImageId("ocr/retained-text.tif"));
  const PageId notRunPage(ImageId("ocr/not-run.tif"));
  const PageId noTextPage(ImageId("ocr/no-text.tif"));
  statistics.pagesUsingTesseractOutput = {{notRunPage, 3}};
  statistics.pagesUsingDoctrOutput = {{noTextPage, 4}};
  statistics.pagesUsingPeroOutput = {{retainedTextPage, 5}};
  statistics.confirmedPages = {{confirmedPage, 1}};
  statistics.pagesAwaitingReview = {{reviewPage, 2}, {retainedTextPage, 5}};
  statistics.pagesNeedingComparison = {{notRunPage, 3}};
  statistics.pagesWithPendingDifferences = {{reviewPage, 2}, {retainedTextPage, 5}};
  auto& tesseractStats = statistics.modelStatistics[QStringLiteral("tesseract")];
  tesseractStats.pagesWithText = {{confirmedPage, 1}, {reviewPage, 2}, {retainedTextPage, 5}};
  tesseractStats.pagesWithoutText = {{notRunPage, 3}, {noTextPage, 4}};
  tesseractStats.pagesNotRun = {{notRunPage, 3}};
  tesseractStats.pagesFoundNoText = {{noTextPage, 4}};
  tesseractStats.noTextAttemptsWithText = {{retainedTextPage, 5}};
  auto& doctrStats = statistics.modelStatistics[QStringLiteral("doctr")];
  doctrStats.pagesWithText = {{reviewPage, 2}};
  doctrStats.pagesWithoutText = {{confirmedPage, 1}, {notRunPage, 3}, {noTextPage, 4}, {retainedTextPage, 5}};
  doctrStats.pagesNotRun = {{confirmedPage, 1}, {notRunPage, 3}, {noTextPage, 4}, {retainedTextPage, 5}};
  auto& peroStats = statistics.modelStatistics[QStringLiteral("pero")];
  peroStats.pagesWithText = {{retainedTextPage, 5}};
  peroStats.pagesWithoutText = {{confirmedPage, 1}, {reviewPage, 2}, {notRunPage, 3}, {noTextPage, 4}};
  peroStats.pagesNotRun = peroStats.pagesWithoutText;
  auto& chandraStats = statistics.modelStatistics[QStringLiteral("chandra")];
  chandraStats.pagesWithText = {{reviewPage, 2}, {retainedTextPage, 5}};
  chandraStats.pagesWithoutText = {{confirmedPage, 1}, {notRunPage, 3}, {noTextPage, 4}};
  chandraStats.pagesNotRun = {{notRunPage, 3}};
  chandraStats.pagesFoundNoText = {{noTextPage, 4}};
  chandraStats.failedPagesWithoutText = {{confirmedPage, 1}};
  chandraStats.noTextAttemptsWithText = {{reviewPage, 2}};
  chandraStats.failedAttemptsWithText = {{retainedTextPage, 5}};
  options.setProjectStatistics(statistics);
  QVERIFY(!statisticsGroup->isHidden());
  const QString statisticsHtml = confirmationStats->text();
  QVERIFY(statisticsHtml.startsWith(QStringLiteral("<table")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("<th align=\"left\">Metric</th>")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("<th align=\"right\">Tesseract</th>")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("<th align=\"right\">docTR</th>")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("<th align=\"right\">PERO</th>")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("<th align=\"right\">Chandra</th>")));
  QVERIFY(statisticsHtml.contains(QStringLiteral(">Text</td>")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("href=\"review\"")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("href=\"no-text-tesseract\"")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("href=\"text-doctr\"")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("href=\"output-tesseract\"")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("href=\"output-doctr\"")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("href=\"output-pero\"")));
  QVERIFY(!statisticsHtml.contains(QStringLiteral("href=\"output-chandra\"")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("<td align=\"right\">&#8212;</td>")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("href=\"text-chandra\"")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("href=\"no-text-chandra\"")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("href=\"not-run-chandra\"")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("href=\"no-text-found-chandra\"")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("href=\"failed-chandra\"")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("href=\"no-text-retained-chandra\"")));
  QVERIFY(statisticsHtml.contains(QStringLiteral("href=\"failed-retained-chandra\"")));
  const auto linkedValue = [&statisticsHtml](const QString& category) {
    const QRegularExpression link(QStringLiteral("href=\"%1\"[^>]*>(\\d+)</a>").arg(category));
    return link.match(statisticsHtml).captured(1);
  };
  QCOMPARE(linkedValue(QStringLiteral("text-chandra")), QStringLiteral("2"));
  QCOMPARE(linkedValue(QStringLiteral("no-text-chandra")), QStringLiteral("3"));
  QCOMPARE(linkedValue(QStringLiteral("not-run-chandra")), QStringLiteral("1"));
  QCOMPARE(linkedValue(QStringLiteral("no-text-found-chandra")), QStringLiteral("1"));
  QCOMPARE(linkedValue(QStringLiteral("failed-chandra")), QStringLiteral("1"));
  QCOMPARE(linkedValue(QStringLiteral("no-text-retained-chandra")), QStringLiteral("1"));
  QCOMPARE(linkedValue(QStringLiteral("failed-retained-chandra")), QStringLiteral("1"));
  QCOMPARE(statisticsHtml.count(QStringLiteral("<td colspan=\"4\" align=\"right\">")), 4);
  QCOMPARE(linkedValue(QStringLiteral("comparison-needed")), QStringLiteral("1"));
  QCOMPARE(linkedValue(QStringLiteral("comparison-pending")), QStringLiteral("2"));
  QVERIFY(statisticsHtml.contains(QStringLiteral("No-text rerun; earlier text retained")));
  QVERIFY(!statisticsHtml.contains(QStringLiteral("href=\"failed-tesseract\"")));

  std::vector<PageId> navigatedPages;
  connect(&options, &FilterOptionsWidget::goToPage, &options,
          [&navigatedPages](const PageId& pageId) { navigatedPages.push_back(pageId); });
  options.show();
  const auto openCategory = [&options](const char* category) {
    QMetaObject::invokeMethod(options.findChild<QLabel*>(QStringLiteral("documentOcrConfirmationStats")),
                              "linkActivated", Qt::DirectConnection, Q_ARG(QString, QString::fromLatin1(category)));
    return options.findChild<QMenu*>(QStringLiteral("documentOcrStatisticsPages"));
  };
  QMenu* menu = openCategory("review");
  QVERIFY(menu);
  QCOMPARE(menu->actions().size(), 2);
  QVERIFY(menu->actions().front()->text().contains(QStringLiteral("review.tif")));
  QCOMPARE(menu->actions().front()->toolTip(), QStringLiteral("ocr/review.tif"));
  menu->actions().front()->trigger();
  QCOMPARE(navigatedPages.size(), std::size_t(1));
  QVERIFY(navigatedPages.back() == reviewPage);
  delete menu;

  menu = openCategory("output-doctr");
  QVERIFY(menu);
  QCOMPARE(menu->actions().size(), 1);
  menu->actions().front()->trigger();
  QCOMPARE(navigatedPages.size(), std::size_t(2));
  QVERIFY(navigatedPages.back() == noTextPage);
  delete menu;

  menu = openCategory("output-tesseract");
  QVERIFY(menu);
  QCOMPARE(menu->actions().size(), 1);
  menu->actions().front()->trigger();
  QCOMPARE(navigatedPages.size(), std::size_t(3));
  QVERIFY(navigatedPages.back() == notRunPage);
  delete menu;

  menu = openCategory("text-doctr");
  QVERIFY(menu);
  QCOMPARE(menu->actions().size(), 1);
  menu->actions().front()->trigger();
  QCOMPARE(navigatedPages.size(), std::size_t(4));
  QVERIFY(navigatedPages.back() == reviewPage);
  delete menu;

  menu = openCategory("text-chandra");
  QVERIFY(menu);
  QCOMPARE(menu->actions().size(), 2);
  menu->actions().back()->trigger();
  QCOMPARE(navigatedPages.size(), std::size_t(5));
  QVERIFY(navigatedPages.back() == retainedTextPage);
  delete menu;

  menu = openCategory("failed-retained-chandra");
  QVERIFY(menu);
  QCOMPARE(menu->actions().size(), 1);
  menu->actions().front()->trigger();
  QCOMPARE(navigatedPages.size(), std::size_t(6));
  QVERIFY(navigatedPages.back() == retainedTextPage);
  delete menu;

  menu = openCategory("comparison-pending");
  QVERIFY(menu);
  QCOMPARE(menu->actions().size(), 2);
  menu->actions().front()->trigger();
  QVERIFY(navigatedPages.back() == reviewPage);
  delete menu;

  checkbox->setChecked(true);
  QVERIFY(confirmed);
  QVERIFY(checkbox->isChecked());
  QVERIFY(reviewStatus->text().isEmpty());
  QVERIFY(!recognizePage->isEnabled());
  QVERIFY(!recognizeDoctr->isEnabled());
  QVERIFY(!recognizeParagraph->isEnabled());
  QVERIFY(!correctWord->isEnabled());
  checkbox->setChecked(false);
  QVERIFY(!confirmed);
  QVERIFY(recognizePage->isEnabled());
  QVERIFY(recognizeDoctr->isEnabled());
  QVERIFY(recognizeParagraph->isEnabled());
  QVERIFY(correctWord->isHidden() && !correctWord->isEnabled());

  QSignalSpy recognitionRequested(&options, &document_ocr::OptionsWidget::recognitionDialogRequested);
  QSignalSpy doctrBatchRequested(&options, &document_ocr::OptionsWidget::doctrBatchRecognitionRequested);
  QSignalSpy applyRequested(&options, &document_ocr::OptionsWidget::applyDialogRequested);
  auto* ocrButton = options.findChild<QPushButton*>(QStringLiteral("documentOcrBatchRecognize"));
  auto* doctrBatchButton = options.findChild<QPushButton*>(QStringLiteral("documentOcrBatchRecognizeDoctr"));
  QVERIFY(ocrButton && doctrBatchButton && applyParameters);
  QCOMPARE(ocrButton->text(), QStringLiteral("Tesseract"));
  QCOMPARE(recognizePage->text(), QStringLiteral("Tesseract"));
  ocrButton->click();
  doctrBatchButton->click();
  applyParameters->click();
  QCOMPARE(recognitionRequested.count(), 1);
  QCOMPARE(doctrBatchRequested.count(), 1);
  QCOMPARE(applyRequested.count(), 1);

  options.setRecognitionActive(true);
  QVERIFY(!ocrButton->isEnabled());
  QVERIFY(!doctrBatchButton->isEnabled());
  QVERIFY(!applyParameters->isEnabled());
  QVERIFY(!tesseractOutput->isEnabled());
  QVERIFY(!doctrOutput->isEnabled());
}

void TestUxQt::testDocumentOcrApplyDialogScopes() {
  PageSequence pages;
  const PageId first(ImageId("first.tif"));
  const PageId second(ImageId("second.tif"));
  const PageId third(ImageId("third.tif"));
  pages.append(PageInfo(first, ImageMetadata(), 1, false, false));
  pages.append(PageInfo(second, ImageMetadata(), 1, false, false));
  pages.append(PageInfo(third, ImageMetadata(), 1, false, false));
  const std::set<PageId> selected{first, second};
  const PageSelectionAccessor selection(std::make_shared<FixedPageSelectionProvider>(pages, selected));

  document_ocr::ApplyDialog recognition(nullptr, first, selection, document_ocr::ApplyDialog::Purpose::Recognition);
  auto* selectedPages = recognition.findChild<QRadioButton*>(QStringLiteral("documentOcrScope5"));
  auto* allPages = recognition.findChild<QRadioButton*>(QStringLiteral("documentOcrScope1"));
  auto* skipTesseract = recognition.findChild<QCheckBox*>(QStringLiteral("documentOcrSkipExistingResults"));
  auto* buttons = recognition.findChild<QDialogButtonBox*>();
  QVERIFY(selectedPages && allPages && skipTesseract && buttons);
  QVERIFY(selectedPages->isChecked());
  QVERIFY(skipTesseract->isChecked());
  QVERIFY(recognition.skipExistingOcrResults());
  QVERIFY(skipTesseract->text().contains(QStringLiteral("Tesseract")));
  allPages->setChecked(true);
  buttons->button(QDialogButtonBox::Ok)->click();
  QCOMPARE(recognition.selectedPages(), (std::set<PageId>{first, second, third}));

  document_ocr::ApplyDialog doctrRecognition(nullptr, first, selection, document_ocr::ApplyDialog::Purpose::Recognition,
                                             false, {}, document_ocr::ApplyDialog::RecognitionMethod::DocTR);
  auto* skipDoctr = doctrRecognition.findChild<QCheckBox*>(QStringLiteral("documentOcrSkipExistingResults"));
  QVERIFY(skipDoctr && skipDoctr->isChecked());
  QVERIFY(skipDoctr->text().contains(QStringLiteral("docTR")));
  skipDoctr->setChecked(false);
  QVERIFY(!doctrRecognition.skipExistingOcrResults());

  document_ocr::ApplyDialog chandraRecognition(nullptr, first, selection,
                                               document_ocr::ApplyDialog::Purpose::Recognition, false, {},
                                               document_ocr::ApplyDialog::RecognitionMethod::Chandra);
  auto* skipChandra = chandraRecognition.findChild<QCheckBox*>(QStringLiteral("documentOcrSkipExistingResults"));
  QVERIFY(skipChandra && skipChandra->isChecked());
  QVERIFY(skipChandra->text().contains(QStringLiteral("Chandra")));
  QVERIFY(skipChandra->toolTip().contains(QStringLiteral("without contacting")));
  QVERIFY(skipChandra->toolTip().contains(QStringLiteral("remote model")));
  QVERIFY(chandraRecognition.skipExistingOcrResults());
  skipChandra->setChecked(false);
  QVERIFY(!chandraRecognition.skipExistingOcrResults());
  QVERIFY(skipChandra->toolTip().contains(QStringLiteral("remote cache")));

  document_ocr::ApplyDialog applySettings(
      nullptr, first, selection, document_ocr::ApplyDialog::Purpose::ApplyParameters, false, {},
      document_ocr::ApplyDialog::RecognitionMethod::Tesseract, document_ocr::OutputModel::DocTR);
  auto* applyOutputModel = applySettings.findChild<QCheckBox*>(QStringLiteral("documentOcrApplyOutputModel"));
  auto* applyConfirmation = applySettings.findChild<QCheckBox*>(QStringLiteral("documentOcrApplyConfirmationState"));
  auto* applyButtons = applySettings.findChild<QDialogButtonBox*>();
  auto* applySelectedPages = applySettings.findChild<QRadioButton*>(QStringLiteral("documentOcrScope5"));
  QVERIFY(applyOutputModel && applyConfirmation && applyButtons && applySelectedPages);
  QVERIFY(applyOutputModel->isChecked());
  QVERIFY(!applyConfirmation->isChecked());
  QVERIFY(applySettings.shouldApplyOutputModel());
  QVERIFY(!applySettings.shouldApplyConfirmation());
  QVERIFY(applyButtons->button(QDialogButtonBox::Ok)->isEnabled());
  QVERIFY(applySettings.outputModel() == document_ocr::OutputModel::DocTR);
  applyOutputModel->setChecked(false);
  QVERIFY(!applyButtons->button(QDialogButtonBox::Ok)->isEnabled());
  applyConfirmation->setChecked(true);
  QVERIFY(applyButtons->button(QDialogButtonBox::Ok)->isEnabled());
  QVERIFY(applySettings.shouldApplyConfirmation());
  QVERIFY(!applySettings.confirmationValue());
  applyOutputModel->setChecked(true);
  applyButtons->button(QDialogButtonBox::Ok)->click();
  QCOMPARE(applySettings.selectedPages(), selected);

  document_ocr::ApplyDialog rasterExport(nullptr, first, selection, document_ocr::ApplyDialog::Purpose::RasterExport,
                                         false, QStringLiteral("out/ocr_input"));
  auto* clearPngs = rasterExport.findChild<QCheckBox*>(QStringLiteral("documentOcrClearRasterExportPngs"));
  auto* outputPath = rasterExport.findChild<QLabel*>(QStringLiteral("documentOcrRasterExportOutputPath"));
  QVERIFY(clearPngs && outputPath);
  QVERIFY(!clearPngs->isChecked());
  QVERIFY(clearPngs->toolTip().contains(QStringLiteral("out/ocr_input")));
  QVERIFY(clearPngs->toolTip().contains(QStringLiteral("Other file types")));
  QCOMPARE(outputPath->text(), QStringLiteral("PNG files will be saved to: out/ocr_input"));
  clearPngs->setChecked(true);
  QVERIFY(rasterExport.clearExistingRasterPngs());

  document_ocr::Filter filter;
  const auto confirmationUpdate = filter.setConfirmedPages(selected, true);
  QVERIFY(!confirmationUpdate.changed);
  QCOMPARE(confirmationUpdate.skippedWithoutCurrentOcr, std::size_t(2));
  QVERIFY(!filter.pageConfirmed(first));
  const auto emptyStatus = filter.thumbnailStatus(first);
  QVERIFY(emptyStatus.hasAny());
  QVERIFY(emptyStatus.tesseractSelectedForOutput);
  QVERIFY(!emptyStatus.tesseract);
  const auto unconfirmation = filter.setConfirmedPages(selected, false);
  QVERIFY(!unconfirmation.changed);
  QCOMPARE(unconfirmation.skippedWithoutCurrentOcr, std::size_t(0));
}

void TestUxQt::testDocumentOcrThumbnailStatusDistinguishesEngines() {
  using namespace document_ocr;

  Page tesseractPage;
  tesseractPage.paragraphs.append(Paragraph{});
  const ThumbnailStatus tesseractStatus = Filter::thumbnailStatus(tesseractPage);
  QVERIFY(tesseractStatus.tesseract);
  QVERIFY(!tesseractStatus.doctr);
  QVERIFY(!tesseractStatus.chandra);
  QVERIFY(!tesseractStatus.otherOcr);
  QVERIFY(tesseractStatus.tesseractSelectedForOutput);

  Page doctrPage;
  OcrModelResult doctr;
  doctr.model = QStringLiteral("doctr");
  doctr.paragraphs.append(Paragraph{});
  doctrPage.modelResults.emplace(doctr.model, doctr);
  const ThumbnailStatus doctrStatus = Filter::thumbnailStatus(doctrPage);
  QVERIFY(!doctrStatus.tesseract);
  QVERIFY(doctrStatus.doctr);
  QVERIFY(!doctrStatus.otherOcr);
  QVERIFY(doctrStatus.doctrSelectedForOutput);

  Page chandraPage;
  OcrModelResult chandra;
  chandra.model = QStringLiteral("chandra");
  chandra.markdown = QStringLiteral("recognized text");
  chandraPage.modelResults.emplace(chandra.model, chandra);
  const ThumbnailStatus chandraStatus = Filter::thumbnailStatus(chandraPage);
  QVERIFY(chandraStatus.chandra);
  QVERIFY(!chandraStatus.otherOcr);

  tesseractPage.modelResults.emplace(doctr.model, doctr);
  OcrModelResult pero;
  pero.model = QStringLiteral("pero");
  tesseractPage.modelResults.emplace(pero.model, pero);
  tesseractPage.modelResults.emplace(chandra.model, chandra);
  tesseractPage.confirmed = true;
  const ThumbnailStatus combinedStatus = Filter::thumbnailStatus(tesseractPage);
  QVERIFY(combinedStatus.tesseract);
  QVERIFY(combinedStatus.doctr);
  QVERIFY(combinedStatus.pero);
  QVERIFY(combinedStatus.chandra);
  QVERIFY(!combinedStatus.otherOcr);
  QVERIFY(combinedStatus.confirmed);

  ThumbnailStatus needsComparison = combinedStatus;
  needsComparison.ocrComparisonNeeded = true;
  ThumbnailStatus hasDifferences = combinedStatus;
  hasDifferences.pendingOcrDifferences = 3;

  Page unknownPage;
  OcrModelResult unknown;
  unknown.model = QStringLiteral("custom");
  unknown.markdown = QStringLiteral("recognized text");
  unknownPage.modelResults.emplace(unknown.model, unknown);
  QVERIFY(Filter::thumbnailStatus(unknownPage).otherOcr);

  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QImage source(74, 120, QImage::Format_RGB32);
  source.fill(Qt::white);
  const QString imagePath = directory.filePath(QStringLiteral("page.png"));
  QVERIFY(source.save(imagePath));
  auto cache = std::make_shared<ThumbnailPixmapCache>(
      core::toFileSystemPath(directory.filePath(QStringLiteral("cache"))), QSize(74, 120), 4, 10);
  const ImageId imageId(core::toFileSystemPath(imagePath));
  const ImageTransformation transform(QRectF(0, 0, 74, 120), Dpi(300, 300));
  ThumbnailBase thumbnail(cache, QSizeF(74, 120), imageId, transform);
  thumbnail.setThumbnailStatus(combinedStatus);
  thumbnail.setUnsavedSettings(true);
  QVERIFY(thumbnail.toolTip().contains(QStringLiteral("Chandra OCR")));
  QImage rendered(74, 120, QImage::Format_ARGB32_Premultiplied);
  const auto renderThumbnail = [&] {
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    thumbnail.paint(&painter, nullptr, nullptr);
  };
  renderThumbnail();
  const auto horizontalExtent = [&rendered](const QColor& color) {
    int left = rendered.width();
    int right = -1;
    for (int y = 0; y < 22; ++y) {
      for (int x = 0; x < rendered.width(); ++x) {
        if (rendered.pixelColor(x, y) == color) {
          left = std::min(left, x);
          right = std::max(right, x);
        }
      }
    }
    return std::pair<int, int>{left, right};
  };
  const auto verticalExtent = [&rendered](const QColor& color) {
    int top = rendered.height();
    int bottom = -1;
    for (int y = 0; y < rendered.height(); ++y) {
      for (int x = 0; x < rendered.width(); ++x) {
        if (rendered.pixelColor(x, y) == color) {
          top = std::min(top, y);
          bottom = std::max(bottom, y);
        }
      }
    }
    return std::pair<int, int>{top, bottom};
  };
  const auto star = horizontalExtent(QColor(0xff, 0xc1, 0x07));
  const QColor tesseractColor(0x15, 0x65, 0xc0);
  const QColor chandraColor(0xb4, 0x53, 0x09);
  const auto tesseractBadge = horizontalExtent(tesseractColor);
  const auto chandraBadge = horizontalExtent(chandraColor);
  const auto selectedTesseractHeight = verticalExtent(tesseractColor);
  const auto chandraHeight = verticalExtent(chandraColor);
  QVERIFY(star.second >= 0);
  QVERIFY(tesseractBadge.second >= 0);
  QVERIFY(chandraBadge.second >= 0);
  QVERIFY(selectedTesseractHeight.second >= 0);
  QVERIFY(
      qAbs(selectedTesseractHeight.first + selectedTesseractHeight.second - chandraHeight.first - chandraHeight.second)
      <= 2);
  QVERIFY(star.second < tesseractBadge.first);
  ThumbnailStatus withoutChandra = combinedStatus;
  withoutChandra.chandra = false;
  thumbnail.setThumbnailStatus(needsComparison);
  QVERIFY(thumbnail.toolTip().contains(QStringLiteral("OCR comparison needed")));
  renderThumbnail();
  const QColor needsComparisonColor(0x45, 0x5a, 0xa6);
  const auto neededComparisonBadge = verticalExtent(needsComparisonColor);
  QVERIFY(neededComparisonBadge.second >= 0);
  QVERIFY(neededComparisonBadge.first > 2);
  QVERIFY(neededComparisonBadge.second > 20);
  thumbnail.setThumbnailStatus(hasDifferences);
  QVERIFY(thumbnail.toolTip().contains(QStringLiteral("3 OCR difference(s) awaiting review")));
  renderThumbnail();
  const QColor pendingComparisonColor(0xff, 0x8f, 0x00);
  QVERIFY(verticalExtent(pendingComparisonColor).second >= 0);
  thumbnail.setThumbnailStatus(withoutChandra);
  QVERIFY(!thumbnail.toolTip().contains(QStringLiteral("Chandra OCR")));
}

void TestUxQt::testExternalToolSettingsAndChecks() {
#if defined(Q_OS_WIN)
  QSKIP("The fixture uses POSIX executable scripts.");
#else
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString dataPath = directory.filePath(QStringLiteral("language data"));
  QVERIFY(QDir().mkpath(dataPath));
  QFile marker(QDir(dataPath).filePath(QStringLiteral("marker")));
  QVERIFY(marker.open(QIODevice::WriteOnly));
  marker.close();

  const auto writeExecutable = [](const QString& path, const QByteArray& content) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size()) {
      return false;
    }
    file.close();
    return file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
  };
  const QString tesseract = directory.filePath(QStringLiteral("fake tesseract"));
  const QByteArray tesseractScript
      = "#!/bin/sh\n"
        "if [ ! -f \"$TESSDATA_PREFIX/marker\" ]; then echo 'wrong data directory' >&2; exit 1; fi\n"
        "case \"$1\" in\n"
        "  --version) echo 'tesseract 5.0';;\n"
        "  --list-langs) printf 'List of available languages (1):\\nces\\n';;\n"
        "  stdin) cat >/dev/null; printf "
        "'level\\tpage_num\\tblock_num\\tpar_num\\tline_num\\tword_"
        "num\\tleft\\ttop\\twidth\\theight\\tconf\\ttext\\n5\\t1\\t1\\t1\\t1\\t1\\t1\\t1\\t5\\t5\\t99\\t42\\n';;\n"
        "  *) printf "
        "'level\\tpage_num\\tblock_num\\tpar_num\\tline_num\\tword_num\\tleft\\ttop\\twidth\\theight\\tconf\\ttext\\n';"
        ";\n"
        "esac\n";
  QVERIFY(writeExecutable(tesseract, tesseractScript));
  const QString pdfImages = directory.filePath(QStringLiteral("fake pdfimages"));
  QVERIFY(writeExecutable(pdfImages,
                          "#!/bin/sh\nif [ \"$1\" = '-v' ]; then echo 'pdfimages 1'; exit 0; fi\n"
                          "echo 'cannot extract' >&2; exit 7\n"));
  const QString doctr = directory.filePath(QStringLiteral("fake doctr"));
  const QByteArray doctrScript
      = "#!/bin/sh\n"
        "if [ \"$1\" = '--stop-server' ]; then echo 'The docTR server was stopped.'; exit 0; fi\n"
        "touch \"$(dirname \"$0\")/doctr-ran\"\n"
        "printf '%s' '{\"pages\":[{\"dimensions\":[160,480],\"blocks\":[{\"geometry\":[[0,0],[1,1]],"
        "\"lines\":[{\"geometry\":[[0,0],[1,1]],\"words\":[{\"value\":\"123\","
        "\"confidence\":0.9,\"geometry\":[[0,0],[1,1]]}]}]}]}]}' > \"$3\"\n";
  QVERIFY(writeExecutable(doctr, doctrScript));
  const QString peroConfig = directory.filePath(QStringLiteral("pero-config.ini"));
  QFile peroConfigFile(peroConfig);
  QVERIFY(peroConfigFile.open(QIODevice::WriteOnly));
  peroConfigFile.close();
  const QString pero = directory.filePath(QStringLiteral("fake pero"));
  const QByteArray peroScript
      = "#!/bin/sh\n"
        "test -f \"$1\" && test \"$2\" = --config && test \"$3\" = '" + peroConfig.toUtf8()
        + "' && test \"$4\" = --device && test \"$5\" = gpu && test \"$6\" = --output || exit 3\n"
          "touch \"$(dirname \"$0\")/pero-ran\"\n"
          "printf '%s' '{\"pero_info\":{\"version\":\"test\"},\"pages\":[{\"dimensions\":[160,480],"
          "\"blocks\":[{\"geometry\":[[0,0],[1,1]],\"lines\":[{\"geometry\":[[0,0],[1,1]],"
          "\"words\":[{\"value\":\"123\",\"geometry\":[[0,0],[1,1]]}]}]}]}]}' > \"$7\"\n";
  QVERIFY(writeExecutable(pero, peroScript));

  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const ExternalToolSettings original = settings.getExternalToolSettings();
  struct RestoreTools {
    ApplicationSettings& settings;
    ExternalToolSettings original;
    ~RestoreTools() { settings.setExternalToolSettings(original); }
  } restore{settings, original};

  SettingsDialog dialog;
  auto* tesseractEdit = dialog.findChild<QLineEdit*>(QStringLiteral("tesseractExecutableEdit"));
  auto* dataEdit = dialog.findChild<QLineEdit*>(QStringLiteral("tessdataDirectoryEdit"));
  auto* pdfEdit = dialog.findChild<QLineEdit*>(QStringLiteral("pdfImagesExecutableEdit"));
  auto* doctrEdit = dialog.findChild<QLineEdit*>(QStringLiteral("doctrExecutableEdit"));
  auto* peroEdit = dialog.findChild<QLineEdit*>(QStringLiteral("peroExecutableEdit"));
  auto* peroConfigEdit = dialog.findChild<QLineEdit*>(QStringLiteral("peroConfigEdit"));
  auto* peroDevice = dialog.findChild<QComboBox*>(QStringLiteral("peroDeviceCombo"));
  auto* chandraHost = dialog.findChild<QLineEdit*>(QStringLiteral("chandraHostEdit"));
  auto* chandraProject = dialog.findChild<QLineEdit*>(QStringLiteral("chandraProjectEdit"));
  auto* checkTesseract = dialog.findChild<QPushButton*>(QStringLiteral("tesseractCheckButton"));
  auto* checkPdf = dialog.findChild<QPushButton*>(QStringLiteral("pdfImagesCheckButton"));
  auto* checkDoctr = dialog.findChild<QPushButton*>(QStringLiteral("doctrCheckButton"));
  auto* checkPero = dialog.findChild<QPushButton*>(QStringLiteral("peroCheckButton"));
  auto* stopDoctr = dialog.findChild<QPushButton*>(QStringLiteral("doctrStopServerButton"));
  auto* tesseractStatus = dialog.findChild<QLabel*>(QStringLiteral("tesseractStatusLabel"));
  auto* pdfStatus = dialog.findChild<QLabel*>(QStringLiteral("pdfImagesStatusLabel"));
  auto* doctrStatus = dialog.findChild<QLabel*>(QStringLiteral("doctrStatusLabel"));
  auto* peroStatus = dialog.findChild<QLabel*>(QStringLiteral("peroStatusLabel"));
  auto* tesseractStatusIcon = dialog.findChild<QLabel*>(QStringLiteral("tesseractStatusIcon"));
  auto* pdfStatusIcon = dialog.findChild<QLabel*>(QStringLiteral("pdfImagesStatusIcon"));
  QVERIFY(tesseractEdit && dataEdit && pdfEdit && doctrEdit && peroEdit && peroConfigEdit && peroDevice && chandraHost
          && chandraProject && checkTesseract && checkPdf && checkDoctr && checkPero && stopDoctr && tesseractStatus
          && pdfStatus && doctrStatus && peroStatus && tesseractStatusIcon && pdfStatusIcon);
  tesseractEdit->setText(tesseract);
  dataEdit->setText(dataPath);
  pdfEdit->setText(pdfImages);
  doctrEdit->setText(directory.filePath(QStringLiteral("docTR launcher")));
  QVERIFY(doctrStatus->text().contains(QStringLiteral("not found")));
  doctrEdit->setText(doctr);
  peroEdit->setText(pero);
  peroConfigEdit->setText(peroConfig);
  peroDevice->setCurrentIndex(peroDevice->findData(QStringLiteral("gpu")));
  chandraHost->setText(QStringLiteral("gls-test"));
  chandraProject->setText(QStringLiteral("/home/test/chandra"));
  checkPero->click();
  QTRY_VERIFY(peroStatus->text().startsWith(QStringLiteral("OK:")));
  QVERIFY(peroStatus->text().contains(QStringLiteral("PERO OCR test succeeded")));
  QVERIFY(QFileInfo::exists(directory.filePath(QStringLiteral("pero-ran"))));
  QVERIFY(doctrStatus->text().contains(QStringLiteral("model not tested")));
  QVERIFY(!QFileInfo::exists(directory.filePath(QStringLiteral("doctr-ran"))));
  checkDoctr->click();
  QTRY_VERIFY(doctrStatus->text().startsWith(QStringLiteral("OK:")));
  QVERIFY(doctrStatus->text().contains(QStringLiteral("OCR test succeeded")));
  QVERIFY(QFileInfo::exists(directory.filePath(QStringLiteral("doctr-ran"))));
  stopDoctr->click();
  QTRY_VERIFY(doctrStatus->text().contains(QStringLiteral("server was stopped")));
  QVERIFY(writeExecutable(doctr, "#!/bin/sh\necho 'server is in use' >&2\nexit 1\n"));
  stopDoctr->click();
  QTRY_VERIFY(doctrStatus->text().startsWith(QStringLiteral("Failed:")));
  QVERIFY(doctrStatus->text().contains(QStringLiteral("server is in use")));
  QVERIFY(writeExecutable(doctr, "#!/bin/sh\nprintf '%s' '{}' > \"$3\"\n"));
  checkDoctr->click();
  QTRY_VERIFY(doctrStatus->text().startsWith(QStringLiteral("Failed:")));
  checkTesseract->click();
  checkPdf->click();
  QTRY_VERIFY(tesseractStatus->text().startsWith(QStringLiteral("OK:")));
  QTRY_VERIFY(pdfStatus->text().startsWith(QStringLiteral("Failed:")));
  QVERIFY(pdfStatus->text().contains(QStringLiteral("cannot extract")));
  QVERIFY(!tesseractStatusIcon->pixmap().isNull());
  QVERIFY(!pdfStatusIcon->pixmap().isNull());
  const QColor successColor = tesseractStatus->palette().color(QPalette::WindowText);
  const QColor errorColor = pdfStatus->palette().color(QPalette::WindowText);
  QVERIFY2(successColor.green() > successColor.red(), qPrintable(successColor.name()));
  QVERIFY2(errorColor.red() > errorColor.green(), qPrintable(errorColor.name()));
  QSignalSpy changed(&dialog, &SettingsDialog::tesseractSettingsChanged);
  dialog.accept();
  QCOMPARE(changed.count(), 1);
  QCOMPARE(settings.getExternalToolSettings().pdfEnvironment().value(QStringLiteral("PDFIMAGES")), pdfImages);
  QCOMPARE(settings.getExternalToolSettings().doctrExecutable(), doctrEdit->text());
  QCOMPARE(settings.getExternalToolSettings().peroExecutable(), peroEdit->text());
  QCOMPARE(settings.getExternalToolSettings().peroConfig, peroConfig);
  QCOMPARE(settings.getExternalToolSettings().peroDevice, QStringLiteral("gpu"));
  QCOMPARE(settings.getExternalToolSettings().chandraHost, QStringLiteral("gls-test"));
  QCOMPARE(settings.getExternalToolSettings().chandraProject, QStringLiteral("/home/test/chandra"));

  QString error;
  QCOMPARE(page_number::OcrEngine::availableLanguages(&error), QStringList{QStringLiteral("ces")});
  QVERIFY2(error.isEmpty(), qPrintable(error));
  QImage image(32, 32, QImage::Format_RGB32);
  image.fill(Qt::white);
  std::vector<page_number::OcrCandidate> candidates;
  QVERIFY2(page_number::OcrEngine::recognize(image, QStringLiteral("ces"), &candidates, &error), qPrintable(error));
  QCOMPARE(candidates.size(), std::size_t(1));
  QCOMPARE(candidates.front().number, QStringLiteral("42"));

  SettingsDialog reopened;
  QCOMPARE(reopened.findChild<QLineEdit*>(QStringLiteral("tesseractExecutableEdit"))->text(), tesseract);
  QCOMPARE(reopened.findChild<QLineEdit*>(QStringLiteral("tessdataDirectoryEdit"))->text(), dataPath);
  QCOMPARE(reopened.findChild<QLineEdit*>(QStringLiteral("doctrExecutableEdit"))->text(), doctrEdit->text());
  QCOMPARE(reopened.findChild<QLineEdit*>(QStringLiteral("peroExecutableEdit"))->text(), peroEdit->text());
  QCOMPARE(reopened.findChild<QLineEdit*>(QStringLiteral("peroConfigEdit"))->text(), peroConfig);
  QCOMPARE(reopened.findChild<QComboBox*>(QStringLiteral("peroDeviceCombo"))->currentData().toString(),
           QStringLiteral("gpu"));
  QCOMPARE(reopened.findChild<QLineEdit*>(QStringLiteral("chandraHostEdit"))->text(), QStringLiteral("gls-test"));
  QCOMPARE(reopened.findChild<QLineEdit*>(QStringLiteral("chandraProjectEdit"))->text(),
           QStringLiteral("/home/test/chandra"));

  const QString invalidTesseract = directory.filePath(QStringLiteral("invalid tesseract"));
  QVERIFY(writeExecutable(invalidTesseract, "#!/bin/sh\ncat >/dev/null\nprintf 'plain text\\n'\n"));
  ExternalToolSettings invalidTools = settings.getExternalToolSettings();
  invalidTools.tesseract = invalidTesseract;
  QVERIFY(settings.setExternalToolSettings(invalidTools));
  QVERIFY(!page_number::OcrEngine::recognize(image, QStringLiteral("ces"), &candidates, &error));
  QVERIFY(error.contains(QStringLiteral("TSV")));
#endif
}

void TestUxQt::testExternalToolChecksWithPoppler() {
  ExternalToolSettings tools;
  tools.pdfImages = QStandardPaths::findExecutable(QStringLiteral("pdfimages"));
  tools.pdfToCairo = QStandardPaths::findExecutable(QStringLiteral("pdftocairo"));
  if (tools.pdfImages.isEmpty() || tools.pdfToCairo.isEmpty()) {
    QSKIP("Poppler utilities are not available on PATH.");
  }
  for (const auto tool : {ExternalToolCheck::Tool::PdfImages, ExternalToolCheck::Tool::PdfToCairo}) {
    bool done = false;
    bool success = false;
    QString detail;
    QObject owner;
    auto* check = new ExternalToolCheck(
        tool, tools,
        [&](bool result, const QString& message) {
          success = result;
          detail = message;
          done = true;
        },
        &owner);
    check->start();
    QTRY_VERIFY_WITH_TIMEOUT(done, 15000);
    QVERIFY2(success, qPrintable(detail));
  }
}

void TestUxQt::testExternalToolCheckWithTesseract() {
  const QString tessdata = qEnvironmentVariable("SCANTAILOR_TEST_TESSDATA");
  if (tessdata.isEmpty()) {
    QSKIP("Set SCANTAILOR_TEST_TESSDATA to a directory with Tesseract language data.");
  }
  ExternalToolSettings tools;
  tools.tesseract = QStandardPaths::findExecutable(QStringLiteral("tesseract"));
  tools.tessdata = tessdata;
  QVERIFY2(!tools.tesseract.isEmpty(), "Tesseract was not found on PATH.");
  bool done = false;
  bool success = false;
  QString detail;
  QObject owner;
  auto* check = new ExternalToolCheck(
      ExternalToolCheck::Tool::Tesseract, tools,
      [&](bool result, const QString& message) {
        success = result;
        detail = message;
        done = true;
      },
      &owner);
  check->start();
  QTRY_VERIFY_WITH_TIMEOUT(done, 15000);
  QVERIFY2(success, qPrintable(detail));

  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const ExternalToolSettings original = settings.getExternalToolSettings();
  struct RestoreTools {
    ApplicationSettings& settings;
    ExternalToolSettings original;
    ~RestoreTools() { settings.setExternalToolSettings(original); }
  } restore{settings, original};
  QVERIFY(settings.setExternalToolSettings(tools));
  QString error;
  QStringList languages = page_number::OcrEngine::availableLanguages(&error);
  languages.removeAll(QStringLiteral("osd"));
  QVERIFY2(error.isEmpty() && !languages.isEmpty(), qPrintable(error));
  const QString language = languages.contains(QStringLiteral("eng")) ? QStringLiteral("eng") : languages.first();
  QImage image(480, 160, QImage::Format_RGB32);
  image.fill(Qt::white);
  {
    QPainter painter(&image);
    QFont font = painter.font();
    font.setPixelSize(100);
    painter.setFont(font);
    painter.setPen(Qt::black);
    painter.drawText(image.rect(), Qt::AlignCenter, QStringLiteral("123"));
  }
  std::vector<page_number::OcrCandidate> candidates;
  QVERIFY2(page_number::OcrEngine::recognize(image, language, &candidates, &error), qPrintable(error));
  QVERIFY(!candidates.empty());
}

void TestUxQt::testExternalToolPlaceholderContrastInDarkTheme() {
  const QPalette originalPalette = QApplication::palette();
  QPalette darkPalette = originalPalette;
  darkPalette.setColor(QPalette::Base, QColor(QStringLiteral("#454545")));
  darkPalette.setColor(QPalette::Text, QColor(QStringLiteral("#DDDDDD")));
  QApplication::setPalette(darkPalette);
  struct RestorePalette {
    QPalette palette;
    ~RestorePalette() { QApplication::setPalette(palette); }
  } restore{originalPalette};

  SettingsDialog dialog;
  for (const QString& name : {QStringLiteral("tesseractExecutableEdit"), QStringLiteral("tessdataDirectoryEdit"),
                              QStringLiteral("pdfImagesExecutableEdit"), QStringLiteral("pdfToCairoExecutableEdit")}) {
    const auto* edit = dialog.findChild<QLineEdit*>(name);
    QVERIFY(edit);
    QCOMPARE(edit->palette().color(QPalette::PlaceholderText), QColor(QStringLiteral("#B8B8B8")));
  }
}

void TestUxQt::testPageNumberOcrUsesConfiguredTimeout() {
  QTcpServer server;
  QVERIFY(server.listen(QHostAddress::LocalHost, 0));
  QByteArray receivedRequest;
  connect(&server, &QTcpServer::newConnection, &server, [&server, &receivedRequest] {
    QTcpSocket* const socket = server.nextPendingConnection();
    connect(socket, &QTcpSocket::readyRead, socket,
            [socket, &receivedRequest] { receivedRequest += socket->readAll(); });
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
  QVERIFY(receivedRequest.startsWith("POST /api/generate "));
  QVERIFY(timer.elapsed() >= 900);
}

void TestUxQt::testPageNumberOllamaUnavailableShowsError() {
  QTcpServer server;
  QVERIFY(server.listen(QHostAddress::LocalHost, 0));
  const quint16 unusedPort = server.serverPort();
  server.close();

  ApplicationSettings& appSettings = ApplicationSettings::getInstance();
  struct RestoreOllamaSettings {
    ApplicationSettings& settings;
    QString host;
    int port;
    QString model;
    ~RestoreOllamaSettings() {
      settings.setOllamaHost(host);
      settings.setOllamaPort(port);
      settings.setPageNumberOcrModel(model);
    }
  } restore{appSettings, appSettings.getOllamaHost(), appSettings.getOllamaPort(), appSettings.getPageNumberOcrModel()};
  QVERIFY(appSettings.setOllamaHost(QStringLiteral("127.0.0.1")));
  QVERIFY(appSettings.setOllamaPort(unusedPort));

  const ImageMetadata metadata(QSize(200, 200), Dpi(300, 300));
  const ImageId imageId(std::filesystem::path("ocr-unavailable.tif"));
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, metadata, 1, false, false)}, Qt::LeftToRight);
  const PageId pageId = pages->toPageSequence(PAGE_VIEW).pageAt(0).id();
  const auto filter = std::make_shared<page_number::Filter>(pages, PageSelectionAccessor(nullptr));
  auto* widget = filter->optionsWidget();
  widget->preUpdateUI(pageId);

  QImage image(200, 200, QImage::Format_RGB32);
  image.fill(Qt::white);
  image.setDotsPerMeterX(11811);
  image.setDotsPerMeterY(11811);
  const FilterData data(image);
  NullTaskStatus status;
  QVERIFY(filter->createTask(pageId, nullptr, false, {}, true)->process(status, data, QPolygonF()));
  const auto settings = filter->settings();
  const page_number::PageResult result = settings->pageResult(pageId);
  QVERIFY(result.processed);
  QVERIFY(result.errorMessage.contains(QStringLiteral("Cannot connect to Ollama")));
  QVERIFY(result.errorMessage.contains(QString::number(unusedPort)));
  QVERIFY(result.errorMessage.contains(QStringLiteral("Ollama is running")));
  QVERIFY(!result.errorMessage.contains(QStringLiteral("HTTP 0")));

  widget->postUpdateUI();
  widget->show();
  auto* recognitionGroup = widget->findChild<CollapsibleGroupBox*>(QStringLiteral("pageNumberRecognitionGroup"));
  auto* engineMessage = widget->findChild<QLabel*>(QStringLiteral("pageNumberEngineMessage"));
  auto* resultMessage = widget->findChild<QLabel*>(QStringLiteral("pageNumberResultMessage"));
  auto* warningMessage = widget->findChild<QLabel*>(QStringLiteral("pageNumberWarningMessage"));
  QVERIFY(recognitionGroup);
  QVERIFY(engineMessage);
  QVERIFY(resultMessage);
  QVERIFY(warningMessage);
  recognitionGroup->setCollapsed(false);
  QVERIFY(engineMessage->isVisible());
  QCOMPARE(engineMessage->text(), QStringLiteral("OCR failed: ") + result.errorMessage);
  QCOMPARE(engineMessage->textFormat(), Qt::PlainText);
  QVERIFY(engineMessage->font().bold());
  QCOMPARE(engineMessage->frameShape(), QFrame::StyledPanel);
  QCOMPARE(resultMessage->text(), QStringLiteral("OCR failed"));
  QCOMPARE(warningMessage->text(), QStringLiteral("OCR failed"));

  settings->setOcrResult(pageId, QString(), -1.0, QRectF(), QString(), settings->configurationRevision(),
                         settings->regionRevision(pageId));
  widget->postUpdateUI();
  QCOMPARE(resultMessage->text(), QStringLiteral("No number detected"));
  QCOMPARE(warningMessage->text(), QStringLiteral("No number"));
  QVERIFY(!engineMessage->font().bold());
  QCOMPARE(engineMessage->frameShape(), QFrame::NoFrame);

  const QString fullModelName = QStringLiteral("hf.co/michalland/OvisOCR3-GGUF:Q8_0");
  QVERIFY(appSettings.setPageNumberOcrModel(fullModelName));
  settings->setOcrResult(pageId, QStringLiteral("1"), 90.0, QRectF(0.1, 0.1, 0.1, 0.1), QString(),
                         settings->configurationRevision(), settings->regionRevision(pageId));
  widget->postUpdateUI();
  auto* changeModelButton = widget->findChild<QPushButton*>(QStringLiteral("changePageNumberOcrModel"));
  auto* recognizeButton = widget->findChild<QPushButton*>(QStringLiteral("recognizePages"));
  auto* autoRecognition = widget->findChild<QCheckBox*>(QStringLiteral("automaticPageNumberRecognition"));
  QVERIFY(changeModelButton);
  QVERIFY(recognizeButton);
  QVERIFY(autoRecognition);
  QVERIFY(changeModelButton->text().contains(QStringLiteral("OvisOCR3")));
  QCOMPARE(changeModelButton->toolTip(),
           QStringLiteral("Change the page-number OCR model in Settings. Current model: %1").arg(fullModelName));
  QVERIFY(engineMessage->text().isEmpty());
  QCOMPARE(autoRecognition->geometry().center().y(), recognizeButton->geometry().center().y());
  QVERIFY(recognizeButton->width() < recognitionGroup->width());

  const QString unsafeError = QStringLiteral("<b>server error</b>");
  settings->setOcrResult(pageId, QString(), -1.0, QRectF(), unsafeError, settings->configurationRevision(),
                         settings->regionRevision(pageId));
  widget->postUpdateUI();
  QVERIFY(engineMessage->text().contains(unsafeError));
  QVERIFY(engineMessage->toolTip().contains(QStringLiteral("&lt;b&gt;")));
  settings->setFilteredCharacters(settings->filteredCharacters() + QStringLiteral("x"));
  widget->postUpdateUI();
  QCOMPARE(resultMessage->text(), QStringLiteral("Settings changed"));
  QVERIFY(!engineMessage->text().contains(unsafeError));
  QVERIFY(!engineMessage->font().bold());
}

void TestUxQt::testPageNumberManualOverrideCanBeCleared() {
  auto settings = std::make_shared<page_number::Settings>();
  auto pages = std::make_shared<ProjectPages>();
  const PageSelectionAccessor pageSelectionAccessor(nullptr);
  const PageId pageId(ImageId(std::filesystem::path("manual-page-number.tif")));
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
  settings->setOcrResult(pageId, QStringLiteral("8"), 90.0, QRectF(0.1, 0.1, 0.1, 0.1), QString(),
                         settings->configurationRevision());
  widget.setCurrentImageTransform(QSize(100, 100), QTransform(), QRectF(0, 0, 100, 100));
  QSignalSpy resultSpy(&widget, &page_number::OptionsWidget::resultChanged);
  widget.setRegionFromView(QRectF(0.2, 0.2, 0.2, 0.1));
  QVERIFY(!resultSpy.isEmpty());
  QCOMPARE(resultSpy.last().at(0).toRectF(), QRectF());
  QCOMPARE(resultSpy.last().at(1).toString(), QStringLiteral("8"));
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
  auto* changeModelButton = widget.findChild<QPushButton*>(QStringLiteral("changePageNumberOcrModel"));
  auto* recognizeButton = widget.findChild<QPushButton*>(QStringLiteral("recognizePages"));
  auto* cancelButton = widget.findChild<QPushButton*>(QStringLiteral("cancelPageNumberRecognition"));
  auto* processingIndicator = widget.findChild<QLabel*>(QStringLiteral("pageNumberProcessingIndicator"));
  QVERIFY(recognitionGroup);
  QVERIFY(autoRecognition);
  QVERIFY(changeModelButton);
  QVERIFY(recognizeButton);
  QVERIFY(cancelButton);
  QVERIFY(!widget.findChild<QLabel*>(QStringLiteral("pageNumberRecognitionStatus")));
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
  {
    page_number::Settings::OcrActivity activity(*settings);
    QTRY_VERIFY(processingIndicator->toolTip() != idleTooltip);
    {
      page_number::Settings::OcrActivity secondActivity(*settings);
      QApplication::processEvents();
    }
    QApplication::processEvents();
    QVERIFY(processingIndicator->toolTip() != idleTooltip);
  }
  QTRY_COMPARE(processingIndicator->toolTip(), idleTooltip);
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
  QVERIFY(recognizeButton->toolTip().contains(QStringLiteral("OCR is running or queued")));
  QVERIFY(cancelButton->toolTip().contains(QStringLiteral("OCR is running or queued")));
  QVERIFY(!cancelButton->isHidden());
  cancelButton->click();
  QCOMPARE(cancelSpy.count(), 1);
  widget.setManualRecognitionActive(false);
  QVERIFY(recognizeButton->isEnabled());
  QCOMPARE(recognizeButton->text(), QStringLiteral("Recognize ..."));
  QVERIFY(recognizeButton->toolTip().isEmpty());
  QVERIFY(cancelButton->isHidden());
  QVERIFY(!settings->shouldRunOcr(pageId, settings->configurationRevision(), settings->regionRevision(pageId), false));
}

void TestUxQt::testPageNumberOcrIndicatorTracksActualRecognition() {
  QTcpServer server;
  QVERIFY(server.listen(QHostAddress::LocalHost, 0));
  std::vector<QPointer<QTcpSocket>> sockets;
  connect(&server, &QTcpServer::newConnection, &server, [&] {
    QTcpSocket* socket = server.nextPendingConnection();
    sockets.push_back(socket);
    connect(socket, &QTcpSocket::readyRead, socket, [socket] { socket->readAll(); });
  });

  ApplicationSettings& appSettings = ApplicationSettings::getInstance();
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
  } restore{appSettings, appSettings.getOllamaHost(), appSettings.getOllamaPort(),
            appSettings.getPageNumberOcrTimeoutSeconds()};
  QVERIFY(appSettings.setOllamaHost(QStringLiteral("127.0.0.1")));
  QVERIFY(appSettings.setOllamaPort(server.serverPort()));
  QVERIFY(appSettings.setPageNumberOcrTimeoutSeconds(10));

  const ImageMetadata metadata(QSize(200, 200), Dpi(300, 300));
  const std::vector<ImageInfo> images{
      ImageInfo(ImageId(std::filesystem::path("ocr-led-first.tif")), metadata, 1, false, false),
      ImageInfo(ImageId(std::filesystem::path("ocr-led-second.tif")), metadata, 1, false, false)};
  const auto pages = std::make_shared<ProjectPages>(images, Qt::LeftToRight);
  const PageSequence sequence = pages->toPageSequence(PAGE_VIEW);
  const PageId first = sequence.pageAt(0).id();
  const PageId second = sequence.pageAt(1).id();
  const auto filter = std::make_shared<page_number::Filter>(pages, PageSelectionAccessor(nullptr));
  auto* widget = filter->optionsWidget();
  auto* indicator = widget->findChild<QLabel*>(QStringLiteral("pageNumberProcessingIndicator"));
  QVERIFY(indicator);
  widget->preUpdateUI(first);
  const QString idle = indicator->toolTip();
  QImage image(200, 200, QImage::Format_RGB32);
  image.fill(Qt::white);
  image.setDotsPerMeterX(11811);
  image.setDotsPerMeterY(11811);
  const FilterData data(image);
  NullTaskStatus status;
  filter->createTask(first, nullptr, false)->process(status, data, QPolygonF());
  QApplication::processEvents();
  QCOMPARE(indicator->toolTip(), idle);

  const auto start = [&data](const std::shared_ptr<page_number::Task>& task) {
    return std::async(std::launch::async, [task, &data] {
      NullTaskStatus taskStatus;
      return task->process(taskStatus, data, QPolygonF());
    });
  };
  auto manual = start(filter->createTask(first, nullptr, false, {}, true));
  QTRY_COMPARE_WITH_TIMEOUT(sockets.size(), std::size_t(1), 5000);
  QTRY_COMPARE(indicator->toolTip(), QStringLiteral("OCR is running."));
  widget->preUpdateUI(second);
  QCOMPARE(indicator->toolTip(), QStringLiteral("OCR is running."));
  auto batch = start(filter->createTask(second, nullptr, true));
  QTRY_COMPARE_WITH_TIMEOUT(sockets.size(), std::size_t(2), 5000);

  const auto respond = [](QTcpSocket* socket) {
    const QByteArray body(R"({"response":"12"})");
    socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                  + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
    socket->disconnectFromHost();
  };
  respond(sockets[0]);
  QTRY_VERIFY_WITH_TIMEOUT(manual.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready, 5000);
  QVERIFY(manual.get());
  QApplication::processEvents();
  QCOMPARE(indicator->toolTip(), QStringLiteral("OCR is running."));
  respond(sockets[1]);
  QTRY_VERIFY_WITH_TIMEOUT(batch.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready, 5000);
  QVERIFY(batch.get());
  QTRY_COMPARE(indicator->toolTip(), idle);

  filter->settings()->invalidateRecognition(second);
  filter->settings()->setAutomaticRecognitionEnabled(true);
  auto automatic = start(filter->createTask(second, nullptr, false));
  QTRY_COMPARE_WITH_TIMEOUT(sockets.size(), std::size_t(3), 5000);
  QTRY_COMPARE(indicator->toolTip(), QStringLiteral("OCR is running."));
  respond(sockets[2]);
  QTRY_VERIFY_WITH_TIMEOUT(automatic.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready, 5000);
  QVERIFY(automatic.get());
  QTRY_COMPARE(indicator->toolTip(), idle);

  class CancellableStatus final : public TaskStatus {
   public:
    void cancel() override { m_cancelled = true; }
    bool isCancelled() const override { return m_cancelled; }
    void throwIfCancelled() const override {
      if (isCancelled()) {
        throw std::runtime_error("OCR cancelled");
      }
    }

   private:
    std::atomic_bool m_cancelled{false};
  } cancelStatus;
  const auto cancelTask = filter->createTask(first, nullptr, false, {}, true);
  auto cancelled = std::async(std::launch::async, [&] { return cancelTask->process(cancelStatus, data, QPolygonF()); });
  QTRY_COMPARE_WITH_TIMEOUT(sockets.size(), std::size_t(4), 5000);
  QTRY_COMPARE(indicator->toolTip(), QStringLiteral("OCR is running."));
  cancelStatus.cancel();
  QTRY_VERIFY_WITH_TIMEOUT(cancelled.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready, 5000);
  QVERIFY_EXCEPTION_THROWN(cancelled.get(), std::runtime_error);
  QTRY_COMPARE(indicator->toolTip(), idle);
}

void TestUxQt::testPageNumberUnnumberedPagesSkipOcr() {
  QTcpServer server;
  QVERIFY(server.listen(QHostAddress::LocalHost, 0));
  int requests = 0;
  connect(&server, &QTcpServer::newConnection, &server, [&] {
    QTcpSocket* socket = server.nextPendingConnection();
    ++requests;
    connect(socket, &QTcpSocket::readyRead, socket, [socket] {
      socket->readAll();
      const QByteArray body(R"({"response":"12"})");
      socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                    + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
      socket->disconnectFromHost();
    });
  });
  ApplicationSettings& appSettings = ApplicationSettings::getInstance();
  struct RestoreOllamaSettings {
    ApplicationSettings& settings;
    QString host;
    int port;
    ~RestoreOllamaSettings() {
      settings.setOllamaHost(host);
      settings.setOllamaPort(port);
    }
  } restore{appSettings, appSettings.getOllamaHost(), appSettings.getOllamaPort()};
  QVERIFY(appSettings.setOllamaHost(QStringLiteral("127.0.0.1")));
  QVERIFY(appSettings.setOllamaPort(server.serverPort()));

  const ImageMetadata metadata(QSize(200, 200), Dpi(300, 300));
  const ImageId imageId(std::filesystem::path("ocr-no-number.tif"));
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, metadata, 1, false, false)}, Qt::LeftToRight);
  const PageId pageId = pages->toPageSequence(PAGE_VIEW).pageAt(0).id();
  const auto filter = std::make_shared<page_number::Filter>(pages, PageSelectionAccessor(nullptr));
  const auto settings = filter->settings();
  settings->setAutomaticRecognitionEnabled(true);
  settings->setConfirmedNoNumber(pageId, true);
  QImage image(200, 200, QImage::Format_RGB32);
  image.fill(Qt::white);
  image.setDotsPerMeterX(11811);
  image.setDotsPerMeterY(11811);
  const FilterData data(image);
  const auto run = [&data](const std::shared_ptr<page_number::Task>& task) {
    return std::async(std::launch::async, [task, &data] {
      NullTaskStatus status;
      return task->process(status, data, QPolygonF());
    });
  };

  for (const auto& task : {filter->createTask(pageId, nullptr, false), filter->createTask(pageId, nullptr, true),
                           filter->createTask(pageId, nullptr, false, {}, true)}) {
    auto completed = run(task);
    QTRY_VERIFY_WITH_TIMEOUT(completed.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready, 5000);
    QVERIFY(completed.get());
  }
  QCOMPARE(requests, 0);
  QVERIFY(!settings->pageResult(pageId).processed);

  settings->setConfirmedNoNumber(pageId, false);
  auto recognized = run(filter->createTask(pageId, nullptr, false, {}, true));
  QTRY_VERIFY_WITH_TIMEOUT(recognized.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready, 5000);
  QVERIFY(recognized.get());
  QCOMPARE(requests, 1);
  QVERIFY(settings->pageResult(pageId).processed);
}

void TestUxQt::testPageNumberUnnumberedRecognitionFeedback() {
  const ImageMetadata metadata(QSize(100, 100), Dpi(300, 300));
  const std::vector<ImageInfo> images{
      ImageInfo(ImageId(std::filesystem::path("unnumbered.tif")), metadata, 1, false, false),
      ImageInfo(ImageId(std::filesystem::path("confirmed.tif")), metadata, 1, false, false),
      ImageInfo(ImageId(std::filesystem::path("unconfirmed.tif")), metadata, 1, false, false)};
  const auto pages = std::make_shared<ProjectPages>(images, Qt::LeftToRight);
  const PageSequence sequence = pages->toPageSequence(PAGE_VIEW);
  const PageId unnumbered = sequence.pageAt(0).id();
  const PageId confirmed = sequence.pageAt(1).id();
  const PageId unconfirmed = sequence.pageAt(2).id();
  const auto settings = std::make_shared<page_number::Settings>();
  settings->setOcrResult(unnumbered, QString(), -1.0, QRectF(0.1, 0.1, 0.2, 0.2), QStringLiteral("old error"),
                         settings->configurationRevision());
  QVERIFY(settings->setManualNumber(confirmed, QStringLiteral("3")));
  const PageSelectionAccessor selection(std::make_shared<FixedPageSelectionProvider>(sequence));
  page_number::OptionsWidget widget(settings, pages, selection);
  widget.preUpdateUI(unnumbered);
  auto* noNumber = widget.findChild<QCheckBox*>(QStringLiteral("confirmedNoPageNumber"));
  auto* result = widget.findChild<QLabel*>(QStringLiteral("pageNumberResultMessage"));
  auto* engine = widget.findChild<QLabel*>(QStringLiteral("pageNumberEngineMessage"));
  auto* recognize = widget.findChild<QPushButton*>(QStringLiteral("recognizePages"));
  QVERIFY(noNumber);
  QVERIFY(result);
  QVERIFY(engine);
  QVERIFY(recognize);
  QCOMPARE(result->text(), QStringLiteral("OCR failed"));
  QSignalSpy resultSpy(&widget, &page_number::OptionsWidget::resultChanged);
  noNumber->setChecked(true);
  QCOMPARE(result->text(), QStringLiteral("No number confirmed"));
  QVERIFY(!engine->text().contains(QStringLiteral("OCR failed")));
  QVERIFY(!engine->font().bold());
  QVERIFY(!resultSpy.isEmpty());
  QCOMPARE(resultSpy.last().at(0).toRectF(), QRectF());
  QCOMPARE(resultSpy.last().at(1).toString(), QString());

  std::vector<PageId> requested;
  connect(&widget, &page_number::OptionsWidget::pageNumberRecognitionRequested, &widget,
          [&requested](const PageId& page) { requested.push_back(page); });
  widget.recognizeCurrentPage();
  QCOMPARE(result->text(), QStringLiteral("No number; OCR skipped"));
  QVERIFY(requested.empty());

  recognize->click();
  auto* dialog = widget.findChild<QDialog*>(QStringLiteral("pageNumberRecognitionDialog"));
  QVERIFY(dialog);
  auto* allPages = dialog->findChild<QRadioButton*>(QStringLiteral("allPagesRB"));
  auto* buttons = dialog->findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"));
  QVERIFY(allPages);
  QVERIFY(buttons);
  allPages->setChecked(true);
  buttons->button(QDialogButtonBox::Ok)->click();
  QCOMPARE(requested.size(), std::size_t(1));
  QVERIFY(requested.front() == unconfirmed);
  QCOMPARE(result->text(), QStringLiteral("OCR queued: 1; confirmed skipped: 1; no number skipped: 1"));

  noNumber->setChecked(false);
  QCOMPARE(result->text(), QStringLiteral("OCR failed"));
  widget.recognizeCurrentPage();
  QCOMPARE(requested.size(), std::size_t(2));
  QVERIFY(requested.back() == unnumbered);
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

void TestUxQt::testPageNumberSkippedRecognitionMessageIsTemporary() {
  auto settings = std::make_shared<page_number::Settings>();
  auto pages = std::make_shared<ProjectPages>();
  const PageSelectionAccessor selection(std::make_shared<EmptyPageSelectionProvider>());
  const PageId first(ImageId(std::filesystem::path("confirmed-page.tif")));
  const PageId second(ImageId(std::filesystem::path("next-page.tif")));
  settings->setOcrResult(first, QStringLiteral("5"), -1.0, QRectF(), QString(), settings->configurationRevision());
  QVERIFY(settings->setNumberConfirmed(first, true));
  settings->setOcrResult(second, QStringLiteral("6"), -1.0, QRectF(), QString(), settings->configurationRevision());

  page_number::OptionsWidget widget(settings, pages, selection);
  widget.preUpdateUI(first);
  auto* result = widget.findChild<QLabel*>(QStringLiteral("pageNumberResultMessage"));
  auto* timer = widget.findChild<QTimer*>(QStringLiteral("pageNumberResultMessageTimer"));
  QVERIFY(result);
  QVERIFY(timer);
  timer->setInterval(100);
  const QString candidate = QStringLiteral("OCR candidate: <b><big>5</big></b>");
  QCOMPARE(result->text(), candidate);
  widget.recognizeCurrentPage();
  QCOMPARE(result->text(), QStringLiteral("Confirmed; OCR skipped"));
  QTest::qWait(60);
  widget.recognizeCurrentPage();
  QTest::qWait(60);
  QCOMPARE(result->text(), QStringLiteral("Confirmed; OCR skipped"));
  QTRY_COMPARE(result->text(), candidate);

  auto* recognize = widget.findChild<QPushButton*>(QStringLiteral("recognizePages"));
  QVERIFY(recognize);
  recognize->click();
  auto* dialog = widget.findChild<QDialog*>(QStringLiteral("pageNumberRecognitionDialog"));
  QVERIFY(dialog);
  auto* buttons = dialog->findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"));
  QVERIFY(buttons);
  buttons->button(QDialogButtonBox::Ok)->click();
  QCOMPARE(result->text(), QStringLiteral("OCR queued: 0; confirmed skipped: 1"));
  QTRY_COMPARE(result->text(), candidate);

  widget.recognizeCurrentPage();
  widget.preUpdateUI(second);
  QCOMPARE(result->text(), QStringLiteral("OCR candidate: <b><big>6</big></b>"));
  widget.recognizeCurrentPage();
  QCOMPARE(result->text(), QStringLiteral("Page number recognition queued."));
  QTest::qWait(150);
  QCOMPARE(result->text(), QStringLiteral("Page number recognition queued."));
}

void TestUxQt::testPageNumberImageViewContextMenuAndXShortcut() {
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
  auto* checkBox = new QCheckBox(QStringLiteral("Checkbox"), &host);
  hostLayout.addWidget(checkBox);
  host.resize(240, 240);
  host.show();
  imageView->setFocus();

  QTest::keyClick(imageView.data(), Qt::Key_Space);
  QCOMPARE(recognitionRequestCount, 0);
  QTest::keyClick(imageView.data(), Qt::Key_X, Qt::ControlModifier);
  QCOMPARE(recognitionRequestCount, 0);
  QTest::keyClick(imageView.data(), Qt::Key_X);
  QCOMPARE(recognitionRequestCount, 1);
  checkBox->setFocus();
  QTest::keyClick(checkBox, Qt::Key_Space);
  QVERIFY(checkBox->isChecked());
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
  QCOMPARE(menu->actions().at(0)->shortcut(), QKeySequence(Qt::Key_X));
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

void TestUxQt::testPageNumberApplyDialogDefaults() {
  const QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const ImageMetadata metadata(QSize(100, 100), Dpi(300, 300));
  std::vector<ImageInfo> images;
  for (int i = 0; i < 3; ++i) {
    images.emplace_back(ImageId(core::toFileSystemPath(directory.filePath(QStringLiteral("%1.png").arg(i)))), metadata,
                        1, false, false);
  }
  const auto projectPages = std::make_shared<ProjectPages>(images, Qt::LeftToRight);
  const PageSequence pages = projectPages->toPageSequence(PAGE_VIEW);
  const PageId first = pages.pageAt(0).id();
  const PageId second = pages.pageAt(1).id();
  const PageId third = pages.pageAt(2).id();
  const std::set<PageId> selected{first, second};
  const PageSelectionAccessor selection(std::make_shared<FixedPageSelectionProvider>(pages, selected));
  const auto filter = std::make_shared<page_number::Filter>(projectPages, selection);
  for (const PageId& id : {first, second, third}) {
    filter->settings()->setOcrResult(id, QStringLiteral("1"), -1.0, QRectF(), QString(),
                                     filter->settings()->configurationRevision());
  }
  auto* widget = filter->optionsWidget();
  widget->preUpdateUI(first);
  widget->postUpdateUI();
  auto* currentValid = widget->findChild<QCheckBox*>(QStringLiteral("validPageNumber"));
  auto* applyButton = widget->findChild<QPushButton*>(QStringLiteral("applyPageNumberRegion"));
  QVERIFY(currentValid && applyButton);
  currentValid->setChecked(true);
  widget->show();
  applyButton->click();
  auto* dialog = widget->findChild<QDialog*>(QStringLiteral("page_number__ApplyDialog"));
  QVERIFY(dialog);
  auto* selectedPages = dialog->findChild<QRadioButton*>(QStringLiteral("selectedPagesRB"));
  auto* region = dialog->findChild<QCheckBox*>(QStringLiteral("applyRegionCheckBox"));
  auto* noNumber = dialog->findChild<QCheckBox*>(QStringLiteral("applyNoNumberCheckBox"));
  auto* valid = dialog->findChild<QCheckBox*>(QStringLiteral("applyValidNumberCheckBox"));
  auto* buttons = dialog->findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"));
  QVERIFY(selectedPages && region && noNumber && valid && buttons);
  QVERIFY(selectedPages->isChecked());
  QVERIFY(!region->isChecked() && !noNumber->isChecked() && !valid->isChecked());
  QVERIFY(!buttons->button(QDialogButtonBox::Ok)->isEnabled());
  for (QCheckBox* checkbox : {region, noNumber, valid}) {
    checkbox->setChecked(true);
    QVERIFY(buttons->button(QDialogButtonBox::Ok)->isEnabled());
    checkbox->setChecked(false);
    QVERIFY(!buttons->button(QDialogButtonBox::Ok)->isEnabled());
  }

  valid->setChecked(true);
  buttons->button(QDialogButtonBox::Ok)->click();
  QVERIFY(filter->settings()->pageResult(second).confirmedNumber);
  QVERIFY(!filter->settings()->pageResult(third).confirmedNumber);
  QVERIFY(!filter->settings()->pendingFilteredRegionForPage(second));
  QVERIFY(!filter->settings()->pendingFilteredRegionForPage(third));
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

  const PageSelectionAccessor oneSelection(
      std::make_shared<FixedPageSelectionProvider>(pages, std::set<PageId>{first}));
  const auto oneFilter = std::make_shared<page_number::Filter>(projectPages, oneSelection);
  auto* oneWidget = oneFilter->optionsWidget();
  oneWidget->preUpdateUI(first);
  oneWidget->show();
  oneWidget->findChild<QPushButton*>(QStringLiteral("applyPageNumberRegion"))->click();
  auto* onePageDialog = oneWidget->findChild<QDialog*>(QStringLiteral("page_number__ApplyDialog"));
  QVERIFY(onePageDialog);
  QVERIFY(onePageDialog->findChild<QRadioButton*>(QStringLiteral("thisPageRB"))->isChecked());
  QVERIFY(!onePageDialog->findChild<QRadioButton*>(QStringLiteral("selectedPagesRB"))->isEnabled());
  onePageDialog->reject();

  widget->findChild<QPushButton*>(QStringLiteral("recognizePages"))->click();
  auto* recognitionDialog = widget->findChild<QDialog*>(QStringLiteral("pageNumberRecognitionDialog"));
  QVERIFY(recognitionDialog);
  QVERIFY(recognitionDialog->findChild<QRadioButton*>(QStringLiteral("selectedPagesRB"))->isChecked());
  QVERIFY(recognitionDialog->findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"))
              ->button(QDialogButtonBox::Ok)
              ->isEnabled());
  recognitionDialog->reject();

  widget->setCurrentImageTransform(QSize(100, 100), QTransform(), QRectF(0, 0, 100, 100));
  auto* saveButton = widget->findChild<QPushButton*>(QStringLiteral("savePageNumberRegion"));
  QVERIFY(saveButton && saveButton->isEnabled());
  saveButton->click();
  auto* saveDialog = widget->findChild<QDialog*>(QStringLiteral("savePageNumberRegionsDialog"));
  QVERIFY(saveDialog);
  QVERIFY(saveDialog->findChild<QRadioButton*>(QStringLiteral("selectedPagesRB"))->isChecked());
  saveDialog->reject();
}

void TestUxQt::testOutputApplyDialogDefaults() {
  const PageId first(ImageId(std::filesystem::path("first.tif")));
  const PageId second(ImageId(std::filesystem::path("second.tif")));
  PageSequence pages;
  pages.append(PageInfo(first, ImageMetadata(), 1, false, false));
  pages.append(PageInfo(second, ImageMetadata(), 1, false, false));
  const std::set<PageId> selected{first, second};

  for (const std::set<PageId>& initialSelection : {std::set<PageId>{first}, selected}) {
    const PageSelectionAccessor selection(std::make_shared<FixedPageSelectionProvider>(pages, initialSelection));
    std::set<PageId> appliedPages;
    output::ApplyColorsDialog colors(nullptr, first, selection);
    output::ChangeDpiDialog dpi(nullptr, Dpi(300, 300), first, selection);
    output::ChangeDewarpingDialog dewarping(nullptr, first, output::DewarpingOptions(), selection);
    connect(&colors, &output::ApplyColorsDialog::accepted, &colors,
            [&appliedPages](const std::set<PageId>& ids) { appliedPages = ids; });
    connect(&dpi, &output::ChangeDpiDialog::accepted, &dpi,
            [&appliedPages](const std::set<PageId>& ids, const Dpi&) { appliedPages = ids; });
    connect(&dewarping, &output::ChangeDewarpingDialog::accepted, &dewarping,
            [&appliedPages](const std::set<PageId>& ids, const output::DewarpingOptions&) { appliedPages = ids; });
    for (QDialog* dialog :
         {static_cast<QDialog*>(&colors), static_cast<QDialog*>(&dpi), static_cast<QDialog*>(&dewarping)}) {
      auto* selectedPages = dialog->findChild<QRadioButton*>(QStringLiteral("selectedPagesRB"));
      auto* currentPage = dialog->findChild<QRadioButton*>(QStringLiteral("thisPageRB"));
      auto* buttons = dialog->findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"));
      QVERIFY(selectedPages && currentPage && buttons);
      QCOMPARE(selectedPages->isEnabled(), initialSelection.size() > 1);
      QCOMPARE(selectedPages->isChecked(), initialSelection.size() > 1);
      QCOMPARE(currentPage->isChecked(), initialSelection.size() == 1);
      if (initialSelection.size() > 1) {
        appliedPages.clear();
        buttons->button(QDialogButtonBox::Ok)->click();
        QCOMPARE(appliedPages, selected);
      }
    }
  }
}

void TestUxQt::testPageNumberRegionApplyAndProjectRoundTrip() {
  const QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QSize imageSize(1000, 1000);
  const ImageMetadata metadata(imageSize, Dpi(300, 300));
  std::vector<ImageInfo> images;
  for (int i = 0; i < 3; ++i) {
    images.emplace_back(ImageId(core::toFileSystemPath(directory.filePath(QStringLiteral("%1.png").arg(i)))), metadata,
                        1, false, false);
  }
  const auto pages = std::make_shared<ProjectPages>(images, Qt::LeftToRight);
  const PageSequence sequence = pages->toPageSequence(PAGE_VIEW);
  const PageId first = sequence.pageAt(0).id();
  const PageId second = sequence.pageAt(1).id();
  const PageId third = sequence.pageAt(2).id();
  const PageSelectionAccessor selection(std::make_shared<FixedPageSelectionProvider>(sequence));
  const auto filter = std::make_shared<page_number::Filter>(pages, selection);
  auto* widget = filter->optionsWidget();
  widget->preUpdateUI(first);
  auto* filteredCharacters = widget->findChild<QLineEdit*>(QStringLiteral("pageNumberFilteredCharacters"));
  auto* defaultFilteredCharacters
      = widget->findChild<QPushButton*>(QStringLiteral("pageNumberFilteredCharactersDefault"));
  QVERIFY(filteredCharacters);
  QVERIFY(defaultFilteredCharacters);
  QSignalSpy reloadSpy(widget, &FilterOptionsWidget::reloadRequested);
  const QString defaultCharacters = filter->settings()->filteredCharacters();
  filteredCharacters->setText(QStringLiteral("ab"));
  QCOMPARE(filter->settings()->filteredCharacters(), defaultCharacters);
  QVERIFY(QMetaObject::invokeMethod(filteredCharacters, "editingFinished"));
  QCOMPARE(filter->settings()->filteredCharacters(), QStringLiteral("ab"));
  QCOMPARE(reloadSpy.count(), 0);
  widget->preUpdateUI(second);
  QCOMPARE(filteredCharacters->text(), QStringLiteral("ab"));
  defaultFilteredCharacters->click();
  QCOMPARE(filter->settings()->filteredCharacters(), defaultCharacters);
  QCOMPARE(reloadSpy.count(), 0);
  widget->preUpdateUI(first);
  filteredCharacters->setText(QStringLiteral("-/"));
  QVERIFY(QMetaObject::invokeMethod(filteredCharacters, "editingFinished"));
  QCOMPARE(filter->settings()->filteredCharacters(), QStringLiteral("-/"));
  QTransform sourceTransform;
  sourceTransform.translate(25, 30);
  sourceTransform.rotate(-0.2);
  const QRectF bounds(0, 0, 1050, 1050);
  widget->setCurrentImageTransform(imageSize, sourceTransform, bounds);
  const QRectF desired(0.2, 0.1, 0.4, 0.08);
  widget->setRegionFromView(desired);
  auto* widthSpin = widget->findChild<QDoubleSpinBox*>(QStringLiteral("pageNumberRegionWidth"));
  QVERIFY(widthSpin);
  widthSpin->setValue(41.25);
  QVERIFY(qAbs(widget->region().width() - 0.4125) < 1e-12);
  widthSpin->setValue(40.0);
  filter->settings()->setOcrResult(first, QStringLiteral("41"), -1.0, QRectF(), QString(),
                                   filter->settings()->configurationRevision(),
                                   filter->settings()->regionRevision(first));
  filter->settings()->setOcrResult(second, QStringLiteral("42"), 20.0, QRectF(), QString(),
                                   filter->settings()->configurationRevision());
  widget->postUpdateUI();
  auto* validNumber = widget->findChild<QCheckBox*>(QStringLiteral("validPageNumber"));
  QVERIFY(validNumber);
  validNumber->setChecked(true);
  QVERIFY(filter->settings()->pageResult(first).confirmedNumber);
  QSignalSpy recognitionSpy(widget, &page_number::OptionsWidget::pageNumberRecognitionRequested);
  widget->recognizeCurrentPage();
  QCOMPARE(recognitionSpy.count(), 0);
  const QPolygonF sourceRegion = filter->settings()->regionPolygonForPage(first, sequence);
  const std::uint64_t sourceRevision = filter->settings()->regionRevision(first);
  QVERIFY(qAbs(widget->region().height() - desired.height()) < 1e-12);

  widget->show();
  auto* applyButton = widget->findChild<QPushButton*>(QStringLiteral("applyPageNumberRegion"));
  QVERIFY(applyButton);
  applyButton->click();
  auto* dialog = widget->findChild<QDialog*>(QStringLiteral("page_number__ApplyDialog"));
  QVERIFY(dialog);
  auto* allPages = dialog->findChild<QRadioButton*>(QStringLiteral("allPagesRB"));
  auto* buttons = dialog->findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"));
  auto* applyValid = dialog->findChild<QCheckBox*>(QStringLiteral("applyValidNumberCheckBox"));
  auto* applyRegion = dialog->findChild<QCheckBox*>(QStringLiteral("applyRegionCheckBox"));
  QVERIFY(allPages);
  QVERIFY(buttons);
  QVERIFY(applyValid);
  QVERIFY(applyRegion);
  applyValid->setChecked(true);
  applyRegion->setChecked(true);
  allPages->setChecked(true);
  bool skippedReported = false;
  QTimer::singleShot(0, [&] {
    if (auto* message = widget->findChild<QMessageBox*>()) {
      skippedReported = message->text().contains(QStringLiteral("1 page(s)"));
      message->accept();
    }
  });
  buttons->button(QDialogButtonBox::Ok)->click();

  QVERIFY(skippedReported);
  QVERIFY(filter->settings()->pageResult(second).confirmedNumber);
  QCOMPARE(filter->settings()->pageResult(second).recognizedNumber, QStringLiteral("42"));
  QVERIFY(!filter->settings()->pageResult(third).confirmedNumber);
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  validNumber->setChecked(false);
  applyButton->click();
  dialog = widget->findChild<QDialog*>(QStringLiteral("page_number__ApplyDialog"));
  QVERIFY(dialog);
  allPages = dialog->findChild<QRadioButton*>(QStringLiteral("allPagesRB"));
  buttons = dialog->findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"));
  applyValid = dialog->findChild<QCheckBox*>(QStringLiteral("applyValidNumberCheckBox"));
  applyRegion = dialog->findChild<QCheckBox*>(QStringLiteral("applyRegionCheckBox"));
  QVERIFY(allPages && buttons && applyValid && applyRegion);
  allPages->setChecked(true);
  applyValid->setChecked(true);
  applyRegion->setChecked(false);
  buttons->button(QDialogButtonBox::Ok)->click();
  QVERIFY(!filter->settings()->pageResult(second).confirmedNumber);
  QCOMPARE(filter->settings()->pageResult(second).recognizedNumber, QStringLiteral("42"));
  validNumber->setChecked(true);
  QVERIFY(filter->settings()->setNumberConfirmed(second, true));
  QVERIFY(filter->settings()->setManualNumber(third, QStringLiteral("A")));
  QVERIFY(filter->settings()->setNumberConfirmed(third, false));
  filter->settings()->setFilteredCharacters(QStringLiteral("-/#"));
  QCOMPARE(filter->settings()->regionRevision(first), sourceRevision);
  QCOMPARE(filter->settings()->regionPolygonForPage(first, sequence), sourceRegion);
  QVERIFY(filter->settings()->pageResult(first).processed);
  const auto pendingSecond = filter->settings()->pendingFilteredRegionForPage(second);
  QVERIFY(pendingSecond);
  QVERIFY(qAbs(pendingSecond->width() - desired.width()) < 1e-12);
  QVERIFY(qAbs(pendingSecond->height() - desired.height()) < 1e-12);
  QVERIFY(filter->settings()->pendingFilteredRegionForPage(third));

  QTransform targetTransform;
  targetTransform.translate(20, 40);
  targetTransform.rotate(-2.1875);
  const auto targetRegion = page_number::filteredToOriginalRegion(*pendingSecond, imageSize, targetTransform, bounds);
  QVERIFY(targetRegion);
  QVERIFY(filter->settings()->resolvePendingFilteredRegionForPage(second, *pendingSecond, *targetRegion));

  const OutputFileNameGenerator output(std::make_shared<FileNameDisambiguator>(),
                                       core::toFileSystemPath(directory.path()), Qt::LeftToRight);
  const ProjectWriter writer(pages, SelectedPage(), output);
  const QString path = directory.filePath(QStringLiteral("project.ScanTailor"));
  QString error;
  QVERIFY2(writer.write(core::toFileSystemPath(path), {filter}, &error), qPrintable(error));
  QFile file(path);
  QVERIFY(file.open(QIODevice::ReadOnly));
  QDomDocument document;
  QVERIFY(document.setContent(&file));
  const ProjectReader reader(document, core::toFileSystemPath(path));
  QVERIFY(reader.success());
  const auto restored = std::make_shared<page_number::Filter>(reader.pages(), PageSelectionAccessor(nullptr));
  reader.readFilterSettings({restored});
  const PageSequence restoredPages = reader.pages()->toPageSequence(PAGE_VIEW);
  const PageId restoredFirst = restoredPages.pageAt(0).id();
  const PageId restoredSecond = restoredPages.pageAt(1).id();
  const PageId restoredThird = restoredPages.pageAt(2).id();
  QCOMPARE(restored->settings()->filteredCharacters(), QStringLiteral("-/#"));
  QVERIFY(restored->settings()->pageResult(restoredFirst).confirmedNumber);
  QVERIFY(!restored->settings()->pageResult(restoredFirst).processed);
  QVERIFY(restored->settings()->pageResult(restoredSecond).confirmedNumber);
  QCOMPARE(restored->settings()->pageResult(restoredSecond).recognizedNumber, QStringLiteral("42"));
  QVERIFY(!restored->settings()->pageResult(restoredSecond).processed);
  QCOMPARE(restored->settings()->pageResult(restoredThird).manualNumber, QStringLiteral("A"));
  QVERIFY(!restored->settings()->pageResult(restoredThird).confirmedNumber);
  const QPolygonF restoredRegion = restored->settings()->regionPolygonForPage(restoredSecond, restoredPages);
  const auto displayed = page_number::originalToFilteredRegion(restoredRegion, imageSize, targetTransform, bounds);
  QVERIFY(displayed);
  QVERIFY(qAbs(displayed->width() - desired.width()) < 1e-12);
  QVERIFY(qAbs(displayed->height() - desired.height()) < 1e-12);
  const auto restoredPending = restored->settings()->pendingFilteredRegionForPage(restoredThird);
  QVERIFY(restoredPending);
  QTransform thirdTransform;
  thirdTransform.translate(25, 30);
  thirdTransform.rotate(1.4375);
  const auto thirdRegion = page_number::filteredToOriginalRegion(*restoredPending, imageSize, thirdTransform, bounds);
  QVERIFY(thirdRegion);
  QVERIFY(restored->settings()->resolvePendingFilteredRegionForPage(restoredThird, *restoredPending, *thirdRegion));
  const auto thirdDisplayed = page_number::originalToFilteredRegion(
      restored->settings()->regionPolygonForPage(restoredThird, restoredPages), imageSize, thirdTransform, bounds);
  QVERIFY(thirdDisplayed);
  QVERIFY(qAbs(thirdDisplayed->height() - desired.height()) < 1e-12);
  const QPolygonF restoredSource = restored->settings()->regionPolygonForPage(restoredFirst, restoredPages);
  QTransform shiftedTransform = sourceTransform;
  shiftedTransform *= QTransform::fromTranslate(20, 10);
  const auto shifted = page_number::originalToFilteredRegion(restoredSource, imageSize, shiftedTransform, bounds);
  QVERIFY(shifted);
  QVERIFY(qAbs(shifted->x() - desired.x() - 20.0 / bounds.width()) < 1e-12);
  QVERIFY(qAbs(shifted->y() - desired.y() - 10.0 / bounds.height()) < 1e-12);

  QDomDocument legacyDocument = document.cloneNode(true).toDocument();
  const QString firstId = legacyDocument.documentElement()
                              .firstChildElement(QStringLiteral("pages"))
                              .firstChildElement(QStringLiteral("page"))
                              .attribute(QStringLiteral("id"));
  QDomElement regionFilter = legacyDocument.documentElement()
                                 .firstChildElement(QStringLiteral("filters"))
                                 .firstChildElement(QStringLiteral("page-number-check"));
  regionFilter.setAttribute(QStringLiteral("ocr-engine"), QStringLiteral("tesseract"));
  regionFilter.setAttribute(QStringLiteral("ollama-model"), QStringLiteral("qwen3-vl:2b"));
  for (QDomElement page = regionFilter.firstChildElement(QStringLiteral("page")); !page.isNull();
       page = page.nextSiblingElement(QStringLiteral("page"))) {
    if (page.attribute(QStringLiteral("recognized")) == QStringLiteral("41")) {
      page.setAttribute(QStringLiteral("processed"), QStringLiteral("1"));
    } else if (page.attribute(QStringLiteral("recognized")) == QStringLiteral("42")) {
      page.setAttribute(QStringLiteral("processed"), QStringLiteral("1"));
      page.setAttribute(QStringLiteral("confirmed-number"), QStringLiteral("0"));
    }
    if (page.attribute(QStringLiteral("manual")) == QStringLiteral("A")) {
      page.removeAttribute(QStringLiteral("confirmed-number"));
    }
    if (page.attribute(QStringLiteral("id")) == firstId) {
      QDomElement region = page.firstChildElement(QStringLiteral("region"));
      while (!region.firstChildElement(QStringLiteral("point")).isNull()) {
        region.removeChild(region.firstChildElement(QStringLiteral("point")));
      }
    }
  }
  const ProjectReader legacyReader(legacyDocument, core::toFileSystemPath(path));
  QVERIFY(legacyReader.success());
  const auto legacyFilter = std::make_shared<page_number::Filter>(legacyReader.pages(), PageSelectionAccessor(nullptr));
  legacyReader.readFilterSettings({legacyFilter});
  const PageSequence legacyPages = legacyReader.pages()->toPageSequence(PAGE_VIEW);
  QVERIFY(legacyFilter->settings()->pageResult(legacyPages.pageAt(2).id()).confirmedNumber);
  const page_number::PageResult legacyConfirmed = legacyFilter->settings()->pageResult(legacyPages.pageAt(0).id());
  QVERIFY(legacyConfirmed.confirmedNumber);
  QCOMPARE(legacyConfirmed.recognizedNumber, QStringLiteral("41"));
  const page_number::PageResult legacyStale = legacyFilter->settings()->pageResult(legacyPages.pageAt(1).id());
  QVERIFY(!legacyStale.processed);
  QVERIFY(!legacyStale.confirmedNumber);
  QCOMPARE(legacyStale.recognizedNumber, QStringLiteral("42"));
  const QRectF legacyRegion = legacyFilter->settings()->regionForPage(legacyPages.pageAt(0).id(), legacyPages);
  QVERIFY(qAbs(legacyRegion.width() - sourceRegion.boundingRect().width()) < 1e-11);
  QVERIFY(qAbs(legacyRegion.height() - sourceRegion.boundingRect().height()) < 1e-11);

  QDomDocument mismatchedModelDocument = legacyDocument.cloneNode(true).toDocument();
  QDomElement mismatchedModelFilter = mismatchedModelDocument.documentElement()
                                          .firstChildElement(QStringLiteral("filters"))
                                          .firstChildElement(QStringLiteral("page-number-check"));
  mismatchedModelFilter.setAttribute(QStringLiteral("ocr-engine"), QStringLiteral("ollama"));
  mismatchedModelFilter.setAttribute(QStringLiteral("ollama-model"), QStringLiteral("old-model:tag"));
  const ProjectReader mismatchedModelReader(mismatchedModelDocument, core::toFileSystemPath(path));
  QVERIFY(mismatchedModelReader.success());
  const auto mismatchedModelFilterInstance
      = std::make_shared<page_number::Filter>(mismatchedModelReader.pages(), PageSelectionAccessor(nullptr));
  mismatchedModelReader.readFilterSettings({mismatchedModelFilterInstance});
  const PageSequence mismatchedPages = mismatchedModelReader.pages()->toPageSequence(PAGE_VIEW);
  QVERIFY(!mismatchedModelFilterInstance->settings()->pageResult(mismatchedPages.pageAt(1).id()).processed);
  QVERIFY(mismatchedModelFilterInstance->settings()->pageResult(mismatchedPages.pageAt(0).id()).confirmedNumber);
}

void TestUxQt::testPageNumberRegionSaveDialogCanSaveCurrentPageWithoutOcr() {
  auto settings = std::make_shared<page_number::Settings>();
  auto pages = std::make_shared<ProjectPages>();
  const QTemporaryDir projectDirectory;
  QVERIFY(projectDirectory.isValid());
  const QString outputDirectory = QDir(projectDirectory.path()).filePath(QStringLiteral("out"));
  const PageSelectionAccessor pageSelectionAccessor(std::make_shared<EmptyPageSelectionProvider>());
  const PageId pageId(ImageId(std::filesystem::path("region-export.tif")));
  QVERIFY(settings->setRegionForPage(pageId, QRectF(0.25, 0.25, 0.5, 0.5)));

  page_number::OptionsWidget widget(settings, pages, pageSelectionAccessor);
  widget.setOutputDirectory(outputDirectory, projectDirectory.path());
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
  auto* applyButton = widget.findChild<QPushButton*>(QStringLiteral("applyPageNumberRegion"));
  auto* regionGroup = widget.findChild<CollapsibleGroupBox*>(QStringLiteral("pageNumberSearchRegionGroup"));
  auto* verificationGroup = widget.findChild<CollapsibleGroupBox*>(QStringLiteral("pageNumberVerificationGroup"));
  QVERIFY(regionGroup);
  QVERIFY(verificationGroup);
  QVERIFY(saveButton);
  QVERIFY(applyButton);
  QVERIFY(saveButton->parentWidget() == regionGroup);
  QVERIFY(saveButton->isEnabled());
  QCOMPARE(saveButton->text(), QStringLiteral("Save region..."));
  const QString expectedOutputDirectory = QDir::toNativeSeparators(QStringLiteral("out/num_reg"));
  const QString expectedOutputDescription
      = QStringLiteral("Output folder (relative to project): %1").arg(expectedOutputDirectory);
  QVERIFY(saveButton->toolTip().contains(expectedOutputDescription));
  const QString rootOutputDirectoryPath = QDir(QDir::rootPath()).filePath(QStringLiteral("num_reg"));
  const QString rootOutputDirectory = QDir::toNativeSeparators(rootOutputDirectoryPath);
  const QString deepProjectDirectory
      = QDir(projectDirectory.path()).filePath(QStringLiteral("a/very/long/project/directory/for/testing"));
  const QString rootRelativePath = QDir(deepProjectDirectory).relativeFilePath(rootOutputDirectoryPath);
  QVERIFY(rootRelativePath.size() >= rootOutputDirectory.size());
  widget.setOutputDirectory(QDir::rootPath(), deepProjectDirectory);
  QCOMPARE(saveButton->toolTip(), QStringLiteral("Save page-number region images without running OCR.\n"
                                                 "Output folder: %1")
                                      .arg(rootOutputDirectory));
  widget.setOutputDirectory(outputDirectory, projectDirectory.path());
  regionGroup->setCollapsed(false);
  widget.resize(420, 800);
  widget.show();
  QApplication::processEvents();
  QCOMPARE(saveButton->geometry().center().y(), applyButton->geometry().center().y());
  saveButton->click();

  auto* dialog = widget.findChild<QDialog*>(QStringLiteral("savePageNumberRegionsDialog"));
  QVERIFY(dialog);
  auto* outputDirectoryLabel = dialog->findChild<QLabel*>(QStringLiteral("outputDirectoryLabel"));
  QVERIFY(outputDirectoryLabel);
  QCOMPARE(outputDirectoryLabel->text(), expectedOutputDescription);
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
  const QPalette originalPalette = QApplication::palette();
  QPalette darkPalette = originalPalette;
  darkPalette.setColor(QPalette::Window, QColor(QStringLiteral("#535353")));
  darkPalette.setColor(QPalette::Link, QColor(QStringLiteral("#AECBFA")));
  QApplication::setPalette(darkPalette);
  QCOMPARE(QApplication::palette().color(QPalette::Link), QColor(QStringLiteral("#AECBFA")));
  struct RestorePalette {
    QPalette palette;
    ~RestorePalette() { QApplication::setPalette(palette); }
  } restore{originalPalette};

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
  settings->setOcrResult(pageIds[0], QStringLiteral("1"), 90.0, QRectF(0.1, 0.1, 0.1, 0.1), QString(),
                         configurationRevision);
  settings->setOcrResult(pageIds[1], QStringLiteral("4"), 90.0, QRectF(0.1, 0.7, 0.1, 0.1), QString(),
                         configurationRevision);
  settings->setOcrResult(pageIds[2], QStringLiteral("5"), 90.0, QRectF(0.1, 0.1, 0.1, 0.1), QString(),
                         configurationRevision);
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
  QVERIFY(text.startsWith(QStringLiteral("<table")));
  QVERIFY(text.contains(QStringLiteral("<th align=\"left\">Category</th>")));
  QVERIFY(text.contains(QStringLiteral("<th align=\"right\">Count</th>")));
  QVERIFY(text.contains(QStringLiteral("href=\"missing\"")));
  QVERIFY(text.contains(QStringLiteral("Missing pages")));
  QVERIFY(text.contains(QStringLiteral("Recognized")));
  QVERIFY(text.contains(QStringLiteral("Manual")));
  QVERIFY(text.contains(QStringLiteral("Unknown")));
  QVERIFY(text.contains(QStringLiteral("Errors")));
  QVERIFY(text.contains(QStringLiteral("Warnings")));
  QVERIFY(text.contains(QStringLiteral("style=\"color:#aecbfa;\"")));
  QVERIFY(statistics->toolTip().contains(QStringLiteral("Missing pages (estimated from numbering gaps): 2")));
  QVERIFY(statistics->toolTip().contains(QStringLiteral("OCR recognized: 2")));

  std::vector<PageId> navigatedPages;
  connect(&widget, &FilterOptionsWidget::goToPage, &widget,
          [&navigatedPages](const PageId& page) { navigatedPages.push_back(page); });
  const auto openCategory = [&](const char* category) {
    QMetaObject::invokeMethod(statistics, "linkActivated", Qt::DirectConnection,
                              Q_ARG(QString, QString::fromLatin1(category)));
    return widget.findChild<QMenu*>(QStringLiteral("pageNumberStatisticsPages"));
  };
  widget.show();
  statisticsGroup->setCollapsed(false);

  QMenu* menu = openCategory("recognized");
  QVERIFY(menu);
  QCOMPARE(menu->actions().size(), 2);
  QVERIFY(menu->actions().at(0)->text().contains(QStringLiteral("page-number-statistics-0.tif")));
  QVERIFY(menu->actions().at(1)->text().contains(QStringLiteral("page-number-statistics-1.tif")));
  delete menu;

  menu = openCategory("manual");
  QVERIFY(menu);
  QCOMPARE(menu->actions().size(), 1);
  QVERIFY(menu->actions().front()->text().contains(QStringLiteral("page-number-statistics-2.tif")));
  delete menu;

  menu = openCategory("errors");
  QVERIFY(menu);
  QCOMPARE(menu->actions().size(), 1);
  QVERIFY(menu->actions().front()->text().contains(QStringLiteral("page-number-statistics-4.tif")));
  menu->actions().front()->trigger();
  QCOMPARE(navigatedPages.size(), std::size_t(1));
  QVERIFY(navigatedPages.back() == pageIds[4]);
  delete menu;

  menu = openCategory("warnings");
  QVERIFY(menu);
  QCOMPARE(menu->actions().size(), 3);
  QVERIFY(menu->actions().at(0)->text().contains(QStringLiteral("page-number-statistics-1.tif")));
  QVERIFY(menu->actions().at(1)->text().contains(QStringLiteral("page-number-statistics-3.tif")));
  QVERIFY(menu->actions().at(2)->text().contains(QStringLiteral("page-number-statistics-4.tif")));
  delete menu;

  widget.preUpdateUI(pageIds[1]);
  auto* warningMessage = widget.findChild<QLabel*>(QStringLiteral("pageNumberWarningMessage"));
  QVERIFY(warningMessage);
  QVERIFY(warningMessage->text().contains(QStringLiteral("Sequence gap")));
  QVERIFY(warningMessage->text().contains(QStringLiteral("Baseline differs")));

  menu = openCategory("missing");
  QVERIFY(menu);
  QCOMPARE(menu->actions().size(), 1);
  QVERIFY(menu->actions().front()->text().contains(QStringLiteral("page-number-statistics-1.tif")));
  QVERIFY(menu->actions().front()->text().contains(QStringLiteral("2 missing before")));
  menu->actions().front()->trigger();
  QCOMPARE(navigatedPages.size(), std::size_t(2));
  QVERIFY(navigatedPages.back() == pageIds[1]);
  delete menu;

  QVERIFY(settings->setRegionForPage(pageIds[4], QRectF(0.1, 0.1, 0.5, 0.5)));
  widget.postUpdateUI();
  QVERIFY(statistics->text().contains(QStringLiteral("<td>Errors</td><td align=\"right\">0</td>")));
  QVERIFY(!statistics->text().contains(QStringLiteral("href=\"errors\"")));
  QVERIFY(statistics->text().contains(QStringLiteral("<td><a href=\"unknown\"")));
  menu = openCategory("unknown");
  QVERIFY(menu);
  QCOMPARE(menu->actions().size(), 2);
  QVERIFY(menu->actions().at(1)->text().contains(QStringLiteral("page-number-statistics-4.tif")));
  delete menu;
}

void TestUxQt::testPageNumberStatisticsDistinguishPages() {
  const ImageMetadata metadata(QSize(100, 100), Dpi(300, 300));
  const std::vector<ImageInfo> images{
      ImageInfo(ImageId(std::filesystem::path("first/shared.tif"), 2), metadata, 2, false, false),
      ImageInfo(ImageId(std::filesystem::path("second/shared.tif")), metadata, 1, false, false)};
  auto pages = std::make_shared<ProjectPages>(images, Qt::LeftToRight);
  const PageSequence pageSequence = pages->toPageSequence(PAGE_VIEW);
  QCOMPARE(pageSequence.numPages(), std::size_t(3));
  auto settings = std::make_shared<page_number::Settings>();
  const auto revision = settings->configurationRevision();
  for (const PageInfo& page : pageSequence) {
    settings->setOcrResult(page.id(), QString(), -1.0, QRectF(), QStringLiteral("OCR failed"), revision);
  }

  const PageSelectionAccessor pageSelectionAccessor(nullptr);
  page_number::OptionsWidget widget(settings, pages, pageSelectionAccessor);
  widget.preUpdateUI(pageSequence.pageAt(0).id());
  auto* statistics = widget.findChild<QLabel*>(QStringLiteral("pageNumberStatistics"));
  QVERIFY(statistics);
  PageId navigatedPage;
  connect(&widget, &FilterOptionsWidget::goToPage, &widget,
          [&navigatedPage](const PageId& page) { navigatedPage = page; });
  QMetaObject::invokeMethod(statistics, "linkActivated", Qt::DirectConnection,
                            Q_ARG(QString, QStringLiteral("errors")));
  auto* menu = widget.findChild<QMenu*>(QStringLiteral("pageNumberStatisticsPages"));
  QVERIFY(menu);
  QCOMPARE(menu->actions().size(), 3);
  QVERIFY(menu->actions().at(0)->text().contains(QStringLiteral("1. shared.tif (page 2) [left]")));
  QVERIFY(menu->actions().at(1)->text().contains(QStringLiteral("2. shared.tif (page 2) [right]")));
  QVERIFY(menu->actions().at(2)->text().contains(QStringLiteral("3. shared.tif")));
  QVERIFY(menu->actions().at(0)->toolTip().contains(QStringLiteral("first/shared.tif")));
  QVERIFY(menu->actions().at(2)->toolTip().contains(QStringLiteral("second/shared.tif")));
  menu->actions().at(1)->trigger();
  QVERIFY(navigatedPage == pageSequence.pageAt(1).id());
}
