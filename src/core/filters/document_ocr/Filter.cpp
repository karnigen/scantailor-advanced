// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Filter.h"

#include <QCryptographicHash>
#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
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
}  // namespace

Filter::Filter() : m_options(new FilterOptionsWidget) {
  auto* layout = new QVBoxLayout(m_options.get());
  auto* hint = new QLabel(
      tr("Tesseract finds word boxes using Otsu and Adaptive Otsu; OvisOCR3 via Ollama confirms their text. "
         "Recognize the page in its original resolution. Select a paragraph to change its OCR language."));
  hint->setWordWrap(true);
  layout->addWidget(hint);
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
    if (changed) {
      owner->m_pages[id] = page;
      emit owner->m_options->projectSettingsChanged();
    }
    auto* editor = new Editor;
    editor->display(image, page, owner->m_languages, languages, message);
    const auto request = [filter = owner, id = id, key = key, editor](int index, const QString& langs) {
      editor->setEnabled(false);
      filter->m_request = Filter::Request{id, index, langs, key};
      emit filter->m_options->reloadRequested();
    };
    QObject::connect(editor, &Editor::recognizePage, editor, [request](const QString& langs) { request(-1, langs); });
    QObject::connect(editor, &Editor::recognizeParagraph, editor, request);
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
    if (result->key != m_request->geometry || (index >= 0 && (page.stale || index >= page.paragraphs.size()))) {
      result->message = Filter::tr("The OCR input changed. Review the current page and try again.");
    } else {
      QList<Paragraph> recognized;
      const auto region = index < 0 ? result->image.rect() : page.paragraphs.at(index).box;
      if (recognize(result->image, region, m_request->languages, index >= 0, recognized, result->message, status)) {
        if (recognized.isEmpty()) {
          result->message = Filter::tr("No text was found. Existing text was kept.");
        } else {
          if (index < 0) {
            page.paragraphs = std::move(recognized);
          } else {
            auto& target = page.paragraphs[index];
            target.lines.clear();
            for (const auto& paragraph : recognized) {
              target.lines.append(paragraph.lines);
            }
            target.recognizedWith = m_request->languages;
          }
          page.geometryKey = result->key;
          page.confirmed = false;
          page.stale = false;
          result->changed = true;
        }
      }
    }
  }
  status.throwIfCancelled();
  return result;
}
}  // namespace document_ocr
