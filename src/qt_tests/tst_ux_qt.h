// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QObject>

class TestUxQt : public QObject {
  Q_OBJECT
 private slots:
  void testButtonClickEmitsSignal();
  void testSelectContentRestoreSavedTargets();
  void testCheckBoxToggleChangesState();
  void testLineEditAcceptsInput();
  void testCollapsibleGroupBoxStateAndSignal();
  void testErrorWidgetCreation();
  void testConfigurationDialogShowsPathsAndReloadsSettings();
  void testSingleColumnSettingUpdatesButtonState();
  void testSettingsDialogRestoresTiffCompressionDefaults();
  void testDeviationHighlightTooltipUsesMultipleLines();
  void testSettingsDialogSelectsPageNumberOcrModel();
  void testSettingsDialogDiscoversOllamaModels();
  void testDocumentOcrRasterExportControl();
  void testDocumentOcrRasterExportWritesPngAtProjectDpi();
  void testOutputPdfIncludesOcrTextLayer();
  void testDocumentOcrControls();
  void testDocumentOcrChandraPageRefresh();
  void testDocumentOcrComparisonIsReadOnly();
  void testDocumentOcrComparisonCanInspectUnflaggedWord();
  void testDocumentOcrComparisonFollowsChandra();
  void testDocumentOcrComparisonRepeatedContext();
  void testDocumentOcrComparisonSegmentedReadings();
  void testDocumentOcrComparisonMatchesContainedBoxes();
  void testDocumentOcrMergesSelectedOutputWords();
  void testDocumentOcrConfirmsReplacingContainedCorrection();
  void testDocumentOcrMergesWordsAcrossSpuriousLineBreak();
  void testDocumentOcrComparisonLineEndReadings();
  void testDocumentOcrAppliesChandraContextSuggestion();
  void testDocumentOcrReviewShortcutsAndOmission();
  void testDocumentOcrExcludesSelectedDuplicateWordBox();
  void testDocumentOcrComparisonReviewProgress();
  void testDocumentOcrAddsAlternativeTextToOutput();
  void testDocumentOcrCorrectionAnchorsSurviveTextAddition();
  void testDocumentOcrAllowsDoctrWithoutTesseract();
  void testDocumentOcrActiveModelSelection();
  void testDocumentOcrComparisonUsesGeometry();
  void testDocumentOcrComparisonLargePage();
  void testDocumentOcrConfirmationAndBatchActions();
  void testDocumentOcrApplyDialogScopes();
  void testDocumentOcrThumbnailStatusDistinguishesEngines();
  void testExternalToolSettingsAndChecks();
  void testExternalToolChecksWithPoppler();
  void testExternalToolCheckWithTesseract();
  void testExternalToolPlaceholderContrastInDarkTheme();
  void testPageNumberOcrUsesConfiguredTimeout();
  void testPageNumberOllamaUnavailableShowsError();
  void testPageNumberManualOverrideCanBeCleared();
  void testPageNumberRecognitionIsManualByDefaultAndCanBeRequested();
  void testPageNumberOcrIndicatorTracksActualRecognition();
  void testPageNumberUnnumberedPagesSkipOcr();
  void testPageNumberUnnumberedRecognitionFeedback();
  void testPageNumberCandidateEmphasizesNumberWithoutUnavailableText();
  void testPageNumberSkippedRecognitionMessageIsTemporary();
  void testPageNumberImageViewContextMenuAndXShortcut();
  void testPageNumberApplyDialogDefaults();
  void testOutputApplyDialogDefaults();
  void testPageNumberRegionApplyAndProjectRoundTrip();
  void testPageNumberRegionSaveDialogCanSaveCurrentPageWithoutOcr();
  void testPageNumberStatisticsSummarizeProjectResults();
  void testPageNumberStatisticsDistinguishPages();
  void testPageNumberThumbnailColorsAndMarkers();
};
