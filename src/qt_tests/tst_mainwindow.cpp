// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "tst_mainwindow.h"
#include "FixDpiDialog.h"
#include "MainWindow.h"
#include "core/PathUtils.h"

#include <ApplicationSettings.h>
#include <BasicImageView.h>
#include <CollapsibleGroupBox.h>
#include <FilterOptionsWidget.h>
#include <ImageInfo.h>
#include <ImageTransformation.h>
#include <Margins.h>
#include <PageSelectionAccessor.h>
#include <PageSequence.h>
#include <ProcessingIndicationWidget.h>
#include <ProcessingTaskQueue.h>
#include <ProjectPages.h>
#include <StageSequence.h>
#include <TiffReader.h>
#include <TiffWriter.h>
#include <Units.h>
#include <UnitsProvider.h>
#include <WorkerThreadPool.h>
#include <core/SettingsStore.h>
#include <filters/document_ocr/Editor.h>
#include <filters/document_ocr/Engine.h>
#include <filters/document_ocr/OcrStore.h>
#include <filters/output/DewarpingView.h>
#include <filters/page_layout/Alignment.h>
#include <filters/page_layout/ImageView.h>
#include <filters/page_layout/Params.h>
#include <filters/page_number/OptionsWidget.h>
#include <filters/page_number/Settings.h>
#include <filters/select_content/CacheDrivenTask.h>
#include <filters/select_content/Dependencies.h>
#include <filters/select_content/Settings.h>

#include "RelinkablePathVisualization.h"
#include "RelinkingDialog.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDomDocument>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHelpEvent>
#include <QImage>
#include <QImageWriter>
#include <QItemSelectionModel>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollBar>
#include <QSemaphore>
#include <QSignalSpy>
#include <QStackedLayout>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFormat>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QTreeWidget>
#include <QWheelEvent>
#include <QWidget>
#include <QtTest/QtTest>
#include <atomic>
#include <functional>
#include <optional>
#include <stdexcept>

#include "CompositeCacheDrivenTask.h"
#include "ContentBoxPropagator.h"

namespace {
class SelectContentCache : public CompositeCacheDrivenTask {
 public:
  SelectContentCache(std::shared_ptr<select_content::Settings> settings, const ImageTransformation& xform)
      : m_task(std::move(settings), nullptr), m_xform(xform) {}

  void process(const PageInfo& pageInfo, AbstractFilterDataCollector* collector) override {
    m_task.process(pageInfo, collector, m_xform);
  }

 private:
  select_content::CacheDrivenTask m_task;
  ImageTransformation m_xform;
};

class BlockingTask : public BackgroundTask {
 public:
  BlockingTask(QSemaphore& started, QSemaphore& release, std::function<void()> update)
      : BackgroundTask(BATCH), m_started(started), m_release(release), m_update(std::move(update)) {}

  FilterResultPtr operator()() override {
    m_update();
    m_started.release();
    if (!m_release.tryAcquire(1, 10000)) {
      throw std::runtime_error("test worker timed out");
    }
    throwIfCancelled();
    return nullptr;
  }

  FilterResultPtr exceptionResult(const QString&) override { return nullptr; }

 private:
  QSemaphore& m_started;
  QSemaphore& m_release;
  std::function<void()> m_update;
};

class SuccessfulBatchResult : public FilterResult {
 public:
  void updateUI(FilterUiInterface*) override {}

  std::shared_ptr<AbstractFilter> filter() override { return nullptr; }
};

class SuccessfulBatchTask : public BackgroundTask {
 public:
  explicit SuccessfulBatchTask(std::atomic_int& completed) : BackgroundTask(BATCH), m_completed(completed) {}

  FilterResultPtr operator()() override {
    ++m_completed;
    return std::make_shared<SuccessfulBatchResult>();
  }

  FilterResultPtr exceptionResult(const QString&) override { return std::make_shared<SuccessfulBatchResult>(); }

 private:
  std::atomic_int& m_completed;
};

class AutoSaveSetting {
 public:
  AutoSaveSetting() : m_original(ApplicationSettings::getInstance().isAutoSaveProjectEnabled()) {
    ApplicationSettings::getInstance().setAutoSaveProjectEnabled(true);
  }

  ~AutoSaveSetting() { ApplicationSettings::getInstance().setAutoSaveProjectEnabled(m_original); }

 private:
  bool m_original;
};

class ByteArraySettingRestore {
 public:
  ByteArraySettingRestore(SettingsStore& settings, QString key)
      : m_settings(settings),
        m_key(std::move(key)),
        m_hadValue(settings.contains(m_key)),
        m_originalValue(settings.byteArrayValue(m_key)) {}

  ~ByteArraySettingRestore() {
    if (m_hadValue) {
      m_settings.setValue(m_key, m_originalValue);
    } else {
      m_settings.remove(m_key);
    }
  }

 private:
  SettingsStore& m_settings;
  QString m_key;
  bool m_hadValue;
  QByteArray m_originalValue;
};
}  // namespace

void TestMainWindowAsync::cancelledBatchDefersSaveAndKeepsLatestFilter() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString imagePath = directory.filePath("page.png");
  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  QVERIFY(image.save(imagePath));
  const ImageId imageId(core::toFileSystemPath(imagePath), 0);
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false)},
      Qt::LeftToRight);
  const QString projectPath = directory.filePath("project.ScanTailor");
  QSemaphore started;
  QSemaphore release;
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()), core::toFileSystemPath(projectPath));
  QTRY_VERIFY(window.m_workerThreadPool->isIdle());

  const int margins = window.m_stages->selectContentFilterIdx() + 1;
  const int output = window.m_stages->outputFilterIdx();
  window.filterList->selectRow(margins);
  QTRY_VERIFY(!window.m_waitingForCancelledTasks);
  QTRY_VERIFY(window.m_workerThreadPool->isIdle());

  const PageInfo page = pages->toPageSequence(PAGE_VIEW).pageAt(0);
  const ImageTransformation xform(QRectF(0, 0, 100, 120), Dpi(300, 300));
  const QRectF pageRect(0, 0, 100, 120);
  const QRectF oldContent(10, 10, 80, 100);
  const QRectF newContent(15, 15, 70, 90);
  const select_content::Dependencies deps(xform.resultingPreCropArea(), MODE_MANUAL, MODE_MANUAL, false);
  const auto contentSettings = std::make_shared<select_content::Settings>();
  const select_content::Params updated(newContent, QSizeF(10, 10), pageRect, deps, MODE_MANUAL, MODE_MANUAL, false);
  window.m_stages->pageLayoutFilter()->setContentBox(page.id(), xform, pageRect, oldContent);
  const auto cache = std::make_shared<SelectContentCache>(contentSettings, xform);
  window.m_contentBoxPropagator = std::make_unique<ContentBoxPropagator>(window.m_stages->pageLayoutFilter(), cache);

  const auto task = std::make_shared<BlockingTask>(
      started, release, [contentSettings, page, updated]() { contentSettings->setPageParams(page.id(), updated); });
  window.m_batchQueue = std::make_unique<ProcessingTaskQueue>();
  window.m_batchQueue->addProcessingTask(page, task);
  QCOMPARE(window.m_batchQueue->takeForProcessing(), task);
  window.m_workerThreadPool->submitTask(task);
  QTRY_VERIFY(started.available() == 1);
  window.stopBatchProcessing();
  QVERIFY(window.m_waitingForCancelledTasks);

  window.filterList->selectRow(output);
  window.filterList->selectRow(margins);
  window.filterList->selectRow(output);
  QCOMPARE(window.m_pendingFilter, output);
  window.saveProjectTriggered();
  QVERIFY(!QFileInfo::exists(projectPath));
  bool responsive = false;
  QTimer::singleShot(0, [&responsive]() { responsive = true; });
  QTRY_VERIFY(responsive);
  QVERIFY(window.m_waitingForCancelledTasks);

  release.release();
  QTRY_VERIFY(!window.m_waitingForCancelledTasks);
  QCOMPARE(window.m_curFilter, output);
  QVERIFY(QFileInfo::exists(projectPath));
  QFile file(projectPath);
  QVERIFY(file.open(QIODevice::ReadOnly));
  QDomDocument document;
  QVERIFY(document.setContent(&file));
  const QDomElement savedPage = document.elementsByTagName("page-layout").at(0).toElement().firstChildElement("page");
  QVERIFY(!savedPage.isNull());
  const page_layout::Params saved(savedPage.firstChildElement("params"));
  QCOMPARE(saved.contentRect(), newContent);
}

void TestMainWindowAsync::cancelledBatchReplenishesWorkersAfterPageRemoval() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  std::vector<ImageInfo> imageInfos;
  for (int i = 0; i < 2; ++i) {
    const QString imagePath = directory.filePath(QStringLiteral("page-%1.png").arg(i));
    QImage image(100, 120, QImage::Format_RGB32);
    image.fill(Qt::white);
    QVERIFY(image.save(imagePath));
    imageInfos.emplace_back(ImageId(core::toFileSystemPath(imagePath), 0), ImageMetadata(image.size(), Dpi(300, 300)),
                            1, false, false);
  }

  const auto pages = std::make_shared<ProjectPages>(std::move(imageInfos), Qt::LeftToRight);
  QSemaphore started;
  QSemaphore release;
  std::atomic_int completed = 0;
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()),
                            core::toFileSystemPath(directory.filePath("project.ScanTailor")));
  QTRY_VERIFY(window.m_workerThreadPool->isIdle());

  const PageSequence sequence(pages->toPageSequence(PAGE_VIEW));
  const PageInfo firstPage = sequence.pageAt(0);
  const PageInfo secondPage = sequence.pageAt(1);
  const auto cancelledTask = std::make_shared<BlockingTask>(started, release, []() {});
  const auto queuedTask = std::make_shared<SuccessfulBatchTask>(completed);
  window.m_batchQueue = std::make_unique<ProcessingTaskQueue>();
  window.m_batchQueue->addProcessingTask(firstPage, cancelledTask);
  window.m_batchQueue->addProcessingTask(secondPage, queuedTask);
  QCOMPARE(window.m_batchQueue->takeForProcessing(), cancelledTask);
  window.m_workerThreadPool->submitTask(cancelledTask);
  QTRY_VERIFY(started.available() == 1);

  window.removeFromProject({firstPage.id()});
  release.release();

  QTRY_COMPARE(completed.load(), 1);
  QTRY_VERIFY(!window.isBatchProcessingInProgress());
  QVERIFY(window.m_workerThreadPool->isIdle());
}

void TestMainWindowAsync::cancelledBatchStopsWhenAllPagesAreRemoved() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString imagePath = directory.filePath("page.png");
  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  QVERIFY(image.save(imagePath));
  const ImageId imageId(core::toFileSystemPath(imagePath), 0);
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false)},
      Qt::LeftToRight);
  QSemaphore started;
  QSemaphore release;
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()),
                            core::toFileSystemPath(directory.filePath("project.ScanTailor")));
  QTRY_VERIFY(window.m_workerThreadPool->isIdle());

  const PageInfo page = pages->toPageSequence(PAGE_VIEW).pageAt(0);
  const auto task = std::make_shared<BlockingTask>(started, release, []() {});
  window.m_batchQueue = std::make_unique<ProcessingTaskQueue>();
  window.m_batchQueue->addProcessingTask(page, task);
  QCOMPARE(window.m_batchQueue->takeForProcessing(), task);
  window.m_workerThreadPool->submitTask(task);
  QTRY_VERIFY(started.available() == 1);

  window.removeFromProject({page.id()});
  QVERIFY(window.isBatchProcessingInProgress());
  release.release();

  QTRY_VERIFY(!window.isBatchProcessingInProgress());
  QVERIFY(window.m_workerThreadPool->isIdle());
}

void TestMainWindowAsync::deferredSavesPreserveOrder_data() {
  QTest::addColumn<bool>("saveFirst");
  QTest::addColumn<bool>("cancelSaveAs");
  QTest::addColumn<bool>("saveDuringDialog");
  QTest::newRow("save-as-then-save") << false << false << false;
  QTest::newRow("cancel-save-as-then-save") << false << true << false;
  QTest::newRow("save-then-save-as") << true << false << false;
  QTest::newRow("save-during-save-as-dialog") << false << false << true;
}

void TestMainWindowAsync::deferredSavesPreserveOrder() {
  QFETCH(bool, saveFirst);
  QFETCH(bool, cancelSaveAs);
  QFETCH(bool, saveDuringDialog);

  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString imagePath = directory.filePath("page.png");
  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  QVERIFY(image.save(imagePath));
  const ImageId imageId(core::toFileSystemPath(imagePath), 0);
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false)},
      Qt::LeftToRight);
  const QString originalPath = directory.filePath("original.ScanTailor");
  const QString copyPath = directory.filePath("copy.ScanTailor");
  const QFileInfo copyFileInfo(copyPath);
  QSemaphore started;
  QSemaphore release;
  AutoSaveSetting autoSaveSetting;
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()), core::toFileSystemPath(originalPath));
  QTRY_VERIFY(window.m_workerThreadPool->isIdle());
  QVERIFY(window.saveProjectInteractive());

  QFile original(originalPath);
  QVERIFY(original.open(QIODevice::Append));
  QCOMPARE(original.write("\n<!-- original marker -->\n"), qint64(26));
  original.close();
  QVERIFY(original.open(QIODevice::ReadOnly));
  const QByteArray originalContents = original.readAll();
  original.close();

  const auto task = std::make_shared<BlockingTask>(started, release, []() {});
  window.m_batchQueue = std::make_unique<ProcessingTaskQueue>();
  window.m_batchQueue->addProcessingTask(pages->toPageSequence(PAGE_VIEW).pageAt(0), task);
  QCOMPARE(window.m_batchQueue->takeForProcessing(), task);
  window.m_workerThreadPool->submitTask(task);
  QTRY_VERIFY(started.available() == 1);
  window.stopBatchProcessing();
  QVERIFY(window.m_waitingForCancelledTasks);

  window.autoSaveProject();
  if (saveFirst) {
    window.saveProjectTriggered();
  }
  window.saveProjectAsTriggered();
  window.autoSaveProject();
  if (!saveFirst && !saveDuringDialog) {
    window.saveProjectTriggered();
  }

  bool dialogSeen = false;
  QTimer dialogTimer;
  connect(&dialogTimer, &QTimer::timeout, &window, [&]() {
    auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
    if (!dialog) {
      return;
    }
    if (!dialogSeen) {
      dialogSeen = true;
      connect(dialog, &QDialog::finished, &dialogTimer, &QTimer::stop);
      dialog->setDirectory(copyFileInfo.absolutePath());
      if (saveDuringDialog) {
        window.saveProjectTriggered();
      }
      if (cancelSaveAs) {
        dialog->reject();
        return;
      }
    }
    auto* fileNameEdit = dialog->findChild<QLineEdit*>(QStringLiteral("fileNameEdit"));
    if (!fileNameEdit) {
      return;
    }
    fileNameEdit->setText(copyFileInfo.fileName());
    if (dialog->selectedFiles().contains(copyFileInfo.absoluteFilePath())) {
      QMetaObject::invokeMethod(dialog, "accept", Qt::QueuedConnection);
    }
  });
  dialogTimer.start(10);
  QTimer::singleShot(5000, &window, []() {
    if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
      dialog->reject();
    }
  });
  release.release();
  QTRY_VERIFY(!window.m_waitingForCancelledTasks);
  QVERIFY(dialogSeen);
  QCOMPARE(QFileInfo::exists(copyPath), !cancelSaveAs);
  QVERIFY(original.open(QIODevice::ReadOnly));
  QCOMPARE(original.readAll() == originalContents, !saveFirst && !cancelSaveAs);
}

void TestMainWindowAsync::sourceImageLocationDetection() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  const QString projectDirectory = directory.filePath("project");
  const QString nestedDirectory = QDir(projectDirectory).filePath("images/nested");
  const QString siblingDirectory = directory.filePath("project-copy");
  QVERIFY(QDir().mkpath(nestedDirectory));
  QVERIFY(QDir().mkpath(siblingDirectory));

  const QString nestedImage = QDir(nestedDirectory).filePath("page.png");
  const QString siblingImage = QDir(siblingDirectory).filePath("page.png");
  for (const QString& path : {nestedImage, siblingImage}) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
  }

  QVERIFY(MainWindow::isPathWithinDirectory(nestedImage, projectDirectory));
  QVERIFY(MainWindow::isPathWithinDirectory(QDir(projectDirectory).filePath("missing.png"), projectDirectory));
  QVERIFY(!MainWindow::isPathWithinDirectory(siblingImage, projectDirectory));

  const QString commonRoot = RelinkingModel::findCommonImageRoot({nestedImage, siblingImage});
  QCOMPARE(commonRoot, QDir::cleanPath(directory.path()));
  QVERIFY(MainWindow::isPathWithinDirectory(QDir(commonRoot).filePath("out"), commonRoot));
  QVERIFY(!MainWindow::isPathWithinDirectory(QDir(directory.path()).absoluteFilePath("../outside/out"), commonRoot));
}

void TestMainWindowAsync::relinkingDialogShowsInitialPath() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  RelinkingDialog dialog(core::toFileSystemPath(directory.filePath("project.ScanTailor")));
  const QString imagePath = directory.filePath("input/page.png");
  dialog.pathCollector()(RelinkablePath(core::toFileSystemPath(imagePath), RelinkablePath::File));
  dialog.selectFirstPath();
  dialog.show();

  auto* pathVisualization = dialog.findChild<RelinkablePathVisualization*>("pathVisualization");
  QVERIFY(pathVisualization);
  QTRY_VERIFY(pathVisualization->isVisible());
  const QList<QPushButton*> pathButtons = pathVisualization->findChildren<QPushButton*>();
  QVERIFY(!pathButtons.isEmpty());
  QCOMPARE(pathButtons.last()->text(), QStringLiteral("page.png"));
}

void TestMainWindowAsync::relinkingBreadcrumbClearsHoverAfterClick() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  RelinkablePathVisualization breadcrumb;
  breadcrumb.resize(800, 50);
  breadcrumb.setPath(RelinkablePath(core::toFileSystemPath(directory.path()), RelinkablePath::Dir), true);
  breadcrumb.show();
  const QList<QPushButton*> buttons = breadcrumb.findChildren<QPushButton*>();
  QVERIFY(!buttons.isEmpty());
  QPushButton* lastButton = buttons.last();
  QTRY_VERIFY(lastButton->isVisible());

  const QPoint buttonCenter(lastButton->rect().center());
  QTest::mouseMove(lastButton, buttonCenter);
  QTRY_VERIFY(lastButton->property("forceHighlight").toBool());
  QTest::mouseClick(lastButton, Qt::LeftButton, Qt::NoModifier, buttonCenter);
  QTRY_VERIFY(!lastButton->property("forceHighlight").toBool());
  QVERIFY(!lastButton->property("stickHighlight").toBool());

  QTest::mouseMove(lastButton, buttonCenter + QPoint(1, 0));
  QTRY_VERIFY(lastButton->property("forceHighlight").toBool());
}

void TestMainWindowAsync::relinkingDialogUsesConfigDirectoryAsBase() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString configDirectory = directory.filePath("project");
  const QString sourceDirectory = directory.filePath("source");
  QVERIFY(QDir().mkpath(configDirectory));
  QVERIFY(QDir().mkpath(sourceDirectory));
  const QString imagePath = QDir(sourceDirectory).filePath("page.png");
  QFile imageFile(imagePath);
  QVERIFY(imageFile.open(QIODevice::WriteOnly));
  imageFile.close();

  RelinkingDialog dialog(core::toFileSystemPath(QDir(configDirectory).filePath("project.ScanTailor")));
  dialog.pathCollector()(RelinkablePath(core::toFileSystemPath(imagePath), RelinkablePath::File));
  dialog.addCommonImageRoot();
  dialog.selectFirstPath();
  auto* useConfigPathButton = dialog.findChild<QPushButton*>("useConfigPathButton");
  QVERIFY(useConfigPathButton);
  QVERIFY(useConfigPathButton->isEnabled());
  QVERIFY(useConfigPathButton->property("imageRootOutsideProject").toBool());
  useConfigPathButton->click();
  QVERIFY(!useConfigPathButton->property("imageRootOutsideProject").toBool());

  auto* buttonBox = dialog.findChild<QDialogButtonBox*>("buttonBox");
  QVERIFY(buttonBox);
  buttonBox->button(QDialogButtonBox::Ok)->click();

  const std::shared_ptr<AbstractRelinker> relinker = dialog.relinker();
  QCOMPARE(core::toQString(
               relinker->substitutionPathFor(RelinkablePath(core::toFileSystemPath(imagePath), RelinkablePath::File))),
           QDir(configDirectory).filePath("page.png"));
}

void TestMainWindowAsync::relinkingDialogDisablesConfigPathForOutput() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  RelinkingDialog dialog(core::toFileSystemPath(directory.filePath("project.ScanTailor")));
  dialog.addOutputPath(RelinkablePath(core::toFileSystemPath(directory.filePath("out")), RelinkablePath::Dir));
  dialog.selectFirstPath();

  auto* useConfigPathButton = dialog.findChild<QPushButton*>("useConfigPathButton");
  QVERIFY(useConfigPathButton);
  QVERIFY(!useConfigPathButton->isEnabled());
}

void TestMainWindowAsync::relinkingStatusColorsFollowPalette() {
  const QPalette originalPalette = QApplication::palette();
  QPalette palette = originalPalette;

  palette.setColor(QPalette::Window, Qt::white);
  QApplication::setPalette(palette);
  const QColor lightExistsColor = RelinkingModel::foregroundColorForStatus(RelinkingModel::Exists);
  const QColor lightMissingColor = RelinkingModel::foregroundColorForStatus(RelinkingModel::Missing);

  palette.setColor(QPalette::Window, QColor(40, 40, 40));
  QApplication::setPalette(palette);
  const QColor darkExistsColor = RelinkingModel::foregroundColorForStatus(RelinkingModel::Exists);
  const QColor darkMissingColor = RelinkingModel::foregroundColorForStatus(RelinkingModel::Missing);

  QApplication::setPalette(originalPalette);
  QVERIFY(lightExistsColor.lightness() < QColor(Qt::white).lightness());
  QVERIFY(darkExistsColor.lightness() > QColor(40, 40, 40).lightness());
  QVERIFY(lightMissingColor.lightness() < QColor(Qt::white).lightness());
  QVERIFY(darkMissingColor.lightness() > QColor(40, 40, 40).lightness());
  QVERIFY(lightExistsColor != darkExistsColor);
  QVERIFY(lightMissingColor != darkMissingColor);
}

void TestMainWindowAsync::relinkingRetainsMultipleMappings() {
  RelinkingModel model;
  const RelinkablePath firstPath(core::toFileSystemPath(QStringLiteral("/original-a/page.png")), RelinkablePath::File);
  const RelinkablePath secondPath(core::toFileSystemPath(QStringLiteral("/original-b/page.png")), RelinkablePath::File);
  model.addPath(firstPath);
  model.addPath(secondPath);
  model.replacePrefix(core::toQString(firstPath.normalizedPath()), QStringLiteral("/replacement-a/page.png"),
                      RelinkablePath::File, RelinkingModel::ImageFile);
  model.commitChanges();
  model.replacePrefix(core::toQString(secondPath.normalizedPath()), QStringLiteral("/replacement-b/page.png"),
                      RelinkablePath::File, RelinkingModel::ImageFile);
  model.commitChanges();

  const std::shared_ptr<AbstractRelinker> relinker = model.relinker();
  QCOMPARE(core::toQString(relinker->substitutionPathFor(firstPath)), QStringLiteral("/replacement-a/page.png"));
  QCOMPARE(core::toQString(relinker->substitutionPathFor(secondPath)), QStringLiteral("/replacement-b/page.png"));
}

void TestMainWindowAsync::relinkingCommonImageRootDoesNotChangeOutputDirectory() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  const QString imageRoot = directory.filePath("dataset");
  const QString configDirectory = directory.filePath("project");
  const QString outputDirectory = QDir(imageRoot).filePath("out");
  const RelinkablePath firstImage(core::toFileSystemPath(QDir(imageRoot).filePath("img1/page1.png")),
                                  RelinkablePath::File);
  const RelinkablePath secondImage(core::toFileSystemPath(QDir(imageRoot).filePath("img2/page2.png")),
                                   RelinkablePath::File);
  QVERIFY(QDir().mkpath(QFileInfo(core::toQString(firstImage.normalizedPath())).absolutePath()));
  QVERIFY(QDir().mkpath(QFileInfo(core::toQString(secondImage.normalizedPath())).absolutePath()));
  QVERIFY(QDir().mkpath(outputDirectory));
  QVERIFY(QDir().mkpath(configDirectory));

  RelinkingModel model;
  model.addPath(firstImage);
  model.addPath(secondImage);
  model.addOutputPath(RelinkablePath(core::toFileSystemPath(outputDirectory), RelinkablePath::Dir));
  model.addCommonImageRoot();

  QString commonRootPath;
  for (int row = 0; row < model.rowCount(); ++row) {
    const QModelIndex index(model.index(row, 0));
    if (index.data(RelinkingModel::EntryKindRole).toInt() == RelinkingModel::CommonImageRoot) {
      commonRootPath = index.data(RelinkingModel::UncommittedPathRole).toString();
    }
  }
  QCOMPARE(commonRootPath, QDir::cleanPath(imageRoot));
  const RelinkingModel::Summary beforeRelink = model.summary();
  QCOMPARE(beforeRelink.imagesInsideRoot, 2);
  QCOMPARE(beforeRelink.imagesOutsideRoot, 0);
  QVERIFY(beforeRelink.outputInsideRoot);
  for (int row = 0; row < model.rowCount(); ++row) {
    const QModelIndex index(model.index(row, 0));
    if (index.data(RelinkingModel::EntryKindRole).toInt() == RelinkingModel::ImageFile) {
      QCOMPARE(index.data(Qt::DisplayRole).toString(), QStringLiteral("img1/page1.png"));
      break;
    }
  }

  model.replacePrefix(commonRootPath, configDirectory, RelinkablePath::Dir, RelinkingModel::CommonImageRoot);
  model.commitChanges();

  const std::shared_ptr<AbstractRelinker> relinker = model.relinker();
  QCOMPARE(core::toQString(relinker->substitutionPathFor(firstImage)),
           QDir(configDirectory).filePath("img1/page1.png"));
  QCOMPARE(core::toQString(relinker->substitutionPathFor(secondImage)),
           QDir(configDirectory).filePath("img2/page2.png"));
  QCOMPARE(core::toQString(relinker->substitutionPathFor(
               RelinkablePath(core::toFileSystemPath(outputDirectory), RelinkablePath::Dir))),
           QDir(configDirectory).filePath("out"));
}

void TestMainWindowAsync::relinkingCommonImageRootLeavesExternalOutputAlone() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  const QString imageRoot = directory.filePath("dataset");
  const QString replacementRoot = directory.filePath("relocated");
  const QString outputDirectory = directory.filePath("separate-output");
  const RelinkablePath image(core::toFileSystemPath(QDir(imageRoot).filePath("batch/page.png")), RelinkablePath::File);
  QVERIFY(QDir().mkpath(QFileInfo(core::toQString(image.normalizedPath())).absolutePath()));
  QVERIFY(QDir().mkpath(outputDirectory));
  QVERIFY(QDir().mkpath(replacementRoot));

  RelinkingModel model;
  model.addPath(image);
  model.addOutputPath(RelinkablePath(core::toFileSystemPath(outputDirectory), RelinkablePath::Dir));
  model.addCommonImageRoot();

  const QString commonRoot = RelinkingModel::findCommonImageRoot({core::toQString(image.normalizedPath())});
  model.replacePrefix(commonRoot, replacementRoot, RelinkablePath::Dir, RelinkingModel::CommonImageRoot);
  model.commitChanges();

  const std::shared_ptr<AbstractRelinker> relinker = model.relinker();
  QCOMPARE(core::toQString(relinker->substitutionPathFor(image)), QDir(replacementRoot).filePath("page.png"));
  QCOMPARE(core::toQString(relinker->substitutionPathFor(
               RelinkablePath(core::toFileSystemPath(outputDirectory), RelinkablePath::Dir))),
           outputDirectory);
}

void TestMainWindowAsync::relinkingDialogGroupsPathsInDirectoryTree() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  const QString imageRoot = directory.filePath("dataset");
  const QString projectFile = directory.filePath("project.ScanTailor");
  const QString firstImage = QDir(imageRoot).filePath("dir1/page1.png");
  const QString secondImage = QDir(imageRoot).filePath("dir2/page2.png");
  const QString outputDirectory = QDir(imageRoot).filePath("out");
  QVERIFY(QDir().mkpath(QFileInfo(firstImage).absolutePath()));
  QVERIFY(QDir().mkpath(QFileInfo(secondImage).absolutePath()));
  QVERIFY(QDir().mkpath(outputDirectory));

  RelinkingDialog dialog(core::toFileSystemPath(projectFile));
  dialog.pathCollector()(RelinkablePath(core::toFileSystemPath(firstImage), RelinkablePath::File));
  dialog.pathCollector()(RelinkablePath(core::toFileSystemPath(secondImage), RelinkablePath::File));
  dialog.addOutputPath(RelinkablePath(core::toFileSystemPath(outputDirectory), RelinkablePath::Dir));
  dialog.addCommonImageRoot();
  dialog.selectFirstPath();

  auto* treeView = dialog.findChild<QTreeView*>("listView");
  QVERIFY(treeView);
  const QModelIndex rootIndex = treeView->model()->index(0, 0);
  QVERIFY(rootIndex.isValid());
  QCOMPARE(rootIndex.data(RelinkingModel::EntryKindRole).toInt(), RelinkingModel::CommonImageRoot);
  QCOMPARE(rootIndex.data(RelinkingModel::UncommittedPathRole).toString(), QDir::cleanPath(imageRoot));
  QCOMPARE(treeView->model()->rowCount(rootIndex), 3);

  const QModelIndex firstChild = treeView->model()->index(0, 0, rootIndex);
  QVERIFY(firstChild.isValid());
  QCOMPARE(firstChild.data(RelinkingModel::EntryKindRole).toInt(), RelinkingModel::OutputDirectory);

  int directoryGroups = 0;
  int outputEntries = 0;
  for (int row = 0; row < treeView->model()->rowCount(rootIndex); ++row) {
    const QModelIndex child = treeView->model()->index(row, 0, rootIndex);
    if (child.data(RelinkingModel::TreeGroupRole).toBool()) {
      ++directoryGroups;
      QCOMPARE(treeView->model()->rowCount(child), 1);
      const QModelIndex imageLeaf = treeView->model()->index(0, 0, child);
      QVERIFY(imageLeaf.data(RelinkingModel::EntryKindRole).isValid());
      QCOMPARE(imageLeaf.data(Qt::DisplayRole).toString(),
               child.data(Qt::DisplayRole).toString() == QStringLiteral("dir1") ? QStringLiteral("page1.png")
                                                                                : QStringLiteral("page2.png"));
    } else if (child.data(RelinkingModel::EntryKindRole).toInt() == RelinkingModel::OutputDirectory) {
      ++outputEntries;
      QCOMPARE(child.data(Qt::DisplayRole).toString(), QStringLiteral("out (output directory)"));
    }
  }
  QCOMPARE(directoryGroups, 2);
  QCOMPARE(outputEntries, 1);
}

void TestMainWindowAsync::missingOutputDirectoryPrompt_data() {
  QTest::addColumn<bool>("createOutputDirectory");
  QTest::newRow("create-directory") << true;
  QTest::newRow("decline-directory") << false;
}

void TestMainWindowAsync::missingOutputDirectoryPrompt() {
  QFETCH(bool, createOutputDirectory);

  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString imagePath = directory.filePath("page.png");
  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  QVERIFY(image.save(imagePath));

  const ImageId imageId(core::toFileSystemPath(imagePath), 0);
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false)},
      Qt::LeftToRight);
  const QString outputDirectory = directory.filePath("output");
  QVERIFY(QDir().mkpath(outputDirectory));
  const QString projectPath = directory.filePath("project.ScanTailor");

  {
    MainWindow creator;
    creator.switchToNewProject(pages, core::toFileSystemPath(outputDirectory), core::toFileSystemPath(projectPath));
    QTRY_VERIFY(creator.m_workerThreadPool->isIdle());
    QVERIFY(creator.saveProjectInteractive());
  }
  QVERIFY(QDir(outputDirectory).removeRecursively());

  MainWindow window;
  bool promptSeen = false;
  QString unexpectedDialog;
  QTimer dialogWatcher;
  connect(&dialogWatcher, &QTimer::timeout, &window, [&promptSeen, &unexpectedDialog, createOutputDirectory]() {
    QWidget* activeDialog = QApplication::activeModalWidget();
    if (!activeDialog) {
      return;
    }
    if (auto* messageBox = qobject_cast<QMessageBox*>(activeDialog)) {
      if (messageBox->windowTitle() == QObject::tr("Create Directory?")) {
        promptSeen = true;
        messageBox->button(createOutputDirectory ? QMessageBox::Yes : QMessageBox::No)->click();
        return;
      }
      unexpectedDialog = messageBox->windowTitle() + ": " + messageBox->text();
      messageBox->done(QMessageBox::Ok);
    } else if (auto* dialog = qobject_cast<QDialog*>(activeDialog)) {
      unexpectedDialog = dialog->windowTitle();
      dialog->reject();
    }
  });
  dialogWatcher.start(10);

  window.openProject(projectPath);
  QTRY_VERIFY_WITH_TIMEOUT(promptSeen, 5000);
  QCOMPARE(QDir(outputDirectory).exists(), createOutputDirectory);
  QVERIFY2(unexpectedDialog.isEmpty(), qPrintable(unexpectedDialog));
  if (createOutputDirectory) {
    QTRY_VERIFY_WITH_TIMEOUT(window.isProjectLoaded(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  } else {
    QVERIFY(!window.isProjectLoaded());
  }
  dialogWatcher.stop();
}

void TestMainWindowAsync::thumbnailWheelNavigationUsesShiftPageStride() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  std::vector<ImageInfo> imageInfos;
  for (int index = 0; index < 25; ++index) {
    const QString imagePath = directory.filePath(QStringLiteral("page%1.png").arg(index));
    QVERIFY(image.save(imagePath));
    imageInfos.emplace_back(ImageId(core::toFileSystemPath(imagePath), 0), ImageMetadata(image.size(), Dpi(300, 300)),
                            1, false, false);
  }
  const auto pages = std::make_shared<ProjectPages>(std::move(imageInfos), Qt::LeftToRight);

  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  const PageSequence pageSequence = window.m_thumbSequence->toPageSequence();
  const auto sendWheelEvent = [&window](const Qt::KeyboardModifier modifier, const int delta) {
    const QPoint localPosition(10, 10);
    const QPoint globalPosition = window.thumbView->viewport()->mapToGlobal(localPosition);
    QWheelEvent event(localPosition, globalPosition, QPoint(), QPoint(0, delta), Qt::NoButton, modifier,
                      Qt::NoScrollPhase, false);
    QVERIFY(window.eventFilter(window.thumbView->viewport(), &event));
  };

  window.goToPage(pageSequence.pageAt(5).id());
  sendWheelEvent(Qt::ControlModifier, -120);
  QCOMPARE(window.m_thumbSequence->selectionLeader().id(), pageSequence.pageAt(6).id());

  window.goToPage(pageSequence.pageAt(5).id());
  sendWheelEvent(Qt::ShiftModifier, -120);
  QCOMPARE(window.m_thumbSequence->selectionLeader().id(), pageSequence.pageAt(15).id());

  sendWheelEvent(Qt::ShiftModifier, 120);
  QCOMPARE(window.m_thumbSequence->selectionLeader().id(), pageSequence.pageAt(5).id());

  auto* focusButton = window.findChild<QAbstractButton*>(QStringLiteral("focusButton"));
  QVERIFY(focusButton);
  focusButton->setChecked(true);
  QScrollBar* verticalScrollBar = window.thumbView->verticalScrollBar();
  QVERIFY(verticalScrollBar->maximum() > verticalScrollBar->minimum());
  const int initialScrollPosition = verticalScrollBar->value();
  for (int step = 0; step < 30; ++step) {
    const QPoint localPosition(10, 10);
    const QPoint globalPosition = window.thumbView->viewport()->mapToGlobal(localPosition);
    QWheelEvent event(localPosition, globalPosition, QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QApplication::sendEvent(window.thumbView->viewport(), &event);
  }
  QCoreApplication::processEvents();
  QVERIFY(verticalScrollBar->value() > initialScrollPosition);
  QVERIFY(focusButton->isChecked());
}

void TestMainWindowAsync::fixDpiDialogListsAndUpdatesPageDpi() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString firstImagePath = directory.filePath(QStringLiteral("page-a.png"));
  const QString secondImagePath = directory.filePath(QStringLiteral("page-b.png"));
  QImage firstImage(QSize(100, 200), QImage::Format_RGB32);
  firstImage.fill(Qt::white);
  firstImage.setDotsPerMeterX(11811);
  firstImage.setDotsPerMeterY(11811);
  QImageWriter firstImageWriter(firstImagePath, "png");
  QVERIFY(firstImageWriter.write(firstImage));
  QImage secondImage(QSize(200, 100), QImage::Format_RGB32);
  secondImage.fill(Qt::white);
  secondImage.setDotsPerMeterX(11811);
  secondImage.setDotsPerMeterY(11811);
  QImageWriter secondImageWriter(secondImagePath, "png");
  QVERIFY(secondImageWriter.write(secondImage));

  const std::vector<ImageFileInfo> files{
      ImageFileInfo(QFileInfo(firstImagePath), {ImageMetadata(QSize(100, 200), Dpi(300, 600))}),
      ImageFileInfo(QFileInfo(secondImagePath), {ImageMetadata(QSize(200, 100), Dpi(300, 300))}),
  };
  FixDpiDialog dialog(files);

  auto* allPagesTable = dialog.findChild<QTableView*>(QStringLiteral("allPagesTable"));
  auto* xDpi = dialog.findChild<QLineEdit*>(QStringLiteral("xDpi"));
  auto* yDpi = dialog.findChild<QLineEdit*>(QStringLiteral("yDpi"));
  auto* applyButton = dialog.findChild<QPushButton*>(QStringLiteral("applyBtn"));
  auto* applyAllButton = dialog.findChild<QPushButton*>(QStringLiteral("applyAllBtn"));
  auto* dpiStatsLabel = dialog.findChild<QLabel*>(QStringLiteral("dpiStatsLabel"));
  QVERIFY(allPagesTable);
  QVERIFY(xDpi);
  QVERIFY(yDpi);
  QVERIFY(applyButton);
  QVERIFY(applyAllButton);
  QVERIFY(dpiStatsLabel);

  QCOMPARE(allPagesTable->model()->rowCount(), 2);
  QCOMPARE(allPagesTable->model()->columnCount(), 3);
  QVERIFY(allPagesTable->columnWidth(1) >= 100);
  QVERIFY(allPagesTable->columnWidth(2) >= 100);
  QVERIFY(allPagesTable->horizontalHeader()->sectionsClickable());
  QVERIFY(!allPagesTable->horizontalHeader()->isSortIndicatorShown());
  QVERIFY(allPagesTable->model()->headerData(0, Qt::Horizontal, Qt::FontRole).value<QFont>().bold());
  QCOMPARE(allPagesTable->model()->index(0, 1).data(Qt::TextAlignmentRole).toInt(), static_cast<int>(Qt::AlignCenter));
  QCOMPARE(allPagesTable->model()->index(0, 0).data().toString(), QStringLiteral("page-a.png"));
  QCOMPARE(allPagesTable->model()->index(0, 1).data().toString(), QStringLiteral("300 x 300"));
  QCOMPARE(allPagesTable->model()->index(0, 2).data().toString(), QStringLiteral("300 x 600"));
  QVERIFY(dpiStatsLabel->text().contains(QStringLiteral("Distinct DPI values: 2")));

  allPagesTable->selectionModel()->select(allPagesTable->model()->index(0, 0),
                                          QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
  allPagesTable->selectionModel()->select(allPagesTable->model()->index(1, 0),
                                          QItemSelectionModel::Select | QItemSelectionModel::Rows);
  xDpi->setText(QStringLiteral("400"));
  yDpi->setText(QStringLiteral("500"));
  QVERIFY(QMetaObject::invokeMethod(&dialog, "dpiValueChanged", Qt::DirectConnection));
  QVERIFY(applyButton->isEnabled());
  applyButton->click();

  QCOMPARE(dialog.files()[0].imageInfo()[0].dpi().horizontal(), 400);
  QCOMPARE(dialog.files()[0].imageInfo()[0].dpi().vertical(), 500);
  QCOMPARE(dialog.files()[1].imageInfo()[0].dpi().horizontal(), 400);
  QCOMPARE(dialog.files()[1].imageInfo()[0].dpi().vertical(), 500);
  QCOMPARE(allPagesTable->model()->index(0, 1).data().toString(), QStringLiteral("300 x 300"));
  QCOMPARE(allPagesTable->model()->index(0, 2).data().toString(), QStringLiteral("400 x 500"));
  QVERIFY(dpiStatsLabel->text().contains(QStringLiteral("Distinct DPI values: 1")));

  xDpi->setText(QStringLiteral("600"));
  yDpi->setText(QStringLiteral("600"));
  QVERIFY(QMetaObject::invokeMethod(&dialog, "dpiValueChanged", Qt::DirectConnection));
  QVERIFY(applyAllButton->isEnabled());
  applyAllButton->click();
  for (const ImageFileInfo& file : dialog.files()) {
    QCOMPARE(file.imageInfo()[0].dpi().horizontal(), 600);
    QCOMPARE(file.imageInfo()[0].dpi().vertical(), 600);
  }
}

void TestMainWindowAsync::fixDpiDialogSortsProjectDpiNumerically() {
  const QSize imageSize(3000, 3000);
  const std::vector<ImageFileInfo> files{
      ImageFileInfo(QFileInfo(QStringLiteral("page-1200.png")), {ImageMetadata(imageSize, Dpi(1200, 1200))}),
      ImageFileInfo(QFileInfo(QStringLiteral("page-300.png")), {ImageMetadata(imageSize, Dpi(300, 300))}),
      ImageFileInfo(QFileInfo(QStringLiteral("page-600.png")), {ImageMetadata(imageSize, Dpi(600, 600))}),
  };
  FixDpiDialog dialog(files);
  auto* allPagesTable = dialog.findChild<QTableView*>(QStringLiteral("allPagesTable"));
  QVERIFY(allPagesTable);

  QVERIFY(QMetaObject::invokeMethod(allPagesTable->horizontalHeader(), "sectionClicked", Qt::DirectConnection,
                                    Q_ARG(int, 2)));
  QVERIFY(allPagesTable->horizontalHeader()->isSortIndicatorShown());
  QCOMPARE(allPagesTable->horizontalHeader()->sortIndicatorSection(), 2);

  QCOMPARE(allPagesTable->model()->index(0, 0).data().toString(), QStringLiteral("page-300.png"));
  QCOMPARE(allPagesTable->model()->index(1, 0).data().toString(), QStringLiteral("page-600.png"));
  QCOMPARE(allPagesTable->model()->index(2, 0).data().toString(), QStringLiteral("page-1200.png"));
  QVERIFY(allPagesTable->model()->headerData(2, Qt::Horizontal, Qt::FontRole).value<QFont>().bold());
}

void TestMainWindowAsync::fixDpiDialogRequiresDpiForEveryPage() {
  const std::vector<ImageFileInfo> files{
      ImageFileInfo(QFileInfo(QStringLiteral("page.png")), {ImageMetadata(QSize(100, 120), Dpi(0, 300))}),
  };
  FixDpiDialog dialog(files);
  auto* buttonBox = dialog.findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"));
  QVERIFY(buttonBox);
  QVERIFY(!buttonBox->button(QDialogButtonBox::Ok)->isEnabled());
}

void TestMainWindowAsync::updateProjectDpiMetadataMarksProjectModified() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString imagePath = directory.filePath(QStringLiteral("page.png"));
  const ImageId imageId(core::toFileSystemPath(imagePath), 2);
  const ImageMetadata originalMetadata(QSize(100, 120), Dpi(300, 300));
  auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, originalMetadata, 1, false, false)}, Qt::LeftToRight);
  QSignalSpy modifiedSpy(pages.get(), SIGNAL(modified()));

  const std::vector<ImageFileInfo> updatedFiles{
      ImageFileInfo(QFileInfo(imagePath), {ImageMetadata(QSize(100, 120), Dpi(400, 400))}, {2}),
  };
  pages->updateMetadataFrom(updatedFiles);
  QCOMPARE(modifiedSpy.count(), 1);
  QCOMPARE(pages->toPageSequence(PAGE_VIEW).pageAt(0).metadata().dpi(), Dpi(400, 400));

  pages->updateMetadataFrom(updatedFiles);
  QCOMPARE(modifiedSpy.count(), 1);
}

void TestMainWindowAsync::fixDpiDialogPersistsProjectDpiOnAccept() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString imagePath = directory.filePath(QStringLiteral("page.png"));
  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  QVERIFY(image.save(imagePath));

  const ImageId imageId(core::toFileSystemPath(imagePath), 0);
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false)},
      Qt::LeftToRight);
  const QString projectPath = directory.filePath(QStringLiteral("project.ScanTailor"));
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()), core::toFileSystemPath(projectPath));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  QVERIFY(QMetaObject::invokeMethod(&window, "fixDpiDialogRequested", Qt::DirectConnection));
  auto* dialog = window.findChild<FixDpiDialog*>();
  QVERIFY(dialog);
  auto* table = dialog->findChild<QTableView*>(QStringLiteral("allPagesTable"));
  auto* xDpi = dialog->findChild<QLineEdit*>(QStringLiteral("xDpi"));
  auto* yDpi = dialog->findChild<QLineEdit*>(QStringLiteral("yDpi"));
  auto* applyAllButton = dialog->findChild<QPushButton*>(QStringLiteral("applyAllBtn"));
  auto* buttonBox = dialog->findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"));
  QVERIFY(table);
  QVERIFY(xDpi);
  QVERIFY(yDpi);
  QVERIFY(applyAllButton);
  QVERIFY(buttonBox);

  table->selectRow(0);
  xDpi->setText(QStringLiteral("400"));
  yDpi->setText(QStringLiteral("400"));
  QVERIFY(QMetaObject::invokeMethod(dialog, "dpiValueChanged", Qt::DirectConnection));
  QVERIFY(applyAllButton->isEnabled());
  applyAllButton->click();
  QCOMPARE(table->model()->index(0, 2).data().toString(), QStringLiteral("400 x 400"));
  buttonBox->button(QDialogButtonBox::Ok)->click();

  QCOMPARE(window.m_pages->toPageSequence(PAGE_VIEW).pageAt(0).metadata().dpi(), Dpi(400, 400));

  QFile savedProject(projectPath);
  QVERIFY(savedProject.open(QIODevice::ReadOnly));
  QDomDocument savedDoc;
  QVERIFY(savedDoc.setContent(&savedProject));
  const QDomElement dpiElement
      = savedDoc.documentElement().namedItem("images").firstChildElement("image").firstChildElement("dpi");
  QVERIFY(!dpiElement.isNull());
  QCOMPARE(dpiElement.attribute("horizontal"), QStringLiteral("400"));
  QCOMPARE(dpiElement.attribute("vertical"), QStringLiteral("400"));
}

void TestMainWindowAsync::processingIndicatorPreservesUnderlyingContent() {
  QWidget container;
  container.resize(160, 160);

  QStackedLayout layout(&container);
  layout.setStackingMode(QStackedLayout::StackAll);

  const QColor backgroundColor(24, 88, 176);
  auto* background = new QWidget;
  QPalette backgroundPalette(background->palette());
  backgroundPalette.setColor(QPalette::Window, backgroundColor);
  background->setPalette(backgroundPalette);
  background->setAutoFillBackground(true);
  layout.addWidget(background);

  auto* indicator = new ProcessingIndicationWidget;
  indicator->setBackgroundFadeEnabled(false);
  layout.addWidget(indicator);
  layout.setCurrentWidget(indicator);

  container.show();
  QCoreApplication::processEvents();
  QCOMPARE(container.grab().toImage().pixelColor(5, 5), backgroundColor);
}

void TestMainWindowAsync::thumbnailContextMenuCopiesInputAndOutputPaths() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString inputDirectory = directory.filePath(QStringLiteral("input"));
  const QString projectDirectory = directory.filePath(QStringLiteral("project"));
  const QString outputDirectory = directory.filePath(QStringLiteral("output"));
  QVERIFY(QDir().mkpath(inputDirectory));
  QVERIFY(QDir().mkpath(projectDirectory));
  QVERIFY(QDir().mkpath(outputDirectory));

  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  const QString inputPath = QDir(inputDirectory).filePath(QStringLiteral("scan.png"));
  const QString secondInputPath = QDir(inputDirectory).filePath(QStringLiteral("next.png"));
  QVERIFY(image.save(inputPath));
  QVERIFY(image.save(secondInputPath));
  const QString projectPath = QDir(projectDirectory).filePath(QStringLiteral("project.ScanTailor"));
  const QString outputPath = QDir(outputDirectory).filePath(QStringLiteral("scan.tif"));
  const std::vector<ImageInfo> images{ImageInfo(ImageId(core::toFileSystemPath(inputPath)),
                                                ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false),
                                      ImageInfo(ImageId(core::toFileSystemPath(secondInputPath)),
                                                ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false)};

  MainWindow window;
  window.show();
  window.switchToNewProject(std::make_shared<ProjectPages>(images, Qt::LeftToRight),
                            core::toFileSystemPath(outputDirectory), core::toFileSystemPath(projectPath));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  const PageInfo page = window.allPages().pageAt(0);
  const PageInfo secondPage = window.allPages().pageAt(1);
  const QDir projectDir(projectDirectory);
  QVERIFY(window.m_thumbSequence->setSelection(page.id()));

  bool singleInsertBeforeExists = false;
  bool singleInsertAfterExists = false;
  QString singleInsertBeforeText;
  QTimer::singleShot(0, &window, [&] {
    if (QMenu* menu = window.findChild<QMenu*>(QStringLiteral("thumbnailContextMenu"))) {
      if (QAction* action = menu->findChild<QAction*>(QStringLiteral("thumbnailInsertBefore"))) {
        singleInsertBeforeExists = true;
        singleInsertBeforeText = action->text();
      }
      singleInsertAfterExists = menu->findChild<QAction*>(QStringLiteral("thumbnailInsertAfter")) != nullptr;
      menu->close();
    }
  });
  window.pageContextMenuRequested(page, QPoint(0, 0), true);
  QVERIFY(singleInsertBeforeExists && singleInsertAfterExists);
  QCOMPARE(singleInsertBeforeText, QStringLiteral("Insert before scan.png…"));

  QString insertDialogTitle;
  QTimer dialogTimer;
  connect(&dialogTimer, &QTimer::timeout, &window, [&] {
    if (QFileDialog* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
      insertDialogTitle = dialog->windowTitle();
      dialog->reject();
    }
  });
  dialogTimer.start(10);
  QTimer::singleShot(5000, &window, [&] {
    if (QFileDialog* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
      dialog->reject();
    }
  });
  window.showInsertFileDialog(BEFORE, page);
  dialogTimer.stop();
  QCOMPARE(insertDialogTitle, QStringLiteral("Files to insert before scan.png"));

  const auto copyPath = [&window, &page](const QString& actionName) {
    bool actionTriggered = false;
    QTimer::singleShot(0, &window, [&window, &actionTriggered, actionName] {
      if (QAction* action = window.findChild<QAction*>(actionName)) {
        actionTriggered = true;
        action->trigger();
      }
      for (QMenu* menu : window.findChildren<QMenu*>()) {
        menu->close();
      }
    });
    window.pageContextMenuRequested(page, QPoint(0, 0), true);
    return std::pair<bool, QString>{actionTriggered, QApplication::clipboard()->text()};
  };

  const auto [inputAbsoluteTriggered, inputAbsolute] = copyPath(QStringLiteral("thumbnailCopyInputPathAbsolute"));
  QVERIFY(inputAbsoluteTriggered);
  QCOMPARE(inputAbsolute, QFileInfo(inputPath).absoluteFilePath());
  const auto [inputRelativeTriggered, inputRelative]
      = copyPath(QStringLiteral("thumbnailCopyInputPathProjectRelative"));
  QVERIFY(inputRelativeTriggered);
  QCOMPARE(inputRelative, projectDir.relativeFilePath(QFileInfo(inputPath).absoluteFilePath()));
  const auto [outputAbsoluteTriggered, outputAbsolute] = copyPath(QStringLiteral("thumbnailCopyOutputPathAbsolute"));
  QVERIFY(outputAbsoluteTriggered);
  QCOMPARE(outputAbsolute, QFileInfo(outputPath).absoluteFilePath());
  const auto [outputRelativeTriggered, outputRelative]
      = copyPath(QStringLiteral("thumbnailCopyOutputPathProjectRelative"));
  QVERIFY(outputRelativeTriggered);
  QCOMPARE(outputRelative, projectDir.relativeFilePath(QFileInfo(outputPath).absoluteFilePath()));

  QVERIFY(window.m_thumbSequence->setSelection(page.id()));
  QVERIFY(window.m_thumbSequence->setSelection(secondPage.id(), ThumbnailSequence::KEEP_SELECTION));
  QCOMPARE(window.m_thumbSequence->selectedItems().size(), std::size_t(2));

  const QString expectedInputPaths
      = QStringList{QFileInfo(inputPath).absoluteFilePath(), QFileInfo(secondInputPath).absoluteFilePath()}.join(
          QLatin1Char('\n'));
  const auto [multiInputAbsoluteTriggered, multiInputAbsolute]
      = copyPath(QStringLiteral("thumbnailCopyInputPathAbsolute"));
  QVERIFY(multiInputAbsoluteTriggered);
  QCOMPARE(multiInputAbsolute, expectedInputPaths);
}

void TestMainWindowAsync::keyboardShortcutsShowConciseStageNames() {
  MainWindow window;
  QString shortcutHelp;
  QTimer::singleShot(0, &window, [&shortcutHelp]() {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if (!dialog) {
      return;
    }
    if (auto* browser = dialog->findChild<QTextBrowser*>()) {
      shortcutHelp = browser->toPlainText();
    }
    dialog->reject();
  });

  QVERIFY(QMetaObject::invokeMethod(&window, "showKeyboardShortcuts", Qt::DirectConnection));
  QVERIFY(shortcutHelp.contains("Fix Orientation"));
  QVERIFY(!shortcutHelp.contains("Open the manual Fix Orientation stage."));
  QVERIFY(shortcutHelp.contains("Save project when prompted"));
  QVERIFY(shortcutHelp.contains("Discard changes when prompted"));
  QVERIFY(shortcutHelp.contains("Alt+S"));
  QVERIFY(shortcutHelp.contains("Alt+D"));
}

void TestMainWindowAsync::themeMenuSwitchesSchemesLive() {
  const QPalette nativePalette = QApplication::palette();
  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const QString originalTheme = settings.getColorScheme();
  MainWindow window;
  auto* dark = window.findChild<QAction*>(QStringLiteral("actionThemeDark"));
  auto* light = window.findChild<QAction*>(QStringLiteral("actionThemeLight"));
  auto* native = window.findChild<QAction*>(QStringLiteral("actionThemeNative"));
  QVERIFY(window.m_viewMenu);
  QVERIFY(dark && light && native);
  QVERIFY(dark->isCheckable() && light->isCheckable() && native->isCheckable());

  QAction* originalAction = originalTheme == QStringLiteral("dark")    ? dark
                            : originalTheme == QStringLiteral("light") ? light
                                                                       : native;
  struct RestoreTheme {
    QAction* action;
    ~RestoreTheme() { action->trigger(); }
  } restore{originalAction};

  light->trigger();
  QCOMPARE(settings.getColorScheme(), QStringLiteral("light"));
  QVERIFY(light->isChecked());
  QCOMPARE(QApplication::palette().color(QPalette::Window), QColor(QStringLiteral("#F0F0F0")));

  dark->trigger();
  QCOMPARE(settings.getColorScheme(), QStringLiteral("dark"));
  QVERIFY(dark->isChecked());
  QCOMPARE(QApplication::palette().color(QPalette::Window), QColor(QStringLiteral("#535353")));

  native->trigger();
  QCOMPARE(settings.getColorScheme(), QStringLiteral("native"));
  QVERIFY(native->isChecked());
  QCOMPARE(QApplication::palette(), nativePalette);
}

void TestMainWindowAsync::toolTipsCanBeDisabledGlobally() {
  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const bool originalSetting = settings.isToolTipsEnabled();
  struct RestoreSetting {
    ApplicationSettings& settings;
    bool enabled;
    ~RestoreSetting() { settings.setToolTipsEnabled(enabled); }
  } restore{settings, originalSetting};
  settings.setToolTipsEnabled(true);

  MainWindow window;
  auto* toolTipsButton = window.findChild<QToolButton*>(QStringLiteral("toolTipsBtn"));
  QVERIFY(toolTipsButton && toolTipsButton->isCheckable() && toolTipsButton->isChecked());

  class TooltipProbe final : public QWidget {
   public:
    int tooltipEventCount = 0;

   protected:
    bool event(QEvent* event) override {
      if (event->type() == QEvent::ToolTip) {
        ++tooltipEventCount;
      }
      return QWidget::event(event);
    }
  } probe;
  probe.setToolTip(QStringLiteral("Probe tooltip"));
  const auto sendTooltipEvent = [&probe] {
    QHelpEvent event(QEvent::ToolTip, QPoint(1, 1), QPoint(1, 1));
    QApplication::sendEvent(&probe, &event);
  };

  sendTooltipEvent();
  QCOMPARE(probe.tooltipEventCount, 1);
  toolTipsButton->click();
  QVERIFY(!settings.isToolTipsEnabled());
  QVERIFY(!toolTipsButton->isChecked());
  sendTooltipEvent();
  QCOMPARE(probe.tooltipEventCount, 1);

  toolTipsButton->click();
  QVERIFY(settings.isToolTipsEnabled());
  QVERIFY(toolTipsButton->isChecked());
  sendTooltipEvent();
  QCOMPARE(probe.tooltipEventCount, 2);
}

void TestMainWindowAsync::filterShortcutsUseCtrlNumberRow() {
  MainWindow window;
  for (int i = 1; i <= 9; ++i) {
    const QString actionName = QStringLiteral("actionSwitchFilter%1").arg(i);
    QAction* action = window.findChild<QAction*>(actionName);
    QVERIFY(action);
    QCOMPARE(action->shortcut(), QKeySequence(QStringLiteral("Ctrl+%1").arg(i)));
  }
  QVERIFY(window.findChild<QAction*>(QStringLiteral("actionSwitchFilter6"))->toolTip().contains("dewarp"));
  QVERIFY(window.findChild<QAction*>(QStringLiteral("actionSwitchFilter7"))->toolTip().contains("page number"));
  QVERIFY(window.findChild<QAction*>(QStringLiteral("actionSwitchFilter8"))->toolTip().contains("document OCR"));
  QVERIFY(window.findChild<QAction*>(QStringLiteral("actionSwitchFilter9"))->toolTip().contains("output"));
}

void TestMainWindowAsync::dewarpPersistsAndInvalidatesOutput() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QImage image(480, 560, QImage::Format_RGB32);
  image.fill(Qt::white);
  const auto rise = [](int x) {
    const double t = (440.0 - x) / 400.0;
    return 32.0 * t * t * t;
  };
  {
    QPainter painter(&image);
    for (int y = 60; y <= 490; y += 28) {
      for (int x = 40; x <= 440; x += 8) {
        painter.fillRect(QRectF(x, y + rise(x), 5, 9 + x % 4), Qt::black);
      }
    }
  }
  const QString imagePath = directory.filePath("curled.png");
  QVERIFY(image.save(imagePath));
  const QString secondImagePath = directory.filePath("second.png");
  QVERIFY(image.save(secondImagePath));
  const QString projectPath = directory.filePath("dewarp.ScanTailor");
  const ImageMetadata metadata(image.size(), Dpi(300, 300));
  const std::vector<ImageInfo> images{
      ImageInfo(ImageId(core::toFileSystemPath(imagePath)), metadata, 1, false, false),
      ImageInfo(ImageId(core::toFileSystemPath(secondImagePath)), metadata, 1, false, false)};
  MainWindow window;
  window.show();
  window.switchToNewProject(std::make_shared<ProjectPages>(images, Qt::LeftToRight),
                            core::toFileSystemPath(directory.path()));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  const int dewarp = window.m_stages->dewarpFilterIdx();
  const int pageNumber = window.m_stages->pageNumberFilterIdx();
  const int output = window.m_stages->outputFilterIdx();
  const int documentOcr = window.m_stages->documentOcrFilterIdx();
  QVERIFY(dewarp < pageNumber);
  QVERIFY(output < documentOcr);
  const auto mode = [&] { return window.findChild<QComboBox*>("dewarpMode"); };
  const auto preview = [&] { return window.findChild<QTabWidget*>("dewarpViews"); };
  window.filterList->selectRow(dewarp);
  QTRY_VERIFY_WITH_TIMEOUT(mode() && mode()->isEnabled() && preview(), 10000);
  QCOMPARE(mode()->currentIndex(), 0);
  const auto pageId = window.m_thumbSequence->selectionLeader().id();
  const auto numberSettings = window.m_stages->pageNumberFilter()->settings();
  numberSettings->setAutomaticRecognitionEnabled(false);
  QVERIFY(numberSettings->setRegionForPage(pageId, QRectF(0.18, 0.25, 0.65, 0.08)));
  const auto secondPageId = window.m_pages->toPageSequence(PAGE_VIEW).pageAt(1).id();
  window.goToPage(secondPageId);
  QCOMPARE(window.m_thumbSequence->selectionLeader().id(), secondPageId);
  QTRY_VERIFY_WITH_TIMEOUT(window.checkReadyForOutput(nullptr), 10000);
  window.goToPage(pageId);
  QCOMPARE(window.m_thumbSequence->selectionLeader().id(), pageId);
  QTRY_VERIFY_WITH_TIMEOUT(mode() && mode()->isEnabled() && window.m_workerThreadPool->isIdle(), 10000);
  for (const PageId& id : {pageId, secondPageId}) {
    numberSettings->setOcrResult(id, "12", 90.0, {}, {}, numberSettings->configurationRevision(),
                                 numberSettings->regionRevision(id));
  }
  QVERIFY(numberSettings->setNumberConfirmed(secondPageId, true));
  const QString regionPath = directory.filePath("num_reg/curled_pg.png");
  window.savePageNumberRegions({pageId}, false);
  QTRY_VERIFY_WITH_TIMEOUT(!window.isBatchProcessingInProgress() && QFileInfo::exists(regionPath), 10000);
  const QImage originalCrop(regionPath);
  QVERIFY(!originalCrop.isNull());
  QTRY_VERIFY_WITH_TIMEOUT(mode() && mode()->isEnabled() && preview(), 10000);

  const auto readProject = [&] {
    QDomDocument doc;
    QFile file(projectPath);
    if (file.open(QIODevice::ReadOnly)) {
      const auto parsed = doc.setContent(&file);
      if (!parsed) {
        qWarning() << "Could not read test project:" << parsed.errorMessage;
      }
    }
    return doc;
  };
  const auto applyAll = [&] {
    auto* button = window.findChild<QPushButton*>("dewarpApplyTo");
    QVERIFY(button && button->isEnabled());
    button->click();
    auto* dialog = button->parentWidget()->findChild<QDialog*>();
    QVERIFY(dialog);
    auto* allPages = dialog->findChild<QRadioButton*>("allPagesRB");
    QVERIFY(allPages);
    allPages->setChecked(true);
    auto* buttons = dialog->findChild<QDialogButtonBox*>();
    QVERIFY(buttons);
    buttons->button(QDialogButtonBox::Ok)->click();
    QVERIFY(window.saveProjectWithFeedback(core::toFileSystemPath(projectPath)));
  };
  const auto countMode = [&readProject](const QString& name) {
    const QDomDocument doc = readProject();
    const auto pages = doc.elementsByTagName("dewarp").at(0).toElement().elementsByTagName("page");
    int count = 0;
    for (int i = 0; i < pages.size(); ++i) {
      count += pages.at(i).toElement().attribute("mode") == name;
    }
    return count;
  };
  mode()->activated(1);
  QTRY_VERIFY_WITH_TIMEOUT(mode() && mode()->isEnabled() && mode()->currentIndex() == 1, 10000);
  applyAll();
  QCOMPARE(countMode("auto"), 2);
  QVERIFY(!numberSettings->pageResult(pageId).processed);
  QVERIFY(numberSettings->pageResult(secondPageId).confirmedNumber);
  QVERIFY(numberSettings->pageResult(secondPageId).processed);

  mode()->activated(2);
  QTRY_VERIFY_WITH_TIMEOUT(mode() && mode()->isEnabled() && mode()->currentIndex() == 2 && preview()
                               && preview()->findChild<output::DewarpingView*>(),
                           10000);
  std::vector<QPointF> top;
  std::vector<QPointF> bottom;
  for (int x = 40; x <= 440; x += 10) {
    top.emplace_back(x, 65.0 + rise(x));
    bottom.emplace_back(x, 485.0 + rise(x));
  }
  dewarping::DistortionModel model;
  model.setTopCurve(dewarping::Curve(top));
  model.setBottomCurve(dewarping::Curve(bottom));
  preview()->findChild<output::DewarpingView*>()->distortionModelChanged(model);
  auto* depth = window.findChild<QDoubleSpinBox*>("dewarpDepth");
  QTRY_VERIFY_WITH_TIMEOUT(depth && depth->isEnabled(), 10000);
  QVERIFY(preview() && qobject_cast<BasicImageView*>(preview()->widget(1)));
  depth->setValue(2.4);
  QTRY_VERIFY_WITH_TIMEOUT(mode() && mode()->isEnabled() && mode()->currentIndex() == 2, 10000);
  QVERIFY(!window.findChild<QPushButton*>("dewarpApplyTo")->isEnabled());
  QVERIFY(QFile::remove(regionPath));
  window.savePageNumberRegions({pageId}, false);
  QTRY_VERIFY_WITH_TIMEOUT(!window.isBatchProcessingInProgress() && QFileInfo::exists(regionPath), 10000);
  const QImage warpedCrop(regionPath);
  QVERIFY(!warpedCrop.isNull());
  QVERIFY(warpedCrop != originalCrop);

  const QModelIndex outputStatusIndex = window.filterList->model()->index(output, 0);
  window.refreshFilterStatuses();
  QVERIFY(window.filterList->model()
              ->data(outputStatusIndex, Qt::ToolTipRole)
              .toString()
              .startsWith(QStringLiteral("2 of 2 pages need attention.")));
  window.filterList->selectRow(output);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, output, 10000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  QTRY_VERIFY_WITH_TIMEOUT(window.filterList->model()
                               ->data(outputStatusIndex, Qt::ToolTipRole)
                               .toString()
                               .startsWith(QStringLiteral("1 of 2 pages need attention.")),
                           10000);
  QVERIFY(window.saveProjectWithFeedback(core::toFileSystemPath(projectPath)));
  const auto warpKey = [&] {
    const QDomElement params = readProject().elementsByTagName("output-params").at(0).toElement();
    return params.firstChildElement("image").attribute("page-warp-key");
  };
  const QDomElement stored = readProject().elementsByTagName("dewarp").at(0).toElement().firstChildElement("page");
  QCOMPARE(stored.attribute("mode"), QString("manual"));
  QCOMPARE(stored.attribute("depth").toDouble(), 2.4);
  QVERIFY(!stored.firstChildElement("curves").isNull());
  QVERIFY(!warpKey().isEmpty());

  window.openProject(projectPath);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  window.filterList->selectRow(dewarp);
  QTRY_VERIFY_WITH_TIMEOUT(mode() && mode()->isEnabled() && preview(), 10000);
  QCOMPARE(mode()->currentIndex(), 2);
  mode()->activated(0);
  QTRY_VERIFY_WITH_TIMEOUT(mode() && mode()->isEnabled() && mode()->currentIndex() == 0, 10000);
  applyAll();
  QCOMPARE(countMode("auto"), 0);
  QTRY_VERIFY_WITH_TIMEOUT(!window.m_waitingForCancelledTasks && window.m_workerThreadPool->isIdle(), 10000);
  const PageInfo reopenedPage = window.m_thumbSequence->selectionLeader();
  QVERIFY(!reopenedPage.isNull());
  QVERIFY(QFile::remove(regionPath));
  window.savePageNumberRegions({reopenedPage.id()}, false);
  QTRY_VERIFY_WITH_TIMEOUT(!window.isBatchProcessingInProgress() && QFileInfo::exists(regionPath), 10000);
  QCOMPARE(QImage(regionPath), originalCrop);
  window.filterList->selectRow(output);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, output, 10000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  QVERIFY(window.saveProjectWithFeedback(core::toFileSystemPath(projectPath)));
  QVERIFY(!readProject().elementsByTagName("output-params").isEmpty());
  QVERIFY(warpKey().isEmpty());
}

void TestMainWindowAsync::documentOcrRetainsOtherParagraphs() {
  using document_ocr::Editor;
  QString error;
  const QStringList languages = document_ocr::installedLanguages(error);
  if (!languages.contains("ces") || !languages.contains("deu")) {
    QSKIP("Local ces and deu Tesseract models are needed for this integration test.");
  }
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QImage scan(1400, 1000, QImage::Format_RGB32);
  scan.fill(Qt::white);
  QPainter painter(&scan);
  QFont font("DejaVu Sans");
  font.setPixelSize(40);
  painter.setFont(font);
  const QString czech = QStringLiteral("Česká kniha má několik stran.");
  const QString german = QStringLiteral("Die Bücher stehen im Regal.");
  painter.drawText(100, 150, czech);
  painter.drawText(100, 215, czech);
  painter.drawText(100, 650, german);
  painter.drawText(100, 715, german);
  painter.end();
  const auto imagePath = core::toFileSystemPath(directory.filePath("book.png"));
  QVERIFY(scan.save(core::toQString(imagePath)));
  const QString projectPath = directory.filePath("book.ScanTailor");
  const std::vector<ImageInfo> images{
      ImageInfo(ImageId(imagePath), ImageMetadata(scan.size(), Dpi(300, 300)), 1, false, false)};
  MainWindow window;
  window.show();
  window.switchToNewProject(std::make_shared<ProjectPages>(images, Qt::LeftToRight),
                            core::toFileSystemPath(directory.path()));
  window.filterList->selectRow(window.m_stages->documentOcrFilterIdx());
  const auto editor = [&] { return window.findChild<Editor*>(); };
  QTRY_VERIFY_WITH_TIMEOUT(editor(), 15000);
  const auto stored = [&] {
    QDomDocument doc;
    if (window.saveProjectWithFeedback(core::toFileSystemPath(projectPath))) {
      QFile file(projectPath);
      if (file.open(QIODevice::ReadOnly)) {
        const auto parsed = doc.setContent(&file);
        if (!parsed) {
          qWarning() << parsed.errorMessage;
        }
      }
    }
    return doc.elementsByTagName("document-ocr").at(0).toElement();
  };
  const auto initial = stored();
  QVERIFY(!initial.isNull());
  QVERIFY(initial.firstChildElement("page").isNull());
  editor()->projectLanguagesChanged("ces+deu");
  const PageId pageId = window.allPages().pageAt(0).id();
  QPointer<Editor> old(editor());
  editor()->recognizePage("ces+deu");
  const auto hasRecognizedText = [&] {
    const auto currentPage = window.m_stages->documentOcrFilter()->pageData(pageId);
    return currentPage && !currentPage->paragraphs.isEmpty();
  };
  QTRY_VERIFY_WITH_TIMEOUT(hasRecognizedText(), 20000);
  QVERIFY(old && editor() == old.data());
  auto page = document_ocr::fromXml(stored().firstChildElement("page"));
  QVERIFY(page);
  QVERIFY(!page->paragraphs.isEmpty());
  // Some Tesseract versions put both text groups in one paragraph.
  if (page->paragraphs.size() == 1) {
    auto other = page->paragraphs.first();
    const int split = other.lines.size() / 2;
    QVERIFY(split > 0);
    auto& first = page->paragraphs.first();
    other.lines = other.lines.mid(split);
    first.lines = first.lines.mid(0, split);
    first.box = first.lines.first().box.united(first.lines.last().box);
    other.box = other.lines.first().box.united(other.lines.last().box);
    page->paragraphs.append(other);
  }
  auto& correction = page->paragraphs.first().lines.first().words.first().text;
  correction = QStringLiteral("Opravené");
  page->paragraphs.last().languageOverride = "deu";
  editor()->edited(*page);
  old = editor();
  editor()->recognizeParagraph(page->paragraphs.size() - 1, "deu");
  const auto paragraphWasRecognized = [&] {
    const auto currentPage = window.m_stages->documentOcrFilter()->pageData(pageId);
    return currentPage && currentPage->paragraphs.size() == page->paragraphs.size()
           && currentPage->paragraphs.last().recognizedWith == QStringLiteral("deu");
  };
  QTRY_VERIFY_WITH_TIMEOUT(paragraphWasRecognized(), 20000);
  QVERIFY(old && editor() == old.data());
  const auto result = stored();
  QCOMPARE(result.attribute("languages"), QString("ces+deu"));
  const auto after = document_ocr::fromXml(result.firstChildElement("page"));
  QVERIFY(after);
  QCOMPARE(after->geometryKey, page->geometryKey);
  QCOMPARE(after->paragraphs.size(), page->paragraphs.size());
  QCOMPARE(after->paragraphs.first().lines.first().words.first().text, QStringLiteral("Opravené"));
  QCOMPARE(after->paragraphs.last().recognizedWith, QString("deu"));
  QCOMPARE(after->paragraphs.last().languageOverride, QString("deu"));

  old = editor();
  window.openProject(projectPath);
  QTRY_VERIFY_WITH_TIMEOUT(old.isNull() && window.m_workerThreadPool->isIdle(), 10000);
  window.filterList->selectRow(window.m_stages->documentOcrFilterIdx());
  QTRY_VERIFY_WITH_TIMEOUT(editor(), 10000);
  const auto reopened = stored();
  QCOMPARE(reopened.attribute("languages"), QString("ces+deu"));
  const auto restored = document_ocr::fromXml(reopened.firstChildElement("page"));
  QVERIFY(restored);
  QCOMPARE(restored->geometryKey, after->geometryKey);
  QCOMPARE(restored->paragraphs.first().lines.first().words.first().text, QStringLiteral("Opravené"));
  QCOMPARE(restored->paragraphs.last().languageOverride, QString("deu"));
}

void TestMainWindowAsync::documentOcrKeepsIndependentModelResults() {
#if defined(Q_OS_WIN)
  QSKIP("The fixture uses POSIX executable scripts.");
#else
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const auto writeExecutable = [](const QString& path, const QByteArray& contents) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size()) {
      return false;
    }
    file.close();
    return file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
  };
  const auto invocationCount = [](const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.size() : qint64(0);
  };
  const QString tesseractPath = directory.filePath(QStringLiteral("fake-tesseract"));
  const QString tesseractInvocationLog = directory.filePath(QStringLiteral("tesseract-invocations"));
  const QString peroPath = directory.filePath(QStringLiteral("fake-pero"));
  const QString peroConfig = directory.filePath(QStringLiteral("pero-config.ini"));
  const QString peroInvocationLog = directory.filePath(QStringLiteral("pero-invocations"));
  QFile peroConfigFile(peroConfig);
  QVERIFY(peroConfigFile.open(QIODevice::WriteOnly));
  peroConfigFile.close();
  const QByteArray tesseractScript
      = "#!/bin/sh\n"
        "if [ \"$1\" = --list-langs ]; then printf 'List of available languages (1):\\nces\\n'; exit 0; fi\n"
        "printf x >> '" + tesseractInvocationLog.toUtf8() + "'\n"
        "cat >/dev/null\n"
        "printf '%s' '<html><body><div class=\"ocr_page\"><div class=\"ocr_carea\">"
        "<p class=\"ocr_par\" title=\"bbox 10 10 80 40\"><span class=\"ocr_line\" title=\"bbox 10 10 80 40\">"
        "<span class=\"ocrx_word\" title=\"bbox 10 10 80 40\">tesseract</span>"
        "</span></p></div></div></body></html>'\n";
  QVERIFY(writeExecutable(tesseractPath, tesseractScript));
  const ExternalToolSettings originalTools = ApplicationSettings::getInstance().getExternalToolSettings();
  struct RestoreTools {
    ExternalToolSettings original;
    ~RestoreTools() { ApplicationSettings::getInstance().setExternalToolSettings(original); }
  } restoreTools{originalTools};
  ExternalToolSettings tools = originalTools;
  tools.tesseract = tesseractPath;
  tools.doctr = directory.filePath(QStringLiteral("fake-doctr"));
  tools.pero = peroPath;
  tools.peroConfig = peroConfig;
  tools.peroDevice = QStringLiteral("gpu");
  QVERIFY(ApplicationSettings::getInstance().setExternalToolSettings(tools));

  QImage scan(800, 600, QImage::Format_RGB32);
  scan.fill(Qt::white);
  const QString imagePath = directory.filePath(QStringLiteral("page.png"));
  const QString secondImagePath = directory.filePath(QStringLiteral("page-2.png"));
  QVERIFY(scan.save(imagePath));
  QVERIFY(scan.save(secondImagePath));
  const QString projectPath = directory.filePath(QStringLiteral("project.ScanTailor"));
  const std::vector<ImageInfo> images{
      ImageInfo(ImageId(core::toFileSystemPath(imagePath)), ImageMetadata(scan.size(), Dpi(300, 300)), 1, false, false),
      ImageInfo(ImageId(core::toFileSystemPath(secondImagePath)), ImageMetadata(scan.size(), Dpi(300, 300)), 1, false,
                false)};
  MainWindow window;
  window.show();
  window.switchToNewProject(std::make_shared<ProjectPages>(images, Qt::LeftToRight),
                            core::toFileSystemPath(directory.path()));
  window.filterList->selectRow(window.m_stages->documentOcrFilterIdx());
  const auto editor = [&] { return window.findChild<document_ocr::Editor*>(); };
  QTRY_VERIFY_WITH_TIMEOUT(editor(), 15000);
  int pageContextUpdateCount = 0;
  connect(editor(), &document_ocr::Editor::pageControlsChanged, &window,
          [&pageContextUpdateCount] { ++pageContextUpdateCount; });
  const PageId ocrPageId = window.allPages().pageAt(0).id();
  const auto stored = [&] {
    QDomDocument doc;
    if (window.saveProjectWithFeedback(core::toFileSystemPath(projectPath))) {
      QFile file(projectPath);
      if (file.open(QIODevice::ReadOnly)) {
        doc.setContent(&file);
      }
    }
    const QDomElement pageReference = doc.elementsByTagName("document-ocr").at(0).toElement().firstChildElement("page");
    bool revisionOk = false;
    const qint64 revision = pageReference.attribute("revision").toLongLong(&revisionOk);
    if (!revisionOk) {
      return std::optional<document_ocr::Page>();
    }
    return document_ocr::loadSidecarPage(core::toFileSystemPath(projectPath),
                                         document_ocr::pageStorageKey(ocrPageId, core::toFileSystemPath(projectPath)),
                                         revision, nullptr);
  };

  editor()->projectLanguagesChanged(QStringLiteral("ces"));
  QPointer<document_ocr::Editor> old(editor());
  editor()->recognizePage(QStringLiteral("ces"));
  const auto hasTesseractText = [&] {
    const auto currentPage = window.m_stages->documentOcrFilter()->pageData(ocrPageId);
    return currentPage && !currentPage->paragraphs.isEmpty();
  };
  QTRY_VERIFY_WITH_TIMEOUT(hasTesseractText(), 20000);
  QVERIFY(old && editor() == old.data());
  auto page = stored();
  QVERIFY(page);
  QVERIFY(!page->paragraphs.isEmpty());
  QCOMPARE(document_ocr::modelAttemptStatus(*page, QStringLiteral("tesseract")),
           document_ocr::OcrAttemptStatus::TextFound);
  const auto tesseract = page->modelResults.find(QStringLiteral("tesseract"));
  QVERIFY(tesseract != page->modelResults.end());
  QCOMPARE(tesseract->second.paragraphs.first().lines.first().words.first().text, QString("tesseract"));
  QVERIFY(!page->outputModel);
  const qint64 tesseractInvocationsBeforeSkip = invocationCount(tesseractInvocationLog);
  QVERIFY(tesseractInvocationsBeforeSkip > 0);
  window.requestDocumentOcrRecognition({ocrPageId}, document_ocr::OutputModel::Tesseract);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, 1, 20000);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, 1);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  QCOMPARE(invocationCount(tesseractInvocationLog), tesseractInvocationsBeforeSkip);

  QFile sourceImage(imagePath);
  QVERIFY(sourceImage.open(QIODevice::ReadOnly));
  const QByteArray sourceImageContents = sourceImage.readAll();
  sourceImage.close();
  QVERIFY(!sourceImageContents.isEmpty());
  QFile replacementSource(imagePath);
  QVERIFY(replacementSource.open(QIODevice::WriteOnly | QIODevice::Truncate));
  QCOMPARE(replacementSource.write(QByteArray(sourceImageContents.size(), 'x')), qint64(sourceImageContents.size()));
  replacementSource.close();
  window.requestDocumentOcrRecognition({ocrPageId}, document_ocr::OutputModel::Tesseract);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, 1, 20000);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, 1);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  QCOMPARE(invocationCount(tesseractInvocationLog), tesseractInvocationsBeforeSkip);
  QVERIFY(replacementSource.open(QIODevice::WriteOnly | QIODevice::Truncate));
  QCOMPARE(replacementSource.write(sourceImageContents), qint64(sourceImageContents.size()));
  replacementSource.close();

  const auto checkWordNavigation = [&window](document_ocr::Editor* currentEditor) {
    auto* words = currentEditor->findChild<QTreeWidget*>(QStringLiteral("documentOcrWords"));
    QVERIFY(words);
    auto* line = words->topLevelItem(0);
    QVERIFY(line && line->childCount() > 0);
    line->setExpanded(true);
    words->setCurrentItem(line);
    words->setFocus();
    QApplication::processEvents();
    window.m_projectModifiedTimer.stop();
    QTest::keyClick(words, Qt::Key_Down);
    QCOMPARE(words->currentItem(), line->child(0));
    QVERIFY(!window.m_projectModifiedTimer.isActive());
    QTest::mouseClick(words->viewport(), Qt::LeftButton, Qt::NoModifier, words->visualItemRect(line).center());
    QCOMPARE(words->currentItem(), line);
    QVERIFY(!window.m_projectModifiedTimer.isActive());
    QTest::mouseClick(words->viewport(), Qt::LeftButton, Qt::NoModifier,
                      words->visualItemRect(line->child(0)).center());
    QCOMPARE(words->currentItem(), line->child(0));
    QVERIFY(!window.m_projectModifiedTimer.isActive());

    window.m_projectModifiedTimer.start(60000);
    QTest::keyClick(words, Qt::Key_Up);
    QVERIFY(window.m_projectModifiedTimer.isActive());
    QVERIFY(window.m_projectModifiedTimer.remainingTime() > 10000);
    window.m_projectModifiedTimer.stop();
    QTest::keyClick(words, Qt::Key_A);
    QVERIFY(!window.m_projectModifiedTimer.isActive());
    window.m_projectModifiedTimer.stop();
  };
  checkWordNavigation(editor());
  page->paragraphs.first().lines.first().words.first().text = QStringLiteral("Opravené");
  editor()->edited(*page);
  QVERIFY(window.m_projectModifiedTimer.isActive());

  const QString json
      = QStringLiteral(R"({"doctr_info":{"version":"test","detection_model":"det","recognition_model":"cs"},)"
                       R"("pages":[{"dimensions":[%1,%2],"blocks":[)"
                       R"({"geometry":[[0.1,0.1],[0.5,0.5]],"lines":[{"geometry":[[0.1,0.1],[0.5,0.5]],)"
                       R"("words":[{"value":"alternativa","confidence":0.9,"geometry":[[0.1,0.1],[0.5,0.5]]}]}]},)"
                       R"({"geometry":[[0.6,0.6],[0.8,0.8]],"lines":[{"geometry":[[0.6,0.6],[0.8,0.8]],)"
                       R"("words":[{"value":"other-block","confidence":0.9,"geometry":[[0.6,0.6],[0.8,0.8]]}]}]}]}]})")
            .arg(page->rasterSize.height())
            .arg(page->rasterSize.width());
  const QString doctrInvocationLog = directory.filePath(QStringLiteral("doctr-invocations"));
  QVERIFY(writeExecutable(tools.doctr, "#!/bin/sh\nprintf x >> '" + doctrInvocationLog.toUtf8() + "'\nprintf '%s' '"
                                           + json.toUtf8() + "' > \"$3\"\n"));
  auto* doctrButton = window.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizeDoctr"));
  QVERIFY(doctrButton && doctrButton->isEnabled());
  old = editor();
  doctrButton->click();
  const auto hasDoctrText = [&] {
    const auto currentPage = window.m_stages->documentOcrFilter()->pageData(ocrPageId);
    if (!currentPage) {
      return false;
    }
    const auto result = currentPage->modelResults.find(QStringLiteral("doctr"));
    return result != currentPage->modelResults.end() && !result->second.paragraphs.isEmpty();
  };
  QTRY_VERIFY_WITH_TIMEOUT(hasDoctrText(), 20000);
  QVERIFY(old && editor() == old.data());
  const auto withDoctr = stored();
  QVERIFY(withDoctr);
  QCOMPARE(withDoctr->paragraphs.first().lines.first().words.first().text, QStringLiteral("Opravené"));
  const auto original = withDoctr->modelResults.find(QStringLiteral("tesseract"));
  QVERIFY(original != withDoctr->modelResults.end());
  QCOMPARE(original->second.paragraphs.first().lines.first().words.first().text, QString("tesseract"));
  const auto alternative = withDoctr->modelResults.find(QStringLiteral("doctr"));
  QVERIFY(alternative != withDoctr->modelResults.end());
  QCOMPARE(document_ocr::modelAttemptStatus(*withDoctr, QStringLiteral("doctr")),
           document_ocr::OcrAttemptStatus::TextFound);
  QCOMPARE(alternative->second.geometryKey, withDoctr->geometryKey);
  QCOMPARE(alternative->second.paragraphs.first().lines.first().words.first().text, QString("alternativa"));
  editor()->setActiveModel(QStringLiteral("doctr"));
  const auto displayDoctr = stored();
  QVERIFY(displayDoctr);
  QVERIFY(!displayDoctr->outputModel);
  QCOMPARE(document_ocr::outputModelForPage(*displayDoctr), document_ocr::OutputModel::Tesseract);
  QCOMPARE(document_ocr::outputParagraphs(*displayDoctr).first().lines.first().words.first().text,
           QStringLiteral("Opravené"));
  checkWordNavigation(editor());

  const qint64 doctrInvocationsBeforeSkip = invocationCount(doctrInvocationLog);
  QVERIFY(doctrInvocationsBeforeSkip > 0);
  window.requestDocumentOcrRecognition({ocrPageId}, document_ocr::OutputModel::DocTR, true);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, 1, 20000);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, 1);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  QCOMPARE(invocationCount(doctrInvocationLog), doctrInvocationsBeforeSkip);

  window.requestDocumentOcrRecognition({ocrPageId}, document_ocr::OutputModel::DocTR, false);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, 1, 20000);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, 0);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  QCOMPARE(invocationCount(doctrInvocationLog), doctrInvocationsBeforeSkip + 1);
  const auto afterDoctrBatch = stored();
  QVERIFY(afterDoctrBatch);
  QCOMPARE(afterDoctrBatch->paragraphs.first().lines.first().words.first().text, QStringLiteral("Opravené"));
  QCOMPARE(
      afterDoctrBatch->modelResults.at(QStringLiteral("doctr")).paragraphs.first().lines.first().words.first().text,
      QString("alternativa"));
  QCOMPARE(afterDoctrBatch->modelResults.at(QStringLiteral("doctr")).paragraphs.size(), 2);
  const QByteArray noTextDoctrJson
      = QStringLiteral(R"({"doctr_info":{"version":"test","detection_model":"det","recognition_model":"cs"},)"
                       R"("pages":[{"dimensions":[%1,%2],"blocks":[]}]})")
            .arg(afterDoctrBatch->rasterSize.height())
            .arg(afterDoctrBatch->rasterSize.width())
            .toUtf8();
  QVERIFY(writeExecutable(tools.doctr, "#!/bin/sh\nprintf '%s' '" + noTextDoctrJson + "' > \"$3\"\n"));
  window.requestDocumentOcrRecognition({ocrPageId}, document_ocr::OutputModel::DocTR, false);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, 1, 20000);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, 1);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  const auto afterEmptyDoctr = stored();
  QVERIFY(afterEmptyDoctr);
  QCOMPARE(document_ocr::modelAttemptStatus(*afterEmptyDoctr, QStringLiteral("doctr")),
           document_ocr::OcrAttemptStatus::NoText);
  QCOMPARE(afterEmptyDoctr->modelResults.at(QStringLiteral("doctr")).paragraphs.size(), 2);

  QVERIFY(writeExecutable(tools.doctr, "#!/bin/sh\nexit 1\n"));
  window.requestDocumentOcrRecognition({ocrPageId}, document_ocr::OutputModel::DocTR, false);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, 1, 20000);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 1);
  const auto afterFailedDoctr = stored();
  QVERIFY(afterFailedDoctr);
  QCOMPARE(document_ocr::modelAttemptStatus(*afterFailedDoctr, QStringLiteral("doctr")),
           document_ocr::OcrAttemptStatus::Failed);
  QCOMPARE(afterFailedDoctr->modelResults.at(QStringLiteral("doctr")).paragraphs.size(), 2);
  QVERIFY(writeExecutable(tools.doctr, "#!/bin/sh\nprintf '%s' '" + json.toUtf8() + "' > \"$3\"\n"));

  const QByteArray peroJson
      = QStringLiteral(R"({"pero_info":{"version":"test"},"pages":[{"dimensions":[%1,%2],"blocks":[)"
                       R"({"geometry":[[0,0],[1,1]],"lines":[{"geometry":[[0,0],[1,1]],)"
                       R"("words":[{"value":"pero-result","geometry":[[0,0],[1,1]]}]}]}]}]})")
            .arg(withDoctr->rasterSize.height())
            .arg(withDoctr->rasterSize.width())
            .toUtf8();
  const QByteArray peroScript
      = "#!/bin/sh\n"
        "test -f \"$1\" && test \"$2\" = --config && test \"$3\" = '" + peroConfig.toUtf8()
        + "' && test \"$4\" = --device && test \"$5\" = gpu && test \"$6\" = --output || exit 3\n"
          "printf x >> '" + peroInvocationLog.toUtf8()
        + "'\nprintf '%s' '" + peroJson + "' > \"$7\"\n";
  QVERIFY(writeExecutable(peroPath, peroScript));
  window.requestDocumentOcrRecognition({ocrPageId}, document_ocr::OutputModel::Pero, false);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, 1, 20000);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, 0);
  QVERIFY2(window.m_documentOcrRecognitionFailed == 0, qPrintable(window.QMainWindow::statusBar()->currentMessage()));
  QCOMPARE(invocationCount(peroInvocationLog), qint64(1));
  const auto withPero = stored();
  QVERIFY(withPero);
  QCOMPARE(document_ocr::modelAttemptStatus(*withPero, QStringLiteral("pero")),
           document_ocr::OcrAttemptStatus::TextFound);
  QCOMPARE(withPero->paragraphs.first().lines.first().words.first().text, QStringLiteral("Opravené"));
  QCOMPARE(withPero->modelResults.at(QStringLiteral("pero")).model, QStringLiteral("pero"));
  QCOMPARE(withPero->modelResults.at(QStringLiteral("pero")).paragraphs.first().lines.first().words.first().text,
           QStringLiteral("pero-result"));
  QVERIFY(!withPero->modelResults.at(QStringLiteral("pero")).paragraphs.first().lines.first().words.first().confidence);
  QVERIFY(!withPero->outputModel);
  QCOMPARE(document_ocr::outputModelForPage(*withPero), document_ocr::OutputModel::Tesseract);
  editor()->setActiveModel(QStringLiteral("pero"));
  auto* peroModelSelector = editor()->findChild<QComboBox*>(QStringLiteral("documentOcrModelSelector"));
  QVERIFY(peroModelSelector);
  QCOMPARE(peroModelSelector->currentData().toString(), QStringLiteral("pero"));
  window.requestDocumentOcrRecognition({ocrPageId}, document_ocr::OutputModel::Pero, true);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, 1, 20000);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, 1);
  QCOMPARE(invocationCount(peroInvocationLog), qint64(1));

  if (!QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty()) {
    const QString fakeSsh = directory.filePath(QStringLiteral("ssh"));
    const QByteArray fakeSshScript
        = "#!/usr/bin/env python3\n"
          "import json, sys\n"
          "hello = json.loads(sys.stdin.readline())\n"
          "assert 'worker_sha256' in hello\n"
          "print(json.dumps({'ok':True, 'need_worker':False}), flush=True)\n"
          "request = json.loads(sys.stdin.readline())\n"
          "assert request['command'] == 'lookup' and 'image' not in request\n"
          "bundle = {'markdown':'Chandra test', 'html':'<p>Chandra test</p>', 'chunks':[], 'images':{}, "
          "'metadata':{'image_sha256':request['sha256'],'identity':{'revision':'test'}}}\n"
          "print(json.dumps({'ok':True, 'hit':True, 'bundle':bundle}), flush=True)\n";
    QVERIFY(writeExecutable(fakeSsh, fakeSshScript));
    const QByteArray previousPath = qgetenv("PATH");
    struct RestorePath {
      QByteArray path;
      ~RestorePath() { qputenv("PATH", path); }
    } restorePath{previousPath};
    qputenv("PATH", directory.path().toUtf8() + ':' + previousPath);
    tools.chandraHost = QStringLiteral("fake-host");
    tools.chandraProject = QStringLiteral("/fake/project");
    QVERIFY(ApplicationSettings::getInstance().setExternalToolSettings(tools));
    auto* chandraButton = window.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizeChandra"));
    QVERIFY(chandraButton && chandraButton->isEnabled());
    chandraButton->click();
    QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, 1, 20000);
    QVERIFY2(window.m_documentOcrRecognitionFailed == 0, qPrintable(window.QMainWindow::statusBar()->currentMessage()));
    const auto withChandra = stored();
    QVERIFY(withChandra);
    QVERIFY(withChandra->modelResults.find(QStringLiteral("chandra")) != withChandra->modelResults.end());
    QCOMPARE(withChandra->modelResults.at(QStringLiteral("chandra")).markdown, QStringLiteral("Chandra test"));
    QCOMPARE(withChandra->paragraphs.first().lines.first().words.first().text, QStringLiteral("Opravené"));
    auto* projectStats = window.findChild<QLabel*>(QStringLiteral("documentOcrConfirmationStats"));
    auto* pageStats = window.findChild<QLabel*>(QStringLiteral("documentOcrRunStatistics"));
    QVERIFY(projectStats);
    QVERIFY(pageStats);
    QTRY_VERIFY(projectStats->text().contains(QStringLiteral("href=\"text-chandra\"")));
    QTRY_VERIFY(pageStats->text().contains(QStringLiteral("Chandra: ")));
    QVERIFY(projectStats->text().contains(QStringLiteral("href=\"not-run-chandra\"")));
    editor()->setPageConfirmed(true);
    auto confirmedAfterChandra = window.m_stages->documentOcrFilter()->pageData(ocrPageId);
    QVERIFY(confirmedAfterChandra && confirmedAfterChandra->confirmed);
    QVERIFY(confirmedAfterChandra->modelResults.find(QStringLiteral("chandra"))
            != confirmedAfterChandra->modelResults.end());
    editor()->setPageConfirmed(false);
    document_ocr::Page attemptPage = *withChandra;
    document_ocr::setModelAttemptStatus(attemptPage, QStringLiteral("chandra"), document_ocr::OcrAttemptStatus::Failed);
    editor()->edited(attemptPage);
    QTRY_VERIFY(projectStats->text().contains(QStringLiteral("href=\"failed-retained-chandra\"")));
    QVERIFY(projectStats->text().contains(QStringLiteral("href=\"text-chandra\"")));
    document_ocr::setModelAttemptStatus(attemptPage, QStringLiteral("chandra"), document_ocr::OcrAttemptStatus::NoText);
    editor()->edited(attemptPage);
    QTRY_VERIFY(projectStats->text().contains(QStringLiteral("href=\"no-text-retained-chandra\"")));
    attemptPage.modelResults.erase(QStringLiteral("chandra"));
    editor()->edited(attemptPage);
    QTRY_VERIFY(projectStats->text().contains(QStringLiteral("href=\"no-text-found-chandra\"")));
    QVERIFY(!projectStats->text().contains(QStringLiteral("href=\"text-chandra\"")));
    document_ocr::setModelAttemptStatus(attemptPage, QStringLiteral("chandra"), document_ocr::OcrAttemptStatus::Failed);
    editor()->edited(attemptPage);
    QTRY_VERIFY(projectStats->text().contains(QStringLiteral("href=\"failed-chandra\"")));
    const QFileInfo processedPage(core::toQString(window.m_outFileNameGen.filePathFor(ocrPageId)));
    const QString chandraDirectory = QDir(processedPage.absolutePath()).filePath(QStringLiteral("chandra"));
    QVERIFY(QFileInfo::exists(QDir(chandraDirectory).filePath(QStringLiteral("selection.md"))));
    QVERIFY(QFileInfo::exists(QDir(chandraDirectory)
                                  .filePath(processedPage.completeBaseName() + QLatin1Char('/')
                                            + processedPage.completeBaseName() + QStringLiteral(".md"))));
    auto* chandraProgress = window.findChild<QLabel*>(QStringLiteral("documentOcrProgressLabel"));
    QVERIFY(chandraProgress && chandraProgress->text().contains(QStringLiteral("cache")));

    document_ocr::Page majorityPage = *withChandra;
    const QRect matchingBox
        = majorityPage.modelResults.at(QStringLiteral("doctr")).paragraphs.first().lines.first().words.first().box;
    auto& originalWord
        = majorityPage.modelResults.at(QStringLiteral("tesseract")).paragraphs.first().lines.first().words.first();
    originalWord.box = matchingBox;
    originalWord.text = QStringLiteral("wrong");
    auto& editableWord = majorityPage.paragraphs.first().lines.first().words.first();
    editableWord.box = matchingBox;
    editableWord.text = QStringLiteral("wrong");
    auto& peroWord
        = majorityPage.modelResults.at(QStringLiteral("pero")).paragraphs.first().lines.first().words.first();
    peroWord.box = matchingBox;
    peroWord.text = QStringLiteral("alternativa");
    editor()->edited(majorityPage);
    window.requestDocumentOcrRecognition({ocrPageId}, document_ocr::OutputModel::DocTR, false);
    QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, 1, 20000);
    QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
    const auto afterLaterEngine = window.m_stages->documentOcrFilter()->pageData(ocrPageId);
    QVERIFY(afterLaterEngine);
    QCOMPARE(afterLaterEngine->paragraphs.first().lines.first().words.first().text, QStringLiteral("wrong"));
    QCOMPARE(afterLaterEngine->modelResults.at(QStringLiteral("tesseract"))
                 .paragraphs.first()
                 .lines.first()
                 .words.first()
                 .text,
             QStringLiteral("wrong"));
    document_ocr::Page restorePage = *withChandra;
    restorePage.revision = afterLaterEngine->revision;
    editor()->edited(restorePage);
  } else {
    qWarning("Skipping optional Chandra integration checks because python3 is unavailable.");
  }

  const PageId secondOcrPageId = window.allPages().pageAt(1).id();
  window.m_projectModifiedTimer.stop();
  int updatesBeforeNavigation = pageContextUpdateCount;
  old = editor();
  window.goToPage(secondOcrPageId);
  QTRY_VERIFY_WITH_TIMEOUT(pageContextUpdateCount > updatesBeforeNavigation, 20000);
  QVERIFY(old && editor() == old.data());
  QVERIFY(!window.m_projectModifiedTimer.isActive());
  QVERIFY(!window.m_stages->documentOcrFilter()->pageData(secondOcrPageId));

  const QByteArray noTextTesseractScript
      = "#!/bin/sh\n"
        "if [ \"$1\" = --list-langs ]; then printf 'List of available languages (1):\\nces\\n'; exit 0; fi\n"
        "cat >/dev/null\n"
        "printf '%s' '<html><body><div class=\"ocr_page\"></div></body></html>'\n";
  QVERIFY(writeExecutable(tesseractPath, noTextTesseractScript));
  window.requestDocumentOcrRecognition({secondOcrPageId}, document_ocr::OutputModel::Tesseract, false);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, 1, 20000);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, 0);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  const auto noTesseractPage = window.m_stages->documentOcrFilter()->pageData(secondOcrPageId);
  QVERIFY(noTesseractPage);
  QVERIFY(noTesseractPage->paragraphs.isEmpty());
  QCOMPARE(noTesseractPage->lastOcrAttempt, document_ocr::OcrAttemptStatus::NoText);
  QCOMPARE(document_ocr::modelAttemptStatus(*noTesseractPage, QStringLiteral("tesseract")),
           document_ocr::OcrAttemptStatus::NoText);

  updatesBeforeNavigation = pageContextUpdateCount;
  old = editor();
  window.goToPage(ocrPageId);
  QTRY_VERIFY_WITH_TIMEOUT(pageContextUpdateCount > updatesBeforeNavigation, 20000);
  QVERIFY(old && editor() == old.data());
  updatesBeforeNavigation = pageContextUpdateCount;
  old = editor();
  window.goToPage(secondOcrPageId);
  QTRY_VERIFY_WITH_TIMEOUT(pageContextUpdateCount > updatesBeforeNavigation, 20000);
  QVERIFY(old && editor() == old.data());
  auto* pageModelSelector = editor()->findChild<QComboBox*>(QStringLiteral("documentOcrModelSelector"));
  QVERIFY(pageModelSelector);
  QCOMPARE(pageModelSelector->currentData().toString(), QStringLiteral("doctr"));
  auto* noTextStatus = window.findChild<QLabel*>(QStringLiteral("documentOcrReviewStatus"));
  auto* recognizeDoctr = window.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizeDoctr"));
  QVERIFY(noTextStatus && recognizeDoctr);
  QVERIFY(noTextStatus->text().contains(QStringLiteral("Tesseract found no text")));
  QVERIFY(recognizeDoctr->isEnabled());
  window.requestDocumentOcrRecognition({secondOcrPageId}, document_ocr::OutputModel::DocTR, false);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, 1, 20000);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, 0);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  const auto doctrOnlyPage = window.m_stages->documentOcrFilter()->pageData(secondOcrPageId);
  QVERIFY(doctrOnlyPage);
  QCOMPARE(doctrOnlyPage->lastOcrAttempt, document_ocr::OcrAttemptStatus::NoText);
  QCOMPARE(document_ocr::modelAttemptStatus(*doctrOnlyPage, QStringLiteral("doctr")),
           document_ocr::OcrAttemptStatus::TextFound);
  QVERIFY(doctrOnlyPage->paragraphs.isEmpty());
  QVERIFY(doctrOnlyPage->modelResults.find(QStringLiteral("doctr")) != doctrOnlyPage->modelResults.end());
  QVERIFY(!doctrOnlyPage->outputModel);
  QCOMPARE(document_ocr::outputModelForPage(*doctrOnlyPage), document_ocr::OutputModel::DocTR);
  QVERIFY(document_ocr::hasCurrentOutputText(*doctrOnlyPage));
  const auto defaultDoctrStatus = document_ocr::Filter::thumbnailStatus(*doctrOnlyPage);
  QVERIFY(defaultDoctrStatus.doctrSelectedForOutput);
  QVERIFY(!defaultDoctrStatus.tesseractSelectedForOutput);

  const std::set<PageId> pagesForOutput{ocrPageId, secondOcrPageId};
  const auto useTesseract
      = window.m_stages->documentOcrFilter()->setOutputModelPages(pagesForOutput, document_ocr::OutputModel::Tesseract);
  QVERIFY(useTesseract.changed);
  QCOMPARE(useTesseract.pagesWithoutSelectedResult, std::size_t(1));
  const auto tesseractStatus
      = document_ocr::Filter::thumbnailStatus(*window.m_stages->documentOcrFilter()->pageData(ocrPageId));
  QVERIFY(tesseractStatus.tesseractSelectedForOutput);
  QVERIFY(!tesseractStatus.doctrSelectedForOutput);
  const auto useDoctr
      = window.m_stages->documentOcrFilter()->setOutputModelPages(pagesForOutput, document_ocr::OutputModel::DocTR);
  QVERIFY(useDoctr.changed);
  QCOMPARE(useDoctr.pagesWithoutSelectedResult, std::size_t(0));
  auto* tesseractOutput = window.findChild<QRadioButton*>(QStringLiteral("documentOcrOutputTesseract"));
  auto* doctrOutput = window.findChild<QRadioButton*>(QStringLiteral("documentOcrOutputDoctr"));
  QVERIFY(tesseractOutput && doctrOutput);
  QVERIFY(doctrOutput->isChecked());
  updatesBeforeNavigation = pageContextUpdateCount;
  old = editor();
  tesseractOutput->click();
  QTRY_VERIFY_WITH_TIMEOUT(pageContextUpdateCount > updatesBeforeNavigation, 20000);
  QVERIFY(old && editor() == old.data());
  auto selectedTesseract = window.m_stages->documentOcrFilter()->pageData(secondOcrPageId);
  QVERIFY(selectedTesseract && selectedTesseract->outputModel);
  QVERIFY(*selectedTesseract->outputModel == document_ocr::OutputModel::Tesseract);
  updatesBeforeNavigation = pageContextUpdateCount;
  old = editor();
  doctrOutput = window.findChild<QRadioButton*>(QStringLiteral("documentOcrOutputDoctr"));
  QVERIFY(doctrOutput && doctrOutput->isEnabled());
  doctrOutput->click();
  QTRY_VERIFY_WITH_TIMEOUT(pageContextUpdateCount > updatesBeforeNavigation, 20000);
  QVERIFY(old && editor() == old.data());
  auto selectedDoctr = window.m_stages->documentOcrFilter()->pageData(secondOcrPageId);
  QVERIFY(selectedDoctr && selectedDoctr->outputModel);
  QVERIFY(*selectedDoctr->outputModel == document_ocr::OutputModel::DocTR);

  auto* outputStatistics = window.findChild<QLabel*>(QStringLiteral("documentOcrConfirmationStats"));
  QVERIFY(outputStatistics);
  const QString outputStatisticsHtml = outputStatistics->text();
  QVERIFY(outputStatisticsHtml.contains(QStringLiteral("<th align=\"right\">Tesseract</th>")));
  QVERIFY(outputStatisticsHtml.contains(QStringLiteral("<a href=\"output-doctr\"")));
  QVERIFY(outputStatisticsHtml.contains(QStringLiteral("href=\"text-tesseract\"")));
  QVERIFY(outputStatisticsHtml.contains(QStringLiteral("href=\"text-doctr\"")));
  QVERIFY(outputStatisticsHtml.contains(QStringLiteral(">2</a>")));
  const auto appliedDoctr = stored();
  QVERIFY(appliedDoctr && appliedDoctr->outputModel);
  QCOMPARE(*appliedDoctr->outputModel, document_ocr::OutputModel::DocTR);
  QCOMPARE(document_ocr::outputParagraphs(*appliedDoctr).first().lines.first().words.first().text,
           QStringLiteral("alternativa"));
  const auto doctrStatus = document_ocr::Filter::thumbnailStatus(*appliedDoctr);
  QVERIFY(doctrStatus.tesseract && doctrStatus.doctr);
  QVERIFY(doctrStatus.doctrSelectedForOutput);
  QVERIFY(!doctrStatus.tesseractSelectedForOutput);

  updatesBeforeNavigation = pageContextUpdateCount;
  old = editor();
  window.goToPage(ocrPageId);
  QTRY_VERIFY_WITH_TIMEOUT(pageContextUpdateCount > updatesBeforeNavigation, 20000);
  QVERIFY(old && editor() == old.data());
  updatesBeforeNavigation = pageContextUpdateCount;
  old = editor();
  window.goToPage(secondOcrPageId);
  QTRY_VERIFY_WITH_TIMEOUT(pageContextUpdateCount > updatesBeforeNavigation, 20000);
  QVERIFY(old && editor() == old.data());
  pageModelSelector = editor()->findChild<QComboBox*>(QStringLiteral("documentOcrModelSelector"));
  QVERIFY(pageModelSelector);
  QCOMPARE(pageModelSelector->currentData().toString(), QStringLiteral("doctr"));
  updatesBeforeNavigation = pageContextUpdateCount;
  old = editor();
  window.goToPage(ocrPageId);
  QTRY_VERIFY_WITH_TIMEOUT(pageContextUpdateCount > updatesBeforeNavigation, 20000);
  QVERIFY(old && editor() == old.data());
  pageModelSelector = editor()->findChild<QComboBox*>(QStringLiteral("documentOcrModelSelector"));
  QVERIFY(pageModelSelector);
  QCOMPARE(pageModelSelector->currentData().toString(), QStringLiteral("doctr"));

  const auto beforeCompare = stored();
  QVERIFY(beforeCompare);
  QVERIFY(document_ocr::Filter::thumbnailStatus(*beforeCompare).ocrComparisonNeeded);
  QVERIFY(outputStatistics->text().contains(QStringLiteral("href=\"comparison-needed\"")));
  auto* compareOcr = editor()->findChild<QPushButton*>(QStringLiteral("documentOcrCompareResults"));
  QVERIFY(compareOcr && compareOcr->isEnabled());
  compareOcr->click();
  auto* comparisonDialog = editor()->findChild<QDialog*>(QStringLiteral("documentOcrComparisonDialog"));
  QVERIFY(comparisonDialog);
  const auto afterCompare = stored();
  QVERIFY(afterCompare && afterCompare->comparisonReview);
  QVERIFY(afterCompare->revision > beforeCompare->revision);
  QVERIFY(afterCompare->comparisonReview->pendingDifferences > 0);
  QVERIFY(outputStatistics->text().contains(QStringLiteral("href=\"comparison-pending\"")));
  QVERIFY(!outputStatistics->text().contains(QStringLiteral("href=\"comparison-needed\"")));
  comparisonDialog->reject();

  const QByteArray partialScript
      = "#!/bin/sh\n"
        "image=\"$1\"\n"
        "output=\"$3\"\n"
        "set -- $(od -An -tu4 --endian=big -N8 -j16 \"$image\")\n"
        "width=\"$1\"\n"
        "height=\"$2\"\n"
        "printf '%s' '{\"doctr_info\":{\"version\":\"test\",\"detection_model\":\"det\","
        "\"recognition_model\":\"cs\"},\"pages\":[{\"dimensions\":['\"$height\"','\"$width\"'],"
        "\"blocks\":[{\"geometry\":[[0,0],[0.5,0.5]],\"lines\":[{\"geometry\":[[0,0],[0.5,0.5]],"
        "\"words\":[{\"value\":\"paragraph-update\",\"confidence\":0.9,"
        "\"geometry\":[[0,0],[0.5,0.5]]}]}]}]}]}' > \"$output\"\n";
  QVERIFY(writeExecutable(tools.doctr, partialScript));
  auto* modelSelector = editor()->findChild<QComboBox*>(QStringLiteral("documentOcrModelSelector"));
  auto* paragraphSelector = editor()->findChild<QComboBox*>(QStringLiteral("documentOcrParagraphs"));
  auto* recognizeParagraph = window.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizeParagraph"));
  QVERIFY(modelSelector && paragraphSelector && recognizeParagraph);
  modelSelector->setCurrentIndex(1);
  paragraphSelector->setCurrentIndex(0);
  QVERIFY(recognizeParagraph->isEnabled());
  QTimer::singleShot(0, &window, [] {
    if (auto* messageBox = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
      messageBox->button(QMessageBox::Yes)->click();
    }
  });
  updatesBeforeNavigation = pageContextUpdateCount;
  old = editor();
  recognizeParagraph->click();
  QTRY_VERIFY_WITH_TIMEOUT(pageContextUpdateCount > updatesBeforeNavigation, 20000);
  QVERIFY(old && editor() == old.data());
  auto* partialStatus = window.findChild<QLabel*>(QStringLiteral("documentOcrStatus"));
  QVERIFY(partialStatus && partialStatus->text().contains(QStringLiteral("updated"), Qt::CaseInsensitive));
  const auto afterPartial = stored();
  QVERIFY(afterPartial);
  QVERIFY(!afterPartial->comparisonReview);
  QVERIFY(document_ocr::Filter::thumbnailStatus(*afterPartial).ocrComparisonNeeded);
  QCOMPARE(afterPartial->paragraphs.first().lines.first().words.first().text, QStringLiteral("Opravené"));
  const auto& partialDoctr = afterPartial->modelResults.at(QStringLiteral("doctr"));
  QCOMPARE(partialDoctr.paragraphs.size(), 2);
  QCOMPARE(partialDoctr.paragraphs.first().lines.first().words.first().text, QStringLiteral("paragraph-update"));
  const QRect previousParagraphBox = afterDoctrBatch->modelResults.at(QStringLiteral("doctr")).paragraphs.first().box;
  QCOMPARE(partialDoctr.paragraphs.first().box,
           QRect(previousParagraphBox.topLeft(),
                 QSize((previousParagraphBox.width() + 1) / 2, (previousParagraphBox.height() + 1) / 2)));
  QCOMPARE(partialDoctr.paragraphs.last().lines.first().words.first().text, QStringLiteral("other-block"));

  const QString emptyJson = QStringLiteral(R"({"pages":[{"dimensions":[%1,%2],"blocks":[]}]})")
                                .arg(page->rasterSize.height())
                                .arg(page->rasterSize.width());
  QVERIFY(writeExecutable(tools.doctr, "#!/bin/sh\nprintf '%s' '" + emptyJson.toUtf8() + "' > \"$3\"\n"));
  updatesBeforeNavigation = pageContextUpdateCount;
  old = editor();
  doctrButton->click();
  QTRY_VERIFY_WITH_TIMEOUT(pageContextUpdateCount > updatesBeforeNavigation, 20000);
  QVERIFY(old && editor() == old.data());
  auto* status = window.findChild<QLabel*>(QStringLiteral("documentOcrStatus"));
  QVERIFY(status && status->text().contains(QStringLiteral("found no text")));
  const auto afterEmpty = stored();
  QVERIFY(afterEmpty);
  QCOMPARE(afterEmpty->paragraphs.first().lines.first().words.first().text, QStringLiteral("Opravené"));
  QCOMPARE(afterEmpty->modelResults.at(QStringLiteral("doctr")).paragraphs.first().lines.first().words.first().text,
           QString("paragraph-update"));

  QVERIFY(writeExecutable(tools.doctr, "#!/bin/sh\necho 'test docTR failure' >&2\nexit 17\n"));
  doctrButton = window.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizeDoctr"));
  QVERIFY(doctrButton && doctrButton->isEnabled());
  updatesBeforeNavigation = pageContextUpdateCount;
  old = editor();
  doctrButton->click();
  QTRY_VERIFY_WITH_TIMEOUT(pageContextUpdateCount > updatesBeforeNavigation, 20000);
  QVERIFY(old && editor() == old.data());
  status = window.findChild<QLabel*>(QStringLiteral("documentOcrStatus"));
  QVERIFY(status && status->text().contains(QStringLiteral("test docTR failure")));
  const auto afterFailure = stored();
  QVERIFY(afterFailure);
  QCOMPARE(afterFailure->paragraphs.first().lines.first().words.first().text, QStringLiteral("Opravené"));
  QCOMPARE(afterFailure->modelResults.at(QStringLiteral("doctr")).paragraphs.first().lines.first().words.first().text,
           QString("paragraph-update"));

  old = editor();
  window.openProject(projectPath);
  QTRY_VERIFY_WITH_TIMEOUT(old.isNull() && window.m_workerThreadPool->isIdle(), 10000);
  window.filterList->selectRow(window.m_stages->documentOcrFilterIdx());
  QTRY_VERIFY_WITH_TIMEOUT(editor(), 10000);
  const auto reopened = stored();
  QVERIFY(reopened);
  QCOMPARE(reopened->paragraphs.first().lines.first().words.first().text, QStringLiteral("Opravené"));
  const auto restoredDoctr = reopened->modelResults.find(QStringLiteral("doctr"));
  QVERIFY(restoredDoctr != reopened->modelResults.end());
  QCOMPARE(restoredDoctr->second.recognitionModel, QString("cs"));
  QCOMPARE(restoredDoctr->second.paragraphs.first().lines.first().words.first().text, QString("paragraph-update"));
#endif
}

void TestMainWindowAsync::documentOcrCancellation_data() {
  QTest::addColumn<int>("model");
  QTest::addColumn<QString>("buttonName");
  QTest::addColumn<QString>("modelId");
  QTest::newRow("tesseract") << int(document_ocr::OutputModel::Tesseract) << QStringLiteral("documentOcrRecognizePage")
                             << QStringLiteral("tesseract");
  QTest::newRow("doctr") << int(document_ocr::OutputModel::DocTR) << QStringLiteral("documentOcrRecognizeDoctr")
                         << QStringLiteral("doctr");
  QTest::newRow("pero") << int(document_ocr::OutputModel::Pero) << QStringLiteral("documentOcrRecognizePero")
                        << QStringLiteral("pero");
}

void TestMainWindowAsync::documentOcrCancellation() {
#if defined(Q_OS_WIN)
  QSKIP("The fixture uses a POSIX executable script.");
#else
  QFETCH(int, model);
  QFETCH(QString, buttonName);
  QFETCH(QString, modelId);
  const auto ocrModel = static_cast<document_ocr::OutputModel>(model);
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString executable = directory.filePath(QStringLiteral("fake-ocr"));
  const QString logPath = directory.filePath(QStringLiteral("calls"));
  const QString slowPath = directory.filePath(QStringLiteral("slow"));
  const QString readyPath = directory.filePath(QStringLiteral("ready"));
  const auto pythonString = [](const QString& value) {
    const QByteArray json = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
    return json.mid(1, json.size() - 2);
  };
  QFile script(executable);
  QVERIFY(script.open(QIODevice::WriteOnly));
  const QByteArray contents
      = "#!/usr/bin/env python3\n"
        "import json, pathlib, struct, sys, time\n"
        "if '--list-langs' in sys.argv:\n"
        "    print('List of available languages (1):\\nces')\n"
        "    sys.exit(0)\n"
        "log = pathlib.Path(" + pythonString(logPath) + ")\n"
        "with log.open('a') as f: f.write('x')\n"
        "count = log.stat().st_size\n"
        "if count == int(pathlib.Path(" + pythonString(slowPath) + ").read_text()):\n"
        "    pathlib.Path(" + pythonString(readyPath) + ").write_text('ready')\n"
        "    while True: time.sleep(0.1)\n"
        "if sys.argv[1] == 'stdin':\n"
        "    sys.stdin.buffer.read()\n"
        "    print('<html><body><div class=\"ocr_page\"><div class=\"ocr_carea\">"
        "<p class=\"ocr_par\" title=\"bbox 10 10 80 40\"><span class=\"ocr_line\" title=\"bbox 10 10 80 40\">"
        "<span class=\"ocrx_word\" title=\"bbox 10 10 80 40\">text</span>"
        "</span></p></div></div></body></html>')\n"
        "else:\n"
        "    with open(sys.argv[1], 'rb') as f: width, height = struct.unpack('>II', f.read(24)[16:24])\n"
        "    word = {'value':'text', 'confidence':0.9, 'geometry':[[0.1,0.1],[0.5,0.5]]}\n"
        "    line = {'geometry':[[0.1,0.1],[0.5,0.5]], 'words':[word]}\n"
        "    block = {'geometry':[[0.1,0.1],[0.5,0.5]], 'lines':[line]}\n"
        "    result = {'pages':[{'dimensions':[height,width], 'blocks':[block]}]}\n"
        "    pathlib.Path(sys.argv[sys.argv.index('--output')+1]).write_text(json.dumps(result))\n";
  QCOMPARE(script.write(contents), qint64(contents.size()));
  script.close();
  QVERIFY(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
  const auto writeFile = [](const QString& path, const QByteArray& data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
  };
  QVERIFY(writeFile(slowPath, "1"));
  const ExternalToolSettings originalTools = ApplicationSettings::getInstance().getExternalToolSettings();
  struct RestoreTools {
    ExternalToolSettings original;
    ~RestoreTools() { ApplicationSettings::getInstance().setExternalToolSettings(original); }
  } restoreTools{originalTools};
  ExternalToolSettings tools = originalTools;
  tools.tesseract = executable;
  tools.doctr = executable;
  tools.pero = executable;
  tools.peroConfig = directory.filePath(QStringLiteral("config.ini"));
  tools.peroDevice = QStringLiteral("cpu");
  QVERIFY(writeFile(tools.peroConfig, ""));
  QVERIFY(ApplicationSettings::getInstance().setExternalToolSettings(tools));
  QImage scan(240, 320, QImage::Format_RGB32);
  scan.fill(Qt::white);
  std::vector<ImageInfo> images;
  for (int i = 1; i <= 3; ++i) {
    const QString path = directory.filePath(QStringLiteral("page-%1.png").arg(i));
    QVERIFY(scan.save(path));
    images.emplace_back(ImageId(core::toFileSystemPath(path)), ImageMetadata(scan.size(), Dpi(300, 300)), 1, false,
                        false);
  }
  MainWindow window;
  window.show();
  window.switchToNewProject(std::make_shared<ProjectPages>(images, Qt::LeftToRight),
                            core::toFileSystemPath(directory.path()));
  window.filterList->selectRow(window.m_stages->documentOcrFilterIdx());
  QTRY_VERIFY_WITH_TIMEOUT(window.findChild<document_ocr::Editor*>(), 20000);
  const PageSequence pages(window.newPageSelectionAccessor().allPages());
  QCOMPARE(pages.numPages(), 3);
  const PageId first = pages.pageAt(0).id();
  const PageId second = pages.pageAt(1).id();
  const PageId third = pages.pageAt(2).id();
  auto* recognize = window.findChild<QPushButton*>(buttonName);
  auto* cancel = window.findChild<QPushButton*>(QStringLiteral("documentOcrCancelRecognition"));
  QVERIFY(recognize && recognize->isEnabled() && cancel);
  recognize->click();
  QVERIFY(cancel->isEnabled() && !cancel->isHidden());
  cancel->click();
  QTRY_VERIFY_WITH_TIMEOUT(!window.m_waitingForCancelledTasks && window.m_workerThreadPool->isIdle()
                               && window.findChild<document_ocr::Editor*>()
                               && window.findChild<document_ocr::Editor*>()->isEnabled(),
                           20000);
  QVERIFY(!QFileInfo::exists(logPath));
  recognize = window.findChild<QPushButton*>(buttonName);
  QVERIFY(recognize && recognize->isEnabled());
  recognize->click();
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(readyPath), 20000);
  QVERIFY(cancel->isEnabled() && !cancel->isHidden());
  cancel->click();
  QTRY_VERIFY_WITH_TIMEOUT(!window.m_waitingForCancelledTasks && window.m_workerThreadPool->isIdle()
                               && window.findChild<document_ocr::Editor*>()
                               && window.findChild<document_ocr::Editor*>()->isEnabled(),
                           20000);
  QVERIFY(!window.m_stages->documentOcrFilter()->pageData(first));
  QVERIFY(cancel->isHidden());

  QVERIFY(writeFile(slowPath, "0"));
  QVERIFY(writeFile(logPath, ""));
  window.requestDocumentOcrRecognition({second}, ocrModel, false);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_documentOcrRecognitionPages.empty(), 20000);
  const auto previous = window.m_stages->documentOcrFilter()->pageData(second);
  QVERIFY(previous && previous->modelResults.count(modelId) == 1);
  const auto previousRevision = previous->revision;
  QVERIFY(QFile::remove(readyPath));
  QVERIFY(writeFile(logPath, ""));
  QVERIFY(writeFile(slowPath, "2"));
  window.requestDocumentOcrRecognition({first, second, third}, ocrModel, false);
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(readyPath), 30000);
  QCOMPARE(window.m_documentOcrRecognitionCompleted, 1);
  QVERIFY(cancel->isEnabled() && !cancel->isHidden());
  cancel->click();
  QTRY_VERIFY_WITH_TIMEOUT(window.m_documentOcrRecognitionPages.empty(), 20000);
  QVERIFY(window.m_documentOcrRecognitionCancelled);
  QCOMPARE(QFileInfo(logPath).size(), qint64(2));
  const auto completed = window.m_stages->documentOcrFilter()->pageData(first);
  const auto interrupted = window.m_stages->documentOcrFilter()->pageData(second);
  QVERIFY(completed && completed->modelResults.count(modelId) == 1);
  QVERIFY(interrupted && interrupted->revision == previousRevision && interrupted->modelResults.count(modelId) == 1);
  QVERIFY(!window.m_stages->documentOcrFilter()->pageData(third));
  QVERIFY(writeFile(slowPath, "0"));
  QVERIFY(writeFile(logPath, ""));
  window.requestDocumentOcrRecognition({first, second, third}, ocrModel, true);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_documentOcrRecognitionPages.empty(), 30000);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, 2);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  QCOMPARE(QFileInfo(logPath).size(), qint64(1));
  const auto resumed = window.m_stages->documentOcrFilter()->pageData(third);
  QVERIFY(resumed && resumed->modelResults.count(modelId) == 1);
  if (ocrModel != document_ocr::OutputModel::Pero) {
    auto* editor = window.findChild<document_ocr::Editor*>();
    QVERIFY(editor);
    QSignalSpy refreshed(editor, &document_ocr::Editor::pageControlsChanged);
    window.reloadRequested();
    QTRY_VERIFY_WITH_TIMEOUT(refreshed.count() > 0 && editor->isEnabled(), 20000);
    QVERIFY(QFile::remove(readyPath));
    QVERIFY(writeFile(logPath, ""));
    QVERIFY(writeFile(slowPath, "1"));
    auto* pageGroup = window.findChild<CollapsibleGroupBox*>(QStringLiteral("documentOcrPageGroup"));
    QVERIFY(pageGroup);
    pageGroup->setCollapsed(true);
    if (ocrModel == document_ocr::OutputModel::Tesseract) {
      editor->recognizeParagraph(0, QStringLiteral("ces"));
    } else {
      editor->recognizeDoctrParagraph(0);
    }
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(readyPath), 20000);
    QVERIFY(cancel->isVisible() && cancel->isEnabled());
    cancel->click();
    QTRY_VERIFY_WITH_TIMEOUT(!window.m_waitingForCancelledTasks && window.m_workerThreadPool->isIdle()
                                 && window.findChild<document_ocr::Editor*>()
                                 && window.findChild<document_ocr::Editor*>()->isEnabled(),
                             20000);
    pageGroup->setCollapsed(false);
    const auto afterParagraph = window.m_stages->documentOcrFilter()->pageData(first);
    QVERIFY(afterParagraph && afterParagraph->revision == completed->revision);
  }
  const QString projectPath = directory.filePath(QStringLiteral("cancel.ScanTailor"));
  QVERIFY(window.saveProjectWithFeedback(core::toFileSystemPath(projectPath)));
  QPointer<document_ocr::Editor> oldEditor(window.findChild<document_ocr::Editor*>());
  window.openProject(projectPath);
  QTRY_VERIFY_WITH_TIMEOUT(
      oldEditor.isNull() && !window.m_waitingForCancelledTasks && window.m_workerThreadPool->isIdle(), 20000);
  const PageId reopenedFirst = window.newPageSelectionAccessor().allPages().pageAt(0).id();
  const auto persisted = window.m_stages->documentOcrFilter()->pageData(reopenedFirst);
  QVERIFY(persisted && persisted->modelResults.count(modelId) == 1);
#endif
}

void TestMainWindowAsync::documentOcrChandraBatchCombinesPages() {
#if defined(Q_OS_WIN)
  QSKIP("The fixture uses a POSIX executable script.");
#else
  if (QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty()) {
    QSKIP("Python 3 is required for the optional Chandra client.");
  }
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString fakeSsh = directory.filePath(QStringLiteral("ssh"));
  const QString sshLog = directory.filePath(QStringLiteral("ssh-invocations"));
  const QByteArray sshLogLiteral = QJsonDocument(QJsonArray{sshLog}).toJson(QJsonDocument::Compact);
  QFile script(fakeSsh);
  QVERIFY(script.open(QIODevice::WriteOnly));
  const QByteArray scriptText
      = "#!/usr/bin/env python3\n"
        "import json, sys\n"
        "with open(" + sshLogLiteral
        + "[0], 'a') as log:\n"
          "    log.write('x')\n"
        "json.loads(sys.stdin.readline())\n"
        "print(json.dumps({'ok':True,'need_worker':False}), flush=True)\n"
        "request = json.loads(sys.stdin.readline())\n"
        "bundle = {'markdown':'page text', 'html':'<p>page text</p>', 'chunks':[], 'images':{}, "
        "'metadata':{'image_sha256':request['sha256'],'identity':{'revision':'test'}}}\n"
        "print(json.dumps({'ok':True,'hit':True,'bundle':bundle}), flush=True)\n";
  QCOMPARE(script.write(scriptText), qint64(scriptText.size()));
  script.close();
  QVERIFY(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
  const QByteArray previousPath = qgetenv("PATH");
  struct RestorePath {
    QByteArray path;
    ~RestorePath() { qputenv("PATH", path); }
  } restorePath{previousPath};
  qputenv("PATH", directory.path().toUtf8() + ':' + previousPath);

  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const ExternalToolSettings originalTools = settings.getExternalToolSettings();
  struct RestoreTools {
    ApplicationSettings& settings;
    ExternalToolSettings tools;
    ~RestoreTools() { settings.setExternalToolSettings(tools); }
  } restoreTools{settings, originalTools};
  ExternalToolSettings tools = originalTools;
  tools.chandraHost = QStringLiteral("fake-host");
  tools.chandraProject = QStringLiteral("/fake/project");
  QVERIFY(settings.setExternalToolSettings(tools));
  QImage first(240, 320, QImage::Format_RGB32);
  first.fill(Qt::white);
  QImage second(240, 320, QImage::Format_RGB32);
  second.fill(Qt::lightGray);
  const QString firstPath = directory.filePath(QStringLiteral("page-1.png"));
  const QString secondPath = directory.filePath(QStringLiteral("page-2.png"));
  QVERIFY(first.save(firstPath));
  QVERIFY(second.save(secondPath));
  const std::vector<ImageInfo> images{ImageInfo(ImageId(core::toFileSystemPath(firstPath)),
                                                ImageMetadata(first.size(), Dpi(300, 300)), 1, false, false),
                                      ImageInfo(ImageId(core::toFileSystemPath(secondPath)),
                                                ImageMetadata(second.size(), Dpi(300, 300)), 1, false, false)};
  MainWindow window;
  window.show();
  window.switchToNewProject(std::make_shared<ProjectPages>(images, Qt::LeftToRight),
                            core::toFileSystemPath(directory.path()));
  window.filterList->selectRow(window.m_stages->documentOcrFilterIdx());
  QTRY_VERIFY_WITH_TIMEOUT(window.findChild<document_ocr::Editor*>(), 20000);
  const PageSequence pageSequence(window.newPageSelectionAccessor().allPages());
  std::set<PageId> allPageIds;
  for (const PageInfo& page : pageSequence) {
    allPageIds.insert(page.id());
  }
  QVERIFY(allPageIds.size() >= 2);
  PageId firstId = pageSequence.pageAt(0).id();
  PageId secondId = pageSequence.pageAt(1).id();
  window.requestDocumentOcrRecognition(allPageIds, document_ocr::OutputModel::Tesseract, false, true);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, static_cast<int>(allPageIds.size()), 30000);
  QVERIFY2(window.m_documentOcrRecognitionFailed == 0, qPrintable(window.QMainWindow::statusBar()->currentMessage()));
  QCOMPARE(QFileInfo(sshLog).size(), qint64(allPageIds.size()));
  QFile document(directory.filePath(QStringLiteral("chandra/document.md")));
  QVERIFY2(
      document.open(QIODevice::ReadOnly),
      qPrintable(QStringLiteral("full=%1 skipped=%2 last=%3 files=%4")
                     .arg(window.m_documentOcrChandraFullProject)
                     .arg(window.m_documentOcrRecognitionSkipped)
                     .arg(window.m_documentOcrChandraLastCompletion,
                          QDir(directory.filePath(QStringLiteral("chandra"))).entryList().join(QLatin1Char(',')))));
  const QByteArray text = document.readAll();
  document.close();
  const QByteArray firstName
      = QFileInfo(core::toQString(window.m_outFileNameGen.filePathFor(firstId))).completeBaseName().toUtf8();
  const QByteArray secondName
      = QFileInfo(core::toQString(window.m_outFileNameGen.filePathFor(secondId))).completeBaseName().toUtf8();
  QVERIFY(text.indexOf(firstName) >= 0);
  QVERIFY(text.indexOf(secondName) > text.indexOf(firstName));
  const auto secondPage = window.m_stages->documentOcrFilter()->pageData(secondId);
  QVERIFY(secondPage && secondPage->modelResults.count(QStringLiteral("chandra")) == 1);

  const auto recognizeThroughDialog = [&window](const bool skip, bool& defaultChecked) {
    bool submitted = false;
    QTimer submit;
    submit.setSingleShot(true);
    connect(&submit, &QTimer::timeout, &window, [&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      if (!dialog) {
        return;
      }
      auto* checkbox = dialog->findChild<QCheckBox*>(QStringLiteral("documentOcrSkipExistingResults"));
      auto* allPages = dialog->findChild<QRadioButton*>(QStringLiteral("documentOcrScope1"));
      auto* buttons = dialog->findChild<QDialogButtonBox*>();
      if (!checkbox || !allPages || !buttons || !buttons->button(QDialogButtonBox::Ok)) {
        dialog->reject();
        return;
      }
      defaultChecked = checkbox->isChecked();
      checkbox->setChecked(skip);
      allPages->setChecked(true);
      submitted = true;
      buttons->button(QDialogButtonBox::Ok)->click();
    });
    QTimer watchdog;
    watchdog.setSingleShot(true);
    connect(&watchdog, &QTimer::timeout, &window, [] {
      if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
        dialog->reject();
      }
    });
    submit.start(0);
    watchdog.start(5000);
    window.showDocumentOcrChandraRecognitionDialog();
    return submitted;
  };
  bool defaultChecked = false;
  QVERIFY(recognizeThroughDialog(true, defaultChecked));
  QVERIFY(defaultChecked);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, static_cast<int>(allPageIds.size()), 30000);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, static_cast<int>(allPageIds.size()));
  QCOMPARE(QFileInfo(sshLog).size(), qint64(allPageIds.size()));
  QVERIFY(document.open(QIODevice::ReadOnly));
  QCOMPARE(document.readAll(), text);
  document.close();

  const QString projectPath = directory.filePath(QStringLiteral("chandra-test.ScanTailor"));
  QVERIFY(window.saveProjectWithFeedback(core::toFileSystemPath(projectPath)));
  QPointer<document_ocr::Editor> previousEditor(window.findChild<document_ocr::Editor*>());
  window.openProject(projectPath);
  QTRY_VERIFY_WITH_TIMEOUT(previousEditor.isNull() && window.m_workerThreadPool->isIdle(), 20000);
  window.filterList->selectRow(window.m_stages->documentOcrFilterIdx());
  QTRY_VERIFY_WITH_TIMEOUT(window.findChild<document_ocr::Editor*>(), 20000);
  const PageSequence reopenedSequence(window.newPageSelectionAccessor().allPages());
  allPageIds.clear();
  for (const PageInfo& reopenedPage : reopenedSequence) {
    allPageIds.insert(reopenedPage.id());
  }
  QVERIFY(allPageIds.size() >= 2);
  firstId = reopenedSequence.pageAt(0).id();
  secondId = reopenedSequence.pageAt(1).id();
  QCOMPARE(QFileInfo(core::toQString(window.m_outFileNameGen.filePathFor(firstId))).completeBaseName().toUtf8(),
           firstName);
  QCOMPARE(QFileInfo(core::toQString(window.m_outFileNameGen.filePathFor(secondId))).completeBaseName().toUtf8(),
           secondName);
  defaultChecked = false;
  QVERIFY(recognizeThroughDialog(true, defaultChecked));
  QVERIFY(defaultChecked);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, static_cast<int>(allPageIds.size()), 30000);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, static_cast<int>(allPageIds.size()));
  QCOMPARE(QFileInfo(sshLog).size(), qint64(allPageIds.size()));
  QVERIFY(document.open(QIODevice::ReadOnly));
  QCOMPARE(document.readAll(), text);
  document.close();

  const QString firstMarkdown = QDir(directory.filePath(QStringLiteral("chandra")))
                                    .filePath(QStringLiteral("%1/%1.md").arg(QString::fromUtf8(firstName)));
  QFile changedMarkdown(firstMarkdown);
  QVERIFY(changedMarkdown.open(QIODevice::WriteOnly | QIODevice::Truncate));
  QCOMPARE(changedMarkdown.write("manual edit"), qint64(11));
  changedMarkdown.close();
  window.requestDocumentOcrRecognition(allPageIds, document_ocr::OutputModel::Tesseract, true, true);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, static_cast<int>(allPageIds.size()), 30000);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 1);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, static_cast<int>(allPageIds.size()) - 1);
  QCOMPARE(QFileInfo(sshLog).size(), qint64(allPageIds.size()));
  QVERIFY(changedMarkdown.open(QIODevice::ReadOnly));
  QCOMPARE(changedMarkdown.readAll(), QByteArrayLiteral("manual edit"));
  changedMarkdown.close();
  QVERIFY(document.open(QIODevice::ReadOnly));
  QCOMPARE(document.readAll(), text);
  document.close();
  for (auto* warning : window.findChildren<QMessageBox*>()) {
    if (warning->windowTitle() == QStringLiteral("Chandra OCR incomplete")) {
      warning->accept();
    }
  }

  defaultChecked = false;
  QVERIFY(recognizeThroughDialog(false, defaultChecked));
  QVERIFY(defaultChecked);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, static_cast<int>(allPageIds.size()), 30000);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, 0);
  QCOMPARE(QFileInfo(sshLog).size(), qint64(allPageIds.size() * 2));
  QVERIFY(changedMarkdown.open(QIODevice::ReadOnly));
  QCOMPARE(changedMarkdown.readAll(), QByteArrayLiteral("page text"));
  changedMarkdown.close();
  const QDir backups(directory.filePath(QStringLiteral("chandra/.scantailor-chandra-backups")));
  const QStringList backupDirs
      = backups.entryList({QString::fromUtf8(firstName) + QStringLiteral("-*")}, QDir::Dirs | QDir::NoDotAndDotDot);
  QCOMPARE(backupDirs.size(), 1);
  QFile backup(
      backups.filePath(backupDirs.first() + QLatin1Char('/') + QString::fromUtf8(firstName) + QStringLiteral(".md")));
  QVERIFY(backup.open(QIODevice::ReadOnly));
  QCOMPARE(backup.readAll(), QByteArrayLiteral("manual edit"));
  backup.close();

  QVERIFY(QFile::remove(firstMarkdown));
  window.requestDocumentOcrRecognition(allPageIds, document_ocr::OutputModel::Tesseract, true, true);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, static_cast<int>(allPageIds.size()), 30000);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 1);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, static_cast<int>(allPageIds.size()) - 1);
  QCOMPARE(QFileInfo(sshLog).size(), qint64(allPageIds.size() * 2));
  QVERIFY(!QFileInfo::exists(firstMarkdown));
  bool unavailableWarning = false;
  for (auto* warning : window.findChildren<QMessageBox*>()) {
    if (warning->isVisible() && warning->windowTitle() == QStringLiteral("Chandra OCR incomplete")) {
      QVERIFY(warning->detailedText().contains(QStringLiteral("unavailable")));
      unavailableWarning = true;
      warning->accept();
    }
  }
  QVERIFY(unavailableWarning);
  window.requestDocumentOcrRecognition(allPageIds, document_ocr::OutputModel::Tesseract, false, true);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, static_cast<int>(allPageIds.size()), 30000);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  QCOMPARE(QFileInfo(sshLog).size(), qint64(allPageIds.size() * 3));
  QVERIFY(QFileInfo::exists(firstMarkdown));

  auto firstPage = window.m_stages->documentOcrFilter()->pageData(firstId);
  QVERIFY(firstPage && firstPage->modelResults.count(QStringLiteral("chandra")) == 1);
  QVERIFY(window.m_thumbSequence->selectionLeader().id() == firstId);
  auto* editor = window.findChild<document_ocr::Editor*>();
  QVERIFY(editor);
  firstPage->modelResults.at(QStringLiteral("chandra")).geometryKey = QByteArrayLiteral("outdated");
  editor->edited(*firstPage);
  window.requestDocumentOcrRecognition(allPageIds, document_ocr::OutputModel::Tesseract, true, true);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, static_cast<int>(allPageIds.size()), 30000);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, static_cast<int>(allPageIds.size()) - 1);
  QCOMPARE(QFileInfo(sshLog).size(), qint64(allPageIds.size() * 3 + 1));
  QVERIFY(document.open(QIODevice::ReadOnly));
  QCOMPARE(document.readAll(), text);
  document.close();

  const QString readyPath = directory.filePath(QStringLiteral("ssh-ready"));
  const QString stoppedPath = directory.filePath(QStringLiteral("ssh-stopped"));
  QVERIFY(script.open(QIODevice::WriteOnly | QIODevice::Truncate));
  const QByteArray slowScript
      = "#!/usr/bin/env python3\n"
        "import json, pathlib, signal, sys, time\n"
        "def stop(*args):\n"
        "    pathlib.Path(" + QByteArray("'") + stoppedPath.toUtf8() + QByteArray("')") + ".write_text('stopped')\n"
        "    sys.exit(0)\n"
        "signal.signal(signal.SIGTERM, stop)\n"
        "json.loads(sys.stdin.readline())\n"
        "print(json.dumps({'ok':True,'need_worker':False}), flush=True)\n"
        "json.loads(sys.stdin.readline())\n"
        "print(json.dumps({'ok':True,'hit':False}), flush=True)\n"
        "json.loads(sys.stdin.readline())\n"
        "pathlib.Path(" + QByteArray("'") + readyPath.toUtf8() + QByteArray("')") + ".write_text('ready')\n"
        "while True: time.sleep(1)\n";
  QCOMPARE(script.write(slowScript), qint64(slowScript.size()));
  script.close();
  window.requestDocumentOcrRecognition({firstId, secondId}, document_ocr::OutputModel::Tesseract, false, true);
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(readyPath), 20000);
  auto* cancel = window.findChild<QPushButton*>(QStringLiteral("documentOcrCancelRecognition"));
  QVERIFY(cancel && cancel->isEnabled());
  cancel->click();
  QTRY_VERIFY_WITH_TIMEOUT(window.m_documentOcrRecognitionPages.empty(), 20000);
  QVERIFY(window.m_documentOcrRecognitionCancelled);
  QVERIFY(QFileInfo::exists(stoppedPath));
  QVERIFY(document.open(QIODevice::ReadOnly));
  QCOMPARE(document.readAll(), text);
  document.close();

  QByteArray noTextScript = scriptText;
  noTextScript.replace("'markdown':'page text'", "'markdown':''");
  QVERIFY(script.open(QIODevice::WriteOnly | QIODevice::Truncate));
  QCOMPARE(script.write(noTextScript), qint64(noTextScript.size()));
  script.close();
  window.requestDocumentOcrRecognition(allPageIds, document_ocr::OutputModel::Tesseract, false, true);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, static_cast<int>(allPageIds.size()), 30000);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  const auto emptyPage = window.m_stages->documentOcrFilter()->pageData(firstId);
  QVERIFY(emptyPage);
  QVERIFY(emptyPage->modelResults.at(QStringLiteral("chandra")).markdown.isEmpty());
  QCOMPARE(document_ocr::modelAttemptStatus(*emptyPage, QStringLiteral("chandra")),
           document_ocr::OcrAttemptStatus::NoText);
  const qint64 beforeEmptySkip = QFileInfo(sshLog).size();
  window.requestDocumentOcrRecognition(allPageIds, document_ocr::OutputModel::Tesseract, true, true);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, static_cast<int>(allPageIds.size()), 30000);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, static_cast<int>(allPageIds.size()));
  QCOMPARE(QFileInfo(sshLog).size(), beforeEmptySkip);
#endif
}

void TestMainWindowAsync::documentOcrChandraRemoteEndToEnd() {
  const QString host = qEnvironmentVariable("SCANTAILOR_TEST_CHANDRA_HOST");
  const QString remoteProject = qEnvironmentVariable("SCANTAILOR_TEST_CHANDRA_PROJECT");
  const QString imagePath = qEnvironmentVariable("SCANTAILOR_TEST_CHANDRA_IMAGE");
  if (host.isEmpty() || remoteProject.isEmpty() || imagePath.isEmpty()) {
    QSKIP("Set SCANTAILOR_TEST_CHANDRA_HOST, _PROJECT and _IMAGE for the remote GPU integration test.");
  }
  if (qEnvironmentVariableIsSet("SCANTAILOR_TEST_CHANDRA_LINK_PROCESS")) {
    QVERIFY(QFileInfo(QCoreApplication::applicationFilePath()).isSymLink());
  }
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QFile file(imagePath);
  QVERIFY(file.open(QIODevice::ReadOnly));
  const QImage scan = TiffReader::readImage(file);
  QVERIFY(!scan.isNull());

  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const ExternalToolSettings originalTools = settings.getExternalToolSettings();
  struct RestoreTools {
    ApplicationSettings& settings;
    ExternalToolSettings tools;
    ~RestoreTools() { settings.setExternalToolSettings(tools); }
  } restore{settings, originalTools};
  ExternalToolSettings tools = originalTools;
  tools.chandraHost = host;
  tools.chandraProject = remoteProject;
  QVERIFY(settings.setExternalToolSettings(tools));
  const std::vector<ImageInfo> images{ImageInfo(ImageId(core::toFileSystemPath(imagePath)),
                                                ImageMetadata(scan.size(), Dpi(300, 300)), 1, false, false)};
  MainWindow window;
  window.show();
  window.switchToNewProject(std::make_shared<ProjectPages>(images, Qt::LeftToRight),
                            core::toFileSystemPath(directory.path()));
  window.filterList->selectRow(window.m_stages->documentOcrFilterIdx());
  QTRY_VERIFY_WITH_TIMEOUT(window.findChild<document_ocr::Editor*>(), 30000);
  const PageId pageId = window.allPages().pageAt(0).id();
  auto* chandra = window.findChild<QPushButton*>(QStringLiteral("documentOcrRecognizeChandra"));
  QVERIFY(chandra && chandra->isEnabled());
  chandra->click();
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, 1, 180000);
  QVERIFY2(window.m_documentOcrRecognitionFailed == 0, qPrintable(window.QMainWindow::statusBar()->currentMessage()));
  const auto page = window.m_stages->documentOcrFilter()->pageData(pageId);
  QVERIFY(page);
  const auto recognized = page->modelResults.find(QStringLiteral("chandra"));
  QVERIFY(recognized != page->modelResults.end());
  QVERIFY(!recognized->second.markdown.isEmpty());
  QCOMPARE(recognized->second.geometryKey, page->geometryKey);
  auto* pageStats = window.findChild<QLabel*>(QStringLiteral("documentOcrRunStatistics"));
  auto* projectStats = window.findChild<QLabel*>(QStringLiteral("documentOcrConfirmationStats"));
  QVERIFY(pageStats && projectStats);
  QTRY_VERIFY(pageStats->text().contains(QStringLiteral("Chandra: ")));
  QTRY_VERIFY(projectStats->text().contains(QStringLiteral("href=\"text-chandra\"")));
  const QByteArray firstGeometry = recognized->second.geometryKey;
  const QString pageName = QFileInfo(core::toQString(window.m_outFileNameGen.filePathFor(pageId))).completeBaseName();
  const QString metadataPath = directory.filePath(QStringLiteral("chandra/%1/%1_metadata.json").arg(pageName));
  const auto cachedImageHash = [&metadataPath] {
    QFile metadata(metadataPath);
    if (!metadata.open(QIODevice::ReadOnly)) {
      return QString();
    }
    return QJsonDocument::fromJson(metadata.readAll()).object().value(QStringLiteral("image_sha256")).toString();
  };
  const QString firstImageHash = cachedImageHash();
  QVERIFY(!firstImageHash.isEmpty());
  QVERIFY(QFileInfo::exists(directory.filePath(QStringLiteral("chandra/document.md"))));
  const QString projectPath = directory.filePath(QStringLiteral("remote-test.ScanTailor"));
  QVERIFY(window.saveProjectWithFeedback(core::toFileSystemPath(projectPath)));
  const auto restored = document_ocr::loadSidecarPage(
      core::toFileSystemPath(projectPath), document_ocr::pageStorageKey(pageId, core::toFileSystemPath(projectPath)),
      page->revision, nullptr);
  QVERIFY(restored);
  QCOMPARE(restored->modelResults.at(QStringLiteral("chandra")).markdown, recognized->second.markdown);

  ExternalToolSettings offlineTools = tools;
  offlineTools.chandraHost.clear();
  QVERIFY(settings.setExternalToolSettings(offlineTools));
  window.requestDocumentOcrRecognition({pageId}, document_ocr::OutputModel::Tesseract, true, true);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, 1, 180000);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  QCOMPARE(window.m_documentOcrRecognitionSkipped, 1);
  const auto locallySkippedPage = window.m_stages->documentOcrFilter()->pageData(pageId);
  QVERIFY(locallySkippedPage);
  QCOMPARE(locallySkippedPage->revision, page->revision);
  QVERIFY(settings.setExternalToolSettings(tools));

  QVERIFY(chandra->isEnabled());
  chandra->click();
  QVERIFY(!window.m_documentOcrRecognitionPages.empty());
  QTRY_COMPARE_WITH_TIMEOUT(window.m_documentOcrRecognitionCompleted, 1, 180000);
  QCOMPARE(window.m_documentOcrRecognitionFailed, 0);
  const auto repeatedPage = window.m_stages->documentOcrFilter()->pageData(pageId);
  QVERIFY(repeatedPage);
  QCOMPARE(repeatedPage->modelResults.at(QStringLiteral("chandra")).geometryKey, firstGeometry);
  QCOMPARE(cachedImageHash(), firstImageHash);
  QVERIFY2(window.m_documentOcrChandraLastCompletion.contains(QStringLiteral("cache")),
           qPrintable(window.m_documentOcrChandraLastCompletion));
}

void TestMainWindowAsync::documentOcrChandraSymlinkEndToEnd() {
#if defined(Q_OS_WIN)
  QSKIP("The fixture uses POSIX symbolic links.");
#else
  if (qEnvironmentVariableIsEmpty("SCANTAILOR_TEST_CHANDRA_HOST")
      || qEnvironmentVariableIsEmpty("SCANTAILOR_TEST_CHANDRA_PROJECT")
      || qEnvironmentVariableIsEmpty("SCANTAILOR_TEST_CHANDRA_IMAGE")) {
    QSKIP("Set SCANTAILOR_TEST_CHANDRA_HOST, _PROJECT and _IMAGE for the remote GPU integration test.");
  }
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString linkedExecutable = directory.filePath(QStringLiteral("qt-tests-link"));
  QVERIFY(QFile::link(QCoreApplication::applicationFilePath(), linkedExecutable));
  QProcess process;
  QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
  environment.insert(QStringLiteral("SCANTAILOR_BATCH_BENCH_PROJECT"), QStringLiteral("1"));
  environment.insert(QStringLiteral("SCANTAILOR_TEST_CHANDRA_LINK_PROCESS"), QStringLiteral("1"));
  process.setProcessEnvironment(environment);
  process.start(linkedExecutable, {QStringLiteral("documentOcrChandraRemoteEndToEnd")});
  QVERIFY2(process.waitForStarted(5000), qPrintable(process.errorString()));
  const bool finished = process.waitForFinished(180000);
  if (!finished) {
    process.kill();
    process.waitForFinished();
  }
  QVERIFY2(finished, "The linked Chandra integration test timed out.");
  const QByteArray output = process.readAllStandardOutput() + process.readAllStandardError();
  QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0, output.constData());
#endif
}

void TestMainWindowAsync::documentOcrRasterExportUsesCancelableModalDialog() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QImage scan(320, 240, QImage::Format_RGB32);
  scan.fill(Qt::white);
  const QString imagePath = directory.filePath(QStringLiteral("page.png"));
  QVERIFY(scan.save(imagePath));
  const std::vector<ImageInfo> images{ImageInfo(ImageId(core::toFileSystemPath(imagePath)),
                                                ImageMetadata(scan.size(), Dpi(300, 300)), 1, false, false)};

  MainWindow window;
  window.show();
  const QString projectOutputDirectory = directory.filePath(QStringLiteral("out"));
  window.switchToNewProject(std::make_shared<ProjectPages>(images, Qt::LeftToRight),
                            core::toFileSystemPath(projectOutputDirectory));
  QVERIFY(window.isProjectLoaded());
  QVERIFY(!window.isBatchProcessingInProgress());
  QVERIFY(window.m_documentOcrRecognitionPages.empty());
  const PageSequence pages(window.newPageSelectionAccessor().allPages());
  QVERIFY(pages.numPages() > 0);
  const PageInfo page = *pages.begin();

  const QString ocrDirectory
      = QDir(core::toQString(window.m_outFileNameGen.outDir())).filePath(QStringLiteral("ocr_input"));
  QVERIFY(QDir().mkpath(ocrDirectory));
  const QString oldPngPath = QDir(ocrDirectory).filePath(QStringLiteral("old.png"));
  QFile oldPng(oldPngPath);
  QVERIFY(oldPng.open(QIODevice::WriteOnly));
  QCOMPARE(oldPng.write("png"), qint64(3));
  oldPng.close();
  const QString keptFilePath = QDir(ocrDirectory).filePath(QStringLiteral("keep.txt"));
  QFile keptFile(keptFilePath);
  QVERIFY(keptFile.open(QIODevice::WriteOnly));
  QCOMPARE(keptFile.write("keep"), qint64(4));
  keptFile.close();
  const QString nestedDirectory = QDir(ocrDirectory).filePath(QStringLiteral("nested"));
  QVERIFY(QDir().mkpath(nestedDirectory));
  const QString nestedPngPath = QDir(nestedDirectory).filePath(QStringLiteral("keep.png"));
  QFile nestedPng(nestedPngPath);
  QVERIFY(nestedPng.open(QIODevice::WriteOnly));
  QCOMPARE(nestedPng.write("nested"), qint64(6));
  nestedPng.close();

  window.requestDocumentOcrRasterExport({page.id()});
  QVERIFY(window.m_documentOcrRasterExportInProgress);
  QPointer<QDialog> dialog = window.m_documentOcrRasterExportDialog;
  QVERIFY(dialog);
  QCOMPARE(dialog->objectName(), QStringLiteral("documentOcrRasterExportProgressDialog"));
  QVERIFY(dialog->isVisible());
  QCOMPARE(dialog->windowModality(), Qt::WindowModal);
  QCOMPARE(window.m_documentOcrRasterExportOutputPathLabel->text(), QStringLiteral("Output folder: out/ocr_input"));
  QVERIFY(window.m_documentOcrRasterExportDiskUsageLabel->text().contains(QStringLiteral("Reading PNG files")));
  QVERIFY(window.m_documentOcrRasterExportDiskUsageLabel->toolTip().size() > 0);
  QPushButton* cancelButton = window.m_documentOcrRasterExportCancelButton;
  QVERIFY(cancelButton);
  cancelButton->click();
  QVERIFY(!window.m_documentOcrRasterExportInProgress);
  QVERIFY(dialog.isNull() || !dialog->isVisible());
  QVERIFY(QFileInfo::exists(oldPngPath));

  window.requestDocumentOcrRasterExport({page.id()}, true);
  QVERIFY(window.m_documentOcrRasterExportInProgress);
  QVERIFY(!QFileInfo::exists(oldPngPath));
  QVERIFY(QFileInfo::exists(keptFilePath));
  QVERIFY(QFileInfo::exists(nestedPngPath));
  QVERIFY(window.m_documentOcrRasterExportDiskUsageLabel->text().contains(QStringLiteral("0 file(s)")));
  window.m_documentOcrRasterExportCancelButton->click();
  QTRY_VERIFY_WITH_TIMEOUT(!window.m_documentOcrRasterExportInProgress, 10000);
}

void TestMainWindowAsync::saveProjectPromptUsesActionButtons() {
  MainWindow window;
  bool promptShown = false;
  bool actionButtonsPresent = false;
  QTimer::singleShot(0, &window, [&]() {
    auto* messageBox = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    if (!messageBox) {
      return;
    }

    promptShown = true;
    auto* saveButton = messageBox->button(QMessageBox::Save);
    auto* discardButton = messageBox->button(QMessageBox::Discard);
    auto* cancelButton = messageBox->button(QMessageBox::Cancel);
    const auto textAndIconWidth = [](const QAbstractButton* button) {
      return button->fontMetrics().horizontalAdvance(button->text())
             + (button->icon().isNull() ? 0 : button->iconSize().width());
    };
    actionButtonsPresent = saveButton && discardButton && cancelButton
                           && messageBox->standardButton(saveButton) == QMessageBox::Save
                           && messageBox->standardButton(discardButton) == QMessageBox::Discard
                           && saveButton->minimumWidth() >= textAndIconWidth(saveButton)
                           && discardButton->minimumWidth() >= textAndIconWidth(discardButton)
                           && cancelButton->minimumWidth() >= textAndIconWidth(cancelButton)
                           && !messageBox->text().contains(QStringLiteral("Alt+S"))
                           && !messageBox->text().contains(QStringLiteral("Alt+D"))
                           && saveButton->toolTip().contains(QStringLiteral("Alt+S"))
                           && discardButton->toolTip().contains(QStringLiteral("Alt+D"))
                           && saveButton->shortcut() == QKeySequence(Qt::AltModifier | Qt::Key_S)
                           && discardButton->shortcut() == QKeySequence(Qt::AltModifier | Qt::Key_D);
    if (discardButton) {
      discardButton->click();
    }
  });

  QCOMPARE(window.promptProjectSave(), MainWindow::DONT_SAVE);
  QVERIFY(promptShown);
  QVERIFY(actionButtonsPresent);

  QTimer::singleShot(0, &window, []() {
    if (auto* messageBox = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
      if (auto* saveButton = messageBox->button(QMessageBox::Save)) {
        saveButton->click();
      }
    }
  });
  QCOMPARE(window.promptProjectSave(), MainWindow::SAVE);
}

void TestMainWindowAsync::reloadProjectConfirmsDiscardWithoutOfferingSave() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString imagePath = directory.filePath("page.png");
  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  QVERIFY(image.save(imagePath));

  const ImageId imageId(core::toFileSystemPath(imagePath), 0);
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false)},
      Qt::LeftToRight);
  const QString projectPath = directory.filePath("project.ScanTailor");
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()), core::toFileSystemPath(projectPath));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  QVERIFY(window.saveProjectWithFeedback(core::toFileSystemPath(projectPath)));

  pages->setLayoutDirection(Qt::RightToLeft);
  bool promptShown = false;
  bool discardOnlyButtons = false;
  QTimer::singleShot(0, &window, [&]() {
    auto* messageBox = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    if (!messageBox || messageBox->windowTitle() != QStringLiteral("Reload Project")) {
      return;
    }

    promptShown = true;
    discardOnlyButtons = messageBox->standardButtons() == (QMessageBox::Discard | QMessageBox::Cancel);
    if (auto* discardButton = messageBox->button(QMessageBox::Discard)) {
      discardButton->click();
    }
  });

  window.reloadProject();
  QVERIFY(promptShown);
  QVERIFY(discardOnlyButtons);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_pages->layoutDirection(), Qt::LeftToRight, 10000);
  QVERIFY(!window.isWindowModified());
}

void TestMainWindowAsync::closeProjectSaveCreatesHistoryBackup() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString imagePath = directory.filePath("page.png");
  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  QVERIFY(image.save(imagePath));

  const ImageId imageId(core::toFileSystemPath(imagePath), 0);
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false)},
      Qt::LeftToRight);
  const QString projectPath = directory.filePath("project.ScanTailor");
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()), core::toFileSystemPath(projectPath));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  QVERIFY(window.saveProjectWithFeedback(core::toFileSystemPath(projectPath)));

  QFile originalProject(projectPath);
  QVERIFY(originalProject.open(QIODevice::ReadOnly));
  const QByteArray originalContents = originalProject.readAll();
  originalProject.close();
  pages->setLayoutDirection(Qt::RightToLeft);

  bool promptShown = false;
  QTimer::singleShot(0, &window, [&]() {
    auto* messageBox = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    if (!messageBox || messageBox->windowTitle() != QStringLiteral("Save Project")) {
      return;
    }
    promptShown = true;
    if (auto* saveButton = messageBox->button(QMessageBox::Save)) {
      saveButton->click();
    }
  });

  QVERIFY(window.closeProjectInteractive());
  QVERIFY(promptShown);
  const QDir backupsDirectory(projectPath + QStringLiteral(".backups"));
  const QStringList backups = backupsDirectory.entryList({QStringLiteral("*.ScanTailor")}, QDir::Files, QDir::Name);
  QCOMPARE(backups.size(), 1);
  QFile historyBackup(backupsDirectory.filePath(backups.front()));
  QVERIFY(historyBackup.open(QIODevice::ReadOnly));
  QCOMPARE(historyBackup.readAll(), originalContents);
}

void TestMainWindowAsync::compareFilesDetectsSameSizeChanges() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString firstPath = directory.filePath("first.ScanTailor");
  const QString secondPath = directory.filePath("second.ScanTailor");
  const QByteArray original("state=before");
  const QByteArray changed("state=after!");
  QCOMPARE(original.size(), changed.size());

  QFile firstFile(firstPath);
  QVERIFY(firstFile.open(QIODevice::WriteOnly));
  QCOMPARE(firstFile.write(original), qint64(original.size()));
  firstFile.close();

  QFile secondFile(secondPath);
  QVERIFY(secondFile.open(QIODevice::WriteOnly));
  QCOMPARE(secondFile.write(changed), qint64(changed.size()));
  secondFile.close();

  QVERIFY(!MainWindow::compareFiles(firstPath, secondPath));
  QVERIFY(MainWindow::compareFiles(firstPath, firstPath));
}

void TestMainWindowAsync::windowTitleShowsUnsavedProjectChanges() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString imagePath = directory.filePath("page.png");
  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  QVERIFY(image.save(imagePath));

  const ImageId imageId(core::toFileSystemPath(imagePath), 0);
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false)},
      Qt::LeftToRight);
  const QString projectPath = directory.filePath("project.ScanTailor");
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()), core::toFileSystemPath(projectPath));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  QVERIFY(window.windowTitle().startsWith(QStringLiteral("[*] project")));
  QVERIFY(window.saveProjectWithFeedback(core::toFileSystemPath(projectPath)));
  QVERIFY(!window.isWindowModified());
  QVERIFY(window.windowTitle().contains(QStringLiteral("[*]")));

  pages->setLayoutDirection(Qt::RightToLeft);
  QTRY_VERIFY_WITH_TIMEOUT(window.isWindowModified(), 5000);
  QVERIFY(window.windowTitle().contains(QStringLiteral("[*]")));

  QVERIFY(window.saveProjectWithFeedback(core::toFileSystemPath(projectPath)));
  QVERIFY(!window.isWindowModified());
  QVERIFY(window.windowTitle().contains(QStringLiteral("[*]")));

  const PageInfo page = pages->toPageSequence(PAGE_VIEW).pageAt(0);
  const ImageTransformation xform(QRectF(0, 0, 100, 120), Dpi(300, 300));
  window.m_stages->pageLayoutFilter()->setContentBox(page.id(), xform, QRectF(0, 0, 100, 120), QRectF(10, 10, 80, 100));
  emit window.m_optionsWidget->invalidateAllThumbnails();
  QTRY_VERIFY_WITH_TIMEOUT(window.isWindowModified(), 5000);
}

void TestMainWindowAsync::pageSelectionUpdatesUnsavedStateWithoutProjectCheck() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  std::vector<ImageInfo> images;
  for (int i = 0; i < 2; ++i) {
    QImage image(100, 120, QImage::Format_RGB32);
    image.fill(Qt::white);
    const QString imagePath = directory.filePath(QStringLiteral("page%1.png").arg(i));
    QVERIFY(image.save(imagePath));
    images.emplace_back(ImageId(core::toFileSystemPath(imagePath), 0), ImageMetadata(image.size(), Dpi(300, 300)), 1,
                        false, false);
  }
  const auto pages = std::make_shared<ProjectPages>(images, Qt::LeftToRight);
  const QString projectPath = directory.filePath(QStringLiteral("project.ScanTailor"));
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()), core::toFileSystemPath(projectPath));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  QVERIFY(window.saveProjectWithFeedback(core::toFileSystemPath(projectPath)));
  QVERIFY(!window.isWindowModified());
  window.m_projectModifiedTimer.stop();

  const PageSequence sequence = window.m_thumbSequence->toPageSequence();
  QVERIFY(sequence.numPages() >= 2);
  const PageId first = sequence.pageAt(0).id();
  const PageId second = sequence.pageAt(1).id();
  QVERIFY(window.m_thumbSequence->setSelection(second));
  QTRY_VERIFY_WITH_TIMEOUT(window.isWindowModified(), 5000);
  QVERIFY(!window.m_projectModifiedTimer.isActive());

  QVERIFY(window.m_thumbSequence->setSelection(first));
  QTRY_VERIFY_WITH_TIMEOUT(!window.isWindowModified(), 5000);
  QVERIFY(!window.m_projectModifiedTimer.isActive());
}

void TestMainWindowAsync::pdfToImagesMenuRequiresNoLoadedProject() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  MainWindow window;
  QVERIFY(window.menuPdfToImages->isEnabled());

  const QString imagePath = directory.filePath(QStringLiteral("page.png"));
  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  QVERIFY(image.save(imagePath));
  std::vector<ImageInfo> imageInfos;
  imageInfos.emplace_back(ImageId(core::toFileSystemPath(imagePath), 0), ImageMetadata(image.size(), Dpi(300, 300)), 1,
                          false, false);
  auto pages = std::make_shared<ProjectPages>(std::move(imageInfos), Qt::LeftToRight);
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  QVERIFY(window.isProjectLoaded());
  QVERIFY(!window.menuPdfToImages->isEnabled());
}

void TestMainWindowAsync::imageAndPdfExportsRequireCurrentOutputPages() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  const QString imagePath = directory.filePath(QStringLiteral("page.png"));
  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  QVERIFY(image.save(imagePath));
  const std::vector<ImageInfo> images{ImageInfo(ImageId(core::toFileSystemPath(imagePath)),
                                                ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false)};

  MainWindow window;
  window.show();
  const QString outputDirectory = directory.filePath(QStringLiteral("out"));
  QVERIFY(QDir().mkpath(outputDirectory));
  window.switchToNewProject(std::make_shared<ProjectPages>(images, Qt::LeftToRight),
                            core::toFileSystemPath(outputDirectory));
  const PageInfo page = *window.newPageSelectionAccessor().allPages().begin();
  const QString staleOutputPath = core::toQString(window.m_outFileNameGen.filePathFor(page.id()));
  QVERIFY(TiffWriter::writeImage(staleOutputPath, image));

  const auto warningForExport = [&window](const std::function<void()>& exportAction) {
    QString warningText;
    QTimer::singleShot(0, &window, [&warningText] {
      if (auto* messageBox = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
        warningText = messageBox->text();
        messageBox->accept();
      } else if (QWidget* modalWidget = QApplication::activeModalWidget()) {
        modalWidget->close();
      }
    });
    exportAction();
    return warningText;
  };
  const QString pdfWarning = warningForExport([&window] { window.exportPagesToPdf(); });
  QVERIFY(pdfWarning.contains(QStringLiteral("1 output page(s) need processing")));
  const QString imageWarning = warningForExport([&window] { window.exportProcessedImages(); });
  QVERIFY(imageWarning.contains(QStringLiteral("1 output page(s) need processing")));
}

void TestMainWindowAsync::splitModeDialogOptionsFollowSelectedLayout() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  QImage image(200, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  const QString firstImagePath = directory.filePath("first.png");
  const QString secondImagePath = directory.filePath("second.png");
  QVERIFY(image.save(firstImagePath));
  QVERIFY(image.save(secondImagePath));

  const ImageId firstImageId(core::toFileSystemPath(firstImagePath), 0);
  const ImageId secondImageId(core::toFileSystemPath(secondImagePath), 0);
  const ImageMetadata metadata(image.size(), Dpi(300, 300));
  const auto pages
      = std::make_shared<ProjectPages>(std::vector<ImageInfo>{ImageInfo(firstImageId, metadata, 1, false, false),
                                                              ImageInfo(secondImageId, metadata, 1, false, false)},
                                       Qt::LeftToRight);
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  const int pageSplitFilterIdx = window.m_stages->pageSplitFilterIdx();
  window.filterList->selectRow(pageSplitFilterIdx);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, pageSplitFilterIdx, 10000);
  QTRY_VERIFY_WITH_TIMEOUT(!window.m_optionsWidget.isNull(), 10000);
  window.goToPage(PageId(firstImageId, PageId::SINGLE_PAGE));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  auto* options = window.m_optionsWidget.data();
  QVERIFY(options);
  auto* uncutButton = options->findChild<QAbstractButton*>(QStringLiteral("singlePageUncutBtn"));
  QVERIFY(uncutButton);
  uncutButton->click();

  auto* changeButton = options->findChild<QAbstractButton*>(QStringLiteral("changeBtn"));
  QVERIFY(changeButton);
  QVERIFY(changeButton->isEnabled());
  changeButton->click();

  auto* dialog = options->findChild<QDialog*>();
  QTRY_VERIFY(dialog);
  auto* modeGroup = dialog->findChild<QWidget*>(QStringLiteral("groupBox"));
  auto* optionsGroup = dialog->findChild<QWidget*>(QStringLiteral("optionsBox"));
  QVERIFY(modeGroup);
  QVERIFY(optionsGroup);
  QVERIFY(modeGroup->isHidden());
  QVERIFY(optionsGroup->isHidden());
  auto* buttonBox = dialog->findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"));
  QVERIFY(buttonBox);
  buttonBox->button(QDialogButtonBox::Cancel)->click();
  QTRY_VERIFY(!options->findChild<QDialog*>());

  const auto twoPageScans
      = std::make_shared<ProjectPages>(std::vector<ImageInfo>{ImageInfo(firstImageId, metadata, 2, false, false),
                                                              ImageInfo(secondImageId, metadata, 2, false, false)},
                                       Qt::LeftToRight);
  MainWindow twoPageWindow;
  twoPageWindow.switchToNewProject(twoPageScans, core::toFileSystemPath(directory.path()));
  QTRY_VERIFY_WITH_TIMEOUT(twoPageWindow.m_workerThreadPool->isIdle(), 10000);
  twoPageWindow.filterList->selectRow(twoPageWindow.m_stages->pageSplitFilterIdx());
  QTRY_COMPARE_WITH_TIMEOUT(twoPageWindow.m_curFilter, twoPageWindow.m_stages->pageSplitFilterIdx(), 10000);
  QTRY_VERIFY_WITH_TIMEOUT(!twoPageWindow.m_optionsWidget.isNull(), 10000);
  twoPageWindow.goToPage(PageId(firstImageId, PageId::SINGLE_PAGE));
  QTRY_VERIFY_WITH_TIMEOUT(twoPageWindow.m_workerThreadPool->isIdle(), 10000);

  auto* twoPageOptions = twoPageWindow.m_optionsWidget.data();
  QVERIFY(twoPageOptions);
  auto* manualMode = twoPageOptions->findChild<QAbstractButton*>(QStringLiteral("manualBtn"));
  QVERIFY(manualMode);
  manualMode->click();
  changeButton = twoPageOptions->findChild<QAbstractButton*>(QStringLiteral("changeBtn"));
  QVERIFY(changeButton);
  QVERIFY(changeButton->isEnabled());
  changeButton->click();
  dialog = twoPageOptions->findChild<QDialog*>();
  QTRY_VERIFY(dialog);

  modeGroup = dialog->findChild<QWidget*>(QStringLiteral("groupBox"));
  optionsGroup = dialog->findChild<QWidget*>(QStringLiteral("optionsBox"));
  auto* reversePageOrder = dialog->findChild<QCheckBox*>(QStringLiteral("reversePageOrderOption"));
  auto* allPages = dialog->findChild<QRadioButton*>(QStringLiteral("allPagesRB"));
  buttonBox = dialog->findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"));
  QVERIFY(modeGroup);
  QVERIFY(optionsGroup);
  QVERIFY(reversePageOrder);
  QVERIFY(allPages);
  QVERIFY(buttonBox);
  QVERIFY(!modeGroup->isHidden());
  QVERIFY(!optionsGroup->isHidden());
  QVERIFY(!reversePageOrder->isHidden());
  reversePageOrder->setChecked(true);
  allPages->setChecked(true);
  buttonBox->button(QDialogButtonBox::Ok)->click();

  QTRY_COMPARE_WITH_TIMEOUT(twoPageScans->layoutDirectionFor(secondImageId), Qt::RightToLeft, 10000);
}

void TestMainWindowAsync::supportedImageFormatsHelpShowsOutputAndCompression() {
  MainWindow window;
  QVERIFY(QMetaObject::invokeMethod(&window, "showSupportedImageFormats", Qt::DirectConnection));

  auto* dialog = window.findChild<QDialog*>(QStringLiteral("supportedImageFormatsDialog"));
  QVERIFY(dialog);
  auto* browser = dialog->findChild<QTextBrowser*>();
  QVERIFY(browser);

  const QString help = browser->toPlainText();
  QVERIFY(help.contains("TIFF (.tif, .tiff)"));
  QVERIFY(help.contains("kept as TIFF"));
  QVERIFY(help.contains("WebP"));
  QVERIFY(help.contains("multi-page PDF"));
  QVERIFY(help.contains("B&W Compression"));
  QVERIFY(help.contains("Color Compression"));
  QVERIFY(help.contains("CCITT G4"));
  QVERIFY(help.contains("JPEG"));
  dialog->close();
}

void TestMainWindowAsync::applyAlignmentCopiesSelectedSettingsIndependently() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  const QString firstImagePath = directory.filePath("first.png");
  const QString secondImagePath = directory.filePath("second.png");
  QVERIFY(image.save(firstImagePath));
  QVERIFY(image.save(secondImagePath));

  const ImageId firstImageId(core::toFileSystemPath(firstImagePath), 0);
  const ImageId secondImageId(core::toFileSystemPath(secondImagePath), 0);
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(firstImageId, ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false),
                             ImageInfo(secondImageId, ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false)},
      Qt::LeftToRight);
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  const PageSequence pageSequence = window.m_thumbSequence->toPageSequence();
  const PageId firstPage = pageSequence.pageAt(0).id();
  const PageId secondPage = pageSequence.pageAt(1).id();
  const int pageLayoutFilterIdx = window.m_stages->pageLayoutFilterIdx();
  window.filterList->selectRow(pageLayoutFilterIdx);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, pageLayoutFilterIdx, 10000);
  QTRY_VERIFY_WITH_TIMEOUT(!window.m_optionsWidget.isNull(), 10000);

  window.goToPage(firstPage);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  auto* options = window.m_optionsWidget.data();
  QVERIFY(options);
  QVERIFY(!options->findChild<QPushButton*>("matchSizeToAllBtn"));

  auto* guideHelp = options->findChild<QTextBrowser*>("textBrowser");
  QVERIFY(guideHelp);
  QTextDocument* helpDocument = guideHelp->document();
  QCOMPARE(helpDocument->defaultFont().pointSizeF(), 7.0);
  const QTextCursor staticHelp = helpDocument->find(QStringLiteral("Right-click"));
  const QTextCursor dynamicHelp = helpDocument->find(QStringLiteral("Arrow keys move page content"));
  QVERIFY(!staticHelp.isNull());
  QVERIFY(!dynamicHelp.isNull());
  QVERIFY(guideHelp->toPlainText().contains(QStringLiteral("‣ Arrow keys move page content")));
  QVERIFY(!staticHelp.charFormat().hasProperty(QTextFormat::FontPointSize));
  QVERIFY(!dynamicHelp.charFormat().hasProperty(QTextFormat::FontPointSize));

  const QPoint helpPosition(5, 5);
  const QPoint globalHelpPosition = guideHelp->viewport()->mapToGlobal(helpPosition);
  QWheelEvent zoomEvent(helpPosition, globalHelpPosition, QPoint(), QPoint(0, 120), Qt::NoButton, Qt::ControlModifier,
                        Qt::NoScrollPhase, false);
  QApplication::sendEvent(guideHelp->viewport(), &zoomEvent);
  QVERIFY(helpDocument->defaultFont().pointSizeF() > 7.0);

  auto* useForCommonSize = options->findChild<QCheckBox*>("alignWithOthersCB");
  auto* horizontalMode = options->findChild<QComboBox*>("hAlignmentModeCB");
  auto* verticalMode = options->findChild<QComboBox*>("vAlignmentModeCB");
  auto* topRight = options->findChild<QToolButton*>("alignTopRightBtn");
  QVERIFY(useForCommonSize);
  QVERIFY(horizontalMode);
  QVERIFY(verticalMode);
  QVERIFY(topRight);
  useForCommonSize->setChecked(true);
  horizontalMode->setCurrentIndex(1);
  verticalMode->setCurrentIndex(1);
  topRight->click();
  QVERIFY(topRight->isChecked());

  window.goToPage(secondPage);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  options = window.m_optionsWidget.data();
  QVERIFY(options);
  useForCommonSize = options->findChild<QCheckBox*>("alignWithOthersCB");
  horizontalMode = options->findChild<QComboBox*>("hAlignmentModeCB");
  verticalMode = options->findChild<QComboBox*>("vAlignmentModeCB");
  auto* bottomLeft = options->findChild<QToolButton*>("alignBottomLeftBtn");
  QVERIFY(useForCommonSize);
  QVERIFY(horizontalMode);
  QVERIFY(verticalMode);
  QVERIFY(bottomLeft);
  useForCommonSize->setChecked(true);
  horizontalMode->setCurrentIndex(1);
  verticalMode->setCurrentIndex(1);
  bottomLeft->click();
  useForCommonSize->setChecked(false);
  QVERIFY(bottomLeft->isChecked());
  QVERIFY(!useForCommonSize->isChecked());

  window.goToPage(firstPage);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  options = window.m_optionsWidget.data();
  QVERIFY(options);
  auto* applyButton = options->findChild<QPushButton*>("applyAlignmentBtn");
  QVERIFY(applyButton);
  applyButton->click();
  auto* dialog = options->findChild<QDialog*>();
  QTRY_VERIFY(dialog);
  auto* allPages = dialog->findChild<QRadioButton*>("allPagesRB");
  auto* copyCommonSize = dialog->findChild<QCheckBox*>("copyCommonSizeCB");
  auto* copyAlignment = dialog->findChild<QCheckBox*>("copyAlignmentCB");
  auto* buttonBox = dialog->findChild<QDialogButtonBox*>("buttonBox");
  QVERIFY(allPages);
  QVERIFY(copyCommonSize);
  QVERIFY(copyAlignment);
  QVERIFY(buttonBox);
  allPages->setChecked(true);
  copyCommonSize->setChecked(true);
  copyAlignment->setChecked(false);
  buttonBox->button(QDialogButtonBox::Ok)->click();

  window.goToPage(secondPage);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  options = window.m_optionsWidget.data();
  QVERIFY(options);
  useForCommonSize = options->findChild<QCheckBox*>("alignWithOthersCB");
  bottomLeft = options->findChild<QToolButton*>("alignBottomLeftBtn");
  QVERIFY(useForCommonSize);
  QVERIFY(bottomLeft);
  QVERIFY(useForCommonSize->isChecked());
  QVERIFY(bottomLeft->isChecked());

  window.goToPage(firstPage);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  options = window.m_optionsWidget.data();
  QVERIFY(options);
  useForCommonSize = options->findChild<QCheckBox*>("alignWithOthersCB");
  QVERIFY(useForCommonSize);
  useForCommonSize->setChecked(false);
  QVERIFY(!useForCommonSize->isChecked());

  applyButton = options->findChild<QPushButton*>("applyAlignmentBtn");
  QVERIFY(applyButton);
  applyButton->click();
  dialog = options->findChild<QDialog*>();
  QTRY_VERIFY(dialog);
  allPages = dialog->findChild<QRadioButton*>("allPagesRB");
  copyCommonSize = dialog->findChild<QCheckBox*>("copyCommonSizeCB");
  copyAlignment = dialog->findChild<QCheckBox*>("copyAlignmentCB");
  buttonBox = dialog->findChild<QDialogButtonBox*>("buttonBox");
  QVERIFY(allPages);
  QVERIFY(copyCommonSize);
  QVERIFY(copyAlignment);
  QVERIFY(buttonBox);
  allPages->setChecked(true);
  copyCommonSize->setChecked(false);
  copyAlignment->setChecked(true);
  buttonBox->button(QDialogButtonBox::Ok)->click();

  window.goToPage(secondPage);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  options = window.m_optionsWidget.data();
  QVERIFY(options);
  useForCommonSize = options->findChild<QCheckBox*>("alignWithOthersCB");
  auto* topRightTarget = options->findChild<QToolButton*>("alignTopRightBtn");
  QVERIFY(useForCommonSize);
  QVERIFY(topRightTarget);
  QVERIFY(useForCommonSize->isChecked());
  QVERIFY(topRightTarget->isChecked());
}

void TestMainWindowAsync::applyDialogsDefaultToSelectedPages() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  std::vector<ImageInfo> images;
  for (int i = 0; i < 2; ++i) {
    const QString path = directory.filePath(QStringLiteral("%1.png").arg(i));
    QVERIFY(image.save(path));
    images.emplace_back(ImageId(core::toFileSystemPath(path)), ImageMetadata(image.size(), Dpi(300, 300)), 1, false,
                        false);
  }
  const auto pages = std::make_shared<ProjectPages>(images, Qt::LeftToRight);
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  struct DialogCase {
    int stage;
    const char* slot;
    const char* currentPage;
  };
  const std::vector<DialogCase> cases{
      {window.m_stages->fixOrientationFilterIdx(), "showApplyToDialog", "thisPageOnlyRB"},
      {window.m_stages->pageSplitFilterIdx(), "showChangeDialog", "thisPageRB"},
      {window.m_stages->deskewFilterIdx(), "showDeskewDialog", "thisPageRB"},
      {window.m_stages->selectContentFilterIdx(), "showApplyToDialog", "thisPageOnlyRB"},
      {window.m_stages->pageLayoutFilterIdx(), "showApplySettingsDialog", "thisPageRB"},
      {window.m_stages->pageLayoutFilterIdx(), "showApplyAlignmentDialog", "thisPageRB"},
  };
  for (const DialogCase& test : cases) {
    window.filterList->selectRow(test.stage);
    QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, test.stage, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
    const PageSequence sequence = window.m_thumbSequence->toPageSequence();
    QVERIFY(sequence.numPages() >= 2);
    const PageId first = sequence.pageAt(0).id();
    const PageId second = sequence.pageAt(1).id();
    QVERIFY(window.m_thumbSequence->setSelection(first));
    QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
    QTRY_VERIFY2_WITH_TIMEOUT(!window.m_optionsWidget.isNull(), test.slot, 10000);
    auto* options = window.m_optionsWidget.data();
    QVERIFY(options);
    QVERIFY2(QMetaObject::invokeMethod(options, test.slot, Qt::DirectConnection), test.slot);
    auto* dialog = options->findChild<QDialog*>();
    QVERIFY2(dialog, test.slot);
    auto* current = dialog->findChild<QRadioButton*>(QString::fromLatin1(test.currentPage));
    auto* selected = dialog->findChild<QRadioButton*>(QStringLiteral("selectedPagesRB"));
    QVERIFY2(current && selected, test.slot);
    QVERIFY2(current->isChecked() && !selected->isEnabled(), test.slot);
    dialog->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    QVERIFY(window.m_thumbSequence->setSelection(second, ThumbnailSequence::KEEP_SELECTION));
    QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
    QCOMPARE(window.m_thumbSequence->selectedItems().size(), std::size_t(2));
    QTRY_VERIFY2_WITH_TIMEOUT(!window.m_optionsWidget.isNull(), test.slot, 10000);
    options = window.m_optionsWidget.data();
    QVERIFY(options);
    QVERIFY2(QMetaObject::invokeMethod(options, test.slot, Qt::DirectConnection), test.slot);
    dialog = options->findChild<QDialog*>();
    QVERIFY2(dialog, test.slot);
    selected = dialog->findChild<QRadioButton*>(QStringLiteral("selectedPagesRB"));
    QVERIFY2(selected && selected->isChecked(), test.slot);
    dialog->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
}

void TestMainWindowAsync::restoreSavedMarginsMenuTargets() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  std::vector<ImageInfo> images;
  for (int i = 0; i < 2; ++i) {
    const QString path = directory.filePath(QStringLiteral("%1.png").arg(i));
    QVERIFY(image.save(path));
    images.emplace_back(ImageId(core::toFileSystemPath(path)), ImageMetadata(image.size(), Dpi(300, 300)), 1, false,
                        false);
  }
  const auto pages = std::make_shared<ProjectPages>(images, Qt::LeftToRight);
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  const int pageLayoutFilterIdx = window.m_stages->pageLayoutFilterIdx();
  window.filterList->selectRow(pageLayoutFilterIdx);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, pageLayoutFilterIdx, 10000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  const PageSequence sequence = window.m_thumbSequence->toPageSequence();
  const PageId first = sequence.pageAt(0).id();
  const PageId second = sequence.pageAt(1).id();
  QVERIFY(window.m_thumbSequence->setSelection(first));
  QVERIFY(window.m_thumbSequence->setSelection(second, ThumbnailSequence::KEEP_SELECTION));
  QVERIFY(window.m_thumbSequence->setSelection(first, ThumbnailSequence::KEEP_SELECTION));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  auto* options = window.m_optionsWidget.data();
  QVERIFY(options);
  disconnect(options, &FilterOptionsWidget::restoreSavedRequested, &window,
             &MainWindow::restoreSavedPageLayoutSettings);
  window.m_stages->pageLayoutFilter()->setRestoreSavedPageIds({first, second}, {second});

  std::set<PageId> restoredPages;
  int restoreRequestCount = 0;
  connect(options, &FilterOptionsWidget::restoreSavedRequested, options,
          [&restoredPages, &restoreRequestCount](const std::set<PageId>& requestedPages) {
            restoredPages = requestedPages;
            ++restoreRequestCount;
          });
  auto* restoreButton = options->findChild<QToolButton*>(QStringLiteral("restoreSavedBtn"));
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

void TestMainWindowAsync::applySourceDpiCopiesSelectedAxesIndependently() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  const QString firstImagePath = directory.filePath("first.png");
  const QString secondImagePath = directory.filePath("second.png");
  QVERIFY(image.save(firstImagePath));
  QVERIFY(image.save(secondImagePath));

  const ImageId firstImageId(core::toFileSystemPath(firstImagePath), 0);
  const ImageId secondImageId(core::toFileSystemPath(secondImagePath), 0);
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(firstImageId, ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false),
                             ImageInfo(secondImageId, ImageMetadata(image.size(), Dpi(600, 700)), 1, false, false)},
      Qt::LeftToRight);
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  const PageSequence pageSequence = window.m_thumbSequence->toPageSequence();
  const PageId firstPage = pageSequence.pageAt(0).id();
  const PageId secondPage = pageSequence.pageAt(1).id();
  const int pageLayoutFilterIdx = window.m_stages->pageLayoutFilterIdx();
  window.filterList->selectRow(pageLayoutFilterIdx);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, pageLayoutFilterIdx, 10000);
  QTRY_VERIFY_WITH_TIMEOUT(!window.m_optionsWidget.isNull(), 10000);
  window.goToPage(firstPage);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  QCOMPARE(pages->toPageSequence(PAGE_VIEW).pageAt(firstPage).metadata().dpi(), Dpi(300, 300));
  QCOMPARE(pages->toPageSequence(PAGE_VIEW).pageAt(secondPage).metadata().dpi(), Dpi(600, 700));

  auto* options = window.m_optionsWidget.data();
  QVERIFY(options);
  QVERIFY(!options->findChild<QPushButton*>("fixDpiBtn"));
  auto* applyButton = options->findChild<QPushButton*>("applySettingsBtn");
  QVERIFY(applyButton);
  applyButton->click();

  auto* dialog = options->findChild<QDialog*>();
  QTRY_VERIFY(dialog);
  auto* allPages = dialog->findChild<QRadioButton*>("allPagesRB");
  auto* applyLeft = dialog->findChild<QCheckBox*>("applyLeftCB");
  auto* applyRight = dialog->findChild<QCheckBox*>("applyRightCB");
  auto* applyTop = dialog->findChild<QCheckBox*>("applyTopCB");
  auto* applyBottom = dialog->findChild<QCheckBox*>("applyBottomCB");
  auto* applyDpiX = dialog->findChild<QCheckBox*>("applyDpiXCB");
  auto* applyDpiY = dialog->findChild<QCheckBox*>("applyDpiYCB");
  auto* buttonBox = dialog->findChild<QDialogButtonBox*>("buttonBox");
  QVERIFY(allPages);
  QVERIFY(applyLeft);
  QVERIFY(applyRight);
  QVERIFY(applyTop);
  QVERIFY(applyBottom);
  QVERIFY(applyDpiX);
  QVERIFY(applyDpiY);
  QVERIFY(buttonBox);
  QVERIFY(applyDpiX->isEnabled());
  QVERIFY(applyDpiY->isEnabled());
  QVERIFY(!applyDpiX->isChecked());
  QVERIFY(!applyDpiY->isChecked());

  allPages->setChecked(true);
  applyLeft->setChecked(false);
  applyRight->setChecked(false);
  applyTop->setChecked(false);
  applyBottom->setChecked(false);
  applyDpiX->setChecked(true);
  applyDpiY->setChecked(false);
  buttonBox->button(QDialogButtonBox::Ok)->click();

  QTRY_VERIFY_WITH_TIMEOUT(!options->findChild<QDialog*>(), 10000);
  QTRY_COMPARE_WITH_TIMEOUT(pages->toPageSequence(PAGE_VIEW).pageAt(secondPage).metadata().dpi().horizontal(), 300,
                            10000);
  QCOMPARE(pages->toPageSequence(PAGE_VIEW).pageAt(secondPage).metadata().dpi().vertical(), 700);
  QCOMPARE(pages->toPageSequence(PAGE_VIEW).pageAt(firstPage).metadata().dpi(), Dpi(300, 300));

  auto* sourceXDpi = options->findChild<QLineEdit*>("sourceXDpi");
  auto* sourceYDpi = options->findChild<QLineEdit*>("sourceYDpi");
  QVERIFY(sourceXDpi);
  QVERIFY(sourceYDpi);
  sourceXDpi->setText(QStringLiteral("400"));
  sourceYDpi->setText(QStringLiteral("400"));
  QVERIFY(QMetaObject::invokeMethod(options, "sourceDpiEditingFinished", Qt::DirectConnection));
  QTRY_COMPARE_WITH_TIMEOUT(pages->toPageSequence(PAGE_VIEW).pageAt(firstPage).metadata().dpi().horizontal(), 400,
                            10000);
  QTRY_COMPARE_WITH_TIMEOUT(pages->toPageSequence(PAGE_VIEW).pageAt(firstPage).metadata().dpi().vertical(), 400, 10000);

  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  options = window.m_optionsWidget.data();
  QVERIFY(options);
  applyButton = options->findChild<QPushButton*>("applySettingsBtn");
  QVERIFY(applyButton);
  applyButton->click();
  dialog = options->findChild<QDialog*>();
  QTRY_VERIFY(dialog);
  allPages = dialog->findChild<QRadioButton*>("allPagesRB");
  applyLeft = dialog->findChild<QCheckBox*>("applyLeftCB");
  applyRight = dialog->findChild<QCheckBox*>("applyRightCB");
  applyTop = dialog->findChild<QCheckBox*>("applyTopCB");
  applyBottom = dialog->findChild<QCheckBox*>("applyBottomCB");
  applyDpiX = dialog->findChild<QCheckBox*>("applyDpiXCB");
  applyDpiY = dialog->findChild<QCheckBox*>("applyDpiYCB");
  buttonBox = dialog->findChild<QDialogButtonBox*>("buttonBox");
  QVERIFY(allPages);
  QVERIFY(applyLeft);
  QVERIFY(applyRight);
  QVERIFY(applyTop);
  QVERIFY(applyBottom);
  QVERIFY(applyDpiX);
  QVERIFY(applyDpiY);
  QVERIFY(buttonBox);

  allPages->setChecked(true);
  applyLeft->setChecked(false);
  applyRight->setChecked(false);
  applyTop->setChecked(false);
  applyBottom->setChecked(false);
  applyDpiX->setChecked(false);
  applyDpiY->setChecked(true);
  buttonBox->button(QDialogButtonBox::Ok)->click();

  QTRY_COMPARE_WITH_TIMEOUT(pages->toPageSequence(PAGE_VIEW).pageAt(secondPage).metadata().dpi().horizontal(), 300,
                            10000);
  QCOMPARE(pages->toPageSequence(PAGE_VIEW).pageAt(secondPage).metadata().dpi().vertical(), 400);
}

void TestMainWindowAsync::filterDockCanBeClosedAndReopenedFromViewMenu() {
  MainWindow window;
  window.resize(1100, 700);
  window.setDockWidgetsVisible(true);
  window.show();
  QTRY_VERIFY(window.filterDockWidget->isVisible());
  QVERIFY(window.filterDockWidget->features().testFlag(QDockWidget::DockWidgetClosable));

  auto* viewMenu = window.findChild<QMenu*>(QStringLiteral("menuView"));
  QVERIFY(viewMenu);
  QAction* filtersPanelAction = window.filterDockWidget->toggleViewAction();
  QVERIFY(viewMenu->actions().contains(filtersPanelAction));

  window.filterDockWidget->close();
  QTRY_VERIFY(!window.filterDockWidget->isVisible());
  QVERIFY(!filtersPanelAction->isChecked());
  filtersPanelAction->trigger();
  QTRY_VERIFY(window.filterDockWidget->isVisible());
  QVERIFY(filtersPanelAction->isChecked());
}

void TestMainWindowAsync::filterDockWidthRestoresFromConfiguration() {
  SettingsStore settings;
  const QString key = QStringLiteral("mainWindow/dockState");
  ByteArraySettingRestore settingRestore(settings, key);
  settings.remove(key);

  int expectedWidth = 0;
  {
    MainWindow window;
    window.resize(1100, 700);
    window.setDockWidgetsVisible(true);
    window.show();
    QTRY_VERIFY(window.filterDockWidget->isVisible());

    window.resizeDocks({window.filterDockWidget}, {350}, Qt::Horizontal);
    QTRY_VERIFY_WITH_TIMEOUT(window.filterDockWidget->width() >= 340, 5000);
    expectedWidth = window.filterDockWidget->width();

    window.setDockWidgetsVisible(false);
    settings.setValue(key, window.saveState(1));
  }

  {
    MainWindow window;
    window.resize(1100, 700);
    window.setDockWidgetsVisible(true);
    window.show();
    QTRY_COMPARE_WITH_TIMEOUT(window.filterDockWidget->width(), expectedWidth, 5000);
  }
}

void TestMainWindowAsync::sourceDpiChangesPersistInMargins() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString imagePath = directory.filePath("page.png");
  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  QVERIFY(image.save(imagePath));

  const ImageId imageId(core::toFileSystemPath(imagePath), 0);
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false)},
      Qt::LeftToRight);
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  const int pageLayoutFilterIdx = window.m_stages->pageLayoutFilterIdx();
  window.filterList->selectRow(pageLayoutFilterIdx);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, pageLayoutFilterIdx, 10000);
  QTRY_VERIFY_WITH_TIMEOUT(!window.m_optionsWidget.isNull(), 10000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  auto* dpiCombo = window.m_optionsWidget->findChild<QComboBox*>("sourceDpiCombo");
  auto* xDpi = window.m_optionsWidget->findChild<QLineEdit*>("sourceXDpi");
  auto* yDpi = window.m_optionsWidget->findChild<QLineEdit*>("sourceYDpi");
  auto* dpiLabel = window.m_optionsWidget->findChild<QLabel*>("sourceDpiLabel");
  auto* dpiValuesLayout = window.m_optionsWidget->findChild<QHBoxLayout*>("sourceDpiValuesLayout");
  QVERIFY(dpiCombo);
  QVERIFY(xDpi);
  QVERIFY(yDpi);
  QVERIFY(dpiLabel);
  QVERIFY(dpiValuesLayout);
  QCOMPARE(dpiLabel->text(), QStringLiteral("sDPI"));
  QCOMPARE(dpiValuesLayout->spacing(), 0);

  dpiCombo->setCurrentIndex(2);
  QVERIFY(QMetaObject::invokeMethod(window.m_optionsWidget.data(), "sourceDpiComboActivated", Qt::DirectConnection,
                                    Q_ARG(int, 2)));
  QCoreApplication::processEvents();
  QTRY_COMPARE_WITH_TIMEOUT(window.m_thumbSequence->toPageSequence().pageAt(size_t(0)).metadata().dpi(), Dpi(400, 400),
                            10000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  QCOMPARE(xDpi->text(), QStringLiteral("400"));
  QCOMPARE(yDpi->text(), QStringLiteral("400"));
  QCOMPARE(window.m_pages->toPageSequence(PAGE_VIEW).pageAt(size_t(0)).metadata().dpi(), Dpi(400, 400));

  xDpi->setText(QStringLiteral("600"));
  yDpi->setText(QStringLiteral("400"));
  QVERIFY(QMetaObject::invokeMethod(window.m_optionsWidget.data(), "sourceDpiEditingFinished", Qt::DirectConnection));
  QCoreApplication::processEvents();
  QTRY_COMPARE_WITH_TIMEOUT(window.m_thumbSequence->toPageSequence().pageAt(size_t(0)).metadata().dpi(), Dpi(600, 400),
                            10000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  QCOMPARE(xDpi->text(), QStringLiteral("600"));
  QCOMPARE(yDpi->text(), QStringLiteral("400"));
  QCOMPARE(window.m_pages->toPageSequence(PAGE_VIEW).pageAt(size_t(0)).metadata().dpi(), Dpi(600, 400));
}

void TestMainWindowAsync::marginsGuideContextMenuIsAvailableAcrossView() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString imagePath = directory.filePath("page.png");
  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  QVERIFY(image.save(imagePath));

  const ImageId imageId(core::toFileSystemPath(imagePath), 0);
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false)},
      Qt::LeftToRight);
  const QString projectPath = directory.filePath("project.ScanTailor");
  MainWindow window;
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()), core::toFileSystemPath(projectPath));
  window.resize(1100, 700);
  window.show();
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  const int pageLayoutFilterIdx = window.m_stages->pageLayoutFilterIdx();
  window.filterList->selectRow(pageLayoutFilterIdx);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, pageLayoutFilterIdx, 10000);
  QTRY_VERIFY_WITH_TIMEOUT(!window.m_optionsWidget.isNull(), 10000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  auto* view = window.findChild<page_layout::ImageView*>();
  QVERIFY(view);
  QMenu* menu = view->findChild<QMenu*>();
  QVERIFY(menu);
  QCOMPARE(menu->actions().at(0)->text(), QStringLiteral("Set position"));
  QCOMPARE(menu->actions().at(1)->text(), QStringLiteral("Add guide"));
  QCOMPARE(menu->actions().at(2)->text(), QStringLiteral("Add guide"));
  QVERIFY(!menu->actions().at(1)->icon().isNull());
  QVERIFY(!menu->actions().at(2)->icon().isNull());

  const QPoint center = view->imageToWidget().map(QPointF(image.width() / 2.0, image.height() / 2.0)).toPoint();
  const auto showContextMenuAt = [view, menu](const QPoint& pos) {
    QContextMenuEvent event(QContextMenuEvent::Mouse, pos, view->viewport()->mapToGlobal(pos));
    QApplication::sendEvent(view->viewport(), &event);
    QTRY_VERIFY(menu->isVisible());
  };
  const Qt::KeyboardModifiers guideDragModifiers = Qt::ControlModifier | Qt::AltModifier;
  const auto sendGuideDragMove = [view, guideDragModifiers](const QPoint& pos) {
    QMouseEvent event(QEvent::MouseMove, QPointF(pos), QPointF(view->viewport()->mapToGlobal(pos)), Qt::NoButton,
                      Qt::LeftButton, guideDragModifiers);
    QApplication::sendEvent(view->viewport(), &event);
  };
  const QPoint horizontalGuideStart = center + QPoint(30, 50);
  showContextMenuAt(horizontalGuideStart);
  QVERIFY(menu->actions().at(1)->isEnabled());
  menu->actions().at(1)->trigger();
  menu->close();
  showContextMenuAt(horizontalGuideStart);
  QVERIFY(menu->actions().at(4)->isVisible());
  menu->close();
  QCoreApplication::processEvents();
  QTest::keyPress(view, Qt::Key_Control, Qt::NoModifier);
  QTest::keyPress(view, Qt::Key_Alt, guideDragModifiers);
  QKeyEvent horizontalModifiersEvent(QEvent::KeyPress, Qt::Key_unknown, guideDragModifiers);
  QApplication::sendEvent(view, &horizontalModifiersEvent);
  QTest::mousePress(view->viewport(), Qt::LeftButton, guideDragModifiers, horizontalGuideStart);
  QVERIFY(view->interactionState().captured());
  QCOMPARE(view->viewport()->cursor().shape(), Qt::SplitVCursor);
  const QPoint horizontalGuideMoved = horizontalGuideStart + QPoint(0, 10);
  QCursor::setPos(view->viewport()->mapToGlobal(horizontalGuideMoved));
  sendGuideDragMove(horizontalGuideMoved);
  QTRY_VERIFY(!view->guideMeasurementText().isEmpty());
  QVERIFY(view->guideMeasurementText().contains(QStringLiteral("Top:")));
  QVERIFY(view->guideMeasurementText().contains(QStringLiteral("Bottom:")));
  QVERIFY(view->guideMeasurementText().contains(QStringLiteral("%")));
  QVERIFY(view->guideMeasurementText().contains(unitsToLocalizedString(UnitsProvider::getInstance().getUnits())));
  QCoreApplication::processEvents();
  const QImage horizontalGuideImage = view->viewport()->grab().toImage();
  const QPoint horizontalGuideAlongMove = horizontalGuideStart + QPoint(10, 10);
  QCursor::setPos(view->viewport()->mapToGlobal(horizontalGuideAlongMove));
  sendGuideDragMove(horizontalGuideAlongMove);
  QCursor::setPos(view->viewport()->mapToGlobal(horizontalGuideStart + QPoint(0, 10)));
  sendGuideDragMove(horizontalGuideStart + QPoint(0, 10));
  QCoreApplication::processEvents();
  QCOMPARE(view->viewport()->grab().toImage(), horizontalGuideImage);
  sendGuideDragMove(horizontalGuideStart);
  QTest::mouseRelease(view->viewport(), Qt::LeftButton, guideDragModifiers, horizontalGuideStart);
  QTest::keyRelease(view, Qt::Key_Alt);
  QTest::keyRelease(view, Qt::Key_Control);
  QVERIFY(view->guideMeasurementText().isEmpty());

  const QPoint verticalGuideStart = center + QPoint(50, 30);
  showContextMenuAt(verticalGuideStart);
  QVERIFY(menu->actions().at(2)->isEnabled());
  menu->actions().at(2)->trigger();
  menu->close();
  showContextMenuAt(verticalGuideStart);
  QVERIFY(menu->actions().at(4)->isVisible());
  menu->close();
  QCoreApplication::processEvents();
  QTest::keyPress(view, Qt::Key_Control, Qt::NoModifier);
  QTest::keyPress(view, Qt::Key_Alt, guideDragModifiers);
  QKeyEvent verticalModifiersEvent(QEvent::KeyPress, Qt::Key_unknown, guideDragModifiers);
  QApplication::sendEvent(view, &verticalModifiersEvent);
  QTest::mousePress(view->viewport(), Qt::LeftButton, guideDragModifiers, verticalGuideStart);
  QCOMPARE(view->viewport()->cursor().shape(), Qt::SplitHCursor);
  const QPoint verticalGuideMoved = verticalGuideStart + QPoint(10, 0);
  QCursor::setPos(view->viewport()->mapToGlobal(verticalGuideMoved));
  sendGuideDragMove(verticalGuideMoved);
  QTRY_VERIFY(!view->guideMeasurementText().isEmpty());
  QVERIFY(view->guideMeasurementText().contains(QStringLiteral("Left:")));
  QVERIFY(view->guideMeasurementText().contains(QStringLiteral("Right:")));
  QCoreApplication::processEvents();
  const QImage verticalGuideImage = view->viewport()->grab().toImage();
  const QPoint verticalGuideAlongMove = verticalGuideStart + QPoint(10, 10);
  QCursor::setPos(view->viewport()->mapToGlobal(verticalGuideAlongMove));
  sendGuideDragMove(verticalGuideAlongMove);
  QCursor::setPos(view->viewport()->mapToGlobal(verticalGuideStart + QPoint(10, 0)));
  sendGuideDragMove(verticalGuideStart + QPoint(10, 0));
  QCoreApplication::processEvents();
  QCOMPARE(view->viewport()->grab().toImage(), verticalGuideImage);
  sendGuideDragMove(verticalGuideStart);
  QTest::mouseRelease(view->viewport(), Qt::LeftButton, guideDragModifiers, verticalGuideStart);
  QTest::keyRelease(view, Qt::Key_Alt);
  QTest::keyRelease(view, Qt::Key_Control);
  QVERIFY(view->guideMeasurementText().isEmpty());

  showContextMenuAt(horizontalGuideStart + QPoint(0, 10));
  QVERIFY(menu->actions().at(4)->isVisible());
  menu->actions().at(4)->trigger();
  menu->close();
  showContextMenuAt(verticalGuideStart + QPoint(10, 0));
  QVERIFY(menu->actions().at(4)->isVisible());
  menu->actions().at(4)->trigger();
  menu->close();

  showContextMenuAt(center);
  QVERIFY(menu->actions().at(4)->isVisible());
  QVERIFY(menu->actions().at(0)->isVisible());
  bool positionDialogShown = false;
  bool positionDialogControlsPresent = false;
  QTimer::singleShot(0, view, [&]() {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if (!dialog) {
      return;
    }

    positionDialogShown = true;
    auto* sideCombo = dialog->findChild<QComboBox*>(QStringLiteral("guidePositionSideCombo"));
    auto* unitsCombo = dialog->findChild<QComboBox*>(QStringLiteral("guidePositionUnitsCombo"));
    auto* valueSpinBox = dialog->findChild<QDoubleSpinBox*>(QStringLiteral("guidePositionSpinBox"));
    auto* currentPositionLabel = dialog->findChild<QLabel*>(QStringLiteral("guidePositionCurrentValues"));
    const bool showsBothHorizontalSides = currentPositionLabel && currentPositionLabel->text().contains("Top:")
                                          && currentPositionLabel->text().contains("Bottom:");
    const bool showsBothVerticalSides = currentPositionLabel && currentPositionLabel->text().contains("Left:")
                                        && currentPositionLabel->text().contains("Right:");
    positionDialogControlsPresent = sideCombo && sideCombo->count() == 2 && unitsCombo && unitsCombo->count() == 2
                                    && unitsCombo->itemText(1) == QStringLiteral("Percent (%)") && valueSpinBox
                                    && valueSpinBox->maximum() > 0.0 && currentPositionLabel
                                    && currentPositionLabel->text().contains(QStringLiteral("%"))
                                    && currentPositionLabel->text().contains(QLatin1Char('\n'))
                                    && (showsBothHorizontalSides || showsBothVerticalSides);
    dialog->accept();
  });
  menu->actions().at(0)->trigger();
  QVERIFY(positionDialogShown);
  QVERIFY(positionDialogControlsPresent);

  showContextMenuAt(center);
  QVERIFY(menu->actions().at(4)->isVisible());
  menu->actions().at(4)->trigger();
  menu->close();
  showContextMenuAt(center);
  QVERIFY(menu->actions().at(4)->isVisible());
  menu->actions().at(4)->trigger();
  menu->close();

  showContextMenuAt(center);
  QVERIFY(!menu->actions().at(0)->isVisible());
  QVERIFY(!menu->actions().at(3)->isVisible());
  QVERIFY(!menu->actions().at(4)->isVisible());
  QVERIFY(menu->actions().at(1)->isEnabled());
  QVERIFY(menu->actions().at(2)->isEnabled());
  menu->actions().at(1)->trigger();
  menu->close();

  const QPoint outsideX(view->viewport()->rect().left(), center.y());
  showContextMenuAt(outsideX);
  QVERIFY(menu->actions().at(1)->isVisible());
  QVERIFY(menu->actions().at(2)->isVisible());
  QVERIFY(menu->actions().at(1)->isEnabled());
  QVERIFY(!menu->actions().at(2)->isEnabled());
  menu->close();

  const QPoint outsideY(center.x(), view->viewport()->rect().top());
  showContextMenuAt(outsideY);
  QVERIFY(!menu->actions().at(1)->isEnabled());
  QVERIFY(menu->actions().at(2)->isEnabled());
  QVERIFY(menu->actions().at(3)->isVisible());
  menu->actions().at(3)->trigger();
  menu->close();

  window.saveProjectTriggered();
  QVERIFY(QFileInfo::exists(projectPath));
  QFile projectFile(projectPath);
  QVERIFY(projectFile.open(QIODevice::ReadOnly));
  QDomDocument projectDocument;
  QVERIFY(projectDocument.setContent(&projectFile));
  const QDomElement pageLayout = projectDocument.elementsByTagName("page-layout").at(0).toElement();
  QCOMPARE(pageLayout.attribute("guidesInitialized"), QStringLiteral("1"));
  QVERIFY(pageLayout.firstChildElement("guides").isNull());

  QPointer<page_layout::ImageView> oldView(view);
  window.openProject(projectPath);
  QTRY_VERIFY_WITH_TIMEOUT(oldView.isNull(), 10000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  window.filterList->selectRow(pageLayoutFilterIdx);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, pageLayoutFilterIdx, 10000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  view = window.findChild<page_layout::ImageView*>();
  QVERIFY(view);
  menu = view->findChild<QMenu*>();
  QVERIFY(menu);
  const QPoint reopenedCenter = view->imageToWidget().map(QPointF(image.width() / 2.0, image.height() / 2.0)).toPoint();
  QContextMenuEvent reopenedEvent(QContextMenuEvent::Mouse, reopenedCenter,
                                  view->viewport()->mapToGlobal(reopenedCenter));
  QApplication::sendEvent(view->viewport(), &reopenedEvent);
  QTRY_VERIFY(menu->isVisible());
  QVERIFY(!menu->actions().at(0)->isVisible());
  QVERIFY(!menu->actions().at(3)->isVisible());
  QVERIFY(!menu->actions().at(4)->isVisible());
}

void TestMainWindowAsync::batchProcessingBenchmark() {
  const QString projectPath = qEnvironmentVariable("SCANTAILOR_BATCH_BENCH_PROJECT");
  if (projectPath.isEmpty()) {
    QSKIP("Set SCANTAILOR_BATCH_BENCH_PROJECT to run the opt-in batch benchmark.");
  }
  QVERIFY2(QFileInfo(projectPath).isFile(), qPrintable(QString("Project file does not exist: %1").arg(projectPath)));

  const QString stage = qEnvironmentVariable("SCANTAILOR_BATCH_BENCH_STAGE", "page-layout");
  QString batchWarning;
  MainWindow window(core::toFileSystemPath(QFileInfo(projectPath).absolutePath()));
  int filterIndex = -1;
  if (stage == "fix-orientation") {
    filterIndex = window.m_stages->fixOrientationFilterIdx();
  } else if (stage == "select-content") {
    filterIndex = window.m_stages->selectContentFilterIdx();
  } else if (stage == "page-layout") {
    filterIndex = window.m_stages->pageLayoutFilterIdx();
  } else if (stage == "output") {
    filterIndex = window.m_stages->outputFilterIdx();
  } else {
    QFAIL("SCANTAILOR_BATCH_BENCH_STAGE must be fix-orientation, select-content, page-layout, or output.");
  }

  QTimer dialogWatcher;
  connect(&dialogWatcher, &QTimer::timeout, &window, [&batchWarning]() {
    auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    if (!dialog) {
      return;
    }
    if (dialog->windowTitle() == QObject::tr("Batch processing")) {
      batchWarning = dialog->text();
    }
    dialog->accept();
  });
  dialogWatcher.start(25);

  window.openProject(projectPath);
  QTRY_VERIFY_WITH_TIMEOUT(window.isProjectLoaded(), 120000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 120000);

  window.filterList->selectRow(filterIndex);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, filterIndex, 120000);
  QTRY_VERIFY_WITH_TIMEOUT(!window.m_waitingForCancelledTasks, 120000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 120000);

  QElapsedTimer timer;
  timer.start();
  window.startBatchProcessing();
  QVERIFY(window.isBatchProcessingInProgress());
  QTRY_VERIFY_WITH_TIMEOUT(!window.isBatchProcessingInProgress(), 1800000);
  const qint64 elapsedMs = timer.elapsed();

  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 120000);
  QTest::qWait(50);
  dialogWatcher.stop();
  QVERIFY2(batchWarning.isEmpty(), qPrintable(batchWarning));

  qInfo().noquote() << QStringLiteral("PR196_BATCH_BENCH stage=%1 pages=%2 elapsed_ms=%3")
                           .arg(stage)
                           .arg(static_cast<qulonglong>(window.allPages().numPages()))
                           .arg(elapsedMs);
}

void TestMainWindowAsync::saveRegionSignalDoesNotDuplicateAfterOptionsWidgetReinstall() {
  MainWindow window;
  auto settings = std::make_shared<page_number::Settings>();
  auto pages = std::make_shared<ProjectPages>();
  const PageSelectionAccessor pageSelectionAccessor(nullptr);
  const PageId pageId(ImageId(std::filesystem::path("save-region-connection.tif")));
  auto* optionsWidget = new page_number::OptionsWidget(settings, pages, pageSelectionAccessor);
  optionsWidget->preUpdateUI(pageId);

  window.setOptionsWidget(optionsWidget, MainWindow::KEEP_OWNERSHIP);
  window.removeFilterOptionsWidget();
  window.setOptionsWidget(optionsWidget, MainWindow::KEEP_OWNERSHIP);

  int warningCount = 0;
  QTimer warningTimer;
  QObject::connect(&warningTimer, &QTimer::timeout, &window, [&warningCount] {
    auto* const messageBox = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    if (messageBox) {
      ++warningCount;
      messageBox->accept();
    }
  });
  warningTimer.start(1);
  optionsWidget->saveCurrentPageRegion();
  warningTimer.stop();

  QCOMPARE(warningCount, 1);
}

void TestMainWindowAsync::pageNumberOcrIndicatorIgnoresPageProcessing() {
  MainWindow window;
  auto settings = std::make_shared<page_number::Settings>();
  auto pages = std::make_shared<ProjectPages>();
  auto* optionsWidget = new page_number::OptionsWidget(settings, pages, PageSelectionAccessor(nullptr));
  window.setOptionsWidget(optionsWidget, MainWindow::KEEP_OWNERSHIP);
  auto* indicator = optionsWidget->findChild<QLabel*>(QStringLiteral("pageNumberProcessingIndicator"));
  QVERIFY(indicator);
  const QString idle = indicator->toolTip();

  QSemaphore started;
  QSemaphore release;
  const auto task = std::make_shared<BlockingTask>(started, release, [] {});
  window.m_workerThreadPool->submitTask(task);
  const bool inactiveWhileBusy = indicator->toolTip() == idle;
  window.removeFilterOptionsWidget();
  window.setOptionsWidget(optionsWidget, MainWindow::KEEP_OWNERSHIP);
  const bool inactiveAfterReinstall = indicator->toolTip() == idle;
  task->cancel();
  release.release();
  QTRY_VERIFY(window.m_workerThreadPool->isIdle());
  QVERIFY(inactiveWhileBusy);
  QVERIFY(inactiveAfterReinstall);
}

void TestMainWindowAsync::pageNumberStatisticsNavigateMainWindow() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QImage image(100, 120, QImage::Format_RGB32);
  image.fill(Qt::white);
  std::vector<ImageInfo> images;
  for (int index = 0; index < 2; ++index) {
    const QString path = directory.filePath(QStringLiteral("page%1.png").arg(index));
    QVERIFY(image.save(path));
    images.emplace_back(ImageId(core::toFileSystemPath(path)), ImageMetadata(image.size(), Dpi(300, 300)), 1, false,
                        false);
  }
  auto pages = std::make_shared<ProjectPages>(images, Qt::LeftToRight);
  MainWindow window;
  window.show();
  window.switchToNewProject(pages, core::toFileSystemPath(directory.path()));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  const int filterIndex = window.m_stages->pageNumberFilterIdx();
  window.filterList->selectRow(filterIndex);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, filterIndex, 10000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  const PageSequence pageSequence = pages->toPageSequence(PAGE_VIEW);
  const PageId target = pageSequence.pageAt(1).id();
  QVERIFY(window.m_thumbSequence->selectionLeader().id() != target);

  const auto& filter = window.m_stages->pageNumberFilter();
  const auto settings = filter->settings();
  settings->setOcrResult(target, QString(), -1.0, QRectF(), QStringLiteral("OCR failed"),
                         settings->configurationRevision(), settings->regionRevision(target));
  auto* options = filter->optionsWidget();
  options->postUpdateUI();
  auto* statisticsGroup = options->findChild<CollapsibleGroupBox*>(QStringLiteral("pageNumberStatisticsGroup"));
  auto* statistics = options->findChild<QLabel*>(QStringLiteral("pageNumberStatistics"));
  QVERIFY(statisticsGroup);
  QVERIFY(statistics);
  statisticsGroup->setCollapsed(false);
  QMetaObject::invokeMethod(statistics, "linkActivated", Qt::DirectConnection,
                            Q_ARG(QString, QStringLiteral("errors")));
  auto* menu = options->findChild<QMenu*>(QStringLiteral("pageNumberStatisticsPages"));
  QVERIFY(menu);
  QCOMPARE(menu->actions().size(), 1);
  QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(menu->actions().front()).center());
  QTRY_VERIFY_WITH_TIMEOUT(window.m_thumbSequence->selectionLeader().id() == target, 10000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  const PageId firstPage = pageSequence.pageAt(0).id();
  for (const PageId& pageId : {firstPage, target}) {
    settings->setOcrResult(pageId, pageId == firstPage ? QStringLiteral("1") : QStringLiteral("2"), 90.0,
                           QRectF(0.1, 0.1, 0.1, 0.1), QString(), settings->configurationRevision(),
                           settings->regionRevision(pageId));
    QVERIFY(settings->setNumberConfirmed(pageId, true));
  }
  options->postUpdateUI();
  const QModelIndex pageNumberStatusIndex = window.filterList->model()->index(filterIndex, 0);
  window.refreshFilterStatuses();
  const auto pageNumberStatus
      = [&] { return window.filterList->model()->data(pageNumberStatusIndex, Qt::ToolTipRole).toString(); };
  QVERIFY(pageNumberStatus().startsWith(QStringLiteral("Ready for all 2 pages.")));
  auto* validNumber = options->findChild<QCheckBox*>(QStringLiteral("validPageNumber"));
  QVERIFY(validNumber && validNumber->isChecked());
  validNumber->setChecked(false);
  QTRY_VERIFY_WITH_TIMEOUT(pageNumberStatus().startsWith(QStringLiteral("1 of 2 pages need attention.")), 10000);
}

void TestMainWindowAsync::deskewModeSwitchRefreshesStageStatus() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QImage image(480, 560, QImage::Format_RGB32);
  image.fill(Qt::white);
  {
    QPainter painter(&image);
    for (int y = 60; y <= 490; y += 28) {
      for (int x = 40; x <= 440; x += 8) {
        painter.fillRect(QRect(x, y, 5, 9 + x % 4), Qt::black);
      }
    }
  }
  const QString imagePath = directory.filePath(QStringLiteral("deskew.png"));
  QVERIFY(image.save(imagePath));
  const ImageMetadata metadata(image.size(), Dpi(300, 300));
  const ImageInfo page(ImageId(core::toFileSystemPath(imagePath)), metadata, 1, false, false);

  MainWindow window;
  window.show();
  window.switchToNewProject(std::make_shared<ProjectPages>(std::vector<ImageInfo>{page}, Qt::LeftToRight),
                            core::toFileSystemPath(directory.path()));
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);

  const int deskewFilterIdx = window.m_stages->deskewFilterIdx();
  window.filterList->selectRow(deskewFilterIdx);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, deskewFilterIdx, 10000);
  QTRY_VERIFY_WITH_TIMEOUT(!window.m_optionsWidget.isNull(), 10000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  auto* autoButton = window.m_optionsWidget->findChild<QPushButton*>(QStringLiteral("autoBtn"));
  auto* manualButton = window.m_optionsWidget->findChild<QPushButton*>(QStringLiteral("manualBtn"));
  QVERIFY(autoButton);
  QVERIFY(manualButton);
  QVERIFY(autoButton->isChecked());

  const QModelIndex deskewStatusIndex = window.filterList->model()->index(deskewFilterIdx, 0);
  const QModelIndex selectContentStatusIndex
      = window.filterList->model()->index(window.m_stages->selectContentFilterIdx(), 0);
  const auto deskewStatus
      = [&] { return window.filterList->model()->data(deskewStatusIndex, Qt::ToolTipRole).toString(); };
  const auto selectContentStatus
      = [&] { return window.filterList->model()->data(selectContentStatusIndex, Qt::ToolTipRole).toString(); };
  window.refreshFilterStatuses();
  QVERIFY(deskewStatus().startsWith(QStringLiteral("Ready for all 1 pages.")));

  int resultCount = 0;
  connect(window.m_workerThreadPool.get(), &WorkerThreadPool::taskResult, &window,
          [&resultCount](const BackgroundTaskPtr&, const FilterResultPtr&, const QString&) { ++resultCount; });
  int previousResultCount = resultCount;
  manualButton->click();
  QTRY_VERIFY_WITH_TIMEOUT(resultCount > previousResultCount, 10000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  QTRY_VERIFY_WITH_TIMEOUT(deskewStatus().startsWith(QStringLiteral("Ready for all 1 pages.")), 10000);

  previousResultCount = resultCount;
  autoButton->click();
  QTRY_VERIFY_WITH_TIMEOUT(resultCount > previousResultCount, 10000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 10000);
  QTRY_VERIFY_WITH_TIMEOUT(deskewStatus().startsWith(QStringLiteral("Ready for all 1 pages.")), 10000);
  QVERIFY(selectContentStatus().startsWith(QStringLiteral("1 of 1 pages need attention.")));
}

void TestMainWindowAsync::stageSwitchBenchmark() {
  const QString projectPath = qEnvironmentVariable("SCANTAILOR_BATCH_BENCH_PROJECT");
  if (projectPath.isEmpty()) {
    QSKIP("Set SCANTAILOR_BATCH_BENCH_PROJECT to run the opt-in stage-switch benchmark.");
  }
  QVERIFY2(QFileInfo(projectPath).isFile(), qPrintable(QString("Project file does not exist: %1").arg(projectPath)));

  MainWindow window(core::toFileSystemPath(QFileInfo(projectPath).absolutePath()));
  window.openProject(projectPath);
  QTRY_VERIFY_WITH_TIMEOUT(window.isProjectLoaded(), 120000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 120000);
  window.show();
  QTest::qWait(100);

  const int fixOrientation = window.m_stages->fixOrientationFilterIdx();
  const int pageLayout = window.m_stages->pageLayoutFilterIdx();
  window.filterList->selectRow(pageLayout);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, pageLayout, 120000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 120000);
  window.filterList->selectRow(fixOrientation);
  QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, fixOrientation, 120000);
  QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 120000);
  QTest::qWait(100);

  for (int iteration = 0; iteration < 6; ++iteration) {
    const int target = (iteration % 2 == 0) ? pageLayout : fixOrientation;
    QElapsedTimer timer;
    timer.start();
    window.filterList->selectRow(target);
    QTRY_COMPARE_WITH_TIMEOUT(window.m_curFilter, target, 120000);
    QTRY_VERIFY_WITH_TIMEOUT(!window.m_waitingForCancelledTasks, 120000);
    QTRY_VERIFY_WITH_TIMEOUT(window.m_workerThreadPool->isIdle(), 120000);
    window.repaint();
    QApplication::processEvents();
    const qint64 elapsedUs = timer.nsecsElapsed() / 1000;
    qInfo().noquote() << QStringLiteral("PR196_STAGE_SWITCH_BENCH target=%1 pages=%2 elapsed_us=%3")
                             .arg(target == pageLayout ? "page-layout" : "fix-orientation")
                             .arg(static_cast<qulonglong>(window.allPages().numPages()))
                             .arg(elapsedUs);
  }
}
