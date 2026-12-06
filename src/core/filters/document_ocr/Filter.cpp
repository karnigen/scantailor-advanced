// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Filter.h"

#include <QCryptographicHash>
#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QMetaObject>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QProgressBar>
#include <QVBoxLayout>
#include <stdexcept>
#include <utility>

#include "AbstractRelinker.h"
#include "Dpm.h"
#include "Editor.h"
#include "Engine.h"
#include "FilterData.h"
#include "FilterOptionsWidget.h"
#include "FilterUiInterface.h"
#include "ImageAllocationLimit.h"
#include "Pdf.h"
#include "ProjectReader.h"
#include "ProjectWriter.h"
#include "RelinkablePath.h"
#include "TaskStatus.h"
#include "filters/output/Task.h"

namespace document_ocr {
namespace {
QImage pageRaster(const FilterData& data) {
  if (data.pageWarp()) {
    return data.origImage();
  }
  auto xform = data.xform();
  const int resolution = std::max(xform.origDpi().horizontal(), xform.origDpi().vertical());
  if (resolution <= 0) {
    throw std::runtime_error("Document OCR requires a valid source DPI.");
  }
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

QString formatDuration(const qint64 milliseconds) {
  if (milliseconds < 1000) {
    return Filter::tr("%1 ms").arg(milliseconds);
  }
  return Filter::tr("%1 s").arg(double(milliseconds) / 1000.0, 0, 'f', 1);
}

QString statisticsSummary(const RecognitionStatistics& statistics) {
  QStringList lines;
  if (statistics.otsuAttempted) {
    lines.append(Filter::tr("Tesseract Otsu: %1 word boxes (%2)")
                     .arg(statistics.otsuBoxes)
                     .arg(formatDuration(statistics.otsuMilliseconds)));
  }
  if (statistics.adaptiveOtsuAttempted) {
    lines.append(Filter::tr("Tesseract Adaptive Otsu: %1 word boxes (%2)")
                     .arg(statistics.adaptiveOtsuBoxes)
                     .arg(formatDuration(statistics.adaptiveOtsuMilliseconds)));
  }
  if (statistics.otsuCompleted || statistics.adaptiveOtsuCompleted) {
    lines.append(Filter::tr("Distinct word boxes: %1").arg(statistics.candidateBoxes));
  }
  if (statistics.ovisAttempted) {
    lines.append(Filter::tr("OvisOCR3: %1 confirmed, %2 rejected, %3 corrected; %4 requests (%5)")
                     .arg(statistics.confirmedWords)
                     .arg(statistics.rejectedWords)
                     .arg(statistics.correctedWords)
                     .arg(statistics.ovisRequests)
                     .arg(formatDuration(statistics.ovisMilliseconds)));
  }
  if (statistics.otsuAttempted || statistics.adaptiveOtsuAttempted) {
    lines.append(Filter::tr("Total OCR time: %1").arg(formatDuration(statistics.totalMilliseconds)));
  }
  return lines.join(QLatin1Char('\n'));
}

QString progressMessage(const RecognitionStage stage,
                        const int completed,
                        const int total,
                        const RecognitionStatistics& statistics) {
  switch (stage) {
    case RecognitionStage::Otsu:
      return completed == 0 ? Filter::tr("Tesseract Otsu is detecting word boxes…")
                            : Filter::tr("Tesseract Otsu found %1 word boxes (%2).")
                                  .arg(statistics.otsuBoxes)
                                  .arg(formatDuration(statistics.otsuMilliseconds));
    case RecognitionStage::AdaptiveOtsu:
      return completed == 0 ? Filter::tr("Tesseract Adaptive Otsu is detecting word boxes…")
                            : Filter::tr("Tesseract Adaptive Otsu found %1 word boxes (%2).")
                                  .arg(statistics.adaptiveOtsuBoxes)
                                  .arg(formatDuration(statistics.adaptiveOtsuMilliseconds));
    case RecognitionStage::Ovis:
      return Filter::tr("OvisOCR3 is confirming word box %1 of %2…").arg(qMin(completed + 1, total)).arg(total);
    case RecognitionStage::Copilot:
      return completed == 0 ? Filter::tr("Sending the processed page to GPT-6 Luna…")
                            : Filter::tr("GPT-6 Luna returned its OCR result.");
    case RecognitionStage::Complete:
      return statisticsSummary(statistics);
  }
  return {};
}
}  // namespace

Filter::Filter() : m_options(new FilterOptionsWidget) {
  auto* layout = new QVBoxLayout(m_options.get());
  auto* hint = new QLabel(
      tr("Tesseract finds word boxes using Otsu and Adaptive Otsu; OvisOCR3 via Ollama confirms their text. "
         "Recognize the page in its original resolution. Select a paragraph to change its OCR language."));
  hint->setWordWrap(true);
  layout->addWidget(hint);
  m_progressLabel = new QLabel(m_options.get());
  m_progressLabel->setAccessibleName(tr("OCR progress"));
  m_progressLabel->setWordWrap(true);
  m_progressLabel->setTextFormat(Qt::PlainText);
  m_progressLabel->hide();
  layout->addWidget(m_progressLabel);
  m_progressBar = new QProgressBar(m_options.get());
  m_progressBar->setAccessibleName(tr("OCR progress"));
  m_progressBar->setTextVisible(false);
  m_progressBar->hide();
  layout->addWidget(m_progressBar);
  layout->addStretch();
}
Filter::~Filter() = default;

void Filter::performRelinking(const AbstractRelinker& relinker) {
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
  if (m_request && m_request->id != page.id()) {
    m_request.reset();
  }
  ui->setOptionsWidget(m_options.get(), ui->KEEP_OWNERSHIP);
}

QDomElement Filter::saveSettings(const ProjectWriter& writer, QDomDocument& doc) const {
  auto filter = doc.createElement("document-ocr");
  filter.setAttribute("languages", m_languages);
  writer.enumPages([&](const PageId& id, int numericId) {
    const auto it = m_pages.find(id);
    if (it != m_pages.end()) {
      auto element = toXml(it->second, doc);
      element.setAttribute("id", numericId);
      filter.appendChild(element);
    }
  });
  return filter;
}

void Filter::loadSettings(const ProjectReader& reader, const QDomElement& filters) {
  m_pages.clear();
  m_request.reset();
  const auto filter = filters.firstChildElement("document-ocr");
  m_languages = filter.attribute("languages", "ces");
  for (auto el = filter.firstChildElement("page"); !el.isNull(); el = el.nextSiblingElement("page")) {
    bool ok;
    const int numericId = el.attribute("id").toInt(&ok);
    auto page = fromXml(el);
    const auto id = ok ? reader.pageId(numericId) : PageId();
    if (id.isNull() || !page) {
      qWarning() << "Invalid document OCR entry for page" << el.attribute("id");
      continue;
    }
    m_pages.emplace(id, std::move(*page));
  }
}

std::shared_ptr<Task> Filter::createTask(const PageId& id, std::shared_ptr<output::Task> next, bool batch) {
  auto task = std::make_shared<Task>();
  task->m_filter = std::static_pointer_cast<Filter>(shared_from_this());
  task->m_next = std::move(next);
  task->m_id = id;
  task->m_batch = batch;
  if (!task->m_next && !batch) {
    if (const auto it = m_pages.find(id); it != m_pages.end()) {
      task->m_page = it->second;
    }
    if (m_request && m_request->id == id) {
      task->m_request = std::exchange(m_request, std::nullopt);
    }
  }
  return task;
}

class Task::Result final : public FilterResult {
 public:
  Result(std::shared_ptr<Filter> owner, PageId id) : owner(std::move(owner)), id(std::move(id)) {}
  std::shared_ptr<AbstractFilter> filter() override { return owner; }

  void updateUI(FilterUiInterface* ui) override {
    if (image.isNull()) {
      return;
    }
    owner->m_progressLabel->clear();
    owner->m_progressLabel->hide();
    owner->m_progressBar->hide();
    if (changed) {
      owner->m_pages[id] = page;
      emit owner->m_options->projectSettingsChanged();
    }
    auto* editor = new Editor;
    editor->display(image, page, key, owner->m_languages, languages, message);
    const auto request = [filter = owner, id = id, key = key, editor](int index, const QString& langs, bool useGpt) {
      editor->setEnabled(false);
      filter->m_progressLabel->setText(Filter::tr("Starting Document OCR…"));
      filter->m_progressLabel->show();
      filter->m_progressBar->setRange(0, 0);
      filter->m_progressBar->show();

      const auto progressActive = std::make_shared<std::atomic_bool>(true);
      const QPointer<QLabel> progressLabel(filter->m_progressLabel);
      const QPointer<QProgressBar> progressBar(filter->m_progressBar);
      RecognitionProgressCallback progress
          = [progressActive, progressLabel, progressBar](const RecognitionStage stage, const int completed,
                                                         const int total, const RecognitionStatistics& statistics) {
              QMetaObject::invokeMethod(
                  QCoreApplication::instance(),
                  [progressActive, progressLabel, progressBar, stage, completed, total, statistics] {
                    if (!progressActive->load(std::memory_order_relaxed) || !progressLabel || !progressBar) {
                      return;
                    }
                    progressLabel->setText(progressMessage(stage, completed, total, statistics));
                    if (stage == RecognitionStage::Ovis && total > 0) {
                      progressBar->setRange(0, total);
                      progressBar->setValue(completed);
                    } else {
                      progressBar->setRange(0, 0);
                    }
                  },
                  Qt::QueuedConnection);
            };
      filter->m_request = Filter::Request{id, index, langs, key, std::move(progress), progressActive, useGpt};
      emit filter->m_options->reloadRequested();
    };
    QObject::connect(editor, &Editor::recognizePage, editor,
                     [request](const QString& langs) { request(-1, langs, false); });
    QObject::connect(editor, &Editor::recognizeParagraph, editor,
                     [request](const int index, const QString& langs) { request(index, langs, false); });
    QObject::connect(editor, &Editor::recognizeGptPage, editor,
                     [request](const QString& langs) { request(-1, langs, true); });
    QObject::connect(editor, &Editor::projectLanguagesChanged, editor, [filter = owner](const QString& langs) {
      filter->m_languages = langs;
      emit filter->m_options->projectSettingsChanged();
    });
    QObject::connect(editor, &Editor::edited, editor, [filter = owner, id = id](const Page& page) {
      filter->m_pages[id] = page;
      emit filter->m_options->projectSettingsChanged();
    });
    QObject::connect(editor, &Editor::exportPdf, editor,
                     [filter = owner, id = id, key = key, image = image, editor](int dpi) {
                       const auto it = filter->m_pages.find(id);
                       if (it == filter->m_pages.end() || it->second.geometryKey != key) {
                         QMessageBox::warning(editor, Filter::tr("Export PDF"),
                                              Filter::tr("Recognize the current page before exporting it."));
                         return;
                       }
                       const Page snapshot = it->second;
                       const QString path = QFileDialog::getSaveFileName(editor, Filter::tr("Export searchable page"),
                                                                         {}, Filter::tr("PDF files (*.pdf)"));
                       if (!path.isEmpty()) {
                         QString error;
                         if (!exportPagePdf(path, image, snapshot, dpi, error)) {
                           QMessageBox::warning(editor, Filter::tr("Export PDF"), error);
                         }
                       }
                     });
    ui->setOptionsWidget(owner->m_options.get(), ui->KEEP_OWNERSHIP);
    ui->setImageWidget(editor, ui->TRANSFER_OWNERSHIP);
  }
  std::shared_ptr<Filter> owner;
  PageId id;
  Page page;
  QImage image;
  QByteArray key;
  QStringList languages;
  QString message;
  bool changed = false;
};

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
  if (m_next) {
    return m_next->process(status, data, content);
  }
  auto result = std::make_shared<Result>(m_filter, m_id);
  if (m_batch) {
    return result;
  }
  result->image = pageRaster(data);
  result->key = rasterKey(result->image, status);
  result->page = m_page;
  auto& page = result->page;
  page.stale = !page.geometryKey.isEmpty() && page.geometryKey != result->key;
  if (page.stale && page.confirmed) {
    page.confirmed = false;
    result->changed = true;
  }
  result->languages = installedLanguages(result->message);
  if (m_request) {
    const int index = m_request->paragraph;
    if (result->key != m_request->geometry
        || (!m_request->useGpt && index >= 0 && (page.stale || index >= page.paragraphs.size()))) {
      result->message = Filter::tr("The OCR input changed. Review the current page and try again.");
    } else if (m_request->useGpt) {
      GptResult recognized;
      QString recognitionError;
      if (recognizeWithGpt6Luna(result->image, m_request->languages, result->key, recognized, recognitionError, status,
                                m_request->progress)) {
        page.gptResult = std::move(recognized);
        result->changed = true;
        const GptResult& gpt = *page.gptResult;
        result->message
            = Filter::tr("GPT-6 Luna: %1 word boxes; %2 uncertain readings; total time %3; API time %4.")
                  .arg(gpt.words.size())
                  .arg(gpt.uncertain.size())
                  .arg(formatDuration(gpt.elapsedMilliseconds),
                       gpt.usageAvailable ? formatDuration(gpt.apiMilliseconds) : Filter::tr("unavailable"));
        if (!gpt.usageAvailable && !gpt.usageError.isEmpty()) {
          result->message.append(QLatin1Char('\n'));
          result->message.append(Filter::tr("Usage statistics unavailable: %1").arg(gpt.usageError));
        }
      } else {
        result->message = recognitionError;
      }
    } else {
      QList<Paragraph> recognized;
      RecognitionStatistics statistics;
      bool statisticsPersisted = false;
      QString recognitionError;
      const auto region = index < 0 ? result->image.rect() : page.paragraphs.at(index).box;
      if (recognize(result->image, region, m_request->languages, index >= 0, recognized, recognitionError, status,
                    &statistics, m_request->progress)) {
        result->message.clear();
        if (recognized.isEmpty()) {
          result->message = Filter::tr("No text was found. Existing text was kept.");
        } else {
          if (index < 0) {
            page.paragraphs = std::move(recognized);
            page.recognitionStatistics = statistics;
            page.hasRecognitionStatistics = true;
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
          page.stale = false;
          result->changed = true;
        }
      } else {
        result->message = recognitionError;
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
  status.throwIfCancelled();
  return result;
}
}  // namespace document_ocr
