// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QObject>

class TestMainWindowAsync : public QObject {
  Q_OBJECT
 private slots:
  void cancelledBatchDefersSaveAndKeepsLatestFilter();
  void cancelledBatchReplenishesWorkersAfterPageRemoval();
  void cancelledBatchStopsWhenAllPagesAreRemoved();
  void deferredSavesPreserveOrder_data();
  void deferredSavesPreserveOrder();
  void keyboardShortcutsShowConciseStageNames();
  void themeMenuSwitchesSchemesLive();
  void toolTipsCanBeDisabledGlobally();
  void filterShortcutsUseCtrlNumberRow();
  void saveProjectPromptUsesActionButtons();
  void reloadProjectConfirmsDiscardWithoutOfferingSave();
  void closeProjectSaveCreatesHistoryBackup();
  void compareFilesDetectsSameSizeChanges();
  void windowTitleShowsUnsavedProjectChanges();
  void pageSelectionUpdatesUnsavedStateWithoutProjectCheck();
  void supportedImageFormatsHelpShowsOutputAndCompression();
  void pdfToImagesMenuRequiresNoLoadedProject();
  void splitModeDialogOptionsFollowSelectedLayout();
  void applyDialogsDefaultToSelectedPages();
  void restoreSavedMarginsMenuTargets();
  void applyAlignmentCopiesSelectedSettingsIndependently();
  void applySourceDpiCopiesSelectedAxesIndependently();
  void filterDockCanBeClosedAndReopenedFromViewMenu();
  void filterDockWidthRestoresFromConfiguration();
  void sourceDpiChangesPersistInMargins();
  void marginsGuideContextMenuIsAvailableAcrossView();
  void sourceImageLocationDetection();
  void relinkingDialogShowsInitialPath();
  void imageAndPdfExportsRequireCurrentOutputPages();
  void relinkingBreadcrumbClearsHoverAfterClick();
  void relinkingDialogUsesConfigDirectoryAsBase();
  void relinkingDialogDisablesConfigPathForOutput();
  void relinkingStatusColorsFollowPalette();
  void relinkingCommonImageRootDoesNotChangeOutputDirectory();
  void relinkingCommonImageRootLeavesExternalOutputAlone();
  void relinkingDialogGroupsPathsInDirectoryTree();
  void relinkingRetainsMultipleMappings();
  void missingOutputDirectoryPrompt_data();
  void missingOutputDirectoryPrompt();
  void thumbnailWheelNavigationUsesShiftPageStride();
  void fixDpiDialogListsAndUpdatesPageDpi();
  void fixDpiDialogSortsProjectDpiNumerically();
  void fixDpiDialogRequiresDpiForEveryPage();
  void updateProjectDpiMetadataMarksProjectModified();
  void fixDpiDialogPersistsProjectDpiOnAccept();
  void processingIndicatorPreservesUnderlyingContent();
  void thumbnailContextMenuCopiesInputAndOutputPaths();
  void batchProcessingBenchmark();
  void saveRegionSignalDoesNotDuplicateAfterOptionsWidgetReinstall();
  void pageNumberOcrIndicatorIgnoresPageProcessing();
  void pageNumberStatisticsNavigateMainWindow();
  void deskewModeSwitchRefreshesStageStatus();
  void dewarpPersistsAndInvalidatesOutput();
  void documentOcrRetainsOtherParagraphs();
  void documentOcrKeepsIndependentModelResults();
  void documentOcrCancellation_data();
  void documentOcrCancellation();
  void documentOcrChandraBatchCombinesPages();
  void documentOcrChandraRemoteEndToEnd();
  void documentOcrChandraSymlinkEndToEnd();
  void documentOcrRasterExportUsesCancelableModalDialog();
  void stageSwitchBenchmark();
};
