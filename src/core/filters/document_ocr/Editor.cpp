// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Editor.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGraphicsPixmapItem>
#include <QGraphicsView>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>

#include "Model.h"

namespace document_ocr {
namespace {
class PageView : public QGraphicsView {
 public:
  explicit PageView(const Page& page) : m_page(page) {
    setScene(new QGraphicsScene(this));
    setDragMode(ScrollHandDrag);
    setTransformationAnchor(AnchorUnderMouse);
    setRenderHint(QPainter::SmoothPixmapTransform);
    setAccessibleName(Editor::tr("Corrected source page"));
    setToolTip(Editor::tr("Click an OCR paragraph or word to select it. Drag to pan; use the wheel to zoom."));
    viewport()->setToolTip(toolTip());
  }

  bool setImage(const QImage& image) {
    m_currentRasterSize = image.size();
    if (image.cacheKey() == m_imageKey) {
      return false;
    }
    m_imageKey = image.cacheKey();
    scene()->clear();
    QPixmap pixmap = QPixmap::fromImage(image);
    pixmap.setDevicePixelRatio(1);
    scene()->addPixmap(pixmap)->setTransformationMode(Qt::SmoothTransformation);
    setSceneRect(image.rect());
    fit();
    return true;
  }

  void setOcrRasterSize(const QSize& rasterSize) { m_ocrRasterSize = rasterSize; }

  QRect scaledBox(const QRect& box) const { return scaleRectForRaster(box, m_ocrRasterSize, m_currentRasterSize); }

  void fit() {
    m_fit = true;
    if (!sceneRect().isEmpty()) {
      fitInView(sceneRect(), Qt::KeepAspectRatio);
    }
  }

  void zoom(double factor) {
    const double current = transform().m11();
    factor = std::clamp(current * factor, 0.005, 32.0) / current;
    m_fit = false;
    scale(factor, factor);
  }

  int paragraph = -1;
  int line = -1;
  int word = -1;
  std::function<void(int, int, int)> selected;

 protected:
  void drawForeground(QPainter* painter, const QRectF& exposed) override {
    if (m_page.stale) {
      return;
    }
    painter->setBrush(Qt::NoBrush);
    for (int p = 0; p < m_page.paragraphs.size(); ++p) {
      const auto& para = m_page.paragraphs[p];
      const QRect paragraphBox = scaledBox(para.box);
      if (!exposed.intersects(paragraphBox)) {
        continue;
      }
      QPen pen(p == paragraph ? QColor(20, 118, 210) : QColor(0, 130, 100));
      pen.setCosmetic(true);
      pen.setWidth(p == paragraph ? 2 : 1);
      painter->setPen(pen);
      painter->drawRect(QRectF(paragraphBox));
      if (p == paragraph && line >= 0 && line < para.lines.size()) {
        const auto& active = para.lines[line];
        const QRect box = scaledBox(word >= 0 && word < active.words.size() ? active.words[word].box : active.box);
        painter->fillRect(box, QColor(255, 162, 0, 65));
        painter->drawRect(QRectF(box));
      }
    }
  }

  void mousePressEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton) {
      m_press = event->position().toPoint();
      m_dragged = false;
    }
    QGraphicsView::mousePressEvent(event);
  }

  void mouseMoveEvent(QMouseEvent* event) override {
    if ((event->position().toPoint() - m_press).manhattanLength() >= QApplication::startDragDistance()) {
      m_dragged = true;
    }
    QGraphicsView::mouseMoveEvent(event);
  }

  void mouseReleaseEvent(QMouseEvent* event) override {
    const QPointF point = mapToScene(event->position().toPoint());
    QGraphicsView::mouseReleaseEvent(event);
    if (event->button() != Qt::LeftButton || m_dragged || m_page.stale) {
      return;
    }
    int hit = -1;
    for (int p = 0; p < m_page.paragraphs.size(); ++p) {
      const auto& para = m_page.paragraphs[p];
      if (!QRectF(scaledBox(para.box)).contains(point)) {
        continue;
      }
      hit = p;
      for (int l = 0; l < para.lines.size(); ++l) {
        for (int w = 0; w < para.lines[l].words.size(); ++w) {
          if (QRectF(scaledBox(para.lines[l].words[w].box)).contains(point)) {
            selected(p, l, w);
            return;
          }
        }
      }
    }
    if (hit != -1) {
      selected(hit, -1, -1);
    }
  }

  void resizeEvent(QResizeEvent* event) override {
    QGraphicsView::resizeEvent(event);
    if (m_fit) {
      fit();
    }
  }

  void wheelEvent(QWheelEvent* event) override {
    if (event->angleDelta().y() == 0 || event->modifiers().testFlag(Qt::ShiftModifier)) {
      QGraphicsView::wheelEvent(event);
      return;
    }
    zoom(std::pow(1.2, event->angleDelta().y() / 120.0));
    event->accept();
  }

 private:
  const Page& m_page;
  qint64 m_imageKey = 0;
  QSize m_ocrRasterSize;
  QSize m_currentRasterSize;
  QPoint m_press;
  bool m_fit = true;
  bool m_dragged = false;
};

QDialog* languageDialog(QWidget* parent,
                        const QStringList& installed,
                        const QString& value,
                        bool allowInherit,
                        std::function<void(QString)> apply) {
  auto* dialog = new QDialog(parent);
  dialog->setWindowTitle(allowInherit ? Editor::tr("Paragraph OCR languages") : Editor::tr("Project OCR languages"));
  auto* layout = new QVBoxLayout(dialog);
  auto* inherit = new QCheckBox(Editor::tr("Use project OCR languages"));
  inherit->setToolTip(Editor::tr("Use the project's language list instead of a paragraph-specific override."));
  layout->addWidget(inherit);
  inherit->setVisible(allowInherit);
  inherit->setChecked(allowInherit && value.isEmpty());
  auto* list = new QListWidget;
  list->setAccessibleName(Editor::tr("Installed OCR languages"));
  list->setToolTip(Editor::tr("Select one or more installed languages for OCR."));
  layout->addWidget(list);
  const QStringList previous = value.split('+', Qt::SkipEmptyParts);
  QStringList ordered = previous + installed;
  ordered.removeDuplicates();
  for (const QString& code : ordered) {
    if (installed.contains(code)) {
      auto* item = new QListWidgetItem(code, list);
      item->setCheckState(previous.contains(code) ? Qt::Checked : Qt::Unchecked);
    }
  }
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  buttons->button(QDialogButtonBox::Ok)->setToolTip(Editor::tr("Apply the selected OCR languages."));
  buttons->button(QDialogButtonBox::Cancel)->setToolTip(Editor::tr("Close without changing OCR languages."));
  layout->addWidget(buttons);
  const auto choices = [list]() {
    QStringList checked;
    for (int i = 0; i < list->count(); ++i) {
      if (list->item(i)->checkState() == Qt::Checked) {
        checked.append(list->item(i)->text());
      }
    }
    return checked.join('+');
  };
  const auto refresh = [=]() {
    list->setDisabled(inherit->isChecked());
    buttons->button(QDialogButtonBox::Ok)->setEnabled(inherit->isChecked() || !choices().isEmpty());
  };
  QObject::connect(inherit, &QCheckBox::toggled, dialog, refresh);
  QObject::connect(list, &QListWidget::itemChanged, dialog, refresh);
  QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
  QObject::connect(dialog, &QDialog::accepted, parent, [=] { apply(inherit->isChecked() ? QString() : choices()); });
  refresh();
  return dialog;
}

template <typename Items>
QRect bounds(const Items& items) {
  QRect box;
  for (const auto& item : items) {
    box |= item.box;
  }
  return box;
}

void reframe(Line& line) {
  const QRect box = bounds(line.words);
  // hOCR reports the baseline relative to the bottom-left of its line box.
  line.intercept += line.box.bottom() - box.bottom() + line.slope * (box.left() - line.box.left());
  line.box = box;
}

}  // namespace

class Editor::Impl {
 public:
  explicit Impl(Editor& editor) : owner(editor), view(new PageView(page)) {
    auto* layout = new QVBoxLayout(&owner);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* split = new QSplitter;
    split->setChildrenCollapsible(false);
    split->setToolTip(tr("Drag the divider to resize the page preview and paragraph controls."));
    layout->addWidget(split);
    auto* imagePanel = new QWidget;
    auto* imageLayout = new QVBoxLayout(imagePanel);
    imageLayout->setContentsMargins(0, 0, 0, 0);
    imageLayout->addWidget(view);
    auto* zoomBar = new QHBoxLayout;
    imageLayout->addLayout(zoomBar);
    button(zoomBar, tr("Zoom out"), tr("Decrease the page preview magnification."), [this] { view->zoom(1 / 1.25); });
    button(zoomBar, tr("Fit page"), tr("Fit the whole page in the preview."), [this] { view->fit(); });
    button(zoomBar, tr("Zoom in"), tr("Increase the page preview magnification."), [this] { view->zoom(1.25); });
    split->addWidget(imagePanel);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    auto* panel = new QWidget;
    auto* controls = new QVBoxLayout(panel);
    scroll->setWidget(panel);
    split->addWidget(scroll);
    split->setStretchFactor(0, 1);
    split->setSizes({800, 280});

    auto* group = new QGroupBox(tr("Paragraph"));
    group->setToolTip(tr("Select paragraphs and inspect or edit their recognized words."));
    controls->addWidget(group);
    auto* section = new QVBoxLayout(group);
    section->addWidget(paragraphs);
    paragraphs->setObjectName(QStringLiteral("documentOcrParagraphs"));
    paragraphs->setAccessibleName(tr("Selected paragraph"));
    paragraphs->setToolTip(tr("Choose the paragraph to review or edit."));
    paragraphs->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    section->addWidget(words);
    words->setObjectName(QStringLiteral("documentOcrWords"));
    words->setHeaderLabel(tr("Lines and words"));
    words->setAccessibleName(tr("Recognized text"));
    words->setToolTip(tr("Select a line or word. Double-click a word to correct it."));
    words->setMinimumHeight(120);
    editWord = button(section, tr("Correct word…"), tr("Edit the selected OCR word."), [this] { correctWord(); });
    editWord->setObjectName(QStringLiteral("documentOcrCorrectWord"));
    splitParagraph
        = button(section, tr("Split before selection"), tr("Split this paragraph before the selected line or word."),
                 [this] { splitAtSelection(); });
    splitParagraph->setObjectName(QStringLiteral("documentOcrSplitParagraph"));
    controls->addStretch();
    connect(paragraphs, &QComboBox::currentIndexChanged, &owner, [this](int p) { select(p); });
    connect(words, &QTreeWidget::currentItemChanged, &owner, [this](QTreeWidgetItem* item) {
      view->line = item ? words->indexOfTopLevelItem(item->parent() ? item->parent() : item) : -1;
      view->word = item && item->parent() ? item->parent()->indexOfChild(item) : -1;
      refresh();
    });
    connect(words, &QTreeWidget::itemActivated, &owner, [this](QTreeWidgetItem* item) {
      if (item->parent()) {
        correctWord();
      }
    });
    view->selected = [this](int p, int l, int w) {
      paragraphs->setCurrentIndex(p);
      auto* item = words->topLevelItem(l);
      words->setCurrentItem(item && w >= 0 ? item->child(w) : item);
      if (words->currentItem()) {
        words->scrollToItem(words->currentItem());
      }
    };
    refresh();
  }

  template <typename Fn>
  QPushButton* button(QBoxLayout* layout, const QString& text, const QString& tooltip, Fn fn) {
    auto* btn = new QPushButton(text);
    btn->setToolTip(tooltip);
    layout->addWidget(btn);
    connect(btn, &QPushButton::clicked, &owner, std::move(fn));
    return btn;
  }

  void load(const QImage& image,
            const Page& data,
            const QByteArray& geometry,
            const QString& langs,
            const QStringList& available,
            const QString& message) {
    if (activeDialog) {
      activeDialog->reject();
    }
    const bool newImage = view->setImage(image);
    view->setOcrRasterSize(data.rasterSize);
    geometryKey = geometry;
    hasImage = !image.isNull();
    page = data;
    project = langs;
    installed = available;
    installed.removeAll(QString());
    installed.removeDuplicates();
    statusMessage = message;
    rebuild(newImage ? 0 : view->paragraph);
  }

  void editProjectLanguages() {
    if (installed.isEmpty()) {
      return;
    }
    open(languageDialog(&owner, installed, project, false, [this](const QString& result) {
      if (result != project) {
        project = result;
        refresh();
        emit owner.projectLanguagesChanged(project);
      }
    }));
  }

  void recognizePageFromOptions() {
    if (page.confirmed) {
      return;
    }
    if (page.paragraphs.isEmpty() && !page.stale) {
      emit owner.recognizePage(project);
    } else {
      overwrite(tr("Recognizing this page replaces all its OCR paragraphs, splits and manual corrections."), [this] {
        if (!page.confirmed) {
          emit owner.recognizePage(project);
        }
      });
    }
  }

  void editSelectedParagraphLanguages() {
    if (page.confirmed || view->paragraph < 0 || view->paragraph >= page.paragraphs.size()) {
      return;
    }
    open(languageDialog(&owner, installed, page.paragraphs[view->paragraph].languageOverride, true,
                        [this](const QString& result) {
                          if (page.confirmed) {
                            return;
                          }
                          auto& para = page.paragraphs[view->paragraph];
                          if (result != para.languageOverride) {
                            para.languageOverride = result;
                            changed();
                          }
                        }));
  }

  void setSelectedParagraphTextLanguage() {
    if (page.confirmed || view->paragraph < 0 || view->paragraph >= page.paragraphs.size()) {
      return;
    }
    input(tr("Text language"), tr("Language tag for the text (e.g. cs or en-US); leave blank if unknown:"),
          page.paragraphs[view->paragraph].textLanguage, [this](const QString& value) {
            if (page.confirmed) {
              return;
            }
            auto& para = page.paragraphs[view->paragraph];
            if (value.trimmed() != para.textLanguage) {
              para.textLanguage = value.trimmed();
              changed();
            }
          });
  }

  void recognizeSelectedParagraph() {
    if (page.confirmed || view->paragraph < 0 || view->paragraph >= page.paragraphs.size()) {
      return;
    }
    overwrite(tr("Recognizing this paragraph replaces its text, including manual corrections. Other paragraphs are "
                 "kept."),
              [this] {
                if (!page.confirmed) {
                  emit owner.recognizeParagraph(view->paragraph, effective());
                }
              });
  }

  void setPageConfirmed(const bool confirmed) {
    if (page.confirmed != confirmed) {
      page.confirmed = confirmed;
      refresh();
      emit owner.edited(page);
    }
  }

 private:
  void rebuild(int index) {
    const QSignalBlocker guard(paragraphs);
    paragraphs->clear();
    for (int i = 0; i < page.paragraphs.size(); ++i) {
      paragraphs->addItem(tr("Paragraph %1").arg(i + 1));
    }
    paragraphs->setCurrentIndex(page.paragraphs.isEmpty() ? -1 : std::clamp(index, 0, int(page.paragraphs.size()) - 1));
    select(paragraphs->currentIndex());
  }

  void select(int p) {
    const QSignalBlocker guard(words);
    view->paragraph = p;
    view->line = view->word = -1;
    words->clear();
    if (p >= 0) {
      for (const Line& line : page.paragraphs[p].lines) {
        auto* row = new QTreeWidgetItem(words);
        QStringList text;
        for (const Word& word : line.words) {
          text.append(word.text);
          new QTreeWidgetItem(row, {word.text});
        }
        row->setText(0, text.join(' '));
      }
    }
    refresh();
  }

  QString effective() const {
    if (view->paragraph >= 0 && !page.paragraphs[view->paragraph].languageOverride.isEmpty()) {
      return page.paragraphs[view->paragraph].languageOverride;
    }
    return project;
  }

  void refresh() {
    const bool selected = view->paragraph >= 0;
    paragraphs->setEnabled(selected);
    editWord->setEnabled(!page.confirmed && view->word >= 0);
    splitParagraph->setEnabled(!page.confirmed && (view->line > 0 || view->word > 0));
    emit owner.pageControlsChanged(page, project, installed, view->paragraph, hasImage, statusMessage);
    view->viewport()->update();
  }

  void open(QDialog* dialog) {
    activeDialog = dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
  }

  void overwrite(const QString& message, std::function<void()> proceed) {
    auto* box = new QMessageBox(QMessageBox::Question, tr("Replace OCR text?"), message,
                                QMessageBox::Yes | QMessageBox::No, &owner);
    box->setDefaultButton(QMessageBox::No);
    box->button(QMessageBox::Yes)->setToolTip(tr("Replace the selected OCR text."));
    box->button(QMessageBox::No)->setToolTip(tr("Keep the existing OCR text."));
    connect(box, &QDialog::finished, &owner, [proceed](int result) {
      if (result == QMessageBox::Yes) {
        proceed();
      }
    });
    open(box);
  }

  void input(const QString& title,
             const QString& prompt,
             const QString& value,
             std::function<void(const QString&)> apply) {
    auto* dialog = new QInputDialog(&owner);
    dialog->setWindowTitle(title);
    dialog->setLabelText(prompt);
    dialog->setTextValue(value);
    if (auto* editor = dialog->findChild<QLineEdit*>()) {
      editor->setToolTip(tr("Enter the value to apply to the selected OCR text."));
    }
    connect(dialog, &QInputDialog::textValueSelected, &owner, std::move(apply));
    open(dialog);
  }

  void correctWord() {
    if (page.confirmed || view->word < 0) {
      return;
    }
    input(tr("Correct word"), tr("Text:"), page.paragraphs[view->paragraph].lines[view->line].words[view->word].text,
          [this](const QString& value) {
            if (page.confirmed) {
              return;
            }
            Line& line = page.paragraphs[view->paragraph].lines[view->line];
            QString& old = line.words[view->word].text;
            if (old != value) {
              old = value;
              auto* row = words->topLevelItem(view->line);
              row->child(view->word)->setText(0, value);
              QStringList text;
              for (const auto& word : line.words) {
                text.append(word.text);
              }
              row->setText(0, text.join(' '));
              changed();
            }
          });
  }

  void splitAtSelection() {
    if (page.confirmed) {
      return;
    }
    const int p = view->paragraph;
    const int l = view->line;
    const int w = view->word;
    if (l < 0 || (l == 0 && w <= 0)) {
      return;
    }
    Paragraph& before = page.paragraphs[p];
    Paragraph after = before;
    after.lines = before.lines.mid(l);
    before.lines = before.lines.mid(0, l);
    if (w > 0) {
      Line first = after.lines.first();
      first.words = first.words.mid(0, w);
      reframe(first);
      before.lines.append(first);
      Line& second = after.lines.first();
      second.words = second.words.mid(w);
      reframe(second);
    }
    before.box = bounds(before.lines);
    after.box = bounds(after.lines);
    page.paragraphs.insert(p + 1, after);
    rebuild(p + 1);
    changed();
  }

  void changed() {
    page.confirmed = false;
    refresh();
    emit owner.edited(page);
  }

  Editor& owner;
  Page page;
  QByteArray geometryKey;
  QString project;
  QStringList installed;
  QString statusMessage;
  bool hasImage = false;
  QPointer<QDialog> activeDialog;
  PageView* view;
  QComboBox* paragraphs = new QComboBox;
  QTreeWidget* words = new QTreeWidget;
  QPushButton* editWord;
  QPushButton* splitParagraph;
};

Editor::Editor(QWidget* parent) : QWidget(parent), m_impl(std::make_unique<Impl>(*this)) {}
Editor::~Editor() = default;

void Editor::display(const QImage& image,
                     const Page& page,
                     const QByteArray& geometryKey,
                     const QString& projectLanguages,
                     const QStringList& installedLanguages,
                     const QString& status) {
  m_impl->load(image, page, geometryKey, projectLanguages, installedLanguages, status);
}

void Editor::editProjectLanguages() {
  m_impl->editProjectLanguages();
}

void Editor::recognizePageFromOptions() {
  m_impl->recognizePageFromOptions();
}

void Editor::editSelectedParagraphLanguages() {
  m_impl->editSelectedParagraphLanguages();
}

void Editor::setSelectedParagraphTextLanguage() {
  m_impl->setSelectedParagraphTextLanguage();
}

void Editor::recognizeSelectedParagraph() {
  m_impl->recognizeSelectedParagraph();
}

void Editor::setPageConfirmed(const bool confirmed) {
  m_impl->setPageConfirmed(confirmed);
}

}  // namespace document_ocr
