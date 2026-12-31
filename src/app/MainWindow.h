// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QHash>
#include <QMainWindow>
#include <QObjectCleanupHandler>
#include <QPointer>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <atomic>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <vector>

#include "AbstractCommand.h"
#include "BackgroundTask.h"
#include "BeforeOrAfter.h"
#include "FilterResult.h"
#include "FilterUiInterface.h"
#include "NonCopyable.h"
#include "OutputFileNameGenerator.h"
#include "PageId.h"
#include "PageInfo.h"
#include "PageRange.h"
#include "PageView.h"
#include "ProjectSettingsSnapshot.h"
#include "SelectedPage.h"
#include "StatusBarPanel.h"
#include "ThumbnailSequence.h"
#include "ui_MainWindow.h"

#include <core/filters/document_ocr/Model.h>

class AbstractFilter;
class AbstractRelinker;
class QImage;
class ThumbnailPixmapCache;
class ProjectPages;
class PageSequence;
class StageSequence;
class PageOrderProvider;
class PageSelectionAccessor;
class FilterOptionsWidget;
class ProcessingIndicationWidget;
class ImageInfo;
class ImageViewBase;
class QStackedLayout;
class QThread;
class WorkerThreadPool;
class ProjectReader;
class DebugImages;
class QDialog;
class QDirIterator;
class QActionGroup;
class QMenu;
class QLabel;
class QProgressBar;
class QPushButton;
class ContentBoxPropagator;
class PageOrientationPropagator;
class ProjectCreationContext;
class ProjectOpeningContext;
class CompositeCacheDrivenTask;
class TabbedDebugImages;
class ProcessingTaskQueue;
class FixDpiDialog;
class OutOfMemoryDialog;
class QLineF;
class QProcess;
class QProgressDialog;
class QRectF;
class QLayout;

class MainWindow : public QMainWindow, private FilterUiInterface, private Ui::MainWindow {
  DECLARE_NON_COPYABLE(MainWindow)

  friend class TestMainWindowAsync;

  Q_OBJECT
 public:
  explicit MainWindow(std::filesystem::path initialDirectory = {});

  ~MainWindow() override;

  PageSequence allPages() const;

  std::set<PageId> selectedPages() const;

  std::vector<PageRange> selectedRanges() const;

 protected:
  bool eventFilter(QObject* obj, QEvent* ev) override;

  void closeEvent(QCloseEvent* event) override;

  void timerEvent(QTimerEvent* event) override;

  void changeEvent(QEvent* event) override;

 public slots:

  void openProject(const QString& projectFile);

 private:
  enum MainAreaAction { UPDATE_MAIN_AREA, CLEAR_MAIN_AREA };

  static bool isPathWithinDirectory(const QString& path, const QString& directory);

  QString projectDirectoryPath() const;

  void warnAboutExternalImages();

  void navigatePages(int pageSteps, int pageStepSize);
  void applyTheme(const QString& theme);
  void updateThemeMenu();

 private slots:

  void autoSaveProject();

  void goFirstPage();

  void goLastPage();

  void goNextPage();

  void goPrevPage();

  void goNextTenPages();

  void goPrevTenPages();

  void goNextSelectedPage();

  void goPrevSelectedPage();

  void execGotoPageDialog();

  void goToPage(const PageId& pageId,
                ThumbnailSequence::SelectionAction selectionAction = ThumbnailSequence::RESET_SELECTION);

  void currentPageChanged(const PageInfo& pageInfo, const QRectF& thumbRect, ThumbnailSequence::SelectionFlags flags);

  void pageContextMenuRequested(const PageInfo& pageInfo, const QPoint& screenPos, bool selected);

  void pastLastPageContextMenuRequested(const QPoint& screenPos);

  void thumbViewFocusToggled(bool checked);

  void filterSelectionChanged(const QItemSelection& selected);

  void switchFilter1();

  void switchFilter2();

  void switchFilter3();

  void switchFilter4();

  void switchFilter5();

  void switchFilter6();

  void switchFilter7();

  void pageOrderingChanged(int idx);

  void reloadRequested();

  void projectSettingsChanged();

  void restoreSavedSelectContentSettings(const std::set<PageId>& pages);

  void restoreSavedPageLayoutSettings(const std::set<PageId>& pages);

  void savePageNumberRegions(const std::set<PageId>& pages, bool clearOutputDirectory);

  void requestPageNumberRecognition(const PageId& pageId);

  void showDocumentOcrRecognitionDialog();
  void showDocumentOcrDoctrRecognitionDialog();
  void showDocumentOcrPeroRecognitionDialog();
  void showDocumentOcrChandraRecognitionDialog();
  void recognizeDocumentOcrChandraPage();
  void cancelDocumentOcrChandraRecognition();
  void showDocumentOcrRecognitionDialogFor(document_ocr::OutputModel model);

  void showDocumentOcrApplyDialog();
  void setDocumentOcrOutputModel(document_ocr::OutputModel model);

  void showDocumentOcrRasterExportDialog();

  QString documentOcrRasterExportDisplayPath(const QString& outputDirectory) const;

  void requestDocumentOcrRecognition(const std::set<PageId>& pages,
                                     document_ocr::OutputModel model = document_ocr::OutputModel::Tesseract,
                                     bool skipExistingResults = true,
                                     bool chandra = false);

  void requestDocumentOcrRasterExport(const std::set<PageId>& pages, bool clearExistingPngs = false);

  void cancelDocumentOcrRasterExport();
  void closeDocumentOcrRasterExportDialog();
  void updateDocumentOcrRasterExportProgress();
  void scanDocumentOcrRasterExportDiskUsage();
  void recordDocumentOcrRasterExportPng(const QString& path);
  void updateDocumentOcrRasterExportDiskUsage();
  void finishDocumentOcrRasterExport(bool cancelled);

  void feedDocumentOcrRecognitionQueue();

  void updateDocumentOcrRecognitionControls();
  void updateDocumentOcrConfirmationStats();

  void startBatchProcessing();

  void stopBatchProcessing(MainAreaAction mainArea = UPDATE_MAIN_AREA);

  void invalidateThumbnail(const PageId& pageId) override;

  void invalidateThumbnail(const PageInfo& pageInfo);

  void invalidateAllThumbnails() override;

  void showRelinkingDialog();

  void filterResult(const BackgroundTaskPtr& task, const FilterResultPtr& result, const QString& errorMessage);

  void debugToggled(bool enabled);

  void fixDpiDialogRequested();

  void fixedDpiSubmitted();

  void saveProjectTriggered();

  void saveProjectAsTriggered();

  void newProject();

  void newProjectCreated(ProjectCreationContext* context);

  void openProject();

  void reloadProject();

  void projectOpened(ProjectOpeningContext* context);

  void closeProject();

  void openSettingsDialog();

  void openDefaultParamsDialog();

  void onSettingsChanged();

  void applyMenuMnemonics();

  void showAboutDialog();

  void showKeyboardShortcuts();

  void showSupportedImageFormats();

  void exportProcessedImages();

  void exportPagesToPdf();

  void extractPdfImages();

  void renderPdfPages();

  void showCommandLineArguments();

  void showConfigurationDialog();

  void handleOutOfMemorySituation();

  void reloadCurrentPage();

 private:
  class PageSelectionProviderImpl;

  enum SavePromptResult { SAVE, DONT_SAVE, CANCEL };
  enum class PendingSave { Save, SaveAs, AutoSave };

  using FilterPtr = std::shared_ptr<AbstractFilter>;

  static void removeWidgetsFromLayout(QLayout* layout);
  void disconnectFilterOptionsWidget();
  void showSettingsDialog(bool pageNumberOcrTab);
  void openPageNumberOcrSettingsDialog();

  struct SavedMainAreaViewState {
    double zoom = 1.0;
    bool hasScrollNorm = false;
    double scrollNormX = 0.5;
    double scrollNormY = 0.5;
  };

  static ImageViewBase* findPrimaryImageView(QWidget* root);

  static void applySavedMainAreaViewState(ImageViewBase* view, const SavedMainAreaViewState& state);

  void scheduleSavedMainAreaViewStateRestore(const QPointer<ImageViewBase>& view);

  void setOptionsWidget(FilterOptionsWidget* widget, Ownership ownership) override;

  void setImageWidget(QWidget* widget,
                      Ownership ownership,
                      DebugImages* debugImages = nullptr,
                      bool overlay = false) override;

  std::shared_ptr<AbstractCommand<void>> relinkingDialogRequester() override;

  void switchToNewProject(const std::shared_ptr<ProjectPages>& pages,
                          const std::filesystem::path& outDir,
                          const std::filesystem::path& projectFilePath = {},
                          const ProjectReader* projectReader = nullptr);

  void updateThumbViewMinWidth();

  void setupThumbView();

  void showNewOpenProjectPanel();

  SavePromptResult promptProjectSave();

  bool saveProjectInteractive();

  void saveProjectAsNow();

  void queueSave(PendingSave save);

  void waitForCancelledTasks();

  void finishWaitingForCancelledTasks();

  void applyFilterSelection(int filterIdx, bool reconcileContent);

  static bool compareFiles(const QString& fpath1, const QString& fpath2);

  std::shared_ptr<const PageOrderProvider> currentPageOrderProvider() const;

  void updateSortOptions();

  void resetThumbSequence(const std::shared_ptr<const PageOrderProvider>& pageOrderProvider,
                          ThumbnailSequence::SelectionAction selectionAction = ThumbnailSequence::RESET_SELECTION);

  void removeFilterOptionsWidget();

  void removeImageWidget();

  void updateProjectActions();

  void runPdfHelper(bool renderPages);

  void cancelPdfOperation();

  bool isBatchProcessingInProgress() const;

  void feedWorkerPool();

  bool isProjectLoaded() const;

  void updateProjectModifiedState();

  void updateProjectModifiedIndicator();

  void scheduleProjectSettingsCheck();

  bool updateSavedSettingsIndicators(const ProjectSettingsSnapshot& currentSettings);

  void updateSelectContentRestoreState(const std::set<PageId>& changedPages);

  void updatePageLayoutRestoreState(const std::set<PageId>& changedPages);

  bool isBelowSelectContent() const;

  bool isBelowSelectContent(int filterIdx) const;

  bool isBelowFixOrientation(int filterIdx) const;

  bool isOutputFilter() const;

  bool isOutputFilter(int filterIdx) const;

  PageView getCurrentView() const;

  void updateMainArea();

  void scheduleFilterStatusRefresh();

  void refreshFilterStatuses();

  bool checkReadyForOutput(const PageId* ignore = nullptr) const;

  int countOutputPagesNeedingProcessing(const PageSequence& pages);

  void loadPageInteractive(const PageInfo& page);

  void feedPageNumberRecognitionQueue();

  void updatePageNumberRecognitionControls();

  void cancelPageNumberRecognitionQueue();

  void updateWindowTitle();

  bool closeProjectInteractive();

  void closeProjectWithoutSaving();

  bool saveProjectWithFeedback(const std::filesystem::path& projectFile);

  void showInsertFileDialog(BeforeOrAfter beforeOrAfter, const PageInfo& existingPage);

  void showRemovePagesDialog(const std::set<PageId>& pages);

  void insertImage(const ImageInfo& newImage, BeforeOrAfter beforeOrAfter, ImageId existing);

  void removeFromProject(const std::set<PageId>& pages);

  void eraseOutputFiles(const std::set<PageId>& pages);

  BackgroundTaskPtr createCompositeTask(const PageInfo& page,
                                        int lastFilterIdx,
                                        bool batch,
                                        bool debug,
                                        QString pageNumberRegionOutputPath = {},
                                        bool forcePageNumberRecognition = false,
                                        QString documentOcrRasterOutputPath = {},
                                        std::optional<document_ocr::OutputModel> forceDocumentOcrModel = std::nullopt,
                                        bool skipExistingDocumentOcrResults = false,
                                        bool forceChandra = false,
                                        QStringList chandraMergePages = {},
                                        bool chandraFullProject = false);

  std::shared_ptr<CompositeCacheDrivenTask> createCompositeCacheDrivenTask(int lastFilterIdx);

  bool isOutputCacheCurrent(const PageInfo& page);

  void createBatchProcessingWidget();

  void updateDisambiguationRecords(const PageSequence& pages);

  void performRelinking(const std::shared_ptr<AbstractRelinker>& relinker);

  PageSelectionAccessor newPageSelectionAccessor();

  void setDockWidgetsVisible(bool state);

  void scaleThumbnails(double scaleFactor, bool anchorUnderMouse = false);

  void updateMaxLogicalThumbSize();

  void updateThumbnailViewMode();

  void updateAutoSaveTimer();

  PageSequence currentPageSequence();

  void setupIcons();

  QSizeF m_maxLogicalThumbSize;
  std::shared_ptr<ProjectPages> m_pages;
  std::shared_ptr<StageSequence> m_stages;
  std::optional<ProjectSettingsSnapshot> m_savedProjectSettings;
  SelectedPage m_savedSelectedPage;
  std::set<PageId> m_projectSettingsChangedPages;
  std::vector<bool> m_changedFilterSettings;
  std::filesystem::path m_projectFile;
  OutputFileNameGenerator m_outFileNameGen;
  std::shared_ptr<ThumbnailPixmapCache> m_thumbnailCache;
  std::unique_ptr<ThumbnailSequence> m_thumbSequence;
  std::unique_ptr<WorkerThreadPool> m_workerThreadPool;
  std::unique_ptr<ProcessingTaskQueue> m_batchQueue;
  std::unique_ptr<ProcessingTaskQueue> m_pageNumberRecognitionQueue;
  std::unique_ptr<WorkerThreadPool> m_pageNumberRecognitionWorkerPool;
  std::unique_ptr<ProcessingTaskQueue> m_documentOcrRecognitionQueue;
  std::unique_ptr<WorkerThreadPool> m_documentOcrRecognitionWorkerPool;
  bool m_pageNumberRegionExportInProgress = false;
  std::size_t m_pageNumberRegionExportCount = 0;
  QString m_pageNumberRegionOutputDirectory;
  QStringList m_batchFailures;
  QStringList m_batchSkippedPages;
  std::unique_ptr<ProcessingTaskQueue> m_interactiveQueue;
  BackgroundTaskPtr m_activePageNumberRecognitionTask;
  std::set<PageId> m_pageNumberRecognitionPages;
  BackgroundTaskPtr m_activeDocumentOcrRecognitionTask;
  std::deque<PageInfo> m_documentOcrPendingPages;
  std::set<PageId> m_documentOcrRecognitionPages;
  int m_documentOcrRecognitionTotal = 0;
  int m_documentOcrRecognitionCompleted = 0;
  document_ocr::OutputModel m_documentOcrRecognitionModel = document_ocr::OutputModel::Tesseract;
  bool m_documentOcrSkipExistingResults = true;
  bool m_documentOcrChandraRecognition = false;
  bool m_documentOcrChandraCancelled = false;
  bool m_documentOcrChandraFullProject = false;
  QStringList m_documentOcrChandraCompletedPages;
  QStringList m_documentOcrChandraFailures;
  QString m_documentOcrChandraLastCompletion;
  int m_documentOcrRecognitionSkipped = 0;
  int m_documentOcrRecognitionFailed = 0;
  QString m_documentOcrRasterExportDirectory;
  QStringList m_documentOcrRasterExportFailures;
  bool m_documentOcrRasterExportInProgress = false;
  bool m_documentOcrRasterExportCancelled = false;
  QPointer<QDialog> m_documentOcrRasterExportDialog;
  QPointer<QLabel> m_documentOcrRasterExportProgressLabel;
  QPointer<QProgressBar> m_documentOcrRasterExportProgressBar;
  QPointer<QPushButton> m_documentOcrRasterExportCancelButton;
  QPointer<QLabel> m_documentOcrRasterExportOutputPathLabel;
  QPointer<QLabel> m_documentOcrRasterExportDiskUsageLabel;
  std::unique_ptr<QDirIterator> m_documentOcrRasterExportSizeIterator;
  QHash<QString, qint64> m_documentOcrRasterExportPngSizes;
  qint64 m_documentOcrRasterExportDiskBytes = 0;
  bool m_documentOcrRasterExportDiskScanComplete = false;
  bool m_documentOcrRasterExportDiskSizeReadError = false;
  std::weak_ptr<BackgroundTask> m_interactiveTask;
  QStackedLayout* m_imageFrameLayout;
  QStackedLayout* m_optionsFrameLayout;
  QPointer<FilterOptionsWidget> m_optionsWidget;
  QPointer<FixDpiDialog> m_fixDpiDialog;
  QPointer<QProcess> m_pdfHelperProcess;
  QPointer<QProgressDialog> m_pdfHelperProgressDialog;
  QPointer<QThread> m_pdfOptimizationThread;
  std::shared_ptr<std::atomic_bool> m_pdfCancellationRequested;
  std::unique_ptr<TabbedDebugImages> m_tabbedDebugImages;
  std::unique_ptr<ContentBoxPropagator> m_contentBoxPropagator;
  std::unique_ptr<PageOrientationPropagator> m_pageOrientationPropagator;
  std::unique_ptr<QWidget> m_batchProcessingWidget;
  std::unique_ptr<ProcessingIndicationWidget> m_processingIndicationWidget;
  std::function<bool()> m_checkBeepWhenFinished;
  SelectedPage m_selectedPage;
  QObjectCleanupHandler m_optionsWidgetCleanup;
  QObjectCleanupHandler m_imageWidgetCleanup;
  std::unique_ptr<OutOfMemoryDialog> m_outOfMemoryDialog;
  QMenu* m_viewMenu = nullptr;
  QActionGroup* m_themeMenuActionGroup = nullptr;
  std::filesystem::path m_initialDirectory;
  int m_curFilter;
  int m_pendingFilter = -1;
  bool m_waitingForCancelledTasks = false;
  bool m_filterStatusRefreshQueued = false;
  bool m_filterStatusRefreshAfterInteractiveTask = false;
  bool m_finishingCancelledTasks = false;
  bool m_reconcileContent = false;
  std::set<ImageId> m_dirtyContentImages;
  std::deque<PendingSave> m_pendingSaves;
  SavedMainAreaViewState m_savedMainAreaViewState;
  int m_ignoreSelectionChanges;
  int m_ignorePageOrderingChanges;
  bool m_debug;
  bool m_closing;
  QTimer m_autoSaveTimer;
  QTimer m_projectModifiedTimer;
  bool m_projectModified = false;
  bool m_projectPagesModified = false;
  bool m_projectSettingsModified = false;
  StatusBarPanel* m_statusBarPanel;
  QActionGroup* m_unitsMenuActionGroup;
  int m_thumbnailNavigationWheelDelta = 0;
  int m_thumbnailFastNavigationWheelDelta = 0;
  QTimer m_maxLogicalThumbSizeUpdater;
  QTimer m_sceneItemsPosUpdater;
};
