// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "MainWindow.h"

#include <config.h>

#include <core/ApplicationSettings.h>
#include <core/ColorSchemeManager.h>
#include <core/IconProvider.h>
#include <core/PathUtils.h>
#include <core/SettingsStore.h>

#include <DpiPresets.h>

#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDebug>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QGraphicsItem>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImage>
#include <QImageReader>
#include <QIntValidator>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPalette>
#include <QProcess>
#include <QProgressBar>
#include <QProgressDialog>
#include <QPushButton>
#include <QResource>
#include <QScrollBar>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QSpinBox>
#include <QStackedLayout>
#include <QStandardPaths>
#include <QStringList>
#include <QStyle>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTextBrowser>
#include <QThread>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <QtWidgets/QInputDialog>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <exception>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>

#include "AbstractRelinker.h"
#include "Application.h"
#include "AutoRemovingFile.h"
#include "BasicImageView.h"
#include "CompletionSound.h"
#include "ConfigurationDialog.h"
#include "ContentBoxPropagator.h"
#include "DebugImageView.h"
#include "DebugImages.h"
#include "DefaultParamsDialog.h"
#include "ErrorWidget.h"
#include "FilterOptionsWidget.h"
#include "FilterStatusCollector.h"
#include "FixDpiDialog.h"
#include "ImageInfo.h"
#include "ImageMetadataLoader.h"
#include "ImageViewBase.h"
#include "IncompleteThumbnail.h"
#include "LoadFileTask.h"
#include "LoadFilesStatusDialog.h"
#include "NewOpenProjectPanel.h"
#include "OutOfMemoryDialog.h"
#include "OutOfMemoryHandler.h"
#include "PageOrientationPropagator.h"
#include "PageSelectionAccessor.h"
#include "PageSequence.h"
#include "ProcessedPagesExporter.h"
#include "ProcessingIndicationWidget.h"
#include "ProcessingTaskQueue.h"
#include "ProjectBackup.h"
#include "ProjectCreationContext.h"
#include "ProjectMigration.h"
#include "ProjectOpeningContext.h"
#include "ProjectPages.h"
#include "ProjectReader.h"
#include "ProjectWriter.h"
#include "RecentProjects.h"
#include "RelinkingDialog.h"
#include "ScopedIncDec.h"
#include "SettingsDialog.h"
#include "SkinnedButton.h"
#include "SmartFilenameOrdering.h"
#include "StageSequence.h"
#include "SystemLoadWidget.h"
#include "TabbedDebugImages.h"
#include "ThumbnailFactory.h"
#include "ThumbnailViewMode.h"
#include "TiffWriter.h"
#include "UnitsProvider.h"
#include "Utils.h"
#include "WorkerThreadPool.h"
#include "config.h"
#include "filters/deskew/CacheDrivenTask.h"
#include "filters/deskew/Task.h"
#include "filters/document_ocr/ApplyDialog.h"
#include "filters/document_ocr/Editor.h"
#include "filters/document_ocr/Filter.h"
#include "filters/document_ocr/Model.h"
#include "filters/document_ocr/OptionsWidget.h"
#include "filters/fix_orientation/CacheDrivenTask.h"
#include "filters/fix_orientation/Task.h"
#include "filters/output/CacheDrivenTask.h"
#include "filters/output/TabbedImageView.h"
#include "filters/output/Task.h"
#include "filters/page_layout/CacheDrivenTask.h"
#include "filters/page_layout/Filter.h"
#include "filters/page_layout/Task.h"
#include "filters/page_number/OptionsWidget.h"
#include "filters/page_number/Settings.h"
#include "filters/page_split/CacheDrivenTask.h"
#include "filters/page_split/Task.h"
#include "filters/select_content/CacheDrivenTask.h"
#include "filters/select_content/Task.h"
#include "ui_AboutDialog.h"
#include "ui_BatchProcessingLowerPanel.h"
#include "ui_RemovePagesDialog.h"
#include "version.h"

using namespace core;

namespace {

QString findPdfHelperScript(const QString& fileName) {
  QStringList applicationDirs{QCoreApplication::applicationDirPath()};
  const QString executablePath = QFileInfo(QCoreApplication::applicationFilePath()).canonicalFilePath();
  if (!executablePath.isEmpty()) {
    const QString resolvedDir = QFileInfo(executablePath).absolutePath();
    if (!applicationDirs.contains(resolvedDir)) {
      applicationDirs.push_back(resolvedDir);
    }
  }

  QStringList candidates;
  for (const QString& applicationDirPath : applicationDirs) {
    const QDir applicationDir(applicationDirPath);
    candidates << applicationDir.filePath(QStringLiteral("share/scantailor2/pdf-tools/%1").arg(fileName))
               << applicationDir.filePath(QStringLiteral("../share/scantailor2/pdf-tools/%1").arg(fileName))
               << applicationDir.filePath(QStringLiteral("../Resources/pdf-tools/%1").arg(fileName));
  }
  for (const QString& candidate : candidates) {
    const QFileInfo fileInfo(candidate);
    if (fileInfo.isFile()) {
      return fileInfo.absoluteFilePath();
    }
  }
  return {};
}

QString menuTitleWithoutMnemonic(const QString& title, QChar* mnemonic = nullptr) {
  QString visibleTitle;
  for (int i = 0; i < title.size(); ++i) {
    if (title.at(i) != '&' || i + 1 == title.size()) {
      visibleTitle += title.at(i);
      continue;
    }

    if (title.at(i + 1) == '&') {
      visibleTitle += '&';
      ++i;
      continue;
    }

    if (mnemonic && mnemonic->isNull()) {
      *mnemonic = title.at(i + 1);
    }
    visibleTitle += title.at(++i);
  }
  return visibleTitle;
}

QString insertTargetLabel(const PageInfo& pageInfo) {
  const ImageId& imageId = pageInfo.imageId();
  QString label = QFileInfo(core::toQString(imageId.filePath())).fileName();
  if (imageId.isMultiPageFile()) {
    label += QCoreApplication::translate("MainWindow", " (page %1)").arg(imageId.page());
  }
  if (pageInfo.id().subPage() != PageId::SINGLE_PAGE) {
    label += QCoreApplication::translate("MainWindow", " (%1)").arg(pageInfo.id().subPageAsString());
  }
  return label;
}

bool runExporterWithProgress(
    QProgressDialog& progress,
    const std::function<bool(const ProcessedPagesExporter::ProgressCallback&, QString*)>& exportOperation,
    QString* errorMessage) {
  std::atomic_bool cancelRequested = false;
  QObject::connect(&progress, &QProgressDialog::canceled, &progress,
                   [&cancelRequested]() { cancelRequested.store(true); });

  bool success = false;
  QString workerError;
  QEventLoop eventLoop;
  QThread* worker = QThread::create([&]() {
    const ProcessedPagesExporter::ProgressCallback progressCallback
        = [&progress, &cancelRequested](const int completed, const int total) {
            return QMetaObject::invokeMethod(
                       &progress,
                       [&progress, completed, total]() {
                         progress.setMaximum(total);
                         progress.setValue(completed);
                       },
                       Qt::BlockingQueuedConnection)
                   && !cancelRequested.load();
          };
    success = exportOperation(progressCallback, &workerError);
  });
  QObject::connect(worker, &QThread::finished, &eventLoop, &QEventLoop::quit);

  progress.setAutoClose(false);
  progress.setAutoReset(false);
  progress.show();
  worker->start();
  eventLoop.exec();
  worker->wait();
  delete worker;
  progress.close();

  if (errorMessage) {
    *errorMessage = workerError;
  }
  return success;
}

}  // namespace

class MainWindow::PageSelectionProviderImpl : public PageSelectionProvider {
 public:
  explicit PageSelectionProviderImpl(MainWindow* wnd) : m_wnd(wnd) {}

  PageSequence allPages() const override { return m_wnd ? m_wnd->allPages() : PageSequence(); }

  std::set<PageId> selectedPages() const override { return m_wnd ? m_wnd->selectedPages() : std::set<PageId>(); }

  std::vector<PageRange> selectedRanges() const override {
    return m_wnd ? m_wnd->selectedRanges() : std::vector<PageRange>();
  }

 private:
  QPointer<MainWindow> m_wnd;
};


MainWindow::MainWindow(std::filesystem::path initialDirectory)
    : m_pages(std::make_shared<ProjectPages>()),
      m_stages(std::make_shared<StageSequence>(m_pages, newPageSelectionAccessor())),
      m_workerThreadPool(std::make_unique<WorkerThreadPool>()),
      m_pageNumberRecognitionQueue(std::make_unique<ProcessingTaskQueue>()),
      m_pageNumberRecognitionWorkerPool(std::make_unique<WorkerThreadPool>(nullptr, 1)),
      m_documentOcrRecognitionQueue(std::make_unique<ProcessingTaskQueue>()),
      m_documentOcrRecognitionWorkerPool(std::make_unique<WorkerThreadPool>(nullptr, 1)),
      m_interactiveQueue(std::make_unique<ProcessingTaskQueue>()),
      m_outOfMemoryDialog(std::make_unique<OutOfMemoryDialog>()),
      m_curFilter(0),
      m_savedMainAreaViewState(),
      m_ignoreSelectionChanges(0),
      m_ignorePageOrderingChanges(0),
      m_debug(false),
      m_closing(false) {
  m_initialDirectory = std::move(initialDirectory);
  ApplicationSettings& settings = ApplicationSettings::getInstance();

  m_maxLogicalThumbSize = settings.getMaxLogicalThumbnailSize();
  const ThumbnailSequence::ViewMode viewMode = settings.isSingleColumnThumbnailDisplayEnabled()
                                                   ? ThumbnailSequence::SINGLE_COLUMN
                                                   : ThumbnailSequence::MULTI_COLUMN;
  m_thumbSequence = std::make_unique<ThumbnailSequence>(m_maxLogicalThumbSize, viewMode);

  m_autoSaveTimer.setSingleShot(true);
  connect(&m_autoSaveTimer, SIGNAL(timeout()), SLOT(autoSaveProject()));

  setupUi(this);
  actionQuit->setToolTip(tr("Exit %1. Shortcut: Ctrl+Q.").arg(QString::fromUtf8(APPLICATION_DISPLAY_NAME)));
  setupIcons();
  toolTipsBtn->setChecked(settings.isToolTipsEnabled());
  const auto updateToolTipsButton = [this](bool enabled) {
    toolTipsBtn->setToolTip(enabled ? tr("Disable tooltips throughout the application.")
                                    : tr("Enable tooltips throughout the application."));
    toolTipsBtn->setStatusTip(enabled ? tr("Tooltips are enabled globally.") : tr("Tooltips are disabled globally."));
    toolTipsBtn->setAccessibleName(enabled ? tr("Disable tooltips") : tr("Enable tooltips"));
  };
  updateToolTipsButton(settings.isToolTipsEnabled());
  connect(toolTipsBtn, &QToolButton::toggled, this, [this, updateToolTipsButton](bool enabled) {
    ApplicationSettings::getInstance().setToolTipsEnabled(enabled);
    QToolTip::hideText();
    updateToolTipsButton(enabled);
  });
  focusButton->setChecked(SettingsStore().boolValue("mainWindow/keepCurrentPageInView", true));

  m_viewMenu = new QMenu(tr("View"), this);
  m_viewMenu->setObjectName(QStringLiteral("menuView"));
  auto* themeMenu = m_viewMenu->addMenu(tr("Theme"));
  themeMenu->setObjectName(QStringLiteral("menuTheme"));
  m_themeMenuActionGroup = new QActionGroup(this);
  m_themeMenuActionGroup->setExclusive(true);
  const auto addThemeAction = [this, themeMenu](const QString& label, const QString& theme, const QString& objectName) {
    auto* action = themeMenu->addAction(label);
    action->setObjectName(objectName);
    action->setData(theme);
    action->setCheckable(true);
    m_themeMenuActionGroup->addAction(action);
    connect(action, &QAction::triggered, this, [this, theme] { applyTheme(theme); });
  };
  addThemeAction(tr("Dark"), QStringLiteral("dark"), QStringLiteral("actionThemeDark"));
  addThemeAction(tr("Light"), QStringLiteral("light"), QStringLiteral("actionThemeLight"));
  addThemeAction(tr("Native"), QStringLiteral("native"), QStringLiteral("actionThemeNative"));
  m_viewMenu->addSeparator();
  QAction* filtersPanelAction = filterDockWidget->toggleViewAction();
  filtersPanelAction->setObjectName(QStringLiteral("actionToggleFiltersPanel"));
  m_viewMenu->addAction(filtersPanelAction);
  menuBar()->insertMenu(menuDebug->menuAction(), m_viewMenu);
  updateThemeMenu();

  applyMenuMnemonics();

  sortOptions->setVisible(false);

  createBatchProcessingWidget();
  m_processingIndicationWidget = std::make_unique<ProcessingIndicationWidget>();

  filterList->setStages(m_stages);
  filterList->selectRow(0);

  setupThumbView();  // Expects m_thumbSequence to be initialized.
  m_tabbedDebugImages = std::make_unique<TabbedDebugImages>();

  m_debug = actionDebug->isChecked();

  m_imageFrameLayout = new QStackedLayout(imageViewFrame);
  m_imageFrameLayout->setStackingMode(QStackedLayout::StackAll);

  m_optionsFrameLayout = new QStackedLayout(filterOptions);

  m_statusBarPanel = new StatusBarPanel;
  QMainWindow::statusBar()->addPermanentWidget(m_statusBarPanel);
  connect(m_thumbSequence.get(), &ThumbnailSequence::newSelectionLeader, [this](const PageInfo& pageInfo) {
    PageSequence pageSequence = m_thumbSequence->toPageSequence();
    if (pageSequence.numPages() > 0) {
      m_statusBarPanel->updatePage(pageSequence.pageNo(pageInfo.id()) + 1, pageSequence.numPages(), pageInfo.id());
    } else {
      m_statusBarPanel->clear();
    }
  });

  m_unitsMenuActionGroup = new QActionGroup(this);
  for (QAction* action : menuUnits->actions()) {
    m_unitsMenuActionGroup->addAction(action);
  }
  switch (unitsFromString(settings.getUnits())) {
    case PIXELS:
      actionPixels->setChecked(true);
      break;
    case MILLIMETRES:
      actionMilimeters->setChecked(true);
      break;
    case CENTIMETRES:
      actionCentimetres->setChecked(true);
      break;
    case INCHES:
      actionInches->setChecked(true);
      break;
  }
  connect(actionPixels, &QAction::toggled, [this, &settings](bool checked) {
    if (checked) {
      UnitsProvider::getInstance().setUnits(PIXELS);
      settings.setUnits(unitsToString(PIXELS));
    }
  });
  connect(actionMilimeters, &QAction::toggled, [this, &settings](bool checked) {
    if (checked) {
      UnitsProvider::getInstance().setUnits(MILLIMETRES);
      settings.setUnits(unitsToString(MILLIMETRES));
    }
  });
  connect(actionCentimetres, &QAction::toggled, [this, &settings](bool checked) {
    if (checked) {
      UnitsProvider::getInstance().setUnits(CENTIMETRES);
      settings.setUnits(unitsToString(CENTIMETRES));
    }
  });
  connect(actionInches, &QAction::toggled, [this, &settings](bool checked) {
    if (checked) {
      UnitsProvider::getInstance().setUnits(INCHES);
      settings.setUnits(unitsToString(INCHES));
    }
  });

  setSingleColumnViewButtonState(*thumbColumnViewBtn, settings.isSingleColumnThumbnailDisplayEnabled());
  deviationHighlightingBtn->setChecked(settings.isHighlightDeviationEnabled());

  addAction(actionFirstPage);
  addAction(actionLastPage);
  addAction(actionNextPage);
  addAction(actionPrevPage);
  addAction(actionPrevPageQ);
  addAction(actionNextPageW);
  addAction(actionPrevTenPagesA);
  addAction(actionNextTenPagesS);
  addAction(actionNextSelectedPage);
  addAction(actionPrevSelectedPage);
  addAction(actionNextSelectedPageW);
  addAction(actionPrevSelectedPageQ);
  addAction(actionGotoPage);
  addAction(actionMagnifyThumbnails);
  addAction(actionDiminishThumbnails);
  addAction(actionReloadPage);

  addAction(actionSwitchFilter1);
  addAction(actionSwitchFilter2);
  addAction(actionSwitchFilter3);
  addAction(actionSwitchFilter4);
  addAction(actionSwitchFilter5);
  addAction(actionSwitchFilter6);
  addAction(actionSwitchFilter7);
  addAction(actionSwitchFilter8);
  addAction(actionSwitchFilter9);
  // Should be enough to save a project.
  OutOfMemoryHandler::instance().allocateEmergencyMemory(3 * 1024 * 1024);

  connect(actionFirstPage, SIGNAL(triggered(bool)), SLOT(goFirstPage()));
  connect(actionLastPage, SIGNAL(triggered(bool)), SLOT(goLastPage()));
  connect(actionPrevPage, SIGNAL(triggered(bool)), SLOT(goPrevPage()));
  connect(actionNextPage, SIGNAL(triggered(bool)), SLOT(goNextPage()));
  connect(actionPrevPageQ, SIGNAL(triggered(bool)), this, SLOT(goPrevPage()));
  connect(actionNextPageW, SIGNAL(triggered(bool)), this, SLOT(goNextPage()));
  connect(actionPrevTenPagesA, SIGNAL(triggered(bool)), this, SLOT(goPrevTenPages()));
  connect(actionNextTenPagesS, SIGNAL(triggered(bool)), this, SLOT(goNextTenPages()));
  connect(actionPrevSelectedPage, SIGNAL(triggered(bool)), SLOT(goPrevSelectedPage()));
  connect(actionNextSelectedPage, SIGNAL(triggered(bool)), SLOT(goNextSelectedPage()));
  connect(actionPrevSelectedPageQ, SIGNAL(triggered(bool)), this, SLOT(goPrevSelectedPage()));
  connect(actionNextSelectedPageW, SIGNAL(triggered(bool)), this, SLOT(goNextSelectedPage()));
  connect(actionGotoPage, SIGNAL(triggered(bool)), this, SLOT(execGotoPageDialog()));
  connect(actionAbout, SIGNAL(triggered(bool)), this, SLOT(showAboutDialog()));
  connect(actionKeyboardShortcuts, &QAction::triggered, this, &MainWindow::showKeyboardShortcuts);
  connect(actionSupportedImageFormats, &QAction::triggered, this, &MainWindow::showSupportedImageFormats);
  connect(actionExportProcessedImages, &QAction::triggered, this, &MainWindow::exportProcessedImages);
  connect(actionExportPagesToPdf, &QAction::triggered, this, &MainWindow::exportPagesToPdf);
  connect(actionExtractPdfImages, &QAction::triggered, this, &MainWindow::extractPdfImages);
  connect(actionRenderPdfPages, &QAction::triggered, this, &MainWindow::renderPdfPages);
  connect(actionCommandLineArguments, &QAction::triggered, this, &MainWindow::showCommandLineArguments);
  connect(actionConfiguration, &QAction::triggered, this, &MainWindow::showConfigurationDialog);
  connect(&OutOfMemoryHandler::instance(), SIGNAL(outOfMemory()), SLOT(handleOutOfMemorySituation()));
  connect(prevPageBtn, &QToolButton::clicked, this, [this]() {
    if (filterSelectedBtn->isChecked()) {
      goPrevSelectedPage();
    } else {
      goPrevPage();
    }
  });
  connect(nextPageBtn, &QToolButton::clicked, this, [this]() {
    if (filterSelectedBtn->isChecked()) {
      goNextSelectedPage();
    } else {
      goNextPage();
    }
  });
  connect(gotoPageBtn, SIGNAL(clicked()), this, SLOT(execGotoPageDialog()));

  auto magnifyThumbnails = [this]() { scaleThumbnails(1); };
  auto diminishThumbnails = [this]() { scaleThumbnails(-1); };
  connect(magnifyThumbnailsBtn, &QPushButton::clicked, magnifyThumbnails);
  connect(diminishThumbnailsBtn, &QPushButton::clicked, diminishThumbnails);
  connect(actionMagnifyThumbnails, &QAction::triggered, magnifyThumbnails);
  connect(actionDiminishThumbnails, &QAction::triggered, diminishThumbnails);
  connect(actionReloadPage, SIGNAL(triggered(bool)), SLOT(reloadCurrentPage()));

  connect(actionSwitchFilter1, SIGNAL(triggered(bool)), SLOT(switchFilter1()));
  connect(actionSwitchFilter2, SIGNAL(triggered(bool)), SLOT(switchFilter2()));
  connect(actionSwitchFilter3, SIGNAL(triggered(bool)), SLOT(switchFilter3()));
  connect(actionSwitchFilter4, SIGNAL(triggered(bool)), SLOT(switchFilter4()));
  connect(actionSwitchFilter5, SIGNAL(triggered(bool)), SLOT(switchFilter5()));
  connect(actionSwitchFilter6, SIGNAL(triggered(bool)), SLOT(switchFilter6()));
  connect(actionSwitchFilter7, SIGNAL(triggered(bool)), SLOT(switchFilter7()));
  connect(actionSwitchFilter8, &QAction::triggered, this, [this] { filterList->selectRow(7); });
  connect(actionSwitchFilter9, &QAction::triggered, this, [this] { filterList->selectRow(8); });

  connect(filterList->selectionModel(), SIGNAL(selectionChanged(const QItemSelection&, const QItemSelection&)), this,
          SLOT(filterSelectionChanged(const QItemSelection&)));
  connect(filterList, SIGNAL(launchBatchProcessing()), this, SLOT(startBatchProcessing()));

  connect(m_workerThreadPool.get(), &WorkerThreadPool::taskResult, this, &MainWindow::filterResult);
  connect(m_workerThreadPool.get(), &WorkerThreadPool::idle, this, &MainWindow::finishWaitingForCancelledTasks);
  connect(m_pageNumberRecognitionWorkerPool.get(), &WorkerThreadPool::taskResult, this, &MainWindow::filterResult);
  connect(m_pageNumberRecognitionWorkerPool.get(), &WorkerThreadPool::busyChanged, this,
          [this](bool) { updatePageNumberRecognitionControls(); });
  connect(m_documentOcrRecognitionWorkerPool.get(), &WorkerThreadPool::taskResult, this, &MainWindow::filterResult);

  connect(m_thumbSequence.get(),
          SIGNAL(newSelectionLeader(const PageInfo&, const QRectF&, ThumbnailSequence::SelectionFlags)), this,
          SLOT(currentPageChanged(const PageInfo&, const QRectF&, ThumbnailSequence::SelectionFlags)));
  connect(m_thumbSequence.get(), SIGNAL(pageContextMenuRequested(const PageInfo&, const QPoint&, bool)), this,
          SLOT(pageContextMenuRequested(const PageInfo&, const QPoint&, bool)));
  connect(m_thumbSequence.get(), SIGNAL(pastLastPageContextMenuRequested(const QPoint&)),
          SLOT(pastLastPageContextMenuRequested(const QPoint&)));
  connect(selectionModeBtn, SIGNAL(clicked(bool)), m_thumbSequence.get(), SLOT(setSelectionModeEnabled(bool)));

  connect(focusButton, &QToolButton::clicked, this, [this](bool checked) {
    SettingsStore().setValue("mainWindow/keepCurrentPageInView", checked);
    thumbViewFocusToggled(checked);
  });
  connect(sortOptions, SIGNAL(currentIndexChanged(int)), this, SLOT(pageOrderingChanged(int)));
  connect(thumbColumnViewBtn, &QToolButton::clicked, this, [this, &settings](bool checked) {
    settings.setSingleColumnThumbnailDisplayEnabled(checked);
    updateThumbnailViewMode();
    m_thumbSequence->updateSceneItemsPos();
  });
  connect(sortingOrderBtn, &QToolButton::clicked, this,
          [this](bool) { pageOrderingChanged(m_stages->filterAt(m_curFilter)->selectedPageOrder()); });
  connect(pauseSortingBtn, &QToolButton::toggled, this, [this](bool) {
    if (!isProjectLoaded()) {
      return;
    }
    resetThumbSequence(currentPageOrderProvider(), ThumbnailSequence::KEEP_SELECTION);
  });
  connect(deviationHighlightingBtn, &QToolButton::clicked, this, [this, &settings](bool checked) {
    settings.setHighlightDeviationEnabled(checked);
    m_thumbSequence->invalidateAllThumbnails();
  });

  connect(actionFixDpi, SIGNAL(triggered(bool)), SLOT(fixDpiDialogRequested()));
  connect(actionRelinking, SIGNAL(triggered(bool)), SLOT(showRelinkingDialog()));
#ifdef ENABLE_DEBUG_FEATURES
  connect(actionDebug, SIGNAL(toggled(bool)), SLOT(debugToggled(bool)));
#else
  actionDebug->setVisible(false);
#endif

  connect(actionSettings, SIGNAL(triggered(bool)), this, SLOT(openSettingsDialog()));
  connect(actionDefaults, SIGNAL(triggered(bool)), this, SLOT(openDefaultParamsDialog()));

  connect(actionNewProject, SIGNAL(triggered(bool)), this, SLOT(newProject()));
  connect(actionOpenProject, SIGNAL(triggered(bool)), this, SLOT(openProject()));
  connect(actionReloadProject, &QAction::triggered, this, &MainWindow::reloadProject);
  connect(actionSaveProject, SIGNAL(triggered(bool)), this, SLOT(saveProjectTriggered()));
  connect(actionSaveProjectAs, SIGNAL(triggered(bool)), this, SLOT(saveProjectAsTriggered()));
  connect(actionCloseProject, SIGNAL(triggered(bool)), this, SLOT(closeProject()));
  connect(actionQuit, SIGNAL(triggered(bool)), this, SLOT(close()));

  updateProjectActions();
  updateWindowTitle();
  updateMainArea();

  SettingsStore qSettings;
  const QByteArray dockState = qSettings.byteArrayValue("mainWindow/dockState");
  if (!dockState.isEmpty()) {
    restoreState(dockState, 1);
  }
  if (!qSettings.boolValue("mainWindow/maximized", true)) {
    if (!restoreGeometry(qSettings.byteArrayValue("mainWindow/nonMaximizedGeometry"))) {
      resize(1014, 689);  // A sensible value.
    }
  }

  m_maxLogicalThumbSizeUpdater.setSingleShot(true);
  connect(&m_maxLogicalThumbSizeUpdater, &QTimer::timeout, this, &MainWindow::updateMaxLogicalThumbSize);

  m_sceneItemsPosUpdater.setSingleShot(true);
  connect(&m_sceneItemsPosUpdater, &QTimer::timeout, m_thumbSequence.get(), &ThumbnailSequence::updateSceneItemsPos);

  m_projectModifiedTimer.setSingleShot(true);
  connect(&m_projectModifiedTimer, &QTimer::timeout, this, &MainWindow::updateProjectModifiedState);
  qApp->installEventFilter(this);
}

MainWindow::~MainWindow() {
  cancelPdfOperation();
  if (m_pdfHelperProcess && m_pdfHelperProcess->state() != QProcess::NotRunning) {
    if (!m_pdfHelperProcess->waitForFinished(3000)) {
      m_pdfHelperProcess->kill();
      m_pdfHelperProcess->waitForFinished();
    }
  }
  if (m_pdfOptimizationThread) {
    m_pdfOptimizationThread->requestInterruption();
    m_pdfOptimizationThread->wait();
  }
  qApp->removeEventFilter(this);
  cancelPageNumberRecognitionQueue();
  m_documentOcrRecognitionQueue->cancelAndClear();
  m_interactiveQueue->cancelAndClear();
  if (m_batchQueue) {
    m_batchQueue->cancelAndClear();
  }
  m_workerThreadPool->shutdown();
  m_pageNumberRecognitionWorkerPool->shutdown();
  m_documentOcrRecognitionWorkerPool->shutdown();

  removeWidgetsFromLayout(m_imageFrameLayout);
  removeWidgetsFromLayout(m_optionsFrameLayout);
  m_tabbedDebugImages->clear();
}

PageSequence MainWindow::allPages() const {
  return m_thumbSequence->toPageSequence();
}

std::set<PageId> MainWindow::selectedPages() const {
  return m_thumbSequence->selectedItems();
}

std::vector<PageRange> MainWindow::selectedRanges() const {
  return m_thumbSequence->selectedRanges();
}

void MainWindow::switchToNewProject(const std::shared_ptr<ProjectPages>& pages,
                                    const std::filesystem::path& outDir,
                                    const std::filesystem::path& projectFilePath,
                                    const ProjectReader* projectReader) {
  closeDocumentOcrRasterExportDialog();
  stopBatchProcessing(CLEAR_MAIN_AREA);
  cancelPageNumberRecognitionQueue();
  m_documentOcrRecognitionQueue->cancelAndClear();
  m_documentOcrPendingPages.clear();
  m_documentOcrRecognitionPages.clear();
  m_activeDocumentOcrRecognitionTask.reset();
  m_documentOcrRecognitionTotal = 0;
  m_documentOcrRecognitionCompleted = 0;
  m_documentOcrRecognitionModel = document_ocr::OutputModel::Tesseract;
  m_documentOcrChandraRecognition = false;
  m_documentOcrRecognitionCancelled = false;
  m_documentOcrChandraFullProject = false;
  m_documentOcrChandraCompletedPages.clear();
  m_documentOcrChandraFailures.clear();
  m_documentOcrChandraLastCompletion.clear();
  m_documentOcrRecognitionSkipped = 0;
  m_documentOcrRecognitionFailed = 0;
  m_documentOcrRasterExportDirectory.clear();
  m_documentOcrRasterExportFailures.clear();
  m_documentOcrRasterExportInProgress = false;
  m_documentOcrRasterExportCancelled = false;
  m_interactiveQueue->cancelAndClear();

  if (!outDir.empty()) {
    Utils::maybeCreateCacheDir(outDir);
  }
  m_pages = pages;
  m_projectFile = projectFilePath;
  m_savedProjectSettings.reset();
  m_projectSettingsChangedPages.clear();
  m_changedFilterSettings.clear();
  m_projectPagesModified = false;
  m_projectSettingsModified = false;

  if (projectReader) {
    m_selectedPage = projectReader->selectedPage();
  }
  m_savedSelectedPage = m_selectedPage;

  std::shared_ptr<FileNameDisambiguator> disambiguator;
  if (projectReader) {
    disambiguator = projectReader->namingDisambiguator();
  } else {
    disambiguator.reset(new FileNameDisambiguator);
  }

  m_outFileNameGen = OutputFileNameGenerator(disambiguator, outDir, pages->layoutDirection(), pages);
  // These two need to go in this order.
  updateDisambiguationRecords(pages->toPageSequence(IMAGE_VIEW));

  // Recreate the stages and load their state.
  m_stages = std::make_shared<StageSequence>(pages, newPageSelectionAccessor());
  if (projectReader) {
    projectReader->readFilterSettings(m_stages->filters());
    if (!projectReader->loadErrors().isEmpty()) {
      QMessageBox::warning(
          this, tr("OCR sidecar unavailable"),
          tr("%1\n\nThe rest of the project is open, but saving is blocked until the OCR sidecar is restored.")
              .arg(projectReader->loadErrors().join(QStringLiteral("\n\n"))));
    }
    if (!m_projectFile.empty()) {
      ProjectWriter writer(m_pages, m_selectedPage, m_outFileNameGen);
      m_savedProjectSettings = ProjectSettingsSnapshot::capture(writer, m_stages->filters());
    }
  }

  // Connect the filter list model to the view and select
  // the first item.
  {
    ScopedIncDec<int> guard(m_ignoreSelectionChanges);
    filterList->setStages(m_stages);
    filterList->selectRow(0);
    m_curFilter = 0;
    // Setting a data model also implicitly sets a new
    // selection model, so we have to reconnect to it.
    connect(filterList->selectionModel(), SIGNAL(selectionChanged(const QItemSelection&, const QItemSelection&)), this,
            SLOT(filterSelectionChanged(const QItemSelection&)));
  }

  updateSortOptions();

  m_contentBoxPropagator = std::make_unique<ContentBoxPropagator>(
      m_stages->pageLayoutFilter(), createCompositeCacheDrivenTask(m_stages->selectContentFilterIdx()));

  m_pageOrientationPropagator = std::make_unique<PageOrientationPropagator>(
      m_stages->pageSplitFilter(), createCompositeCacheDrivenTask(m_stages->fixOrientationFilterIdx()));

  // Thumbnails are stored relative to the output directory,
  // so recreate the thumbnail cache.
  if (outDir.empty()) {
    m_thumbnailCache.reset();
  } else {
    m_thumbnailCache = Utils::createThumbnailCache(m_outFileNameGen.outDir());
  }
  resetThumbSequence(currentPageOrderProvider());
  scheduleFilterStatusRefresh();

  removeFilterOptionsWidget();
  updateProjectActions();
  m_projectModified
      = isProjectLoaded() && (m_projectFile.empty() || !QFileInfo::exists(core::toQString(m_projectFile)));
  updateWindowTitle();
  if (isProjectLoaded() && !m_projectModified) {
    updateProjectModifiedState();
  }
  updateMainArea();

  connect(m_pages.get(), &ProjectPages::modified, this, [this]() {
    if (isProjectLoaded()) {
      m_projectPagesModified = true;
      updateProjectModifiedIndicator();
      m_projectModifiedTimer.start(300);
      scheduleFilterStatusRefresh();
    }
  });
  connect(m_pages.get(), &ProjectPages::pageOrderChanged, this, [this]() {
    resetThumbSequence(currentPageOrderProvider(), ThumbnailSequence::KEEP_SELECTION);
    m_thumbSequence->invalidateAllThumbnails();
    updateMainArea();
    scheduleFilterStatusRefresh();
  });
}  // MainWindow::switchToNewProject

void MainWindow::showNewOpenProjectPanel() {
  auto outerWidget = std::make_unique<QWidget>();
  auto* layout = new QGridLayout(outerWidget.get());
  outerWidget->setLayout(layout);

  auto* nop = new NewOpenProjectPanel(outerWidget.get());
  // We use asynchronous connections because otherwise we
  // would be deleting a widget from its event handler, which
  // Qt doesn't like.
  connect(nop, SIGNAL(newProject()), this, SLOT(newProject()), Qt::QueuedConnection);
  connect(nop, SIGNAL(openProject()), this, SLOT(openProject()), Qt::QueuedConnection);
  connect(nop, SIGNAL(openRecentProject(const QString&)), this, SLOT(openProject(const QString&)),
          Qt::QueuedConnection);

  layout->addWidget(nop, 1, 1);
  layout->setColumnStretch(0, 1);
  layout->setColumnStretch(2, 1);
  layout->setRowStretch(0, 1);
  layout->setRowStretch(2, 1);
  setImageWidget(outerWidget.release(), TRANSFER_OWNERSHIP);

  filterList->setBatchProcessingPossible(false);
}  // MainWindow::showNewOpenProjectPanel

void MainWindow::createBatchProcessingWidget() {
  m_batchProcessingWidget = std::make_unique<QWidget>();
  auto* layout = new QGridLayout(m_batchProcessingWidget.get());
  m_batchProcessingWidget->setLayout(layout);

  const auto& iconProvider = IconProvider::getInstance();
  auto* stopBtn = new SkinnedButton(iconProvider.getIcon("stop"), iconProvider.getIcon("stop-hovered"),
                                    iconProvider.getIcon("stop-pressed"), m_batchProcessingWidget.get());
  stopBtn->setIconSize({128, 128});
  stopBtn->setStatusTip(tr("Stop batch processing"));
  stopBtn->setToolTip(tr("Stop the current batch-processing run."));

  class LowerPanel : public QWidget {
   public:
    explicit LowerPanel(QWidget* parent = 0) : QWidget(parent) { ui.setupUi(this); }

    Ui::BatchProcessingLowerPanel ui;
  };


  auto* lowerPanel = new LowerPanel(m_batchProcessingWidget.get());
  m_checkBeepWhenFinished = [lowerPanel]() { return lowerPanel->ui.beepWhenFinished->isChecked(); };

  int row = 0;  // Row 0 is reserved.
  layout->addWidget(stopBtn, ++row, 1, Qt::AlignCenter);
  layout->addWidget(lowerPanel, ++row, 0, 1, 3, Qt::AlignHCenter | Qt::AlignTop);
  layout->setColumnStretch(0, 1);
  layout->setColumnStretch(2, 1);
  layout->setRowStretch(0, 1);
  layout->setRowStretch(row, 1);

  connect(stopBtn, SIGNAL(clicked()), SLOT(stopBatchProcessing()));
}  // MainWindow::createBatchProcessingWidget

void MainWindow::updateThumbViewMinWidth() {
  const int sb = thumbView->style()->pixelMetric(QStyle::PM_ScrollBarExtent);
  int innerWidth = thumbView->maximumViewportSize().width() - sb;
  if (thumbView->style()->styleHint(QStyle::SH_ScrollView_FrameOnlyAroundContents, nullptr, thumbView)) {
    innerWidth -= thumbView->frameWidth() * 2;
  }
  const int deltaX = thumbView->size().width() - innerWidth;
  thumbView->setMinimumWidth((int) std::ceil(m_maxLogicalThumbSize.width() + deltaX));
}

void MainWindow::setupThumbView() {
  updateThumbViewMinWidth();
  thumbView->setRenderHint(QPainter::SmoothPixmapTransform, true);
  m_thumbSequence->attachView(thumbView);
  thumbView->installEventFilter(this);
  thumbView->viewport()->installEventFilter(this);
}

bool MainWindow::eventFilter(QObject* obj, QEvent* ev) {
  if (ev->type() == QEvent::ToolTip && !ApplicationSettings::getInstance().isToolTipsEnabled()) {
    return true;
  }

  if ((obj == thumbView) && (ev->type() == QEvent::Resize)) {
    if (!m_sceneItemsPosUpdater.isActive()) {
      m_sceneItemsPosUpdater.start(150);
    }
  }

  const bool isThumbnailView = (obj == thumbView) || (obj == thumbView->viewport());
  if (isThumbnailView && ev->type() == QEvent::Wheel) {
    auto* wheelEvent = static_cast<QWheelEvent*>(ev);
    const Qt::KeyboardModifiers modifiers = wheelEvent->modifiers();
    const bool singlePageNavigation = modifiers == Qt::ControlModifier;
    const bool fastPageNavigation = modifiers == Qt::ShiftModifier;
    if (singlePageNavigation || fastPageNavigation) {
      const QPoint pixelDelta = wheelEvent->pixelDelta();
      const QPoint angleDelta = wheelEvent->angleDelta();
      const int wheelDelta = !pixelDelta.isNull() ? (pixelDelta.y() != 0 ? pixelDelta.y() : pixelDelta.x())
                                                  : (angleDelta.y() != 0 ? angleDelta.y() : angleDelta.x());
      int& wheelDeltaAccumulator
          = singlePageNavigation ? m_thumbnailNavigationWheelDelta : m_thumbnailFastNavigationWheelDelta;
      wheelDeltaAccumulator += wheelDelta;
      const int pageSteps = wheelDeltaAccumulator / 120;
      wheelDeltaAccumulator %= 120;
      if (pageSteps != 0) {
        navigatePages(pageSteps, fastPageNavigation ? 10 : 1);
      }
      wheelEvent->accept();
      return true;
    }

    if (wheelEvent->modifiers() == Qt::AltModifier) {
      const QPoint pixelDelta = wheelEvent->pixelDelta();
      const QPoint angleDelta = wheelEvent->angleDelta();
      const double scaleSteps
          = !pixelDelta.isNull() ? (pixelDelta.x() + pixelDelta.y()) / 40.0 : (angleDelta.x() + angleDelta.y()) / 120.0;
      if (scaleSteps != 0.0) {
        scaleThumbnails(scaleSteps, isThumbnailView);
      }
      wheelEvent->accept();
      return true;
    }
  }
  return false;
}

void MainWindow::closeEvent(QCloseEvent* const event) {
  if (m_closing) {
    event->accept();
  } else {
    event->ignore();
    startTimer(0);
  }
}

void MainWindow::timerEvent(QTimerEvent* const event) {
  // We only use the timer event for delayed closing of the window.
  killTimer(event->timerId());

  if (closeProjectInteractive()) {
    m_closing = true;
    SettingsStore settings;
    settings.setValue("mainWindow/maximized", isMaximized());
    settings.setValue("mainWindow/dockState", saveState(1));
    if (!isMaximized()) {
      settings.setValue("mainWindow/nonMaximizedGeometry", saveGeometry());
    }
    close();
  }
}

MainWindow::SavePromptResult MainWindow::promptProjectSave() {
  QMessageBox msgBox(QMessageBox::Question, tr("Save Project"), tr("Save the project?"),
                     QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
  msgBox.setDefaultButton(QMessageBox::Save);
  auto* saveButton = msgBox.button(QMessageBox::Save);
  saveButton->setShortcut(QKeySequence(Qt::AltModifier | Qt::Key_S));
  saveButton->setToolTip(tr("Save the project. Shortcut: Alt+S."));
  auto* discardButton = msgBox.button(QMessageBox::Discard);
  discardButton->setShortcut(QKeySequence(Qt::AltModifier | Qt::Key_D));
  discardButton->setToolTip(tr("Discard project changes. Shortcut: Alt+D."));
  auto makeButtonTextFit = [](QAbstractButton* button) {
    const int iconWidth = button->icon().isNull() ? 0 : button->iconSize().width();
    const int requiredWidth = button->fontMetrics().horizontalAdvance(button->text()) + iconWidth + 48;
    button->setMinimumWidth(qMax(button->sizeHint().width(), requiredWidth));
  };
  makeButtonTextFit(saveButton);
  makeButtonTextFit(discardButton);
  makeButtonTextFit(msgBox.button(QMessageBox::Cancel));

  switch (msgBox.exec()) {
    case QMessageBox::Save:
      return SAVE;
    case QMessageBox::Discard:
      return DONT_SAVE;
    default:
      return CANCEL;
  }
}

bool MainWindow::compareFiles(const QString& fpath1, const QString& fpath2) {
  QFile file1(fpath1);
  QFile file2(fpath2);

  if (!file1.open(QIODevice::ReadOnly)) {
    return false;
  }
  if (!file2.open(QIODevice::ReadOnly)) {
    return false;
  }

  if (!file1.isSequential() && !file2.isSequential()) {
    if (file1.size() != file2.size()) {
      return false;
    }
  }

  const int chunkSize = 4096;
  while (true) {
    const QByteArray chunk1(file1.read(chunkSize));
    const QByteArray chunk2(file2.read(chunkSize));
    if (chunk1.size() != chunk2.size()) {
      return false;
    }
    if (chunk1 != chunk2) {
      return false;
    }
    if (chunk1.isEmpty()) {
      return true;
    }
  }
}

std::shared_ptr<const PageOrderProvider> MainWindow::currentPageOrderProvider() const {
  if (pauseSortingBtn->isChecked()) {
    return nullptr;
  }

  const int idx = sortOptions->currentIndex();
  if (idx < 0) {
    return nullptr;
  }

  const std::shared_ptr<AbstractFilter> filter(m_stages->filterAt(m_curFilter));
  std::shared_ptr<const PageOrderProvider> currentOrderProvider = filter->pageOrderOptions()[idx].provider();
  return (currentOrderProvider && sortingOrderBtn->isChecked()) ? currentOrderProvider->reversed()
                                                                : currentOrderProvider;
}

void MainWindow::updateSortOptions() {
  const ScopedIncDec<int> guard(m_ignorePageOrderingChanges);

  const std::shared_ptr<AbstractFilter> filter(m_stages->filterAt(m_curFilter));

  sortOptions->clear();

  for (const PageOrderOption& opt : filter->pageOrderOptions()) {
    sortOptions->addItem(opt.name());
  }

  sortOptions->setVisible(sortOptions->count() > 0);

  pauseSortingBtn->setEnabled(sortOptions->count() > 0);
  if (sortOptions->count() == 0) {
    pauseSortingBtn->setChecked(false);
  }

  if (sortOptions->count() > 0) {
    sortOptions->setCurrentIndex(filter->selectedPageOrder());
  }
}

void MainWindow::resetThumbSequence(const std::shared_ptr<const PageOrderProvider>& pageOrderProvider,
                                    const ThumbnailSequence::SelectionAction selectionAction) {
  if (m_thumbnailCache) {
    const std::shared_ptr<CompositeCacheDrivenTask> task(createCompositeCacheDrivenTask(m_curFilter));
    const auto documentOcrFilter = m_stages->documentOcrFilter();
    const bool showDocumentOcrStatus = m_curFilter == m_stages->documentOcrFilterIdx();
    const auto thumbnailStatus = [documentOcrFilter, showDocumentOcrStatus](const PageId& id) {
      return showDocumentOcrStatus ? documentOcrFilter->thumbnailStatus(id) : ThumbnailStatus{};
    };
    const auto settingsChanged = [this](const PageId& id) {
      return m_projectSettingsChangedPages.find(id) != m_projectSettingsChangedPages.end();
    };
    m_thumbSequence->setThumbnailFactory(std::make_shared<ThumbnailFactory>(m_thumbnailCache, m_maxLogicalThumbSize,
                                                                            task, thumbnailStatus, settingsChanged));
  }

  m_thumbSequence->reset(currentPageSequence(), selectionAction, pageOrderProvider);

  if (!m_thumbnailCache) {
    // Empty project.
    assert(m_pages->numImages() == 0);
    m_thumbSequence->setThumbnailFactory(nullptr);
  }

  if (selectionAction != ThumbnailSequence::KEEP_SELECTION) {
    const PageId page(m_selectedPage.get(getCurrentView()));
    if (m_thumbSequence->setSelection(page)) {
      // OK
    } else if (m_thumbSequence->setSelection(PageId(page.imageId(), PageId::LEFT_PAGE))) {
      // OK
    } else if (m_thumbSequence->setSelection(PageId(page.imageId(), PageId::RIGHT_PAGE))) {
      // OK
    } else if (m_thumbSequence->setSelection(PageId(page.imageId(), PageId::SINGLE_PAGE))) {
      // OK
    } else {
      // Last resort.
      m_thumbSequence->setSelection(m_thumbSequence->firstPage().id());
    }
  }
}

void MainWindow::setOptionsWidget(FilterOptionsWidget* widget, const Ownership ownership) {
  if (isBatchProcessingInProgress()) {
    if (ownership == TRANSFER_OWNERSHIP) {
      delete widget;
    }
    return;
  }

  if (auto* pageNumberOptions = qobject_cast<page_number::OptionsWidget*>(widget)) {
    pageNumberOptions->setOutputDirectory(core::toQString(m_outFileNameGen.outDir()),
                                          core::toQString(m_projectFile.parent_path()));
  }

  updateSelectContentRestoreState(m_projectSettingsChangedPages);
  updatePageLayoutRestoreState(m_projectSettingsChangedPages);

  if (m_optionsWidget && m_optionsWidget != widget) {
    disconnectFilterOptionsWidget();
  }
  if (m_optionsWidget != widget) {
    removeWidgetsFromLayout(m_optionsFrameLayout);
  }
  // Delete the old widget we were owning, if any.
  m_optionsWidgetCleanup.clear();

  if (ownership == TRANSFER_OWNERSHIP) {
    m_optionsWidgetCleanup.add(widget);
  }

  if (m_optionsWidget == widget) {
    if (qobject_cast<document_ocr::OptionsWidget*>(widget)) {
      updateDocumentOcrConfirmationStats();
    }
    return;
  }

  m_optionsFrameLayout->addWidget(widget);
  m_optionsWidget = widget;

  // We use an asynchronous connection here, because the slot
  // will probably delete the options panel, which could be
  // responsible for the emission of this signal.  Qt doesn't
  // like when we delete an object while it's emitting a signal.
  connect(widget, SIGNAL(reloadRequested()), this, SLOT(reloadRequested()), Qt::QueuedConnection);
  connect(widget, SIGNAL(invalidateThumbnail(const PageId&)), this, SLOT(invalidateThumbnail(const PageId&)));
  connect(widget, SIGNAL(invalidateThumbnail(const PageInfo&)), this, SLOT(invalidateThumbnail(const PageInfo&)));
  connect(widget, SIGNAL(invalidateAllThumbnails()), this, SLOT(invalidateAllThumbnails()));
  connect(widget, SIGNAL(projectSettingsChanged()), this, SLOT(projectSettingsChanged()));
  connect(widget, &FilterOptionsWidget::reloadRequested, this, &MainWindow::scheduleProjectSettingsCheck);
  connect(widget, QOverload<const PageId&>::of(&FilterOptionsWidget::invalidateThumbnail), this,
          &MainWindow::scheduleProjectSettingsCheck);
  connect(widget, QOverload<const PageInfo&>::of(&FilterOptionsWidget::invalidateThumbnail), this,
          &MainWindow::scheduleProjectSettingsCheck);
  connect(widget, &FilterOptionsWidget::invalidateAllThumbnails, this, &MainWindow::scheduleProjectSettingsCheck);
  connect(widget, SIGNAL(goToPage(const PageId&)), this, SLOT(goToPage(const PageId&)));
  if (auto* pageNumberOptions = qobject_cast<page_number::OptionsWidget*>(widget)) {
    pageNumberOptions->setManualRecognitionActive(!m_pageNumberRecognitionPages.empty()
                                                  && !isBatchProcessingInProgress());
    connect(pageNumberOptions, &page_number::OptionsWidget::pageNumberRecognitionRequested, this,
            &MainWindow::requestPageNumberRecognition);
    connect(pageNumberOptions, &page_number::OptionsWidget::pageNumberRecognitionCanceled, this,
            &MainWindow::cancelPageNumberRecognitionQueue);
    connect(pageNumberOptions, &page_number::OptionsWidget::pageNumberOcrSettingsRequested, this,
            &MainWindow::openPageNumberOcrSettingsDialog);
    connect(pageNumberOptions, &page_number::OptionsWidget::saveRegionImagesRequested, this,
            &MainWindow::savePageNumberRegions, Qt::UniqueConnection);
  }
  if (m_stages && m_curFilter == m_stages->selectContentFilterIdx()) {
    connect(widget, &FilterOptionsWidget::restoreSavedRequested, this, &MainWindow::restoreSavedSelectContentSettings);
  }
  if (m_stages && m_curFilter == m_stages->pageLayoutFilterIdx()) {
    connect(widget, &FilterOptionsWidget::restoreSavedRequested, this, &MainWindow::restoreSavedPageLayoutSettings);
  }
  if (auto* documentOcrOptions = qobject_cast<document_ocr::OptionsWidget*>(widget)) {
    const bool active = !m_documentOcrRecognitionPages.empty();
    const auto filter = m_stages->documentOcrFilter();
    if (!filter->interactiveRecognitionActive()) {
      documentOcrOptions->setRecognitionActive(active);
      documentOcrOptions->setRecognitionCancelable(
          active && !m_documentOcrRasterExportInProgress && !m_documentOcrRecognitionCancelled,
          m_documentOcrChandraRecognition ? QStringLiteral("Chandra")
                                          : document_ocr::outputModelName(m_documentOcrRecognitionModel));
    }
    updateDocumentOcrConfirmationStats();
    connect(documentOcrOptions, &document_ocr::OptionsWidget::recognitionDialogRequested, this,
            &MainWindow::showDocumentOcrRecognitionDialog);
    connect(documentOcrOptions, &document_ocr::OptionsWidget::doctrBatchRecognitionRequested, this,
            &MainWindow::showDocumentOcrDoctrRecognitionDialog);
    connect(documentOcrOptions, &document_ocr::OptionsWidget::peroBatchRecognitionRequested, this,
            &MainWindow::showDocumentOcrPeroRecognitionDialog);
    connect(documentOcrOptions, &document_ocr::OptionsWidget::chandraBatchRecognitionRequested, this,
            &MainWindow::showDocumentOcrChandraRecognitionDialog);
    connect(documentOcrOptions, &document_ocr::OptionsWidget::chandraRecognitionRequested, this,
            &MainWindow::recognizeDocumentOcrChandraPage);
    connect(documentOcrOptions, &document_ocr::OptionsWidget::cancelRecognitionRequested, this,
            &MainWindow::cancelDocumentOcrRecognition);
    connect(documentOcrOptions, &document_ocr::OptionsWidget::applyDialogRequested, this,
            &MainWindow::showDocumentOcrApplyDialog);
    connect(documentOcrOptions, &document_ocr::OptionsWidget::outputModelChanged, this,
            &MainWindow::setDocumentOcrOutputModel);
    connect(documentOcrOptions, &document_ocr::OptionsWidget::rasterExportRequested, this,
            &MainWindow::showDocumentOcrRasterExportDialog);
  }
}  // MainWindow::setOptionsWidget

ImageViewBase* MainWindow::findPrimaryImageView(QWidget* root) {
  if (!root) {
    return nullptr;
  }
  if (auto* tabs = qobject_cast<output::TabbedImageView*>(root)) {
    QWidget* const page = tabs->currentWidget();
    if (page) {
      return Utils::castOrFindChild<ImageViewBase*>(page);
    }
    return nullptr;
  }
  return Utils::castOrFindChild<ImageViewBase*>(root);
}

void MainWindow::applySavedMainAreaViewState(ImageViewBase* view, const SavedMainAreaViewState& state) {
  if (!view) {
    return;
  }
  view->setZoomLevel(state.zoom);
  if (!state.hasScrollNorm) {
    return;
  }
  QScrollBar* const h = view->horizontalScrollBar();
  QScrollBar* const v = view->verticalScrollBar();
  const int hr = h->maximum() - h->minimum();
  const int vr = v->maximum() - v->minimum();
  if (hr <= 0 || vr <= 0) {
    return;
  }
  const double nx = qBound(0.0, state.scrollNormX, 1.0);
  const double ny = qBound(0.0, state.scrollNormY, 1.0);
  h->setValue(h->minimum() + qRound(nx * hr));
  v->setValue(v->minimum() + qRound(ny * vr));
}

void MainWindow::scheduleSavedMainAreaViewStateRestore(const QPointer<ImageViewBase>& view) {
  if (view.isNull()) {
    return;
  }
  const SavedMainAreaViewState state = m_savedMainAreaViewState;
  QTimer::singleShot(0, this, [view, state]() {
    if (view.isNull()) {
      return;
    }
    MainWindow::applySavedMainAreaViewState(view.data(), state);
  });
}

void MainWindow::setImageWidget(QWidget* widget, const Ownership ownership, DebugImages* debugImages, bool overlay) {
  if (isBatchProcessingInProgress() && (widget != m_batchProcessingWidget.get())) {
    if (ownership == TRANSFER_OWNERSHIP) {
      delete widget;
    }
    return;
  }

  if (!overlay && m_imageFrameLayout->count() > 0) {
    QWidget* oldW = m_imageFrameLayout->widget(0);
    if (ImageViewBase* oldView = findPrimaryImageView(oldW)) {
      m_savedMainAreaViewState.zoom = oldView->zoomLevel();
      QScrollBar* const h = oldView->horizontalScrollBar();
      QScrollBar* const v = oldView->verticalScrollBar();
      const int hr = h->maximum() - h->minimum();
      const int vr = v->maximum() - v->minimum();
      if (hr > 0 && vr > 0) {
        m_savedMainAreaViewState.hasScrollNorm = true;
        m_savedMainAreaViewState.scrollNormX = double(h->value() - h->minimum()) / hr;
        m_savedMainAreaViewState.scrollNormY = double(v->value() - v->minimum()) / vr;
      } else {
        m_savedMainAreaViewState.hasScrollNorm = false;
      }
    }
  }

  if (!overlay) {
    removeImageWidget();
  }

  if (ownership == TRANSFER_OWNERSHIP) {
    m_imageWidgetCleanup.add(widget);
  }

  if (!debugImages || debugImages->empty()) {
    if (widget != m_imageFrameLayout->currentWidget()) {
      m_imageFrameLayout->addWidget(widget);
      if (overlay) {
        m_imageFrameLayout->setCurrentWidget(widget);
      }
      if (ImageViewBase* newView = findPrimaryImageView(widget)) {
        scheduleSavedMainAreaViewStateRestore(QPointer<ImageViewBase>(newView));
      }
    }
  } else {
    m_tabbedDebugImages->addTab(widget, "Main");
    AutoRemovingFile file;
    QString label;
    while (!(file = debugImages->retrieveNext(&label)).get().empty()) {
      QWidget* view = new DebugImageView(file);
      m_imageWidgetCleanup.add(view);
      m_tabbedDebugImages->addTab(view, label);
    }
    m_imageFrameLayout->addWidget(m_tabbedDebugImages.get());
  }
}

void MainWindow::removeImageWidget() {
  removeWidgetsFromLayout(m_imageFrameLayout);

  m_tabbedDebugImages->clear();
  // Delete the old widget we were owning, if any.
  m_imageWidgetCleanup.clear();
}

void MainWindow::invalidateThumbnail(const PageId& pageId) {
  m_thumbSequence->invalidateThumbnail(pageId);
}

void MainWindow::invalidateThumbnail(const PageInfo& pageInfo) {
  m_thumbSequence->invalidateThumbnail(pageInfo);
}

void MainWindow::invalidateAllThumbnails() {
  m_thumbSequence->invalidateAllThumbnails();
}

std::shared_ptr<AbstractCommand<void>> MainWindow::relinkingDialogRequester() {
  class Requester : public AbstractCommand<void> {
   public:
    explicit Requester(MainWindow* wnd) : m_wnd(wnd) {}

    virtual void operator()() {
      if (!m_wnd.isNull()) {
        m_wnd->showRelinkingDialog();
      }
    }

   private:
    QPointer<MainWindow> m_wnd;
  };
  return std::make_shared<Requester>(this);
}

void MainWindow::showRelinkingDialog() {
  if (!isProjectLoaded()) {
    return;
  }

  auto* dialog = new RelinkingDialog(m_projectFile, this, m_initialDirectory);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::WindowModal);

  m_pages->listRelinkablePaths(dialog->pathCollector());
  dialog->addOutputPath(RelinkablePath(m_outFileNameGen.outDir(), RelinkablePath::Dir));
  dialog->addCommonImageRoot();
  dialog->selectFirstPath();

  connect(dialog, &QDialog::accepted, [this, dialog]() { this->performRelinking(dialog->relinker()); });

  dialog->show();
}

bool MainWindow::isPathWithinDirectory(const QString& path, const QString& directory) {
  const QFileInfo pathInfo(path);
  const QFileInfo directoryInfo(directory);
  const QString absolutePath
      = pathInfo.canonicalFilePath().isEmpty() ? pathInfo.absoluteFilePath() : pathInfo.canonicalFilePath();
  const QString absoluteDirectory = directoryInfo.canonicalFilePath().isEmpty() ? directoryInfo.absoluteFilePath()
                                                                                : directoryInfo.canonicalFilePath();
  const QString relativePath = QDir::fromNativeSeparators(QDir(absoluteDirectory).relativeFilePath(absolutePath));

  return !QDir::isAbsolutePath(relativePath) && relativePath != ".." && !relativePath.startsWith("../");
}

void MainWindow::warnAboutExternalImages() {
  if (!isProjectLoaded() || m_projectFile.empty()) {
    return;
  }

  QStringList imagePaths;
  QStringList externalImages;
  const QString projectDirectory = QFileInfo(core::toQString(m_projectFile)).absolutePath();
  for (const ImageFileInfo& image : m_pages->toImageFileInfo()) {
    const QString imagePath = image.fileInfo().filePath();
    imagePaths.push_back(imagePath);
    if (!isPathWithinDirectory(imagePath, projectDirectory)) {
      externalImages.push_back(imagePath);
    }
  }
  const QString commonImageRoot = RelinkingModel::findCommonImageRoot(imagePaths);
  const QString outputDirectory = core::toQString(m_outFileNameGen.outDir());
  const bool outputOutsideImageRoot
      = !imagePaths.isEmpty()
        && (commonImageRoot.isEmpty() || !isPathWithinDirectory(outputDirectory, commonImageRoot));
  if (externalImages.isEmpty() && !outputOutsideImageRoot) {
    return;
  }

  constexpr int displayedPathLimit = 5;
  const qsizetype displayedPathCount = std::min<qsizetype>(displayedPathLimit, externalImages.size());
  QString message;
  if (!externalImages.isEmpty()) {
    message
        = tr("Some source images are outside the folder containing this project. This may be intentional, but it can "
             "mean the project is using a different image set than expected.\n\n%1 external image(s):")
              .arg(externalImages.size());
  }
  for (qsizetype i = 0; i < displayedPathCount; ++i) {
    message += QStringLiteral("\n%1").arg(QDir::toNativeSeparators(externalImages.at(i)));
  }
  if (externalImages.size() > displayedPathLimit) {
    message += tr("\n... and %1 more").arg(externalImages.size() - displayedPathLimit);
  }

  if (outputOutsideImageRoot) {
    if (!message.isEmpty()) {
      message += QStringLiteral("\n\n");
    }
    message += tr("The output directory is outside the common root of the source images. A common-root relink will "
                  "not move it together with those images.\n\nOutput directory: %1\nCommon image root: %2")
                   .arg(QDir::toNativeSeparators(outputDirectory),
                        commonImageRoot.isEmpty() ? tr("not available") : QDir::toNativeSeparators(commonImageRoot));
  }

  QMessageBox messageBox(QMessageBox::Warning, tr("Project Paths Outside Expected Roots"), message,
                         QMessageBox::NoButton, this);
  QPushButton* relinkButton = messageBox.addButton(tr("Relink..."), QMessageBox::ActionRole);
  QPushButton* continueButton = messageBox.addButton(tr("Continue"), QMessageBox::RejectRole);
  messageBox.setDefaultButton(continueButton);
  messageBox.setEscapeButton(continueButton);
  messageBox.exec();
  if (messageBox.clickedButton() == relinkButton) {
    showRelinkingDialog();
  }
}

void MainWindow::performRelinking(const std::shared_ptr<AbstractRelinker>& relinker) {
  assert(relinker);

  if (!isProjectLoaded()) {
    return;
  }

  m_pages->performRelinking(*relinker);
  m_stages->performRelinking(*relinker);
  m_outFileNameGen.performRelinking(*relinker);

  Utils::maybeCreateCacheDir(m_outFileNameGen.outDir());

  m_thumbnailCache->setThumbDir(Utils::outputDirToThumbDir(m_outFileNameGen.outDir()));
  resetThumbSequence(currentPageOrderProvider());
  m_selectedPage.set(m_thumbSequence->selectionLeader().id(), getCurrentView());

  scheduleProjectSettingsCheck();
  reloadRequested();
}

void MainWindow::goFirstPage() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  const PageInfo firstPage(m_thumbSequence->firstPage());
  if (!firstPage.isNull()) {
    goToPage(firstPage.id());
  }
}

void MainWindow::goLastPage() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  const PageInfo lastPage(m_thumbSequence->lastPage());
  if (!lastPage.isNull()) {
    goToPage(lastPage.id());
  }
}

void MainWindow::goNextPage() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  const PageInfo nextPage(m_thumbSequence->nextPage(m_thumbSequence->selectionLeader().id()));
  if (!nextPage.isNull()) {
    goToPage(nextPage.id());
  }
}

void MainWindow::goPrevPage() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  const PageInfo prevPage(m_thumbSequence->prevPage(m_thumbSequence->selectionLeader().id()));
  if (!prevPage.isNull()) {
    goToPage(prevPage.id());
  }
}

void MainWindow::goNextTenPages() {
  navigatePages(-1, 10);
}

void MainWindow::goPrevTenPages() {
  navigatePages(1, 10);
}

void MainWindow::navigatePages(const int pageSteps, const int pageStepSize) {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  const PageInfo currentPage = m_thumbSequence->selectionLeader();
  PageInfo targetPage = currentPage;
  const bool moveBackward = pageSteps > 0;
  const int pagesToMove = std::abs(pageSteps) * pageStepSize;
  for (int i = 0; i < pagesToMove && !targetPage.isNull(); ++i) {
    const PageInfo nextPage
        = moveBackward ? m_thumbSequence->prevPage(targetPage.id()) : m_thumbSequence->nextPage(targetPage.id());
    if (nextPage.isNull()) {
      break;
    }
    targetPage = nextPage;
  }
  if (!targetPage.isNull() && targetPage.id() != currentPage.id()) {
    goToPage(targetPage.id());
  }
}

void MainWindow::goNextSelectedPage() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  const PageInfo nextSelectedPage(m_thumbSequence->nextSelectedPage(m_thumbSequence->selectionLeader().id()));
  if (!nextSelectedPage.isNull()) {
    goToPage(nextSelectedPage.id(), ThumbnailSequence::KEEP_SELECTION);
  }
}

void MainWindow::goPrevSelectedPage() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  const PageInfo prevSelectedPage(m_thumbSequence->prevSelectedPage(m_thumbSequence->selectionLeader().id()));
  if (!prevSelectedPage.isNull()) {
    goToPage(prevSelectedPage.id(), ThumbnailSequence::KEEP_SELECTION);
  }
}

void MainWindow::goToPage(const PageId& pageId, const ThumbnailSequence::SelectionAction selectionAction) {
  // Do not toggle Follow page here (issue #51): keyboard navigation used to force it on while mouse
  // selection did not. Batch processing and similar flows set focus explicitly where needed.

  m_thumbSequence->setSelection(pageId, selectionAction);

  // If the page was already selected, it will be reloaded.
  // That's by design.
  updateMainArea();
}

void MainWindow::currentPageChanged(const PageInfo& pageInfo,
                                    const QRectF& thumbRect,
                                    const ThumbnailSequence::SelectionFlags flags) {
  m_selectedPage.set(pageInfo.id(), getCurrentView());
  updateProjectModifiedIndicator();

  if ((flags & ThumbnailSequence::SELECTED_BY_USER) || focusButton->isChecked()) {
    if (!(flags & ThumbnailSequence::AVOID_SCROLLING_TO)) {
      const int scrollMargin = 20;  // Keep selected thumbnail away from edge (issue #51).
      thumbView->ensureVisible(thumbRect, scrollMargin, scrollMargin);
    }
  }

  if (flags & ThumbnailSequence::SELECTED_BY_USER) {
    if (isBatchProcessingInProgress()) {
      stopBatchProcessing();
    } else if (!(flags & ThumbnailSequence::REDUNDANT_SELECTION)) {
      // Start loading / processing the newly selected page.
      updateMainArea();
    }
  }

  if ((flags & ThumbnailSequence::SELECTION_CLEARED) && selectionModeBtn->isChecked()) {
    selectionModeBtn->setChecked(false);
  }

  updateAutoSaveTimer();
}

void MainWindow::autoSaveProject() {
  if (m_projectFile.empty()) {
    return;
  }
  if (!ApplicationSettings::getInstance().isAutoSaveProjectEnabled()) {
    return;
  }

  if (m_waitingForCancelledTasks) {
    queueSave(PendingSave::AutoSave);
    return;
  }

  saveProjectWithFeedback(m_projectFile);
}

void MainWindow::pageContextMenuRequested(const PageInfo& pageInfo_, const QPoint& screenPos, bool selected) {
  if (isBatchProcessingInProgress()) {
    return;
  }
  // Make a copy to prevent it from being invalidated.
  const PageInfo pageInfo = pageInfo_;

  if (!selected) {
    goToPage(pageInfo.id());
  }

  const std::set<PageId> selectedPageIds = m_thumbSequence->selectedItems();
  std::vector<PageInfo> selectedPages;
  const PageSequence projectPages = allPages();
  for (const PageInfo& page : projectPages) {
    if (selectedPageIds.find(page.id()) != selectedPageIds.end()) {
      selectedPages.push_back(page);
    }
  }
  if (selectedPages.empty()) {
    selectedPages.push_back(pageInfo);
  }

  // Parent widget helps correct multi-monitor placement (issue #75).
  QMenu menu(thumbView);
  menu.setObjectName(QStringLiteral("thumbnailContextMenu"));

  auto& iconProvider = IconProvider::getInstance();
  QAction* insBefore = nullptr;
  QAction* insAfter = nullptr;
  if (selectedPages.size() == 1) {
    const QString targetLabel = insertTargetLabel(pageInfo);
    QString escapedTargetLabel = targetLabel;
    escapedTargetLabel.replace(QLatin1Char('&'), QStringLiteral("&&"));
    insBefore = menu.addAction(iconProvider.getIcon("insert-before"), tr("Insert before %1…").arg(escapedTargetLabel));
    insBefore->setObjectName(QStringLiteral("thumbnailInsertBefore"));
    insBefore->setToolTip(tr("Add input images before %1.").arg(targetLabel));
    insAfter = menu.addAction(iconProvider.getIcon("insert-after"), tr("Insert after %1…").arg(escapedTargetLabel));
    insAfter->setObjectName(QStringLiteral("thumbnailInsertAfter"));
    insAfter->setToolTip(tr("Add input images after %1.").arg(targetLabel));
    menu.addSeparator();
  }

  const bool hasProjectFile = !m_projectFile.empty();
  const QString projectDirectory
      = hasProjectFile ? QFileInfo(core::toQString(m_projectFile)).absolutePath() : QString();
  const QDir projectDir(projectDirectory);
  const bool multiplePagesSelected = selectedPages.size() > 1;
  const auto addPathActions
      = [this, &menu, &projectDir, &selectedPages, hasProjectFile, multiplePagesSelected](
            const QString& title, const QString& menuName, const QString& actionPrefix, bool outputPath) {
          QStringList paths;
          for (const PageInfo& page : selectedPages) {
            const QString path
                = outputPath ? QFileInfo(core::toQString(m_outFileNameGen.filePathFor(page.id()))).absoluteFilePath()
                             : QFileInfo(core::toQString(page.imageId().filePath())).absoluteFilePath();
            paths.push_back(path);
          }
          paths.removeDuplicates();

          QMenu* pathMenu = menu.addMenu(title);
          pathMenu->setObjectName(menuName);
          const QString absoluteActionText
              = multiplePagesSelected ? tr("Copy absolute paths for selected pages") : tr("Copy absolute path");
          QAction* absolute = pathMenu->addAction(absoluteActionText);
          absolute->setObjectName(actionPrefix + QStringLiteral("Absolute"));
          if (multiplePagesSelected) {
            absolute->setToolTip(tr("Copies selected file paths, one per line. Duplicate paths are omitted."));
          }
          const QString absolutePaths = paths.join(QLatin1Char('\n'));
          connect(absolute, &QAction::triggered, this,
                  [absolutePaths] { QApplication::clipboard()->setText(absolutePaths); });

          const QString relativeActionText = multiplePagesSelected
                                                 ? tr("Copy paths relative to project file for selected pages")
                                                 : tr("Copy path relative to project file");
          QAction* relative = pathMenu->addAction(relativeActionText);
          relative->setObjectName(actionPrefix + QStringLiteral("ProjectRelative"));
          relative->setEnabled(hasProjectFile);
          if (hasProjectFile) {
            QStringList relativePaths;
            for (const QString& path : paths) {
              relativePaths.push_back(projectDir.relativeFilePath(path));
            }
            const QString relativePathList = relativePaths.join(QLatin1Char('\n'));
            connect(relative, &QAction::triggered, this,
                    [relativePathList] { QApplication::clipboard()->setText(relativePathList); });
            relative->setToolTip(multiplePagesSelected
                                     ? tr("Copies selected file paths, one per line. Duplicate paths are omitted.")
                                     : tr("Relative to the directory containing the .ScanTailor file."));
          } else {
            relative->setToolTip(tr("Save the project to enable project-relative paths."));
          }
        };
  addPathActions(tr("Input file path"), QStringLiteral("thumbnailInputPathMenu"),
                 QStringLiteral("thumbnailCopyInputPath"), false);
  addPathActions(tr("Output file path"), QStringLiteral("thumbnailOutputPathMenu"),
                 QStringLiteral("thumbnailCopyOutputPath"), true);

  menu.addSeparator();

  QAction* remove = menu.addAction(iconProvider.getIcon("user-trash"), tr("Remove from project ..."));
  remove->setToolTip(tr("Remove the selected pages from the project without deleting source files."));

  QAction* action = menu.exec(screenPos);
  if (action == insBefore) {
    showInsertFileDialog(BEFORE, pageInfo);
  } else if (action == insAfter) {
    showInsertFileDialog(AFTER, pageInfo);
  } else if (action == remove) {
    showRemovePagesDialog(m_thumbSequence->selectedItems());
  }
}  // MainWindow::pageContextMenuRequested

void MainWindow::pastLastPageContextMenuRequested(const QPoint& screenPos) {
  if (!isProjectLoaded()) {
    return;
  }

  QMenu menu(thumbView);
  QAction* insertHere = menu.addAction(IconProvider::getInstance().getIcon("insert-here"), tr("Insert here ..."));
  insertHere->setToolTip(tr("Add input images at the end of the project."));

  if (menu.exec(screenPos)) {
    showInsertFileDialog(BEFORE, PageInfo());
  }
}

void MainWindow::thumbViewFocusToggled(const bool checked) {
  const QRectF rect(m_thumbSequence->selectionLeaderSceneRect());
  if (rect.isNull()) {
    // No selected items.
    return;
  }

  if (checked) {
    const int scrollMargin = 20;  // Follow Page: keep thumbnail visible with padding (issue #51).
    thumbView->ensureVisible(rect, scrollMargin, scrollMargin);
  }
}

void MainWindow::filterSelectionChanged(const QItemSelection& selected) {
  if (m_ignoreSelectionChanges) {
    return;
  }

  if (selected.empty()) {
    return;
  }

  const int filterIdx = selected.front().top();
  if (m_waitingForCancelledTasks) {
    m_pendingFilter = filterIdx;
    return;
  }

  if (m_batchQueue) {
    stopBatchProcessing();
    if (m_waitingForCancelledTasks) {
      m_pendingFilter = filterIdx;
      return;
    }
  }

  m_interactiveQueue->cancelAndClear();
  m_reconcileContent = m_reconcileContent || m_curFilter >= m_stages->selectContentFilterIdx();
  m_pendingFilter = filterIdx;
  waitForCancelledTasks();
}  // MainWindow::filterSelectionChanged

void MainWindow::applyFilterSelection(const int filterIdx, const bool reconcileContent) {
  const bool wasBelowFixOrientation = isBelowFixOrientation(m_curFilter);
  const bool wasBelowSelectContent = isBelowSelectContent(m_curFilter);
  m_curFilter = filterIdx;
  const bool nowBelowFixOrientation = isBelowFixOrientation(m_curFilter);
  const bool nowBelowSelectContent = isBelowSelectContent(m_curFilter);

  m_stages->filterAt(m_curFilter)->selected();

  updateSortOptions();

  // Propagate page orientations (that might have changed) to the "Split Pages" stage.
  if (!wasBelowFixOrientation && nowBelowFixOrientation) {
    // IMPORTANT: this needs to go before resetting thumbnails,
    // because it may affect them.
    if (m_pageOrientationPropagator) {
      m_pageOrientationPropagator->propagate(*m_pages);
    }  // Otherwise probably no project is loaded.
  }
  // Propagate context boxes after orientations have established the page sequence.
  if (reconcileContent || (!wasBelowSelectContent && nowBelowSelectContent)) {
    if (m_contentBoxPropagator) {
      m_contentBoxPropagator->propagate(*m_pages);
    }
  } else if (m_contentBoxPropagator && !m_dirtyContentImages.empty()) {
    m_contentBoxPropagator->propagateImages(*m_pages, m_dirtyContentImages);
  }
  m_dirtyContentImages.clear();

  const int horScrollBarPos = thumbView->horizontalScrollBar()->value();
  const int verScrollBarPos = thumbView->verticalScrollBar()->value();

  resetThumbSequence(currentPageOrderProvider(), ThumbnailSequence::KEEP_SELECTION);

  if (!focusButton->isChecked()) {
    thumbView->horizontalScrollBar()->setValue(horScrollBarPos);
    thumbView->verticalScrollBar()->setValue(verScrollBarPos);
  }

  updateMainArea();
}

void MainWindow::waitForCancelledTasks() {
  if (!m_waitingForCancelledTasks) {
    m_waitingForCancelledTasks = true;
    thumbView->setEnabled(false);
    m_imageFrameLayout->parentWidget()->setEnabled(false);
    removeFilterOptionsWidget();
    actionFixDpi->setEnabled(false);
    actionRelinking->setEnabled(false);
    if (m_fixDpiDialog) {
      m_fixDpiDialog->setEnabled(false);
    }
    QMainWindow::statusBar()->showMessage(tr("Waiting for cancelled tasks to finish..."));
  }
  QTimer::singleShot(0, this, &MainWindow::finishWaitingForCancelledTasks);
}

void MainWindow::finishWaitingForCancelledTasks() {
  // TODO: If a cancelled worker remains blocked in I/O, it cannot report completion and this wait can persist
  // indefinitely.
  if (!m_waitingForCancelledTasks || m_finishingCancelledTasks || !m_workerThreadPool->isIdle()) {
    return;
  }

  m_finishingCancelledTasks = true;
  const int filterIdx = m_pendingFilter < 0 ? m_curFilter : m_pendingFilter;
  m_pendingFilter = -1;
  const bool reconcileContent = m_reconcileContent;
  m_reconcileContent = false;
  applyFilterSelection(filterIdx, reconcileContent);

  while (!m_pendingSaves.empty()) {
    const PendingSave pendingSave = m_pendingSaves.front();
    m_pendingSaves.pop_front();
    if (pendingSave == PendingSave::Save) {
      saveProjectInteractive();
    } else if (pendingSave == PendingSave::SaveAs) {
      saveProjectAsNow();
    } else if (pendingSave == PendingSave::AutoSave) {
      if (!m_projectFile.empty() && ApplicationSettings::getInstance().isAutoSaveProjectEnabled()) {
        saveProjectWithFeedback(m_projectFile);
      }
    }
  }

  m_waitingForCancelledTasks = false;
  m_finishingCancelledTasks = false;
  thumbView->setEnabled(true);
  m_imageFrameLayout->parentWidget()->setEnabled(true);
  if (m_fixDpiDialog) {
    m_fixDpiDialog->setEnabled(true);
  }
  updateProjectActions();
  QMainWindow::statusBar()->clearMessage();
  updateMainArea();
}

void MainWindow::switchFilter1() {
  filterList->selectRow(0);
}

void MainWindow::switchFilter2() {
  filterList->selectRow(1);
}

void MainWindow::switchFilter3() {
  filterList->selectRow(2);
}

void MainWindow::switchFilter4() {
  filterList->selectRow(3);
}

void MainWindow::switchFilter5() {
  filterList->selectRow(4);
}

void MainWindow::switchFilter6() {
  filterList->selectRow(5);
}

void MainWindow::switchFilter7() {
  filterList->selectRow(6);
}

void MainWindow::pageOrderingChanged(int idx) {
  if (m_ignorePageOrderingChanges) {
    return;
  }

  const int horScrollBarPos = thumbView->horizontalScrollBar()->value();
  const int verScrollBarPos = thumbView->verticalScrollBar()->value();

  m_stages->filterAt(m_curFilter)->selectPageOrder(idx);

  m_thumbSequence->reset(currentPageSequence(), ThumbnailSequence::KEEP_SELECTION, currentPageOrderProvider());
  scheduleFilterStatusRefresh();

  if (!focusButton->isChecked()) {
    thumbView->horizontalScrollBar()->setValue(horScrollBarPos);
    thumbView->verticalScrollBar()->setValue(verScrollBarPos);
  }
}

void MainWindow::reloadRequested() {
  // Start loading / processing the current page.
  m_filterStatusRefreshAfterInteractiveTask = true;
  scheduleFilterStatusRefresh();
  updateMainArea();
}

void MainWindow::projectSettingsChanged() {
  if (isProjectLoaded()) {
    scheduleProjectSettingsCheck();
    updateDocumentOcrConfirmationStats();
    scheduleFilterStatusRefresh();
  }
}

void MainWindow::scheduleProjectSettingsCheck() {
  if (!isProjectLoaded()) {
    return;
  }
  m_projectSettingsModified = true;
  updateProjectModifiedIndicator();
  m_projectModifiedTimer.start(300);
}

void MainWindow::scheduleFilterStatusRefresh() {
  if (m_filterStatusRefreshQueued) {
    return;
  }
  m_filterStatusRefreshQueued = true;
  QTimer::singleShot(0, this, [this] {
    m_filterStatusRefreshQueued = false;
    refreshFilterStatuses();
  });
}

void MainWindow::refreshFilterStatuses() {
  if (!isProjectLoaded() || !m_stages || !m_pages) {
    filterList->setFilterStatuses({});
    return;
  }

  const PageSequence pages = m_pages->toPageSequence(PAGE_VIEW);
  FilterStatusCollector statuses;
  const std::shared_ptr<CompositeCacheDrivenTask> cacheTask
      = createCompositeCacheDrivenTask(m_stages->outputFilterIdx());
  std::vector<PageId> orderedPageIds;
  orderedPageIds.reserve(pages.numPages());
  for (const PageInfo& page : pages) {
    cacheTask->process(page, &statuses);
    statuses.finishCacheDrivenPage(page.id());
    orderedPageIds.push_back(page.id());
  }

  const auto pageNumberSettings = m_stages->pageNumberFilter()->settings();
  const auto pageNumberStates = pageNumberSettings->thumbnailNumbers(orderedPageIds);
  const auto pageNumberResults = pageNumberSettings->pageResultsSnapshot();
  const std::uint64_t pageNumberConfiguration = pageNumberSettings->configurationRevision();
  for (const PageInfo& page : pages) {
    const auto state = pageNumberStates.find(page.id());
    const auto result = pageNumberResults.find(page.id());
    const bool currentError = result != pageNumberResults.end() && result->second.processed
                              && result->second.configurationRevision == pageNumberConfiguration
                              && result->second.regionRevision == pageNumberSettings->regionRevision(page.id())
                              && !result->second.confirmedNumber && !result->second.confirmedNoNumber
                              && result->second.manualNumber.isEmpty() && !result->second.errorMessage.isEmpty();
    if (currentError) {
      statuses.record(FilterStatusCollector::Stage::PageNumber, page.id(), FilterStatusCollector::Level::Error,
                      filterStatusText("Page-number OCR failed."));
    } else if (state == pageNumberStates.end()
               || ((state->second.state != page_number::ThumbnailState::Confirmed)
                   && (state->second.state != page_number::ThumbnailState::NoNumber))
               || state->second.warning) {
      statuses.record(FilterStatusCollector::Stage::PageNumber, page.id(), FilterStatusCollector::Level::Attention,
                      filterStatusText("Page number is unconfirmed or has a sequence warning."));
    } else {
      statuses.record(FilterStatusCollector::Stage::PageNumber, page.id(), FilterStatusCollector::Level::Ready);
    }
  }

  const auto documentOcrFilter = m_stages->documentOcrFilter();
  for (const PageInfo& page : pages) {
    const auto pageData = documentOcrFilter->pageData(page.id());
    const QString outputModel = pageData ? document_ocr::outputModelId(document_ocr::outputModelForPage(*pageData))
                                         : QStringLiteral("tesseract");
    if (pageData
        && document_ocr::modelAttemptStatus(*pageData, outputModel) == document_ocr::OcrAttemptStatus::Failed) {
      statuses.record(FilterStatusCollector::Stage::DocumentOcr, page.id(), FilterStatusCollector::Level::Error,
                      filterStatusText("Document OCR failed."));
    } else if (!pageData || !document_ocr::hasCurrentOutputText(*pageData) || !pageData->confirmed) {
      statuses.record(FilterStatusCollector::Stage::DocumentOcr, page.id(), FilterStatusCollector::Level::Attention,
                      filterStatusText("Current OCR text is missing or unconfirmed."));
    } else {
      statuses.record(FilterStatusCollector::Stage::DocumentOcr, page.id(), FilterStatusCollector::Level::Ready);
    }
  }

  filterList->setFilterStatuses(statuses.summaries());
}

void MainWindow::savePageNumberRegions(const std::set<PageId>& requestedPages, const bool clearOutputDirectory) {
  const QString title = tr("Save page-number regions");
  if (m_waitingForCancelledTasks || isBatchProcessingInProgress() || !isProjectLoaded()) {
    QMessageBox::warning(this, title, tr("Page processing is already in progress."));
    return;
  }
  if (requestedPages.empty()) {
    QMessageBox::warning(this, title, tr("No pages were selected."));
    return;
  }
  if (m_outFileNameGen.outDir().empty()) {
    QMessageBox::warning(this, title, tr("The project has no output directory configured."));
    return;
  }

  std::vector<PageInfo> pagesToSave;
  std::set<PageId> foundPages;
  const PageSequence sequence(m_thumbSequence->toPageSequence());
  for (const PageInfo& page : sequence) {
    if (requestedPages.find(page.id()) != requestedPages.end()) {
      pagesToSave.push_back(page);
      foundPages.insert(page.id());
    }
  }
  if (foundPages.size() != requestedPages.size()) {
    QMessageBox::warning(this, title, tr("One or more selected pages are no longer in the project."));
    return;
  }

  const QString outputDirectory = QDir(core::toQString(m_outFileNameGen.outDir())).filePath(QStringLiteral("num_reg"));
  const QFileInfo outputDirectoryInfo(outputDirectory);
  if (outputDirectoryInfo.isSymLink()) {
    QMessageBox::warning(this, title, tr("The output directory must not be a symbolic link:\n%1").arg(outputDirectory));
    return;
  }
  if (!QDir().mkpath(outputDirectory)) {
    QMessageBox::warning(this, title, tr("Could not create output directory:\n%1").arg(outputDirectory));
    return;
  }

  if (clearOutputDirectory) {
    const QDir directory(outputDirectory);
    const QFileInfoList entries
        = directory.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const QFileInfo& entry : entries) {
      const QString path = entry.absoluteFilePath();
      const bool removed = entry.isSymLink() ? QFile::remove(path)
                           : entry.isDir()   ? QDir(path).removeRecursively()
                                             : QFile::remove(path);
      if (!removed) {
        QMessageBox::warning(this, title, tr("Could not remove previous region image:\n%1").arg(path));
        return;
      }
    }
  }

  m_batchFailures.clear();
  m_batchSkippedPages.clear();
  cancelPageNumberRecognitionQueue();
  m_interactiveQueue->cancelAndClear();
  m_batchQueue = std::make_unique<ProcessingTaskQueue>();
  m_pageNumberRegionExportInProgress = true;
  m_pageNumberRegionExportCount = pagesToSave.size();
  m_pageNumberRegionOutputDirectory = outputDirectory;
  updateProjectActions();
  for (const PageInfo& page : pagesToSave) {
    for (int i = 0; i < m_stages->count(); i++) {
      m_stages->filterAt(i)->loadDefaultSettings(page);
    }
    const QString baseName = QFileInfo(m_outFileNameGen.fileNameFor(page.id())).completeBaseName();
    const QString outputPath = QDir(outputDirectory).filePath(baseName + QStringLiteral("_pg.png"));
    m_batchQueue->addProcessingTask(
        page, createCompositeTask(page, m_stages->pageNumberFilterIdx(), /*batch=*/true, /*debug=*/false, outputPath));
  }

  focusButton->setChecked(true);
  removeFilterOptionsWidget();
  filterList->setBatchProcessingInProgress(true);
  filterList->setEnabled(false);

  BackgroundTaskPtr task(m_batchQueue->takeForProcessing());
  if (task) {
    do {
      m_workerThreadPool->submitTask(task);
      if (!m_workerThreadPool->hasSpareCapacity()) {
        break;
      }
    } while ((task = m_batchQueue->takeForProcessing()));
  } else {
    m_batchFailures.append(tr("No page-number region export task was queued."));
    stopBatchProcessing();
    return;
  }

  const PageInfo selectedPage(m_batchQueue->selectedPage());
  if (!selectedPage.isNull()) {
    m_thumbSequence->setSelection(selectedPage.id());
  }
  QMainWindow::statusBar()->showMessage(tr("Saving %1 page-number region image(s)...").arg(pagesToSave.size()));
  updateMainArea();
}

void MainWindow::requestPageNumberRecognition(const PageId& pageId) {
  if (!isProjectLoaded() || isBatchProcessingInProgress() || pageId.isNull()) {
    return;
  }
  const page_number::PageResult result = m_stages->pageNumberFilter()->settings()->pageResult(pageId);
  if (result.confirmedNumber) {
    QMainWindow::statusBar()->showMessage(tr("Page number is confirmed; OCR was skipped."), 5000);
    return;
  }
  if (result.confirmedNoNumber) {
    QMainWindow::statusBar()->showMessage(tr("Page is marked as having no number; OCR was skipped."), 5000);
    return;
  }
  if (m_pageNumberRecognitionPages.find(pageId) != m_pageNumberRecognitionPages.end()) {
    QMainWindow::statusBar()->showMessage(tr("Page number recognition is already queued or running."), 1000);
    return;
  }

  PageInfo requestedPage;
  for (const PageInfo& page : m_pages->toPageSequence(PAGE_VIEW)) {
    if (page.id() == pageId) {
      requestedPage = page;
      break;
    }
  }
  if (requestedPage.isNull()) {
    QMainWindow::statusBar()->showMessage(tr("The requested page is no longer in the project."), 10000);
    return;
  }

  m_pageNumberRecognitionPages.insert(pageId);
  m_pageNumberRecognitionQueue->addProcessingTask(
      requestedPage,
      createCompositeTask(requestedPage, m_stages->pageNumberFilterIdx(), /*batch=*/false, /*debug=*/false, {},
                          /*forcePageNumberRecognition=*/true));
  QMainWindow::statusBar()->showMessage(tr("Page number recognition queued."), 1000);
  feedPageNumberRecognitionQueue();
}

void MainWindow::feedPageNumberRecognitionQueue() {
  if (m_activePageNumberRecognitionTask) {
    return;
  }

  m_activePageNumberRecognitionTask = m_pageNumberRecognitionQueue->takeForProcessing();
  if (m_activePageNumberRecognitionTask) {
    m_pageNumberRecognitionWorkerPool->submitTask(m_activePageNumberRecognitionTask);
  }
}

void MainWindow::updatePageNumberRecognitionControls() {
  auto* optionsWidget = qobject_cast<page_number::OptionsWidget*>(m_optionsWidget);
  if (optionsWidget) {
    optionsWidget->setManualRecognitionActive(!m_pageNumberRecognitionPages.empty() && !isBatchProcessingInProgress());
  }
}

void MainWindow::cancelPageNumberRecognitionQueue() {
  m_pageNumberRecognitionQueue->cancelAndClear();
  m_activePageNumberRecognitionTask.reset();
  m_pageNumberRecognitionPages.clear();
  updatePageNumberRecognitionControls();
}

void MainWindow::showDocumentOcrRecognitionDialog() {
  showDocumentOcrRecognitionDialogFor(document_ocr::OutputModel::Tesseract);
}

void MainWindow::showDocumentOcrDoctrRecognitionDialog() {
  showDocumentOcrRecognitionDialogFor(document_ocr::OutputModel::DocTR);
}

void MainWindow::showDocumentOcrPeroRecognitionDialog() {
  showDocumentOcrRecognitionDialogFor(document_ocr::OutputModel::Pero);
}

void MainWindow::showDocumentOcrChandraRecognitionDialog() {
  if (!isProjectLoaded() || isBatchProcessingInProgress() || !m_documentOcrRecognitionPages.empty()) {
    return;
  }
  const PageInfo currentPage(m_thumbSequence->selectionLeader());
  if (currentPage.isNull()) {
    return;
  }
  const PageSelectionAccessor selection(newPageSelectionAccessor());
  document_ocr::ApplyDialog dialog(this, currentPage.id(), selection, document_ocr::ApplyDialog::Purpose::Recognition,
                                   false, {}, document_ocr::ApplyDialog::RecognitionMethod::Chandra);
  if (dialog.exec() == QDialog::Accepted) {
    requestDocumentOcrRecognition(dialog.selectedPages(), document_ocr::OutputModel::Tesseract,
                                  dialog.skipExistingOcrResults(), true);
  }
}

void MainWindow::recognizeDocumentOcrChandraPage() {
  if (!isProjectLoaded() || !m_thumbSequence) {
    return;
  }
  const PageInfo currentPage(m_thumbSequence->selectionLeader());
  if (!currentPage.isNull()) {
    requestDocumentOcrRecognition({currentPage.id()}, document_ocr::OutputModel::Tesseract, false, true);
  }
}

void MainWindow::cancelDocumentOcrRecognition() {
  const auto filter = m_stages->documentOcrFilter();
  if (filter->interactiveRecognitionActive()) {
    filter->finishInteractiveRecognition();
    m_interactiveQueue->cancelAndClear();
    reloadRequested();
    return;
  }
  if (m_documentOcrRasterExportInProgress || m_documentOcrRecognitionPages.empty()
      || m_documentOcrRecognitionCancelled) {
    return;
  }
  m_documentOcrRecognitionCancelled = true;
  for (const PageInfo& page : m_documentOcrPendingPages) {
    m_documentOcrRecognitionPages.erase(page.id());
  }
  m_documentOcrPendingPages.clear();
  if (m_activeDocumentOcrRecognitionTask) {
    m_activeDocumentOcrRecognitionTask->cancel();
  }
  updateDocumentOcrRecognitionControls();
}

void MainWindow::showDocumentOcrRecognitionDialogFor(const document_ocr::OutputModel model) {
  if (!isProjectLoaded() || isBatchProcessingInProgress() || !m_documentOcrRecognitionPages.empty()) {
    return;
  }
  const PageInfo currentPage(m_thumbSequence->selectionLeader());
  if (currentPage.isNull()) {
    return;
  }
  const PageSelectionAccessor selection(newPageSelectionAccessor());
  document_ocr::ApplyDialog dialog(
      this, currentPage.id(), selection, document_ocr::ApplyDialog::Purpose::Recognition, false, {},
      model == document_ocr::OutputModel::DocTR  ? document_ocr::ApplyDialog::RecognitionMethod::DocTR
      : model == document_ocr::OutputModel::Pero ? document_ocr::ApplyDialog::RecognitionMethod::Pero
                                                 : document_ocr::ApplyDialog::RecognitionMethod::Tesseract);
  if (dialog.exec() == QDialog::Accepted) {
    requestDocumentOcrRecognition(dialog.selectedPages(), model, dialog.skipExistingOcrResults());
  }
}

void MainWindow::showDocumentOcrApplyDialog() {
  if (!isProjectLoaded() || isBatchProcessingInProgress() || !m_documentOcrRecognitionPages.empty()) {
    return;
  }
  const PageInfo currentPage(m_thumbSequence->selectionLeader());
  if (currentPage.isNull()) {
    return;
  }
  const auto filter = m_stages->documentOcrFilter();
  const auto page = filter->pageData(currentPage.id());
  if (!page) {
    return;
  }
  const document_ocr::OutputModel outputModel = document_ocr::outputModelForPage(*page);
  const PageSelectionAccessor selection(newPageSelectionAccessor());
  document_ocr::ApplyDialog dialog(this, currentPage.id(), selection,
                                   document_ocr::ApplyDialog::Purpose::ApplyParameters, page->confirmed, {},
                                   document_ocr::ApplyDialog::RecognitionMethod::Tesseract, outputModel);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  const std::set<PageId> pages = dialog.selectedPages();
  const bool applyOutputModel = dialog.shouldApplyOutputModel();
  const bool applyConfirmation = dialog.shouldApplyConfirmation();
  document_ocr::Filter::ConfirmationUpdate confirmationUpdate;
  document_ocr::Filter::OutputModelUpdate outputModelUpdate;
  const auto applyConfirmationState
      = [&] { confirmationUpdate = filter->setConfirmedPages(pages, dialog.confirmationValue()); };
  const auto applyOutputModelSelection
      = [&] { outputModelUpdate = filter->setOutputModelPages(pages, dialog.outputModel()); };
  if (applyConfirmation && !dialog.confirmationValue()) {
    applyConfirmationState();
  }
  if (applyOutputModel) {
    applyOutputModelSelection();
  }
  if (applyConfirmation && dialog.confirmationValue()) {
    applyConfirmationState();
  }

  const bool changed = confirmationUpdate.changed || outputModelUpdate.changed;
  if (changed) {
    scheduleFilterStatusRefresh();
  }
  if (changed && pages.find(currentPage.id()) != pages.end()) {
    emit filter->optionsWidget()->reloadRequested();
  }
  QStringList warnings;
  if (outputModelUpdate.skippedConfirmed > 0) {
    warnings.append(tr("%1 confirmed page(s) were left unchanged.")
                        .arg(static_cast<qulonglong>(outputModelUpdate.skippedConfirmed)));
  }
  if (outputModelUpdate.pagesWithoutSelectedResult > 0) {
    const QString modelName = document_ocr::outputModelName(dialog.outputModel());
    warnings.append(
        tr("%1 page(s) have no current %2 result. Their PDF text layer will remain empty until that OCR engine runs.")
            .arg(static_cast<qulonglong>(outputModelUpdate.pagesWithoutSelectedResult))
            .arg(modelName));
  }
  if (confirmationUpdate.skippedWithoutCurrentOcr > 0) {
    warnings.append(tr("%1 page(s) were left unconfirmed because they have no current OCR text. Run OCR first.")
                        .arg(static_cast<qulonglong>(confirmationUpdate.skippedWithoutCurrentOcr)));
  }
  if (!warnings.isEmpty()) {
    QMessageBox::warning(this, tr("Apply OCR settings"), warnings.join(QStringLiteral("\n\n")));
  }
}

void MainWindow::setDocumentOcrOutputModel(const document_ocr::OutputModel model) {
  if (!isProjectLoaded() || isBatchProcessingInProgress() || !m_documentOcrRecognitionPages.empty()) {
    return;
  }
  const PageInfo currentPage(m_thumbSequence->selectionLeader());
  if (currentPage.isNull()) {
    return;
  }
  const auto filter = m_stages->documentOcrFilter();
  const auto update = filter->setOutputModelPages({currentPage.id()}, model);
  if (update.changed) {
    scheduleFilterStatusRefresh();
    emit filter->optionsWidget()->reloadRequested();
  } else if (update.skippedConfirmed > 0) {
    emit filter->optionsWidget()->reloadRequested();
  }
}

void MainWindow::showDocumentOcrRasterExportDialog() {
  if (!isProjectLoaded() || isBatchProcessingInProgress() || !m_documentOcrRecognitionPages.empty()) {
    return;
  }
  const PageInfo currentPage(m_thumbSequence->selectionLeader());
  if (currentPage.isNull()) {
    return;
  }
  const PageSelectionAccessor selection(newPageSelectionAccessor());
  const QString outputDirectory
      = QDir(core::toQString(m_outFileNameGen.outDir())).filePath(QStringLiteral("ocr_input"));
  document_ocr::ApplyDialog dialog(this, currentPage.id(), selection, document_ocr::ApplyDialog::Purpose::RasterExport,
                                   false, documentOcrRasterExportDisplayPath(outputDirectory));
  if (dialog.exec() == QDialog::Accepted) {
    requestDocumentOcrRasterExport(dialog.selectedPages(), dialog.clearExistingRasterPngs());
  }
}

QString MainWindow::documentOcrRasterExportDisplayPath(const QString& outputDirectory) const {
  const QString projectDirectory = projectDirectoryPath();
  if (projectDirectory.isEmpty()) {
    return QDir::toNativeSeparators(outputDirectory);
  }
  return QDir::toNativeSeparators(QDir(projectDirectory).relativeFilePath(outputDirectory));
}

QString MainWindow::projectDirectoryPath() const {
  if (!m_projectFile.empty()) {
    return QFileInfo(core::toQString(m_projectFile)).absolutePath();
  } else if (!m_initialDirectory.empty() && QDir(core::toQString(m_initialDirectory)).exists()) {
    return QDir(core::toQString(m_initialDirectory)).absolutePath();
  }
  return QFileInfo(core::toQString(m_outFileNameGen.outDir())).absolutePath();
}

void MainWindow::requestDocumentOcrRecognition(const std::set<PageId>& requestedPages,
                                               const document_ocr::OutputModel model,
                                               const bool skipExistingResults,
                                               const bool chandra) {
  if (!isProjectLoaded() || isBatchProcessingInProgress() || requestedPages.empty()
      || !m_documentOcrRecognitionPages.empty()) {
    return;
  }

  m_documentOcrRasterExportInProgress = false;
  m_documentOcrRecognitionModel = model;
  m_documentOcrChandraRecognition = chandra;
  m_documentOcrRecognitionCancelled = false;
  m_documentOcrChandraFullProject = false;
  m_documentOcrChandraCompletedPages.clear();
  m_documentOcrChandraFailures.clear();
  m_documentOcrChandraLastCompletion.clear();
  m_documentOcrSkipExistingResults = skipExistingResults;
  m_documentOcrRecognitionSkipped = 0;
  m_documentOcrRecognitionFailed = 0;
  m_documentOcrRecognitionCompleted = 0;
  const auto filter = m_stages->documentOcrFilter();
  const PageSequence sequence(newPageSelectionAccessor().allPages());
  int requestedCount = 0;
  int projectCount = 0;
  for (const PageInfo& page : sequence) {
    ++projectCount;
    if (requestedPages.find(page.id()) == requestedPages.end()) {
      continue;
    }
    ++requestedCount;
    if (filter->pageConfirmed(page.id())) {
      if (model != document_ocr::OutputModel::Tesseract || chandra) {
        ++m_documentOcrRecognitionSkipped;
        ++m_documentOcrRecognitionCompleted;
      }
      continue;
    }
    m_documentOcrRecognitionPages.insert(page.id());
    m_documentOcrPendingPages.push_back(page);
  }
  m_documentOcrChandraFullProject = chandra && requestedCount == projectCount && m_documentOcrRecognitionSkipped == 0;

  m_documentOcrRecognitionTotal = model != document_ocr::OutputModel::Tesseract || chandra
                                      ? requestedCount
                                      : static_cast<int>(m_documentOcrRecognitionPages.size());
  if (m_documentOcrRecognitionPages.empty()) {
    if (model != document_ocr::OutputModel::Tesseract || chandra) {
      updateDocumentOcrRecognitionControls();
    } else {
      QMainWindow::statusBar()->showMessage(tr("No pages to recognize; confirmed pages are skipped."), 5000);
    }
    return;
  }

  updateDocumentOcrRecognitionControls();
  feedDocumentOcrRecognitionQueue();
}

void MainWindow::requestDocumentOcrRasterExport(const std::set<PageId>& requestedPages, const bool clearExistingPngs) {
  if (!isProjectLoaded() || isBatchProcessingInProgress() || requestedPages.empty()
      || !m_documentOcrRecognitionPages.empty()) {
    return;
  }

  const QString outputDirectory
      = QDir(core::toQString(m_outFileNameGen.outDir())).filePath(QStringLiteral("ocr_input"));
  const QFileInfo outputDirectoryInfo(outputDirectory);
  if (outputDirectoryInfo.isSymLink() || !QDir().mkpath(outputDirectory)) {
    QMessageBox::warning(this, tr("OCR Input Export Failed"),
                         tr("Could not create a safe OCR export directory:\n%1").arg(outputDirectory));
    return;
  }
  if (clearExistingPngs) {
    const QDir directory(outputDirectory);
    const QFileInfoList entries
        = directory.entryInfoList(QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const QFileInfo& entry : entries) {
      if (entry.suffix().compare(QStringLiteral("png"), Qt::CaseInsensitive) != 0) {
        continue;
      }
      if (!QFile::remove(entry.absoluteFilePath())) {
        QMessageBox::warning(this, tr("OCR Input Export Failed"),
                             tr("Could not remove an existing OCR PNG:\n%1").arg(entry.absoluteFilePath()));
        return;
      }
    }
  }

  m_documentOcrRecognitionModel = document_ocr::OutputModel::Tesseract;
  m_documentOcrChandraRecognition = false;
  m_documentOcrRecognitionCancelled = false;
  m_documentOcrChandraFullProject = false;
  m_documentOcrChandraCompletedPages.clear();
  m_documentOcrChandraFailures.clear();
  m_documentOcrChandraLastCompletion.clear();
  m_documentOcrRecognitionSkipped = 0;
  m_documentOcrRecognitionFailed = 0;
  m_documentOcrRasterExportInProgress = true;
  m_documentOcrRasterExportCancelled = false;
  m_documentOcrRasterExportDirectory = outputDirectory;
  m_documentOcrRasterExportFailures.clear();
  m_documentOcrPendingPages.clear();
  const PageSequence sequence(newPageSelectionAccessor().allPages());
  for (const PageInfo& page : sequence) {
    if (requestedPages.find(page.id()) == requestedPages.end()) {
      continue;
    }
    m_documentOcrRecognitionPages.insert(page.id());
    m_documentOcrPendingPages.push_back(page);
  }
  if (m_documentOcrRecognitionPages.empty()) {
    m_documentOcrRasterExportInProgress = false;
    QMainWindow::statusBar()->showMessage(tr("There are no pages to export."), 5000);
    return;
  }

  m_documentOcrRecognitionTotal = static_cast<int>(m_documentOcrRecognitionPages.size());
  m_documentOcrRecognitionCompleted = 0;
  m_documentOcrRasterExportPngSizes.clear();
  m_documentOcrRasterExportDiskBytes = 0;
  m_documentOcrRasterExportDiskScanComplete = clearExistingPngs;
  m_documentOcrRasterExportSizeIterator.reset();
  if (!clearExistingPngs) {
    m_documentOcrRasterExportSizeIterator = std::make_unique<QDirIterator>(
        outputDirectory, QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
  }

  auto* dialog = new QDialog(this);
  dialog->setObjectName(QStringLiteral("documentOcrRasterExportProgressDialog"));
  dialog->setWindowTitle(tr("Export OCR Input PNGs"));
  dialog->setWindowModality(Qt::WindowModal);
  dialog->setWindowFlag(Qt::WindowCloseButtonHint, false);
  auto* layout = new QVBoxLayout(dialog);
  m_documentOcrRasterExportProgressLabel = new QLabel(dialog);
  m_documentOcrRasterExportProgressLabel->setObjectName(QStringLiteral("documentOcrRasterExportProgressLabel"));
  m_documentOcrRasterExportProgressLabel->setWordWrap(true);
  m_documentOcrRasterExportProgressLabel->setToolTip(tr("Current export or disk-size scan progress."));
  layout->addWidget(m_documentOcrRasterExportProgressLabel);
  m_documentOcrRasterExportOutputPathLabel
      = new QLabel(tr("Output folder: %1").arg(documentOcrRasterExportDisplayPath(outputDirectory)), dialog);
  m_documentOcrRasterExportOutputPathLabel->setObjectName(QStringLiteral("documentOcrRasterExportOutputPath"));
  m_documentOcrRasterExportOutputPathLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
  m_documentOcrRasterExportOutputPathLabel->setWordWrap(true);
  m_documentOcrRasterExportOutputPathLabel->setToolTip(tr("Folder where the OCR input PNG images are saved."));
  layout->addWidget(m_documentOcrRasterExportOutputPathLabel);
  m_documentOcrRasterExportDiskUsageLabel = new QLabel(dialog);
  m_documentOcrRasterExportDiskUsageLabel->setObjectName(QStringLiteral("documentOcrRasterExportDiskUsage"));
  m_documentOcrRasterExportDiskUsageLabel->setToolTip(
      tr("Total size on disk of the PNG files in the OCR export folder."));
  layout->addWidget(m_documentOcrRasterExportDiskUsageLabel);
  m_documentOcrRasterExportProgressBar = new QProgressBar(dialog);
  m_documentOcrRasterExportProgressBar->setObjectName(QStringLiteral("documentOcrRasterExportProgressBar"));
  m_documentOcrRasterExportProgressBar->setRange(0, m_documentOcrRecognitionTotal);
  m_documentOcrRasterExportProgressBar->setToolTip(tr("Progress through the selected pages."));
  layout->addWidget(m_documentOcrRasterExportProgressBar);
  auto* buttonLayout = new QHBoxLayout;
  buttonLayout->addStretch();
  m_documentOcrRasterExportCancelButton = new QPushButton(tr("Cancel"), dialog);
  m_documentOcrRasterExportCancelButton->setObjectName(QStringLiteral("documentOcrRasterExportCancel"));
  m_documentOcrRasterExportCancelButton->setToolTip(tr("Cancel this export. Completed PNG files are kept."));
  buttonLayout->addWidget(m_documentOcrRasterExportCancelButton);
  layout->addLayout(buttonLayout);
  dialog->setMinimumWidth(420);
  m_documentOcrRasterExportDialog = dialog;
  connect(m_documentOcrRasterExportCancelButton, &QPushButton::clicked, this,
          &MainWindow::cancelDocumentOcrRasterExport);
  connect(dialog, &QDialog::rejected, this, [this] {
    if (m_documentOcrRasterExportInProgress && m_documentOcrRasterExportDialog) {
      cancelDocumentOcrRasterExport();
      m_documentOcrRasterExportDialog->show();
    }
  });
  dialog->show();
  updateDocumentOcrRasterExportDiskUsage();
  updateDocumentOcrRecognitionControls();
  if (m_documentOcrRasterExportSizeIterator) {
    QTimer::singleShot(0, this, &MainWindow::scanDocumentOcrRasterExportDiskUsage);
  } else {
    feedDocumentOcrRecognitionQueue();
  }
}

void MainWindow::cancelDocumentOcrRasterExport() {
  if (!m_documentOcrRasterExportInProgress || m_documentOcrRasterExportCancelled) {
    return;
  }

  m_documentOcrRasterExportCancelled = true;
  for (const PageInfo& page : m_documentOcrPendingPages) {
    m_documentOcrRecognitionPages.erase(page.id());
  }
  m_documentOcrPendingPages.clear();
  if (m_activeDocumentOcrRecognitionTask) {
    m_activeDocumentOcrRecognitionTask->cancel();
  }
  if (m_documentOcrRasterExportProgressLabel) {
    m_documentOcrRasterExportProgressLabel->setText(tr("Cancelling OCR input export…"));
  }
  if (m_documentOcrRasterExportCancelButton) {
    m_documentOcrRasterExportCancelButton->setText(tr("Cancelling…"));
    m_documentOcrRasterExportCancelButton->setEnabled(false);
  }
  if (!m_activeDocumentOcrRecognitionTask) {
    finishDocumentOcrRasterExport(true);
  }
}

void MainWindow::closeDocumentOcrRasterExportDialog() {
  if (!m_documentOcrRasterExportDialog) {
    return;
  }
  QDialog* dialog = m_documentOcrRasterExportDialog;
  m_documentOcrRasterExportDialog = nullptr;
  m_documentOcrRasterExportProgressLabel = nullptr;
  m_documentOcrRasterExportProgressBar = nullptr;
  m_documentOcrRasterExportCancelButton = nullptr;
  m_documentOcrRasterExportOutputPathLabel = nullptr;
  m_documentOcrRasterExportDiskUsageLabel = nullptr;
  m_documentOcrRasterExportSizeIterator.reset();
  m_documentOcrRasterExportPngSizes.clear();
  m_documentOcrRasterExportDiskBytes = 0;
  m_documentOcrRasterExportDiskScanComplete = false;
  m_documentOcrRasterExportDiskSizeReadError = false;
  dialog->accept();
  dialog->deleteLater();
}

void MainWindow::updateDocumentOcrRasterExportProgress() {
  if (!m_documentOcrRasterExportDialog || !m_documentOcrRasterExportProgressLabel
      || !m_documentOcrRasterExportProgressBar) {
    return;
  }
  const int total = m_documentOcrRecognitionTotal;
  const int completed = m_documentOcrRecognitionCompleted;
  if (m_documentOcrRasterExportCancelled) {
    m_documentOcrRasterExportProgressLabel->setText(tr("Cancelling OCR input export…"));
    return;
  }
  if (m_documentOcrRasterExportSizeIterator) {
    m_documentOcrRasterExportProgressLabel->setText(tr("Reading existing PNG file sizes…"));
    m_documentOcrRasterExportProgressBar->setRange(0, 0);
    return;
  }
  const QString pageProgress = completed < total
                                   ? tr("Exporting OCR input image %1 of %2…").arg(completed + 1).arg(total)
                                   : tr("Finishing OCR input export…");
  m_documentOcrRasterExportProgressLabel->setText(pageProgress);
  m_documentOcrRasterExportProgressBar->setRange(0, total);
  m_documentOcrRasterExportProgressBar->setValue(completed);
}

void MainWindow::scanDocumentOcrRasterExportDiskUsage() {
  if (!m_documentOcrRasterExportInProgress || m_documentOcrRasterExportCancelled
      || !m_documentOcrRasterExportSizeIterator) {
    return;
  }

  constexpr int filesPerUpdate = 64;
  int processed = 0;
  while (processed < filesPerUpdate && m_documentOcrRasterExportSizeIterator->hasNext()) {
    m_documentOcrRasterExportSizeIterator->next();
    recordDocumentOcrRasterExportPng(m_documentOcrRasterExportSizeIterator->fileInfo().absoluteFilePath());
    ++processed;
  }
  updateDocumentOcrRasterExportDiskUsage();
  if (m_documentOcrRasterExportSizeIterator->hasNext()) {
    QTimer::singleShot(0, this, &MainWindow::scanDocumentOcrRasterExportDiskUsage);
    return;
  }

  m_documentOcrRasterExportSizeIterator.reset();
  m_documentOcrRasterExportDiskScanComplete = true;
  updateDocumentOcrRasterExportDiskUsage();
  updateDocumentOcrRecognitionControls();
  feedDocumentOcrRecognitionQueue();
}

void MainWindow::recordDocumentOcrRasterExportPng(const QString& path) {
  const QFileInfo fileInfo(path);
  if (!fileInfo.isFile() || fileInfo.isSymLink()
      || fileInfo.suffix().compare(QStringLiteral("png"), Qt::CaseInsensitive) != 0) {
    return;
  }
  const qint64 size = fileInfo.size();
  if (size < 0) {
    m_documentOcrRasterExportDiskSizeReadError = true;
    qWarning("Could not read the size of OCR PNG: %s", qPrintable(path));
    return;
  }

  const QString fileName = fileInfo.fileName();
  const qint64 previousSize = m_documentOcrRasterExportPngSizes.value(fileName, 0);
  m_documentOcrRasterExportPngSizes.insert(fileName, size);
  m_documentOcrRasterExportDiskBytes += size - previousSize;
}

void MainWindow::updateDocumentOcrRasterExportDiskUsage() {
  if (!m_documentOcrRasterExportDiskUsageLabel) {
    return;
  }
  const QString status = m_documentOcrRasterExportSizeIterator       ? tr("Reading PNG files")
                         : m_documentOcrRasterExportDiskScanComplete ? tr("PNG data on disk")
                                                                     : tr("PNG data");
  QString text = tr("%1: %2 file(s), %3")
                     .arg(status)
                     .arg(m_documentOcrRasterExportPngSizes.size())
                     .arg(QLocale().formattedDataSize(m_documentOcrRasterExportDiskBytes));
  if (m_documentOcrRasterExportDiskSizeReadError) {
    text.append(tr(" (some file sizes could not be read)"));
  }
  m_documentOcrRasterExportDiskUsageLabel->setText(text);
}

void MainWindow::finishDocumentOcrRasterExport(bool cancelled) {
  if (!m_documentOcrRasterExportInProgress) {
    return;
  }

  const QString displayDirectory = documentOcrRasterExportDisplayPath(m_documentOcrRasterExportDirectory);
  const QString failures = m_documentOcrRasterExportFailures.join(QLatin1Char('\n'));
  const int total = m_documentOcrRecognitionTotal;
  const int exported = total - m_documentOcrRasterExportFailures.size();
  QString diskUsage = tr("%1 PNG file(s), %2")
                          .arg(m_documentOcrRasterExportPngSizes.size())
                          .arg(QLocale().formattedDataSize(m_documentOcrRasterExportDiskBytes));
  if (!m_documentOcrRasterExportDiskScanComplete) {
    diskUsage.prepend(tr("Disk-size scan incomplete: "));
  }
  if (m_documentOcrRasterExportDiskSizeReadError) {
    diskUsage.append(tr(" (some file sizes could not be read)"));
  }

  m_documentOcrRasterExportInProgress = false;
  m_documentOcrRasterExportCancelled = false;
  m_documentOcrRasterExportFailures.clear();
  m_documentOcrRecognitionTotal = 0;
  m_documentOcrRecognitionCompleted = 0;
  m_documentOcrRecognitionModel = document_ocr::OutputModel::Tesseract;
  m_documentOcrRecognitionSkipped = 0;
  m_documentOcrRecognitionFailed = 0;
  m_documentOcrPendingPages.clear();
  m_documentOcrRecognitionPages.clear();
  closeDocumentOcrRasterExportDialog();
  updateDocumentOcrRecognitionControls();

  if (cancelled) {
    QMainWindow::statusBar()->showMessage(
        tr("OCR input export cancelled. Completed images remain in %1. %2").arg(displayDirectory, diskUsage), 10000);
  } else if (failures.isEmpty()) {
    QMessageBox::information(
        this, tr("OCR Input Export Complete"),
        tr("Exported %1 OCR input image(s) to %2.\n%3").arg(exported).arg(displayDirectory, diskUsage));
  } else {
    QMessageBox messageBox(
        QMessageBox::Warning, tr("OCR Input Export Incomplete"),
        tr("Exported %1 of %2 OCR input image(s) to %3.\n%4").arg(exported).arg(total).arg(displayDirectory, diskUsage),
        QMessageBox::Ok, this);
    messageBox.setDetailedText(failures);
    messageBox.exec();
  }
}

void MainWindow::feedDocumentOcrRecognitionQueue() {
  if (m_activeDocumentOcrRecognitionTask) {
    return;
  }

  const auto filter = m_stages->documentOcrFilter();
  while (!m_documentOcrPendingPages.empty()) {
    const PageInfo page = m_documentOcrPendingPages.front();
    m_documentOcrPendingPages.pop_front();
    if (!m_documentOcrRasterExportInProgress && filter->pageConfirmed(page.id())) {
      ++m_documentOcrRecognitionSkipped;
      if (m_documentOcrChandraRecognition) {
        m_documentOcrChandraFullProject = false;
      }
      m_documentOcrRecognitionPages.erase(page.id());
      ++m_documentOcrRecognitionCompleted;
      updateDocumentOcrRecognitionControls();
      continue;
    }

    QString rasterOutputPath;
    if (m_documentOcrRasterExportInProgress) {
      const QFileInfo processedPage(core::toQString(m_outFileNameGen.filePathFor(page.id())));
      rasterOutputPath = QDir(m_documentOcrRasterExportDirectory)
                             .filePath(processedPage.completeBaseName() + QStringLiteral(".png"));
    }
    const bool rasterExport = m_documentOcrRasterExportInProgress;
    const bool skipExistingResults = !rasterExport && m_documentOcrSkipExistingResults;
    const std::optional<document_ocr::OutputModel> forcedModel
        = rasterExport || m_documentOcrChandraRecognition
              ? std::nullopt
              : std::optional<document_ocr::OutputModel>(m_documentOcrRecognitionModel);
    QStringList chandraMergePages;
    if (m_documentOcrChandraRecognition && m_documentOcrPendingPages.empty() && !m_documentOcrRecognitionCancelled
        && m_documentOcrRecognitionFailed == 0) {
      chandraMergePages = m_documentOcrChandraCompletedPages;
      chandraMergePages.append(QFileInfo(core::toQString(m_outFileNameGen.filePathFor(page.id()))).completeBaseName());
    }
    m_documentOcrRecognitionQueue->addProcessingTask(
        page, createCompositeTask(page, m_stages->documentOcrFilterIdx(), /*batch=*/false, /*debug=*/false, {},
                                  /*forcePageNumberRecognition=*/false, std::move(rasterOutputPath), forcedModel,
                                  skipExistingResults, m_documentOcrChandraRecognition, std::move(chandraMergePages),
                                  m_documentOcrChandraFullProject));
    m_activeDocumentOcrRecognitionTask = m_documentOcrRecognitionQueue->takeForProcessing();
    break;
  }
  if (m_activeDocumentOcrRecognitionTask) {
    m_documentOcrRecognitionWorkerPool->submitTask(m_activeDocumentOcrRecognitionTask);
  } else {
    updateDocumentOcrRecognitionControls();
    if (m_documentOcrChandraRecognition && !m_documentOcrChandraFailures.isEmpty()) {
      auto* warning = new QMessageBox(QMessageBox::Warning, tr("Chandra OCR incomplete"),
                                      tr("Chandra failed on %1 page(s). Completed page results were kept; "
                                         "the combined Markdown may not have been updated.")
                                          .arg(m_documentOcrChandraFailures.size()),
                                      QMessageBox::Ok, this);
      warning->setAttribute(Qt::WA_DeleteOnClose);
      warning->setDetailedText(m_documentOcrChandraFailures.join(QLatin1Char('\n')));
      m_documentOcrChandraFailures.clear();
      warning->open();
    }
  }
}

void MainWindow::updateDocumentOcrRecognitionControls() {
  if (!m_stages) {
    return;
  }
  auto* options = m_stages->documentOcrFilter()->optionsWidget();
  const bool active = !m_documentOcrRecognitionPages.empty();
  options->setRecognitionActive(active);
  const QString modelName = m_documentOcrChandraRecognition
                                ? QStringLiteral("Chandra")
                                : document_ocr::outputModelName(m_documentOcrRecognitionModel);
  options->setRecognitionCancelable(
      active && !m_documentOcrRasterExportInProgress && !m_documentOcrRecognitionCancelled, modelName);
  updateDocumentOcrRasterExportProgress();
  if (m_curFilter == m_stages->documentOcrFilterIdx()) {
    if (auto* editor = qobject_cast<document_ocr::Editor*>(m_imageFrameLayout->currentWidget())) {
      editor->setEnabled(!active);
    }
  }
  if (m_documentOcrRecognitionTotal <= 0) {
    if (!active) {
      options->clearProgress();
    }
    return;
  }
  QString progress
      = m_documentOcrRecognitionCancelled
            ? active
                  ? m_documentOcrChandraRecognition || m_documentOcrRecognitionModel == document_ocr::OutputModel::DocTR
                        ? tr("Cancelling %1; the server may finish the current request.").arg(modelName)
                        : tr("Cancelling %1…").arg(modelName)
                  : tr("%1 cancelled. Completed results were kept.").arg(modelName)
        : m_documentOcrRasterExportInProgress
            ? active ? tr("Exported %1 of %2 OCR input images.")
                           .arg(m_documentOcrRecognitionCompleted)
                           .arg(m_documentOcrRecognitionTotal)
                     : tr("Exported %1 OCR input image(s).").arg(m_documentOcrRecognitionCompleted)
        : m_documentOcrChandraRecognition || m_documentOcrRecognitionModel != document_ocr::OutputModel::Tesseract
            ? active ? tr("%1 processed %2 of %3 pages.")
                           .arg(modelName)
                           .arg(m_documentOcrRecognitionCompleted)
                           .arg(m_documentOcrRecognitionTotal)
                     : tr("%1 finished: %2 succeeded, %3 skipped, %4 failed.")
                           .arg(modelName)
                           .arg(m_documentOcrRecognitionCompleted - m_documentOcrRecognitionSkipped
                                - m_documentOcrRecognitionFailed)
                           .arg(m_documentOcrRecognitionSkipped)
                           .arg(m_documentOcrRecognitionFailed)
        : active
            ? tr("Processed %1 of %2 pages.").arg(m_documentOcrRecognitionCompleted).arg(m_documentOcrRecognitionTotal)
            : tr("Tesseract finished: %1 processed, %2 skipped.")
                  .arg(m_documentOcrRecognitionCompleted - m_documentOcrRecognitionSkipped)
                  .arg(m_documentOcrRecognitionSkipped);
  if (!m_documentOcrChandraLastCompletion.isEmpty()) {
    progress += QLatin1Char('\n') + m_documentOcrChandraLastCompletion;
  }
  options->setProgress(progress, m_documentOcrRecognitionCompleted, m_documentOcrRecognitionTotal);
}

void MainWindow::updateDocumentOcrConfirmationStats() {
  auto* options = qobject_cast<document_ocr::OptionsWidget*>(m_optionsWidget.data());
  if (!options || !m_stages || !m_thumbSequence) {
    return;
  }

  const PageSequence pages = m_thumbSequence->toPageSequence();
  document_ocr::ProjectStatistics statistics;
  statistics.totalPages = static_cast<std::size_t>(pages.numPages());
  const auto filter = m_stages->documentOcrFilter();
  const QStringList modelIds{QStringLiteral("tesseract"), QStringLiteral("doctr"), QStringLiteral("pero"),
                             QStringLiteral("chandra")};
  std::size_t pageNumber = 0;
  for (const PageInfo& page : pages) {
    const document_ocr::StatisticsPage statisticsPage{page.id(), ++pageNumber};
    const auto pageData = filter->pageData(page.id());
    const document_ocr::OutputModel outputModel
        = pageData ? document_ocr::outputModelForPage(*pageData) : document_ocr::OutputModel::Tesseract;
    if (outputModel == document_ocr::OutputModel::DocTR) {
      statistics.pagesUsingDoctrOutput.push_back(statisticsPage);
    } else if (outputModel == document_ocr::OutputModel::Pero) {
      statistics.pagesUsingPeroOutput.push_back(statisticsPage);
    } else {
      statistics.pagesUsingTesseractOutput.push_back(statisticsPage);
    }
    for (const QString& model : modelIds) {
      auto& modelStats = statistics.modelStatistics[model];
      const bool hasText = pageData && document_ocr::hasModelText(*pageData, model);
      if (hasText) {
        modelStats.pagesWithText.push_back(statisticsPage);
      } else {
        modelStats.pagesWithoutText.push_back(statisticsPage);
      }
      const document_ocr::OcrAttemptStatus attempt = pageData ? document_ocr::modelAttemptStatus(*pageData, model)
                                                              : document_ocr::OcrAttemptStatus::NotAttempted;
      if (!hasText && attempt == document_ocr::OcrAttemptStatus::NotAttempted) {
        modelStats.pagesNotRun.push_back(statisticsPage);
      } else if (attempt == document_ocr::OcrAttemptStatus::NoText) {
        (hasText ? modelStats.noTextAttemptsWithText : modelStats.pagesFoundNoText).push_back(statisticsPage);
      } else if (attempt == document_ocr::OcrAttemptStatus::Failed) {
        (hasText ? modelStats.failedAttemptsWithText : modelStats.failedPagesWithoutText).push_back(statisticsPage);
      }
    }
    if (pageData && !document_ocr::outputParagraphs(*pageData).isEmpty()) {
      if (pageData->confirmed) {
        statistics.confirmedPages.push_back(statisticsPage);
      } else {
        statistics.pagesAwaitingReview.push_back(statisticsPage);
      }
    }
    if (pageData) {
      const auto comparison = document_ocr::comparisonReviewStatus(*pageData);
      if (comparison == document_ocr::ComparisonReviewStatus::NotCompared) {
        statistics.pagesNeedingComparison.push_back(statisticsPage);
      } else if (comparison == document_ocr::ComparisonReviewStatus::Pending) {
        statistics.pagesWithPendingDifferences.push_back(statisticsPage);
      }
    }
  }
  options->setProjectStatistics(std::move(statistics));
}

void MainWindow::startBatchProcessing() {
  if (m_waitingForCancelledTasks || isBatchProcessingInProgress() || !isProjectLoaded()
      || m_curFilter == m_stages->documentOcrFilterIdx()) {
    return;
  }

  m_batchFailures.clear();
  m_batchSkippedPages.clear();
  cancelPageNumberRecognitionQueue();
  m_interactiveQueue->cancelAndClear();

  m_batchQueue = std::make_unique<ProcessingTaskQueue>();
  updateProjectActions();
  // Use full page sequence in current display order so all pages are processed
  // (fixes batch missing pages when e.g. order is "decreasing deviation" and
  // selection was not at the first page).
  const PageSequence sequence(m_thumbSequence->toPageSequence());
  for (const PageInfo& page : sequence) {
    for (int i = 0; i < m_stages->count(); i++) {
      m_stages->filterAt(i)->loadDefaultSettings(page);
    }
    m_batchQueue->addProcessingTask(page, createCompositeTask(page, m_curFilter, /*batch=*/true, m_debug));
  }

  focusButton->setChecked(true);

  removeFilterOptionsWidget();
  filterList->setBatchProcessingInProgress(true);
  filterList->setEnabled(false);

  BackgroundTaskPtr task(m_batchQueue->takeForProcessing());
  if (task) {
    do {
      m_workerThreadPool->submitTask(task);
      if (!m_workerThreadPool->hasSpareCapacity()) {
        break;
      }
    } while ((task = m_batchQueue->takeForProcessing()));
  } else {
    stopBatchProcessing();
  }

  PageInfo selectedPage(m_batchQueue->selectedPage());
  if (!selectedPage.isNull()) {
    m_thumbSequence->setSelection(selectedPage.id());
  }
  // Display the batch processing screen.
  updateMainArea();
}  // MainWindow::startBatchProcessing

void MainWindow::stopBatchProcessing(MainAreaAction mainArea) {
  if (!isBatchProcessingInProgress()) {
    return;
  }

  const bool wasPageNumberRegionExport = m_pageNumberRegionExportInProgress;
  const std::size_t pageNumberRegionExportCount = m_pageNumberRegionExportCount;
  const QString pageNumberRegionOutputDirectory = m_pageNumberRegionOutputDirectory;
  const bool interrupted = !m_batchQueue->allProcessed();
  const QStringList batchFailures(std::move(m_batchFailures));
  const QStringList batchSkippedPages(std::move(m_batchSkippedPages));
  m_batchFailures.clear();
  m_batchSkippedPages.clear();

  const PageInfo page(m_batchQueue->selectedPage());
  if (!page.isNull()) {
    m_thumbSequence->setSelection(page.id());
  }

  m_batchQueue->cancelAndClear();
  m_batchQueue.reset();
  m_pageNumberRegionExportInProgress = false;
  m_pageNumberRegionExportCount = 0;
  m_pageNumberRegionOutputDirectory.clear();
  updateProjectActions();

  filterList->setBatchProcessingInProgress(false);
  filterList->setEnabled(true);

  if (mainArea != CLEAR_MAIN_AREA && (interrupted || m_curFilter >= m_stages->selectContentFilterIdx())) {
    m_interactiveQueue->cancelAndClear();
    m_pendingFilter = m_curFilter;
    m_reconcileContent = m_reconcileContent || m_curFilter >= m_stages->selectContentFilterIdx();
    waitForCancelledTasks();
  }

  switch (mainArea) {
    case UPDATE_MAIN_AREA:
      updateMainArea();
      break;
    case CLEAR_MAIN_AREA:
      removeImageWidget();
      break;
  }

  if (!m_waitingForCancelledTasks) {
    resetThumbSequence(currentPageOrderProvider());
  }
  scheduleFilterStatusRefresh();

  if (wasPageNumberRegionExport && mainArea != CLEAR_MAIN_AREA) {
    const QString message
        = interrupted ? tr("Page-number region export was cancelled.")
                      : (batchFailures.isEmpty() ? tr("Saved %1 page-number region image(s) to %2.")
                                                       .arg(pageNumberRegionExportCount)
                                                       .arg(QDir::toNativeSeparators(pageNumberRegionOutputDirectory))
                                                 : tr("Page-number region export finished with errors."));
    QMainWindow::statusBar()->showMessage(message, 10000);
  }

  if ((!batchFailures.isEmpty() || !batchSkippedPages.isEmpty()) && mainArea != CLEAR_MAIN_AREA) {
    QTimer::singleShot(0, this, [this, batchFailures, batchSkippedPages]() {
      QMessageBox messageBox(QMessageBox::Warning, tr("Batch processing"),
                             tr("Batch processing finished with %1 failure(s) and %2 skipped page(s).")
                                 .arg(batchFailures.size())
                                 .arg(batchSkippedPages.size()),
                             QMessageBox::Ok, this);
      QStringList details;
      if (!batchFailures.isEmpty()) {
        details.append(tr("Failed pages:\n%1").arg(batchFailures.join(QLatin1Char('\n'))));
      }
      if (!batchSkippedPages.isEmpty()) {
        details.append(tr("Skipped pages:\n%1").arg(batchSkippedPages.join(QLatin1Char('\n'))));
      }
      messageBox.setDetailedText(details.join(QStringLiteral("\n\n")));
      messageBox.exec();
    });
  }
}

void MainWindow::filterResult(const BackgroundTaskPtr& task,
                              const FilterResultPtr& result,
                              const QString& errorMessage) {
  const PageInfo documentOcrPage = m_documentOcrRecognitionQueue->pageInfoForTask(task);
  if (!documentOcrPage.isNull()) {
    m_documentOcrRecognitionQueue->processingFinished(task);
    if (m_activeDocumentOcrRecognitionTask == task) {
      m_activeDocumentOcrRecognitionTask.reset();
    }
    m_documentOcrRecognitionPages.erase(documentOcrPage.id());
    const bool rasterExport = m_documentOcrRasterExportInProgress;
    if (rasterExport) {
      const QFileInfo processedPage(core::toQString(m_outFileNameGen.filePathFor(documentOcrPage.id())));
      const QString outputPath = QDir(m_documentOcrRasterExportDirectory)
                                     .filePath(processedPage.completeBaseName() + QStringLiteral(".png"));
      recordDocumentOcrRasterExportPng(outputPath);
      updateDocumentOcrRasterExportDiskUsage();
    }

    if (!task->isCancelled()) {
      QString failure;
      bool skipped = false;
      try {
        if (result) {
          skipped = !result->skippedDescription().isEmpty();
          result->updateUI(this);
          failure = result->failureDescription();
        } else {
          failure = errorMessage.isEmpty() ? tr("An unknown error occurred.") : errorMessage;
        }
      } catch (const std::exception& e) {
        qCritical("Failed to save a Document OCR batch result: %s", e.what());
        failure = QString::fromUtf8(e.what());
      } catch (...) {
        qCritical("Failed to save a Document OCR batch result with an unknown exception.");
        failure = tr("An unknown error occurred while saving the OCR result.");
      }

      ++m_documentOcrRecognitionCompleted;
      if (skipped && failure.isEmpty() && errorMessage.isEmpty()) {
        ++m_documentOcrRecognitionSkipped;
      }
      if (m_documentOcrChandraRecognition && failure.isEmpty() && errorMessage.isEmpty()) {
        const QString pageName
            = QFileInfo(core::toQString(m_outFileNameGen.filePathFor(documentOcrPage.id()))).completeBaseName();
        m_documentOcrChandraCompletedPages.append(pageName);
      }
      const auto completedPage = m_stages->documentOcrFilter()->pageData(documentOcrPage.id());
      if (!skipped && failure.isEmpty() && errorMessage.isEmpty() && result
          && !result->completionDescription().isEmpty() && completedPage
          && completedPage->modelResults.find(QStringLiteral("chandra")) != completedPage->modelResults.end()) {
        const QString pageName
            = QFileInfo(core::toQString(m_outFileNameGen.filePathFor(documentOcrPage.id()))).completeBaseName();
        m_documentOcrChandraLastCompletion = QStringLiteral("%1: %2").arg(pageName, result->completionDescription());
      }
      if (!failure.isEmpty() || !errorMessage.isEmpty()) {
        const QString details = failure.isEmpty() ? errorMessage : failure;
        if (m_documentOcrChandraRecognition || m_documentOcrRecognitionModel != document_ocr::OutputModel::Tesseract) {
          ++m_documentOcrRecognitionFailed;
        }
        const QString filePath = core::toQString(documentOcrPage.imageId().filePath());
        if (m_documentOcrChandraRecognition) {
          m_documentOcrChandraFailures.append(QStringLiteral("%1: %2").arg(filePath, details));
        }
        if (rasterExport) {
          m_documentOcrRasterExportFailures.append(QStringLiteral("%1: %2").arg(filePath, details));
        } else {
          QMainWindow::statusBar()->showMessage(tr("Document OCR failed for %1: %2").arg(filePath, details), 10000);
        }
      }
      if (rasterExport && m_documentOcrRecognitionPages.empty()) {
        finishDocumentOcrRasterExport(false);
      }
      updateDocumentOcrRecognitionControls();
    } else if (rasterExport && m_documentOcrRasterExportCancelled) {
      finishDocumentOcrRasterExport(true);
    } else if (m_documentOcrRecognitionCancelled) {
      updateDocumentOcrRecognitionControls();
    }

    feedDocumentOcrRecognitionQueue();
    return;
  }

  const PageInfo recognitionPage = m_pageNumberRecognitionQueue->pageInfoForTask(task);
  if (!recognitionPage.isNull()) {
    m_pageNumberRecognitionQueue->processingFinished(task);
    if (m_activePageNumberRecognitionTask == task) {
      m_activePageNumberRecognitionTask.reset();
    }
    m_pageNumberRecognitionPages.erase(recognitionPage.id());
    updatePageNumberRecognitionControls();

    if (!task->isCancelled()) {
      const PageInfo selectedPage(m_thumbSequence->selectionLeader());
      const bool pageIsVisible = !isBatchProcessingInProgress() && m_curFilter == m_stages->pageNumberFilterIdx()
                                 && selectedPage.id() == recognitionPage.id();
      if (result && pageIsVisible) {
        result->updateUI(this);
      } else {
        invalidateAllThumbnails();
        const QString failureDescription = result ? result->failureDescription() : QString();
        if (!result || !failureDescription.isEmpty() || !errorMessage.isEmpty()) {
          const QString details = !failureDescription.isEmpty()
                                      ? failureDescription
                                      : (errorMessage.isEmpty() ? tr("An unknown error occurred.") : errorMessage);
          QMainWindow::statusBar()->showMessage(tr("Page number recognition failed: %1").arg(details), 10000);
        }
        if (m_curFilter == m_stages->pageNumberFilterIdx()) {
          if (auto* optionsWidget = qobject_cast<page_number::OptionsWidget*>(m_optionsWidget)) {
            optionsWidget->postUpdateUI();
          }
        }
      }
    }

    feedPageNumberRecognitionQueue();
    return;
  }

  const bool isBatchTask = m_batchQueue && task->type() == BackgroundTask::BATCH;
  const PageInfo batchPage = isBatchTask ? m_batchQueue->pageInfoForTask(task) : PageInfo();

  // Cancelled or not, we must mark it as finished.
  m_interactiveQueue->processingFinished(task);
  if (m_interactiveTask.lock() == task && m_stages) {
    m_stages->documentOcrFilter()->finishInteractiveRecognition();
  }
  if (m_batchQueue) {
    m_batchQueue->processingFinished(task);
  }

  if (isBatchProcessingInProgress()) {
    feedWorkerPool();
  }

  if (task->isCancelled()) {
    if (isBatchProcessingInProgress() && m_batchQueue->allProcessed()) {
      stopBatchProcessing();
    }
    return;
  }

  bool batchFailureRecorded = false;
  bool batchPageSkipped = false;
  QString batchPageName;
  const auto recordBatchFailure = [this, isBatchTask, &batchFailureRecorded, &batchPageName](const QString& details) {
    if (!isBatchTask || batchFailureRecorded) {
      return;
    }
    const QString pageName = batchPageName.isEmpty() ? tr("Unknown page") : batchPageName;
    m_batchFailures.append(tr("%1: %2").arg(pageName, details));
    batchFailureRecorded = true;
  };

  const auto showFailure = [this](const QString& message) {
    const QString details = message.isEmpty() ? tr("An unknown error occurred.") : message;
    setImageWidget(new ErrorWidget(tr("Background processing failed:\n%1").arg(details), Qt::PlainText),
                   TRANSFER_OWNERSHIP);
    setOptionsWidget(new FilterOptionsWidget, TRANSFER_OWNERSHIP);
  };

  try {
    if (isBatchTask) {
      batchPageName = batchPage.isNull() ? tr("Unknown page") : core::toQString(batchPage.imageId().filePath());
      if (!batchPage.isNull() && batchPage.imageId().isMultiPageFile()) {
        batchPageName += tr(" (page %1)").arg(batchPage.imageId().page());
      }
      if (!batchPage.isNull() && batchPage.id().subPage() != PageId::SINGLE_PAGE) {
        batchPageName += tr(" (%1)").arg(batchPage.id().subPageAsString());
      }

      const QString failureDescription = result ? result->failureDescription() : QString();
      const QString skippedDescription = result ? result->skippedDescription() : QString();
      if (!skippedDescription.isEmpty()) {
        m_batchSkippedPages.append(tr("%1: %2").arg(batchPageName, skippedDescription));
        batchPageSkipped = true;
      }
      if (!result || !failureDescription.isEmpty() || !errorMessage.isEmpty()) {
        const QString details = !failureDescription.isEmpty()
                                    ? failureDescription
                                    : (errorMessage.isEmpty() ? tr("The page could not be processed.") : errorMessage);
        recordBatchFailure(details);
      }
    }

    if (!result) {
      showFailure(errorMessage);
    } else {
      if (!isBatchProcessingInProgress()) {
        if (!result->filter()) {
          // Error loading file.  No special action is necessary.
        } else if (result->filter() != m_stages->filterAt(m_curFilter)) {
          // Error from one of the previous filters.
          const int idx = m_stages->findFilter(result->filter());
          assert(idx >= 0);
          m_curFilter = idx;

          ScopedIncDec<int> selectionGuard(m_ignoreSelectionChanges);
          filterList->selectRow(idx);
        }
      }

      // This needs to be done even if batch processing is taking place,
      // for instance because thumbnail invalidation is done from here.
      result->updateUI(this);
    }
  } catch (const std::bad_alloc&) {
    OutOfMemoryHandler::instance().handleOutOfMemorySituation();
  } catch (const std::exception& e) {
    qCritical("Failed to update the UI for a background task: %s", e.what());
    if (isBatchTask && !batchFailureRecorded && !batchPageSkipped) {
      try {
        recordBatchFailure(tr("Failed to update the page: %1").arg(QString::fromUtf8(e.what())));
      } catch (const std::bad_alloc&) {
        OutOfMemoryHandler::instance().handleOutOfMemorySituation();
      } catch (const std::exception& reportError) {
        qWarning("Failed to add a background task UI error to the batch summary: %s", reportError.what());
      } catch (...) {
        qWarning("Failed to add a background task UI error to the batch summary.");
      }
    }
    try {
      showFailure(QString());
    } catch (const std::bad_alloc&) {
      OutOfMemoryHandler::instance().handleOutOfMemorySituation();
    } catch (const std::exception& error) {
      qWarning("Failed to display a background task error: %s", error.what());
    } catch (...) {
      qWarning("Failed to display a background task error: unknown exception.");
    }
  } catch (...) {
    qCritical("Failed to update the UI for a background task with an unknown exception.");
    if (isBatchTask && !batchFailureRecorded && !batchPageSkipped) {
      try {
        recordBatchFailure(tr("An unknown exception occurred while updating the page."));
      } catch (const std::bad_alloc&) {
        OutOfMemoryHandler::instance().handleOutOfMemorySituation();
      } catch (const std::exception& reportError) {
        qWarning("Failed to add a background task UI error to the batch summary: %s", reportError.what());
      } catch (...) {
        qWarning("Failed to add a background task UI error to the batch summary.");
      }
    }
    try {
      showFailure(QString());
    } catch (const std::bad_alloc&) {
      OutOfMemoryHandler::instance().handleOutOfMemorySituation();
    } catch (const std::exception& error) {
      qWarning("Failed to display a background task error: %s", error.what());
    } catch (...) {
      qWarning("Failed to display a background task error: unknown exception.");
    }
  }

  const bool outputResult
      = result && result->filter() && m_stages->findFilter(result->filter()) >= m_stages->outputFilterIdx();
  if (!isBatchProcessingInProgress() && (m_filterStatusRefreshAfterInteractiveTask || outputResult)) {
    m_filterStatusRefreshAfterInteractiveTask = false;
    scheduleFilterStatusRefresh();
  }

  if (isBatchProcessingInProgress()) {
    if (m_batchQueue->allProcessed()) {
      stopBatchProcessing();

      QApplication::alert(this);  // Flash the taskbar entry.
      if (m_checkBeepWhenFinished()) {
        SettingsStore settings;
        CompletionSound::play(settings.stringValue("main_window/external_alarm_cmd"));
      }

      if (m_selectedPage.get(getCurrentView()) == m_thumbSequence->lastPage().id()) {
        // If batch processing finished at the last page, jump to the first one.
        goFirstPage();
      }
      return;
    }

    const PageInfo page(m_batchQueue->selectedPage());
    if (!page.isNull()) {
      m_thumbSequence->setSelection(page.id());
    }
  }
}  // MainWindow::filterResult

void MainWindow::feedWorkerPool() {
  do {
    const BackgroundTaskPtr task(m_batchQueue->takeForProcessing());
    if (!task) {
      break;
    }
    m_workerThreadPool->submitTask(task);
  } while (m_workerThreadPool->hasSpareCapacity());
}

void MainWindow::debugToggled(const bool enabled) {
  m_debug = enabled;
}

void MainWindow::fixDpiDialogRequested() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  assert(!m_fixDpiDialog);
  m_fixDpiDialog = new FixDpiDialog(m_pages->toImageFileInfo(), this);
  m_fixDpiDialog->setAttribute(Qt::WA_DeleteOnClose);
  m_fixDpiDialog->setWindowModality(Qt::WindowModal);

  connect(m_fixDpiDialog, SIGNAL(accepted()), SLOT(fixedDpiSubmitted()));

  m_fixDpiDialog->show();
}

void MainWindow::fixedDpiSubmitted() {
  assert(m_fixDpiDialog);
  assert(m_pages);
  assert(m_thumbSequence);

  const PageInfo selectedPageBefore(m_thumbSequence->selectionLeader());

  m_pages->updateMetadataFrom(m_fixDpiDialog->files());

  // The thumbnail list also stores page metadata, including the DPI.
  m_thumbSequence->reset(currentPageSequence(), ThumbnailSequence::KEEP_SELECTION,
                         m_thumbSequence->pageOrderProvider());

  const PageInfo selectedPageAfter(m_thumbSequence->selectionLeader());

  // Reload if the current page was affected.
  // Note that imageId() isn't supposed to change - we check just in case.
  if ((selectedPageBefore.imageId() != selectedPageAfter.imageId())
      || (selectedPageBefore.metadata() != selectedPageAfter.metadata())) {
    reloadRequested();
  }

  if (m_waitingForCancelledTasks) {
    queueSave(PendingSave::Save);
    QMainWindow::statusBar()->showMessage(tr("The project will be saved when cancelled tasks finish."));
    return;
  }
  saveProjectInteractive();
}

void MainWindow::saveProjectTriggered() {
  if (m_waitingForCancelledTasks) {
    queueSave(PendingSave::Save);
    QMainWindow::statusBar()->showMessage(tr("The project will be saved when cancelled tasks finish."));
    return;
  }
  saveProjectInteractive();
}

bool MainWindow::saveProjectInteractive() {
  if (m_projectFile.empty()) {
    saveProjectAsNow();
    return !m_projectFile.empty();
  }

  if (!saveProjectWithFeedback(m_projectFile)) {
    return false;
  }
  updateWindowTitle();
  return true;
}

void MainWindow::saveProjectAsTriggered() {
  if (m_waitingForCancelledTasks) {
    queueSave(PendingSave::SaveAs);
    QMainWindow::statusBar()->showMessage(tr("The project will be saved when cancelled tasks finish."));
    return;
  }
  saveProjectAsNow();
}

void MainWindow::queueSave(PendingSave save) {
  if (save == PendingSave::AutoSave) {
    if (m_pendingSaves.empty()) {
      m_pendingSaves.push_back(save);
    }
    return;
  }
  if (m_pendingSaves.size() == 1 && m_pendingSaves.front() == PendingSave::AutoSave) {
    m_pendingSaves.clear();
  }
  m_pendingSaves.push_back(save);
}

void MainWindow::saveProjectAsNow() {
  // XXX: this function is duplicated in OutOfMemoryDialog.

  QString projectDir;
  if (!m_projectFile.empty()) {
    projectDir = QFileInfo(core::toQString(m_projectFile)).absolutePath();
  } else {
    SettingsStore settings;
    projectDir = core::toQString(m_initialDirectory);
    if (projectDir.isEmpty() || !QDir(projectDir).exists()) {
      projectDir = settings.stringValue("project/lastDir");
    }
  }

  QString projectFile(QFileDialog::getSaveFileName(this, tr("Save Project"), projectDir,
                                                   tr("Scan Tailor Projects") + " (*.ScanTailor)"));
  if (projectFile.isEmpty()) {
    return;
  }

  if (!projectFile.endsWith(".ScanTailor", Qt::CaseInsensitive)) {
    projectFile += ".ScanTailor";
  }

  const std::filesystem::path projectFilePath(core::toFileSystemPath(projectFile));
  if (saveProjectWithFeedback(projectFilePath)) {
    m_projectFile = projectFilePath;
    updateWindowTitle();

    SettingsStore settings;
    settings.setValue("project/lastDir", QFileInfo(core::toQString(m_projectFile)).absolutePath());

    RecentProjects rp;
    rp.read();
    rp.setMostRecent(m_projectFile);
    rp.write();
  }
}  // MainWindow::saveProjectAsTriggered

void MainWindow::newProject() {
  if (!closeProjectInteractive()) {
    return;
  }

  // It will delete itself when it's done.
  auto* context = new ProjectCreationContext(this, m_initialDirectory);
  connect(context, SIGNAL(done(ProjectCreationContext*)), this, SLOT(newProjectCreated(ProjectCreationContext*)));
}

void MainWindow::newProjectCreated(ProjectCreationContext* context) {
  auto pages = std::make_shared<ProjectPages>(context->files(), ProjectPages::AUTO_PAGES, context->layoutDirection());
  switchToNewProject(pages, context->outDir());
}

void MainWindow::openProject() {
  if (!closeProjectInteractive()) {
    return;
  }

  QString projectDir(core::toQString(m_initialDirectory));
  if (projectDir.isEmpty() || !QDir(projectDir).exists()) {
    projectDir = SettingsStore().stringValue("project/lastDir");
  }
  QFileDialog dialog(this, tr("Open Project"), projectDir, tr("Scan Tailor Projects") + " (*.ScanTailor)");
  dialog.setFileMode(QFileDialog::ExistingFile);
  dialog.setOption(QFileDialog::DontUseNativeDialog, true);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  const QString projectFile(dialog.selectedFiles().value(0));
  if (projectFile.isEmpty()) {
    // Cancelled by user.
    return;
  }

  openProject(projectFile);
}

void MainWindow::openProject(const QString& projectFile) {
  QFile file(projectFile);
  if (!file.open(QIODevice::ReadOnly)) {
    QMessageBox::warning(this, tr("Error"), tr("Unable to open the project file."));
    return;
  }

  QDomDocument doc;
  if (!doc.setContent(&file)) {
    QMessageBox::warning(this, tr("Error"), tr("The project file is broken."));
    return;
  }

  file.close();

  auto* context = new ProjectOpeningContext(this, core::toFileSystemPath(projectFile), doc);
  connect(context, SIGNAL(done(ProjectOpeningContext*)), SLOT(projectOpened(ProjectOpeningContext*)));
  context->proceed();
}

void MainWindow::reloadProject() {
  if (!isProjectLoaded() || m_projectFile.empty()) {
    return;
  }
  if (m_waitingForCancelledTasks) {
    QMessageBox::information(this, tr("Please wait"), tr("Cancelled tasks are still finishing. Please try again."));
    return;
  }
  if (isBatchProcessingInProgress()) {
    QMessageBox::information(this, tr("Please wait"), tr("Stop batch processing before reloading the project."));
    return;
  }

  if (m_projectModified) {
    QMessageBox messageBox(QMessageBox::Warning, tr("Reload Project"),
                           tr("Discard all unsaved changes and reload the project from disk?"),
                           QMessageBox::Discard | QMessageBox::Cancel, this);
    messageBox.setDefaultButton(QMessageBox::Cancel);
    if (messageBox.exec() != QMessageBox::Discard) {
      return;
    }
  }

  openProject(core::toQString(m_projectFile));
}

void MainWindow::projectOpened(ProjectOpeningContext* context) {
  RecentProjects rp;
  rp.read();
  rp.setMostRecent(context->projectFile());
  rp.write();

  SettingsStore().setValue("project/lastDir", QFileInfo(core::toQString(context->projectFile())).absolutePath());

  switchToNewProject(context->projectReader()->pages(), context->projectReader()->outputDirectory(),
                     context->projectFile(), context->projectReader());
  warnAboutExternalImages();
}

void MainWindow::closeProject() {
  closeProjectInteractive();
}

void MainWindow::openSettingsDialog() {
  showSettingsDialog(false);
}

void MainWindow::openPageNumberOcrSettingsDialog() {
  showSettingsDialog(true);
}

void MainWindow::showSettingsDialog(const bool pageNumberOcrTab) {
  const ApplicationSettings& currentSettings = ApplicationSettings::getInstance();
  const QString previousModel = currentSettings.getPageNumberOcrModel();
  const QString previousHost = currentSettings.getOllamaHost();
  const int previousPort = currentSettings.getOllamaPort();
  auto* dialog = new SettingsDialog(this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::WindowModal);
  if (pageNumberOcrTab) {
    dialog->selectPageNumberOcrTab();
  }
  connect(dialog, &SettingsDialog::settingsChanged, this, [this, previousModel, previousHost, previousPort] {
    onSettingsChanged();
    if (!m_stages) {
      return;
    }

    const ApplicationSettings& settings = ApplicationSettings::getInstance();
    const bool pageNumberOcrConfigurationChanged = settings.getPageNumberOcrModel() != previousModel
                                                   || settings.getOllamaHost() != previousHost
                                                   || settings.getOllamaPort() != previousPort;
    const auto filter = m_stages->pageNumberFilter();
    if (pageNumberOcrConfigurationChanged) {
      filter->settings()->invalidateOcrConfiguration();
    }
    filter->optionsWidget()->refreshPageNumberOcrModel();
    if (pageNumberOcrConfigurationChanged) {
      updateMainArea();
    }
  });
  dialog->show();
}

void MainWindow::openDefaultParamsDialog() {
  auto* dialog = new DefaultParamsDialog(this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::WindowModal);
  dialog->show();
}

void MainWindow::onSettingsChanged() {
  ApplicationSettings& settings = ApplicationSettings::getInstance();
  bool needInvalidate = true;

  updateThemeMenu();
  static_cast<Application*>(qApp)->installLanguage(settings.getLanguage());

  if (m_thumbnailCache) {
    const QSize maxThumbSize = settings.getThumbnailQuality();
    if (m_thumbnailCache->getMaxThumbSize() != maxThumbSize) {
      m_thumbnailCache->setMaxThumbSize(maxThumbSize);
    }
  }

  updateThumbnailViewMode();
  setSingleColumnViewButtonState(*thumbColumnViewBtn, settings.isSingleColumnThumbnailDisplayEnabled());

  const QSizeF maxLogicalThumbSize = settings.getMaxLogicalThumbnailSize();
  if (m_maxLogicalThumbSize != maxLogicalThumbSize) {
    m_maxLogicalThumbSize = maxLogicalThumbSize;
    updateMaxLogicalThumbSize();
    needInvalidate = false;
  }

  if (needInvalidate) {
    m_thumbSequence->invalidateAllThumbnails();
  }
}

void MainWindow::applyTheme(const QString& theme) {
  ColorSchemeManager::instance().setColorScheme(theme);
  ApplicationSettings::getInstance().setColorScheme(theme);
  updateThemeMenu();
  m_thumbSequence->invalidateAllThumbnails();
}

void MainWindow::updateThemeMenu() {
  if (!m_themeMenuActionGroup) {
    return;
  }
  const QString currentTheme = ApplicationSettings::getInstance().getColorScheme();
  for (QAction* action : m_themeMenuActionGroup->actions()) {
    action->setChecked(action->data().toString() == currentTheme);
  }
}

void MainWindow::showKeyboardShortcuts() {
  QDialog dialog(this);
  dialog.setWindowTitle(tr("Keyboard Shortcuts"));

  auto* layout = new QVBoxLayout(&dialog);
  auto* browser = new QTextBrowser(&dialog);
  browser->setOpenLinks(false);
  browser->setFrameShape(QFrame::NoFrame);

  const QString borderColor = dialog.palette().color(QPalette::Mid).name();
  const QString headerColor = dialog.palette().color(QPalette::AlternateBase).name();
  QString html = "<html><body>";
  html += "<h2>" + tr("Menu access").toHtmlEscaped() + "</h2>";
  html += "<table width='100%' cellspacing='0' cellpadding='7'>";
  html += "<tr bgcolor='" + headerColor + "'><th align='left'>" + tr("Menu").toHtmlEscaped() + "</th><th align='left'>"
          + tr("Shortcut").toHtmlEscaped() + "</th></tr>";
  for (QMenu* menu : {menuFile, m_viewMenu, menuDebug, menuHelp}) {
    const QString title = menuTitleWithoutMnemonic(menu->title());
    const QString shortcut = QKeySequence::mnemonic(menu->menuAction()->text()).toString(QKeySequence::NativeText);
    html += "<tr><td style='border-bottom:1px solid " + borderColor + ";'>" + title.toHtmlEscaped()
            + "</td><td style='border-bottom:1px solid " + borderColor + ";'><b>" + shortcut.toHtmlEscaped()
            + "</b></td></tr>";
  }

  html += "</table><h2>" + tr("Keyboard shortcuts").toHtmlEscaped() + "</h2>";
  html += "<table width='100%' cellspacing='0' cellpadding='7'>";
  html += "<tr bgcolor='" + headerColor + "'><th align='left'>" + tr("Action").toHtmlEscaped()
          + "</th><th align='left'>" + tr("Shortcut").toHtmlEscaped() + "</th><th align='left'>"
          + tr("Context").toHtmlEscaped() + "</th></tr>";

  const QStringList stageNames{
      QCoreApplication::translate("fix_orientation::Filter", "Fix Orientation"),
      QCoreApplication::translate("page_split::Filter", "Split Pages"),
      QCoreApplication::translate("deskew::Filter", "Deskew & Oblique"),
      QCoreApplication::translate("select_content::Filter", "Select Content"),
      QCoreApplication::translate("page_layout::Filter", "Margins"),
      QCoreApplication::translate("dewarp::Filter", "Dewarp"),
      QCoreApplication::translate("page_number::Filter", "Page Number Check"),
      QCoreApplication::translate("document_ocr::Filter", "Document OCR"),
      QCoreApplication::translate("output::Filter", "Output"),
  };

  QList<QAction*> actions;
  QSet<QAction*> uniqueActions;
  auto appendActions = [&actions, &uniqueActions](const QList<QAction*>& candidates) {
    for (QAction* action : candidates) {
      if (action && !uniqueActions.contains(action)) {
        uniqueActions.insert(action);
        actions.append(action);
      }
    }
  };
  appendActions(this->actions());
  appendActions(findChildren<QAction*>());
  QSet<QString> actionNames;
  for (QWidget* widget : findChildren<QWidget*>()) {
    appendActions(widget->actions());
  }
  for (QAction* action : actions) {
    if (!action->objectName().isEmpty()) {
      actionNames.insert(action->objectName());
    }
  }
  std::sort(actions.begin(), actions.end(), [](const QAction* left, const QAction* right) {
    return left->text().localeAwareCompare(right->text()) < 0;
  });

  auto appendShortcutRow
      = [&html, &borderColor](const QString& label, const QStringList& shortcuts, const QString& context) {
          html += "<tr><td style='border-bottom:1px solid " + borderColor + ";'>" + label.toHtmlEscaped()
                  + "</td><td style='border-bottom:1px solid " + borderColor + ";'><b>"
                  + shortcuts.join(", ").toHtmlEscaped() + "</b></td><td style='border-bottom:1px solid " + borderColor
                  + ";'>" + context.toHtmlEscaped() + "</td></tr>";
        };

  for (QAction* action : actions) {
    const QList<QKeySequence> shortcuts = action->shortcuts();
    if (action->isSeparator() || shortcuts.isEmpty()) {
      continue;
    }

    QString label = action->text();
    if (action->objectName().startsWith("actionSwitchFilter")) {
      bool ok = false;
      const int stageNumber = action->objectName().mid(QStringLiteral("actionSwitchFilter").size()).toInt(&ok);
      if (ok && stageNumber >= 1 && stageNumber <= stageNames.size()) {
        label = stageNames.at(stageNumber - 1);
      }
    }
    if (label.isEmpty()) {
      label = action->toolTip();
    }
    if (label.isEmpty()) {
      label = action->whatsThis();
    }
    if (label.isEmpty()) {
      label = action->objectName();
    }
    if (label.isEmpty()) {
      continue;
    }

    QStringList shortcutTexts;
    for (const QKeySequence& shortcut : shortcuts) {
      shortcutTexts.append(shortcut.toString(QKeySequence::NativeText));
    }

    QString context;
    if (action->objectName().startsWith("deskewRotate") || action->objectName().startsWith("selectContent")) {
      context = tr("Active tool");
    } else {
      switch (action->shortcutContext()) {
        case Qt::ApplicationShortcut:
          context = tr("Application");
          break;
        case Qt::WindowShortcut:
          context = tr("Main window");
          break;
        case Qt::WidgetShortcut:
        case Qt::WidgetWithChildrenShortcut:
          context = tr("Active tool");
          break;
      }
    }

    appendShortcutRow(label, shortcutTexts, context);
  }

  appendShortcutRow(tr("Save project when prompted"),
                    {QKeySequence(Qt::AltModifier | Qt::Key_S).toString(QKeySequence::NativeText)},
                    tr("Save confirmation dialog"));
  appendShortcutRow(tr("Discard changes when prompted"),
                    {QKeySequence(Qt::AltModifier | Qt::Key_D).toString(QKeySequence::NativeText)},
                    tr("Save confirmation dialog"));

  if (!actionNames.contains("deskewRotateLeft")) {
    appendShortcutRow(tr("Rotate left"), {QKeySequence(",").toString(QKeySequence::NativeText)}, tr("Active tool"));
  }
  if (!actionNames.contains("deskewRotateRight")) {
    appendShortcutRow(tr("Rotate right"), {QKeySequence(".").toString(QKeySequence::NativeText)}, tr("Active tool"));
  }
  if (!actionNames.contains("selectContentCreateBox")) {
    appendShortcutRow(tr("Create Content Box"), {QKeySequence("Ins").toString(QKeySequence::NativeText)},
                      tr("Active tool"));
  }
  if (!actionNames.contains("selectContentRemoveBox")) {
    appendShortcutRow(tr("Remove Content Box"), {QKeySequence("Delete").toString(QKeySequence::NativeText)},
                      tr("Active tool"));
  }
  html += "</table></body></html>";
  browser->setHtml(html);
  layout->addWidget(browser);

  auto* buttonBox = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
  connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  layout->addWidget(buttonBox);

  dialog.resize(640, 720);
  dialog.exec();
}

int MainWindow::countOutputPagesNeedingProcessing(const PageSequence& pages) {
  ThumbnailFactory outputThumbnailFactory(m_thumbnailCache, m_maxLogicalThumbSize,
                                          createCompositeCacheDrivenTask(m_stages->outputFilterIdx()));
  int pagesNeedingProcessing = 0;
  for (const PageInfo& page : pages) {
    const std::unique_ptr<QGraphicsItem> thumbnail(outputThumbnailFactory.get(page));
    if (!thumbnail || dynamic_cast<IncompleteThumbnail*>(thumbnail.get())) {
      ++pagesNeedingProcessing;
    }
  }
  return pagesNeedingProcessing;
}

void MainWindow::exportProcessedImages() {
  if (!isProjectLoaded() || isBatchProcessingInProgress()) {
    return;
  }

  const PageSequence pages = m_thumbSequence->toPageSequence();
  const int pagesNeedingProcessing = countOutputPagesNeedingProcessing(pages);
  if (pagesNeedingProcessing > 0) {
    QMessageBox::warning(
        this, tr("Image Export Not Ready"),
        tr("%1 output page(s) need processing. Run batch processing in the Output filter before exporting images.")
            .arg(pagesNeedingProcessing));
    return;
  }

  const QStringList formats = ProcessedPagesExporter::supportedImageFormats();
  const QString defaultFormat = formats.contains(QStringLiteral("webp")) ? QStringLiteral("webp") : formats.value(0);
  const QString lastFormat = SettingsStore().stringValue(QStringLiteral("settings/image_export_format"), defaultFormat);
  const int savedFormatIndex = formats.indexOf(lastFormat.toLower());

  int minimumDpi = 150;
  if (pages.numPages() > 0) {
    minimumDpi = std::numeric_limits<int>::max();
    const auto& outputFilter = m_stages->outputFilter();
    for (const PageInfo& page : pages) {
      const Dpi dpi(outputFilter->outputDpi(page.id()));
      minimumDpi = std::min({minimumDpi, dpi.horizontal(), dpi.vertical()});
    }
  }

  const QString defaultBaseDirectory = core::toQString(m_outFileNameGen.outDir());
  QDialog exportDialog(this);
  exportDialog.setWindowTitle(tr("Export Processed Pages as Images"));
  auto* exportLayout = new QVBoxLayout(&exportDialog);
  auto* formLayout = new QFormLayout;
  exportLayout->addLayout(formLayout);

  auto* formatCombo = new QComboBox(&exportDialog);
  formatCombo->addItems(formats);
  formatCombo->setCurrentIndex(savedFormatIndex >= 0 ? savedFormatIndex : 0);
  formLayout->addRow(tr("Image format:"), formatCombo);

  auto* baseDirectoryRowWidget = new QWidget(&exportDialog);
  auto* baseDirectoryRow = new QHBoxLayout(baseDirectoryRowWidget);
  baseDirectoryRow->setContentsMargins(0, 0, 0, 0);
  auto* baseDirectoryEdit = new QLineEdit(defaultBaseDirectory, &exportDialog);
  auto* browseButton = new QPushButton(tr("Browse..."), &exportDialog);
  baseDirectoryRow->addWidget(baseDirectoryEdit, 1);
  baseDirectoryRow->addWidget(browseButton);
  formLayout->addRow(tr("Export path:"), baseDirectoryRowWidget);

  auto* createSubdirectoryCheck = new QCheckBox(tr("Create subdirectory:"), &exportDialog);
  createSubdirectoryCheck->setChecked(true);
  auto* subdirectoryEdit
      = new QLineEdit(QStringLiteral("%1_%2").arg(formatCombo->currentText()).arg(minimumDpi), &exportDialog);
  formLayout->addRow(createSubdirectoryCheck, subdirectoryEdit);

  bool subdirectoryNameEdited = false;
  connect(subdirectoryEdit, &QLineEdit::textEdited, &exportDialog,
          [&subdirectoryNameEdited]() { subdirectoryNameEdited = true; });
  connect(formatCombo, &QComboBox::currentTextChanged, &exportDialog,
          [subdirectoryEdit, &subdirectoryNameEdited, minimumDpi](const QString& format) {
            if (!subdirectoryNameEdited) {
              subdirectoryEdit->setText(QStringLiteral("%1_%2").arg(format).arg(minimumDpi));
            }
          });
  connect(createSubdirectoryCheck, &QCheckBox::toggled, subdirectoryEdit, &QLineEdit::setEnabled);

  auto* buttonBox = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &exportDialog);
  buttonBox->button(QDialogButtonBox::Save)->setText(tr("Export"));
  exportLayout->addWidget(buttonBox);
  exportDialog.setMinimumWidth(600);
  exportDialog.resize(640, exportDialog.sizeHint().height());

  connect(browseButton, &QPushButton::clicked, &exportDialog, [&]() {
    const QFileInfo currentPath(baseDirectoryEdit->text().trimmed());
    const QString initialDirectory = currentPath.isDir() ? currentPath.absoluteFilePath() : currentPath.absolutePath();
    const QString parentDirectory = QFileDialog::getExistingDirectory(&exportDialog, tr("Select Export Path"),
                                                                      initialDirectory, QFileDialog::ShowDirsOnly);
    if (!parentDirectory.isEmpty()) {
      baseDirectoryEdit->setText(parentDirectory);
    }
  });
  connect(buttonBox, &QDialogButtonBox::accepted, &exportDialog, &QDialog::accept);
  connect(buttonBox, &QDialogButtonBox::rejected, &exportDialog, &QDialog::reject);
  if (exportDialog.exec() != QDialog::Accepted) {
    return;
  }

  const QString format = formatCombo->currentText();
  if (format.isEmpty()) {
    QMessageBox::warning(this, tr("Image Export Failed"), tr("Please select an image format."));
    return;
  }

  const QString baseDirectoryText = baseDirectoryEdit->text().trimmed();
  if (baseDirectoryText.isEmpty()) {
    QMessageBox::warning(this, tr("Image Export Failed"), tr("Please specify an export path."));
    return;
  }
  const QString baseDirectory = QFileInfo(baseDirectoryText).absoluteFilePath();
  const QString subdirectoryName = subdirectoryEdit->text().trimmed();
  const bool createSubdirectory = createSubdirectoryCheck->isChecked();
  if (createSubdirectory && subdirectoryName.isEmpty()) {
    QMessageBox::warning(this, tr("Image Export Failed"), tr("Please specify a subdirectory name."));
    return;
  }
  const bool useSubdirectory = createSubdirectory;
  if (useSubdirectory
      && (QDir::isAbsolutePath(subdirectoryName) || subdirectoryName == QStringLiteral(".")
          || subdirectoryName == QStringLiteral("..") || subdirectoryName.contains(QLatin1Char('/'))
          || subdirectoryName.contains(QLatin1Char('\\')))) {
    QMessageBox::warning(this, tr("Image Export Failed"),
                         tr("Enter a single subdirectory name without path separators."));
    return;
  }
  const QString outputDirectory = useSubdirectory ? QDir(baseDirectory).filePath(subdirectoryName) : baseDirectory;
  if (!QDir().mkpath(outputDirectory)) {
    QMessageBox::warning(this, tr("Image Export Failed"),
                         tr("Could not create the export directory: %1").arg(outputDirectory));
    return;
  }

  SettingsStore().setValue(QStringLiteral("settings/image_export_format"), format);

  QProgressDialog progress(tr("Exporting processed pages..."), tr("Cancel"), 0, static_cast<int>(pages.numPages()),
                           this);
  progress.setWindowModality(Qt::WindowModal);
  progress.setMinimumDuration(0);

  const OutputFileNameGenerator fileNameGenerator = m_outFileNameGen;
  QString errorMessage;
  const bool success = runExporterWithProgress(
      progress,
      [&pages, &fileNameGenerator, &outputDirectory, &format](
          const ProcessedPagesExporter::ProgressCallback& progressCallback, QString* error) {
        return ProcessedPagesExporter::exportImages(pages, fileNameGenerator, outputDirectory, format, progressCallback,
                                                    error);
      },
      &errorMessage);
  if (!success) {
    QMessageBox::warning(this, tr("Image Export Failed"), errorMessage);
    return;
  }
  QMessageBox::information(this, tr("Image Export Complete"),
                           tr("Processed pages were exported to %1.").arg(outputDirectory));
}

void MainWindow::exportPagesToPdf() {
  if (!isProjectLoaded() || isBatchProcessingInProgress()) {
    return;
  }

  const PageSequence pages = m_thumbSequence->toPageSequence();
  const int pagesNeedingProcessing = countOutputPagesNeedingProcessing(pages);
  if (pagesNeedingProcessing > 0) {
    QMessageBox::warning(
        this, tr("PDF Export Not Ready"),
        tr("%1 output page(s) need processing. Run batch processing in the Output filter before exporting the PDF.")
            .arg(pagesNeedingProcessing));
    return;
  }

  std::map<PageId, document_ocr::Page> ocrPages;
  const auto documentOcrFilter = m_stages->documentOcrFilter();
  for (const PageInfo& page : pages) {
    if (const auto ocrPage = documentOcrFilter->pageData(page.id())) {
      ocrPages.emplace(page.id(), *ocrPage);
    }
  }
  const ProcessedPagesExporter::OcrPageProvider ocrPageProvider
      = [ocrPages = std::move(ocrPages)](const PageId& id) -> std::optional<document_ocr::Page> {
    const auto it = ocrPages.find(id);
    return it == ocrPages.end() ? std::nullopt : std::optional<document_ocr::Page>(it->second);
  };
  int minimumDpi = 150;
  if (pages.numPages() > 0) {
    minimumDpi = std::numeric_limits<int>::max();
    const auto& outputFilter = m_stages->outputFilter();
    for (const PageInfo& page : pages) {
      const Dpi dpi(outputFilter->outputDpi(page.id()));
      minimumDpi = std::min({minimumDpi, dpi.horizontal(), dpi.vertical()});
    }
  }

  const QString projectName = m_projectFile.empty() ? QStringLiteral("Unnamed")
                                                    : QFileInfo(core::toQString(m_projectFile)).completeBaseName();
  const QString defaultFileName = QStringLiteral("%1_%2.pdf").arg(projectName).arg(minimumDpi);
  const QString exportDirectory = projectDirectoryPath();
  QString outputFilePath
      = QFileDialog::getSaveFileName(this, tr("Export Processed Pages as Searchable PDF"),
                                     QDir(exportDirectory).filePath(defaultFileName), tr("PDF files (*.pdf)"));
  if (outputFilePath.isEmpty()) {
    return;
  }
  if (!outputFilePath.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive)) {
    outputFilePath += QStringLiteral(".pdf");
  }

  QProgressDialog progress(tr("Creating searchable multi-page PDF..."), tr("Cancel"), 0,
                           static_cast<int>(pages.numPages()), this);
  progress.setWindowModality(Qt::WindowModal);
  progress.setMinimumDuration(0);

  const OutputFileNameGenerator fileNameGenerator = m_outFileNameGen;
  QString errorMessage;
  const bool success = runExporterWithProgress(
      progress,
      [&pages, &fileNameGenerator, &outputFilePath, ocrPageProvider](
          const ProcessedPagesExporter::ProgressCallback& progressCallback, QString* error) {
        return ProcessedPagesExporter::exportPdf(pages, fileNameGenerator, outputFilePath, ocrPageProvider,
                                                 progressCallback, error);
      },
      &errorMessage);
  if (!success) {
    QMessageBox::warning(this, tr("PDF Export Failed"), errorMessage);
    return;
  }
  QMessageBox::information(this, tr("PDF Export Complete"),
                           tr("The searchable multi-page PDF was saved to %1.").arg(outputFilePath));
}

void MainWindow::showSupportedImageFormats() {
  if (auto* dialog = findChild<QDialog*>(QStringLiteral("supportedImageFormatsDialog"))) {
    dialog->raise();
    dialog->activateWindow();
    return;
  }

  auto* dialog = new QDialog(this);
  dialog->setObjectName(QStringLiteral("supportedImageFormatsDialog"));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle(tr("Supported Image Formats"));

  auto* layout = new QVBoxLayout(dialog);
  auto* browser = new QTextBrowser(dialog);
  browser->setOpenLinks(false);
  browser->setFrameShape(QFrame::NoFrame);

  QStringList qtFormats;
  for (const QByteArray& format : QImageReader::supportedImageFormats()) {
    const QString extension = QString::fromLatin1(format).toLower();
    if (extension != QStringLiteral("tif") && extension != QStringLiteral("tiff")) {
      qtFormats.append(QLatin1Char('.') + extension);
    }
  }
  qtFormats.removeDuplicates();
  qtFormats.sort(Qt::CaseInsensitive);

  QString html = "<html><body>";
  html += "<h3>" + tr("Input formats").toHtmlEscaped() + "</h3>";
  html += "<p>" + tr("TIFF (.tif, .tiff) is supported, including multi-page TIFF files.").toHtmlEscaped() + "</p>";
  if (!qtFormats.isEmpty()) {
    html += "<p>"
            + tr("Other supported formats depend on the Qt image plugins available in this installation: %1.")
                  .arg(qtFormats.join(", ").toHtmlEscaped())
                  .toHtmlEscaped()
            + "</p>";
  }
  html += "<p>" + tr("Only the first page is read from non-TIFF formats.").toHtmlEscaped() + "</p>";
  html += "<h3>" + tr("Output format").toHtmlEscaped() + "</h3>";
  html += "<p>"
          + tr("Processed pages are kept as TIFF for project editing. Use File > Export Processed Pages as "
               "Images to create image files in supported formats, including WebP, or File > Export Processed "
               "Pages as PDF to create a multi-page PDF.")
                .toHtmlEscaped()
          + "</p>";
  html += "<h3>" + tr("TIFF compression").toHtmlEscaped() + "</h3>";
  html += "<table width='100%' cellspacing='0' cellpadding='7'>";
  html += "<tr><th align='left'>" + tr("Output image type").toHtmlEscaped() + "</th><th align='left'>"
          + tr("Settings option").toHtmlEscaped() + "</th><th align='left'>"
          + tr("Available compression methods").toHtmlEscaped() + "</th></tr>";
  html += "<tr><td>" + tr("1-bit black and white").toHtmlEscaped() + "</td><td>" + tr("B&W Compression").toHtmlEscaped()
          + "</td><td>" + tr("None, LZW, Deflate, CCITT G4 (default)").toHtmlEscaped() + "</td></tr>";
  html += "<tr><td>" + tr("Indexed, RGB and RGBA").toHtmlEscaped() + "</td><td>"
          + tr("Color Compression").toHtmlEscaped() + "</td><td>"
          + tr("None, LZW, Deflate, JPEG (default: LZW)").toHtmlEscaped() + "</td></tr>";
  html += "</table>";
  html += "<p>" + tr("LZW and Deflate are lossless. JPEG compression is lossy.").toHtmlEscaped() + "</p>";
  html += "</body></html>";
  browser->setHtml(html);
  layout->addWidget(browser);

  auto* buttonBox = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
  connect(buttonBox, &QDialogButtonBox::rejected, dialog, &QDialog::close);
  connect(buttonBox, &QDialogButtonBox::accepted, dialog, &QDialog::close);
  layout->addWidget(buttonBox);

  dialog->resize(640, 520);
  dialog->show();
}

void MainWindow::showConfigurationDialog() {
  if (auto* dialog = findChild<ConfigurationDialog*>(QStringLiteral("configurationDialog"))) {
    dialog->raise();
    dialog->activateWindow();
    return;
  }

  auto* dialog = new ConfigurationDialog(this);
  dialog->setObjectName(QStringLiteral("configurationDialog"));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->show();
}

void MainWindow::showCommandLineArguments() {
  if (auto* dialog = findChild<QDialog*>(QStringLiteral("commandLineArgumentsDialog"))) {
    dialog->raise();
    dialog->activateWindow();
    return;
  }

  auto* dialog = new QDialog(this);
  dialog->setObjectName(QStringLiteral("commandLineArgumentsDialog"));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle(tr("Command Line Arguments"));

  auto* layout = new QVBoxLayout(dialog);
  auto* browser = new QTextBrowser(dialog);
  browser->setOpenLinks(false);
  browser->setFrameShape(QFrame::NoFrame);

  QString html = "<html><body>";
  html += "<p><code>" + QApplication::applicationName().toHtmlEscaped() + " [options] [path]</code></p>";
  html += "<h3>" + tr("Options").toHtmlEscaped() + "</h3><dl>";
  html += "<dt><code>-h, --help</code></dt><dd>" + tr("Display help for command line arguments.").toHtmlEscaped()
          + "</dd>";
  html += "<dt><code>-c, --config &lt;directory&gt;</code></dt><dd>"
          + tr("Store settings in this directory. The application creates config.toml directly inside it. "
               "This directory must be writable. An existing config.toml takes precedence and leaves config.ini "
               "unchanged. Otherwise, the application migrates config.ini and attempts to rename it to config.ini.bak "
               "after TOML is saved; if the backup already exists or renaming fails, config.ini remains in place.")
                .toHtmlEscaped()
          + "</dd>";
  html += "</dl><h3>" + tr("Path").toHtmlEscaped() + "</h3><dl>";
  html += "<dt><code>[path]</code></dt><dd>"
          + tr("Optional existing project file (.ScanTailor) or directory. A project file is opened; a directory "
               "is used as the initial input and output location.")
                .toHtmlEscaped()
          + "</dd></dl></body></html>";
  browser->setHtml(html);
  layout->addWidget(browser);

  auto* buttonBox = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
  connect(buttonBox, &QDialogButtonBox::rejected, dialog, &QDialog::close);
  connect(buttonBox, &QDialogButtonBox::accepted, dialog, &QDialog::close);
  layout->addWidget(buttonBox);

  dialog->resize(580, 360);
  dialog->show();
}

void MainWindow::applyMenuMnemonics() {
  QSet<QChar> usedMnemonics;
  for (QMenu* menu : {menuFile, m_viewMenu, menuDebug, menuHelp}) {
    const QString title = menu->title();
    QChar currentMnemonic;
    const QString visibleTitle = menuTitleWithoutMnemonic(title, &currentMnemonic);
    if (!currentMnemonic.isNull() && !usedMnemonics.contains(currentMnemonic.toUpper())) {
      usedMnemonics.insert(currentMnemonic.toUpper());
      continue;
    }

    int mnemonicIndex = -1;
    for (int i = 0; i < visibleTitle.size(); ++i) {
      const QChar candidate = visibleTitle.at(i).toUpper();
      if (candidate.isLetter() && !usedMnemonics.contains(candidate)) {
        mnemonicIndex = i;
        usedMnemonics.insert(candidate);
        break;
      }
    }

    QString titleWithMnemonic;
    for (int i = 0; i < visibleTitle.size(); ++i) {
      if (i == mnemonicIndex) {
        titleWithMnemonic += '&';
      }
      if (visibleTitle.at(i) == '&') {
        titleWithMnemonic += "&&";
      } else {
        titleWithMnemonic += visibleTitle.at(i);
      }
    }
    menu->setTitle(titleWithMnemonic);
  }
}

void MainWindow::showAboutDialog() {
  Ui::AboutDialog ui;
  auto* dialog = new QDialog(this);
  ui.setupUi(dialog);
  const QString displayName = QString::fromUtf8(APPLICATION_DISPLAY_NAME);
  dialog->setWindowTitle(displayName);
  ui.label_3->setText(displayName);
  ui.label_4->setText(ui.label_4->text().arg(displayName));
  ui.version->setText(QString(tr("version ")) + QString::fromUtf8(VERSION));

  QResource license(":/GPLv3.html");
  ui.licenseViewer->setHtml(QString::fromUtf8((const char*) license.data(), static_cast<int>(license.size())));

  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::WindowModal);
  dialog->show();
}

/**
 * This function is called asynchronously, always from the main thread.
 */
void MainWindow::handleOutOfMemorySituation() {
  deleteLater();

  m_outOfMemoryDialog->setParams(m_projectFile, m_initialDirectory, m_stages, m_pages, m_selectedPage,
                                 m_outFileNameGen);

  closeProjectWithoutSaving();

  m_outOfMemoryDialog->setAttribute(Qt::WA_DeleteOnClose);
  m_outOfMemoryDialog.release()->show();
}

/**
 * Note: the removed widgets are not deleted.
 */
void MainWindow::removeWidgetsFromLayout(QLayout* layout) {
  QLayoutItem* child;
  while ((child = layout->takeAt(0))) {
    delete child;
  }
}

void MainWindow::removeFilterOptionsWidget() {
  disconnectFilterOptionsWidget();
  removeWidgetsFromLayout(m_optionsFrameLayout);
  // Delete the old widget we were owning, if any.
  m_optionsWidgetCleanup.clear();

  m_optionsWidget = nullptr;
}

void MainWindow::disconnectFilterOptionsWidget() {
  if (!m_optionsWidget) {
    return;
  }

  disconnect(m_optionsWidget, SIGNAL(reloadRequested()), this, SLOT(reloadRequested()));
  disconnect(m_optionsWidget, SIGNAL(invalidateThumbnail(const PageId&)), this,
             SLOT(invalidateThumbnail(const PageId&)));
  disconnect(m_optionsWidget, SIGNAL(invalidateThumbnail(const PageInfo&)), this,
             SLOT(invalidateThumbnail(const PageInfo&)));
  disconnect(m_optionsWidget, SIGNAL(invalidateAllThumbnails()), this, SLOT(invalidateAllThumbnails()));
  disconnect(m_optionsWidget, SIGNAL(goToPage(const PageId&)), this, SLOT(goToPage(const PageId&)));
  if (auto* pageNumberOptions = qobject_cast<page_number::OptionsWidget*>(m_optionsWidget)) {
    disconnect(pageNumberOptions, &page_number::OptionsWidget::pageNumberRecognitionRequested, this,
               &MainWindow::requestPageNumberRecognition);
    disconnect(pageNumberOptions, &page_number::OptionsWidget::pageNumberOcrSettingsRequested, this,
               &MainWindow::openPageNumberOcrSettingsDialog);
    disconnect(pageNumberOptions, &page_number::OptionsWidget::saveRegionImagesRequested, this,
               &MainWindow::savePageNumberRegions);
  }
  disconnect(m_optionsWidget, &FilterOptionsWidget::restoreSavedRequested, this,
             &MainWindow::restoreSavedSelectContentSettings);
  disconnect(m_optionsWidget, &FilterOptionsWidget::restoreSavedRequested, this,
             &MainWindow::restoreSavedPageLayoutSettings);
  if (auto* documentOcrOptions = qobject_cast<document_ocr::OptionsWidget*>(m_optionsWidget)) {
    disconnect(documentOcrOptions, &document_ocr::OptionsWidget::recognitionDialogRequested, this,
               &MainWindow::showDocumentOcrRecognitionDialog);
    disconnect(documentOcrOptions, &document_ocr::OptionsWidget::doctrBatchRecognitionRequested, this,
               &MainWindow::showDocumentOcrDoctrRecognitionDialog);
    disconnect(documentOcrOptions, &document_ocr::OptionsWidget::peroBatchRecognitionRequested, this,
               &MainWindow::showDocumentOcrPeroRecognitionDialog);
    disconnect(documentOcrOptions, &document_ocr::OptionsWidget::chandraBatchRecognitionRequested, this,
               &MainWindow::showDocumentOcrChandraRecognitionDialog);
    disconnect(documentOcrOptions, &document_ocr::OptionsWidget::chandraRecognitionRequested, this,
               &MainWindow::recognizeDocumentOcrChandraPage);
    disconnect(documentOcrOptions, &document_ocr::OptionsWidget::cancelRecognitionRequested, this,
               &MainWindow::cancelDocumentOcrRecognition);
    disconnect(documentOcrOptions, &document_ocr::OptionsWidget::applyDialogRequested, this,
               &MainWindow::showDocumentOcrApplyDialog);
    disconnect(documentOcrOptions, &document_ocr::OptionsWidget::outputModelChanged, this,
               &MainWindow::setDocumentOcrOutputModel);
    disconnect(documentOcrOptions, &document_ocr::OptionsWidget::rasterExportRequested, this,
               &MainWindow::showDocumentOcrRasterExportDialog);
  }
}

void MainWindow::updateProjectActions() {
  const bool loaded = isProjectLoaded();
  const bool canExport = loaded && !isBatchProcessingInProgress();
  menuPdfToImages->setEnabled(!loaded && m_pdfHelperProcess.isNull());
  actionReloadProject->setEnabled(loaded && !m_projectFile.empty() && !m_waitingForCancelledTasks
                                  && !isBatchProcessingInProgress());
  actionSaveProject->setEnabled(loaded);
  actionSaveProjectAs->setEnabled(loaded);
  actionExportProcessedImages->setEnabled(canExport);
  actionExportPagesToPdf->setEnabled(canExport);
  actionFixDpi->setEnabled(loaded);
  actionRelinking->setEnabled(loaded);
}

void MainWindow::extractPdfImages() {
  runPdfHelper(false);
}

void MainWindow::renderPdfPages() {
  runPdfHelper(true);
}

void MainWindow::cancelPdfOperation() {
  if (!m_pdfCancellationRequested) {
    return;
  }

  const bool wasAlreadyCancelled = m_pdfCancellationRequested->exchange(true);
  if (!wasAlreadyCancelled && m_pdfHelperProgressDialog) {
    m_pdfHelperProgressDialog->setLabelText(tr("Cancelling PDF operation..."));
    m_pdfHelperProgressDialog->setCancelButtonText(tr("Cancelling..."));
  }

  if (m_pdfOptimizationThread) {
    m_pdfOptimizationThread->requestInterruption();
    return;
  }

  if (!m_pdfHelperProcess || m_pdfHelperProcess->state() == QProcess::NotRunning) {
    return;
  }

#if defined(Q_OS_WIN)
  QProcess::execute(QStringLiteral("taskkill"),
                    {QStringLiteral("/PID"), QString::number(m_pdfHelperProcess->processId()), QStringLiteral("/T"),
                     QStringLiteral("/F")});
  if (m_pdfHelperProcess && m_pdfHelperProcess->state() != QProcess::NotRunning) {
    m_pdfHelperProcess->kill();
  }
#else
  QPointer<QProcess> process = m_pdfHelperProcess;
  process->terminate();
  QTimer::singleShot(3000, this, [process]() {
    if (process && process->state() != QProcess::NotRunning) {
      process->kill();
    }
  });
#endif
}

void MainWindow::runPdfHelper(const bool renderPages) {
  if (isProjectLoaded() || m_pdfHelperProcess) {
    return;
  }

  const QString operation = renderPages ? tr("Render PDF Pages to TIFF") : tr("Extract Embedded Images");
#if defined(Q_OS_WIN)
  const QString helperName = renderPages ? QStringLiteral("render-pages.ps1") : QStringLiteral("extract-images.ps1");
  const QString scriptPath = findPdfHelperScript(helperName);
  if (scriptPath.isEmpty()) {
    QMessageBox::warning(this, tr("PDF Tools Unavailable"),
                         tr("The PDF helper scripts could not be found in the application installation."));
    return;
  }
  QString interpreter = QStandardPaths::findExecutable(QStringLiteral("powershell.exe"));
  if (interpreter.isEmpty()) {
    interpreter = QStandardPaths::findExecutable(QStringLiteral("pwsh.exe"));
  }
  if (interpreter.isEmpty()) {
    QMessageBox::warning(this, tr("PowerShell Unavailable"),
                         tr("PowerShell is required to run the PDF helper scripts."));
    return;
  }
#else
  const QString helperName = renderPages ? QStringLiteral("render-pages.sh") : QStringLiteral("extract-images.sh");
  const QString scriptPath = findPdfHelperScript(helperName);
  if (scriptPath.isEmpty()) {
    QMessageBox::warning(this, tr("PDF Tools Unavailable"),
                         tr("The PDF helper scripts could not be found in the application installation."));
    return;
  }
#endif

  const QString initialDirectory = m_initialDirectory.empty() ? QDir::homePath() : core::toQString(m_initialDirectory);
  QDialog setupDialog(this);
  setupDialog.setWindowTitle(operation);
  auto* dialogLayout = new QVBoxLayout(&setupDialog);

  auto* headerLayout = new QHBoxLayout();
  auto* headerIcon = new QLabel(&setupDialog);
  headerIcon->setPixmap(style()->standardIcon(QStyle::SP_MessageBoxQuestion).pixmap(32, 32));
  headerIcon->setAlignment(Qt::AlignTop);
  headerLayout->addWidget(headerIcon, 0, Qt::AlignTop);

  auto* headerTextLayout = new QVBoxLayout();
  auto* heading = new QLabel(operation, &setupDialog);
  QFont headingFont = heading->font();
  headingFont.setBold(true);
  headingFont.setPointSize(headingFont.pointSize() + 2);
  heading->setFont(headingFont);
  headerTextLayout->addWidget(heading);
  const QString descriptionText
      = renderPages
            ? tr("Creates one complete TIFF per PDF page, including text and vector graphics. The selected DPI "
                 "controls output detail. TIFF uses lossless LZW compression; searchable PDF text is not retained.")
            : tr("Extracts embedded images as separate files without composing complete pages. Original pixel "
                 "dimensions and formats are preserved where possible. The image-info report maps each image to "
                 "its PDF page and lists its effective DPI. Text and vector graphics are not included.");
  auto* description = new QLabel(descriptionText, &setupDialog);
  description->setWordWrap(true);
  headerTextLayout->addWidget(description);
  headerLayout->addLayout(headerTextLayout, 1);
  dialogLayout->addLayout(headerLayout);

  auto* fileGroup = new QGroupBox(tr("Input and output"), &setupDialog);
  auto* fileLayout = new QFormLayout(fileGroup);
  auto* pdfPathEdit = new QLineEdit(fileGroup);
  pdfPathEdit->setPlaceholderText(tr("Select a PDF file"));
  pdfPathEdit->setClearButtonEnabled(true);
  auto* pdfBrowseButton = new QPushButton(tr("Browse..."), fileGroup);
  auto* pdfRow = new QWidget(fileGroup);
  auto* pdfRowLayout = new QHBoxLayout(pdfRow);
  pdfRowLayout->setContentsMargins(0, 0, 0, 0);
  pdfRowLayout->addWidget(pdfPathEdit, 1);
  pdfRowLayout->addWidget(pdfBrowseButton);
  fileLayout->addRow(tr("PDF file:"), pdfRow);

  auto* outputDirectoryEdit = new QLineEdit(fileGroup);
  outputDirectoryEdit->setPlaceholderText(renderPages ? tr("Choose where to save the rendered TIFF pages")
                                                      : tr("Choose where to save the extracted images"));
  outputDirectoryEdit->setClearButtonEnabled(true);
  auto* outputBrowseButton = new QPushButton(tr("Browse..."), fileGroup);
  auto* outputRow = new QWidget(fileGroup);
  auto* outputRowLayout = new QHBoxLayout(outputRow);
  outputRowLayout->setContentsMargins(0, 0, 0, 0);
  outputRowLayout->addWidget(outputDirectoryEdit, 1);
  outputRowLayout->addWidget(outputBrowseButton);
  fileLayout->addRow(tr("Output folder:"), outputRow);
  dialogLayout->addWidget(fileGroup);

  QComboBox* dpiSelector = nullptr;
  if (renderPages) {
    auto* settingsGroup = new QGroupBox(tr("Rendering settings"), &setupDialog);
    auto* dpiLayout = new QHBoxLayout(settingsGroup);
    dpiLayout->addWidget(new QLabel(tr("Resolution:"), settingsGroup));
    dpiSelector = new QComboBox(settingsGroup);
    for (const int dpi : constants::COMMON_DPI_PRESETS) {
      dpiSelector->addItem(QString::number(dpi));
    }
    dpiSelector->setEditable(true);
    dpiSelector->setInsertPolicy(QComboBox::NoInsert);
    dpiSelector->setValidator(new QIntValidator(1, 2400, dpiSelector));
    dpiSelector->setCurrentText(QStringLiteral("300"));
    dpiSelector->setToolTip(tr("Choose a common DPI or enter a custom value from 1 to 2400."));
    dpiLayout->addWidget(dpiSelector);
    auto* dpiHint = new QLabel(tr("Higher resolution preserves more detail."), settingsGroup);
    dpiLayout->addWidget(dpiHint);
    dpiLayout->addStretch();
    dialogLayout->addWidget(settingsGroup);
  }
  const QValidator* dpiValidator = dpiSelector ? dpiSelector->lineEdit()->validator() : nullptr;
  const auto parseDpi = [dpiSelector, dpiValidator](bool* conversionSucceeded) {
    if (!dpiSelector || !dpiValidator) {
      *conversionSucceeded = false;
      return 0;
    }
    return dpiValidator->locale().toInt(dpiSelector->currentText(), conversionSucceeded);
  };

  auto* contentsGroup = new QGroupBox(tr("Output folder contents"), &setupDialog);
  auto* contentsLayout = new QVBoxLayout(contentsGroup);
  auto* contents = new QListWidget(contentsGroup);
  contents->setAlternatingRowColors(true);
  contents->setSelectionMode(QAbstractItemView::NoSelection);
  contents->setFocusPolicy(Qt::NoFocus);
  contents->setUniformItemSizes(true);
  contents->setIconSize(QSize(16, 16));
  contents->setMinimumHeight(150);
  contentsLayout->addWidget(contents);
  dialogLayout->addWidget(contentsGroup, 1);

  auto* setupButtons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &setupDialog);
  QPushButton* startButton = setupButtons->button(QDialogButtonBox::Ok);
  startButton->setText(renderPages ? tr("Render TIFF") : tr("Extract Images"));
  startButton->setEnabled(false);
  setupButtons->button(QDialogButtonBox::Cancel)->setDefault(true);
  connect(setupButtons, &QDialogButtonBox::accepted, &setupDialog, &QDialog::accept);
  connect(setupButtons, &QDialogButtonBox::rejected, &setupDialog, &QDialog::reject);
  dialogLayout->addWidget(setupButtons);

  auto refreshOutputContents = [&]() {
    contents->clear();
    const QString outputPath = outputDirectoryEdit->text().trimmed();
    const QDir outputDirectory(outputPath);
    if (outputPath.isEmpty() || !outputDirectory.exists()) {
      contentsGroup->setTitle(tr("Output folder contents"));
      new QListWidgetItem(tr("Select an output folder to preview its contents."), contents);
      return;
    }
    if (!outputDirectory.isReadable()) {
      contentsGroup->setTitle(tr("Output folder contents"));
      new QListWidgetItem(tr("The selected output folder cannot be read."), contents);
      return;
    }

    const QFileInfoList entries
        = outputDirectory.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                                        QDir::DirsFirst | QDir::Name | QDir::IgnoreCase);
    contentsGroup->setTitle(tr("Output folder contents (%1)").arg(entries.size()));
    for (const QFileInfo& entry : entries) {
      const QStyle::StandardPixmap iconType = entry.isDir() ? QStyle::SP_DirIcon : QStyle::SP_FileIcon;
      new QListWidgetItem(style()->standardIcon(iconType), entry.fileName(), contents);
    }
    if (entries.isEmpty()) {
      new QListWidgetItem(tr("The folder is empty."), contents);
    }
  };
  auto updateStartButton = [&]() {
    const QFileInfo pdfInfo(pdfPathEdit->text().trimmed());
    const QFileInfo outputInfo(outputDirectoryEdit->text().trimmed());
    bool dpiIsValid = true;
    if (dpiSelector) {
      bool conversionSucceeded = false;
      const int dpi = parseDpi(&conversionSucceeded);
      dpiIsValid = conversionSucceeded && dpi >= 1 && dpi <= 2400;
    }
    startButton->setEnabled(pdfInfo.isFile() && pdfInfo.isReadable()
                            && pdfInfo.suffix().compare(QStringLiteral("pdf"), Qt::CaseInsensitive) == 0
                            && outputInfo.isDir() && outputInfo.isReadable() && outputInfo.isWritable() && dpiIsValid);
  };
  bool outputDirectoryManuallySet = false;
  connect(pdfPathEdit, &QLineEdit::textChanged, &setupDialog, [&](const QString& path) {
    const QFileInfo pdfInfo(path.trimmed());
    if (!outputDirectoryManuallySet && pdfInfo.isFile()) {
      outputDirectoryEdit->setText(pdfInfo.absolutePath());
    }
    refreshOutputContents();
    updateStartButton();
  });
  connect(outputDirectoryEdit, &QLineEdit::textEdited, &setupDialog,
          [&outputDirectoryManuallySet](const QString&) { outputDirectoryManuallySet = true; });
  connect(outputDirectoryEdit, &QLineEdit::textChanged, &setupDialog, [&](const QString&) {
    refreshOutputContents();
    updateStartButton();
  });
  if (dpiSelector) {
    connect(dpiSelector, &QComboBox::currentTextChanged, &setupDialog, [&](const QString&) { updateStartButton(); });
  }
  connect(pdfBrowseButton, &QPushButton::clicked, &setupDialog, [&]() {
    const QFileInfo currentPdf(pdfPathEdit->text().trimmed());
    const QString dialogDirectory = currentPdf.isFile() ? currentPdf.absolutePath() : initialDirectory;
    const QString selectedPath
        = QFileDialog::getOpenFileName(&setupDialog, tr("Select PDF file"), dialogDirectory, tr("PDF files (*.pdf)"));
    if (!selectedPath.isEmpty()) {
      pdfPathEdit->setText(selectedPath);
    }
  });
  connect(outputBrowseButton, &QPushButton::clicked, &setupDialog, [&]() {
    const QString dialogDirectory
        = outputDirectoryEdit->text().trimmed().isEmpty() ? initialDirectory : outputDirectoryEdit->text().trimmed();
    const QString selectedPath = QFileDialog::getExistingDirectory(&setupDialog, tr("Select output folder"),
                                                                   dialogDirectory, QFileDialog::ShowDirsOnly);
    if (!selectedPath.isEmpty()) {
      outputDirectoryManuallySet = true;
      outputDirectoryEdit->setText(selectedPath);
    }
  });
  refreshOutputContents();
  setupDialog.resize(760, 600);
  setupDialog.setSizeGripEnabled(true);
  if (setupDialog.exec() != QDialog::Accepted) {
    return;
  }

  const QString pdfPath = QFileInfo(pdfPathEdit->text().trimmed()).absoluteFilePath();
  const QString outputDirectoryPath = QDir(outputDirectoryEdit->text().trimmed()).absolutePath();
  bool renderDpiIsValid = false;
  const int renderDpi = renderPages ? parseDpi(&renderDpiIsValid) : 0;
  if (renderPages && (!renderDpiIsValid || renderDpi < 1 || renderDpi > 2400)) {
    QMessageBox::warning(this, tr("PDF Operation Failed"), tr("Enter a valid rendering resolution."));
    return;
  }
  const QString dpiArgument = renderPages ? QString::number(renderDpi) : QString();
  std::shared_ptr<QTemporaryDir> renderStagingDirectory;
  if (renderPages) {
    renderStagingDirectory = std::make_shared<QTemporaryDir>(
        QDir(outputDirectoryPath).filePath(QStringLiteral(".scantailor-render-XXXXXX")));
    if (!renderStagingDirectory->isValid()) {
      QMessageBox::warning(this, tr("PDF Operation Failed"),
                           tr("Could not create a temporary render folder in %1.").arg(outputDirectoryPath));
      return;
    }
  }
  const QString helperOutputDirectoryPath
      = renderStagingDirectory ? renderStagingDirectory->path() : outputDirectoryPath;
  const auto cancellationRequested = std::make_shared<std::atomic_bool>(false);
  m_pdfCancellationRequested = cancellationRequested;

  struct OptimizationSummary {
    int bitonalPages = 0;
    int grayscalePages = 0;
    int indexedColorPages = 0;
    int fullColorPages = 0;
    int unchangedPages = 0;
    QStringList errors;
  };

  auto* process = new QProcess(this);
  process->setProcessEnvironment(ApplicationSettings::getInstance().getExternalToolSettings().pdfEnvironment());
  m_pdfHelperProcess = process;
  auto* progressDialog = new QProgressDialog(
      renderPages ? tr("Rendering PDF pages...") : tr("Extracting embedded images..."), tr("Cancel"), 0, 0, this);
  progressDialog->setWindowTitle(tr("PDF to Images"));
  progressDialog->setWindowModality(Qt::WindowModal);
  progressDialog->setMinimumDuration(0);
  progressDialog->setAutoClose(false);
  progressDialog->setAutoReset(false);
  progressDialog->setWindowFlag(Qt::WindowCloseButtonHint, false);
  m_pdfHelperProgressDialog = progressDialog;

  connect(progressDialog, &QProgressDialog::canceled, this, &MainWindow::cancelPdfOperation);
  const auto finishOperation = [this, process]() {
    if (m_pdfHelperProcess == process) {
      m_pdfHelperProcess = nullptr;
      m_pdfCancellationRequested.reset();
      if (m_pdfHelperProgressDialog) {
        m_pdfHelperProgressDialog->close();
        m_pdfHelperProgressDialog->deleteLater();
        m_pdfHelperProgressDialog = nullptr;
      }
      updateProjectActions();
    }
    process->deleteLater();
  };
  connect(process, &QProcess::errorOccurred, this,
          [this, process, operation, cancellationRequested, finishOperation](const QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart || m_pdfHelperProcess != process) {
              return;
            }
            const QString errorMessage = process->errorString();
            const bool wasCancelled = cancellationRequested->load();
            finishOperation();
            if (!wasCancelled) {
              QMessageBox::warning(this, tr("PDF Operation Failed"),
                                   tr("Could not start %1:\n%2").arg(operation, errorMessage));
            }
          });
  connect(
      process, &QProcess::finished, this,
      [this, process, operation, renderPages, renderDpi, outputDirectoryPath, helperOutputDirectoryPath,
       renderStagingDirectory, cancellationRequested,
       finishOperation](const int exitCode, const QProcess::ExitStatus exitStatus) {
        const QString output = QString::fromLocal8Bit(process->readAllStandardOutput()).trimmed();
        const QString errorOutput = QString::fromLocal8Bit(process->readAllStandardError()).trimmed();

        if (cancellationRequested->load()) {
          finishOperation();
          return;
        }

        if (exitStatus == QProcess::NormalExit && exitCode == 0) {
          if (renderPages) {
            QStringList renderedFiles;
            const QDir stagingDirectory(helperOutputDirectoryPath);
            for (const QFileInfo& entry :
                 stagingDirectory.entryInfoList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDir::Name)) {
              if (entry.suffix().compare(QStringLiteral("tif"), Qt::CaseInsensitive) != 0
                  && entry.suffix().compare(QStringLiteral("tiff"), Qt::CaseInsensitive) != 0) {
                continue;
              }
              renderedFiles.append(entry.absoluteFilePath());
            }

            if (renderedFiles.isEmpty()) {
              finishOperation();
              QMessageBox::warning(
                  this, tr("PDF Optimization Failed"),
                  tr("The PDF renderer completed, but no newly created page TIFFs were found in the output folder."));
              return;
            }

            if (m_pdfHelperProgressDialog) {
              m_pdfHelperProgressDialog->setLabelText(tr("Analyzing and optimizing rendered TIFF pages..."));
            }
            auto summary = std::make_shared<OptimizationSummary>();
            auto* optimizationThread = QThread::create([renderedFiles, renderDpi, summary, cancellationRequested]() {
              for (const QString& filePath : renderedFiles) {
                if (cancellationRequested->load()) {
                  break;
                }
                const auto result = TiffWriter::optimizeRenderedPdfPage(filePath, renderDpi);
                switch (result.mode) {
                  case TiffWriter::RenderedPageColorMode::Bitonal:
                    ++summary->bitonalPages;
                    break;
                  case TiffWriter::RenderedPageColorMode::Grayscale:
                    ++summary->grayscalePages;
                    break;
                  case TiffWriter::RenderedPageColorMode::IndexedColor:
                    ++summary->indexedColorPages;
                    break;
                  case TiffWriter::RenderedPageColorMode::FullColor:
                    ++summary->fullColorPages;
                    break;
                  case TiffWriter::RenderedPageColorMode::Unsupported:
                    ++summary->unchangedPages;
                    break;
                  case TiffWriter::RenderedPageColorMode::Error:
                    summary->errors.append(QFileInfo(filePath).fileName() + QStringLiteral(": ") + result.errorMessage);
                    break;
                }
              }
            });
            optimizationThread->setParent(this);
            m_pdfOptimizationThread = optimizationThread;
            connect(optimizationThread, &QThread::finished, this,
                    [this, optimizationThread, summary, renderedFiles, output, operation, outputDirectoryPath,
                     renderStagingDirectory, cancellationRequested, finishOperation]() {
                      m_pdfOptimizationThread = nullptr;
                      optimizationThread->deleteLater();

                      if (cancellationRequested->load()) {
                        finishOperation();
                        return;
                      }

                      QStringList publishedFiles;
                      QString publishError;
                      for (const QString& filePath : renderedFiles) {
                        const QString destination = QDir(outputDirectoryPath).filePath(QFileInfo(filePath).fileName());
                        if (QFileInfo::exists(destination) || !QFile::rename(filePath, destination)) {
                          publishError = tr("Could not publish rendered page without overwriting an existing file: %1")
                                             .arg(destination);
                          break;
                        }
                        publishedFiles.append(destination);
                      }
                      if (!publishError.isEmpty()) {
                        QStringList rollbackFailures;
                        for (const QString& publishedFile : publishedFiles) {
                          if (!QFile::remove(publishedFile) && QFileInfo::exists(publishedFile)) {
                            rollbackFailures.append(publishedFile);
                          }
                        }
                        if (!rollbackFailures.isEmpty()) {
                          publishError += tr("\nCould not remove partially published files: %1")
                                              .arg(rollbackFailures.join(QLatin1Char('\n')));
                        }
                        finishOperation();
                        QMessageBox::warning(this, tr("PDF Operation Failed"), publishError);
                        return;
                      }

                      finishOperation();

                      QString message = output.isEmpty() ? tr("The PDF operation completed successfully.") : output;
                      if (renderStagingDirectory) {
                        message.replace(renderStagingDirectory->path(), outputDirectoryPath);
                      }
                      message += tr("\n\nPage storage: %1 bilevel, %2 grayscale, %3 indexed-color, "
                                    "%4 full-color; %5 unchanged.")
                                     .arg(summary->bitonalPages)
                                     .arg(summary->grayscalePages)
                                     .arg(summary->indexedColorPages)
                                     .arg(summary->fullColorPages)
                                     .arg(summary->unchangedPages);
                      if (!summary->errors.isEmpty()) {
                        message += tr("\n\nSome rendered pages could not be optimized:\n%1")
                                       .arg(summary->errors.join(QLatin1Char('\n')));
                        QMessageBox::warning(this, tr("PDF Optimization Incomplete"), message);
                      } else if (summary->bitonalPages + summary->grayscalePages + summary->indexedColorPages
                                     + summary->fullColorPages + summary->unchangedPages
                                 != renderedFiles.size()) {
                        message += tr("\nSome pages were not accounted for during optimization.");
                        QMessageBox::warning(this, tr("PDF Optimization Incomplete"), message);
                      } else {
                        QMessageBox::information(this, operation, message);
                      }
                    });
            optimizationThread->start();
            return;
          }

          finishOperation();
          const QString message = output.isEmpty() ? tr("The PDF operation completed successfully.") : output;
          QMessageBox::information(this, operation, message);
          return;
        }

        finishOperation();
        const QString detail
            = errorOutput.isEmpty() ? tr("The helper exited with code %1.").arg(exitCode) : errorOutput;
        QMessageBox::warning(this, tr("PDF Operation Failed"), detail);
      });

  progressDialog->show();
#if defined(Q_OS_WIN)
  QStringList arguments{QStringLiteral("-NoProfile"),
                        QStringLiteral("-NonInteractive"),
                        QStringLiteral("-ExecutionPolicy"),
                        QStringLiteral("Bypass"),
                        QStringLiteral("-File"),
                        scriptPath,
                        QStringLiteral("-PdfPath"),
                        pdfPath,
                        QStringLiteral("-OutputDirectory"),
                        helperOutputDirectoryPath};
  if (renderPages) {
    arguments << QStringLiteral("-Dpi") << dpiArgument;
  }
  process->start(interpreter, arguments);
#else
  QStringList arguments;
  if (renderPages) {
    arguments << QStringLiteral("--dpi") << dpiArgument;
  }
  arguments << pdfPath << helperOutputDirectoryPath;
  process->start(scriptPath, arguments);
#endif
  updateProjectActions();
}

bool MainWindow::isBatchProcessingInProgress() const {
  return m_batchQueue != nullptr;
}

bool MainWindow::isProjectLoaded() const {
  return !m_outFileNameGen.outDir().empty();
}

bool MainWindow::isBelowSelectContent() const {
  return isBelowSelectContent(m_curFilter);
}

bool MainWindow::isBelowSelectContent(const int filterIdx) const {
  return filterIdx > m_stages->selectContentFilterIdx();
}

bool MainWindow::isBelowFixOrientation(int filterIdx) const {
  return filterIdx > m_stages->fixOrientationFilterIdx();
}

bool MainWindow::isOutputFilter() const {
  return isOutputFilter(m_curFilter);
}

bool MainWindow::isOutputFilter(const int filterIdx) const {
  return filterIdx == m_stages->outputFilterIdx();
}

PageView MainWindow::getCurrentView() const {
  return m_stages->filterAt(m_curFilter)->getView();
}

void MainWindow::updateMainArea() {
  if (m_waitingForCancelledTasks) {
    filterList->setBatchProcessingPossible(false);
    return;
  }

  if (m_pages->numImages() == 0) {
    filterList->setBatchProcessingPossible(false);
    setDockWidgetsVisible(false);
    showNewOpenProjectPanel();
    m_statusBarPanel->clear();
  } else if (isBatchProcessingInProgress()) {
    filterList->setBatchProcessingPossible(false);
    setImageWidget(m_batchProcessingWidget.get(), KEEP_OWNERSHIP);
  } else {
    setDockWidgetsVisible(true);
    const PageInfo page(m_thumbSequence->selectionLeader());
    if (page.isNull()) {
      filterList->setBatchProcessingPossible(false);
      removeImageWidget();
      removeFilterOptionsWidget();
    } else {
      // Note that loadPageInteractive may reset it to false.
      filterList->setBatchProcessingPossible(m_curFilter != m_stages->documentOcrFilterIdx());
      PageSequence pageSequence = m_thumbSequence->toPageSequence();
      if (pageSequence.numPages() > 0) {
        m_statusBarPanel->updatePage(pageSequence.pageNo(page.id()) + 1, pageSequence.numPages(), page.id());
      }
      loadPageInteractive(page);
    }
  }
}

bool MainWindow::checkReadyForOutput(const PageId* ignore) const {
  return m_stages->pageLayoutFilter()->checkReadyForOutput(*m_pages, ignore);
}

void MainWindow::loadPageInteractive(const PageInfo& page) {
  assert(!isBatchProcessingInProgress());

  const PageInfo previousPage = m_interactiveQueue->pageInfoForTask(m_interactiveTask.lock());
  m_interactiveQueue->cancelAndClear();

  if (m_curFilter >= m_stages->selectContentFilterIdx() && !m_workerThreadPool->isIdle()) {
    m_pendingFilter = m_curFilter;
    if (previousPage.isNull()) {
      m_reconcileContent = true;
    } else {
      m_dirtyContentImages.insert(previousPage.imageId());
    }
    waitForCancelledTasks();
    return;
  }

  if (isOutputFilter() && !checkReadyForOutput(&page.id())) {
    filterList->setBatchProcessingPossible(false);

    const QString errText(
        tr("Output is not yet possible, as the final size"
           " of pages is not yet known.\nTo determine it,"
           " run batch processing at \"Select Content\" or"
           " \"Margins\"."));

    removeFilterOptionsWidget();
    setImageWidget(new ErrorWidget(errText), TRANSFER_OWNERSHIP);
    return;
  }

  for (int i = 0; i < m_stages->count(); i++) {
    m_stages->filterAt(i)->loadDefaultSettings(page);
  }

  if (!isBatchProcessingInProgress()) {
    if (m_imageFrameLayout->indexOf(m_processingIndicationWidget.get()) != -1) {
      m_processingIndicationWidget->processingRestartedEffect();
    }
    bool currentWidgetIsImage = false;
    for (int i = 0; i < m_imageFrameLayout->count(); ++i) {
      QWidget* const currentWidget = m_imageFrameLayout->widget(i);
      if (findPrimaryImageView(currentWidget) || Utils::castOrFindChild<document_ocr::Editor*>(currentWidget)) {
        currentWidgetIsImage = true;
        break;
      }
    }
    m_processingIndicationWidget->setBackgroundFadeEnabled(!currentWidgetIsImage);
    setImageWidget(m_processingIndicationWidget.get(), KEEP_OWNERSHIP, nullptr, currentWidgetIsImage);
    m_stages->filterAt(m_curFilter)->preUpdateUI(this, page);
  }

  assert(m_thumbnailCache);

  m_interactiveQueue->cancelAndClear();
  const BackgroundTaskPtr task = createCompositeTask(page, m_curFilter, false, m_debug);
  m_interactiveTask = task;
  m_interactiveQueue->addProcessingTask(page, task);
  m_workerThreadPool->submitTask(m_interactiveQueue->takeForProcessing());
}  // MainWindow::loadPageInteractive

void MainWindow::updateWindowTitle() {
  QString projectName;

  if (m_projectFile.empty()) {
    projectName = tr("Unnamed");
  } else {
    projectName = QFileInfo(core::toQString(m_projectFile)).completeBaseName();
  }
  const QString version(QString::fromUtf8(VERSION));
  setWindowTitle(tr("[*] %2 - %3 [%1bit]")
                     .arg(sizeof(void*) * 8)
                     .arg(projectName)
                     .arg(QString::fromUtf8(APPLICATION_DISPLAY_NAME)));
  setWindowModified(m_projectModified);
}

void MainWindow::updateProjectModifiedState() {
  if (isProjectLoaded()) {
    ProjectWriter writer(m_pages, m_selectedPage, m_outFileNameGen);
    const ProjectSettingsSnapshot currentSettings = ProjectSettingsSnapshot::capture(writer, m_stages->filters());
    m_projectSettingsModified = updateSavedSettingsIndicators(currentSettings);
  } else {
    m_projectPagesModified = false;
    m_projectSettingsModified = false;
    m_projectSettingsChangedPages.clear();
    m_changedFilterSettings.clear();
    filterList->setFilterSettingsChanged(m_changedFilterSettings);
  }

  updateProjectModifiedIndicator();
}

void MainWindow::updateProjectModifiedIndicator() {
  const bool missingProjectFile
      = isProjectLoaded() && (m_projectFile.empty() || !QFileInfo::exists(core::toQString(m_projectFile)));
  const bool selectedPageChanged
      = isProjectLoaded() && m_selectedPage.get(PAGE_VIEW) != m_savedSelectedPage.get(PAGE_VIEW);
  m_projectModified
      = isProjectLoaded()
        && (missingProjectFile || selectedPageChanged || m_projectPagesModified || m_projectSettingsModified);
  setWindowModified(m_projectModified);
}

bool MainWindow::updateSavedSettingsIndicators(const ProjectSettingsSnapshot& currentSettings) {
  ProjectSettingsSnapshot::Difference difference;
  if (m_savedProjectSettings) {
    difference = currentSettings.differenceFrom(*m_savedProjectSettings);
  } else {
    difference.changedFilters.assign(m_stages->filters().size(), false);
  }

  const std::set<PageId> changedPages(difference.changedPages.begin(), difference.changedPages.end());
  const std::set<PageId> previouslyChangedPages(m_projectSettingsChangedPages);
  m_projectSettingsChangedPages = changedPages;
  updateSelectContentRestoreState(changedPages);
  updatePageLayoutRestoreState(changedPages);

  for (const PageId& pageId : previouslyChangedPages) {
    if (changedPages.find(pageId) == changedPages.end()) {
      m_thumbSequence->invalidateThumbnail(pageId);
    }
  }
  for (const PageId& pageId : changedPages) {
    if (previouslyChangedPages.find(pageId) == previouslyChangedPages.end()) {
      m_thumbSequence->invalidateThumbnail(pageId);
    }
  }

  const bool modified = !difference.changedPages.empty()
                        || std::any_of(difference.changedFilters.cbegin(), difference.changedFilters.cend(),
                                       [](const bool changed) { return changed; });
  m_changedFilterSettings = std::move(difference.changedFilters);
  filterList->setFilterSettingsChanged(m_changedFilterSettings);
  return modified;
}

void MainWindow::updateSelectContentRestoreState(const std::set<PageId>& changedPages) {
  if (!m_stages) {
    return;
  }

  std::set<PageId> savedPageIds;
  if (m_savedProjectSettings) {
    const auto& pageIds = m_savedProjectSettings->pageIds();
    savedPageIds.insert(pageIds.begin(), pageIds.end());
  }
  m_stages->selectContentFilter()->setRestoreSavedPageIds(savedPageIds, changedPages);
}

void MainWindow::updatePageLayoutRestoreState(const std::set<PageId>& changedPages) {
  if (!m_stages) {
    return;
  }

  std::set<PageId> savedPageIds;
  if (m_savedProjectSettings) {
    for (const PageId& pageId : m_savedProjectSettings->pageIds()) {
      if (m_savedProjectSettings->pageLayoutValues(pageId)) {
        savedPageIds.insert(pageId);
      }
    }
  }
  m_stages->pageLayoutFilter()->setRestoreSavedPageIds(savedPageIds, changedPages);
}

void MainWindow::restoreSavedSelectContentSettings(const std::set<PageId>& pages) {
  if (!m_stages || !m_savedProjectSettings || pages.empty()) {
    return;
  }

  std::set<PageId> restoredPages;
  const auto& filter = m_stages->selectContentFilter();
  for (const PageId& pageId : pages) {
    if (!m_savedProjectSettings->hasPage(pageId)) {
      continue;
    }
    filter->restorePageParams(pageId, m_savedProjectSettings->selectContentPageParams(pageId));
    restoredPages.insert(pageId);
  }
  if (restoredPages.empty()) {
    return;
  }

  if (restoredPages.size() == 1) {
    m_thumbSequence->invalidateThumbnail(*restoredPages.begin());
  } else {
    m_thumbSequence->invalidateAllThumbnails();
  }
  if (restoredPages.find(m_thumbSequence->selectionLeader().id()) != restoredPages.end()) {
    reloadRequested();
  }
  projectSettingsChanged();
}

void MainWindow::restoreSavedPageLayoutSettings(const std::set<PageId>& pages) {
  if (!m_stages || !m_savedProjectSettings || pages.empty()) {
    return;
  }

  std::set<PageId> restoredPages;
  const auto& filter = m_stages->pageLayoutFilter();
  for (const PageId& pageId : pages) {
    const auto values = m_savedProjectSettings->pageLayoutValues(pageId);
    if (!values) {
      continue;
    }
    filter->restorePageSettings(
        pageId, page_layout::Filter::SavedPageSettings{values->hardMargins, values->alignment, values->autoMargins});
    restoredPages.insert(pageId);
  }
  if (restoredPages.empty()) {
    return;
  }

  m_thumbSequence->invalidateAllThumbnails();
  reloadRequested();
  projectSettingsChanged();
}

/**
 * \brief Closes the currently project, prompting to save it if necessary.
 *
 * \return true if the project was closed, false if the user cancelled the process.
 */
bool MainWindow::closeProjectInteractive() {
  if (m_waitingForCancelledTasks) {
    QMessageBox::information(this, tr("Please wait"), tr("Cancelled tasks are still finishing. Please try again."));
    return false;
  }
  if (!isProjectLoaded()) {
    return true;
  }

  if (m_projectFile.empty()) {
    switch (promptProjectSave()) {
      case SAVE:
        if (!saveProjectInteractive()) {
          return false;
        }
        break;
      case DONT_SAVE:
        break;
      case CANCEL:
        return false;
    }
    closeProjectWithoutSaving();
    return true;
  }

  const QFileInfo projectFile(core::toQString(m_projectFile));
  const QFileInfo backupFile(projectFile.absoluteDir(), QString::fromLatin1("Backup.") + projectFile.fileName());
  const QString backupFilePath(backupFile.absoluteFilePath());
  const QString backupSidecarPath(core::toQString(projectOcrSidecarPath(core::toFileSystemPath(backupFilePath))));
  const auto removeTemporaryBackup = [&] {
    QFile::remove(backupFilePath);
    QFile::remove(backupSidecarPath);
  };

  ProjectWriter writer(m_pages, m_selectedPage, m_outFileNameGen);

  if (!writer.write(core::toFileSystemPath(backupFilePath), m_stages->filters())) {
    removeTemporaryBackup();
    switch (promptProjectSave()) {
      case SAVE:
        if (!saveProjectInteractive()) {
          return false;
        }
        break;
      case DONT_SAVE:
        break;
      case CANCEL:
        return false;
    }
    closeProjectWithoutSaving();
    return true;
  }

  if (compareFiles(core::toQString(m_projectFile), backupFilePath)) {
    // The project hasn't really changed.
    removeTemporaryBackup();
    closeProjectWithoutSaving();
    return true;
  }

  switch (promptProjectSave()) {
    case SAVE:
      if (!saveProjectInteractive()) {
        removeTemporaryBackup();
        return false;
      }
      [[fallthrough]];
    case DONT_SAVE:
      removeTemporaryBackup();
      break;
    case CANCEL:
      removeTemporaryBackup();
      return false;
  }

  closeProjectWithoutSaving();
  return true;
}  // MainWindow::closeProjectInteractive

void MainWindow::closeProjectWithoutSaving() {
  auto pages = std::make_shared<ProjectPages>();
  switchToNewProject(pages, {});
}

bool MainWindow::saveProjectWithFeedback(const std::filesystem::path& projectFile) {
  ProjectWriter writer(m_pages, m_selectedPage, m_outFileNameGen);

  QString errorMessage;
  if (!writer.write(projectFile, m_stages->filters(), &errorMessage,
                    ApplicationSettings::getInstance().getProjectBackupCount())) {
    const QString message = errorMessage.isEmpty() ? tr("Error saving the project file!")
                                                   : tr("Error saving the project file!\n\n%1").arg(errorMessage);
    QMessageBox::warning(this, tr("Error"), message);
    return false;
  }
  m_savedProjectSettings = ProjectSettingsSnapshot::capture(writer, m_stages->filters());
  updateSavedSettingsIndicators(*m_savedProjectSettings);
  m_savedSelectedPage = m_selectedPage;
  m_projectPagesModified = false;
  m_projectSettingsModified = false;
  m_projectModified = false;
  setWindowModified(false);
  return true;
}

/**
 * Note: showInsertFileDialog(BEFORE, PageInfo()) is legal and means inserting at the end.
 */
void MainWindow::showInsertFileDialog(BeforeOrAfter beforeOrAfter, const PageInfo& existingPage) {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }
  const ImageId& existing = existingPage.imageId();
  // We need to filter out files already in project (issue #88: use normalized paths so
  // dialog and project paths compare correctly when project already has images).
  class ProxyModel : public QSortFilterProxyModel {
   public:
    explicit ProxyModel(const ProjectPages& pages) {
      setDynamicSortFilter(true);

      const PageSequence sequence(pages.toPageSequence(IMAGE_VIEW));
      for (const PageInfo& page : sequence) {
        const QString path(QFileInfo(core::toQString(page.imageId().filePath())).absoluteFilePath());
        if (!path.isEmpty()) {
          m_inProjectPaths.insert(QDir::cleanPath(path));
        }
      }
    }

   protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override {
      const QModelIndex idx = sourceModel()->index(sourceRow, 0, sourceParent);
      const QVariant data(idx.data(QFileSystemModel::FilePathRole));
      if (data.isNull()) {
        return true;
      }
      const QString path(QDir::cleanPath(QFileInfo(data.toString()).absoluteFilePath()));
      return !m_inProjectPaths.contains(path);
    }

    bool lessThan(const QModelIndex& left, const QModelIndex& right) const override { return left.row() < right.row(); }

   private:
    QSet<QString> m_inProjectPaths;
  };

  QString dialogDir;
  if (existing.isNull()) {
    dialogDir = m_projectFile.empty() ? core::toQString(m_initialDirectory)
                                      : QFileInfo(core::toQString(m_projectFile)).absolutePath();
  } else {
    dialogDir = QFileInfo(existing.filePath()).absolutePath();
    if (dialogDir.isEmpty()) {
      dialogDir = m_projectFile.empty() ? core::toQString(m_initialDirectory)
                                        : QFileInfo(core::toQString(m_projectFile)).absolutePath();
    }
  }
  if (dialogDir.isEmpty() || !QDir(dialogDir).exists()) {
    dialogDir = QDir::homePath();
  }
  const QString dialogTitle
      = existing.isNull() ? tr("Files to insert")
                          : (beforeOrAfter == BEFORE ? tr("Files to insert before %1") : tr("Files to insert after %1"))
                                .arg(insertTargetLabel(existingPage));
  auto dialog = std::make_unique<QFileDialog>(this, dialogTitle, dialogDir);
  dialog->setFileMode(QFileDialog::ExistingFiles);
  dialog->setOption(QFileDialog::DontUseNativeDialog, true);
  dialog->setProxyModel(new ProxyModel(*m_pages));
  dialog->setNameFilter(tr("Images not in project (%1)").arg("*.png *.tiff *.tif *.jpeg *.jpg"));
  // XXX: Adding individual pages from a multi-page TIFF where
  // some of the pages are already in project is not supported right now.
  if (dialog->exec() != QDialog::Accepted) {
    return;
  }

  QStringList files(dialog->selectedFiles());
  if (files.empty()) {
    return;
  }

  // The order of items returned by QFileDialog is platform-dependent,
  // so we enforce our own ordering.
  std::sort(files.begin(), files.end(), SmartFilenameOrdering());

  // I suspect on some platforms it may be possible to select the same file twice,
  // so to be safe, remove duplicates.
  files.erase(std::unique(files.begin(), files.end()), files.end());


  std::vector<ImageFileInfo> newFiles;
  std::vector<QString> loadedFiles;
  std::vector<QString> failedFiles;  // Those we failed to read metadata from.
  // dialog->selectedFiles() returns file list in reverse order.
  for (int i = files.size() - 1; i >= 0; --i) {
    const QFileInfo fileInfo(files[i]);
    ImageFileInfo imageFileInfo(fileInfo, std::vector<ImageMetadata>());

    const ImageMetadataLoader::Status status = ImageMetadataLoader::load(
        core::toFileSystemPath(files.at(i)),
        [&](const ImageMetadata& metadata) { imageFileInfo.imageInfo().push_back(metadata); });

    if (status == ImageMetadataLoader::LOADED) {
      newFiles.push_back(imageFileInfo);
      loadedFiles.push_back(fileInfo.absoluteFilePath());
    } else {
      failedFiles.push_back(fileInfo.absoluteFilePath());
    }
  }

  if (!failedFiles.empty()) {
    auto errDialog = std::make_unique<LoadFilesStatusDialog>(this);
    errDialog->setLoadedFiles(loadedFiles);
    errDialog->setFailedFiles(failedFiles);
    errDialog->setOkButtonName(QString(" %1 ").arg(tr("Skip failed files")));
    if ((errDialog->exec() != QDialog::Accepted) || loadedFiles.empty()) {
      return;
    }
  }

  // Check if there is at least one DPI that's not OK.
  if (std::find_if(newFiles.begin(), newFiles.end(), [&](const ImageFileInfo& p) -> bool { return !p.isDpiOK(); })
      != newFiles.end()) {
    auto dpiDialog = std::make_unique<FixDpiDialog>(newFiles, this);
    dpiDialog->setWindowModality(Qt::WindowModal);
    if (dpiDialog->exec() != QDialog::Accepted) {
      return;
    }

    newFiles = dpiDialog->files();
  }

  // Actually insert the new pages.
  for (const ImageFileInfo& file : newFiles) {
    int imageNum = -1;  // Zero-based image number in a multi-page TIFF.
    for (const ImageMetadata& metadata : file.imageInfo()) {
      ++imageNum;

      const int numSubPages = ProjectPages::adviseNumberOfLogicalPages(metadata, OrthogonalRotation());
      const ImageInfo imageInfo(ImageId(core::toFileSystemPath(file.fileInfo().absoluteFilePath()), imageNum), metadata,
                                numSubPages, false, false);
      insertImage(imageInfo, beforeOrAfter, existing);
    }
  }
}  // MainWindow::showInsertFileDialog

void MainWindow::showRemovePagesDialog(const std::set<PageId>& pages) {
  auto dialog = std::make_unique<QDialog>(this);
  Ui::RemovePagesDialog ui;
  ui.setupUi(dialog.get());
  ui.icon->setPixmap(style()->standardIcon(QStyle::SP_MessageBoxQuestion).pixmap(48, 48));

  ui.text->setText(ui.text->text().arg(pages.size()));

  QPushButton* removeBtn = ui.buttonBox->button(QDialogButtonBox::Ok);
  removeBtn->setText(tr("Remove"));

  dialog->setWindowModality(Qt::WindowModal);
  if (dialog->exec() == QDialog::Accepted) {
    removeFromProject(pages);
    eraseOutputFiles(pages);
  }
}

/**
 * Note: insertImage(..., BEFORE, ImageId()) is legal and means inserting at the end.
 */
void MainWindow::insertImage(const ImageInfo& newImage, BeforeOrAfter beforeOrAfter, ImageId existing) {
  std::vector<PageInfo> pages(m_pages->insertImage(newImage, beforeOrAfter, existing, getCurrentView()));

  if (beforeOrAfter == BEFORE) {
    // The second one will be inserted first, then the first
    // one will be inserted BEFORE the second one.
    std::reverse(pages.begin(), pages.end());
  }

  for (const PageInfo& pageInfo : pages) {
    m_outFileNameGen.disambiguator()->registerFile(pageInfo.imageId().filePath());
    m_thumbSequence->insert(pageInfo, beforeOrAfter, existing);
    existing = pageInfo.imageId();
  }
}

void MainWindow::removeFromProject(const std::set<PageId>& pages) {
  cancelPageNumberRecognitionQueue();
  m_interactiveQueue->cancelAndRemove(pages);
  if (m_batchQueue) {
    m_batchQueue->cancelAndRemove(pages);
  }

  m_pages->removePages(pages);


  const PageSequence itemsInOrder = m_thumbSequence->toPageSequence();
  std::set<PageId> newSelection;

  bool selectFirstNonDeleted = false;
  if (itemsInOrder.numPages() > 0) {
    // if first page was deleted select first not deleted page
    // otherwise select last not deleted page from beginning
    selectFirstNonDeleted = pages.find(itemsInOrder.pageAt(0).id()) != pages.end();

    PageId lastNonDeleted;
    for (const PageInfo& page : itemsInOrder) {
      const PageId& id = page.id();
      const bool wasDeleted = (pages.find(id) != pages.end());

      if (!wasDeleted) {
        if (selectFirstNonDeleted) {
          m_thumbSequence->setSelection(id);
          newSelection.insert(id);
          break;
        } else {
          lastNonDeleted = id;
        }
      } else if (!selectFirstNonDeleted && !lastNonDeleted.isNull()) {
        m_thumbSequence->setSelection(lastNonDeleted);
        newSelection.insert(lastNonDeleted);
        break;
      }
    }

    m_thumbSequence->removePages(pages);

    if (newSelection.empty()) {
      // fallback to old behaviour
      if (m_thumbSequence->selectionLeader().isNull()) {
        m_thumbSequence->setSelection(m_thumbSequence->firstPage().id());
      }
    }
  }

  updateMainArea();
}  // MainWindow::removeFromProject

void MainWindow::eraseOutputFiles(const std::set<PageId>& pages) {
  std::vector<PageId::SubPage> eraseVariations;
  eraseVariations.reserve(3);

  for (const PageId& pageId : pages) {
    eraseVariations.clear();
    switch (pageId.subPage()) {
      case PageId::SINGLE_PAGE:
        eraseVariations.push_back(PageId::SINGLE_PAGE);
        eraseVariations.push_back(PageId::LEFT_PAGE);
        eraseVariations.push_back(PageId::RIGHT_PAGE);
        break;
      case PageId::LEFT_PAGE:
        eraseVariations.push_back(PageId::SINGLE_PAGE);
        eraseVariations.push_back(PageId::LEFT_PAGE);
        break;
      case PageId::RIGHT_PAGE:
        eraseVariations.push_back(PageId::SINGLE_PAGE);
        eraseVariations.push_back(PageId::RIGHT_PAGE);
        break;
    }

    for (PageId::SubPage subpage : eraseVariations) {
      QFile::remove(core::toQString(m_outFileNameGen.filePathFor(PageId(pageId.imageId(), subpage))));
    }
  }
}

BackgroundTaskPtr MainWindow::createCompositeTask(const PageInfo& page,
                                                  const int lastFilterIdx,
                                                  const bool batch,
                                                  bool debug,
                                                  QString pageNumberRegionOutputPath,
                                                  const bool forcePageNumberRecognition,
                                                  QString documentOcrRasterOutputPath,
                                                  const std::optional<document_ocr::OutputModel> forceDocumentOcrModel,
                                                  const bool skipExistingDocumentOcrResults,
                                                  const bool forceChandra,
                                                  QStringList chandraMergePages,
                                                  const bool chandraFullProject) {
  std::shared_ptr<fix_orientation::Task> fixOrientationTask;
  std::shared_ptr<page_split::Task> pageSplitTask;
  std::shared_ptr<deskew::Task> deskewTask;
  std::shared_ptr<select_content::Task> selectContentTask;
  std::shared_ptr<page_layout::Task> pageLayoutTask;
  std::shared_ptr<page_number::Task> pageNumberTask;
  std::shared_ptr<document_ocr::Task> documentOcrTask;
  std::shared_ptr<dewarp::Task> dewarpTask;
  std::shared_ptr<output::Task> outputTask;

  if (batch) {
    debug = false;
  }

  if (lastFilterIdx >= m_stages->documentOcrFilterIdx()) {
    const QString outputRasterPath = core::toQString(m_outFileNameGen.filePathFor(page.id()));
    documentOcrTask = m_stages->documentOcrFilter()->createTask(
        page.id(), batch, forceDocumentOcrModel, outputRasterPath, std::move(documentOcrRasterOutputPath),
        skipExistingDocumentOcrResults, forceChandra, std::move(chandraMergePages), chandraFullProject);
    debug = false;
  }
  if (lastFilterIdx >= m_stages->outputFilterIdx()) {
    outputTask = m_stages->outputFilter()->createTask(page.id(), m_thumbnailCache, m_outFileNameGen, batch, debug,
                                                      documentOcrTask);
    debug = false;
  }
  if (lastFilterIdx >= m_stages->pageNumberFilterIdx()) {
    pageNumberTask = m_stages->pageNumberFilter()->createTask(
        page.id(), outputTask, batch, std::move(pageNumberRegionOutputPath), forcePageNumberRecognition);
    debug = false;
  }
  if (lastFilterIdx >= m_stages->dewarpFilterIdx()) {
    dewarpTask = m_stages->dewarpFilter()->createTask(page.id(), pageNumberTask, batch);
    debug = false;
  }
  if (lastFilterIdx >= m_stages->pageLayoutFilterIdx()) {
    pageLayoutTask = m_stages->pageLayoutFilter()->createTask(page.id(), dewarpTask, batch, debug);
    debug = false;
  }
  if (lastFilterIdx >= m_stages->selectContentFilterIdx()) {
    selectContentTask = m_stages->selectContentFilter()->createTask(page.id(), pageLayoutTask, batch, debug);
    debug = false;
  }
  if (lastFilterIdx >= m_stages->deskewFilterIdx()) {
    deskewTask = m_stages->deskewFilter()->createTask(page.id(), selectContentTask, batch, debug);
    debug = false;
  }
  if (lastFilterIdx >= m_stages->pageSplitFilterIdx()) {
    pageSplitTask = m_stages->pageSplitFilter()->createTask(page, deskewTask, batch, debug);
    debug = false;
  }
  if (lastFilterIdx >= m_stages->fixOrientationFilterIdx()) {
    fixOrientationTask = m_stages->fixOrientationFilter()->createTask(page.id(), pageSplitTask, batch);
    debug = false;
  }
  assert(fixOrientationTask);
  std::function<FilterResultPtr(const TaskStatus&)> documentOcrFastPath;
  if (skipExistingDocumentOcrResults && forceChandra && isOutputCacheCurrent(page)) {
    const QString sourceFilePath = core::toQString(page.id().imageId().filePath());
    const QString outputRasterPath = core::toQString(m_outFileNameGen.filePathFor(page.id()));
    const QByteArray sourceSignature = document_ocr::Filter::outputRasterFileSignature(sourceFilePath);
    const QByteArray outputSignature = document_ocr::Filter::outputRasterFileSignature(outputRasterPath);
    if (!sourceSignature.isEmpty() && !outputSignature.isEmpty()) {
      documentOcrFastPath = [documentOcrTask, sourceFilePath, outputRasterPath, sourceSignature,
                             outputSignature](const TaskStatus& status) {
        status.throwIfCancelled();
        if (sourceSignature == document_ocr::Filter::outputRasterFileSignature(sourceFilePath)
            && outputSignature == document_ocr::Filter::outputRasterFileSignature(outputRasterPath)) {
          return documentOcrTask->processOutputRaster(status);
        }
        return FilterResultPtr{};
      };
    }
  } else if (skipExistingDocumentOcrResults && forceDocumentOcrModel && isOutputCacheCurrent(page)) {
    const auto filter = m_stages->documentOcrFilter();
    const QString model = document_ocr::outputModelId(*forceDocumentOcrModel);
    const QString sourceFilePath = core::toQString(page.id().imageId().filePath());
    const QString outputRasterPath = core::toQString(m_outFileNameGen.filePathFor(page.id()));
    if (FilterResultPtr cachedSkip = filter->cachedSkipResult(page.id(), model, sourceFilePath, outputRasterPath)) {
      const QByteArray sourceSignature = document_ocr::Filter::outputRasterFileSignature(sourceFilePath);
      const QByteArray outputSignature = document_ocr::Filter::outputRasterFileSignature(outputRasterPath);
      documentOcrFastPath
          = [cachedSkip, sourceFilePath, outputRasterPath, sourceSignature, outputSignature](const TaskStatus& status) {
              status.throwIfCancelled();
              if (sourceSignature == document_ocr::Filter::outputRasterFileSignature(sourceFilePath)
                  && outputSignature == document_ocr::Filter::outputRasterFileSignature(outputRasterPath)) {
                return cachedSkip;
              }
              return FilterResultPtr{};
            };
    } else {
      const auto directOcrTask = filter->createTask(page.id(), /*batch=*/false, forceDocumentOcrModel, outputRasterPath,
                                                    {}, skipExistingDocumentOcrResults);
      documentOcrFastPath
          = [directOcrTask](const TaskStatus& status) { return directOcrTask->processOutputRaster(status); };
    }
  }
  return std::make_shared<LoadFileTask>(batch ? BackgroundTask::BATCH : BackgroundTask::INTERACTIVE, page,
                                        m_thumbnailCache, m_pages, fixOrientationTask, std::move(documentOcrFastPath));
}  // MainWindow::createCompositeTask

std::shared_ptr<CompositeCacheDrivenTask> MainWindow::createCompositeCacheDrivenTask(const int lastFilterIdx) {
  std::shared_ptr<fix_orientation::CacheDrivenTask> fixOrientationTask;
  std::shared_ptr<page_split::CacheDrivenTask> pageSplitTask;
  std::shared_ptr<deskew::CacheDrivenTask> deskewTask;
  std::shared_ptr<select_content::CacheDrivenTask> selectContentTask;
  std::shared_ptr<page_layout::CacheDrivenTask> pageLayoutTask;
  std::shared_ptr<dewarp::CacheDrivenTask> dewarpTask;
  std::shared_ptr<output::CacheDrivenTask> outputTask;

  if (lastFilterIdx >= m_stages->outputFilterIdx()) {
    outputTask = m_stages->outputFilter()->createCacheDrivenTask(m_outFileNameGen);
  }
  if (lastFilterIdx >= m_stages->dewarpFilterIdx() && lastFilterIdx != m_stages->pageNumberFilterIdx()) {
    dewarpTask = m_stages->dewarpFilter()->createCacheDrivenTask(outputTask);
  }
  if (lastFilterIdx >= m_stages->pageLayoutFilterIdx()) {
    const bool pageNumberCheckStage = lastFilterIdx == m_stages->pageNumberFilterIdx();
    const std::shared_ptr<page_number::Settings> pageNumberSettings
        = pageNumberCheckStage ? m_stages->pageNumberFilter()->settings() : nullptr;
    std::vector<PageId> orderedPageIds;
    if (pageNumberCheckStage) {
      const PageSequence pageSequence = m_pages->toPageSequence(PAGE_VIEW);
      orderedPageIds.reserve(static_cast<std::size_t>(pageSequence.numPages()));
      for (const PageInfo& pageInfo : pageSequence) {
        orderedPageIds.push_back(pageInfo.id());
      }
    }
    pageLayoutTask = m_stages->pageLayoutFilter()->createCacheDrivenTask(dewarpTask, !pageNumberCheckStage,
                                                                         pageNumberSettings, std::move(orderedPageIds));
  }
  if (lastFilterIdx >= m_stages->selectContentFilterIdx()) {
    selectContentTask = m_stages->selectContentFilter()->createCacheDrivenTask(pageLayoutTask);
  }
  if (lastFilterIdx >= m_stages->deskewFilterIdx()) {
    deskewTask = m_stages->deskewFilter()->createCacheDrivenTask(selectContentTask);
  }
  if (lastFilterIdx >= m_stages->pageSplitFilterIdx()) {
    pageSplitTask = m_stages->pageSplitFilter()->createCacheDrivenTask(deskewTask);
  }
  if (lastFilterIdx >= m_stages->fixOrientationFilterIdx()) {
    fixOrientationTask = m_stages->fixOrientationFilter()->createCacheDrivenTask(pageSplitTask);
  }

  assert(fixOrientationTask);
  return fixOrientationTask;
}  // MainWindow::createCompositeCacheDrivenTask

bool MainWindow::isOutputCacheCurrent(const PageInfo& page) {
  FilterStatusCollector statuses;
  createCompositeCacheDrivenTask(m_stages->outputFilterIdx())->process(page, &statuses);
  statuses.finishCacheDrivenPage(page.id());
  const auto summaries = statuses.summaries();
  const auto& output = summaries[static_cast<std::size_t>(FilterStatusCollector::Stage::Output)];
  return output.totalPages == 1 && output.readyPages == 1;
}

void MainWindow::updateDisambiguationRecords(const PageSequence& pages) {
  for (const PageInfo& page : pages) {
    m_outFileNameGen.disambiguator()->registerFile(page.imageId().filePath());
  }
}

PageSelectionAccessor MainWindow::newPageSelectionAccessor() {
  auto provider = std::make_shared<PageSelectionProviderImpl>(this);
  return PageSelectionAccessor(provider);
}

void MainWindow::changeEvent(QEvent* event) {
  if (event != nullptr) {
    switch (event->type()) {
      case QEvent::LanguageChange:
        retranslateUi(this);
        actionQuit->setToolTip(tr("Exit %1. Shortcut: Ctrl+Q.").arg(QString::fromUtf8(APPLICATION_DISPLAY_NAME)));
        applyMenuMnemonics();
        updateWindowTitle();
        break;
      default:
        QWidget::changeEvent(event);
        break;
    }
  }
}

void MainWindow::setDockWidgetsVisible(bool state) {
  filterDockWidget->setVisible(state);
  thumbnailsDockWidget->setVisible(state);
}

void MainWindow::scaleThumbnails(const double scaleFactor, const bool anchorUnderMouse) {
  const QSizeF oldSize(m_maxLogicalThumbSize);
  const double dx = 25.0 * scaleFactor;
  const double dy = 16.0 * scaleFactor;
  const double width = qBound(100.0, m_maxLogicalThumbSize.width() + dx, 1000.0);
  const double height = qBound(64.0, m_maxLogicalThumbSize.height() + dy, 640.0);
  if ((width == oldSize.width()) && (height == oldSize.height())) {
    return;
  }

  const double scale = std::sqrt((width / oldSize.width()) * (height / oldSize.height()));
  const QGraphicsView::ViewportAnchor oldAnchor = thumbView->transformationAnchor();
  thumbView->setTransformationAnchor(anchorUnderMouse ? QGraphicsView::AnchorUnderMouse
                                                      : QGraphicsView::AnchorViewCenter);
  thumbView->scale(scale, scale);
  thumbView->setTransformationAnchor(oldAnchor);

  m_maxLogicalThumbSize = QSizeF(width, height);
  m_maxLogicalThumbSizeUpdater.start(350);
  ApplicationSettings::getInstance().setMaxLogicalThumbnailSize(m_maxLogicalThumbSize);
}

void MainWindow::updateMaxLogicalThumbSize() {
  thumbView->resetTransform();
  m_thumbSequence->setMaxLogicalThumbSize(m_maxLogicalThumbSize);
  updateThumbViewMinWidth();
  resetThumbSequence(currentPageOrderProvider(), ThumbnailSequence::KEEP_SELECTION);
}

void MainWindow::setupIcons() {
  auto& iconProvider = IconProvider::getInstance();
  focusButton->setIcon(iconProvider.getIcon("eye"));
  prevPageBtn->setIcon(iconProvider.getIcon("triangle-up-arrow"));
  nextPageBtn->setIcon(iconProvider.getIcon("triangle-down-arrow"));
  filterSelectedBtn->setIcon(iconProvider.getIcon("check-mark"));
  gotoPageBtn->setIcon(iconProvider.getIcon("right-pointing"));
  selectionModeBtn->setIcon(iconProvider.getIcon("checkbox-styled"));
  thumbColumnViewBtn->setIcon(iconProvider.getIcon("column-view"));
  pauseSortingBtn->setIcon(iconProvider.getIcon("stop"));
  sortingOrderBtn->setIcon(iconProvider.getIcon("sorting-order"));
  deviationHighlightingBtn->setIcon(iconProvider.getIcon("warning-triangle"));
  toolTipsBtn->setIcon(iconProvider.getIcon("tooltips"));
  diminishThumbnailsBtn->setIcon(iconProvider.getIcon("diminishing-glass"));
  magnifyThumbnailsBtn->setIcon(iconProvider.getIcon("magnifying-glass"));
}

void MainWindow::execGotoPageDialog() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  bool ok;
  const PageSequence pageSequence = m_thumbSequence->toPageSequence();
  const PageId selectionLeader = m_thumbSequence->selectionLeader().id();
  int pageNumber
      = QInputDialog::getInt(this, tr("Go To Page"), tr("Enter the page number:"),
                             pageSequence.pageNo(selectionLeader) + 1, 1, (int) (pageSequence.numPages()), 1, &ok);
  if (ok) {
    const PageId newSelectionLeader = pageSequence.pageAt(pageNumber - 1).id();
    if (selectionLeader != newSelectionLeader) {
      goToPage(newSelectionLeader);
    }
  }
}

void MainWindow::updateThumbnailViewMode() {
  const ThumbnailSequence::ViewMode viewMode
      = (ApplicationSettings::getInstance().isSingleColumnThumbnailDisplayEnabled()) ? ThumbnailSequence::SINGLE_COLUMN
                                                                                     : ThumbnailSequence::MULTI_COLUMN;
  if (m_thumbSequence->getViewMode() != viewMode) {
    m_thumbSequence->setViewMode(viewMode);
  }
}

void MainWindow::updateAutoSaveTimer() {
  if (m_autoSaveTimer.remainingTime() <= 0) {
    m_autoSaveTimer.start(60000);
  }
}

PageSequence MainWindow::currentPageSequence() {
  PageSequence pageSequence = m_pages->toPageSequence(getCurrentView());
  if (sortingOrderBtn->isChecked()) {
    std::reverse(pageSequence.begin(), pageSequence.end());
  }
  return pageSequence;
}

void MainWindow::reloadCurrentPage() {
  if (isBatchProcessingInProgress() || !isProjectLoaded())
    return;

  updateMainArea();
}
