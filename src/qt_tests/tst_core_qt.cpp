// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "tst_core_qt.h"

#include <Dpi.h>
#include <PageSizePresets.h>
#include <PathUtils.h>
#include <SmartFilenameOrdering.h>
#include <Units.h>
#include <UnitsConverter.h>
#include <filters/page_layout/Filter.h>
#include <filters/page_layout/Params.h>
#include <filters/page_layout/Utils.h>
#include <filters/page_split/Filter.h>
#include <filters/select_content/CacheDrivenTask.h>
#include <filters/select_content/Dependencies.h>
#include <filters/select_content/ImageView.h>
#include <filters/select_content/OptionsWidget.h>
#include <filters/select_content/Settings.h>
#include <filters/select_content/Task.h>
#include <foundation/Utils.h>

#include <QAction>
#include <QComboBox>
#include <QDomDocument>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QMouseEvent>
#include <QPushButton>
#include <QSemaphore>
#include <QSignalSpy>
#include <QString>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <cmath>
#include <stdexcept>
#include <utility>

#include "AbstractCommand.h"
#include "BackgroundExecutor.h"
#include "BackgroundTask.h"
#include "BasicImageView.h"
#include "CompositeCacheDrivenTask.h"
#include "ContentBoxCollector.h"
#include "ContentBoxPropagator.h"
#include "FileNameDisambiguator.h"
#include "FilterData.h"
#include "FilterResult.h"
#include "ImageInfo.h"
#include "ImageTransformation.h"
#include "OutputFileNameGenerator.h"
#include "PageSelectionAccessor.h"
#include "ProcessingTaskQueue.h"
#include "ProjectPages.h"
#include "ProjectReader.h"
#include "ProjectWriter.h"
#include "SelectedPage.h"
#include "WorkerThreadPool.h"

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

class CapturedContentBox : public ContentBoxCollector {
 public:
  void process(const ImageTransformation&, const QRectF& page, const QRectF& content, bool enabled) override {
    called = true;
    pageRect = page;
    contentRect = content;
    pageEnabled = enabled;
  }

  bool called = false;
  bool pageEnabled = false;
  QRectF pageRect;
  QRectF contentRect;
};

struct AsyncTaskState {
  bool failed = false;
  bool resultEventReceived = false;
  QString errorMessage;
};

class ResultCallback : public AbstractCommand<void> {
 public:
  explicit ResultCallback(const bool throwOnRun) : m_throwOnRun(throwOnRun) {}

  void operator()() override {
    if (m_throwOnRun) {
      throw std::runtime_error("result callback failed");
    }
  }

 private:
  bool m_throwOnRun;
};

class FailingExecutorTask : public BackgroundExecutor::Task {
 public:
  enum class FailurePoint { Worker, Unknown, ResultCallback };

  FailingExecutorTask(AsyncTaskState& state, const FailurePoint failurePoint)
      : m_state(state), m_failurePoint(failurePoint) {}

  BackgroundExecutor::TaskResultPtr operator()() override {
    if (m_failurePoint == FailurePoint::Worker) {
      throw std::runtime_error("worker failed");
    }
    if (m_failurePoint == FailurePoint::Unknown) {
      throw 42;
    }
    return std::make_shared<ResultCallback>(true);
  }

  void handleException(const QString& message) override {
    m_state.failed = true;
    m_state.errorMessage = message;
  }

 private:
  AsyncTaskState& m_state;
  FailurePoint m_failurePoint;
};

class FailingFilterResult : public FilterResult {
 public:
  FailingFilterResult(AsyncTaskState& state, QString message) : m_state(state), m_message(std::move(message)) {}

  void updateUI(FilterUiInterface*) override {
    m_state.failed = true;
    m_state.errorMessage = m_message;
  }

  std::shared_ptr<AbstractFilter> filter() override { return nullptr; }

 private:
  AsyncTaskState& m_state;
  QString m_message;
};

class FailingBackgroundTask : public BackgroundTask {
 public:
  enum class ResultFactoryFailure { None, Null, Throw };

  explicit FailingBackgroundTask(AsyncTaskState& state,
                                 const ResultFactoryFailure resultFactoryFailure = ResultFactoryFailure::None)
      : BackgroundTask(INTERACTIVE), m_state(state), m_resultFactoryFailure(resultFactoryFailure) {}

  FilterResultPtr operator()() override { throw std::runtime_error("page processing failed"); }

  FilterResultPtr exceptionResult(const QString& message) override {
    if (m_resultFactoryFailure == ResultFactoryFailure::Null) {
      return nullptr;
    }
    if (m_resultFactoryFailure == ResultFactoryFailure::Throw) {
      throw std::runtime_error("error result creation failed");
    }
    return std::make_shared<FailingFilterResult>(m_state, message);
  }

 private:
  AsyncTaskState& m_state;
  ResultFactoryFailure m_resultFactoryFailure;
};

class UnexpectedlyCancelledBackgroundTask : public BackgroundTask {
 public:
  UnexpectedlyCancelledBackgroundTask() : BackgroundTask(INTERACTIVE) {}

  FilterResultPtr operator()() override { throw CancelledException(); }

  FilterResultPtr exceptionResult(const QString&) override { return nullptr; }
};

class EmptyResultBackgroundTask : public BackgroundTask {
 public:
  EmptyResultBackgroundTask() : BackgroundTask(BATCH) {}

  FilterResultPtr operator()() override { return nullptr; }

  FilterResultPtr exceptionResult(const QString&) override { return nullptr; }
};

class InterruptedContentTask : public BackgroundTask {
 public:
  InterruptedContentTask(std::shared_ptr<select_content::Settings> settings,
                         PageId pageId,
                         select_content::Params params,
                         QSemaphore& started,
                         QSemaphore& release)
      : BackgroundTask(BATCH),
        m_settings(std::move(settings)),
        m_pageId(std::move(pageId)),
        m_params(std::move(params)),
        m_started(started),
        m_release(release) {}

  FilterResultPtr operator()() override {
    m_settings->setPageParams(m_pageId, m_params);
    m_started.release();
    if (!m_release.tryAcquire(1, 10000)) {
      throw std::runtime_error("test worker timed out");
    }
    throwIfCancelled();
    return nullptr;
  }

  FilterResultPtr exceptionResult(const QString&) override { return nullptr; }

 private:
  std::shared_ptr<select_content::Settings> m_settings;
  PageId m_pageId;
  select_content::Params m_params;
  QSemaphore& m_started;
  QSemaphore& m_release;
};

}  // namespace

void TestCoreQt::testCancelledTasksFinishAsynchronously() {
  const auto settings = std::make_shared<select_content::Settings>();
  const PageId pageId(ImageId("/page.tif", 0), PageId::SINGLE_PAGE);
  const ImageTransformation xform(QRectF(0, 0, 200, 300), Dpi(300, 300));
  const select_content::Dependencies deps(xform.resultingPreCropArea(), MODE_MANUAL, MODE_MANUAL, false);
  const select_content::Params params(QRectF(10, 10, 100, 100), QSizeF(10, 10), QRectF(0, 0, 200, 300), deps,
                                      MODE_MANUAL, MODE_MANUAL, false);
  QSemaphore started;
  QSemaphore release;
  const auto task = std::make_shared<InterruptedContentTask>(settings, pageId, params, started, release);
  WorkerThreadPool workerPool;
  QSignalSpy idleSpy(&workerPool, &WorkerThreadPool::idle);
  workerPool.submitTask(task);
  QTRY_VERIFY(started.available() == 1);
  task->cancel();

  AsyncTaskState state;
  const auto alreadyCancelled = std::make_shared<FailingBackgroundTask>(state);
  alreadyCancelled->cancel();
  workerPool.submitTask(alreadyCancelled);
  bool eventLoopResponsive = false;
  QTimer::singleShot(0, [&eventLoopResponsive]() { eventLoopResponsive = true; });
  QTRY_VERIFY(eventLoopResponsive);
  QVERIFY(!workerPool.isIdle());
  QCOMPARE(idleSpy.count(), 0);

  release.release();
  QTRY_VERIFY(workerPool.isIdle());
  QCOMPARE(idleSpy.count(), 1);
  QVERIFY(!state.failed);
}

void TestCoreQt::testCancelledContentUpdateIsPropagatedBeforeSave() {
  const ImageMetadata metadata(QSize(200, 300), Dpi(300, 300));
  const ImageId imageId("/page.tif", 0);
  const PageId pageId(imageId, PageId::SINGLE_PAGE);
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, metadata, 1, false, false)}, Qt::LeftToRight);
  const auto contentSettings = std::make_shared<select_content::Settings>();
  const ImageTransformation xform(QRectF(0, 0, 200, 300), Dpi(300, 300));
  const select_content::Dependencies deps(xform.resultingPreCropArea(), MODE_MANUAL, MODE_MANUAL, false);
  const QRectF pageRect(5, 6, 180, 280);
  const QRectF oldContent(15, 20, 140, 230);
  const QRectF newContent(25, 30, 130, 210);
  const auto filter = std::make_shared<page_layout::Filter>(pages, PageSelectionAccessor(nullptr));
  filter->setContentBox(pageId, xform, pageRect, oldContent);
  const auto cache = std::make_shared<SelectContentCache>(contentSettings, xform);
  ContentBoxPropagator propagator(filter, cache);
  QSemaphore started;
  QSemaphore release;
  const auto task = std::make_shared<InterruptedContentTask>(
      contentSettings, pageId,
      select_content::Params(newContent, QSizeF(10, 10), pageRect, deps, MODE_MANUAL, MODE_MANUAL, false), started,
      release);
  WorkerThreadPool workerPool;
  connect(&workerPool, &WorkerThreadPool::idle, this, [&]() { propagator.propagate(*pages); });
  workerPool.submitTask(task);
  QTRY_VERIFY(started.available() == 1);
  task->cancel();
  release.release();
  QTRY_VERIFY(workerPool.isIdle());

  const QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const OutputFileNameGenerator output(std::make_shared<FileNameDisambiguator>(),
                                       core::toFileSystemPath(directory.path()), Qt::LeftToRight);
  const ProjectWriter writer(pages, SelectedPage(), output);
  const QString projectPath = directory.filePath("project.scan");
  QString error;
  QVERIFY2(writer.write(core::toFileSystemPath(projectPath), {filter}, &error), qPrintable(error));
  QFile file(projectPath);
  QVERIFY(file.open(QIODevice::ReadOnly));
  QDomDocument document;
  QVERIFY(document.setContent(&file));
  const QDomElement page = document.elementsByTagName("page-layout").at(0).toElement().firstChildElement("page");
  QVERIFY(!page.isNull());
  const page_layout::Params saved(page.firstChildElement("params"));
  QCOMPARE(saved.pageRect(), pageRect);
  QCOMPARE(saved.contentRect(), newContent);
}

void TestCoreQt::testContentBoxPropagationPersistsGeometry() {
  const ImageMetadata metadata(QSize(200, 300), Dpi(300, 300));
  const ImageId firstId("/first.tif", 0);
  const ImageId secondId("/second.tif", 0);
  const auto pages
      = std::make_shared<ProjectPages>(std::vector<ImageInfo>{ImageInfo(firstId, metadata, 1, false, false),
                                                              ImageInfo(secondId, metadata, 1, false, false)},
                                       Qt::LeftToRight);
  const auto contentSettings = std::make_shared<select_content::Settings>();
  const ImageTransformation xform(QRectF(0, 0, 200, 300), Dpi(300, 300));
  const select_content::Dependencies deps(xform.resultingPreCropArea(), MODE_MANUAL, MODE_MANUAL, false);
  const QRectF pageRect(5, 6, 180, 280);
  const QRectF contentRects[] = {QRectF(15, 20, 140, 230), QRectF(25, 30, 130, 210)};
  const PageId pageIds[] = {PageId(firstId, PageId::SINGLE_PAGE), PageId(secondId, PageId::SINGLE_PAGE)};
  for (int i = 0; i < 2; ++i) {
    contentSettings->setPageParams(pageIds[i], select_content::Params(contentRects[i], QSizeF(10, 10), pageRect, deps,
                                                                      MODE_MANUAL, MODE_MANUAL, false));
  }

  const auto filter = std::make_shared<page_layout::Filter>(pages, PageSelectionAccessor(nullptr));
  const auto cache = std::make_shared<SelectContentCache>(contentSettings, xform);
  ContentBoxPropagator(filter, cache).propagate(*pages);
  filter->restorePageSettings(
      pageIds[0],
      {Margins(2, 2, 2, 2), page_layout::Alignment(page_layout::Alignment::TOP, page_layout::Alignment::LEFT), false});

  const QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const OutputFileNameGenerator output(std::make_shared<FileNameDisambiguator>(),
                                       core::toFileSystemPath(directory.path()), Qt::LeftToRight);
  const ProjectWriter writer(pages, SelectedPage(), output);
  const QString projectPath = directory.filePath("project.scan");
  QString error;
  QVERIFY2(writer.write(core::toFileSystemPath(projectPath), {filter}, &error), qPrintable(error));
  QFile file(projectPath);
  QVERIFY(file.open(QIODevice::ReadOnly));
  QDomDocument document;
  QVERIFY(document.setContent(&file));
  const QDomNodeList savedPages = document.elementsByTagName("page-layout").at(0).toElement().elementsByTagName("page");
  QCOMPARE(savedPages.size(), 2);
  const page_layout::Params original(savedPages.at(0).firstChildElement("params"));
  for (int i = 0; i < 2; ++i) {
    const QDomElement paramsElement = savedPages.at(i).firstChildElement("params");
    QVERIFY(!paramsElement.isNull());
    const page_layout::Params params(paramsElement);
    QCOMPARE(params.pageRect(), pageRect);
    QCOMPARE(params.contentRect(), contentRects[i]);
    QVERIFY(!params.contentSizeMM().isEmpty());
  }

  const QRectF changedContent(35, 40, 100, 180);
  for (const PageId& pageId : pageIds) {
    contentSettings->setPageParams(pageId, select_content::Params(changedContent, QSizeF(10, 10), pageRect, deps,
                                                                  MODE_MANUAL, MODE_MANUAL, false));
  }
  ContentBoxPropagator(filter, cache).propagateImages(*pages, {firstId});
  QDomDocument partialDocument;
  const QDomNodeList partiallyUpdated = filter->saveSettings(writer, partialDocument).elementsByTagName("page");
  QCOMPARE(partiallyUpdated.size(), 2);
  QCOMPARE(page_layout::Params(partiallyUpdated.at(0).firstChildElement("params")).contentRect(), changedContent);
  QCOMPARE(page_layout::Params(partiallyUpdated.at(1).firstChildElement("params")).contentRect(), contentRects[1]);
  const page_layout::Params updated(partiallyUpdated.at(0).firstChildElement("params"));
  const QSizeF aggregate(page_layout::Utils::calcRectSizeMM(xform, pageRect));
  const auto outputCenter = [&](const page_layout::Params& params) {
    const QPolygonF content(xform.transformBack().map(params.contentRect()));
    return xform.transform()
        .map(page_layout::Utils::calcPageRectPhys(xform, content, params, aggregate))
        .boundingRect()
        .center();
  };
  const QPointF oldCenter(outputCenter(original));
  const QPointF newCenter(outputCenter(updated));
  QVERIFY(std::abs(oldCenter.x() - newCenter.x()) < 0.0001);
  QVERIFY(std::abs(oldCenter.y() - newCenter.y()) < 0.0001);

  contentSettings->clearPageParams(pageIds[1]);
  ContentBoxPropagator(filter, cache).propagate(*pages);
  QDomDocument updatedDocument;
  const QDomElement updatedFilter = filter->saveSettings(writer, updatedDocument);
  const QDomNodeList updatedPages = updatedFilter.elementsByTagName("page");
  QCOMPARE(updatedPages.size(), 2);
  const page_layout::Params unchanged(updatedPages.at(0).firstChildElement("params"));
  const page_layout::Params unavailable(updatedPages.at(1).firstChildElement("params"));
  QCOMPARE(unchanged.contentRect(), changedContent);
  QVERIFY(unavailable.contentRect().isEmpty());
  QVERIFY(unavailable.contentSizeMM().isEmpty());
}

void TestCoreQt::testImageViewResizePreservesZoomFocalPoint() {
  QImage image(1600, 1200, QImage::Format_RGB32);
  image.fill(Qt::white);

  BasicImageView view(image);
  view.resize(900, 700);
  view.show();
  QTRY_VERIFY(view.maximumViewportSize().width() > 0);

  const QSize oldViewportSize = view.maximumViewportSize();
  const QPointF oldCenter(oldViewportSize.width() / 2.0, oldViewportSize.height() / 2.0);
  const QPointF focalOffset(120.0, -80.0);
  view.setWidgetFocalPointWithoutMoving(oldCenter + focalOffset);
  view.setZoomLevel(2.0);

  view.resize(700, 700);
  QTRY_VERIFY(view.maximumViewportSize().width() != oldViewportSize.width());

  const QSize newViewportSize = view.maximumViewportSize();
  const QPointF newCenter(newViewportSize.width() / 2.0, newViewportSize.height() / 2.0);
  QCOMPARE(view.getWidgetFocalPoint() - newCenter, focalOffset);
}

void TestCoreQt::testPerSpreadReadingDirectionPersistsAndAffectsOutputNames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  const QString imagePath = directory.filePath("spread.png");
  QImage image(QSize(200, 120), QImage::Format_RGB32);
  image.fill(Qt::white);
  QVERIFY(image.save(imagePath));

  const ImageId imageId(core::toFileSystemPath(imagePath), 0);
  const ImageMetadata metadata(QSize(200, 120), Dpi(300, 300));
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, metadata, 2, false, false)}, Qt::LeftToRight);
  const OutputFileNameGenerator output(std::make_shared<FileNameDisambiguator>(),
                                       core::toFileSystemPath(directory.path()), Qt::LeftToRight, pages);

  QVERIFY(output.fileNameFor(PageId(imageId, PageId::LEFT_PAGE)).endsWith(QStringLiteral("_1L.tif")));
  pages->setLayoutDirectionFor(imageId, Qt::RightToLeft);
  QVERIFY(output.fileNameFor(PageId(imageId, PageId::LEFT_PAGE)).endsWith(QStringLiteral("_2L.tif")));

  const auto splitFilter = std::make_shared<page_split::Filter>(pages, PageSelectionAccessor(nullptr));
  const ProjectWriter writer(pages, SelectedPage(), output);
  const QString projectPath = directory.filePath("project.ScanTailor");
  QString error;
  QVERIFY2(writer.write(core::toFileSystemPath(projectPath), {splitFilter}, &error), qPrintable(error));

  QFile projectFile(projectPath);
  QVERIFY(projectFile.open(QIODevice::ReadOnly));
  QDomDocument document;
  QVERIFY(document.setContent(&projectFile));
  projectFile.close();

  const QDomElement splitSettings
      = document.documentElement().firstChildElement("filters").firstChildElement("page-split");
  const QDomElement imageSettings = splitSettings.firstChildElement("image");
  QCOMPARE(imageSettings.attribute("readingDirection"), QStringLiteral("RTL"));

  ProjectReader reader(document, core::toFileSystemPath(projectPath));
  QVERIFY(reader.success());
  const ImageId loadedImageId = reader.imageId(imageSettings.attribute("id").toInt());
  QVERIFY(!loadedImageId.isNull());
  QCOMPARE(loadedImageId.page(), imageId.page());
  const auto loadedFilter = std::make_shared<page_split::Filter>(reader.pages(), PageSelectionAccessor(nullptr));
  reader.readFilterSettings({loadedFilter});
  QCOMPARE(reader.pages()->layoutDirection(), Qt::LeftToRight);
  QCOMPARE(reader.pages()->layoutDirectionFor(loadedImageId), Qt::RightToLeft);
  QCOMPARE(reader.pages()->toPageSequence(PAGE_VIEW).pageAt(0).id().subPage(), PageId::RIGHT_PAGE);

  const OutputFileNameGenerator loadedOutput(reader.namingDisambiguator(), reader.outputDirectory(),
                                             reader.pages()->layoutDirection(), reader.pages());
  QVERIFY(loadedOutput.fileNameFor(PageId(loadedImageId, PageId::LEFT_PAGE)).endsWith(QStringLiteral("_2L.tif")));

  reader.pages()->setLayoutDirection(Qt::RightToLeft);
  const OutputFileNameGenerator matchingDefaultOutput(reader.namingDisambiguator(), reader.outputDirectory(),
                                                      reader.pages()->layoutDirection(), reader.pages());
  const ProjectWriter matchingDefaultWriter(reader.pages(), reader.selectedPage(), matchingDefaultOutput);
  const QString matchingDefaultProjectPath = directory.filePath("matching-default.ScanTailor");
  QVERIFY2(matchingDefaultWriter.write(core::toFileSystemPath(matchingDefaultProjectPath), {loadedFilter}, &error),
           qPrintable(error));

  QFile matchingDefaultProject(matchingDefaultProjectPath);
  QVERIFY(matchingDefaultProject.open(QIODevice::ReadOnly));
  QDomDocument matchingDefaultDocument;
  QVERIFY(matchingDefaultDocument.setContent(&matchingDefaultProject));
  matchingDefaultProject.close();
  const QDomElement matchingDefaultImageSettings = matchingDefaultDocument.documentElement()
                                                       .firstChildElement("filters")
                                                       .firstChildElement("page-split")
                                                       .firstChildElement("image");
  QCOMPARE(matchingDefaultImageSettings.attribute("readingDirection"), QStringLiteral("RTL"));

  ProjectReader matchingDefaultReader(matchingDefaultDocument, core::toFileSystemPath(matchingDefaultProjectPath));
  QVERIFY(matchingDefaultReader.success());
  const auto matchingDefaultFilter
      = std::make_shared<page_split::Filter>(matchingDefaultReader.pages(), PageSelectionAccessor(nullptr));
  matchingDefaultReader.readFilterSettings({matchingDefaultFilter});
  QCOMPARE(matchingDefaultReader.pages()->layoutDirection(), Qt::RightToLeft);
  const auto matchingDefaultOverride = matchingDefaultReader.pages()->layoutDirectionOverride(loadedImageId);
  QVERIFY(matchingDefaultOverride.has_value());
  QCOMPARE(*matchingDefaultOverride, Qt::RightToLeft);
}

void TestCoreQt::testUnitsToString() {
  QCOMPARE(unitsToString(PIXELS), QString("px"));
  QCOMPARE(unitsToString(MILLIMETRES), QString("mm"));
  QCOMPARE(unitsToString(CENTIMETRES), QString("cm"));
  QCOMPARE(unitsToString(INCHES), QString("in"));
}

void TestCoreQt::testUnitsFromString() {
  QCOMPARE(unitsFromString(QString("px")), PIXELS);
  QCOMPARE(unitsFromString(QString("mm")), MILLIMETRES);
  QCOMPARE(unitsFromString(QString("cm")), CENTIMETRES);
  QCOMPARE(unitsFromString(QString("in")), INCHES);
  QCOMPARE(unitsFromString(QString("unknown")), MILLIMETRES);
}

void TestCoreQt::testUnitsToLocalizedString() {
  QString px = unitsToLocalizedString(PIXELS);
  QString mm = unitsToLocalizedString(MILLIMETRES);
  QVERIFY(!px.isEmpty());
  QVERIFY(!mm.isEmpty());
}

void TestCoreQt::testPageSizePresetsApplyPhysicalDimensions() {
  const Dpi dpi(300, 300);
  const PageId pageId(ImageId(core::toFileSystemPath(QStringLiteral("/tmp/page.tif"))), PageId::SINGLE_PAGE);
  const PageInfo page(pageId, ImageMetadata(QSize(1000, 1200), dpi), 1, false, false);
  select_content::OptionsWidget widget(std::make_shared<select_content::Settings>(), PageSelectionAccessor(nullptr));
  widget.preUpdateUI(page);

  select_content::OptionsWidget::UiData uiData;
  uiData.setPageRect(QRectF(10, 20, 800, 1000));
  uiData.setPageDetectionMode(MODE_MANUAL);
  widget.postUpdateUI(uiData);

  auto* pageSizeCombo = widget.findChild<QComboBox*>(QStringLiteral("pageSizeCombo"));
  auto* widthSpinBox = widget.findChild<QDoubleSpinBox*>(QStringLiteral("widthSpinBox"));
  QVERIFY(pageSizeCombo);
  QVERIFY(widthSpinBox);

  const int a4PortraitIndex = pageSizeCombo->findText(QStringLiteral("A4 (portrait)"));
  QVERIFY(a4PortraitIndex > 0);

  QSignalSpy pageRectSpy(&widget, &select_content::OptionsWidget::pageRectChangedLocally);
  pageSizeCombo->setCurrentIndex(a4PortraitIndex);
  QCOMPARE(pageRectSpy.count(), 1);

  const QRectF selectedPageRect = pageRectSpy.takeFirst().at(0).toRectF();
  double expectedWidth = 210.0;
  double expectedHeight = 297.0;
  UnitsConverter(dpi).convert(expectedWidth, expectedHeight, MILLIMETRES, PIXELS);
  QVERIFY(std::abs(selectedPageRect.width() - expectedWidth) < 0.2);
  QVERIFY(std::abs(selectedPageRect.height() - expectedHeight) < 0.2);

  const int a4LandscapeIndex = pageSizeCombo->findText(QStringLiteral("A4 (landscape)"));
  QVERIFY(a4LandscapeIndex > 0);
  pageSizeCombo->setCurrentIndex(a4LandscapeIndex);
  QCOMPARE(pageRectSpy.count(), 1);
  const QRectF landscapePageRect = pageRectSpy.takeFirst().at(0).toRectF();
  expectedWidth = 297.0;
  expectedHeight = 210.0;
  UnitsConverter(dpi).convert(expectedWidth, expectedHeight, MILLIMETRES, PIXELS);
  QVERIFY(std::abs(landscapePageRect.width() - expectedWidth) < 0.2);
  QVERIFY(std::abs(landscapePageRect.height() - expectedHeight) < 0.2);

  widthSpinBox->setValue(widthSpinBox->value() + 1.0);
  QCOMPARE(pageSizeCombo->currentIndex(), 0);
}

void TestCoreQt::testPageSizePresetNameMatchesEitherOrientation() {
  QCOMPARE(page_sizes::matchingName(QSizeF(210.0, 297.0)), QStringLiteral("A4"));
  QCOMPARE(page_sizes::matchingName(QSizeF(297.0, 210.0)), QStringLiteral("A4"));
  QVERIFY(page_sizes::matchingName(QSizeF(210.0, 300.0)).isEmpty());
}

void TestCoreQt::testPageDimensionsCommitAfterEditing() {
  const Dpi dpi(300, 300);
  const PageId pageId(ImageId(core::toFileSystemPath(QStringLiteral("/tmp/page.tif"))), PageId::SINGLE_PAGE);
  const PageInfo page(pageId, ImageMetadata(QSize(1000, 1200), dpi), 1, false, false);
  select_content::OptionsWidget widget(std::make_shared<select_content::Settings>(), PageSelectionAccessor(nullptr));
  widget.preUpdateUI(page);

  select_content::OptionsWidget::UiData uiData;
  uiData.setPageRect(QRectF(10, 20, 800, 1000));
  uiData.setPageDetectionMode(MODE_MANUAL);
  widget.postUpdateUI(uiData);

  auto* widthSpinBox = widget.findChild<QDoubleSpinBox*>(QStringLiteral("widthSpinBox"));
  auto* heightSpinBox = widget.findChild<QDoubleSpinBox*>(QStringLiteral("heightSpinBox"));
  QVERIFY(widthSpinBox);
  QVERIFY(heightSpinBox);
  QVERIFY(!widthSpinBox->keyboardTracking());
  QVERIFY(!heightSpinBox->keyboardTracking());

  QSignalSpy pageRectSpy(&widget, &select_content::OptionsWidget::pageRectChangedLocally);
  const auto replaceValue = [&pageRectSpy](QDoubleSpinBox* spinBox) {
    spinBox->setFocus();
    spinBox->selectAll();
    QTest::keyClick(spinBox, Qt::Key_Backspace);
    QTest::keyClicks(spinBox, QStringLiteral("123"));
    QCOMPARE(pageRectSpy.count(), 0);
    QVERIFY(spinBox->text().contains(QStringLiteral("123")));

    QTest::keyClick(spinBox, Qt::Key_Return);
    QCOMPARE(pageRectSpy.count(), 1);
    pageRectSpy.clear();
  };
  replaceValue(widthSpinBox);
  replaceValue(heightSpinBox);
}

void TestCoreQt::testContentBoxDoesNotResizePage_data() {
  QTest::addColumn<bool>("locked");
  QTest::addColumn<bool>("resize");
  QTest::addColumn<bool>("enabled");
  QTest::addColumn<int>("direction");
  for (int direction = 0; direction < 4; ++direction) {
    const QByteArray suffix = QByteArray::number(direction);
    QTest::newRow(("custom-move-" + suffix).constData()) << false << false << true << direction;
    QTest::newRow(("custom-resize-" + suffix).constData()) << false << true << true << direction;
    QTest::newRow(("preset-move-" + suffix).constData()) << true << false << true << direction;
    QTest::newRow(("preset-resize-" + suffix).constData()) << true << true << true << direction;
  }
  QTest::newRow("disabled-move") << false << false << false << 0;
  QTest::newRow("disabled-resize") << false << true << false << 0;
}

void TestCoreQt::testContentBoxDoesNotResizePage() {
  QFETCH(bool, locked);
  QFETCH(bool, resize);
  QFETCH(bool, enabled);
  QFETCH(int, direction);

  QImage image(600, 600, QImage::Format_RGB32);
  image.fill(Qt::white);
  const ImageTransformation xform(QRectF(image.rect()), Dpi(300, 300));
  const QRectF contentRect(180, 180, 100, 100);
  const QRectF pageRect(100, 100, 250, 250);
  select_content::ImageView view(image, image, ContentMask(), xform, contentRect, pageRect, enabled, locked);
  view.resize(800, 800);
  view.show();
  QTRY_VERIFY(view.viewport()->width() > 0);

  QSignalSpy contentSpy(&view, &select_content::ImageView::manualContentRectSet);
  QSignalSpy pageSpy(&view, &select_content::ImageView::manualPageRectSet);
  QSignalSpy sizeSpy(&view, &select_content::ImageView::pageRectSizeChanged);
  const QPointF edgePoints[]
      = {QPointF(contentRect.right(), contentRect.center().y()), QPointF(contentRect.left(), contentRect.center().y()),
         QPointF(contentRect.center().x(), contentRect.top()), QPointF(contentRect.center().x(), contentRect.bottom())};
  const QPointF endPoints[] = {QPointF(430, contentRect.center().y()), QPointF(20, contentRect.center().y()),
                               QPointF(contentRect.center().x(), 20), QPointF(contentRect.center().x(), 430)};
  const QPoint start = view.virtualToWidget().map(resize ? edgePoints[direction] : contentRect.center()).toPoint();
  const QPoint end = view.virtualToWidget().map(endPoints[direction]).toPoint();
  if (!resize) {
    QTest::keyPress(view.viewport(), Qt::Key_Shift);
  }
  const Qt::KeyboardModifiers modifiers = resize ? Qt::NoModifier : Qt::ShiftModifier;
  QTest::mouseMove(view.viewport(), start);
  QTest::mousePress(view.viewport(), Qt::LeftButton, modifiers, start);
  QVERIFY(view.interactionState().captured());
  QMouseEvent move(QEvent::MouseMove, QPointF(end), QPointF(view.viewport()->mapToGlobal(end)), Qt::NoButton,
                   Qt::LeftButton, modifiers);
  QApplication::sendEvent(view.viewport(), &move);
  QTest::mouseRelease(view.viewport(), Qt::LeftButton, modifiers, end);
  if (!resize) {
    QTest::keyRelease(view.viewport(), Qt::Key_Shift);
  }

  QCOMPARE(contentSpy.count(), 1);
  const QRectF movedContentRect = contentSpy.takeFirst().at(0).toRectF();
  QCOMPARE(pageSpy.count(), 0);
  QCOMPARE(sizeSpy.count(), 0);
  if (!enabled) {
    QVERIFY(movedContentRect.right() > pageRect.right());
  } else {
    QVERIFY(pageRect.adjusted(-0.01, -0.01, 0.01, 0.01).contains(movedContentRect));
    const qreal edges[]
        = {movedContentRect.right(), movedContentRect.left(), movedContentRect.top(), movedContentRect.bottom()};
    const qreal pageEdges[] = {pageRect.right(), pageRect.left(), pageRect.top(), pageRect.bottom()};
    QVERIFY(std::abs(edges[direction] - pageEdges[direction]) < 0.01);
    if (!resize) {
      QVERIFY(std::abs(movedContentRect.width() - contentRect.width()) < 0.01);
      QVERIFY(std::abs(movedContentRect.height() - contentRect.height()) < 0.01);
    }

    const QPoint pageStart = view.virtualToWidget().map(QPointF(120, 120)).toPoint();
    const QPoint pageEnd = pageStart + QPoint(10, 10);
    QTest::keyPress(view.viewport(), Qt::Key_Shift);
    QTest::mouseMove(view.viewport(), pageStart);
    QTest::mousePress(view.viewport(), Qt::LeftButton, Qt::ShiftModifier, pageStart);
    QVERIFY(view.interactionState().captured());
    QMouseEvent pageMove(QEvent::MouseMove, QPointF(pageEnd), QPointF(view.viewport()->mapToGlobal(pageEnd)),
                         Qt::NoButton, Qt::LeftButton, Qt::ShiftModifier);
    QApplication::sendEvent(view.viewport(), &pageMove);
    QTest::mouseRelease(view.viewport(), Qt::LeftButton, Qt::ShiftModifier, pageEnd);
    QTest::keyRelease(view.viewport(), Qt::Key_Shift);
    QCOMPARE(pageSpy.count(), 1);
    const QRectF movedPageRect = pageSpy.takeFirst().at(0).toRectF();
    QVERIFY(std::abs(movedPageRect.width() - pageRect.width()) < 0.01);
    QVERIFY(std::abs(movedPageRect.height() - pageRect.height()) < 0.01);
  }
}

void TestCoreQt::testCustomPageDimensionsRemainFixed() {
  const Dpi dpi(25, 25);
  const PageId pageId(ImageId(core::toFileSystemPath(QStringLiteral("/tmp/page.tif"))), PageId::SINGLE_PAGE);
  const PageInfo page(pageId, ImageMetadata(QSize(600, 600), dpi), 1, false, false);
  const auto settings = std::make_shared<select_content::Settings>();
  select_content::OptionsWidget widget(settings, PageSelectionAccessor(nullptr));
  widget.preUpdateUI(page);

  const QRectF contentRect(180, 180, 100, 100);
  const QRectF pageRect(100, 100, 250, 250);
  select_content::OptionsWidget::UiData uiData;
  uiData.setContentRect(contentRect);
  uiData.setPageRect(pageRect);
  uiData.setContentDetectionMode(MODE_AUTO);
  uiData.setPageDetectionMode(MODE_AUTO);
  widget.postUpdateUI(uiData);

  QImage image(600, 600, QImage::Format_RGB32);
  image.fill(Qt::white);
  const ImageTransformation xform(QRectF(image.rect()), dpi);
  select_content::ImageView view(image, image, ContentMask(), xform, contentRect, pageRect, true, false);
  QObject::connect(&view, &select_content::ImageView::manualPageRectSet, &widget,
                   &select_content::OptionsWidget::manualPageRectSet);
  QObject::connect(&view, &select_content::ImageView::pageRectSizeChanged, &widget,
                   &select_content::OptionsWidget::updatePageRectSize);
  QObject::connect(&view, &select_content::ImageView::contentRectConstrained, &widget,
                   &select_content::OptionsWidget::contentRectConstrained);
  QObject::connect(&view, &select_content::ImageView::manualContentRectSet, &widget,
                   &select_content::OptionsWidget::manualContentRectSet);
  QObject::connect(&widget, &select_content::OptionsWidget::pageRectChangedLocally, &view,
                   &select_content::ImageView::pageRectSetExternally);
  QObject::connect(&widget, &select_content::OptionsWidget::pageRectSizeLockChanged, &view,
                   &select_content::ImageView::setPageRectSizeLocked);

  auto* manualButton = widget.findChild<QPushButton*>(QStringLiteral("pageDetectManualBtn"));
  QVERIFY(manualButton);
  manualButton->click();

  view.resize(800, 800);
  view.show();
  QTRY_VERIFY(view.viewport()->width() > 0);
  QSignalSpy pageSpy(&view, &select_content::ImageView::manualPageRectSet);
  const QPoint start = view.virtualToWidget().map(QPointF(pageRect.right(), pageRect.center().y())).toPoint();
  const QPoint end = view.virtualToWidget().map(QPointF(420, pageRect.center().y())).toPoint();
  QTest::mouseMove(view.viewport(), start);
  QTest::mousePress(view.viewport(), Qt::LeftButton, Qt::NoModifier, start);
  QVERIFY(view.interactionState().captured());
  QMouseEvent move(QEvent::MouseMove, QPointF(end), QPointF(view.viewport()->mapToGlobal(end)), Qt::NoButton,
                   Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(view.viewport(), &move);
  QTest::mouseRelease(view.viewport(), Qt::LeftButton, Qt::NoModifier, end);
  QCOMPARE(pageSpy.count(), 1);
  QVERIFY(pageSpy.takeFirst().at(0).toRectF().width() > pageRect.width());

  auto* widthSpinBox = widget.findChild<QDoubleSpinBox*>(QStringLiteral("widthSpinBox"));
  QVERIFY(widthSpinBox);
  QSignalSpy dimensionsSpy(&widget, &select_content::OptionsWidget::pageRectChangedLocally);
  QSignalSpy contentSpy(&view, &select_content::ImageView::contentRectConstrained);
  widthSpinBox->setValue(widthSpinBox->value() / 2);
  QCOMPARE(dimensionsSpy.count(), 1);
  QCOMPARE(pageSpy.count(), 0);
  const QRectF requestedPageRect = dimensionsSpy.takeFirst().at(0).toRectF();
  QVERIFY(requestedPageRect.right() < contentRect.right());
  QCOMPARE(contentSpy.count(), 1);
  QCOMPARE(contentSpy.takeFirst().at(0).toRectF(), contentRect.intersected(requestedPageRect));
  auto params = settings->getPageParams(pageId);
  QVERIFY(params);
  QCOMPARE(params->pageRect(), requestedPageRect);
  QCOMPARE(params->contentRect(), contentRect.intersected(requestedPageRect));
  QCOMPARE(params->contentDetectionMode(), MODE_AUTO);

  auto* pageSizeCombo = widget.findChild<QComboBox*>(QStringLiteral("pageSizeCombo"));
  QVERIFY(pageSizeCombo);
  const int a6Index = pageSizeCombo->findText(QStringLiteral("A6 (portrait)"));
  QVERIFY(a6Index > 0);
  pageSizeCombo->setCurrentIndex(a6Index);
  QCOMPARE(dimensionsSpy.count(), 1);
  const QRectF presetPageRect = dimensionsSpy.takeFirst().at(0).toRectF();
  QCOMPARE(contentSpy.count(), 1);
  const QRectF presetContentRect = contentSpy.takeFirst().at(0).toRectF();
  QVERIFY(presetPageRect.contains(presetContentRect));
  params = settings->getPageParams(pageId);
  QCOMPARE(params->pageRect(), presetPageRect);
  QCOMPARE(params->contentRect(), presetContentRect);
  QCOMPARE(params->contentDetectionMode(), MODE_AUTO);

  widthSpinBox->setValue(1.0);
  QCOMPARE(contentSpy.count(), 1);
  QVERIFY(contentSpy.takeFirst().at(0).toRectF().isEmpty());
  params = settings->getPageParams(pageId);
  QVERIFY(params->contentRect().isEmpty());

  auto* createAction = view.findChild<QAction*>(QStringLiteral("selectContentCreateBox"));
  QVERIFY(createAction);
  QSignalSpy createdSpy(&view, &select_content::ImageView::manualContentRectSet);
  createAction->trigger();
  QCOMPARE(createdSpy.count(), 1);
  params = settings->getPageParams(pageId);
  QVERIFY(params->contentRect().isValid());
  QVERIFY(params->pageRect().contains(params->contentRect()));
}

void TestCoreQt::testStoredContentIsConstrainedToPage() {
  QImage image(600, 600, QImage::Format_RGB32);
  image.fill(Qt::white);
  image.setDotsPerMeterX(11811);
  image.setDotsPerMeterY(11811);
  const FilterData data(image);
  const ImageTransformation& xform = data.xform();
  const PageId pageId(ImageId("/page.tif", 0), PageId::SINGLE_PAGE);
  const PageInfo page(pageId, ImageMetadata(image.size(), Dpi(300, 300)), 1, false, false);
  const QRectF pageRect(100, 100, 200, 200);
  const QRectF contentRect(250, 150, 100, 100);

  for (const AutoManualMode mode : {MODE_MANUAL, MODE_DISABLED}) {
    const auto settings = std::make_shared<select_content::Settings>();
    const select_content::Dependencies deps(xform.resultingPreCropArea(), MODE_MANUAL, mode, false);
    settings->setPageParams(
        pageId, select_content::Params(contentRect, QSizeF(10, 10), pageRect, deps, MODE_MANUAL, mode, false));
    const QRectF expected = mode == MODE_DISABLED ? contentRect : contentRect.intersected(pageRect);
    select_content::CacheDrivenTask cache(settings, nullptr);
    CapturedContentBox captured;
    cache.process(page, &captured, xform);
    QVERIFY(captured.called);
    QCOMPARE(captured.pageRect, pageRect);
    QCOMPARE(captured.pageEnabled, mode != MODE_DISABLED);
    QCOMPARE(captured.contentRect, expected);

    EmptyResultBackgroundTask status;
    select_content::Task task(nullptr, nullptr, settings, pageId, true, false);
    QVERIFY(task.process(status, data));
    const auto params = settings->getPageParams(pageId);
    QVERIFY(params);
    QCOMPARE(params->contentRect(), expected);
    QCOMPARE(params->pageRect(), pageRect);
  }
}

void TestCoreQt::testPageLayoutRestoreSavedSettings() {
  const ImageMetadata metadata(QSize(200, 300), Dpi(300, 300));
  const ImageId imageId("/page.tif", 0);
  const PageId pageId(imageId, PageId::SINGLE_PAGE);
  const auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(imageId, metadata, 1, false, false)}, Qt::LeftToRight);
  page_layout::Filter filter(pages, PageSelectionAccessor(nullptr));
  const page_layout::Filter::SavedPageSettings expected{
      Margins(1.0, 2.0, 3.0, 4.0), page_layout::Alignment(page_layout::Alignment::TOP, page_layout::Alignment::LEFT),
      true};

  filter.restorePageSettings(pageId, expected);
  const auto actual = filter.savedPageSettings(pageId);

  QCOMPARE(actual.hardMargins.left(), expected.hardMargins.left());
  QCOMPARE(actual.hardMargins.top(), expected.hardMargins.top());
  QCOMPARE(actual.hardMargins.right(), expected.hardMargins.right());
  QCOMPARE(actual.hardMargins.bottom(), expected.hardMargins.bottom());
  QVERIFY(actual.alignment == expected.alignment);
  QCOMPARE(actual.autoMargins, expected.autoMargins);
}

void TestCoreQt::testEnablingPageBoundaryConstrainsContent() {
  const Dpi dpi(300, 300);
  const PageId pageId(ImageId("/page.tif", 0), PageId::SINGLE_PAGE);
  const PageInfo page(pageId, ImageMetadata(QSize(600, 600), dpi), 1, false, false);
  const auto settings = std::make_shared<select_content::Settings>();
  select_content::OptionsWidget widget(settings, PageSelectionAccessor(nullptr));
  widget.preUpdateUI(page);
  const QRectF pageRect(100, 100, 200, 200);
  const QRectF contentRect(250, 150, 100, 100);
  select_content::OptionsWidget::UiData uiData;
  uiData.setContentRect(contentRect);
  uiData.setPageRect(pageRect);
  uiData.setContentDetectionMode(MODE_MANUAL);
  uiData.setPageDetectionMode(MODE_DISABLED);
  widget.postUpdateUI(uiData);

  QImage image(600, 600, QImage::Format_RGB32);
  image.fill(Qt::white);
  const ImageTransformation xform(QRectF(image.rect()), dpi);
  select_content::ImageView view(image, image, ContentMask(), xform, contentRect, pageRect, false, false);
  QObject::connect(&view, &select_content::ImageView::contentRectConstrained, &widget,
                   &select_content::OptionsWidget::contentRectConstrained);
  QObject::connect(&widget, &select_content::OptionsWidget::pageRectStateChanged, &view,
                   &select_content::ImageView::setPageRectEnabled);
  auto* manualButton = widget.findChild<QPushButton*>(QStringLiteral("pageDetectManualBtn"));
  QVERIFY(manualButton);
  manualButton->click();
  const auto params = settings->getPageParams(pageId);
  QVERIFY(params);
  QCOMPARE(params->contentRect(), contentRect.intersected(pageRect));
  QCOMPARE(params->pageRect(), pageRect);
  QCOMPARE(params->contentDetectionMode(), MODE_MANUAL);
}

void TestCoreQt::testUtilsDoubleToString() {
  QCOMPARE(foundation::Utils::doubleToString(0.0), QString("0"));
  QVERIFY(foundation::Utils::doubleToString(123.456).contains("123"));
  QVERIFY(foundation::Utils::doubleToString(-42.5).startsWith("-"));
}

void TestCoreQt::testSmartFilenameOrdering() {
  const SmartFilenameOrdering less;
  const QFileInfo a("/etc/1.png");
  const QFileInfo b("/etc/2.png");
  QVERIFY(less(a, b));
  QVERIFY(!less(b, a));
  QVERIFY(!less(a, a));

  const QFileInfo c("/etc/a_0002.png");
  const QFileInfo d("/etc/a_1.png");
  QVERIFY(less(d, c));
}

void TestCoreQt::testSignalSpy() {
  Emitter obj;
  QSignalSpy spy(&obj, &Emitter::valueChanged);
  QVERIFY(spy.isValid());
  QCOMPARE(spy.count(), 0);

  obj.doEmit(QString("hello"));
  QCOMPARE(spy.count(), 1);
  QCOMPARE(spy.at(0).at(0).toString(), QString("hello"));

  obj.doEmit(QString("world"));
  QCOMPARE(spy.count(), 2);
  QCOMPARE(spy.at(1).at(0).toString(), QString("world"));
}

void TestCoreQt::testBackgroundExecutorContainsWorkerAndResultExceptions() {
  const FailingExecutorTask::FailurePoint failurePoints[] = {
      FailingExecutorTask::FailurePoint::Worker,
      FailingExecutorTask::FailurePoint::Unknown,
      FailingExecutorTask::FailurePoint::ResultCallback,
  };
  const QString expectedMessages[] = {
      QString("worker failed"),
      QString(),
      QString("result callback failed"),
  };

  for (int i = 0; i < 3; ++i) {
    AsyncTaskState state;
    {
      BackgroundExecutor executor;
      executor.enqueueTask(std::make_shared<FailingExecutorTask>(state, failurePoints[i]));
      QTRY_VERIFY(state.failed);
    }
    QCOMPARE(state.errorMessage, expectedMessages[i]);
  }
}

void TestCoreQt::testProcessingTaskQueueReturnsPageInfoForTask() {
  AsyncTaskState state;
  const BackgroundTaskPtr task = std::make_shared<FailingBackgroundTask>(state);
  const PageInfo page(PageId(ImageId(core::toFileSystemPath(QStringLiteral("/tmp/page.tif"))), PageId::RIGHT_PAGE),
                      ImageMetadata(), 1, false, false);
  ProcessingTaskQueue queue;
  queue.addProcessingTask(page, task);
  QCOMPARE(queue.takeForProcessing(), task);

  const PageInfo retrievedPage = queue.pageInfoForTask(task);
  QCOMPARE(retrievedPage.imageId().filePath(), page.imageId().filePath());
  QCOMPARE(retrievedPage.id().subPage(), PageId::RIGHT_PAGE);

  queue.processingFinished(task);
  QVERIFY(queue.pageInfoForTask(task).isNull());
}

void TestCoreQt::testWorkerThreadPoolReturnsFailureResult() {
  AsyncTaskState state;
  WorkerThreadPool workerPool;
  connect(&workerPool, &WorkerThreadPool::taskResult, this,
          [&state](const BackgroundTaskPtr&, const FilterResultPtr& result, const QString&) {
            QVERIFY(result);
            result->updateUI(nullptr);
            state.resultEventReceived = true;
          });

  workerPool.submitTask(std::make_shared<FailingBackgroundTask>(state));
  QTRY_VERIFY(state.resultEventReceived);
  QVERIFY(state.failed);
  QCOMPARE(state.errorMessage, QString("page processing failed"));
}

void TestCoreQt::testWorkerThreadPoolCompletesWhenFailureResultIsUnavailable() {
  const FailingBackgroundTask::ResultFactoryFailure failures[] = {
      FailingBackgroundTask::ResultFactoryFailure::Null,
      FailingBackgroundTask::ResultFactoryFailure::Throw,
  };
  for (const auto failure : failures) {
    AsyncTaskState state;
    WorkerThreadPool workerPool;
    connect(&workerPool, &WorkerThreadPool::taskResult, this,
            [&state](const BackgroundTaskPtr&, const FilterResultPtr& result, const QString& errorMessage) {
              state.resultEventReceived = true;
              QVERIFY(!result);
              state.errorMessage = errorMessage;
            });

    workerPool.submitTask(std::make_shared<FailingBackgroundTask>(state, failure));
    QTRY_VERIFY(state.resultEventReceived);
    QCOMPARE(state.errorMessage, QString("page processing failed"));
  }
}

void TestCoreQt::testWorkerThreadPoolCompletesUnexpectedCancellation() {
  WorkerThreadPool workerPool;
  bool resultEventReceived = false;
  QString errorMessage;
  connect(&workerPool, &WorkerThreadPool::taskResult, this,
          [&resultEventReceived, &errorMessage](const BackgroundTaskPtr&, const FilterResultPtr& result,
                                                const QString& message) {
            QVERIFY(!result);
            resultEventReceived = true;
            errorMessage = message;
          });

  workerPool.submitTask(std::make_shared<UnexpectedlyCancelledBackgroundTask>());
  QTRY_VERIFY(resultEventReceived);
  QCOMPARE(errorMessage, QStringLiteral("Background task was cancelled unexpectedly."));
}

void TestCoreQt::testWorkerThreadPoolReportsEmptyResult() {
  WorkerThreadPool workerPool;
  bool resultEventReceived = false;
  connect(&workerPool, &WorkerThreadPool::taskResult, this,
          [&resultEventReceived](const BackgroundTaskPtr&, const FilterResultPtr& result, const QString&) {
            QVERIFY(!result);
            resultEventReceived = true;
          });
  workerPool.submitTask(std::make_shared<EmptyResultBackgroundTask>());
  QTRY_VERIFY(resultEventReceived);
  QVERIFY(workerPool.isIdle());
}
