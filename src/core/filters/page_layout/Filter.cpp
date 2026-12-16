// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include "Filter.h"

#include <OrderByDeviationProvider.h>
#include <filters/dewarp/Filter.h>

#include <utility>

#include "CacheDrivenTask.h"
#include "FilterUiInterface.h"
#include "Guide.h"
#include "OptionsWidget.h"
#include "OrderByHeightProvider.h"
#include "OrderByWidthProvider.h"
#include "Params.h"
#include "ProjectPages.h"
#include "ProjectReader.h"
#include "ProjectWriter.h"
#include "Settings.h"
#include "Task.h"
#include "Utils.h"

namespace page_layout {
Filter::Filter(std::shared_ptr<ProjectPages> pages, const PageSelectionAccessor& pageSelectionAccessor)
    : m_pages(std::move(pages)), m_settings(std::make_shared<Settings>()), m_selectedPageOrder(0) {
  m_optionsWidget.reset(new OptionsWidget(m_settings, m_pages, pageSelectionAccessor));

  const PageOrderOption::ProviderPtr defaultOrder;
  const auto orderByWidth = std::make_shared<OrderByWidthProvider>(m_settings);
  const auto orderByHeight = std::make_shared<OrderByHeightProvider>(m_settings);
  const auto orderByDeviation = std::make_shared<OrderByDeviationProvider>(m_settings->deviationProvider());
  m_pageOrderOptions.emplace_back(tr("Natural order"), defaultOrder);
  m_pageOrderOptions.emplace_back(tr("Order by increasing width"), orderByWidth);
  m_pageOrderOptions.emplace_back(tr("Order by increasing height"), orderByHeight);
  m_pageOrderOptions.emplace_back(tr("Order by decreasing deviation"), orderByDeviation);
}

Filter::~Filter() = default;

QString Filter::getName() const {
  return tr("Margins");
}

PageView Filter::getView() const {
  return PAGE_VIEW;
}

void Filter::selected() {
  m_settings->removePagesMissingFrom(m_pages->toPageSequence(getView()));
}

int Filter::selectedPageOrder() const {
  return m_selectedPageOrder;
}

void Filter::selectPageOrder(int option) {
  assert((unsigned) option < m_pageOrderOptions.size());
  m_selectedPageOrder = option;
}

std::vector<PageOrderOption> Filter::pageOrderOptions() const {
  return m_pageOrderOptions;
}

void Filter::performRelinking(const AbstractRelinker& relinker) {
  m_settings->performRelinking(relinker);
}

void Filter::preUpdateUI(FilterUiInterface* ui, const PageInfo& pageInfo) {
  const Margins marginsMm(m_settings->getHardMarginsMM(pageInfo.id()));
  const Alignment alignment(m_settings->getPageAlignment(pageInfo.id()));
  m_optionsWidget->preUpdateUI(pageInfo, marginsMm, alignment);
  ui->setOptionsWidget(m_optionsWidget.get(), ui->KEEP_OWNERSHIP);
}

QDomElement Filter::saveSettings(const ProjectWriter& writer, QDomDocument& doc) const {
  QDomElement filterEl(doc.createElement("page-layout"));

  filterEl.setAttribute("showMiddleRect", m_settings->isShowingMiddleRectEnabled() ? "1" : "0");
  filterEl.setAttribute("guidesInitialized", m_settings->guidesInitialized() ? "1" : "0");

  if (!m_settings->guides().empty()) {
    QDomElement guidesEl(doc.createElement("guides"));
    for (const Guide& guide : m_settings->guides()) {
      guidesEl.appendChild(guide.toXml(doc, "guide"));
    }
    filterEl.appendChild(guidesEl);
  }

  writer.enumPages(
      [&](const PageId& pageId, int numericId) { this->writePageSettings(doc, filterEl, pageId, numericId); });
  return filterEl;
}

void Filter::writePageSettings(QDomDocument& doc, QDomElement& filterEl, const PageId& pageId, int numericId) const {
  const std::unique_ptr<Params> params(m_settings->getPageParams(pageId));
  if (!params) {
    return;
  }

  QDomElement pageEl(doc.createElement("page"));
  pageEl.setAttribute("id", numericId);
  pageEl.appendChild(params->toXml(doc, "params"));

  filterEl.appendChild(pageEl);
}

void Filter::loadSettings(const ProjectReader& reader, const QDomElement& filtersEl) {
  m_settings->clear();

  const QDomElement filterEl(filtersEl.namedItem("page-layout").toElement());

  m_settings->enableShowingMiddleRect(filterEl.attribute("showMiddleRect") == "1");

  const QDomElement guidesEl = filterEl.namedItem("guides").toElement();
  m_settings->setGuidesInitialized(filterEl.attribute("guidesInitialized") == "1" || !guidesEl.isNull());
  if (!guidesEl.isNull()) {
    QDomNode node(guidesEl.firstChild());
    for (; !node.isNull(); node = node.nextSibling()) {
      if (!node.isElement() || (node.nodeName() != "guide")) {
        continue;
      }
      m_settings->guides().emplace_back(node.toElement());
    }
  }

  const QString pageTagName("page");
  QDomNode node(filterEl.firstChild());
  for (; !node.isNull(); node = node.nextSibling()) {
    if (!node.isElement()) {
      continue;
    }
    if (node.nodeName() != pageTagName) {
      continue;
    }
    const QDomElement el(node.toElement());

    bool ok = true;
    const int id = el.attribute("id").toInt(&ok);
    if (!ok) {
      continue;
    }

    const PageId pageId(reader.pageId(id));
    if (pageId.isNull()) {
      continue;
    }

    const QDomElement paramsEl(el.namedItem("params").toElement());
    if (paramsEl.isNull()) {
      continue;
    }

    const Params params(paramsEl);
    m_settings->setPageParams(pageId, params);
  }
}  // Filter::loadSettings

void Filter::setContentBox(const PageId& pageId,
                           const ImageTransformation& xform,
                           const QRectF& pageRect,
                           const QRectF& contentRect,
                           const bool pageBoundaryEnabled) {
  const QSizeF contentSizeMm(Utils::calcRectSizeMM(xform, contentRect));
  const QSizeF pageBoundarySizeMM = pageBoundaryEnabled ? Utils::calcRectSizeMM(xform, pageRect) : QSizeF();
  m_settings->updateContentSizeAndGetParams(pageId, pageRect, contentRect, contentSizeMm, pageBoundaryEnabled,
                                            pageBoundarySizeMM, nullptr, nullptr, &xform);
}

void Filter::invalidateContentBox(const PageId& pageId) {
  m_settings->invalidateContentSize(pageId);
}

bool Filter::checkReadyForOutput(const ProjectPages& pages, const PageId* ignore) {
  const PageSequence snapshot(pages.toPageSequence(PAGE_VIEW));
  return m_settings->checkEverythingDefined(snapshot, ignore);
}

std::shared_ptr<Task> Filter::createTask(const PageId& pageId,
                                         std::shared_ptr<dewarp::Task> nextTask,
                                         const bool batch,
                                         const bool debug) {
  return std::make_shared<Task>(std::static_pointer_cast<Filter>(shared_from_this()), std::move(nextTask), m_settings,
                                pageId, batch, debug);
}

std::shared_ptr<CacheDrivenTask> Filter::createCacheDrivenTask(
    std::shared_ptr<dewarp::CacheDrivenTask> nextTask,
    const bool highlightMarginDeviation,
    std::shared_ptr<page_number::Settings> pageNumberSettings,
    std::vector<PageId> orderedPageIds) {
  return std::make_shared<CacheDrivenTask>(std::move(nextTask), m_settings, highlightMarginDeviation,
                                           std::move(pageNumberSettings), std::move(orderedPageIds));
}

void Filter::loadDefaultSettings(const PageInfo& pageInfo) {
  if (!m_settings->isParamsNull(pageInfo.id()))
    return;

  m_settings->setPageParams(pageInfo.id(), Utils::buildDefaultParams(pageInfo.metadata().dpi()));
}

OptionsWidget* Filter::optionsWidget() {
  return m_optionsWidget.get();
}

Filter::SavedPageSettings Filter::savedPageSettings(const PageId& pageId) const {
  return {m_settings->getHardMarginsMM(pageId), m_settings->getPageAlignment(pageId),
          m_settings->isPageAutoMarginsEnabled(pageId)};
}

void Filter::restorePageSettings(const PageId& pageId, const SavedPageSettings& settings) {
  m_settings->setPageAutoMarginsEnabled(pageId, false);
  m_settings->setPageAlignment(pageId, settings.alignment);
  m_settings->setHardMarginsMM(pageId, settings.hardMargins);
  m_settings->setPageAutoMarginsEnabled(pageId, settings.autoMargins);
}

void Filter::setRestoreSavedPageIds(const std::set<PageId>& savedPageIds, const std::set<PageId>& changedPageIds) {
  m_optionsWidget->setRestoreSavedPageIds(savedPageIds, changedPageIds);
}
}  // namespace page_layout