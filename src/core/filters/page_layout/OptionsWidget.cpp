// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "OptionsWidget.h"

#include <ColorSchemeManager.h>
#include <UnitsProvider.h>
#include <core/IconProvider.h>

#include <QAction>
#include <QFont>
#include <QGridLayout>
#include <QIntValidator>
#include <QLineEdit>
#include <QMenu>
#include <QTextDocument>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

#include "../../Utils.h"
#include "ApplyDialog.h"
#include "ApplyMarginsDialog.h"
#include "Params.h"
#include "ProjectPages.h"
#include "Settings.h"
#include "SettingsStore.h"

using namespace core;

namespace page_layout {
OptionsWidget::OptionsWidget(std::shared_ptr<Settings> settings,
                             std::shared_ptr<ProjectPages> pages,
                             const PageSelectionAccessor& pageSelectionAccessor)
    : m_settings(std::move(settings)),
      m_pages(std::move(pages)),
      m_pageSelectionAccessor(pageSelectionAccessor),
      m_sourceDpiFocusWidget(nullptr),
      m_restoreCurrentPageAction(nullptr),
      m_restoreSelectedPagesAction(nullptr),
      m_restoreChangedPagesAction(nullptr),
      m_leftRightLinked(true),
      m_topBottomLinked(true),
      m_alignmentButtonGroup(nullptr),
      m_zeroMarginsBtn(nullptr),
      m_connectionManager(std::bind(&OptionsWidget::setupUiConnections, this)) {
  {
    SettingsStore appSettings;
    m_leftRightLinked = appSettings.boolValue("margins/leftRightLinked", true);
    m_topBottomLinked = appSettings.boolValue("margins/topBottomLinked", true);
  }

  setupUi(this);
  auto* restoreMenu = new QMenu(restoreSavedBtn);
  m_restoreCurrentPageAction = restoreMenu->addAction(tr("Current Page"));
  m_restoreSelectedPagesAction = restoreMenu->addAction(tr("Selected Pages"));
  m_restoreChangedPagesAction = restoreMenu->addAction(tr("All Changed Pages"));
  restoreSavedBtn->setMenu(restoreMenu);
  restoreSavedBtn->setPopupMode(QToolButton::InstantPopup);
  connect(m_restoreCurrentPageAction, &QAction::triggered, this, &OptionsWidget::restoreCurrentPage);
  connect(m_restoreSelectedPagesAction, &QAction::triggered, this, &OptionsWidget::restoreSelectedPages);
  connect(m_restoreChangedPagesAction, &QAction::triggered, this, &OptionsWidget::restoreChangedPages);
  connect(restoreMenu, &QMenu::aboutToShow, this, &OptionsWidget::updateRestoreSavedActions);

  m_zeroMarginsBtn = new QToolButton(this);
  m_zeroMarginsBtn->setText(QStringLiteral("0"));
  m_zeroMarginsBtn->setToolTip(tr("Set all four margins to zero."));
  m_zeroMarginsBtn->setAccessibleName(tr("Set all margins to zero"));
  m_zeroMarginsBtn->setAutoRaise(true);
  m_zeroMarginsBtn->setFixedSize(20, 20);

  gridLayout->removeWidget(topBottomLink);
  gridLayout->removeWidget(leftRightLink);
  auto* marginActionsLayout = new QVBoxLayout;
  marginActionsLayout->setSpacing(0);
  marginActionsLayout->setContentsMargins(0, 0, 0, 0);
  marginActionsLayout->addWidget(topBottomLink, 0, Qt::AlignCenter);
  marginActionsLayout->addWidget(m_zeroMarginsBtn, 0, Qt::AlignCenter);
  marginActionsLayout->addWidget(leftRightLink, 0, Qt::AlignCenter);
  gridLayout->addLayout(marginActionsLayout, 0, 2, 4, 1, Qt::AlignCenter);

  setupIcons();
  setupSourceDpiControls();
  QFont helpFont = textBrowser->font();
  helpFont.setFamily(QStringLiteral("MS Shell Dlg 2"));
  helpFont.setPointSizeF(7.0);
  textBrowser->document()->setDefaultFont(helpFont);
  textBrowser->append(
      QStringLiteral("‣ ")
      + tr("Arrow keys move page content by 1 screen pixel; Alt+Arrow keys move it by 0.1 screen pixel."));

  updateLinkDisplay(topBottomLink, m_topBottomLinked);
  updateLinkDisplay(leftRightLink, m_leftRightLinked);
  updateAlignmentButtonsEnabled();

  Utils::mapSetValue(m_alignmentByButton, alignTopLeftBtn, Alignment(Alignment::TOP, Alignment::LEFT));
  Utils::mapSetValue(m_alignmentByButton, alignTopBtn, Alignment(Alignment::TOP, Alignment::HCENTER));
  Utils::mapSetValue(m_alignmentByButton, alignTopRightBtn, Alignment(Alignment::TOP, Alignment::RIGHT));
  Utils::mapSetValue(m_alignmentByButton, alignLeftBtn, Alignment(Alignment::VCENTER, Alignment::LEFT));
  Utils::mapSetValue(m_alignmentByButton, alignCenterBtn, Alignment(Alignment::VCENTER, Alignment::HCENTER));
  Utils::mapSetValue(m_alignmentByButton, alignRightBtn, Alignment(Alignment::VCENTER, Alignment::RIGHT));
  Utils::mapSetValue(m_alignmentByButton, alignBottomLeftBtn, Alignment(Alignment::BOTTOM, Alignment::LEFT));
  Utils::mapSetValue(m_alignmentByButton, alignBottomBtn, Alignment(Alignment::BOTTOM, Alignment::HCENTER));
  Utils::mapSetValue(m_alignmentByButton, alignBottomRightBtn, Alignment(Alignment::BOTTOM, Alignment::RIGHT));

  m_alignmentButtonGroup = new QButtonGroup(this);
  for (const auto& buttonAndAlignment : m_alignmentByButton) {
    m_alignmentButtonGroup->addButton(buttonAndAlignment.first);
  }

  setupUiConnections();
  updateRestoreSavedActions();
}

OptionsWidget::~OptionsWidget() = default;

void OptionsWidget::setRestoreSavedPageIds(const std::set<PageId>& savedPageIds,
                                           const std::set<PageId>& changedPageIds) {
  m_savedPageIds = savedPageIds;
  m_changedPageIds = changedPageIds;
  updateRestoreSavedActions();
}

void OptionsWidget::preUpdateUI(const PageInfo& pageInfo, const Margins& marginsMm, const Alignment& alignment) {
  commitSourceDpiIfValid();
  m_sourceDpiFocusWidget = isSourceDpiFieldFocused() ? focusWidget() : nullptr;

  auto block = m_connectionManager.getScopedBlock();

  m_pageId = pageInfo.id();
  updateRestoreSavedActions();
  m_dpi = pageInfo.metadata().dpi();
  m_sourceImagePixelSize = pageInfo.metadata().size();
  m_marginsMM = marginsMm;
  m_alignment = alignment;

  for (const auto& [button, btnAlignment] : m_alignmentByButton) {
    if (alignment.isAutoVertical()) {
      if ((btnAlignment.vertical() == Alignment::VCENTER) && (btnAlignment.horizontal() == alignment.horizontal())) {
        button->setChecked(true);
        break;
      }
    } else if (alignment.isAutoHorizontal()) {
      if ((btnAlignment.horizontal() == Alignment::HCENTER) && (btnAlignment.vertical() == alignment.vertical())) {
        button->setChecked(true);
        break;
      }
    } else if (btnAlignment == alignment) {
      button->setChecked(true);
      break;
    }
  }

  alignWithOthersCB->setChecked(!alignment.isNull());
  freezeAggregateHardSizeCb->setChecked(m_settings->isAggregateHardSizeFrozen());

  if (alignment.horizontal() == Alignment::HAUTO) {
    hAlignmentModeCB->setCurrentIndex(0);
  } else if (alignment.horizontal() == Alignment::HORIGINAL) {
    hAlignmentModeCB->setCurrentIndex(2);
  } else {
    hAlignmentModeCB->setCurrentIndex(1);
  }
  if (alignment.vertical() == Alignment::VAUTO) {
    vAlignmentModeCB->setCurrentIndex(0);
  } else if (alignment.vertical() == Alignment::VORIGINAL) {
    vAlignmentModeCB->setCurrentIndex(2);
  } else {
    vAlignmentModeCB->setCurrentIndex(1);
  }

  updateAlignmentModeEnabled();
  updateAutoModeButtons();

  autoMargins->setChecked(m_settings->isPageAutoMarginsEnabled(m_pageId));
  updateMarginsControlsEnabled();

  m_leftRightLinked = m_leftRightLinked && (marginsMm.left() == marginsMm.right());
  m_topBottomLinked = m_topBottomLinked && (marginsMm.top() == marginsMm.bottom());
  updateLinkDisplay(topBottomLink, m_topBottomLinked);
  updateLinkDisplay(leftRightLink, m_leftRightLinked);

  marginsGroup->setEnabled(false);
  alignmentGroup->setEnabled(false);
  keepSourceDpiFieldsEnabled();

  onUnitsChanged(UnitsProvider::getInstance().getUnits());
}  // OptionsWidget::preUpdateUI

void OptionsWidget::postUpdateUI() {
  auto block = m_connectionManager.getScopedBlock();

  marginsGroup->setEnabled(true);
  alignmentGroup->setEnabled(true);

  m_marginsMM = m_settings->getHardMarginsMM(m_pageId);
  const std::unique_ptr<Params> params(m_settings->getPageParams(m_pageId));
  placementWarning->setVisible(params && params->hasPlacementWarning());
  updateMarginsDisplay();
  updateSourceDpiDisplay();

  if (m_sourceDpiFocusWidget) {
    m_sourceDpiFocusWidget->setFocus(Qt::OtherFocusReason);
    m_sourceDpiFocusWidget = nullptr;
  }
}

void OptionsWidget::marginsSetExternally(const Margins& marginsMm) {
  m_marginsMM = marginsMm;

  if (autoMargins->isChecked()) {
    autoMargins->setChecked(false);
    m_settings->setPageAutoMarginsEnabled(m_pageId, false);
    updateMarginsControlsEnabled();
  }

  updateMarginsDisplay();
}

void OptionsWidget::acknowledgePlacementWarning() {
  placementWarning->hide();
}

void OptionsWidget::onUnitsChanged(Units units) {
  auto block = m_connectionManager.getScopedBlock();

  int decimals;
  double step;
  switch (units) {
    case PIXELS:
    case MILLIMETRES:
      decimals = 1;
      step = 1.0;
      break;
    default:
      decimals = 2;
      step = 0.01;
      break;
  }

  topMarginSpinBox->setDecimals(decimals);
  topMarginSpinBox->setSingleStep(step);
  bottomMarginSpinBox->setDecimals(decimals);
  bottomMarginSpinBox->setSingleStep(step);
  leftMarginSpinBox->setDecimals(decimals);
  leftMarginSpinBox->setSingleStep(step);
  rightMarginSpinBox->setDecimals(decimals);
  rightMarginSpinBox->setSingleStep(step);

  updateMarginsDisplay();
}

void OptionsWidget::horMarginsChanged(const double val) {
  if (m_leftRightLinked) {
    auto block = m_connectionManager.getScopedBlock();
    leftMarginSpinBox->setValue(val);
    rightMarginSpinBox->setValue(val);
  }

  double dummy;
  double leftMarginSpinBoxValue = leftMarginSpinBox->value();
  double rightMarginSpinBoxValue = rightMarginSpinBox->value();
  UnitsProvider::getInstance().convertTo(leftMarginSpinBoxValue, dummy, MILLIMETRES, m_dpi);
  UnitsProvider::getInstance().convertTo(rightMarginSpinBoxValue, dummy, MILLIMETRES, m_dpi);

  m_marginsMM.setLeft(leftMarginSpinBoxValue);
  m_marginsMM.setRight(rightMarginSpinBoxValue);

  emit marginsSetLocally(m_marginsMM);
}

void OptionsWidget::vertMarginsChanged(const double val) {
  if (m_topBottomLinked) {
    auto block = m_connectionManager.getScopedBlock();
    topMarginSpinBox->setValue(val);
    bottomMarginSpinBox->setValue(val);
  }

  double dummy;
  double topMarginSpinBoxValue = topMarginSpinBox->value();
  double bottomMarginSpinBoxValue = bottomMarginSpinBox->value();
  UnitsProvider::getInstance().convertTo(dummy, topMarginSpinBoxValue, MILLIMETRES, m_dpi);
  UnitsProvider::getInstance().convertTo(dummy, bottomMarginSpinBoxValue, MILLIMETRES, m_dpi);

  m_marginsMM.setTop(topMarginSpinBoxValue);
  m_marginsMM.setBottom(bottomMarginSpinBoxValue);

  emit marginsSetLocally(m_marginsMM);
}

void OptionsWidget::topBottomLinkClicked() {
  m_topBottomLinked = !m_topBottomLinked;
  SettingsStore().setValue("margins/topBottomLinked", m_topBottomLinked);
  updateLinkDisplay(topBottomLink, m_topBottomLinked);
  topBottomLinkToggled(m_topBottomLinked);
}

void OptionsWidget::leftRightLinkClicked() {
  m_leftRightLinked = !m_leftRightLinked;
  SettingsStore().setValue("margins/leftRightLinked", m_leftRightLinked);
  updateLinkDisplay(leftRightLink, m_leftRightLinked);
  leftRightLinkToggled(m_leftRightLinked);
}

void OptionsWidget::zeroMarginsClicked() {
  {
    auto block = m_connectionManager.getScopedBlock();
    topMarginSpinBox->setValue(0.0);
    bottomMarginSpinBox->setValue(0.0);
    leftMarginSpinBox->setValue(0.0);
    rightMarginSpinBox->setValue(0.0);
  }

  m_marginsMM = Margins(0.0, 0.0, 0.0, 0.0);
  emit marginsSetLocally(m_marginsMM);
}

void OptionsWidget::alignWithOthersToggled() {
  m_alignment.setNull(!alignWithOthersCB->isChecked());

  updateAlignmentModeEnabled();
  emit alignmentChanged(m_alignment);
}

void OptionsWidget::autoMarginsToggled(bool checked) {
  m_settings->setPageAutoMarginsEnabled(m_pageId, checked);
  updateMarginsControlsEnabled();

  emit reloadRequested();
}

void OptionsWidget::horizontalAlignmentModeChanged(int idx) {
  switch (idx) {
    case 0:
      m_alignment.setHorizontal(Alignment::HAUTO);
      updateAutoModeButtons();
      break;
    case 1:
      m_alignment.setHorizontal(m_alignmentByButton.at(getCheckedAlignmentButton()).horizontal());
      break;
    case 2:
      m_alignment.setHorizontal(Alignment::HORIGINAL);
      updateAutoModeButtons();
      break;
    default:
      break;
  }

  updateAlignmentButtonsEnabled();
  emit alignmentChanged(m_alignment);
}

void OptionsWidget::verticalAlignmentModeChanged(int idx) {
  switch (idx) {
    case 0:
      m_alignment.setVertical(Alignment::VAUTO);
      updateAutoModeButtons();
      break;
    case 1:
      m_alignment.setVertical(m_alignmentByButton.at(getCheckedAlignmentButton()).vertical());
      break;
    case 2:
      m_alignment.setVertical(Alignment::VORIGINAL);
      updateAutoModeButtons();
      break;
    default:
      break;
  }

  updateAlignmentButtonsEnabled();
  emit alignmentChanged(m_alignment);
}

void OptionsWidget::alignmentButtonClicked() {
  auto* const button = dynamic_cast<QToolButton*>(sender());
  assert(button);

  const Alignment& alignment = m_alignmentByButton.at(button);

  if (m_alignment.isAutoVertical()) {
    m_alignment.setHorizontal(alignment.horizontal());
  } else if (m_alignment.isAutoHorizontal()) {
    m_alignment.setVertical(alignment.vertical());
  } else {
    m_alignment = alignment;
  }

  emit alignmentChanged(m_alignment);
}

void OptionsWidget::showApplySettingsDialog() {
  commitSourceDpiIfValid();
  auto* dialog
      = new ApplyMarginsDialog(this, m_pageId, m_pageSelectionAccessor, m_dpi.horizontal() > 1, m_dpi.vertical() > 1);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle(tr("Apply Settings"));
  connect(dialog, SIGNAL(accepted(const std::set<PageId>&, bool, bool, bool, bool, bool, bool)), this,
          SLOT(applySettings(const std::set<PageId>&, bool, bool, bool, bool, bool, bool)));
  dialog->show();
}

void OptionsWidget::showApplyAlignmentDialog() {
  auto* dialog = new ApplyDialog(this, m_pageId, m_pageSelectionAccessor);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle(tr("Apply Alignment"));
  connect(dialog, SIGNAL(accepted(const std::set<PageId>&, bool, bool)), this,
          SLOT(applyAlignment(const std::set<PageId>&, bool, bool)));
  dialog->show();
}

void OptionsWidget::applySettings(const std::set<PageId>& pages,
                                  bool applyLeft,
                                  bool applyRight,
                                  bool applyTop,
                                  bool applyBottom,
                                  bool applyDpiX,
                                  bool applyDpiY) {
  if (pages.empty() || (!applyLeft && !applyRight && !applyTop && !applyBottom && !applyDpiX && !applyDpiY)) {
    return;
  }

  const bool copyMargins = applyLeft || applyRight || applyTop || applyBottom;
  if (copyMargins) {
    const bool autoMarginsEnabled = m_settings->isPageAutoMarginsEnabled(m_pageId);
    for (const PageId& pageId : pages) {
      m_settings->setPageAutoMarginsEnabled(pageId, autoMarginsEnabled);
      if (autoMarginsEnabled) {
        m_settings->invalidateContentSize(pageId);
      } else {
        Margins target = m_settings->getHardMarginsMM(pageId);
        if (applyLeft) {
          target.setLeft(m_marginsMM.left());
        }
        if (applyRight) {
          target.setRight(m_marginsMM.right());
        }
        if (applyTop) {
          target.setTop(m_marginsMM.top());
        }
        if (applyBottom) {
          target.setBottom(m_marginsMM.bottom());
        }
        m_settings->setHardMarginsMM(pageId, target);
      }
    }
  }

  std::set<ImageId> updatedImages;
  if ((applyDpiX || applyDpiY) && m_pages) {
    const PageSequence pageSequence = m_pages->toPageSequence(PAGE_VIEW);
    for (const PageInfo& pageInfo : pageSequence) {
      if (pages.find(pageInfo.id()) == pages.end() || updatedImages.find(pageInfo.imageId()) != updatedImages.end()) {
        continue;
      }

      const Dpi targetDpi = pageInfo.metadata().dpi();
      const Dpi dpi(applyDpiX ? m_dpi.horizontal() : targetDpi.horizontal(),
                    applyDpiY ? m_dpi.vertical() : targetDpi.vertical());
      if (dpi == targetDpi) {
        continue;
      }

      ImageMetadata metadata = pageInfo.metadata();
      metadata.setDpi(dpi);
      m_pages->updateImageMetadata(pageInfo.imageId(), metadata);
      updatedImages.insert(pageInfo.imageId());
    }

    if (!updatedImages.empty()) {
      for (const PageInfo& pageInfo : m_pages->toPageSequence(PAGE_VIEW)) {
        if (updatedImages.find(pageInfo.imageId()) != updatedImages.end()) {
          emit invalidateThumbnail(pageInfo);
        }
      }
    }
  }

  if (copyMargins) {
    emit aggregateHardSizeChanged();
  }
  if (copyMargins || !updatedImages.empty()) {
    emit invalidateAllThumbnails();
  }
  if (!updatedImages.empty()) {
    emit reloadRequested();
  }
}

void OptionsWidget::applyAlignment(const std::set<PageId>& pages, const bool copyCommonSize, const bool copyAlignment) {
  if (pages.empty() || (!copyCommonSize && !copyAlignment)) {
    return;
  }

  for (const PageId& pageId : pages) {
    if (pageId == m_pageId) {
      continue;
    }

    Alignment targetAlignment = m_settings->getPageAlignment(pageId);
    if (copyCommonSize) {
      targetAlignment.setNull(m_alignment.isNull());
    }
    if (copyAlignment) {
      targetAlignment.setHorizontal(m_alignment.horizontal());
      targetAlignment.setVertical(m_alignment.vertical());
    }
    m_settings->setPageAlignment(pageId, targetAlignment);
  }

  emit aggregateHardSizeChanged();
  emit invalidateAllThumbnails();
}

void OptionsWidget::restoreCurrentPage() {
  if (m_savedPageIds.find(m_pageId) != m_savedPageIds.end()) {
    emit restoreSavedRequested({m_pageId});
  }
}

void OptionsWidget::restoreSelectedPages() {
  std::set<PageId> pages;
  for (const PageId& pageId : m_pageSelectionAccessor.selectedPages()) {
    if (m_savedPageIds.find(pageId) != m_savedPageIds.end()) {
      pages.insert(pageId);
    }
  }
  if (!pages.empty()) {
    emit restoreSavedRequested(pages);
  }
}

void OptionsWidget::restoreChangedPages() {
  std::set<PageId> pages;
  for (const PageId& pageId : m_changedPageIds) {
    if (m_savedPageIds.find(pageId) != m_savedPageIds.end()) {
      pages.insert(pageId);
    }
  }
  if (!pages.empty()) {
    emit restoreSavedRequested(pages);
  }
}

void OptionsWidget::updateRestoreSavedActions() {
  if (!m_restoreCurrentPageAction) {
    return;
  }

  const bool currentPageCanBeRestored = m_savedPageIds.find(m_pageId) != m_savedPageIds.end();
  m_restoreCurrentPageAction->setEnabled(currentPageCanBeRestored);

  bool selectedPagesCanBeRestored = false;
  if (!m_savedPageIds.empty()) {
    const std::set<PageId> selectedPages = m_pageSelectionAccessor.selectedPages();
    selectedPagesCanBeRestored = std::any_of(selectedPages.begin(), selectedPages.end(), [this](const PageId& pageId) {
      return m_savedPageIds.find(pageId) != m_savedPageIds.end();
    });
  }
  m_restoreSelectedPagesAction->setEnabled(selectedPagesCanBeRestored);

  const bool changedPagesCanBeRestored
      = std::any_of(m_changedPageIds.begin(), m_changedPageIds.end(),
                    [this](const PageId& pageId) { return m_savedPageIds.find(pageId) != m_savedPageIds.end(); });
  m_restoreChangedPagesAction->setEnabled(changedPagesCanBeRestored);

  restoreSavedBtn->setEnabled(currentPageCanBeRestored || selectedPagesCanBeRestored || changedPagesCanBeRestored);
}

void OptionsWidget::freezeAggregateHardSizeToggled(const bool checked) {
  m_settings->setAggregateHardSizeFrozen(checked);
  emit aggregateHardSizeChanged();
}

void OptionsWidget::updateMarginsDisplay() {
  auto block = m_connectionManager.getScopedBlock();

  double topMarginValue = m_marginsMM.top();
  double bottomMarginValue = m_marginsMM.bottom();
  double leftMarginValue = m_marginsMM.left();
  double rightMarginValue = m_marginsMM.right();
  UnitsProvider::getInstance().convertFrom(leftMarginValue, topMarginValue, MILLIMETRES, m_dpi);
  UnitsProvider::getInstance().convertFrom(rightMarginValue, bottomMarginValue, MILLIMETRES, m_dpi);

  topMarginSpinBox->setValue(topMarginValue);
  bottomMarginSpinBox->setValue(bottomMarginValue);
  leftMarginSpinBox->setValue(leftMarginValue);
  rightMarginSpinBox->setValue(rightMarginValue);

  m_leftRightLinked = m_leftRightLinked && (leftMarginSpinBox->value() == rightMarginSpinBox->value());
  m_topBottomLinked = m_topBottomLinked && (topMarginSpinBox->value() == bottomMarginSpinBox->value());
  updateLinkDisplay(topBottomLink, m_topBottomLinked);
  updateLinkDisplay(leftRightLink, m_leftRightLinked);
}

void OptionsWidget::updateLinkDisplay(QToolButton* button, const bool linked) {
  button->setIcon(linked ? m_chainIcon : m_brokenChainIcon);
}

void OptionsWidget::updateAlignmentButtonsEnabled() {
  bool enableHorizontalButtons = !m_alignment.isAutoHorizontal() ? alignWithOthersCB->isChecked() : false;
  bool enableVerticalButtons = !m_alignment.isAutoVertical() ? alignWithOthersCB->isChecked() : false;

  alignTopLeftBtn->setEnabled(enableHorizontalButtons && enableVerticalButtons);
  alignTopBtn->setEnabled(enableVerticalButtons);
  alignTopRightBtn->setEnabled(enableHorizontalButtons && enableVerticalButtons);
  alignLeftBtn->setEnabled(enableHorizontalButtons);
  alignCenterBtn->setEnabled(enableHorizontalButtons || enableVerticalButtons);
  alignRightBtn->setEnabled(enableHorizontalButtons);
  alignBottomLeftBtn->setEnabled(enableHorizontalButtons && enableVerticalButtons);
  alignBottomBtn->setEnabled(enableVerticalButtons);
  alignBottomRightBtn->setEnabled(enableHorizontalButtons && enableVerticalButtons);
}

void OptionsWidget::updateMarginsControlsEnabled() {
  const bool enabled = !m_settings->isPageAutoMarginsEnabled(m_pageId);

  topMarginSpinBox->setEnabled(enabled);
  bottomMarginSpinBox->setEnabled(enabled);
  leftMarginSpinBox->setEnabled(enabled);
  rightMarginSpinBox->setEnabled(enabled);
  topBottomLink->setEnabled(enabled);
  leftRightLink->setEnabled(enabled);
  m_zeroMarginsBtn->setEnabled(enabled);
}

#define CONNECT(...) m_connectionManager.addConnection(connect(__VA_ARGS__))

void OptionsWidget::setupUiConnections() {
  CONNECT(topMarginSpinBox, SIGNAL(valueChanged(double)), this, SLOT(vertMarginsChanged(double)));
  CONNECT(bottomMarginSpinBox, SIGNAL(valueChanged(double)), this, SLOT(vertMarginsChanged(double)));
  CONNECT(leftMarginSpinBox, SIGNAL(valueChanged(double)), this, SLOT(horMarginsChanged(double)));
  CONNECT(rightMarginSpinBox, SIGNAL(valueChanged(double)), this, SLOT(horMarginsChanged(double)));
  CONNECT(autoMargins, SIGNAL(toggled(bool)), this, SLOT(autoMarginsToggled(bool)));
  CONNECT(hAlignmentModeCB, SIGNAL(currentIndexChanged(int)), this, SLOT(horizontalAlignmentModeChanged(int)));
  CONNECT(vAlignmentModeCB, SIGNAL(currentIndexChanged(int)), this, SLOT(verticalAlignmentModeChanged(int)));
  CONNECT(topBottomLink, SIGNAL(clicked()), this, SLOT(topBottomLinkClicked()));
  CONNECT(leftRightLink, SIGNAL(clicked()), this, SLOT(leftRightLinkClicked()));
  CONNECT(m_zeroMarginsBtn, SIGNAL(clicked()), this, SLOT(zeroMarginsClicked()));
  CONNECT(applySettingsBtn, SIGNAL(clicked()), this, SLOT(showApplySettingsDialog()));
  CONNECT(sourceDpiCombo, SIGNAL(activated(int)), this, SLOT(sourceDpiComboActivated(int)));
  CONNECT(sourceXDpi, SIGNAL(editingFinished()), this, SLOT(sourceDpiEditingFinished()));
  CONNECT(sourceYDpi, SIGNAL(editingFinished()), this, SLOT(sourceDpiEditingFinished()));
  CONNECT(alignWithOthersCB, SIGNAL(toggled(bool)), this, SLOT(alignWithOthersToggled()));
  CONNECT(applyAlignmentBtn, SIGNAL(clicked()), this, SLOT(showApplyAlignmentDialog()));
  CONNECT(freezeAggregateHardSizeCb, SIGNAL(clicked(bool)), this, SLOT(freezeAggregateHardSizeToggled(bool)));
  for (const auto& kv : m_alignmentByButton) {
    CONNECT(kv.first, SIGNAL(clicked()), this, SLOT(alignmentButtonClicked()));
  }
}

#undef CONNECT

bool OptionsWidget::leftRightLinked() const {
  return m_leftRightLinked;
}

bool OptionsWidget::topBottomLinked() const {
  return m_topBottomLinked;
}

const Margins& OptionsWidget::marginsMM() const {
  return m_marginsMM;
}

const Alignment& OptionsWidget::alignment() const {
  return m_alignment;
}

void OptionsWidget::updateAutoModeButtons() {
  auto block = m_connectionManager.getScopedBlock();

  if (m_alignment.isAutoVertical() && !m_alignment.isAutoHorizontal()) {
    switch (m_alignmentByButton.at(getCheckedAlignmentButton()).horizontal()) {
      case Alignment::LEFT:
        alignLeftBtn->setChecked(true);
        break;
      case Alignment::RIGHT:
        alignRightBtn->setChecked(true);
        break;
      default:
        alignCenterBtn->setChecked(true);
        break;
    }
  } else if (m_alignment.isAutoHorizontal() && !m_alignment.isAutoVertical()) {
    switch (m_alignmentByButton.at(getCheckedAlignmentButton()).vertical()) {
      case Alignment::TOP:
        alignTopBtn->setChecked(true);
        break;
      case Alignment::BOTTOM:
        alignBottomBtn->setChecked(true);
        break;
      default:
        alignCenterBtn->setChecked(true);
        break;
    }
  }
}

QToolButton* OptionsWidget::getCheckedAlignmentButton() const {
  auto* checkedButton = dynamic_cast<QToolButton*>(m_alignmentButtonGroup->checkedButton());
  if (!checkedButton) {
    checkedButton = alignCenterBtn;
  }
  return checkedButton;
}

void OptionsWidget::updateAlignmentModeEnabled() {
  const bool isAlignmentNull = m_alignment.isNull();

  vAlignmentModeCB->setEnabled(!isAlignmentNull);
  hAlignmentModeCB->setEnabled(!isAlignmentNull);

  updateAlignmentButtonsEnabled();
}

void OptionsWidget::setupIcons() {
  auto& iconProvider = IconProvider::getInstance();
  topBottomLink->setIcon(iconProvider.getIcon("ver_chain"));
  leftRightLink->setIcon(iconProvider.getIcon("ver_chain"));
  alignTopLeftBtn->setIcon(iconProvider.getIcon("stock-gravity-north-west"));
  alignTopBtn->setIcon(iconProvider.getIcon("stock-gravity-north"));
  alignTopRightBtn->setIcon(iconProvider.getIcon("stock-gravity-north-east"));
  alignRightBtn->setIcon(iconProvider.getIcon("stock-gravity-east"));
  alignBottomRightBtn->setIcon(iconProvider.getIcon("stock-gravity-south-east"));
  alignBottomBtn->setIcon(iconProvider.getIcon("stock-gravity-south"));
  alignBottomLeftBtn->setIcon(iconProvider.getIcon("stock-gravity-south-west"));
  alignLeftBtn->setIcon(iconProvider.getIcon("stock-gravity-west"));
  alignCenterBtn->setIcon(iconProvider.getIcon("stock-center"));
  m_chainIcon = iconProvider.getIcon("stock-vchain");
  m_brokenChainIcon = iconProvider.getIcon("stock-vchain-broken");
}

void OptionsWidget::setupSourceDpiControls() {
  QSizePolicy comboSizePolicy = sourceDpiCombo->sizePolicy();
  comboSizePolicy.setHorizontalPolicy(QSizePolicy::Fixed);
  sourceDpiCombo->setSizePolicy(comboSizePolicy);
  sourceDpiCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);

  sourceDpiCombo->addItem(tr("Custom"), QVariant());
  sourceDpiCombo->addItem(QStringLiteral("300 x 300"), QSize(300, 300));
  sourceDpiCombo->addItem(QStringLiteral("400 x 400"), QSize(400, 400));
  sourceDpiCombo->addItem(QStringLiteral("600 x 600"), QSize(600, 600));
  sourceDpiCombo->addItem(QStringLiteral("1200 x 1200"), QSize(1200, 1200));

  sourceXDpi->setMaxLength(4);
  sourceYDpi->setMaxLength(4);
  sourceXDpi->setValidator(new QIntValidator(sourceXDpi));
  sourceYDpi->setValidator(new QIntValidator(sourceYDpi));

  m_sourceDpiNormalPalette = sourceXDpi->palette();
  m_sourceDpiErrorPalette = m_sourceDpiNormalPalette;
  const QColor errorColor(ColorSchemeManager::instance().getColorParam("FixDpiDialogErrorText", QColor(Qt::red)));
  m_sourceDpiErrorPalette.setColor(QPalette::Text, errorColor);
}

void OptionsWidget::updateSourceDpiDisplay() {
  auto block = m_connectionManager.getScopedBlock();

  if (m_dpi.isNull()) {
    sourceXDpi->clear();
    sourceYDpi->clear();
  } else {
    sourceXDpi->setText(QString::number(m_dpi.horizontal()));
    sourceYDpi->setText(QString::number(m_dpi.vertical()));
  }

  updateSourceDpiComboFromFields();

  const ImageMetadata metadata(m_sourceImagePixelSize, m_dpi);
  decorateSourceDpiField(sourceXDpi, metadata.horizontalDpiStatus());
  decorateSourceDpiField(sourceYDpi, metadata.verticalDpiStatus());
}

void OptionsWidget::commitSourceDpiIfValid() {
  if (m_pageId.isNull() || !m_pages) {
    return;
  }

  bool xOk = false;
  bool yOk = false;
  const int horizontalDpi = sourceXDpi->text().toInt(&xOk);
  const int verticalDpi = sourceYDpi->text().toInt(&yOk);
  if (!xOk || !yOk) {
    return;
  }

  const Dpi dpi(horizontalDpi, verticalDpi);
  if (dpi == m_dpi) {
    return;
  }

  const ImageMetadata updated(m_sourceImagePixelSize, dpi);
  if (!updated.isDpiOK()) {
    return;
  }

  m_pages->updateImageMetadata(m_pageId.imageId(), updated);
  for (const PageInfo& pageInfo : m_pages->toPageSequence(PAGE_VIEW)) {
    if (pageInfo.imageId() == m_pageId.imageId()) {
      emit invalidateThumbnail(pageInfo);
    }
  }
  m_dpi = dpi;
  emit invalidateAllThumbnails();
  emit reloadRequested();
  updateMarginsDisplay();
}

void OptionsWidget::decorateSourceDpiField(QLineEdit* field, const ImageMetadata::DpiStatus dpiStatus) {
  if (dpiStatus == ImageMetadata::DPI_OK) {
    field->setPalette(m_sourceDpiNormalPalette);
    field->setToolTip(QString());
    return;
  }

  field->setPalette(m_sourceDpiErrorPalette);
  switch (dpiStatus) {
    case ImageMetadata::DPI_TOO_LARGE:
      field->setToolTip(tr("DPI is too large and most likely wrong."));
      break;
    case ImageMetadata::DPI_TOO_SMALL:
      field->setToolTip(
          tr("DPI is too small.\nEven if it's correct, you are not going to get acceptable results with it."));
      break;
    case ImageMetadata::DPI_TOO_SMALL_FOR_THIS_PIXEL_SIZE:
      field->setToolTip(
          tr("An extremely low DPI value.\n"
             "That might correspond to a very large paper size for the pixel size in question."));
      break;
    default:
      field->setToolTip(QString());
      break;
  }
}

void OptionsWidget::updateSourceDpiComboFromFields() {
  bool xOk = false;
  bool yOk = false;
  const QSize dpi(sourceXDpi->text().toInt(&xOk), sourceYDpi->text().toInt(&yOk));

  if (xOk && yOk) {
    const int count = sourceDpiCombo->count();
    for (int i = 0; i < count; ++i) {
      const QVariant data(sourceDpiCombo->itemData(i));
      if (data.isValid() && (dpi == data.toSize())) {
        sourceDpiCombo->setCurrentIndex(i);
        return;
      }
    }
  }

  sourceDpiCombo->setCurrentIndex(0);
}

void OptionsWidget::keepSourceDpiFieldsEnabled() {
  sourceDpiLabel->setEnabled(true);
  sourceDpiCombo->setEnabled(true);
  sourceDpiTimesLabel->setEnabled(true);
  sourceXDpi->setEnabled(true);
  sourceYDpi->setEnabled(true);
}

bool OptionsWidget::isSourceDpiFieldFocused() const {
  const QWidget* const focused = focusWidget();
  return (focused == sourceXDpi) || (focused == sourceYDpi) || (focused == sourceDpiCombo);
}

void OptionsWidget::sourceDpiComboActivated(const int index) {
  const QVariant data(sourceDpiCombo->itemData(index));
  if (!data.isValid()) {
    return;
  }

  const QSize dpi(data.toSize());
  sourceXDpi->setText(QString::number(dpi.width()));
  sourceYDpi->setText(QString::number(dpi.height()));
  sourceDpiEditingFinished();
}

void OptionsWidget::sourceDpiEditingFinished() {
  updateSourceDpiComboFromFields();

  bool xOk = false;
  bool yOk = false;
  const int horizontalDpi = sourceXDpi->text().toInt(&xOk);
  const int verticalDpi = sourceYDpi->text().toInt(&yOk);
  if (xOk && yOk) {
    const ImageMetadata metadata(m_sourceImagePixelSize, Dpi(horizontalDpi, verticalDpi));
    decorateSourceDpiField(sourceXDpi, metadata.horizontalDpiStatus());
    decorateSourceDpiField(sourceYDpi, metadata.verticalDpiStatus());
  }

  commitSourceDpiIfValid();
}
}  // namespace page_layout
