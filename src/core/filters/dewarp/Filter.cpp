// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Filter.h"

#include <QComboBox>
#include <QDateTime>
#include <QDomDocument>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QPixmapCache>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>

#include <cmath>
#include <stdexcept>
#include <utility>

#include "AbstractRelinker.h"
#include "BasicImageView.h"
#include "ErrorWidget.h"
#include "FilterData.h"
#include "FilterOptionsWidget.h"
#include "FilterStatusCollector.h"
#include "FilterUiInterface.h"
#include "ImagePresentation.h"
#include "IncompleteThumbnail.h"
#include "PageSelectionAccessor.h"
#include "PageWarp.h"
#include "PathUtils.h"
#include "ProjectReader.h"
#include "ProjectWriter.h"
#include "RelinkablePath.h"
#include "TaskStatus.h"
#include "ThumbnailBase.h"
#include "ThumbnailCollector.h"
#include "filters/fix_orientation/ApplyDialog.h"
#include "filters/output/CacheDrivenTask.h"
#include "filters/output/DewarpingView.h"
#include "filters/page_number/Settings.h"
#include "filters/page_number/Task.h"

namespace dewarp {
namespace {
QByteArray detectionKey(const PageId& page, const ImageTransformation& input, const QPolygonF& content, double depth) {
  const QFileInfo file(core::toQString(page.imageId().filePath()));
  return QByteArrayLiteral("stable-1:") + PageWarp::geometryKey(input, content) + ':'
         + QByteArray::number(depth, 'g', 17) + ':' + QByteArray::number(file.size()) + ':'
         + QByteArray::number(file.lastModified().toMSecsSinceEpoch());
}

bool hasContent(const ImageTransformation& input, const QPolygonF& sourceContent) {
  const QRectF bounds = input.transform().map(sourceContent).boundingRect();
  return bounds.width() > 1.0 && bounds.height() > 1.0;
}

class WarpedThumbnail final : public ThumbnailBase {
 public:
  WarpedThumbnail(ThumbnailCollector& collector, const PageInfo& page, std::shared_ptr<const PageWarp> warp)
      : ThumbnailBase(collector.thumbnailCache(), collector.maxLogicalThumbSize(), page.imageId(), warp->xform()),
        m_warp(std::move(warp)),
        m_size(m_warp->xform()
                   .resultingRect()
                   .size()
                   .scaled(collector.maxLogicalThumbSize(), Qt::KeepAspectRatio)
                   .toSize()) {}

 private:
  QPixmap preparePixmap(const QPixmap& source) const override {
    const QString key = QStringLiteral("dewarp:%1:%2:%3x%4")
                            .arg(QString::fromLatin1(m_warp->key()))
                            .arg(source.cacheKey())
                            .arg(m_size.width())
                            .arg(m_size.height());
    QPixmap result;
    if (!QPixmapCache::find(key, &result)) {
      try {
        result = QPixmap::fromImage(m_warp->render(source.toImage(), m_size.expandedTo(QSize(1, 1))));
        QPixmapCache::insert(key, result);
      } catch (const std::invalid_argument& error) {
        qWarning() << "Could not render the dewarp thumbnail:" << error.what();
      }
    }
    return result;
  }

  std::shared_ptr<const PageWarp> m_warp;
  QSize m_size;
};
}  // namespace

class OptionsWidget final : public FilterOptionsWidget {
  Q_DECLARE_TR_FUNCTIONS(dewarp::OptionsWidget)

 public:
  OptionsWidget(Filter& filter, const PageSelectionAccessor& pageSelection)
      : m_filter(filter), m_pageSelection(pageSelection) {
    auto* layout = new QFormLayout(this);
    m_mode = new QComboBox(this);
    m_mode->setObjectName("dewarpMode");
    m_mode->addItems({tr("Off"), tr("Auto"), tr("Manual")});
    layout->addRow(tr("Mode:"), m_mode);
    m_apply = new QPushButton(tr("Apply to ..."), this);
    m_apply->setObjectName("dewarpApplyTo");
    layout->addRow(m_apply);

    m_depth = new QDoubleSpinBox(this);
    m_depth->setObjectName("dewarpDepth");
    m_depth->setRange(1.0, 3.0);
    m_depth->setDecimals(2);
    m_depth->setSingleStep(0.1);
    m_depth->setKeyboardTracking(false);
    layout->addRow(tr("Depth:"), m_depth);

    m_redetect = new QPushButton(tr("Detect curves again"), this);
    layout->addRow(m_redetect);
    m_status = new QLabel(this);
    m_status->setObjectName("dewarpStatus");
    m_status->setWordWrap(true);
    layout->addRow(m_status);

    connect(m_mode, &QComboBox::activated, this, [this](int index) {
      Filter::Params params = m_filter.params(m_page);
      params.mode = static_cast<Filter::Mode>(index);
      if (params.mode == Filter::Mode::Auto) {
        params.autoKey.clear();
      } else if (params.mode == Filter::Mode::Manual) {
        params.manualKey = params.autoKey;
        currentTab = 0;
      }
      commit(params);
    });
    connect(m_depth, &QDoubleSpinBox::valueChanged, this, [this](double depth) {
      Filter::Params params = m_filter.params(m_page);
      params.depth = depth;
      commit(params);
    });
    connect(m_redetect, &QPushButton::clicked, this, [this] {
      Filter::Params params = m_filter.params(m_page);
      params.autoKey.clear();
      commit(params);
    });
    connect(m_apply, &QPushButton::clicked, this, &OptionsWidget::showApplyDialog);
  }

  void update(const PageId& page, bool ready, const QString& message = {}) {
    m_page = page;
    const Filter::Params params = m_filter.params(page);
    const QSignalBlocker depthBlock(m_depth);
    m_mode->setCurrentIndex(static_cast<int>(params.mode));
    m_mode->setEnabled(ready);
    m_apply->setEnabled(ready && params.mode != Filter::Mode::Manual);
    m_depth->setValue(params.depth);
    m_depth->setEnabled(ready && params.model.isValid() && params.mode != Filter::Mode::Off);
    m_redetect->setEnabled(ready && params.mode == Filter::Mode::Auto);
    m_status->setText(message);
  }

  void edit(const dewarping::DistortionModel& model, const ImageTransformation& input, const QPolygonF& content) {
    Filter::Params params = m_filter.params(m_page);
    try {
      const PageWarp validated(input, content, model, params.depth);
    } catch (const std::invalid_argument& error) {
      qWarning() << "Rejected manual dewarp guides:" << error.what();
      m_status->setText(tr("These guides would fold the page. Adjust them and try again."));
      return;
    } catch (const std::runtime_error& error) {
      qWarning() << "Could not calculate manual dewarp guides:" << error.what();
      m_status->setText(tr("These guides cannot be used. Adjust them and try again."));
      return;
    }
    params.mode = Filter::Mode::Manual;
    params.autoKey.clear();
    params.manualKey = detectionKey(m_page, input, content, params.depth);
    params.model = model;
    commit(params);
  }

  int currentTab = 1;

 private:
  void showApplyDialog() {
    const Filter::Mode mode = m_filter.params(m_page).mode;
    if (mode == Filter::Mode::Manual) {
      return;
    }
    auto* dialog = new fix_orientation::ApplyDialog(this, m_page, m_pageSelection);
    dialog->setWindowTitle(tr("Apply Dewarp mode"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    const auto apply = [this, mode](const std::set<PageId>& pages) {
      bool changed = false;
      bool reload = false;
      for (const PageId& page : pages) {
        Filter::Params params = m_filter.params(page);
        if (params.mode != mode) {
          params.mode = mode;
          params.autoKey.clear();
          m_filter.setParams(page, params);
          m_filter.m_pageNumberSettings->invalidateRecognition(page);
          changed = true;
          reload |= page == m_page;
        }
      }
      if (changed) {
        emit projectSettingsChanged();
        emit invalidateAllThumbnails();
        if (reload) {
          emit reloadRequested();
        }
      }
    };
    connect(dialog, &fix_orientation::ApplyDialog::appliedTo, this, apply);
    connect(dialog, &fix_orientation::ApplyDialog::appliedToAllPages, this, apply);
    dialog->show();
  }

  void commit(const Filter::Params& params) {
    m_filter.setParams(m_page, params);
    m_filter.m_pageNumberSettings->invalidateRecognition(m_page);
    emit projectSettingsChanged();
    emit invalidateThumbnail(m_page);
    emit reloadRequested();
  }

  Filter& m_filter;
  PageSelectionAccessor m_pageSelection;
  PageId m_page;
  QComboBox* m_mode;
  QPushButton* m_apply;
  QDoubleSpinBox* m_depth;
  QPushButton* m_redetect;
  QLabel* m_status;
};

Filter::Filter(const PageSelectionAccessor& pageSelection, std::shared_ptr<page_number::Settings> pageNumberSettings)
    : m_pageNumberSettings(std::move(pageNumberSettings)), m_options(new OptionsWidget(*this, pageSelection)) {}
Filter::~Filter() = default;

QString Filter::getName() const {
  return tr("Dewarp");
}

PageView Filter::getView() const {
  return PAGE_VIEW;
}

Filter::Params Filter::params(const PageId& page) const {
  const std::lock_guard lock(m_mutex);
  const auto it = m_pages.find(page);
  return it == m_pages.end() ? Params() : it->second;
}

void Filter::setParams(const PageId& page, const Params& params) {
  const std::lock_guard lock(m_mutex);
  m_pages[page] = params;
}

void Filter::performRelinking(const AbstractRelinker& relinker) {
  const std::lock_guard lock(m_mutex);
  std::map<PageId, Params> relinked;
  for (const auto& [page, params] : m_pages) {
    PageId newPage(page);
    newPage.imageId().setFilePath(
        relinker.substitutionPathFor(RelinkablePath(page.imageId().filePath(), RelinkablePath::File)));
    relinked.emplace(newPage, params);
  }
  m_pages.swap(relinked);
}

void Filter::preUpdateUI(FilterUiInterface* ui, const PageInfo& pageInfo) {
  m_options->update(pageInfo.id(), false);
  ui->setOptionsWidget(m_options.get(), ui->KEEP_OWNERSHIP);
}

QDomElement Filter::saveSettings(const ProjectWriter& writer, QDomDocument& doc) const {
  QDomElement filter = doc.createElement("dewarp");
  writer.enumPages([&](const PageId& page, const int id) {
    const Params saved = params(page);
    if (saved.mode == Mode::Off && !saved.model.isValid()) {
      return;
    }
    QDomElement element = doc.createElement("page");
    element.setAttribute("id", id);
    element.setAttribute("mode", saved.mode == Mode::Auto ? "auto" : saved.mode == Mode::Manual ? "manual" : "off");
    element.setAttribute("depth", saved.depth);
    element.setAttribute("auto-key", QString::fromLatin1(saved.autoKey));
    element.setAttribute("manual-key", QString::fromLatin1(saved.manualKey));
    if (saved.model.isValid()) {
      element.appendChild(saved.model.toXml(doc, "curves"));
    }
    filter.appendChild(element);
  });
  return filter;
}

void Filter::loadSettings(const ProjectReader& reader, const QDomElement& filtersEl) {
  const std::lock_guard lock(m_mutex);
  m_pages.clear();
  const QDomElement filter = filtersEl.firstChildElement("dewarp");
  for (QDomElement element = filter.firstChildElement("page"); !element.isNull();
       element = element.nextSiblingElement("page")) {
    bool ok = false;
    const int id = element.attribute("id").toInt(&ok);
    const PageId page = ok ? reader.pageId(id) : PageId();
    if (page.isNull()) {
      continue;
    }
    Params loaded;
    const QString mode = element.attribute("mode");
    loaded.mode = mode == "auto" ? Mode::Auto : mode == "manual" ? Mode::Manual : Mode::Off;
    const double depth = element.attribute("depth").toDouble(&ok);
    if (ok && std::isfinite(depth) && depth >= 1.0 && depth <= 3.0) {
      loaded.depth = depth;
    } else {
      qWarning() << "Invalid dewarp depth for project page" << id;
    }
    loaded.autoKey = element.attribute("auto-key").toLatin1();
    loaded.manualKey = element.attribute("manual-key").toLatin1();
    loaded.model = dewarping::DistortionModel(element.firstChildElement("curves"));
    m_pages.emplace(page, std::move(loaded));
  }
}

std::shared_ptr<Task> Filter::createTask(const PageId& page, std::shared_ptr<page_number::Task> next, bool batch) {
  return std::make_shared<Task>(std::static_pointer_cast<Filter>(shared_from_this()), page, std::move(next), batch);
}

std::shared_ptr<CacheDrivenTask> Filter::createCacheDrivenTask(std::shared_ptr<output::CacheDrivenTask> next) {
  return std::make_shared<CacheDrivenTask>(std::static_pointer_cast<Filter>(shared_from_this()), std::move(next));
}

class Task::Result final : public FilterResult {
 public:
  Result(std::shared_ptr<Filter> filter,
         PageId page,
         const FilterData& before,
         const QPolygonF& content,
         QImage after,
         bool batch,
         QString message,
         bool failed)
      : m_filter(std::move(filter)),
        m_page(std::move(page)),
        m_before(before.origImage()),
        m_xform(before.xform()),
        m_content(content),
        m_after(std::move(after)),
        m_batch(batch),
        m_message(std::move(message)),
        m_failed(failed) {
    if (!m_batch) {
      m_beforePreview = ImageViewBase::createDownscaledImage(m_before);
      m_afterPreview = m_after.isNull() ? QImage() : ImageViewBase::createDownscaledImage(m_after);
    }
  }

  std::shared_ptr<AbstractFilter> filter() override { return m_filter; }

  void updateUI(FilterUiInterface* ui) override {
    ui->invalidateThumbnail(m_page);
    if (m_batch) {
      return;
    }
    auto* options = m_filter->m_options.get();
    options->update(m_page, true, m_message);
    ui->setOptionsWidget(options, ui->KEEP_OWNERSHIP);
    const Filter::Params params = m_filter->params(m_page);
    const QRectF content = m_xform.transform().map(m_content).boundingRect();
    const ImagePresentation before(m_xform.transform(), m_xform.resultingPreCropArea());
    auto* tabs = new QTabWidget();
    tabs->setObjectName("dewarpViews");
    if (params.mode != Filter::Mode::Off && hasContent(m_xform, m_content)) {
      output::DewarpingOptions guides;
      guides.setDewarpingMode(output::AUTO);
      auto* editor
          = new output::DewarpingView(m_before, m_beforePreview, m_xform.transform(), m_xform.resultingPreCropArea(),
                                      content, m_page, guides, params.model, output::DepthPerception(params.depth));
      QObject::connect(editor, &output::DewarpingView::distortionModelChanged, options,
                       [options, input = m_xform, content = m_content](const dewarping::DistortionModel& model) {
                         options->edit(model, input, content);
                       });
      tabs->addTab(editor, Filter::tr("Before / guides"));
    } else {
      tabs->addTab(new BasicImageView(m_before, m_beforePreview, before), Filter::tr("Before"));
    }
    QWidget* afterView;
    if (m_failed) {
      afterView = new ErrorWidget(m_message);
    } else if (m_after.isNull()) {
      afterView = new BasicImageView(m_before, m_beforePreview, before);
    } else {
      afterView = new BasicImageView(m_after, m_afterPreview);
    }
    tabs->addTab(afterView, Filter::tr("After"));
    tabs->setCurrentIndex(options->currentTab);
    QObject::connect(tabs, &QTabWidget::currentChanged, options, [options](int index) { options->currentTab = index; });
    ui->setImageWidget(tabs, ui->TRANSFER_OWNERSHIP);
  }

 private:
  std::shared_ptr<Filter> m_filter;
  PageId m_page;
  QImage m_before;
  ImageTransformation m_xform;
  QPolygonF m_content;
  QImage m_after;
  bool m_batch;
  QString m_message;
  bool m_failed;
  QImage m_beforePreview;
  QImage m_afterPreview;
};

Task::Task(std::shared_ptr<Filter> filter, const PageId& page, std::shared_ptr<page_number::Task> next, bool batch)
    : m_filter(std::move(filter)), m_page(page), m_next(std::move(next)), m_batch(batch) {}

FilterResultPtr Task::process(const TaskStatus& status, const FilterData& data, const QPolygonF& sourceContent) {
  status.throwIfCancelled();
  Filter::Params params = m_filter->params(m_page);
  QImage after;
  QString message;
  bool failed = false;
  if (params.mode != Filter::Mode::Off && hasContent(data.xform(), sourceContent)) {
    const QByteArray key = detectionKey(m_page, data.xform(), sourceContent, params.depth);
    const bool redetect = params.mode == Filter::Mode::Auto && params.autoKey != key;
    bool updateDetectedModel = redetect;
    if (redetect) {
      params.model = detect(data.grayImageBlackOnWhite().toQImage(), data.xform(), sourceContent, params.depth, status);
      params.autoKey = key;
    }
    std::shared_ptr<const PageWarp> warp;
    if (params.model.isValid()) {
      try {
        warp = std::make_shared<PageWarp>(data.xform(), sourceContent, params.model, params.depth);
      } catch (const std::invalid_argument& error) {
        message = Filter::tr("The dewarp surface is invalid. Adjust the guides or turn dewarp off.");
        qWarning() << message << error.what();
        failed = true;
      } catch (const std::runtime_error& error) {
        message = Filter::tr("The dewarp surface could not be calculated. Adjust the guides or turn dewarp off.");
        qWarning() << message << error.what();
        failed = true;
      }
      if (failed && params.mode == Filter::Mode::Auto) {
        message = Filter::tr(
            "Auto rejected an unstable surface. The original geometry is used; adjust the guides manually.");
        params.model = {};
        failed = false;
        updateDetectedModel = true;
      }
    } else if (params.mode == Filter::Mode::Auto) {
      message = Filter::tr("Auto could not safely straighten this page. The original geometry is used.");
      if (redetect) {
        qInfo() << message << core::toQString(m_page.imageId().filePath()) << m_page.subPage();
      }
    } else {
      message = Filter::tr("Drag the guides in the Before tab to apply a correction.");
    }
    status.throwIfCancelled();
    if (updateDetectedModel) {
      m_filter->setParams(m_page, params);
    }
    if (warp) {
      after = warp->render(data.origImage(), warp->xform().origRect().size().toSize(), &status);
      if (m_next) {
        return m_next->process(status, FilterData(data, after, warp), warp->content(), &data);
      }
    } else if (failed && m_next) {
      throw std::runtime_error(message.toStdString());
    }
  } else if (params.mode != Filter::Mode::Off) {
    message = Filter::tr("No content selected. Dewarp is not applied.");
  }
  if (m_next) {
    return m_next->process(status, data, sourceContent);
  }
  return std::make_shared<Result>(m_filter, m_page, data, sourceContent, std::move(after), m_batch, message, failed);
}

CacheDrivenTask::CacheDrivenTask(std::shared_ptr<Filter> filter, std::shared_ptr<output::CacheDrivenTask> next)
    : m_filter(std::move(filter)), m_next(std::move(next)) {}

void CacheDrivenTask::process(const PageInfo& page,
                              AbstractFilterDataCollector* collector,
                              const ImageTransformation& input,
                              const QPolygonF& sourceContent) {
  auto* thumbnails = dynamic_cast<ThumbnailCollector*>(collector);
  const Filter::Params params = m_filter->params(page.id());
  if (params.mode == Filter::Mode::Off || !hasContent(input, sourceContent)) {
    recordFilterStatus(collector, FilterStatusCollector::Stage::Dewarp, page.id(), FilterStatusCollector::Level::Ready);
    if (m_next) {
      m_next->process(page, collector, input, sourceContent);
    } else if (thumbnails) {
      thumbnails->processThumbnail(std::make_unique<ThumbnailBase>(
          thumbnails->thumbnailCache(), thumbnails->maxLogicalThumbSize(), page.imageId(), input));
    }
    return;
  }

  if (params.mode != Filter::Mode::Off) {
    const QByteArray currentKey = detectionKey(page.id(), input, sourceContent, params.depth);
    const bool pending = params.mode == Filter::Mode::Auto && params.autoKey != currentKey;
    const bool manualStale = params.mode == Filter::Mode::Manual && params.manualKey != currentKey;
    const bool manualMissingModel = params.mode == Filter::Mode::Manual && !params.model.isValid();
    const bool autoDetectionFailed = params.mode == Filter::Mode::Auto && !pending && !params.model.isValid();
    const bool needsReview = pending || manualStale || manualMissingModel || autoDetectionFailed;
    recordFilterStatus(
        collector, FilterStatusCollector::Stage::Dewarp, page.id(),
        needsReview ? FilterStatusCollector::Level::Attention : FilterStatusCollector::Level::Ready,
        needsReview ? filterStatusText("Dewarp is stale or automatic detection found no usable curve.") : QString(),
        pending);
    if (!pending && params.model.isValid()) {
      try {
        auto warp = std::make_shared<PageWarp>(input, sourceContent, params.model, params.depth);
        if (m_next) {
          m_next->process(page, collector, input, sourceContent, warp.get());
        } else if (thumbnails) {
          thumbnails->processThumbnail(std::make_unique<WarpedThumbnail>(*thumbnails, page, std::move(warp)));
        }
        return;
      } catch (const std::invalid_argument& error) {
        qWarning() << "Invalid cached dewarp surface:" << error.what();
        recordFilterStatus(collector, FilterStatusCollector::Stage::Dewarp, page.id(),
                           params.mode == Filter::Mode::Auto || manualStale ? FilterStatusCollector::Level::Attention
                                                                            : FilterStatusCollector::Level::Error,
                           filterStatusText("The saved dewarp surface cannot be applied."), true);
      } catch (const std::runtime_error& error) {
        qWarning() << "Could not calculate cached dewarp surface:" << error.what();
        recordFilterStatus(collector, FilterStatusCollector::Stage::Dewarp, page.id(),
                           params.mode == Filter::Mode::Auto || manualStale ? FilterStatusCollector::Level::Attention
                                                                            : FilterStatusCollector::Level::Error,
                           filterStatusText("The saved dewarp surface cannot be applied."), true);
      }
    }
    if (pending || params.model.isValid()) {
      if (thumbnails) {
        thumbnails->processThumbnail(std::make_unique<IncompleteThumbnail>(
            thumbnails->thumbnailCache(), thumbnails->maxLogicalThumbSize(), page.imageId(), input));
      }
      return;
    }
  }
  if (m_next) {
    m_next->process(page, collector, input, sourceContent);
  } else if (thumbnails) {
    thumbnails->processThumbnail(std::make_unique<ThumbnailBase>(
        thumbnails->thumbnailCache(), thumbnails->maxLogicalThumbSize(), page.imageId(), input));
  }
}
}  // namespace dewarp
