// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Editor.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QGraphicsPixmapItem>
#include <QGraphicsView>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStandardItemModel>
#include <QTextEdit>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <vector>

#include "Model.h"

namespace document_ocr {
namespace {
class PageView : public QGraphicsView {
 public:
  PageView() {
    setScene(new QGraphicsScene(this));
    m_imageItem = scene()->addPixmap(QPixmap());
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
    QPixmap pixmap = QPixmap::fromImage(image);
    pixmap.setDevicePixelRatio(1);
    m_imageItem->setPixmap(pixmap);
    m_imageItem->setTransformationMode(Qt::SmoothTransformation);
    setSceneRect(image.rect());
    fit();
    return true;
  }

  void setParagraphs(const QList<Paragraph>* paragraphs, const QSize& rasterSize, const bool stale) {
    m_paragraphs = paragraphs;
    m_ocrRasterSize = rasterSize;
    m_stale = stale;
    viewport()->update();
  }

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
    if (m_stale || !m_paragraphs) {
      return;
    }
    painter->setBrush(Qt::NoBrush);
    for (int p = 0; p < m_paragraphs->size(); ++p) {
      const auto& para = m_paragraphs->at(p);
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
    if (event->button() != Qt::LeftButton || m_dragged || m_stale || !m_paragraphs) {
      return;
    }
    int hit = -1;
    for (int p = 0; p < m_paragraphs->size(); ++p) {
      const auto& para = m_paragraphs->at(p);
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
  QGraphicsPixmapItem* m_imageItem = nullptr;
  const QList<Paragraph>* m_paragraphs = nullptr;
  qint64 m_imageKey = 0;
  QSize m_ocrRasterSize;
  QSize m_currentRasterSize;
  QPoint m_press;
  bool m_fit = true;
  bool m_dragged = false;
  bool m_stale = false;
};

double overlapRatio(const QRect& first, const QRect& second) {
  const QRect overlap = first.intersected(second);
  if (overlap.isEmpty()) {
    return 0;
  }
  const qint64 firstArea = qint64(first.width()) * first.height();
  const qint64 secondArea = qint64(second.width()) * second.height();
  const qint64 smallerArea = std::min(firstArea, secondArea);
  return smallerArea > 0 ? double(qint64(overlap.width()) * overlap.height()) / smallerArea : 0;
}

int correspondingParagraph(const QRect& source, const QList<Paragraph>& target) {
  if (source.isEmpty()) {
    return -1;
  }
  int bestIndex = -1;
  double bestScore = 0.25;
  bool ambiguous = false;
  for (int i = 0; i < target.size(); ++i) {
    const double score = overlapRatio(source, target[i].box);
    if (score > bestScore) {
      bestScore = score;
      bestIndex = i;
      ambiguous = false;
    } else if (bestIndex >= 0 && std::abs(score - bestScore) < 1e-6) {
      ambiguous = true;
    }
  }
  return ambiguous ? -1 : bestIndex;
}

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

struct ComparisonText {
  QString text;
  QStringList words;
  QList<QRect> boxes;
  QList<QPair<int, int>> ranges;
};

ComparisonText comparisonText(const QList<Paragraph>& paragraphs) {
  ComparisonText result;
  for (const Paragraph& paragraph : paragraphs) {
    for (const Line& line : paragraph.lines) {
      if (!result.text.isEmpty()) {
        result.text.append(QLatin1Char('\n'));
      }
      bool first = true;
      for (const Word& word : line.words) {
        if (word.text.isEmpty()) {
          continue;
        }
        if (!first) {
          result.text.append(QLatin1Char(' '));
        }
        const int start = result.text.size();
        result.text.append(word.text);
        result.words.append(word.text);
        result.boxes.append(word.box);
        result.ranges.append({start, int(result.text.size())});
        first = false;
      }
    }
  }
  return result;
}

bool comparisonDifferences(const ComparisonText& left,
                           const ComparisonText& right,
                           std::vector<bool>& leftDifferent,
                           std::vector<bool>& rightDifferent) {
  const int leftSize = left.words.size();
  const int rightSize = right.words.size();
  std::vector<int> parent(leftSize + rightSize);
  for (int i = 0; i < leftSize + rightSize; ++i) {
    parent[i] = i;
  }
  const auto root = [&parent](int index) {
    while (parent[index] != index) {
      parent[index] = parent[parent[index]];
      index = parent[index];
    }
    return index;
  };
  std::vector<int> rightOrder;
  rightOrder.reserve(rightSize);
  int maxHeight = 0;
  for (int j = 0; j < rightSize; ++j) {
    if (!right.boxes[j].isEmpty()) {
      rightOrder.push_back(j);
      maxHeight = std::max(maxHeight, right.boxes[j].height());
    }
  }
  std::sort(rightOrder.begin(), rightOrder.end(),
            [&right](int a, int b) { return right.boxes[a].top() < right.boxes[b].top(); });
  qint64 candidates = 0;
  for (int i = 0; i < leftSize; ++i) {
    const QRect& a = left.boxes[i];
    if (a.isEmpty()) {
      continue;
    }
    const qint64 minimumTop = qint64(a.top()) - maxHeight + 1;
    const auto first = std::lower_bound(rightOrder.begin(), rightOrder.end(), minimumTop,
                                        [&right](int index, qint64 top) { return right.boxes[index].top() < top; });
    for (auto it = first; it != rightOrder.end() && right.boxes[*it].top() <= a.bottom(); ++it) {
      if (++candidates > 2000000) {
        return false;
      }
      const QRect& b = right.boxes[*it];
      const QRect overlap = a.intersected(b);
      if (!overlap.isEmpty() && overlap.width() >= 0.25 * std::min(a.width(), b.width())
          && overlap.height() >= 0.5 * std::min(a.height(), b.height())) {
        parent[root(i)] = root(leftSize + *it);
      }
    }
  }
  std::vector<QStringList> leftGroups(leftSize + rightSize);
  std::vector<QStringList> rightGroups(leftSize + rightSize);
  for (int i = 0; i < leftSize; ++i) {
    leftGroups[root(i)].append(left.words[i]);
  }
  for (int j = 0; j < rightSize; ++j) {
    rightGroups[root(leftSize + j)].append(right.words[j]);
  }
  leftDifferent.assign(leftSize, true);
  rightDifferent.assign(rightSize, true);
  for (int i = 0; i < leftSize; ++i) {
    const int group = root(i);
    leftDifferent[i] = leftGroups[group] != rightGroups[group];
  }
  for (int j = 0; j < rightSize; ++j) {
    const int group = root(leftSize + j);
    rightDifferent[j] = leftGroups[group] != rightGroups[group];
  }
  return true;
}

void addHighlights(QPlainTextEdit* editor,
                   const ComparisonText& text,
                   const std::vector<bool>& different,
                   const QColor& color,
                   QList<QTextEdit::ExtraSelection>& selections) {
  for (int i = 0; i < text.ranges.size(); ++i) {
    if (!different[std::size_t(i)]) {
      continue;
    }
    QTextEdit::ExtraSelection selection;
    selection.cursor = editor->textCursor();
    selection.cursor.setPosition(text.ranges[i].first);
    selection.cursor.setPosition(text.ranges[i].second, QTextCursor::KeepAnchor);
    selection.format.setBackground(color);
    selection.format.setForeground(Qt::black);
    selections.append(selection);
  }
}

}  // namespace

class Editor::Impl {
 public:
  explicit Impl(Editor& editor) : owner(editor), view(new PageView) {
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
    group->setToolTip(tr("Select paragraphs and inspect their recognized words."));
    controls->addWidget(group);
    auto* section = new QVBoxLayout(group);
    section->addWidget(modelSelector);
    modelSelector->setObjectName(QStringLiteral("documentOcrModelSelector"));
    modelSelector->setAccessibleName(tr("OCR result to display"));
    modelSelector->setToolTip(
        tr("Choose which saved OCR result to display. This does not change the page's selected output result."));
    modelSelector->addItem(tr("Tesseract"), QStringLiteral("tesseract"));
    modelSelector->addItem(tr("docTR"), QStringLiteral("doctr"));
    modelSelector->addItem(tr("PERO"), QStringLiteral("pero"));
    section->addWidget(paragraphs);
    paragraphs->setObjectName(QStringLiteral("documentOcrParagraphs"));
    paragraphs->setAccessibleName(tr("Selected paragraph"));
    paragraphs->setToolTip(tr("Choose the paragraph to inspect."));
    paragraphs->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    section->addWidget(words);
    words->setObjectName(QStringLiteral("documentOcrWords"));
    words->setHeaderLabel(tr("Lines and words"));
    words->setAccessibleName(tr("Recognized text"));
    words->setToolTip(tr("Select a line or word to inspect its location."));
    words->setMinimumHeight(120);
    editWord = button(section, tr("Correct word…"), tr("Edit the selected OCR word."), [this] { correctWord(); });
    editWord->setObjectName(QStringLiteral("documentOcrCorrectWord"));
    editWord->setVisible(manualEditingEnabled);
    splitParagraph
        = button(section, tr("Split before selection"), tr("Split this paragraph before the selected line or word."),
                 [this] { splitAtSelection(); });
    splitParagraph->setObjectName(QStringLiteral("documentOcrSplitParagraph"));
    splitParagraph->setVisible(manualEditingEnabled);
    compare = button(section, tr("Compare OCR results…"),
                     tr("Compare the saved Tesseract and selected OCR results with the current page text."),
                     [this] { compareResults(); });
    compare->setObjectName(QStringLiteral("documentOcrCompareResults"));
    controls->addStretch();
    connect(modelSelector, &QComboBox::currentIndexChanged, &owner, [this](const int index) {
      if (index < 0) {
        return;
      }
      const QString model = modelSelector->itemData(index).toString();
      const bool hasResult = page.modelResults.find(model) != page.modelResults.end();
      const bool selectedForOutput = page.outputModel && outputModelId(*page.outputModel) == model;
      if (model != QStringLiteral("tesseract") && !hasResult && page.lastOcrAttempt != OcrAttemptStatus::NoText
          && !selectedForOutput) {
        return;
      }
      const QRect previousBox = selectedParagraphBox();
      const int previousIndex = view->paragraph;
      activeModel = model;
      const QList<Paragraph>& visible = activeParagraphs();
      int corresponding = correspondingParagraph(previousBox, visible);
      if (corresponding < 0 && !visible.isEmpty()) {
        corresponding = std::clamp(previousIndex, 0, int(visible.size()) - 1);
      }
      rebuild(corresponding);
    });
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
            const QString& message,
            const QString& chandraPath,
            const PageId& pageId) {
    if (activeDialog) {
      activeDialog->reject();
    }
    const bool newImage = view->setImage(image);
    geometryKey = geometry;
    displayedPageId = pageId;
    hasImage = !image.isNull();
    page = data;
    if (page.outputModel) {
      activeModel = outputModelId(*page.outputModel);
    } else if (activeModel != QStringLiteral("tesseract")
               && page.modelResults.find(activeModel) == page.modelResults.end()) {
      activeModel = QStringLiteral("tesseract");
    }
    project = langs;
    installed = available;
    installed.removeAll(QString());
    installed.removeDuplicates();
    statusMessage = message;
    chandraMarkdownPath = chandraPath;
    refreshModelSelector();
    rebuild(newImage ? 0 : view->paragraph);
    publishPageContext();
  }

  void refreshChandraPage(const PageId& pageId, const Page& data, const QByteArray& geometry) {
    if (pageId.isNull() || pageId != displayedPageId || geometry != geometryKey || !hasImage) {
      return;
    }
    if (activeDialog) {
      activeDialog->reject();
    }
    const int paragraph = view->paragraph;
    const int line = view->line;
    const int word = view->word;
    page = data;
    rebuild(paragraph);
    if (line >= 0) {
      auto* item = words->topLevelItem(line);
      if (item) {
        words->setCurrentItem(word >= 0 ? item->child(word) : item);
      }
    }
    publishPageContext();
  }

  void setActiveModel(const QString& model) {
    const int index = modelSelector->findData(model);
    if (index >= 0 && modelSelector->isEnabled()) {
      modelSelector->setCurrentIndex(index);
    }
  }

  void editProjectLanguages() {
    if (installed.isEmpty()) {
      return;
    }
    open(languageDialog(&owner, installed, project, false, [this](const QString& result) {
      if (result != project) {
        project = result;
        refresh();
        publishPageContext();
        emit owner.projectLanguagesChanged(project);
      }
    }));
  }

  void recognizePageFromOptions() {
    if (page.confirmed) {
      return;
    }
    if (page.paragraphs.isEmpty()) {
      emit owner.recognizePage(project);
    } else {
      overwrite(tr("Rerunning Tesseract replaces its current OCR result for this page."), [this] {
        if (!page.confirmed) {
          emit owner.recognizePage(project);
        }
      });
    }
  }

  void recognizeDoctrFromOptions() {
    if (!page.confirmed) {
      emit owner.recognizeDoctr();
    }
  }

  void recognizePeroFromOptions() {
    if (!page.confirmed) {
      emit owner.recognizePero();
    }
  }

  void editSelectedParagraphLanguages() {
    if (page.confirmed || activeModel != QStringLiteral("tesseract") || view->paragraph < 0
        || view->paragraph >= page.paragraphs.size()) {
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

  void recognizeSelectedParagraph() {
    if (page.confirmed || view->paragraph < 0 || view->paragraph >= activeParagraphs().size()) {
      return;
    }
    if (activeModel == QStringLiteral("doctr")) {
      overwrite(tr("Rerunning docTR replaces its saved result for this paragraph. The Tesseract result is kept."),
                [this] {
                  if (!page.confirmed && view->paragraph >= 0 && view->paragraph < activeParagraphs().size()) {
                    emit owner.recognizeDoctrParagraph(view->paragraph);
                  }
                });
      return;
    }
    if (activeModel != QStringLiteral("tesseract")) {
      return;
    }
    overwrite(tr("Rerunning Tesseract replaces this paragraph. Other paragraphs are kept."), [this] {
      if (!page.confirmed) {
        emit owner.recognizeParagraph(view->paragraph, effective());
      }
    });
  }

  void setPageConfirmed(const bool confirmed) {
    if (page.confirmed != confirmed) {
      page.confirmed = confirmed;
      refreshModelSelector();
      refresh();
      publishPageContext();
      emit owner.edited(page);
    }
  }

 private:
  const QList<Paragraph>& activeParagraphs() const {
    if (activeModel == QStringLiteral("tesseract")) {
      return page.paragraphs;
    }
    const auto result = page.modelResults.find(activeModel);
    return result == page.modelResults.end() ? emptyParagraphs : result->second.paragraphs;
  }

  QRect selectedParagraphBox() const {
    const QList<Paragraph>& visible = activeParagraphs();
    return view->paragraph >= 0 && view->paragraph < visible.size() ? visible[view->paragraph].box : QRect();
  }

  void refreshModelSelector() {
    const bool tesseractFoundNoText = page.paragraphs.isEmpty() && page.lastOcrAttempt == OcrAttemptStatus::NoText;
    if (auto* model = qobject_cast<QStandardItemModel*>(modelSelector->model())) {
      for (int index = 1; index < modelSelector->count(); ++index) {
        const QString modelId = modelSelector->itemData(index).toString();
        const auto result = page.modelResults.find(modelId);
        const bool hasResult = result != page.modelResults.end() && !result->second.paragraphs.isEmpty();
        const bool selectedForOutput = page.outputModel && outputModelId(*page.outputModel) == modelId;
        if (auto* item = model->item(index)) {
          item->setEnabled(hasResult || tesseractFoundNoText || selectedForOutput);
          item->setToolTip(hasResult
                               ? tr("Display the saved %1 result.").arg(modelSelector->itemText(index))
                               : tr("Display %1 text after running recognition.").arg(modelSelector->itemText(index)));
        }
      }
    }
    modelSelector->setEnabled(true);
    const QSignalBlocker guard(modelSelector);
    modelSelector->setCurrentIndex(qMax(0, modelSelector->findData(activeModel)));
  }

  void rebuild(int index) {
    refreshModelSelector();
    const QList<Paragraph>& visible = activeParagraphs();
    const auto modelResult = page.modelResults.find(activeModel);
    const QSize rasterSize = modelResult != page.modelResults.end() && !modelResult->second.rasterSize.isEmpty()
                                 ? modelResult->second.rasterSize
                                 : page.rasterSize;
    bool stale = false;
    if (activeModel != QStringLiteral("tesseract") && modelResult != page.modelResults.end()) {
      stale = modelResult->second.geometryKey != geometryKey;
    } else if (activeModel == QStringLiteral("tesseract") && modelResult != page.modelResults.end()) {
      stale = modelResult->second.geometryKey != geometryKey;
    } else if (activeModel == QStringLiteral("tesseract") && !page.paragraphs.isEmpty()) {
      stale = page.geometryKey != geometryKey;
    }
    view->setParagraphs(&visible, rasterSize, stale);
    const QSignalBlocker guard(paragraphs);
    paragraphs->clear();
    for (int i = 0; i < visible.size(); ++i) {
      paragraphs->addItem(tr("Paragraph %1").arg(i + 1));
    }
    paragraphs->setCurrentIndex(visible.isEmpty() || index < 0 ? -1 : std::clamp(index, 0, int(visible.size()) - 1));
    select(paragraphs->currentIndex());
  }

  void select(int p) {
    const QList<Paragraph>& visible = activeParagraphs();
    const QSignalBlocker guard(words);
    view->paragraph = p;
    view->line = view->word = -1;
    words->clear();
    if (p >= 0 && p < visible.size()) {
      for (const Line& line : visible[p].lines) {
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
    if (activeModel != QStringLiteral("tesseract")) {
      return {};
    }
    if (view->paragraph >= 0 && !page.paragraphs[view->paragraph].languageOverride.isEmpty()) {
      return page.paragraphs[view->paragraph].languageOverride;
    }
    return project;
  }

  void refresh() {
    const QList<Paragraph>& visible = activeParagraphs();
    const bool selected = view->paragraph >= 0 && view->paragraph < visible.size();
    paragraphs->setEnabled(selected);
    editWord->setEnabled(manualEditingEnabled && activeModel == QStringLiteral("tesseract") && !page.confirmed
                         && view->word >= 0);
    splitParagraph->setEnabled(manualEditingEnabled && activeModel == QStringLiteral("tesseract") && !page.confirmed
                               && (view->line > 0 || view->word > 0));
    compare->setEnabled(!page.paragraphs.isEmpty() || !activeParagraphs().isEmpty());
    emit owner.selectionChanged(view->paragraph, activeModel);
    view->viewport()->update();
  }

  void publishPageContext() {
    emit owner.pageControlsChanged(page, project, installed, view->paragraph, activeModel, hasImage, statusMessage);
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
    if (!manualEditingEnabled || activeModel != QStringLiteral("tesseract") || page.confirmed || view->word < 0) {
      return;
    }
    input(tr("Correct word"), tr("Text:"), page.paragraphs[view->paragraph].lines[view->line].words[view->word].text,
          [this](const QString& value) { replaceSelectedWord(value); });
  }

  void replaceSelectedWord(const QString& value) {
    if (!manualEditingEnabled || activeModel != QStringLiteral("tesseract") || page.confirmed || view->paragraph < 0
        || view->line < 0 || view->word < 0) {
      return;
    }
    replaceWordAt(view->paragraph, view->line, view->word, value);
  }

  void replaceWordAt(const int paragraph,
                     const int lineIndex,
                     const int wordIndex,
                     const QString& value,
                     const bool fromConsensus = false) {
    if ((!manualEditingEnabled && !fromConsensus) || page.confirmed || paragraph < 0
        || paragraph >= page.paragraphs.size() || lineIndex < 0 || lineIndex >= page.paragraphs[paragraph].lines.size()
        || wordIndex < 0 || wordIndex >= page.paragraphs[paragraph].lines[lineIndex].words.size()) {
      return;
    }
    Line& line = page.paragraphs[paragraph].lines[lineIndex];
    QString& old = line.words[wordIndex].text;
    if (old != value) {
      old = value;
      if (activeModel == QStringLiteral("tesseract") && paragraph == view->paragraph && lineIndex == view->line) {
        auto* row = words->topLevelItem(lineIndex);
        if (row && row->child(wordIndex)) {
          row->child(wordIndex)->setText(0, value);
          QStringList text;
          for (const auto& word : line.words) {
            text.append(word.text);
          }
          row->setText(0, text.join(' '));
        }
      }
      changed();
    }
  }

  struct WordPosition {
    int paragraph = -1;
    int line = -1;
    int word = -1;
  };

  std::optional<WordPosition> editableWordSelection() const {
    const QList<Paragraph>& visible = activeParagraphs();
    if (view->paragraph < 0 || view->paragraph >= visible.size() || view->line < 0
        || view->line >= visible[view->paragraph].lines.size() || view->word < 0
        || view->word >= visible[view->paragraph].lines[view->line].words.size()) {
      return std::nullopt;
    }
    if (activeModel == QStringLiteral("tesseract")) {
      return WordPosition{view->paragraph, view->line, view->word};
    }

    const QRect source = visible[view->paragraph].lines[view->line].words[view->word].box;
    std::optional<WordPosition> best;
    double bestScore = 0.25;
    bool ambiguous = false;
    for (int p = 0; p < page.paragraphs.size(); ++p) {
      for (int l = 0; l < page.paragraphs[p].lines.size(); ++l) {
        for (int w = 0; w < page.paragraphs[p].lines[l].words.size(); ++w) {
          const double score = overlapRatio(source, page.paragraphs[p].lines[l].words[w].box);
          if (score > bestScore) {
            bestScore = score;
            best = WordPosition{p, l, w};
            ambiguous = false;
          } else if (best && std::abs(score - bestScore) < 1e-6) {
            ambiguous = true;
          }
        }
      }
    }
    return ambiguous ? std::nullopt : best;
  }

  void compareResults() {
    auto* dialog = new QDialog(&owner);
    dialog->setObjectName(QStringLiteral("documentOcrComparisonDialog"));
    dialog->setWindowTitle(tr("Compare OCR results"));
    dialog->resize(1050, 620);
    auto* layout = new QVBoxLayout(dialog);
    auto* description = new QLabel(
        tr("Yellow: differences between OCR engines. Blue: differences between the Tesseract original and current "
           "page text. Words are compared by overlapping boxes; different segmentation may produce additional "
           "highlights."),
        dialog);
    description->setWordWrap(true);
    layout->addWidget(description);
    auto* columns = new QSplitter(dialog);
    layout->addWidget(columns, 1);
    const auto addColumn = [columns](const QString& title, const QString& name, const ComparisonText& text) {
      auto* panel = new QWidget(columns);
      auto* column = new QVBoxLayout(panel);
      auto* label = new QLabel(title, panel);
      label->setWordWrap(true);
      column->addWidget(label);
      auto* edit = new QPlainTextEdit(panel);
      edit->setObjectName(name);
      edit->setReadOnly(true);
      edit->setPlainText(text.text);
      column->addWidget(edit);
      columns->addWidget(panel);
      return edit;
    };

    const auto original = page.modelResults.find(QStringLiteral("tesseract"));
    QString alternativeModelId = activeModel;
    if (alternativeModelId == QStringLiteral("tesseract")) {
      const auto doctr = page.modelResults.find(QStringLiteral("doctr"));
      const auto pero = page.modelResults.find(QStringLiteral("pero"));
      alternativeModelId
          = doctr != page.modelResults.end() && !doctr->second.paragraphs.isEmpty() ? QStringLiteral("doctr")
            : pero != page.modelResults.end() && !pero->second.paragraphs.isEmpty() ? QStringLiteral("pero")
                                                                                    : QStringLiteral("doctr");
    }
    const auto alternative = page.modelResults.find(alternativeModelId);
    const QString alternativeModelName = alternativeModelId == QStringLiteral("pero")
                                             ? outputModelName(OutputModel::Pero)
                                             : outputModelName(OutputModel::DocTR);
    const bool originalAvailable = original != page.modelResults.end() && !original->second.paragraphs.isEmpty();
    const bool alternativeAvailable
        = alternative != page.modelResults.end() && !alternative->second.paragraphs.isEmpty();
    const bool originalCurrent = originalAvailable && original->second.geometryKey == geometryKey;
    const bool alternativeCurrent = alternativeAvailable && alternative->second.geometryKey == geometryKey;
    const ComparisonText originalText
        = originalAvailable ? comparisonText(original->second.paragraphs) : ComparisonText{};
    const ComparisonText alternativeText
        = alternativeAvailable ? comparisonText(alternative->second.paragraphs) : ComparisonText{};
    const ComparisonText editedText = comparisonText(outputParagraphs(page));
    QFile chandraFile(chandraMarkdownPath);
    QString chandraMarkdown;
    QString chandraStatus;
    bool chandraLoaded = false;
    bool chandraCurrent = false;
    if (chandraMarkdownPath.isEmpty()) {
      chandraStatus = tr("Chandra Markdown is unavailable for this page.");
    } else if (!chandraFile.exists()) {
      chandraStatus = tr("Chandra Markdown not found: %1").arg(chandraMarkdownPath);
    } else if (!chandraFile.open(QIODevice::ReadOnly)) {
      chandraStatus = tr("Could not read Chandra Markdown: %1").arg(chandraFile.errorString());
    } else {
      chandraMarkdown = QString::fromUtf8(chandraFile.readAll());
      if (chandraFile.error() == QFileDevice::NoError) {
        chandraLoaded = true;
        const auto chandra = page.modelResults.find(QStringLiteral("chandra"));
        chandraCurrent = !geometryKey.isEmpty() && chandra != page.modelResults.end()
                         && chandra->second.geometryKey == geometryKey && chandra->second.markdown == chandraMarkdown;
        chandraStatus = chandraCurrent
                            ? tr("Loaded current Chandra Markdown.")
                            : tr("Chandra Markdown is unverified or outdated; context suggestions are disabled.");
      } else {
        chandraMarkdown.clear();
        chandraStatus = tr("Could not read Chandra Markdown: %1").arg(chandraFile.errorString());
      }
    }
    auto* originalView = addColumn(
        originalAvailable ? (originalCurrent ? tr("Tesseract original") : tr("Tesseract original (outdated)"))
                          : tr("Tesseract original not available"),
        QStringLiteral("documentOcrCompareTesseract"), originalText);
    const QString alternativeTitle = alternativeAvailable
                                         ? (alternativeCurrent ? tr("%1 original").arg(alternativeModelName)
                                                               : tr("%1 original (outdated)").arg(alternativeModelName))
                                         : tr("%1 original not available").arg(alternativeModelName);
    const QString alternativeObjectName = alternativeModelId == QStringLiteral("pero")
                                              ? QStringLiteral("documentOcrComparePero")
                                              : QStringLiteral("documentOcrCompareDoctr");
    auto* alternativeView = addColumn(alternativeTitle, alternativeObjectName, alternativeText);
    auto* editedView
        = addColumn(tr("Current page text (used for PDF)"), QStringLiteral("documentOcrCompareEdited"), editedText);
    if (chandraLoaded) {
      addColumn(tr("Chandra Markdown"), QStringLiteral("documentOcrCompareChandra"),
                ComparisonText{chandraMarkdown, {}, {}, {}});
    }

    QList<QTextEdit::ExtraSelection> originalHighlights;
    QList<QTextEdit::ExtraSelection> alternativeHighlights;
    QList<QTextEdit::ExtraSelection> editedHighlights;
    std::vector<bool> leftDifferent;
    std::vector<bool> rightDifferent;
    bool tooLarge = false;
    if (originalCurrent && alternativeCurrent) {
      if (comparisonDifferences(originalText, alternativeText, leftDifferent, rightDifferent)) {
        addHighlights(originalView, originalText, leftDifferent, QColor(QStringLiteral("#fff0a8")), originalHighlights);
        addHighlights(alternativeView, alternativeText, rightDifferent, QColor(QStringLiteral("#fff0a8")),
                      alternativeHighlights);
      } else {
        tooLarge = true;
      }
    }
    if (originalCurrent) {
      if (comparisonDifferences(originalText, editedText, leftDifferent, rightDifferent)) {
        addHighlights(originalView, originalText, leftDifferent, QColor(QStringLiteral("#bde6ff")), originalHighlights);
        addHighlights(editedView, editedText, rightDifferent, QColor(QStringLiteral("#bde6ff")), editedHighlights);
      } else {
        tooLarge = true;
      }
    }
    originalView->setExtraSelections(originalHighlights);
    alternativeView->setExtraSelections(alternativeHighlights);
    editedView->setExtraSelections(editedHighlights);
    if (tooLarge) {
      auto* warning
          = new QLabel(tr("Some differences are not highlighted because too many word boxes need comparison."), dialog);
      warning->setObjectName(QStringLiteral("documentOcrComparisonWarning"));
      warning->setWordWrap(true);
      layout->addWidget(warning);
    }

    const QList<Paragraph>& selectedParagraphs = activeParagraphs();
    const Word* selectedModelWord = nullptr;
    if (view->paragraph >= 0 && view->paragraph < selectedParagraphs.size() && view->line >= 0
        && view->line < selectedParagraphs[view->paragraph].lines.size() && view->word >= 0
        && view->word < selectedParagraphs[view->paragraph].lines[view->line].words.size()) {
      selectedModelWord = &selectedParagraphs[view->paragraph].lines[view->line].words[view->word];
    }
    const std::optional<WordPosition> editableSelection = editableWordSelection();
    const QString target = editableSelection ? page.paragraphs[editableSelection->paragraph]
                                                   .lines[editableSelection->line]
                                                   .words[editableSelection->word]
                                                   .text
                                             : QString();
    auto* targetLabel
        = new QLabel(editableSelection ? tr("Selected editable word: %1").arg(target)
                                       : tr("Select a Tesseract word to compare it with %1.").arg(alternativeModelName),
                     dialog);
    targetLabel->setObjectName(QStringLiteral("documentOcrComparisonTarget"));
    targetLabel->setTextFormat(Qt::PlainText);
    targetLabel->setWordWrap(true);
    targetLabel->setVisible(manualEditingEnabled);
    layout->addWidget(targetLabel);
    QStringList readings;
    std::optional<ConsensusReading> consensus;
    const auto selectedResult = page.modelResults.find(activeModel);
    const bool selectedCurrent
        = !geometryKey.isEmpty()
          && (activeModel == QStringLiteral("tesseract")
                  ? page.geometryKey == geometryKey
                        && (selectedResult == page.modelResults.end()
                            || selectedResult->second.geometryKey == geometryKey)
                  : selectedResult != page.modelResults.end() && selectedResult->second.geometryKey == geometryKey);
    if (selectedModelWord && selectedCurrent && !selectedModelWord->box.isEmpty()) {
      const auto paragraphsForModel = [this](const QString& model) -> const QList<Paragraph>* {
        const auto result = page.modelResults.find(model);
        if (result != page.modelResults.end() && result->second.geometryKey == geometryKey
            && !result->second.paragraphs.isEmpty()) {
          return &result->second.paragraphs;
        }
        return nullptr;
      };
      const auto matchingText
          = [](const QList<Paragraph>* paragraphs, const QRect& targetBox) -> std::optional<QString> {
        if (!paragraphs) {
          return std::nullopt;
        }
        std::optional<QString> best;
        double bestScore = 0.25;
        bool ambiguous = false;
        for (const Paragraph& paragraph : *paragraphs) {
          for (const Line& line : paragraph.lines) {
            for (const Word& word : line.words) {
              const double score = overlapRatio(targetBox, word.box);
              if (score > bestScore) {
                best = word.text;
                bestScore = score;
                ambiguous = false;
              } else if (best && std::abs(score - bestScore) < 1e-6) {
                ambiguous = true;
              }
            }
          }
        }
        return ambiguous ? std::nullopt : best;
      };
      for (const QString& model : {QStringLiteral("tesseract"), QStringLiteral("doctr"), QStringLiteral("pero")}) {
        const auto reading = matchingText(paragraphsForModel(model), selectedModelWord->box);
        if (reading && !reading->isEmpty()) {
          readings.append(*reading);
        }
      }

      QStringList contextBefore;
      QStringList contextAfter;
      const QList<Paragraph>* contextParagraphs = paragraphsForModel(QStringLiteral("tesseract"));
      if (!contextParagraphs && page.geometryKey == geometryKey && !page.paragraphs.isEmpty()) {
        contextParagraphs = &page.paragraphs;
      }
      if (contextParagraphs) {
        const ComparisonText context = comparisonText(*contextParagraphs);
        const auto targetIndex = [&]() -> std::optional<qsizetype> {
          qsizetype bestIndex = -1;
          double bestScore = 0.25;
          bool ambiguous = false;
          for (qsizetype index = 0; index < context.boxes.size(); ++index) {
            const double score = overlapRatio(selectedModelWord->box, context.boxes[index]);
            if (score > bestScore) {
              bestIndex = index;
              bestScore = score;
              ambiguous = false;
            } else if (bestIndex >= 0 && std::abs(score - bestScore) < 1e-6) {
              ambiguous = true;
            }
          }
          return ambiguous || bestIndex < 0 ? std::nullopt : std::optional<qsizetype>(bestIndex);
        }();
        if (targetIndex) {
          for (qsizetype index = std::max<qsizetype>(0, *targetIndex - 3); index < *targetIndex; ++index) {
            contextBefore.append(context.words[index]);
          }
          for (qsizetype index = *targetIndex + 1; index < std::min(context.words.size(), *targetIndex + 4); ++index) {
            contextAfter.append(context.words[index]);
          }
        }
      }
      consensus = resolveConsensusReading(readings, contextBefore, contextAfter,
                                          chandraCurrent && readings.size() == 3 ? chandraMarkdown : QString());
    }
    QString consensusMessage;
    if (!selectedModelWord) {
      consensusMessage = tr("Select an OCR word to calculate a consensus suggestion.");
    } else if (!selectedCurrent) {
      consensusMessage = tr("The selected OCR result is outdated; recognize this page again.");
    } else if (consensus && consensus->source == ConsensusSource::OcrMajority) {
      consensusMessage = tr("OCR majority suggestion: %1 (%2 of %3 engines agree).")
                             .arg(consensus->text)
                             .arg(consensus->votes)
                             .arg(readings.size());
    } else if (consensus) {
      consensusMessage = tr("Chandra context suggestion: %1 (no OCR majority).").arg(consensus->text);
    } else if (chandraCurrent && readings.size() < 3) {
      consensusMessage = tr("Chandra context needs current Tesseract, docTR, and PERO readings for this word.");
    } else if (chandraCurrent) {
      consensusMessage = tr("No OCR majority or unique Chandra context match was found.");
    } else {
      consensusMessage = tr("No OCR majority; %1").arg(chandraStatus);
    }
    auto* consensusLabel = new QLabel(consensusMessage, dialog);
    consensusLabel->setObjectName(QStringLiteral("documentOcrConsensusSuggestion"));
    consensusLabel->setTextFormat(Qt::PlainText);
    consensusLabel->setWordWrap(true);
    layout->addWidget(consensusLabel);
    auto* chandraStatusLabel = new QLabel(chandraStatus, dialog);
    chandraStatusLabel->setObjectName(QStringLiteral("documentOcrChandraStatus"));
    chandraStatusLabel->setTextFormat(Qt::PlainText);
    chandraStatusLabel->setWordWrap(true);
    layout->addWidget(chandraStatusLabel);
    auto* actions = new QHBoxLayout;
    layout->addLayout(actions);
    const bool outputUsesEditableText
        = !geometryKey.isEmpty() && page.geometryKey == geometryKey && !page.stale
          && (page.outputModel ? *page.outputModel == OutputModel::Tesseract && page.model.startsWith("tesseract")
                               : outputModelForPage(page) == OutputModel::Tesseract);
    auto* applyConsensus = new QPushButton(tr("Apply consensus suggestion"), dialog);
    applyConsensus->setObjectName(QStringLiteral("documentOcrApplyConsensus"));
    applyConsensus->setEnabled(consensus.has_value() && editableSelection.has_value() && !page.confirmed
                               && outputUsesEditableText);
    if (consensus && !outputUsesEditableText) {
      applyConsensus->setToolTip(
          tr("Select current Tesseract output text before applying this suggestion to the PDF."));
    }
    actions->addWidget(applyConsensus);
    auto* apply = new QPushButton(tr("Replace selected word with %1 selection").arg(alternativeModelName), dialog);
    apply->setObjectName(alternativeModelId == QStringLiteral("pero") ? QStringLiteral("documentOcrApplyPeroWord")
                                                                      : QStringLiteral("documentOcrApplyDoctrWord"));
    apply->setVisible(manualEditingEnabled);
    actions->addWidget(apply);
    auto* close = new QPushButton(tr("Close"), dialog);
    actions->addWidget(close);
    const auto updateApply = [this, apply, alternativeView, editableSelection, alternativeCurrent] {
      const QString text = alternativeView->textCursor().selectedText();
      const bool singleWord
          = !text.isEmpty() && std::none_of(text.cbegin(), text.cend(), [](QChar c) { return c.isSpace(); });
      apply->setEnabled(manualEditingEnabled && editableSelection.has_value() && alternativeCurrent && !page.confirmed
                        && singleWord);
    };
    connect(alternativeView, &QPlainTextEdit::selectionChanged, dialog, updateApply);
    connect(applyConsensus, &QPushButton::clicked, dialog,
            [this, dialog, editableSelection, consensus, outputUsesEditableText] {
              if (editableSelection && consensus && outputUsesEditableText) {
                replaceWordAt(editableSelection->paragraph, editableSelection->line, editableSelection->word,
                              consensus->text, true);
              }
              dialog->accept();
            });
    connect(apply, &QPushButton::clicked, dialog, [this, dialog, alternativeView, editableSelection] {
      if (editableSelection) {
        replaceWordAt(editableSelection->paragraph, editableSelection->line, editableSelection->word,
                      alternativeView->textCursor().selectedText());
      }
      dialog->accept();
    });
    connect(close, &QPushButton::clicked, dialog, &QDialog::accept);
    updateApply();
    open(dialog);
  }

  void splitAtSelection() {
    if (!manualEditingEnabled || activeModel != QStringLiteral("tesseract") || page.confirmed) {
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
    publishPageContext();
    emit owner.edited(page);
  }

  Editor& owner;
  Page page;
  PageId displayedPageId;
  const QList<Paragraph> emptyParagraphs;
  QByteArray geometryKey;
  QString chandraMarkdownPath;
  QString project;
  QStringList installed;
  QString statusMessage;
  bool hasImage = false;
  QPointer<QDialog> activeDialog;
  PageView* view;
  QComboBox* modelSelector = new QComboBox;
  QComboBox* paragraphs = new QComboBox;
  QTreeWidget* words = new QTreeWidget;
  QPushButton* editWord;
  QPushButton* splitParagraph;
  QPushButton* compare;
  QString activeModel{QStringLiteral("tesseract")};
  static constexpr bool manualEditingEnabled = false;
};

Editor::Editor(QWidget* parent) : QWidget(parent), m_impl(std::make_unique<Impl>(*this)) {}
Editor::~Editor() = default;

void Editor::display(const QImage& image,
                     const Page& page,
                     const QByteArray& geometryKey,
                     const QString& projectLanguages,
                     const QStringList& installedLanguages,
                     const QString& status,
                     const QString& chandraMarkdownPath,
                     const PageId& pageId) {
  m_impl->load(image, page, geometryKey, projectLanguages, installedLanguages, status, chandraMarkdownPath, pageId);
}

void Editor::refreshChandraPage(const PageId& pageId, const Page& page, const QByteArray& geometryKey) {
  m_impl->refreshChandraPage(pageId, page, geometryKey);
}

void Editor::editProjectLanguages() {
  m_impl->editProjectLanguages();
}

void Editor::setActiveModel(const QString& model) {
  m_impl->setActiveModel(model);
}

void Editor::recognizePageFromOptions() {
  m_impl->recognizePageFromOptions();
}

void Editor::recognizeDoctrFromOptions() {
  m_impl->recognizeDoctrFromOptions();
}

void Editor::recognizePeroFromOptions() {
  m_impl->recognizePeroFromOptions();
}

void Editor::editSelectedParagraphLanguages() {
  m_impl->editSelectedParagraphLanguages();
}

void Editor::recognizeSelectedParagraph() {
  m_impl->recognizeSelectedParagraph();
}

void Editor::setPageConfirmed(const bool confirmed) {
  m_impl->setPageConfirmed(confirmed);
}

}  // namespace document_ocr
