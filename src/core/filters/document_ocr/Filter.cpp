// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Filter.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QMetaObject>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QSaveFile>
#include <stdexcept>
#include <utility>

#include "AbstractRelinker.h"
#include "ApplicationSettings.h"
#include "Dpi.h"
#include "Dpm.h"
#include "Editor.h"
#include "Engine.h"
#include "FilterData.h"
#include "FilterOptionsWidget.h"
#include "FilterUiInterface.h"
#include "ImageAllocationLimit.h"
#include "OcrStore.h"
#include "OptionsWidget.h"
#include "PathUtils.h"
#include "ProjectReader.h"
#include "ProjectWriter.h"
#include "RelinkablePath.h"
#include "TaskStatus.h"
#include "TiffReader.h"

namespace document_ocr {
namespace {
QImage pageRaster(const FilterData& data) {
  const auto& originalDpi = data.xform().origDpi();
  const int resolution = std::max(originalDpi.horizontal(), originalDpi.vertical());
  if (resolution <= 0) {
    throw std::runtime_error("Document OCR requires a valid source DPI.");
  }
  const Dpm dpm(Dpi(resolution, resolution));
  if (data.pageWarp()) {
    QImage image = data.origImage();
    image.setDotsPerMeterX(dpm.horizontal());
    image.setDotsPerMeterY(dpm.vertical());
    return image;
  }
  auto xform = data.xform();
  const Dpi dpi(resolution, resolution);
  xform.postScaleToDpi(dpi);
  const QRect frame = xform.resultingRect().toAlignedRect();
  const QReadLocker allocationLock(&ImageAllocationLimit::readWriteLock());
  if (frame.isEmpty() || ImageAllocationLimit::exceeds(frame.size(), 32, nullptr)) {
    throw std::runtime_error("The OCR page is empty or exceeds the image allocation limit.");
  }
  QImage image(frame.size(), QImage::Format_RGB32);
  if (image.isNull()) {
    throw std::bad_alloc();
  }
  image.fill(Qt::white);
  QPainter painter(&image);
  painter.translate(-frame.topLeft());
  QPainterPath clip;
  clip.addPolygon(xform.resultingPreCropArea());
  painter.setClipPath(clip);
  painter.setWorldTransform(xform.transform(), true);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  painter.drawImage(QPointF(), data.origImage());
  painter.end();
  image.setDotsPerMeterX(Dpm(dpi).horizontal());
  image.setDotsPerMeterY(Dpm(dpi).vertical());
  return image;
}

QByteArray rasterKey(const QImage& image, const TaskStatus& status) {
  QCryptographicHash hash(QCryptographicHash::Sha256);
  for (const int value : {image.width(), image.height(), image.dotsPerMeterX(), image.dotsPerMeterY()}) {
    hash.addData(QByteArray::number(value) + ':');
  }
  // Use visible pixels rather than a path or a transient Qt cacheKey; the same
  // reopened or relinked scan must match, even for an indexed source image.
  const QImage rgb = image.convertToFormat(QImage::Format_RGB32);
  if (rgb.isNull()) {
    throw std::bad_alloc();
  }
  for (int y = 0; y < rgb.height(); ++y) {
    status.throwIfCancelled();
    hash.addData(QByteArrayView(reinterpret_cast<const char*>(rgb.constScanLine(y)), qsizetype(rgb.width()) * 4));
  }
  return hash.result().toHex();
}

bool savePng(const QString& path, const QImage& image, QString& error, const TaskStatus& status) {
  status.throwIfCancelled();
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly)) {
    error = file.errorString();
    return false;
  }
  QImageWriter writer(&file, "png");
  if (!writer.write(image)) {
    file.cancelWriting();
    error = writer.errorString();
    return false;
  }
  if (status.isCancelled()) {
    file.cancelWriting();
    error = "OCR input export cancelled.";
    return false;
  }
  if (!file.commit()) {
    error = file.errorString();
    return false;
  }
  return true;
}

QString formatDuration(const qint64 milliseconds) {
  if (milliseconds < 1000) {
    return Filter::tr("%1 ms").arg(milliseconds);
  }
  return Filter::tr("%1 s").arg(double(milliseconds) / 1000.0, 0, 'f', 1);
}

QString statisticsSummary(const RecognitionStatistics& statistics) {
  QStringList lines;
  if (statistics.otsuAttempted) {
    lines.append(Filter::tr("Tesseract: %1 word boxes (%2)")
                     .arg(statistics.otsuBoxes)
                     .arg(formatDuration(statistics.otsuMilliseconds)));
  }
  if (statistics.otsuAttempted) {
    lines.append(Filter::tr("Total OCR time: %1").arg(formatDuration(statistics.totalMilliseconds)));
  }
  return lines.join(QLatin1Char('\n'));
}

QString progressMessage(const RecognitionStage stage,
                        const int completed,
                        const int,
                        const RecognitionStatistics& statistics) {
  switch (stage) {
    case RecognitionStage::Otsu:
      return completed == 0 ? Filter::tr("Tesseract is recognizing the page…")
                            : Filter::tr("Tesseract recognized %1 word boxes (%2).")
                                  .arg(statistics.otsuBoxes)
                                  .arg(formatDuration(statistics.otsuMilliseconds));
    case RecognitionStage::Complete:
      return statisticsSummary(statistics);
  }
  return {};
}

bool hasCurrentModelResult(const Page& page, const QString& model, const QByteArray& geometryKey) {
  const auto result = page.modelResults.find(model);
  if (result != page.modelResults.end()) {
    return !result->second.paragraphs.isEmpty() && result->second.geometryKey == geometryKey;
  }
  const auto current = page.modelResults.find(page.model);
  if (model == QStringLiteral("tesseract") && page.model.startsWith(model) && current != page.modelResults.end()) {
    return !current->second.paragraphs.isEmpty() && current->second.geometryKey == geometryKey;
  }
  return model == QStringLiteral("tesseract") && page.model.startsWith(model) && !page.paragraphs.isEmpty()
         && page.geometryKey == geometryKey;
}

}  // namespace

QByteArray Filter::outputRasterFileSignature(const QString& path) {
  QFileInfo fileInfo(path);
  fileInfo.refresh();
  const QDateTime modified = fileInfo.lastModified();
  if (!fileInfo.isFile() || !modified.isValid() || fileInfo.size() < 0) {
    return {};
  }
  return QByteArray::number(fileInfo.size()) + ':' + QByteArray::number(modified.toMSecsSinceEpoch());
}

Filter::Filter() : m_options(new OptionsWidget) {
  QObject::connect(m_options.get(), &OptionsWidget::projectLanguagesRequested, m_options.get(), [this] {
    if (m_editor) {
      m_editor->editProjectLanguages();
    }
  });
  QObject::connect(m_options.get(), &OptionsWidget::pageRecognitionRequested, m_options.get(), [this] {
    if (m_editor) {
      m_editor->recognizePageFromOptions();
    }
  });
  QObject::connect(m_options.get(), &OptionsWidget::doctrRecognitionRequested, m_options.get(), [this] {
    if (m_editor) {
      m_editor->recognizeDoctrFromOptions();
    }
  });
  QObject::connect(m_options.get(), &OptionsWidget::peroRecognitionRequested, m_options.get(), [this] {
    if (m_editor) {
      m_editor->recognizePeroFromOptions();
    }
  });
  QObject::connect(m_options.get(), &OptionsWidget::paragraphLanguagesRequested, m_options.get(), [this] {
    if (m_editor) {
      m_editor->editSelectedParagraphLanguages();
    }
  });
  QObject::connect(m_options.get(), &OptionsWidget::paragraphRecognitionRequested, m_options.get(), [this] {
    if (m_editor) {
      m_editor->recognizeSelectedParagraph();
    }
  });
  QObject::connect(m_options.get(), &OptionsWidget::confirmationChanged, m_options.get(), [this](const bool confirmed) {
    if (m_editor) {
      m_editor->setPageConfirmed(confirmed);
    }
  });
}
Filter::~Filter() = default;

void Filter::performRelinking(const AbstractRelinker& relinker) {
  m_outputRasterFileSignatures.clear();
  std::map<PageId, Page> pages;
  for (auto& [id, page] : m_pages) {
    PageId newId(id);
    newId.imageId().setFilePath(
        relinker.substitutionPathFor(RelinkablePath(id.imageId().filePath(), RelinkablePath::File)));
    pages.emplace(newId, std::move(page));
  }
  m_pages.swap(pages);
  m_request.reset();
}

void Filter::preUpdateUI(FilterUiInterface* ui, const PageInfo& page) {
  if (m_interactiveRecognition && (!m_request || m_request->id != page.id())) {
    finishInteractiveRecognition();
  }
  QObject::disconnect(m_pageContextConnection);
  QObject::disconnect(m_selectionConnection);
  m_pageContextConnection = {};
  m_selectionConnection = {};
  for (const QMetaObject::Connection& connection : m_editorPageConnections) {
    QObject::disconnect(connection);
  }
  m_editorPageConnections.clear();
  m_options->clearPageContext();
  ui->setOptionsWidget(m_options.get(), ui->KEEP_OWNERSHIP);
}

void Filter::finishInteractiveRecognition() {
  if (!m_interactiveRecognition) {
    return;
  }
  m_interactiveRecognition->store(false, std::memory_order_relaxed);
  m_interactiveRecognition.reset();
  m_request.reset();
  m_options->setRecognitionActive(false);
  m_options->setRecognitionCancelable(false);
}

QDomElement Filter::saveSettings(const ProjectWriter& writer, QDomDocument& doc) const {
  auto filter = doc.createElement("document-ocr");
  filter.setAttribute("languages", m_languages);
  filter.setAttribute("storage", "sqlite");
  writer.enumPages([&](const PageId& id, int numericId) {
    const auto it = m_pages.find(id);
    if (it != m_pages.end()) {
      auto element = doc.createElement("page");
      element.setAttribute("id", numericId);
      element.setAttribute("revision", it->second.revision);
      filter.appendChild(element);
    }
  });
  return filter;
}

bool Filter::saveAuxiliaryData(const ProjectWriter& writer,
                               const std::filesystem::path& projectFilePath,
                               QString* errorMessage) const {
  if (m_ocrStoreUnavailable) {
    if (errorMessage) {
      *errorMessage = tr("OCR sidecar data failed to load; restore the sidecar before saving this project.");
    }
    return false;
  }
  std::vector<StoreEntry> pages;
  writer.enumPages([&](const PageId& id, int) {
    const auto it = m_pages.find(id);
    if (it != m_pages.end()) {
      pages.push_back({pageStorageKey(id, projectFilePath), it->second});
    }
  });
  return saveSidecar(projectFilePath, pages, errorMessage);
}

void Filter::loadSettings(const ProjectReader& reader, const QDomElement& filters) {
  m_pages.clear();
  m_outputRasterFileSignatures.clear();
  m_request.reset();
  m_ocrStoreUnavailable = false;
  const auto filter = filters.firstChildElement("document-ocr");
  if (filter.isNull()) {
    return;
  }
  m_languages = filter.attribute("languages", "ces");
  if (filter.attribute("storage") == "sqlite") {
    std::vector<std::pair<PageId, Page>> pages;
    QString loadError;
    for (auto el = filter.firstChildElement("page"); !el.isNull(); el = el.nextSiblingElement("page")) {
      bool idOk = false;
      bool revisionOk = false;
      const int numericId = el.attribute("id").toInt(&idOk);
      const qint64 revision = el.attribute("revision").toLongLong(&revisionOk);
      const PageId id = idOk ? reader.pageId(numericId) : PageId();
      if (!idOk || !revisionOk || revision < 0 || id.isNull()) {
        loadError = tr("The project contains an invalid OCR sidecar reference.");
        break;
      }
      auto page = loadSidecarPage(reader.projectFilePath(), pageStorageKey(id, reader.projectFilePath()), revision,
                                  &loadError);
      if (!page) {
        break;
      }
      const bool wasStale = page->stale;
      updateOcrStaleness(*page, page->geometryKey);
      if (page->stale != wasStale) {
        ++page->revision;
      }
      if (page->confirmed && !hasCurrentOutputText(*page)) {
        page->confirmed = false;
        ++page->revision;
      }
      pages.emplace_back(id, std::move(*page));
    }
    if (!loadError.isEmpty()) {
      m_ocrStoreUnavailable = true;
      reader.reportLoadError(
          tr("Document OCR data could not be loaded. Saving is blocked to prevent data loss.\n%1").arg(loadError));
      return;
    }
    for (auto& [id, page] : pages) {
      m_pages.emplace(std::move(id), std::move(page));
    }
    return;
  }
  if (reader.getVersion().toInt() >= 6) {
    m_ocrStoreUnavailable = true;
    reader.reportLoadError(tr("This project requires an OCR SQLite sidecar, but its storage reference is missing."));
    return;
  }
  for (auto el = filter.firstChildElement("page"); !el.isNull(); el = el.nextSiblingElement("page")) {
    bool ok;
    const int numericId = el.attribute("id").toInt(&ok);
    auto page = fromXml(el);
    const auto id = ok ? reader.pageId(numericId) : PageId();
    if (id.isNull() || !page) {
      qWarning() << "Invalid document OCR entry for page" << el.attribute("id");
      continue;
    }
    const bool wasStale = page->stale;
    updateOcrStaleness(*page, page->geometryKey);
    if (page->stale != wasStale) {
      ++page->revision;
    }
    if (page->confirmed && !hasCurrentOutputText(*page)) {
      qWarning() << "Clearing Document OCR confirmation without OCR text for page" << el.attribute("id");
      page->confirmed = false;
      ++page->revision;
    }
    m_pages.emplace(id, std::move(*page));
  }
}

std::shared_ptr<Task> Filter::createTask(const PageId& id,
                                         const bool batch,
                                         const std::optional<OutputModel> forcedModel,
                                         QString outputRasterPath,
                                         QString rasterExportPath,
                                         const bool skipExistingResults,
                                         const bool forceChandra,
                                         QStringList chandraMergePages,
                                         const bool chandraFullProject) {
  auto task = std::make_shared<Task>();
  task->m_filter = std::static_pointer_cast<Filter>(shared_from_this());
  task->m_id = id;
  task->m_outputRasterPath = std::move(outputRasterPath);
  task->m_rasterExportPath = std::move(rasterExportPath);
  task->m_batch = batch;
  task->m_forcedModel = forcedModel;
  task->m_skipExistingResults = skipExistingResults;
  task->m_forceChandra = forceChandra;
  task->m_chandraMergePages = std::move(chandraMergePages);
  task->m_chandraFullProject = chandraFullProject;
  task->m_forceLanguages = m_languages;
  if (!batch || forcedModel || forceChandra) {
    if (const auto it = m_pages.find(id); it != m_pages.end()) {
      task->m_page = it->second;
    }
    if (m_request && m_request->id == id) {
      task->m_request = std::exchange(m_request, std::nullopt);
    }
  }
  return task;
}

ThumbnailStatus Filter::thumbnailStatus(const PageId& id) const {
  const auto it = m_pages.find(id);
  if (it == m_pages.end()) {
    ThumbnailStatus status;
    status.tesseractSelectedForOutput = true;
    return status;
  }
  return thumbnailStatus(it->second);
}

ThumbnailStatus Filter::thumbnailStatus(const Page& page) {
  ThumbnailStatus status;
  status.confirmed = page.confirmed;
  status.tesseract = page.modelResults.find(QStringLiteral("tesseract")) != page.modelResults.end()
                     || (page.model == QStringLiteral("tesseract") && !page.paragraphs.isEmpty());
  status.doctr = page.modelResults.find(QStringLiteral("doctr")) != page.modelResults.end();
  status.pero = page.modelResults.find(QStringLiteral("pero")) != page.modelResults.end();
  status.chandra = page.modelResults.find(QStringLiteral("chandra")) != page.modelResults.end();
  status.otherOcr = hasOcrResult(page) && !status.tesseract && !status.doctr && !status.pero && !status.chandra;
  const OutputModel outputModel = outputModelForPage(page);
  status.tesseractSelectedForOutput = outputModel == OutputModel::Tesseract;
  status.doctrSelectedForOutput = outputModel == OutputModel::DocTR;
  status.peroSelectedForOutput = outputModel == OutputModel::Pero;
  const auto reviewStatus = comparisonReviewStatus(page);
  status.ocrComparisonNeeded = reviewStatus == ComparisonReviewStatus::NotCompared;
  if (reviewStatus == ComparisonReviewStatus::Pending || reviewStatus == ComparisonReviewStatus::Complete) {
    status.pendingOcrDifferences = page.comparisonReview->pendingDifferences;
  }
  return status;
}

std::optional<Page> Filter::pageData(const PageId& id) const {
  const auto it = m_pages.find(id);
  return it == m_pages.end() ? std::nullopt : std::optional<Page>(it->second);
}

bool Filter::pageConfirmed(const PageId& id) const {
  const auto it = m_pages.find(id);
  return it != m_pages.end() && it->second.confirmed;
}

Filter::ConfirmationUpdate Filter::setConfirmedPages(const std::set<PageId>& ids, const bool confirmed) {
  ConfirmationUpdate update;
  for (const PageId& id : ids) {
    if (id.isNull()) {
      continue;
    }
    auto it = m_pages.find(id);
    if (confirmed && (it == m_pages.end() || !hasCurrentOutputText(it->second))) {
      ++update.skippedWithoutCurrentOcr;
      continue;
    }
    if (it == m_pages.end()) {
      continue;
    }
    Page& page = it->second;
    if (page.confirmed != confirmed) {
      page.confirmed = confirmed;
      ++page.revision;
      update.changed = true;
    }
  }
  if (update.changed) {
    emit m_options->projectSettingsChanged();
    emit m_options->invalidateAllThumbnails();
  }
  return update;
}

Filter::OutputModelUpdate Filter::setOutputModelPages(const std::set<PageId>& ids, const OutputModel model) {
  OutputModelUpdate update;
  for (const PageId& id : ids) {
    if (id.isNull()) {
      continue;
    }
    const auto it = m_pages.find(id);
    if (it == m_pages.end()) {
      continue;
    }
    Page& page = it->second;
    if (page.confirmed) {
      ++update.skippedConfirmed;
      continue;
    }
    if (page.outputModel != model) {
      if (outputModelForPage(page) != model) {
        page.comparisonReview.reset();
      }
      page.outputModel = model;
      ++page.revision;
      updateOcrStaleness(page, page.geometryKey);
      update.changed = true;
    }
    if (!hasCurrentOutputText(page)) {
      ++update.pagesWithoutSelectedResult;
    }
  }
  if (update.changed) {
    emit m_options->projectSettingsChanged();
    emit m_options->invalidateAllThumbnails();
  }
  return update;
}

class Task::Result final : public FilterResult {
 public:
  Result(std::shared_ptr<Filter> owner, PageId id, const bool backgroundRecognition)
      : owner(std::move(owner)), id(std::move(id)), backgroundRecognition(backgroundRecognition) {}
  std::shared_ptr<AbstractFilter> filter() override { return owner; }

  QString failureDescription() const override { return failed ? message : QString(); }
  QString skippedDescription() const override { return skipped ? message : QString(); }
  QString completionDescription() const override { return !failed && !skipped ? message : QString(); }

  void updateUI(FilterUiInterface* ui) override {
    if (rasterExport) {
      return;
    }
    if (!sourceFileSignature.isEmpty() && !outputRasterFileSignature.isEmpty()) {
      owner->m_outputRasterFileSignatures[id] = {sourceFileSignature, outputRasterFileSignature};
    }
    if (!backgroundRecognition) {
      owner->m_options->clearProgress();
    }
    if (!backgroundRecognition && !image.isNull() && page.comparisonReview
        && page.comparisonReview->geometryKey != key) {
      page.comparisonReview.reset();
      changed = true;
    }
    Page pageForDisplay = page;
    if (!backgroundRecognition && !image.isNull()) {
      pageForDisplay.outputModel = outputModelForPage(page);
      updateOcrStaleness(pageForDisplay, key);
      page.stale = pageForDisplay.stale;
    }
    if (changed) {
      const auto current = owner->m_pages.find(id);
      if (backgroundRecognition && current != owner->m_pages.end() && current->second.confirmed) {
        if (chandraRecognition) {
          failed = true;
          message = Filter::tr("The OCR page was confirmed during Chandra recognition. Its results were not applied.");
        }
        return;
      }
      if (chandraRecognition && current != owner->m_pages.end() && current->second.revision != page.revision) {
        failed = true;
        message = Filter::tr("The OCR page changed during Chandra recognition. Run it again.");
        return;
      }
      owner->m_pages[id] = page;
      ++owner->m_pages[id].revision;
      emit owner->m_options->projectSettingsChanged();
      emit owner->m_options->invalidateAllThumbnails();
    }
    if (backgroundRecognition || image.isNull()) {
      if (backgroundRecognition && chandraRecognition && changed && owner->m_editor) {
        owner->m_editor->refreshChandraPage(id, owner->m_pages.at(id), key);
      }
      return;
    }
    const bool newEditor = owner->m_editor.isNull();
    Editor* editor = owner->m_editor.data();
    if (newEditor) {
      editor = new Editor;
      owner->m_editor = editor;
    }
    for (const QMetaObject::Connection& connection : owner->m_editorPageConnections) {
      QObject::disconnect(connection);
    }
    owner->m_editorPageConnections.clear();
    QObject::disconnect(owner->m_pageContextConnection);
    QObject::disconnect(owner->m_selectionConnection);
    owner->m_pageContextConnection = QObject::connect(editor, &Editor::pageControlsChanged, owner->m_options.get(),
                                                      &OptionsWidget::setPageContext);
    owner->m_selectionConnection = QObject::connect(editor, &Editor::selectionChanged, owner->m_options.get(),
                                                    &OptionsWidget::setSelectedParagraph);
    editor->display(image, pageForDisplay, key, owner->m_languages, languages, message, chandraMarkdownPath, id);
    editor->setEnabled(!owner->m_options->recognitionActive());
    const auto request
        = [filter = owner, id = id, key = key, editor](int index, const QString& langs, const OutputModel model) {
            editor->setEnabled(false);
            const QString modelName = outputModelName(model);
            filter->m_options->setProgress(Filter::tr("%1 is recognizing the page…").arg(modelName));

            const auto progressActive = std::make_shared<std::atomic_bool>(true);
            filter->m_interactiveRecognition = progressActive;
            filter->m_options->setRecognitionActive(true);
            filter->m_options->setRecognitionCancelable(true, modelName);
            const QPointer<OptionsWidget> options(filter->m_options.get());
            RecognitionProgressCallback progress
                = [progressActive, options](const RecognitionStage stage, const int completed, const int total,
                                            const RecognitionStatistics& statistics) {
                    QMetaObject::invokeMethod(
                        QCoreApplication::instance(),
                        [progressActive, options, stage, completed, total, statistics] {
                          if (!progressActive->load(std::memory_order_relaxed) || !options) {
                            return;
                          }
                          options->setProgress(progressMessage(stage, completed, total, statistics), completed,
                                               total > 0 ? total : -1);
                        },
                        Qt::QueuedConnection);
                  };
            filter->m_request = Filter::Request{id, index, langs, key, std::move(progress), progressActive, model};
            emit filter->m_options->reloadRequested();
          };
    owner->m_editorPageConnections.push_back(
        QObject::connect(editor, &Editor::recognizePage, editor,
                         [request](const QString& langs) { request(-1, langs, OutputModel::Tesseract); }));
    owner->m_editorPageConnections.push_back(
        QObject::connect(editor, &Editor::recognizeDoctr, editor, [request] { request(-1, {}, OutputModel::DocTR); }));
    owner->m_editorPageConnections.push_back(
        QObject::connect(editor, &Editor::recognizePero, editor, [request] { request(-1, {}, OutputModel::Pero); }));
    owner->m_editorPageConnections.push_back(QObject::connect(
        editor, &Editor::recognizeParagraph, editor,
        [request](const int index, const QString& langs) { request(index, langs, OutputModel::Tesseract); }));
    owner->m_editorPageConnections.push_back(
        QObject::connect(editor, &Editor::recognizeDoctrParagraph, editor,
                         [request](const int index) { request(index, {}, OutputModel::DocTR); }));
    owner->m_editorPageConnections.push_back(
        QObject::connect(editor, &Editor::projectLanguagesChanged, editor, [filter = owner](const QString& langs) {
          filter->m_languages = langs;
          emit filter->m_options->projectSettingsChanged();
        }));
    owner->m_editorPageConnections.push_back(
        QObject::connect(editor, &Editor::edited, editor, [filter = owner, id = id](const Page& page) {
          auto& storedPage = filter->m_pages[id];
          const qint64 revision = storedPage.revision;
          storedPage = page;
          storedPage.revision = revision + 1;
          emit filter->m_options->projectSettingsChanged();
          emit filter->m_options->invalidateAllThumbnails();
        }));
    owner->m_editorPageConnections.push_back(
        QObject::connect(editor, &Editor::comparisonReviewChanged, editor,
                         [filter = owner, id = id](const std::optional<ComparisonReview>& review) {
                           const auto current = filter->m_pages.find(id);
                           if (current != filter->m_pages.end() && !(current->second.comparisonReview == review)) {
                             current->second.comparisonReview = review;
                             ++current->second.revision;
                             emit filter->m_options->projectSettingsChanged();
                             emit filter->m_options->invalidateThumbnail(id);
                           }
                         }));
    ui->setOptionsWidget(owner->m_options.get(), ui->KEEP_OWNERSHIP);
    ui->setImageWidget(editor, newEditor ? ui->TRANSFER_OWNERSHIP : ui->KEEP_OWNERSHIP, nullptr, !newEditor);
  }
  std::shared_ptr<Filter> owner;
  PageId id;
  Page page;
  QImage image;
  QByteArray key;
  QStringList languages;
  QString message;
  bool changed = false;
  bool failed = false;
  bool skipped = false;
  bool backgroundRecognition = false;
  bool rasterExport = false;
  bool chandraRecognition = false;
  QByteArray sourceFileSignature;
  QByteArray outputRasterFileSignature;
  QString chandraMarkdownPath;
};

FilterResultPtr Filter::cachedSkipResult(const PageId& id,
                                         const QString& model,
                                         const QString& sourceFilePath,
                                         const QString& outputRasterPath) {
  const auto page = m_pages.find(id);
  const auto signatures = m_outputRasterFileSignatures.find(id);
  if (page == m_pages.end() || page->second.stale || signatures == m_outputRasterFileSignatures.end()
      || !hasCurrentModelResult(page->second, model, page->second.geometryKey)
      || signatures->second.first != outputRasterFileSignature(sourceFilePath)
      || signatures->second.second != outputRasterFileSignature(outputRasterPath)) {
    return {};
  }

  auto result = std::make_shared<Task::Result>(std::static_pointer_cast<Filter>(shared_from_this()), id, true);
  result->page = page->second;
  result->message = Filter::tr("Current %1 OCR already exists; page skipped.")
                        .arg(model == QStringLiteral("doctr") ? QStringLiteral("docTR") : QStringLiteral("Tesseract"));
  result->skipped = true;
  result->sourceFileSignature = signatures->second.first;
  result->outputRasterFileSignature = signatures->second.second;
  return result;
}

FilterResultPtr Task::process(const TaskStatus& status, const FilterData& data, const QPolygonF& content) {
  struct ProgressDeactivation {
    std::shared_ptr<std::atomic_bool> active;
    ~ProgressDeactivation() {
      if (active) {
        active->store(false, std::memory_order_relaxed);
      }
    }
  } progressDeactivation{m_request ? m_request->progressActive : nullptr};

  status.throwIfCancelled();
  const bool forcedRecognition = m_forcedModel.has_value() || m_forceChandra;
  const OutputModel model = m_forcedModel.value_or(m_request ? m_request->model : OutputModel::Tesseract);
  const QString modelId = m_forceChandra ? QStringLiteral("chandra") : outputModelId(model);
  auto result = std::make_shared<Result>(m_filter, m_id, forcedRecognition);
  result->chandraRecognition = m_forceChandra;
  if (!m_outputRasterPath.isEmpty()) {
    const QFileInfo outputRaster(m_outputRasterPath);
    const QString pageName = outputRaster.completeBaseName();
    result->chandraMarkdownPath
        = QDir(outputRaster.absolutePath()).filePath(QStringLiteral("chandra/%1/%1.md").arg(pageName));
  }
  result->rasterExport = !m_rasterExportPath.isEmpty();
  if (m_batch && !forcedRecognition && !result->rasterExport) {
    return result;
  }
  result->page = m_page;
  const bool fullPageAttempt = forcedRecognition || (m_request && m_request->paragraph < 0);
  const auto recordAttemptFailure = [&] {
    if (fullPageAttempt) {
      setModelAttemptStatus(result->page, modelId, OcrAttemptStatus::Failed);
      result->changed = true;
    }
  };
  const bool fullDocumentOcrAttempt = forcedRecognition || (m_request && m_request->paragraph < 0);
  const QString sourceFilePath = core::toQString(m_id.imageId().filePath());
  const QByteArray sourceFileSignatureBefore
      = fullDocumentOcrAttempt ? Filter::outputRasterFileSignature(sourceFilePath) : QByteArray();
  const QByteArray outputRasterFileSignatureBefore = fullDocumentOcrAttempt && !m_outputRasterPath.isEmpty()
                                                         ? Filter::outputRasterFileSignature(m_outputRasterPath)
                                                         : QByteArray();
  if (forcedRecognition && result->page.confirmed) {
    result->message = Filter::tr("Confirmed page skipped.");
    result->skipped = true;
    return result;
  }
  if (!m_outputRasterPath.isEmpty()) {
    QFile file(m_outputRasterPath);
    if (!file.open(QIODevice::ReadOnly)) {
      result->failed = true;
      result->message = file.errorString();
      recordAttemptFailure();
      return result;
    }
    result->image = TiffReader::readImage(file);
    if (result->image.isNull()) {
      result->failed = true;
      result->message = Filter::tr("Failed to read the processed Output TIFF for OCR.");
      recordAttemptFailure();
      return result;
    }
  } else {
    result->image = pageRaster(data);
  }
  if (result->image.isNull()) {
    result->failed = true;
    result->message = Filter::tr("Failed to read the processed Output image for OCR.");
    recordAttemptFailure();
    return result;
  }
  result->key = rasterKey(result->image, status);
  if (result->rasterExport) {
    QString error;
    if (!savePng(m_rasterExportPath, result->image, error, status)) {
      result->message = error;
      result->failed = true;
    }
    return result;
  }
  auto& page = result->page;
  updateOcrStaleness(page, result->key);
  const auto rememberCurrentRasterSignatures = [&](const QString& model) {
    if (sourceFileSignatureBefore.isEmpty() || outputRasterFileSignatureBefore.isEmpty()
        || sourceFileSignatureBefore != Filter::outputRasterFileSignature(sourceFilePath)
        || outputRasterFileSignatureBefore != Filter::outputRasterFileSignature(m_outputRasterPath)
        || !hasCurrentModelResult(page, model, result->key)) {
      return;
    }
    result->sourceFileSignature = sourceFileSignatureBefore;
    result->outputRasterFileSignature = outputRasterFileSignatureBefore;
  };
  const auto mergeChandraOutput = [&] {
    if (m_chandraMergePages.isEmpty()) {
      return;
    }
    QString mergeError;
    if (!mergeChandraPages(chandraClientPath(), m_outputRasterPath, m_chandraMergePages, m_chandraFullProject,
                           mergeError, status)) {
      result->message += Filter::tr(" Could not combine Chandra Markdown: %1").arg(mergeError);
      result->failed = true;
    } else {
      result->message += m_chandraFullProject ? Filter::tr(" Combined document.md was updated.")
                                              : Filter::tr(" Combined selection.md was updated.");
    }
  };
  if (m_skipExistingResults && m_forceChandra) {
    const auto existing = page.modelResults.find(QStringLiteral("chandra"));
    if (existing != page.modelResults.end() && existing->second.geometryKey == result->key) {
      if (sourceFileSignatureBefore.isEmpty() || outputRasterFileSignatureBefore.isEmpty()
          || sourceFileSignatureBefore != Filter::outputRasterFileSignature(sourceFilePath)
          || outputRasterFileSignatureBefore != Filter::outputRasterFileSignature(m_outputRasterPath)) {
        result->message = Filter::tr("The page changed while checking the saved Chandra result. Run it again.");
        result->failed = true;
        return result;
      }
      const QFileInfo markdownInfo(result->chandraMarkdownPath);
      QFile markdown(result->chandraMarkdownPath);
      if (markdownInfo.isSymLink() || !markdownInfo.isFile() || !markdown.open(QIODevice::ReadOnly)) {
        result->message
            = Filter::tr("The saved Chandra Markdown is unavailable: %1. Uncheck the skip option to retrieve it again.")
                  .arg(result->chandraMarkdownPath);
        result->failed = true;
        return result;
      }
      const QByteArray text = markdown.readAll();
      if (markdown.error() != QFileDevice::NoError || QString::fromUtf8(text) != existing->second.markdown) {
        result->message = Filter::tr(
                              "The saved Chandra Markdown is unreadable or differs from the project: %1. "
                              "It was not replaced.")
                              .arg(result->chandraMarkdownPath);
        result->failed = true;
        return result;
      }
      result->message
          = Filter::tr("Current Chandra OCR already exists; page skipped without contacting the remote host.");
      result->skipped = true;
      mergeChandraOutput();
      status.throwIfCancelled();
      return result;
    }
  }
  if (m_skipExistingResults && forcedRecognition && !m_forceChandra) {
    const QString modelId = outputModelId(model);
    if (hasCurrentModelResult(page, modelId, result->key)) {
      rememberCurrentRasterSignatures(modelId);
      result->message = Filter::tr("Current %1 OCR already exists; page skipped.").arg(outputModelName(model));
      result->skipped = true;
      return result;
    }
  }
  if (!page.rasterSize.isEmpty()) {
    const Dpi currentDpi(Dpm(result->image));
    const bool sizeChanged = page.rasterSize != result->image.size();
    const bool dpiChanged = page.rasterDpiX > 0 && page.rasterDpiY > 0
                            && (page.rasterDpiX != currentDpi.horizontal() || page.rasterDpiY != currentDpi.vertical());
    if (sizeChanged || dpiChanged) {
      const QString storedDpi = page.rasterDpiX > 0
                                    ? Filter::tr("%1 x %2 DPI").arg(page.rasterDpiX).arg(page.rasterDpiY)
                                    : Filter::tr("unknown DPI");
      const QString currentDpiText = Filter::tr("%1 x %2 DPI").arg(currentDpi.horizontal()).arg(currentDpi.vertical());
      result->message = Filter::tr(
                            "OCR resolution differs: OCR raster was %1, current Output raster is %2. Stored OCR boxes "
                            "are scaled for "
                            "preview, but rerun OCR before relying on them.")
                            .arg(storedDpi, currentDpiText);
    }
  }
  result->languages = installedLanguages(result->message);
  if (m_request && page.confirmed) {
    result->message = Filter::tr("Confirmed page is locked. Unconfirm it before running OCR.");
    result->skipped = model != OutputModel::Tesseract;
    return result;
  }
  if (m_request || forcedRecognition) {
    const int index = m_request ? m_request->paragraph : -1;
    const QString& languages = m_request ? m_request->languages : m_forceLanguages;
    if (m_request && result->key != m_request->geometry) {
      result->message = Filter::tr("The OCR input changed. Review the current page and try again.");
      recordAttemptFailure();
    } else if (m_forceChandra) {
      OcrModelResult recognized;
      QString cacheStatus;
      QString error;
      QElapsedTimer timer;
      timer.start();
      const ExternalToolSettings tools = ApplicationSettings::getInstance().getExternalToolSettings();
      if (!recognizeChandra(result->image, chandraClientPath(), tools.chandraHost, tools.chandraProject,
                            m_outputRasterPath, recognized, cacheStatus, error, status)) {
        result->message = error;
        result->failed = true;
        recordAttemptFailure();
      } else if ((!sourceFileSignatureBefore.isEmpty()
                  && sourceFileSignatureBefore != Filter::outputRasterFileSignature(sourceFilePath))
                 || (!outputRasterFileSignatureBefore.isEmpty()
                     && outputRasterFileSignatureBefore != Filter::outputRasterFileSignature(m_outputRasterPath))) {
        result->message = Filter::tr("The page changed during Chandra recognition. Run it again.");
        result->failed = true;
        recordAttemptFailure();
      } else {
        recognized.geometryKey = result->key;
        recognized.rasterSize = result->image.size();
        recognized.elapsedMilliseconds = timer.elapsed();
        const bool hasText = !recognized.markdown.trimmed().isEmpty();
        page.modelResults.insert_or_assign(modelId, std::move(recognized));
        page.comparisonReview.reset();
        if (page.geometryKey.isEmpty()) {
          const Dpi dpi(Dpm(result->image));
          page.geometryKey = result->key;
          page.rasterSize = result->image.size();
          page.rasterDpiX = dpi.horizontal();
          page.rasterDpiY = dpi.vertical();
        }
        setModelAttemptStatus(page, modelId, hasText ? OcrAttemptStatus::TextFound : OcrAttemptStatus::NoText);
        result->message = cacheStatus == QStringLiteral("hit") ? Filter::tr("Chandra result loaded from cache.")
                                                               : Filter::tr("Chandra recognition completed.");
        if (!hasText) {
          result->message += Filter::tr(" Chandra found no text.");
        }
        result->changed = true;
        mergeChandraOutput();
      }
    } else if (model == OutputModel::DocTR) {
      auto& results = page.modelResults;
      auto existing = results.find(outputModelId(model));
      if (index >= 0
          && (existing == results.end() || existing->second.geometryKey != result->key
              || index >= existing->second.paragraphs.size())) {
        result->message = Filter::tr("The selected docTR paragraph is no longer available. Review the current page.");
      } else {
        const QRect region = index < 0 ? result->image.rect()
                                       : existing->second.paragraphs[index].box.intersected(result->image.rect());
        if (region.isEmpty()) {
          result->message = Filter::tr("The selected docTR paragraph has no area on the current page.");
        } else {
          OcrModelResult recognized;
          QString error;
          QElapsedTimer timer;
          timer.start();
          const QString executable = ApplicationSettings::getInstance().getExternalToolSettings().doctrExecutable();
          if (!recognizeDoctr(result->image.copy(region), executable, recognized, error, status)) {
            result->message = error;
            result->failed = true;
            recordAttemptFailure();
          } else if (recognized.paragraphs.isEmpty()) {
            result->message = index < 0
                                  ? Filter::tr("docTR found no text. Existing results were kept.")
                                  : Filter::tr("docTR found no text in this paragraph. Existing results were kept.");
            result->skipped = forcedRecognition;
            if (fullPageAttempt) {
              setModelAttemptStatus(page, modelId, OcrAttemptStatus::NoText);
              result->changed = true;
            }
          } else {
            const Dpi dpi(Dpm(result->image));
            recognized.geometryKey = result->key;
            recognized.rasterSize = result->image.size();
            recognized.rasterDpiX = dpi.horizontal();
            recognized.rasterDpiY = dpi.vertical();
            recognized.elapsedMilliseconds = timer.elapsed();
            if (index < 0) {
              preserveCurrentModelResult(page);
              results.insert_or_assign(outputModelId(model), std::move(recognized));
              setModelAttemptStatus(page, modelId, OcrAttemptStatus::TextFound);
              page.geometryKey = result->key;
              page.rasterSize = result->image.size();
              page.rasterDpiX = dpi.horizontal();
              page.rasterDpiY = dpi.vertical();
            } else {
              const auto translateParagraph = [&region](Paragraph& paragraph) {
                paragraph.box.translate(region.topLeft());
                for (Line& line : paragraph.lines) {
                  line.box.translate(region.topLeft());
                  for (Word& word : line.words) {
                    word.box.translate(region.topLeft());
                  }
                }
              };
              for (Paragraph& paragraph : recognized.paragraphs) {
                translateParagraph(paragraph);
              }
              auto& paragraphs = existing->second.paragraphs;
              paragraphs.removeAt(index);
              for (int i = recognized.paragraphs.size() - 1; i >= 0; --i) {
                paragraphs.insert(index, std::move(recognized.paragraphs[i]));
              }
              for (int i = 0; i < paragraphs.size(); ++i) {
                paragraphs[i].block = i;
              }
              existing->second.elapsedMilliseconds = recognized.elapsedMilliseconds;
              page.geometryKey = result->key;
              page.rasterSize = result->image.size();
            }
            updateOcrStaleness(page, result->key);
            page.comparisonReview.reset();
            result->message = index < 0 ? Filter::tr("docTR recognition completed.")
                                        : Filter::tr("Selected docTR paragraph updated.");
            result->changed = true;
          }
        }
      }
    } else if (model == OutputModel::Pero) {
      if (index >= 0) {
        result->message = Filter::tr("PERO currently supports full-page recognition only.");
      } else {
        OcrModelResult recognized;
        QString error;
        QElapsedTimer timer;
        timer.start();
        const ExternalToolSettings tools = ApplicationSettings::getInstance().getExternalToolSettings();
        if (!recognizePero(result->image, tools.peroExecutable(), tools.peroConfig, tools.peroDevice, recognized, error,
                           status)) {
          result->message = error;
          result->failed = true;
          recordAttemptFailure();
        } else if (recognized.paragraphs.isEmpty()) {
          result->message = Filter::tr("PERO found no text. Existing results were kept.");
          result->skipped = forcedRecognition;
          if (fullPageAttempt) {
            setModelAttemptStatus(page, modelId, OcrAttemptStatus::NoText);
            result->changed = true;
          }
        } else {
          const bool selectPeroByDefault = !page.outputModel && !hasCurrentOutputText(page);
          const Dpi dpi(Dpm(result->image));
          recognized.geometryKey = result->key;
          recognized.rasterSize = result->image.size();
          recognized.rasterDpiX = dpi.horizontal();
          recognized.rasterDpiY = dpi.vertical();
          recognized.elapsedMilliseconds = timer.elapsed();
          preserveCurrentModelResult(page);
          page.modelResults.insert_or_assign(outputModelId(model), std::move(recognized));
          page.comparisonReview.reset();
          setModelAttemptStatus(page, modelId, OcrAttemptStatus::TextFound);
          if (selectPeroByDefault) {
            page.outputModel = OutputModel::Pero;
          }
          page.geometryKey = result->key;
          page.rasterSize = result->image.size();
          page.rasterDpiX = dpi.horizontal();
          page.rasterDpiY = dpi.vertical();
          page.confirmed = false;
          updateOcrStaleness(page, result->key);
          result->message = Filter::tr("PERO recognition completed.");
          result->changed = true;
        }
      }
    } else if (index >= 0 && page.model != QStringLiteral("tesseract")) {
      result->message = Filter::tr("Run full-page Tesseract OCR before recognizing a paragraph from this model.");
    } else if (index >= 0 && (page.stale || index >= page.paragraphs.size())) {
      result->message = Filter::tr("The OCR input changed. Review the current page and try again.");
    } else {
      QList<Paragraph> recognized;
      RecognitionStatistics statistics;
      bool statisticsPersisted = false;
      QString recognitionError;
      const auto region = index < 0 ? result->image.rect() : page.paragraphs.at(index).box;
      const RecognitionProgressCallback progress = m_request ? m_request->progress : RecognitionProgressCallback{};
      if (recognize(result->image, region, languages, index >= 0, recognized, recognitionError, status, &statistics,
                    progress)) {
        result->message.clear();
        if (recognized.isEmpty()) {
          result->message = Filter::tr("No text was found. Existing text was kept.");
          if (index < 0) {
            setModelAttemptStatus(page, modelId, OcrAttemptStatus::NoText);
            if (!page.paragraphs.isEmpty()) {
              preserveCurrentModelResult(page);
            }
            const Dpi dpi(Dpm(result->image));
            page.geometryKey = result->key;
            page.rasterSize = result->image.size();
            page.rasterDpiX = dpi.horizontal();
            page.rasterDpiY = dpi.vertical();
            page.recognitionStatistics = statistics;
            page.hasRecognitionStatistics = true;
            statisticsPersisted = true;
            updateOcrStaleness(page, result->key);
            result->changed = true;
          }
        } else {
          const Dpi recognizedDpi(Dpm(result->image));
          page.rasterSize = result->image.size();
          page.rasterDpiX = recognizedDpi.horizontal();
          page.rasterDpiY = recognizedDpi.vertical();
          if (index < 0) {
            preserveCurrentModelResult(page);
            OcrModelResult original;
            original.model = QStringLiteral("tesseract");
            original.geometryKey = result->key;
            original.rasterSize = result->image.size();
            original.rasterDpiX = recognizedDpi.horizontal();
            original.rasterDpiY = recognizedDpi.vertical();
            original.elapsedMilliseconds = statistics.totalMilliseconds;
            original.paragraphs = recognized;
            page.modelResults.insert_or_assign(QStringLiteral("tesseract"), std::move(original));
            page.paragraphs = std::move(recognized);
            page.model = QStringLiteral("tesseract");
            page.recognitionStatistics = statistics;
            page.hasRecognitionStatistics = true;
            setModelAttemptStatus(page, modelId, OcrAttemptStatus::TextFound);
            statisticsPersisted = true;
          } else {
            auto& target = page.paragraphs[index];
            target.lines.clear();
            for (const auto& paragraph : recognized) {
              target.lines.append(paragraph.lines);
            }
            target.recognizedWith = m_request->languages;
            page.hasRecognitionStatistics = false;
          }
          page.geometryKey = result->key;
          page.confirmed = false;
          page.comparisonReview.reset();
          updateOcrStaleness(page, result->key);
          result->changed = true;
        }
      } else {
        result->message = recognitionError;
        result->failed = true;
        if (index < 0) {
          recordAttemptFailure();
        }
      }
      const QString summary = statisticsSummary(statistics);
      if (!summary.isEmpty() && !statisticsPersisted) {
        if (!result->message.isEmpty()) {
          result->message.append(QStringLiteral("\n\n"));
        }
        result->message.append(summary);
      }
    }
  }
  if (fullDocumentOcrAttempt) {
    rememberCurrentRasterSignatures(outputModelId(model));
  }
  status.throwIfCancelled();
  return result;
}

FilterResultPtr Task::processOutputRaster(const TaskStatus& status) {
  if (m_outputRasterPath.isEmpty()) {
    throw std::logic_error("Document OCR output-raster processing requires a raster path.");
  }
  return process(status, FilterData(QImage()), {});
}
}  // namespace document_ocr
