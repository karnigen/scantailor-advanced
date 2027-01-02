// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "Editor.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QColor>
#include <QColorDialog>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFont>
#include <QFontMetricsF>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QInputDialog>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSlider>
#include <QSplitter>
#include <QStandardItemModel>
#include <QTextEdit>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWidgetAction>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <vector>

#include <core/ApplicationSettings.h>

#include "Model.h"

namespace document_ocr {
namespace {
class ClickableLabel : public QLabel {
 public:
  using QLabel::QLabel;

  void setClickHandler(std::function<void()> handler) { m_clickHandler = std::move(handler); }

 protected:
  void mousePressEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton && m_clickHandler) {
      m_clickHandler();
      event->accept();
      return;
    }
    QLabel::mousePressEvent(event);
  }

 private:
  std::function<void()> m_clickHandler;
};

struct CompareTarget {
  QString model;
  QString text;
  QRect box;
  QSize rasterSize;
};

class PageView : public QGraphicsView {
 public:
  PageView() {
    m_outputTextOffsetRatio = ApplicationSettings::getInstance().getDocumentOcrOutputTextOffsetRatio();
    setScene(new QGraphicsScene(this));
    m_imageItem = scene()->addPixmap(QPixmap());
    setObjectName(QStringLiteral("documentOcrPageView"));
    setDragMode(ScrollHandDrag);
    setTransformationAnchor(AnchorUnderMouse);
    setRenderHint(QPainter::SmoothPixmapTransform);
    setAccessibleName(Editor::tr("Corrected source page"));
    setToolTip(
        Editor::tr("Click an OCR paragraph or word to select it.\n"
                   "Drag to pan the page and overlay.\n"
                   "Hold Ctrl and drag an overlaid word to move only the text overlay.\n"
                   "Use the wheel to zoom."));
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

  void setParagraphs(const QList<Paragraph>* paragraphs,
                     const QString& model,
                     const QSize& rasterSize,
                     const bool stale) {
    m_paragraphs = paragraphs;
    m_ocrModel = model;
    m_ocrRasterSize = rasterSize;
    m_stale = stale;
    viewport()->update();
  }

  void setOutputText(QList<Paragraph> paragraphs, const QString& model, const QSize& rasterSize) {
    m_outputText = std::move(paragraphs);
    m_outputModel = model;
    m_outputRasterSize = rasterSize;
    viewport()->update();
  }

  void setOutputTextVisible(const bool visible) {
    m_outputTextVisible = visible && !m_outputText.isEmpty();
    viewport()->update();
  }

  void setOutputTextStyle(const QColor& color, const qreal opacity) {
    m_outputTextColor = color;
    m_outputTextOpacity = std::clamp(opacity, 0.0, 1.0);
    viewport()->update();
  }

  void resetOutputTextOffset() {
    m_outputTextOffsetRatio = {};
    ApplicationSettings::getInstance().setDocumentOcrOutputTextOffsetRatio(m_outputTextOffsetRatio);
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
  std::function<void(const CompareTarget&)> compareWord;

 protected:
  void drawForeground(QPainter* painter, const QRectF& exposed) override {
    if (!m_stale && m_paragraphs) {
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
    if (m_outputTextVisible && !m_outputText.isEmpty()) {
      painter->save();
      painter->setOpacity(m_outputTextOpacity);
      painter->setPen(m_outputTextColor);
      for (const Paragraph& para : m_outputText) {
        for (const Line& line : para.lines) {
          for (const Word& word : line.words) {
            QRectF box(scaleRectForRaster(word.box, m_outputRasterSize, m_currentRasterSize));
            box.translate(outputTextOffsetInScene());
            if (box.isEmpty() || !exposed.intersects(box)) {
              continue;
            }
            QFont font = painter->font();
            font.setPixelSize(std::max(1, qRound(box.height() * 0.8)));
            const QFontMetricsF metrics(font);
            const qreal naturalWidth = metrics.horizontalAdvance(word.text);
            if (naturalWidth <= 0) {
              continue;
            }
            painter->setFont(font);
            const qreal availableWidth = std::max(1.0, box.width() - 1.0);
            const qreal horizontalScale = naturalWidth > availableWidth ? availableWidth / naturalWidth : 1.0;
            const qreal baseline = box.top() + (box.height() - metrics.height()) / 2 + metrics.ascent();
            painter->save();
            painter->translate(box.left(), baseline);
            painter->scale(horizontalScale, 1.0);
            painter->drawText(QPointF(), word.text);
            painter->restore();
          }
        }
      }
      painter->restore();
    }
  }

  void mousePressEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton) {
      m_press = event->position().toPoint();
      m_dragged = false;
      if (m_outputTextVisible && event->modifiers().testFlag(Qt::ControlModifier)
          && outputTextAt(mapToScene(m_press))) {
        m_movingOutputText = true;
        m_outputTextDragStart = mapToScene(m_press);
        m_outputTextOffsetRatioAtDrag = m_outputTextOffsetRatio;
        event->accept();
        return;
      }
    }
    m_movingOutputText = false;
    QGraphicsView::mousePressEvent(event);
  }

  void mouseMoveEvent(QMouseEvent* event) override {
    if (m_movingOutputText) {
      const QPoint position = event->position().toPoint();
      if ((position - m_press).manhattanLength() >= QApplication::startDragDistance()
          && !m_currentRasterSize.isEmpty()) {
        m_dragged = true;
        const QPointF sceneDelta = mapToScene(position) - m_outputTextDragStart;
        m_outputTextOffsetRatio
            = m_outputTextOffsetRatioAtDrag
              + QPointF(sceneDelta.x() / m_currentRasterSize.width(), sceneDelta.y() / m_currentRasterSize.height());
        viewport()->update();
      }
      event->accept();
      return;
    }
    if ((event->position().toPoint() - m_press).manhattanLength() >= QApplication::startDragDistance()) {
      m_dragged = true;
    }
    QGraphicsView::mouseMoveEvent(event);
  }

  void mouseReleaseEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton && m_movingOutputText) {
      if (m_dragged) {
        ApplicationSettings::getInstance().setDocumentOcrOutputTextOffsetRatio(m_outputTextOffsetRatio);
      }
      m_movingOutputText = false;
      event->accept();
      return;
    }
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

  void contextMenuEvent(QContextMenuEvent* event) override {
    const QPointF point = mapToScene(event->pos());
    std::optional<CompareTarget> target = outputTextWordAt(point);
    int selectedParagraph = -1;
    int selectedLine = -1;
    int selectedWord = -1;
    if (!target && m_paragraphs && !m_stale) {
      for (int p = 0; p < m_paragraphs->size() && !target; ++p) {
        const Paragraph& paragraph = m_paragraphs->at(p);
        for (int l = 0; l < paragraph.lines.size() && !target; ++l) {
          const Line& line = paragraph.lines[l];
          for (int w = 0; w < line.words.size(); ++w) {
            const Word& word = line.words[w];
            if (scaledBox(word.box).contains(point.toPoint())) {
              target = CompareTarget{m_ocrModel, word.text, word.box, m_ocrRasterSize};
              selectedParagraph = p;
              selectedLine = l;
              selectedWord = w;
              break;
            }
          }
        }
      }
    }
    if (!target) {
      QGraphicsView::contextMenuEvent(event);
      return;
    }
    if (selectedParagraph >= 0 && selected) {
      selected(selectedParagraph, selectedLine, selectedWord);
    }
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("documentOcrWordContextMenu"));
    auto* inspect = menu.addAction(Editor::tr("Compare this word across OCR…"));
    inspect->setObjectName(QStringLiteral("documentOcrCompareSelectedWord"));
    connect(inspect, &QAction::triggered, &menu, [this, target] {
      if (compareWord) {
        compareWord(*target);
      }
    });
    menu.exec(event->globalPos());
    event->accept();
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
  QPointF outputTextOffsetInScene() const {
    return QPointF(m_outputTextOffsetRatio.x() * m_currentRasterSize.width(),
                   m_outputTextOffsetRatio.y() * m_currentRasterSize.height());
  }

  bool outputTextAt(const QPointF& point) const {
    for (const Paragraph& para : m_outputText) {
      for (const Line& line : para.lines) {
        for (const Word& word : line.words) {
          QRectF box(scaleRectForRaster(word.box, m_outputRasterSize, m_currentRasterSize));
          box.translate(outputTextOffsetInScene());
          if (box.contains(point)) {
            return true;
          }
        }
      }
    }
    return false;
  }

  std::optional<CompareTarget> outputTextWordAt(const QPointF& point) const {
    if (!m_outputTextVisible) {
      return std::nullopt;
    }
    for (const Paragraph& paragraph : m_outputText) {
      for (const Line& line : paragraph.lines) {
        for (const Word& word : line.words) {
          QRect box(scaleRectForRaster(word.box, m_outputRasterSize, m_currentRasterSize));
          box.translate(outputTextOffsetInScene().toPoint());
          if (box.contains(point.toPoint())) {
            return CompareTarget{m_outputModel, word.text, word.box, m_outputRasterSize};
          }
        }
      }
    }
    return std::nullopt;
  }

  QGraphicsPixmapItem* m_imageItem = nullptr;
  const QList<Paragraph>* m_paragraphs = nullptr;
  QList<Paragraph> m_outputText;
  QString m_ocrModel;
  QString m_outputModel;
  QSize m_outputRasterSize;
  QColor m_outputTextColor{Qt::blue};
  qreal m_outputTextOpacity = 0.65;
  QPointF m_outputTextOffsetRatio;
  QPointF m_outputTextDragStart;
  QPointF m_outputTextOffsetRatioAtDrag;
  qint64 m_imageKey = 0;
  QSize m_ocrRasterSize;
  QSize m_currentRasterSize;
  QPoint m_press;
  bool m_fit = true;
  bool m_dragged = false;
  bool m_outputTextVisible = false;
  bool m_movingOutputText = false;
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

struct ComparisonMatch {
  int first;
  int last;
  bool unambiguous;
};

bool hasLineBreak(const ComparisonText& text, int before) {
  return before >= 0 && before + 1 < text.ranges.size() && text.ranges[before + 1].first > text.ranges[before].second
         && text.text.at(text.ranges[before].second) == QLatin1Char('\n');
}

bool isLineHyphen(QChar character) {
  return character == QLatin1Char('-') || character == QChar(0x2010) || character == QChar(0x00ad);
}

QString withoutLineHyphen(const QString& text) {
  return !text.isEmpty() && isLineHyphen(text.back()) ? text.chopped(1) : text;
}

struct LineEndReading {
  QString text;
  int first;
  int last;
};

std::optional<LineEndReading> lineEndReading(const ComparisonText& output, const ComparisonText& model, int index) {
  if (!hasLineBreak(output, index)) {
    return std::nullopt;
  }
  const QString stem = withoutLineHyphen(output.words[index]);
  if (stem.isEmpty() || !std::all_of(stem.cbegin(), stem.cend(), [](QChar character) { return character.isLetter(); })
      || !output.words[index + 1].front().isLower()) {
    return std::nullopt;
  }
  const auto overlapsOtherWord = [&](const QRect& box, int selected) {
    for (int i = 0; i < output.boxes.size(); ++i) {
      if (i != selected && overlapRatio(output.boxes[i], box) >= 0.2) {
        return true;
      }
    }
    return false;
  };
  std::optional<LineEndReading> result;
  for (int i = 0; i + 1 < model.words.size(); ++i) {
    if (withoutLineHyphen(model.words[i]) != stem || overlapRatio(output.boxes[index], model.boxes[i]) < 0.8
        || overlapsOtherWord(model.boxes[i], index)) {
      continue;
    }
    int last = i;
    QString text = model.words[i];
    if (text == stem && !hasLineBreak(model, i) && hasLineBreak(model, i + 1) && model.words[i + 1].size() == 1
        && isLineHyphen(model.words[i + 1].front())) {
      last = i + 1;
      if (overlapsOtherWord(model.boxes[last], index)) {
        continue;
      }
      text += model.words[last];
    }
    if ((text == stem && output.words[index] == stem) || !hasLineBreak(model, last)
        || model.words[last + 1] != output.words[index + 1]
        || overlapRatio(output.boxes[index + 1], model.boxes[last + 1]) < 0.8
        || overlapsOtherWord(model.boxes[last + 1], index + 1)) {
      continue;
    }
    if (result) {
      return std::nullopt;
    }
    result = LineEndReading{text, i, last};
  }
  return result;
}

std::optional<QPair<int, int>> joinedWordRange(const ComparisonText& output,
                                               const ComparisonText& model,
                                               int outputIndex,
                                               int modelIndex) {
  const QString& text = model.words[modelIndex];
  if (text.contains(QLatin1Char('\n'))) {
    return std::nullopt;
  }
  static const QRegularExpression tokenExpression(QStringLiteral("\\S+"));
  QList<QRegularExpressionMatch> tokens;
  auto matches = tokenExpression.globalMatch(text);
  while (matches.hasNext()) {
    tokens.append(matches.next());
  }
  if (tokens.size() < 2 || tokens.size() > 3) {
    return std::nullopt;
  }
  QList<int> outputIndexes;
  QRect outputBox;
  const QRect& modelBox = model.boxes[modelIndex];
  for (int i = 0; i < output.boxes.size(); ++i) {
    if (overlapRatio(output.boxes[i], modelBox) < 0.2) {
      continue;
    }
    if ((!outputIndexes.isEmpty()
         && (i != outputIndexes.last() + 1
             || output.text
                    .mid(output.ranges[outputIndexes.last()].second,
                         output.ranges[i].first - output.ranges[outputIndexes.last()].second)
                    .contains(QLatin1Char('\n'))))
        || overlapRatio(output.boxes[i], modelBox) < 0.8) {
      return std::nullopt;
    }
    outputIndexes.append(i);
    outputBox |= output.boxes[i];
  }
  if (outputIndexes.size() != tokens.size()) {
    return std::nullopt;
  }
  const QRect overlap = outputBox.intersected(modelBox);
  const double area = double(overlap.width()) * overlap.height();
  if (overlap.isEmpty() || area < 0.8 * outputBox.width() * outputBox.height()
      || area < 0.8 * modelBox.width() * modelBox.height()) {
    return std::nullopt;
  }
  int selected = -1;
  for (int i = 0; i < outputIndexes.size(); ++i) {
    if (outputIndexes[i] == outputIndex) {
      selected = i;
    } else if (output.words[outputIndexes[i]] != tokens[i].captured()) {
      return std::nullopt;
    }
  }
  if (selected < 0) {
    return std::nullopt;
  }
  return QPair<int, int>{model.ranges[modelIndex].first + int(tokens[selected].capturedStart()),
                         model.ranges[modelIndex].first + int(tokens[selected].capturedEnd())};
}

std::optional<ComparisonMatch> comparisonMatch(const ComparisonText& output,
                                               const ComparisonText& model,
                                               int outputIndex,
                                               int outputCount) {
  QRect target;
  for (int i = outputIndex; i < outputIndex + outputCount; ++i) {
    target |= output.boxes[i];
  }
  if (target.isEmpty()) {
    return std::nullopt;
  }
  int first = -1;
  int last = -1;
  QRect matchedBox;
  for (int i = 0; i < model.boxes.size(); ++i) {
    const QRect& box = model.boxes[i];
    const QRect overlap = target.intersected(box);
    if (box.isEmpty() || overlap.isEmpty() || overlap.width() < 0.25 * std::min(target.width(), box.width())
        || overlap.height() < 0.5 * std::min(target.height(), box.height())) {
      continue;
    }
    if (first < 0) {
      first = i;
    } else if (i != last + 1 || i - first >= 3
               || model.text.mid(model.ranges[last].second, model.ranges[i].first - model.ranges[last].second)
                      .contains(QLatin1Char('\n'))) {
      return std::nullopt;
    }
    last = i;
    matchedBox |= box;
  }
  if (first < 0) {
    return std::nullopt;
  }
  const QRect overlap = target.intersected(matchedBox);
  bool unambiguous = overlapRatio(target, matchedBox) >= 0.8;
  for (int i = 0; unambiguous && i < output.boxes.size(); ++i) {
    if (i >= outputIndex && i < outputIndex + outputCount) {
      continue;
    }
    for (int j = first; j <= last; ++j) {
      if (overlapRatio(output.boxes[i], model.boxes[j]) >= 0.2) {
        unambiguous = false;
        break;
      }
    }
  }
  return ComparisonMatch{first, last, unambiguous};
}

bool comparisonDifferences(const ComparisonText& left,
                           const ComparisonText& right,
                           std::vector<bool>& leftDifferent,
                           std::vector<bool>& rightDifferent,
                           std::vector<bool>* rightUnmatched = nullptr) {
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
  if (rightUnmatched) {
    rightUnmatched->resize(rightSize);
    for (int j = 0; j < rightSize; ++j) {
      (*rightUnmatched)[j] = leftGroups[root(leftSize + j)].isEmpty();
    }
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

std::vector<QString> splitReadingCharacters(const QString& reading) {
  std::vector<QString> characters;
  for (int position = 0; position < reading.size();) {
    int length = 1;
    if (reading.at(position).isHighSurrogate() && position + 1 < reading.size()
        && reading.at(position + 1).isLowSurrogate()) {
      length = 2;
    }
    const QString character = reading.mid(position, length);
    const QChar::Category category = reading.at(position).category();
    const bool combiningMark = category == QChar::Mark_NonSpacing || category == QChar::Mark_SpacingCombining
                               || category == QChar::Mark_Enclosing;
    if (combiningMark && !characters.empty()) {
      characters.back().append(character);
    } else {
      characters.push_back(character);
    }
    position += length;
  }
  return characters;
}

struct ReadingCharacterDifference {
  int distance;
  std::vector<bool> leftChanged;
  std::vector<bool> rightChanged;
};

ReadingCharacterDifference compareReadingCharacters(const std::vector<QString>& left,
                                                    const std::vector<QString>& right) {
  const std::size_t leftSize = left.size();
  const std::size_t rightSize = right.size();
  std::vector<std::vector<int>> distances(leftSize + 1, std::vector<int>(rightSize + 1));
  for (std::size_t i = 0; i <= leftSize; ++i) {
    distances[i][0] = int(i);
  }
  for (std::size_t j = 0; j <= rightSize; ++j) {
    distances[0][j] = int(j);
  }
  for (std::size_t i = 1; i <= leftSize; ++i) {
    for (std::size_t j = 1; j <= rightSize; ++j) {
      const int substitutionCost = left[i - 1] == right[j - 1] ? 0 : 1;
      distances[i][j]
          = std::min({distances[i - 1][j] + 1, distances[i][j - 1] + 1, distances[i - 1][j - 1] + substitutionCost});
    }
  }
  ReadingCharacterDifference difference{distances[leftSize][rightSize], std::vector<bool>(leftSize, false),
                                        std::vector<bool>(rightSize, false)};
  std::size_t i = leftSize;
  std::size_t j = rightSize;
  while (i > 0 || j > 0) {
    if (i > 0 && j > 0 && left[i - 1] == right[j - 1] && distances[i][j] == distances[i - 1][j - 1]) {
      --i;
      --j;
    } else if (i > 0 && j > 0 && distances[i][j] == distances[i - 1][j - 1] + 1) {
      difference.leftChanged[i - 1] = true;
      difference.rightChanged[j - 1] = true;
      --i;
      --j;
    } else if (i > 0 && distances[i][j] == distances[i - 1][j] + 1) {
      difference.leftChanged[i - 1] = true;
      if (rightSize > 0) {
        difference.rightChanged[std::min(j, rightSize - 1)] = true;
      }
      --i;
    } else if (j > 0) {
      difference.rightChanged[j - 1] = true;
      if (leftSize > 0) {
        difference.leftChanged[std::min(i, leftSize - 1)] = true;
      }
      --j;
    }
  }
  return difference;
}

QString underlineReadingCharacters(const std::vector<QString>& characters, const std::vector<bool>& underlined) {
  QString reading;
  for (std::size_t i = 0; i < characters.size(); ++i) {
    reading.append(characters[i]);
    if (i < underlined.size() && underlined[i]) {
      reading.append(QChar(0x0332));
    }
  }
  return reading;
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
    words->setContextMenuPolicy(Qt::CustomContextMenu);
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
                     tr("Compare available OCR results with the selected output and review differences."),
                     [this] { compareResults(); });
    compare->setObjectName(QStringLiteral("documentOcrCompareResults"));
    compare->setToolTip(
        tr("Compare available OCR results with the selected output and review differences "
           "(Ctrl+Shift+C)."));
    auto* compareShortcut = new QShortcut(QKeySequence(Qt::ControlModifier | Qt::ShiftModifier | Qt::Key_C), &owner);
    compareShortcut->setObjectName(QStringLiteral("documentOcrCompareShortcut"));
    compareShortcut->setContext(Qt::WindowShortcut);
    connect(compareShortcut, &QShortcut::activated, compare, &QPushButton::click);
    outputOverlayToggle = new QCheckBox(tr("Show selected output text"), group);
    outputOverlayToggle->setObjectName(QStringLiteral("documentOcrOutputTextOverlay"));
    outputOverlayToggle->setToolTip(
        tr("Draw selected PDF text over the scan at each word's OCR box.\n"
           "Drag the page normally; hold Ctrl and drag an overlaid word to adjust the text layer."));
    section->addWidget(outputOverlayToggle);
    auto* overlayButtons = new QHBoxLayout;
    outputOverlayColorButton = new QPushButton(tr("Text color…"), group);
    outputOverlayColorButton->setObjectName(QStringLiteral("documentOcrOutputTextOverlayColor"));
    outputOverlayColorButton->setToolTip(tr("Choose the overlay color; the bordered square shows the current color."));
    overlayButtons->addWidget(outputOverlayColorButton);
    outputOverlayResetButton = new QPushButton(tr("Reset position"), group);
    outputOverlayResetButton->setObjectName(QStringLiteral("documentOcrOutputTextOverlayReset"));
    overlayButtons->addWidget(outputOverlayResetButton);
    section->addLayout(overlayButtons);
    auto* overlayOpacityControls = new QHBoxLayout;
    outputOverlayOpacityLabel = new QLabel(tr("Text opacity: 65%"), group);
    outputOverlayOpacitySlider = new QSlider(Qt::Horizontal, group);
    outputOverlayOpacitySlider->setObjectName(QStringLiteral("documentOcrOutputTextOverlayOpacity"));
    outputOverlayOpacitySlider->setAccessibleName(tr("Text overlay opacity"));
    outputOverlayOpacitySlider->setToolTip(tr("Adjust the transparency of the output text overlay."));
    outputOverlayOpacitySlider->setRange(0, 100);
    outputOverlayOpacitySlider->setValue(65);
    overlayOpacityControls->addWidget(outputOverlayOpacityLabel);
    overlayOpacityControls->addWidget(outputOverlayOpacitySlider, 1);
    section->addLayout(overlayOpacityControls);
    connect(outputOverlayToggle, &QCheckBox::toggled, &owner,
            [this](const bool visible) { view->setOutputTextVisible(visible); });
    connect(outputOverlayColorButton, &QPushButton::clicked, &owner, [this] {
      QColorDialog colorDialog(outputOverlayColor, &owner);
      colorDialog.setObjectName(QStringLiteral("documentOcrOutputTextOverlayColorDialog"));
      colorDialog.setWindowTitle(tr("Choose overlay text color"));
      if (colorDialog.exec() != QDialog::Accepted) {
        return;
      }
      const QColor color = colorDialog.currentColor();
      outputOverlayColor = color;
      updateOutputOverlayColorButton();
      view->setOutputTextStyle(outputOverlayColor, outputOverlayOpacitySlider->value() / 100.0);
    });
    connect(outputOverlayResetButton, &QPushButton::clicked, &owner, [this] { view->resetOutputTextOffset(); });
    connect(outputOverlayOpacitySlider, &QSlider::valueChanged, &owner, [this](const int value) {
      outputOverlayOpacityLabel->setText(tr("Text opacity: %1%").arg(value));
      view->setOutputTextStyle(outputOverlayColor, value / 100.0);
    });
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
    connect(words, &QTreeWidget::customContextMenuRequested, &owner, [this](const QPoint& point) {
      QTreeWidgetItem* item = words->itemAt(point);
      if (!item || !item->parent()) {
        return;
      }
      words->setCurrentItem(item);
      const int paragraph = paragraphs->currentIndex();
      const int line = words->indexOfTopLevelItem(item->parent());
      const int word = item->parent()->indexOfChild(item);
      const QList<Paragraph>& visible = activeParagraphs();
      if (paragraph < 0 || paragraph >= visible.size() || line < 0 || line >= visible[paragraph].lines.size()
          || word < 0 || word >= visible[paragraph].lines[line].words.size()) {
        return;
      }
      const Word& targetWord = visible[paragraph].lines[line].words[word];
      const auto result = page.modelResults.find(activeModel);
      const QSize rasterSize = result != page.modelResults.end() && !result->second.rasterSize.isEmpty()
                                   ? result->second.rasterSize
                               : !page.rasterSize.isEmpty() ? page.rasterSize
                                                            : pageImage.size();
      const CompareTarget target{activeModel, targetWord.text, targetWord.box, rasterSize};
      QMenu menu(&owner);
      menu.setObjectName(QStringLiteral("documentOcrWordContextMenu"));
      auto* inspect = menu.addAction(tr("Compare this word across OCR…"));
      inspect->setObjectName(QStringLiteral("documentOcrCompareSelectedWord"));
      connect(inspect, &QAction::triggered, &menu, [this, target] { inspectWord(target); });
      menu.exec(words->viewport()->mapToGlobal(point));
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
    view->compareWord = [this](const CompareTarget& target) { inspectWord(target); };
    updateOutputOverlayColorButton();
    refreshOutputTextOverlay();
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
    pageImage = image;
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
    view->setParagraphs(&visible, activeModel, rasterSize, stale);
    refreshOutputTextOverlay();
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

  void refreshOutputTextOverlay() {
    const QString outputModel = page.outputModel ? outputModelId(*page.outputModel) : QStringLiteral("tesseract");
    const auto modelResult = page.modelResults.find(outputModel);
    const QSize rasterSize = modelResult != page.modelResults.end() && !modelResult->second.rasterSize.isEmpty()
                                 ? modelResult->second.rasterSize
                                 : page.rasterSize;
    bool stale = page.stale;
    if (modelResult != page.modelResults.end()) {
      stale = stale || modelResult->second.geometryKey != geometryKey;
    } else if (outputModel == QStringLiteral("tesseract") && !page.paragraphs.isEmpty()) {
      stale = stale || page.geometryKey != geometryKey;
    }
    QList<Paragraph> outputText = outputParagraphs(page);
    const bool available = hasImage && !stale && !outputText.isEmpty();
    if (!available && outputOverlayToggle->isChecked()) {
      outputOverlayToggle->setChecked(false);
    }
    outputOverlayToggle->setEnabled(available);
    outputOverlayColorButton->setEnabled(available);
    outputOverlayResetButton->setEnabled(available);
    outputOverlayOpacitySlider->setEnabled(available);
    view->setOutputText(std::move(outputText), outputModel, rasterSize);
    view->setOutputTextStyle(outputOverlayColor, outputOverlayOpacitySlider->value() / 100.0);
    view->setOutputTextVisible(available && outputOverlayToggle->isChecked());
  }

  void updateOutputOverlayColorButton() {
    QPixmap swatch(18, 18);
    swatch.fill(Qt::transparent);
    QPainter painter(&swatch);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(Qt::white);
    painter.drawRect(swatch.rect().adjusted(0, 0, -1, -1));
    painter.setPen(Qt::black);
    painter.drawRect(swatch.rect().adjusted(2, 2, -3, -3));
    painter.fillRect(swatch.rect().adjusted(4, 4, -4, -4), outputOverlayColor);
    outputOverlayColorButton->setIcon(QIcon(swatch));
    outputOverlayColorButton->setIconSize(swatch.size());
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

  void inspectWord(const CompareTarget& target) {
    if (!target.model.isEmpty() && !target.box.isEmpty() && !target.text.isEmpty()) {
      compareResults(-2, {}, {}, false, -1, target);
    }
  }

  void compareResults(int reviewAfter = -2,
                      const QByteArray& previousGeometry = {},
                      const QByteArray& previousColumns = {},
                      bool edited = false,
                      int focusCorrection = -1,
                      const std::optional<CompareTarget>& target = std::nullopt) {
    auto* dialog = new QDialog(&owner);
    dialog->setObjectName(QStringLiteral("documentOcrComparisonDialog"));
    dialog->setWindowTitle(tr("Compare OCR results"));
    if (const QScreen* screen = dialog->screen()) {
      const QSize available = screen->availableGeometry().size();
      dialog->resize(std::min(1600, available.width() * 9 / 10), std::min(1000, available.height() * 9 / 10));
    } else {
      dialog->resize(1050, 620);
    }
    auto* layout = new QVBoxLayout(dialog);
    auto* description = new QLabel(
        tr("Yellow: differences from the selected output. Choose a suspicious word below to inspect the scan and "
           "OCR readings. Omitted text is struck through in the list and can be restored. To merge split words, "
           "select them in the output column."),
        dialog);
    description->setWordWrap(true);
    layout->addWidget(description);
    auto* columns = new QSplitter(dialog);
    layout->addWidget(columns, 1);
    auto* reviewPanel = new QWidget(dialog);
    reviewPanel->setObjectName(QStringLiteral("documentOcrReviewPanel"));
    auto* reviewLayout = new QHBoxLayout(reviewPanel);
    reviewLayout->setContentsMargins(0, 0, 0, 0);
    reviewLayout->setSpacing(12);
    auto* reviewListPanel = new QWidget(reviewPanel);
    reviewListPanel->setObjectName(QStringLiteral("documentOcrReviewListPanel"));
    auto* reviewListLayout = new QVBoxLayout(reviewListPanel);
    reviewListLayout->setContentsMargins(0, 0, 0, 0);
    reviewListLayout->setSpacing(4);
    auto* reviewPreviewPanel = new QWidget(reviewPanel);
    reviewPreviewPanel->setObjectName(QStringLiteral("documentOcrReviewPreviewPanel"));
    auto* reviewPreviewLayout = new QVBoxLayout(reviewPreviewPanel);
    reviewPreviewLayout->setContentsMargins(0, 0, 0, 0);
    reviewPreviewLayout->setSpacing(2);
    reviewLayout->addWidget(reviewListPanel, 2);
    reviewLayout->addWidget(reviewPreviewPanel, 3);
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
    if (!chandraLoaded) {
      const auto savedChandra = page.modelResults.find(QStringLiteral("chandra"));
      if (savedChandra != page.modelResults.end() && !savedChandra->second.markdown.isEmpty()) {
        chandraMarkdown = savedChandra->second.markdown;
        chandraLoaded = true;
        chandraStatus += tr(" Showing the saved result as unverified; context suggestions are disabled.");
      }
    }
    auto* originalView = originalAvailable
                             ? addColumn(originalAvailable ? (originalCurrent ? tr("Tesseract original")
                                                                              : tr("Tesseract original (outdated)"))
                                                           : tr("Tesseract original not available"),
                                         QStringLiteral("documentOcrCompareTesseract"), originalText)
                             : nullptr;
    const QString alternativeTitle = alternativeAvailable
                                         ? (alternativeCurrent ? tr("%1 original").arg(alternativeModelName)
                                                               : tr("%1 original (outdated)").arg(alternativeModelName))
                                         : tr("%1 original not available").arg(alternativeModelName);
    const QString alternativeObjectName = alternativeModelId == QStringLiteral("pero")
                                              ? QStringLiteral("documentOcrComparePero")
                                              : QStringLiteral("documentOcrCompareDoctr");
    auto* alternativeView
        = alternativeAvailable ? addColumn(alternativeTitle, alternativeObjectName, alternativeText) : nullptr;
    const QString extraModelId
        = alternativeModelId == QStringLiteral("doctr") ? QStringLiteral("pero") : QStringLiteral("doctr");
    const auto extra = page.modelResults.find(extraModelId);
    const bool extraAvailable = extra != page.modelResults.end() && !extra->second.paragraphs.isEmpty();
    const bool extraCurrent = extraAvailable && extra->second.geometryKey == geometryKey;
    const ComparisonText extraText = extraAvailable ? comparisonText(extra->second.paragraphs) : ComparisonText{};
    const QString extraName = extraModelId == QStringLiteral("pero") ? QStringLiteral("PERO") : QStringLiteral("docTR");
    auto* extraView
        = extraAvailable
              ? addColumn(extraCurrent ? tr("%1 original").arg(extraName) : tr("%1 original (outdated)").arg(extraName),
                          extraModelId == QStringLiteral("pero") ? QStringLiteral("documentOcrComparePero")
                                                                 : QStringLiteral("documentOcrCompareDoctr"),
                          extraText)
              : nullptr;
    auto* chandraView
        = chandraLoaded
              ? addColumn(chandraCurrent ? tr("Chandra Markdown") : tr("Chandra Markdown (outdated or unverified)"),
                          QStringLiteral("documentOcrCompareChandra"), ComparisonText{chandraMarkdown, {}, {}, {}})
              : nullptr;
    auto* editedView
        = addColumn(tr("Selected output (used for PDF)"), QStringLiteral("documentOcrCompareEdited"), editedText);
    editedView->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    const QColor activeWordColor(QStringLiteral("#267a35"));
    editedView->setToolTip(
        tr("To correct split text, select neighboring words on the same visual line, then enter a "
           "replacement."));
    const auto sourceButton = [dialog](QPlainTextEdit* view, const QString& name, int key) {
      if (!view) {
        return static_cast<QPushButton*>(nullptr);
      }
      const QString shortcut = QString::number(key - int(Qt::Key_0));
      auto* button = new QPushButton(Editor::tr("No reading (Ctrl+%1)").arg(shortcut), view->parentWidget());
      button->setObjectName(name);
      button->setProperty("ocrSourceShortcut", shortcut);
      button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
      button->setToolTip(Editor::tr("Select a word to enable this shortcut."));
      button->setEnabled(false);
      view->parentWidget()->layout()->addWidget(button);
      auto* keyShortcut = new QShortcut(QKeySequence(Qt::ControlModifier | key), dialog);
      connect(keyShortcut, &QShortcut::activated, button, &QPushButton::click);
      return button;
    };
    const auto setSourceReading = [](QPushButton* button, const QString& reading) {
      if (!button) {
        return;
      }
      button->setProperty("reading", reading);
      const QString shortcut = button->property("ocrSourceShortcut").toString();
      button->setText(reading.isEmpty() ? Editor::tr("No reading (Ctrl+%1)").arg(shortcut)
                                        : Editor::tr("%1 (Ctrl+%2)").arg(reading, shortcut));
      button->setToolTip(reading);
    };
    auto* tesseractButton = sourceButton(originalView, QStringLiteral("documentOcrUseTesseract"), Qt::Key_1);
    auto* alternativeButton
        = sourceButton(alternativeView,
                       alternativeModelId == QStringLiteral("pero") ? QStringLiteral("documentOcrUsePero")
                                                                    : QStringLiteral("documentOcrUseDoctr"),
                       alternativeModelId == QStringLiteral("pero") ? Qt::Key_2 : Qt::Key_3);
    auto* extraButton = sourceButton(extraView,
                                     extraModelId == QStringLiteral("pero") ? QStringLiteral("documentOcrUsePero")
                                                                            : QStringLiteral("documentOcrUseDoctr"),
                                     extraModelId == QStringLiteral("pero") ? Qt::Key_2 : Qt::Key_3);
    auto* chandraButton = sourceButton(chandraView, QStringLiteral("documentOcrUseChandra"), Qt::Key_4);
    const std::vector<QPushButton*> sourceButtons{tesseractButton, alternativeButton, extraButton, chandraButton};
    const auto updateSourceButtonColors = [sourceButtons] {
      const QList<QColor> readingColors{QColor(QStringLiteral("#d9ead3")), QColor(QStringLiteral("#cfe2f3")),
                                        QColor(QStringLiteral("#fce5cd")), QColor(QStringLiteral("#eadcf8"))};
      QStringList readings;
      std::vector<int> readingCounts;
      for (QPushButton* button : sourceButtons) {
        if (!button) {
          continue;
        }
        const QString reading = button->property("reading").toString();
        if (reading.isEmpty()) {
          continue;
        }
        int colorIndex = readings.indexOf(reading);
        if (colorIndex < 0) {
          colorIndex = readings.size();
          readings.append(reading);
          readingCounts.push_back(0);
        }
        ++readingCounts[std::size_t(colorIndex)];
      }
      std::vector<std::vector<QString>> characterSequences;
      characterSequences.reserve(std::size_t(readings.size()));
      for (const QString& reading : readings) {
        characterSequences.push_back(splitReadingCharacters(reading));
      }
      std::vector<std::vector<bool>> underlined(readings.size());
      if (!readings.isEmpty()) {
        int referenceIndex = 0;
        int bestCount = -1;
        int bestDistance = 0;
        for (int i = 0; i < readings.size(); ++i) {
          int totalDistance = 0;
          for (int j = 0; j < readings.size(); ++j) {
            totalDistance
                += compareReadingCharacters(characterSequences[std::size_t(i)], characterSequences[std::size_t(j)])
                       .distance
                   * readingCounts[std::size_t(j)];
          }
          if (readingCounts[std::size_t(i)] > bestCount
              || (readingCounts[std::size_t(i)] == bestCount && totalDistance < bestDistance)) {
            referenceIndex = i;
            bestCount = readingCounts[std::size_t(i)];
            bestDistance = totalDistance;
          }
        }
        underlined[std::size_t(referenceIndex)].assign(characterSequences[std::size_t(referenceIndex)].size(), false);
        for (int i = 0; i < readings.size(); ++i) {
          if (i == referenceIndex) {
            continue;
          }
          auto difference = compareReadingCharacters(characterSequences[std::size_t(referenceIndex)],
                                                     characterSequences[std::size_t(i)]);
          const std::size_t longest = std::max(characterSequences[std::size_t(referenceIndex)].size(),
                                               characterSequences[std::size_t(i)].size());
          if (std::size_t(difference.distance) * 2 >= longest) {
            continue;
          }
          for (std::size_t j = 0; j < difference.leftChanged.size(); ++j) {
            underlined[std::size_t(referenceIndex)][j]
                = underlined[std::size_t(referenceIndex)][j] || difference.leftChanged[j];
          }
          underlined[std::size_t(i)] = std::move(difference.rightChanged);
        }
      }
      for (QPushButton* button : sourceButtons) {
        if (!button) {
          continue;
        }
        const QString reading = button->property("reading").toString();
        if (reading.isEmpty()) {
          button->setProperty("ocrDisplayedReading", QString());
          button->setStyleSheet(QString());
          continue;
        }
        const int colorIndex = readings.indexOf(reading);
        const QString shortcut = button->property("ocrSourceShortcut").toString();
        const QString displayedReading = underlineReadingCharacters(characterSequences[std::size_t(colorIndex)],
                                                                    underlined[std::size_t(colorIndex)]);
        button->setProperty("ocrDisplayedReading", displayedReading);
        button->setText(Editor::tr("%1 (Ctrl+%2)").arg(displayedReading, shortcut));
        button->setStyleSheet(QStringLiteral("QPushButton { background-color: %1; color: #202020; } "
                                             "QPushButton:disabled { color: #202020; }")
                                  .arg(readingColors[colorIndex].name()));
      }
    };
    QList<QTextEdit::ExtraSelection> editedHighlights;
    bool tooLarge = false;
    struct ModelColumn {
      QString id;
      QString name;
      ComparisonText text;
      QPlainTextEdit* view;
      bool current;
      QPushButton* button;
      QList<QTextEdit::ExtraSelection> highlights;
    };
    std::vector<ModelColumn> models{{QStringLiteral("tesseract"),
                                     QStringLiteral("Tesseract"),
                                     originalText,
                                     originalView,
                                     originalCurrent,
                                     tesseractButton,
                                     {}},
                                    {alternativeModelId,
                                     alternativeModelName,
                                     alternativeText,
                                     alternativeView,
                                     alternativeCurrent,
                                     alternativeButton,
                                     {}},
                                    {extraModelId, extraName, extraText, extraView, extraCurrent, extraButton, {}}};
    enum class IssueReview { Informational, Pending, Approved };
    struct Issue {
      WordPosition position;
      int outputIndex = -1;
      QRect box;
      QString label;
      int correctionIndex = -1;
      int outputCount = 1;
      QString chandraText{};
      int chandraStart = -1;
      int chandraEnd = -1;
      IssueReview review = IssueReview::Informational;
      QString sourceModel{};
      QString sourceText{};
      QSize sourceRasterSize{};
      bool manualInspection = false;
    };
    QList<WordPosition> positions;
    const auto& output = outputParagraphs(page);
    const auto approvedOutput = currentOutputReviewApprovals(page, output, geometryKey);
    for (int p = 0; p < output.size(); ++p) {
      for (int l = 0; l < output[p].lines.size(); ++l) {
        for (int w = 0; w < output[p].lines[l].words.size(); ++w) {
          if (!output[p].lines[l].words[w].text.isEmpty()) {
            positions.append({p, l, w});
          }
        }
      }
    }
    std::vector<Issue> issues;
    std::vector<bool> differences(editedText.words.size(), false);
    const QList<int> unresolved = unresolvedOcrCorrectionIndexes(page);
    const QString outputModel = outputModelId(outputModelForPage(page));
    const auto outputOriginal = page.modelResults.find(outputModel);
    const QByteArray outputGeometry
        = outputOriginal != page.modelResults.end() ? outputOriginal->second.geometryKey : page.geometryKey;
    const QSize outputRasterSize
        = outputOriginal != page.modelResults.end() && !outputOriginal->second.rasterSize.isEmpty()
              ? outputOriginal->second.rasterSize
          : !page.rasterSize.isEmpty() ? page.rasterSize
                                       : pageImage.size();
    const bool outputCurrent = !page.stale && !geometryKey.isEmpty() && outputGeometry == geometryKey;
    const QString displayedChandra = chandraView ? chandraView->toPlainText() : QString();
    QList<QPair<int, int>> chandraRanges;
    QStringList chandraReadings = chandraCurrent && outputCurrent
                                      ? alignChandraWords(editedText.words, displayedChandra, &chandraRanges)
                                      : QStringList{};
    QStringList chandraLineEndWords(chandraReadings.size(), QString());
    bool groupTooLarge = false;
    const auto chandraGroups = chandraCurrent && outputCurrent
                                   ? alignChandraGroups(editedText.words, displayedChandra, &groupTooLarge)
                                   : QList<ChandraGroupReading>{};
    tooLarge = tooLarge || groupTooLarge;
    std::vector<std::optional<ChandraGroupReading>> groups(editedText.words.size());
    for (const auto& group : chandraGroups) {
      const auto& first = positions[group.start];
      bool sameLine = true;
      for (int j = 1; j < group.count; ++j) {
        const auto& next = positions[group.start + j];
        if (next.paragraph != first.paragraph || next.line != first.line || next.word != first.word + j) {
          sameLine = false;
          break;
        }
      }
      if (sameLine) {
        groups[std::size_t(group.start)] = group;
      } else if (group.count == 2 && hasLineBreak(editedText, group.start)) {
        const int start = group.start;
        const auto& next = positions[start + 1];
        const QString& head = editedText.words[start];
        const QString& tail = editedText.words[start + 1];
        const QString stem = withoutLineHyphen(head);
        if (first.paragraph == next.paragraph && next.line == first.line + 1 && !stem.isEmpty()
            && group.text == stem + tail && tail.front().isLower()
            && (stem != head || std::any_of(models.cbegin(), models.cend(), [&](const ModelColumn& model) {
                  return model.current && lineEndReading(editedText, model.text, start);
                }))) {
          chandraLineEndWords[start] = group.text;
          chandraReadings[start] = head;
          chandraRanges[start] = {group.markdownStart, group.markdownEnd};
        }
      }
    }
    bool comparedAlternative = chandraCurrent;
    if (outputCurrent) {
      for (auto& model : models) {
        if (!model.current) {
          continue;
        }
        std::vector<bool> outputDifferent;
        std::vector<bool> modelDifferent;
        std::vector<bool> unmatched;
        if (!comparisonDifferences(editedText, model.text, outputDifferent, modelDifferent, &unmatched)) {
          tooLarge = true;
          continue;
        }
        comparedAlternative = comparedAlternative || model.id != outputModel;
        QList<QTextEdit::ExtraSelection> highlights;
        addHighlights(model.view, model.text, modelDifferent, QColor(QStringLiteral("#fff0a8")), highlights);
        model.highlights = highlights;
        model.view->setExtraSelections(highlights);
        for (std::size_t i = 0; i < differences.size(); ++i) {
          differences[i] = differences[i] || outputDifferent[i];
        }
        for (int i = 0; i < model.text.words.size(); ++i) {
          if (unmatched[std::size_t(i)]) {
            Issue issue{
                {}, -1, model.text.boxes[i], tr("%1 only (not in output): %2").arg(model.name, model.text.words[i])};
            issue.sourceModel = model.id;
            issue.sourceText = model.text.words[i];
            const auto result = page.modelResults.find(model.id);
            issue.sourceRasterSize = result != page.modelResults.end() && !result->second.rasterSize.isEmpty()
                                         ? result->second.rasterSize
                                     : !page.rasterSize.isEmpty() ? page.rasterSize
                                                                  : pageImage.size();
            issues.push_back(std::move(issue));
          }
        }
      }
    }
    for (int i = 0; i < editedText.words.size(); ++i) {
      const auto& group = groups[std::size_t(i)];
      const int count = group ? group->count : 1;
      const bool chandraDifferent = i < chandraReadings.size() && !chandraReadings[i].isEmpty()
                                    && !resolveConsensusReading({editedText.words[i], chandraReadings[i]}, {}, {}, {});
      const bool groupDifferent = group && group->text != editedText.words.mid(i, count).join(QLatin1Char(' '));
      differences[std::size_t(i)] = differences[std::size_t(i)] || chandraDifferent || groupDifferent;
      if (differences[std::size_t(i)]) {
        QString label = editedText.words.mid(i, count).join(QLatin1Char(' '));
        QRect issueBox;
        for (int j = 0; j < count; ++j) {
          issueBox = issueBox.united(editedText.boxes[i + j]);
          differences[std::size_t(i + j)] = true;
        }
        bool approved
            = std::any_of(approvedOutput.cbegin(), approvedOutput.cend(),
                          [&](const OcrReviewApproval& entry) { return entry.box == issueBox && entry.text == label; });
        int matchingCorrection = -1;
        int matchingCorrections = 0;
        for (int c = 0; c < page.corrections.size(); ++c) {
          const auto& correction = page.corrections[c];
          const QRect overlap = correction.box.intersected(issueBox);
          const double area = double(overlap.width()) * overlap.height();
          if (!correction.omitted && !unresolved.contains(c) && correction.text == label && !overlap.isEmpty()
              && area >= 0.8 * correction.box.width() * correction.box.height()
              && area >= 0.8 * issueBox.width() * issueBox.height()) {
            approved = true;
            matchingCorrection = c;
            ++matchingCorrections;
          }
        }
        if (approved) {
          label = tr("%1 (approved)").arg(label);
        }
        const int correctionIndex = matchingCorrections == 1 ? matchingCorrection : -1;
        issues.push_back({positions[i], i, issueBox, label, correctionIndex, count, group ? group->text : QString(),
                          group ? group->markdownStart : -1, group ? group->markdownEnd : -1,
                          approved ? IssueReview::Approved : IssueReview::Pending});
      }
      i += count - 1;
    }
    if (outputCurrent) {
      addHighlights(editedView, editedText, differences, QColor(QStringLiteral("#fff0a8")), editedHighlights);
      editedView->setExtraSelections(editedHighlights);
    }
    const auto setActiveHighlight
        = [activeWordColor](QPlainTextEdit* view, const QList<QTextEdit::ExtraSelection>& baseHighlights, int start,
                            int end) {
            if (!view) {
              return;
            }
            auto highlights = baseHighlights;
            if (start >= 0 && end > start) {
              QTextEdit::ExtraSelection selection;
              selection.cursor = view->textCursor();
              selection.cursor.setPosition(start);
              selection.cursor.setPosition(end, QTextCursor::KeepAnchor);
              selection.format.setBackground(activeWordColor);
              selection.format.setForeground(Qt::white);
              highlights.append(selection);
            }
            view->setExtraSelections(highlights);
          };
    for (const int index : unresolved) {
      const auto& correction = page.corrections[index];
      issues.push_back({{},
                        -1,
                        correction.box,
                        tr("Unmatched approved correction: %1").arg(correction.text),
                        index,
                        1,
                        {},
                        -1,
                        -1,
                        IssueReview::Pending});
    }
    for (int index = 0; index < page.corrections.size(); ++index) {
      const auto& correction = page.corrections[index];
      if (correction.omitted && !unresolved.contains(index)) {
        issues.push_back({{}, -1, correction.box, tr("Omitted from output: %1").arg(correction.text), index});
      }
    }
    int targetRow = -1;
    if (target) {
      const QSize sourceSize = target->rasterSize.isEmpty() ? pageImage.size() : target->rasterSize;
      const QRect targetOutputBox = scaleRectForRaster(target->box, sourceSize, outputRasterSize);
      int outputIndex = -1;
      double bestOutputOverlap = 0.35;
      bool ambiguousOutput = false;
      for (int i = 0; i < editedText.boxes.size(); ++i) {
        const double overlap = overlapRatio(targetOutputBox, editedText.boxes[i]);
        if (overlap > bestOutputOverlap + 1e-6) {
          bestOutputOverlap = overlap;
          outputIndex = i;
          ambiguousOutput = false;
        } else if (outputIndex >= 0 && std::abs(overlap - bestOutputOverlap) < 1e-6) {
          ambiguousOutput = true;
        }
      }
      if (ambiguousOutput) {
        outputIndex = -1;
      }
      if (outputIndex >= 0) {
        for (int i = 0; i < int(issues.size()); ++i) {
          const Issue& issue = issues[std::size_t(i)];
          if (issue.outputIndex >= 0 && outputIndex >= issue.outputIndex
              && outputIndex < issue.outputIndex + issue.outputCount) {
            targetRow = i;
            break;
          }
        }
        if (targetRow < 0 && outputIndex < positions.size()) {
          Issue inspection{positions[outputIndex], outputIndex, editedText.boxes[outputIndex],
                           tr("Manual inspection: %1").arg(editedText.words[outputIndex])};
          inspection.manualInspection = true;
          issues.push_back(std::move(inspection));
          targetRow = int(issues.size()) - 1;
        }
      }
      if (targetRow < 0) {
        const QRect targetImageBox = scaleRectForRaster(target->box, sourceSize, pageImage.size());
        double bestSourceOverlap = 0.35;
        bool ambiguousSource = false;
        for (int i = 0; i < int(issues.size()); ++i) {
          const Issue& issue = issues[std::size_t(i)];
          if (issue.sourceModel != target->model || issue.sourceText != target->text) {
            continue;
          }
          const QSize issueSize = issue.sourceRasterSize.isEmpty() ? sourceSize : issue.sourceRasterSize;
          const QRect issueImageBox = scaleRectForRaster(issue.box, issueSize, pageImage.size());
          const double overlap = overlapRatio(targetImageBox, issueImageBox);
          if (overlap > bestSourceOverlap + 1e-6) {
            bestSourceOverlap = overlap;
            targetRow = i;
            ambiguousSource = false;
          } else if (targetRow >= 0 && std::abs(overlap - bestSourceOverlap) < 1e-6) {
            ambiguousSource = true;
          }
        }
        if (ambiguousSource) {
          targetRow = -1;
        }
        if (targetRow < 0) {
          Issue inspection{{}, -1, target->box, tr("Manual inspection (%1): %2").arg(target->model, target->text)};
          inspection.sourceModel = target->model;
          inspection.sourceText = target->text;
          inspection.sourceRasterSize = sourceSize;
          inspection.manualInspection = true;
          issues.push_back(std::move(inspection));
          targetRow = int(issues.size()) - 1;
        }
      }
    }
    std::optional<ComparisonReview> review;
    const auto savedChandra = page.modelResults.find(QStringLiteral("chandra"));
    const bool chandraUnverified = !chandraCurrent && savedChandra != page.modelResults.end()
                                   && savedChandra->second.geometryKey == geometryKey
                                   && !savedChandra->second.markdown.trimmed().isEmpty();
    const auto pending = std::count_if(issues.cbegin(), issues.cend(),
                                       [](const Issue& issue) { return issue.review == IssueReview::Pending; });
    const auto approved = std::count_if(issues.cbegin(), issues.cend(),
                                        [](const Issue& issue) { return issue.review == IssueReview::Approved; });
    const auto potentialDifferences
        = std::count_if(issues.cbegin(), issues.cend(), [](const Issue& issue) { return !issue.manualInspection; });
    if (outputCurrent && comparedAlternative && !tooLarge && !chandraUnverified
        && comparisonReviewStatus(page) != ComparisonReviewStatus::Unavailable) {
      review = ComparisonReview{geometryKey, outputModel, int(pending)};
    }
    const bool reviewChanged = !(page.comparisonReview == review);
    page.comparisonReview = std::move(review);
    if (edited) {
      changed(true);
    } else if (reviewChanged) {
      emit owner.comparisonReviewChanged(page.comparisonReview);
    }
    if (tooLarge) {
      auto* warning
          = new QLabel(tr("Some differences or Chandra suggestions are unavailable because the page is too large to "
                          "compare safely."),
                       dialog);
      warning->setObjectName(QStringLiteral("documentOcrComparisonWarning"));
      warning->setWordWrap(true);
      layout->addWidget(warning);
    }
    auto* list = new QListWidget(reviewListPanel);
    list->setObjectName(QStringLiteral("documentOcrReviewIssues"));
    list->setMaximumHeight(120);
    list->setToolTip(tr("Use Ctrl+Up or Ctrl+Down to jump between differences awaiting review."));
    for (const Issue& issue : issues) {
      auto* item = new QListWidgetItem(issue.label, list);
      item->setData(Qt::UserRole, issue.review == IssueReview::Pending);
      if (issue.correctionIndex >= 0 && issue.correctionIndex < page.corrections.size()
          && page.corrections[issue.correctionIndex].omitted) {
        QFont font = item->font();
        font.setStrikeOut(true);
        item->setFont(font);
        item->setToolTip(tr("Excluded from PDF output. Select this item and choose Undo omission to restore it."));
      }
    }
    auto* summary = new QLabel(!outputCurrent ? tr("The selected output is outdated or unavailable.")
                               : !comparedAlternative && issues.empty()
                                   ? tr("Fewer than two current OCR results are available for comparison.")
                                   : tr("Potential differences on this page: %1  |  Approved: %2  |  To review: %3")
                                         .arg(potentialDifferences)
                                         .arg(approved)
                                         .arg(pending),
                               reviewListPanel);
    summary->setObjectName(QStringLiteral("documentOcrReviewSummary"));
    summary->setWordWrap(true);
    reviewListLayout->addWidget(summary);
    reviewListLayout->addWidget(list, 1);
    for (const auto key : {Qt::Key_Up, Qt::Key_Down}) {
      const int step = key == Qt::Key_Up ? -1 : 1;
      auto* shortcut = new QShortcut(QKeySequence(Qt::ControlModifier | key), dialog);
      connect(shortcut, &QShortcut::activated, list, [list, step] {
        const int current = list->currentRow();
        const int size = list->count();
        int row = current < 0 && step < 0 ? size - 1 : current + step;
        for (; row >= 0 && row < size; row += step) {
          if (auto* item = list->item(row); item->data(Qt::UserRole).toBool()) {
            list->setCurrentRow(row);
            list->scrollToItem(item);
            break;
          }
        }
      });
    }
    auto* crop = new ClickableLabel(reviewPreviewPanel);
    crop->setObjectName(QStringLiteral("documentOcrReviewCrop"));
    crop->setAlignment(Qt::AlignCenter);
    crop->setAccessibleName(tr("Selected scan crop"));
    reviewPreviewLayout->addWidget(crop, 0, Qt::AlignHCenter);
    auto* agreementCount = new QLabel(reviewPreviewPanel);
    agreementCount->setObjectName(QStringLiteral("documentOcrReviewAgreementCount"));
    agreementCount->setAccessibleName(tr("Matching OCR sources"));
    agreementCount->setAlignment(Qt::AlignCenter);
    const QPalette agreementCountPalette = agreementCount->palette();
    auto* currentOutput = new QLabel(reviewPreviewPanel);
    currentOutput->setObjectName(QStringLiteral("documentOcrReviewCurrentOutput"));
    currentOutput->setAccessibleName(tr("Current output"));
    currentOutput->setTextFormat(Qt::PlainText);
    currentOutput->setProperty("ocrRawText", QString());
    const QPalette currentOutputPalette = currentOutput->palette();
    const auto setCurrentOutputText
        = [agreementCount, agreementCountPalette, currentOutput, currentOutputPalette](const QString& value) {
            agreementCount->clear();
            agreementCount->setPalette(agreementCountPalette);
            currentOutput->setProperty("ocrRawText", value);
            currentOutput->setText(value);
            currentOutput->setPalette(currentOutputPalette);
          };
    const auto updateCurrentOutputDisplay = [agreementCount, agreementCountPalette, currentOutput, sourceButtons,
                                             setCurrentOutputText, currentOutputPalette](int matchingSources) {
      const QString rawText = currentOutput->property("ocrRawText").toString();
      setCurrentOutputText(rawText);
      if (rawText.isEmpty() || matchingSources < 0) {
        return;
      }
      agreementCount->setText(Editor::tr("%1x").arg(matchingSources));
      const bool darkBackground = currentOutputPalette.color(QPalette::Window).lightness() < 128;
      const QColor countColor = matchingSources >= 2
                                    ? QColor(darkBackground ? QStringLiteral("#8fd694") : QStringLiteral("#267a35"))
                                    : QColor(darkBackground ? QStringLiteral("#ffca65") : QStringLiteral("#a15c00"));
      QPalette countPalette = agreementCountPalette;
      countPalette.setColor(QPalette::WindowText, countColor);
      agreementCount->setPalette(countPalette);
      for (QPushButton* button : sourceButtons) {
        if (button && button->property("reading").toString() == rawText) {
          currentOutput->setText(button->property("ocrDisplayedReading").toString());
          return;
        }
      }
    };
    auto* currentOutputRow = new QWidget(reviewPreviewPanel);
    currentOutputRow->setObjectName(QStringLiteral("documentOcrReviewCurrentOutputRow"));
    currentOutputRow->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto* currentOutputLayout = new QVBoxLayout(currentOutputRow);
    currentOutputLayout->setContentsMargins(0, 0, 0, 0);
    currentOutputLayout->setSpacing(2);
    currentOutputLayout->addWidget(currentOutput);
    currentOutputLayout->addWidget(agreementCount, 0, Qt::AlignHCenter);
    currentOutput->setAlignment(Qt::AlignCenter);
    currentOutput->setWordWrap(false);
    currentOutput->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    QFont currentOutputFont = currentOutput->font();
    currentOutputFont.setBold(true);
    if (currentOutputFont.pointSizeF() > 0) {
      currentOutputFont.setPointSizeF(currentOutputFont.pointSizeF() * 1.5);
    } else if (currentOutputFont.pixelSize() > 0) {
      currentOutputFont.setPixelSize(qRound(currentOutputFont.pixelSize() * 1.5));
    }
    currentOutput->setFont(currentOutputFont);
    reviewPreviewLayout->addWidget(currentOutputRow, 0);
    layout->addWidget(reviewPanel);
    auto* suggestion = new QLabel(dialog);
    suggestion->setObjectName(QStringLiteral("documentOcrConsensusSuggestion"));
    suggestion->setTextFormat(Qt::PlainText);
    suggestion->setWordWrap(true);
    layout->addWidget(suggestion);
    auto* chandraStatusLabel = new QLabel(chandraStatus, dialog);
    chandraStatusLabel->setObjectName(QStringLiteral("documentOcrChandraStatus"));
    chandraStatusLabel->setTextFormat(Qt::PlainText);
    chandraStatusLabel->setWordWrap(true);
    layout->addWidget(chandraStatusLabel);
    auto* readings = new QComboBox(dialog);
    readings->setObjectName(QStringLiteral("documentOcrReviewReadings"));
    auto* readingsModel = new QStandardItemModel(readings);
    readings->setModel(readingsModel);
    auto* text = new QLineEdit(dialog);
    text->setObjectName(QStringLiteral("documentOcrReviewCorrection"));
    text->setPlaceholderText(tr("Choose a reading or enter a correction"));
    auto* correctionInput = new QHBoxLayout;
    layout->addLayout(correctionInput);
    correctionInput->addWidget(readings, 1);
    correctionInput->addWidget(text, 2);
    auto* symbolControls = new QHBoxLayout;
    layout->addLayout(symbolControls);
    struct SymbolPicker {
      QMenu* menu;
      QGridLayout* grid;
    };
    const auto makeSymbolPicker
        = [dialog, symbolControls](const QString& label, const QString& objectName, const QString& toolTip) {
            auto* button = new QToolButton(dialog);
            button->setObjectName(objectName);
            button->setText(label);
            button->setToolTip(toolTip);
            button->setPopupMode(QToolButton::InstantPopup);
            auto* menu = new QMenu(button);
            menu->setObjectName(objectName + QStringLiteral("Popup"));
            auto* gridWidget = new QWidget(menu);
            gridWidget->setObjectName(objectName + QStringLiteral("Grid"));
            auto* grid = new QGridLayout(gridWidget);
            grid->setContentsMargins(6, 6, 6, 6);
            grid->setSpacing(2);
            auto* gridAction = new QWidgetAction(menu);
            gridAction->setDefaultWidget(gridWidget);
            menu->addAction(gridAction);
            button->setMenu(menu);
            symbolControls->addWidget(button);
            return SymbolPicker{menu, grid};
          };
    const auto addSymbols = [text](const SymbolPicker& picker, const QStringList& symbols) {
      const int columns = std::max(1, int(std::ceil(std::sqrt(double(symbols.size())))));
      for (int i = 0; i < symbols.size(); ++i) {
        const QString& symbol = symbols[i];
        auto* button = new QToolButton(picker.grid->parentWidget());
        button->setObjectName(picker.grid->objectName() + QStringLiteral("Button%1").arg(i));
        button->setText(symbol);
        button->setAccessibleName(tr("Insert %1").arg(symbol));
        button->setToolTip(tr("Insert %1").arg(symbol));
        button->setFixedSize(36, 36);
        picker.grid->addWidget(button, i / columns, i % columns);
        connect(button, &QToolButton::clicked, picker.menu, [text, menu = picker.menu, symbol] {
          text->insert(symbol);
          menu->close();
          text->setFocus(Qt::OtherFocusReason);
        });
      }
    };
    const auto latin = makeSymbolPicker(tr("Latin letters"), QStringLiteral("documentOcrLatinLetters"),
                                        tr("Choose a Latin letter, then select its European language variant."));
    const auto accentedVariants = [](QChar letter) {
      switch (letter.toLower().unicode()) {
        case 'a':
          return QStringLiteral("àáâäãåāăąæ");
        case 'c':
          return QStringLiteral("çćĉč");
        case 'd':
          return QStringLiteral("ďđð");
        case 'e':
          return QStringLiteral("èéêëēęě");
        case 'g':
          return QStringLiteral("ĝğġģ");
        case 'h':
          return QStringLiteral("ħ");
        case 'i':
          return QStringLiteral("ìíîïīįı");
        case 'j':
          return QStringLiteral("ĵ");
        case 'k':
          return QStringLiteral("ķ");
        case 'l':
          return QStringLiteral("ĺļľł");
        case 'n':
          return QStringLiteral("ñńņň");
        case 'o':
          return QStringLiteral("òóôõöøōőœ");
        case 'r':
          return QStringLiteral("ŕřŗ");
        case 's':
          return QStringLiteral("śşšșß");
        case 't':
          return QStringLiteral("ţťțþ");
        case 'u':
          return QStringLiteral("ùúûüūůűų");
        case 'w':
          return QStringLiteral("ŵ");
        case 'y':
          return QStringLiteral("ýÿŷ");
        case 'z':
          return QStringLiteral("źżž");
        default:
          return QString();
      }
    };
    const QString latinLetters = QStringLiteral("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz");
    const int latinColumns = 8;
    for (int i = 0; i < latinLetters.size(); ++i) {
      const QChar letter = latinLetters[i];
      auto* letterButton = new QToolButton(latin.grid->parentWidget());
      letterButton->setObjectName(latin.grid->objectName() + QStringLiteral("Letter_") + letter);
      letterButton->setText(QString(letter));
      letterButton->setAccessibleName(tr("Choose variants for %1").arg(letter));
      letterButton->setToolTip(tr("Choose %1 or an accented variant").arg(letter));
      letterButton->setPopupMode(QToolButton::InstantPopup);
      letterButton->setFixedSize(36, 36);
      auto* variantsMenu = new QMenu(letterButton);
      variantsMenu->setObjectName(latin.grid->objectName() + QStringLiteral("Variants_") + letter);
      QStringList variants{QString(letter)};
      const QString accented = accentedVariants(letter);
      for (const QChar variant : accented) {
        QString value(variant);
        if (letter.isUpper()) {
          value = variant == QChar(0x00DF) ? QStringLiteral("ẞ") : value.toUpper();
        }
        if (!variants.contains(value)) {
          variants.append(value);
        }
      }
      if (letter == QLatin1Char('I')) {
        variants.append(QStringLiteral("İ"));
      }
      auto* variantsRow = new QWidget(variantsMenu);
      variantsRow->setObjectName(variantsMenu->objectName() + QStringLiteral("Row"));
      auto* variantsLayout = new QHBoxLayout(variantsRow);
      variantsLayout->setContentsMargins(6, 6, 6, 6);
      variantsLayout->setSpacing(4);
      auto* variantsAction = new QWidgetAction(variantsMenu);
      variantsAction->setDefaultWidget(variantsRow);
      variantsMenu->addAction(variantsAction);
      for (int variantIndex = 0; variantIndex < variants.size(); ++variantIndex) {
        const QString value = variants[variantIndex];
        auto* variantButton = new QPushButton(value, variantsRow);
        variantButton->setObjectName(variantsMenu->objectName() + QStringLiteral("Button%1").arg(variantIndex));
        variantButton->setAccessibleName(tr("Insert %1").arg(value));
        variantButton->setToolTip(tr("Insert %1").arg(value));
        QFont variantFont = variantButton->font();
        variantFont.setPointSizeF(std::max(16.0, variantFont.pointSizeF() * 1.6));
        variantButton->setFont(variantFont);
        variantButton->setFixedSize(48, 52);
        variantButton->setStyleSheet(
            QStringLiteral("QPushButton { border: 1px solid palette(mid); border-radius: 3px; padding: 3px; } "
                           "QPushButton:hover { border-color: palette(highlight); background-color: "
                           "palette(alternate-base); } "
                           "QPushButton:pressed { background-color: palette(highlight); color: "
                           "palette(highlighted-text); }"));
        variantsLayout->addWidget(variantButton);
        connect(variantButton, &QPushButton::clicked, variantsMenu,
                [text, value, variantsMenu, latinMenu = latin.menu] {
                  text->insert(value);
                  variantsMenu->close();
                  latinMenu->close();
                  text->setFocus(Qt::OtherFocusReason);
                });
      }
      letterButton->setMenu(variantsMenu);
      latin.grid->addWidget(letterButton, i / latinColumns, i % latinColumns);
    }
    const auto greek = makeSymbolPicker(tr("Greek letters"), QStringLiteral("documentOcrGreekSymbols"),
                                        tr("Insert a Greek letter at the correction field's cursor."));
    addSymbols(greek,
               {QStringLiteral("α"), QStringLiteral("Α"), QStringLiteral("β"), QStringLiteral("Β"), QStringLiteral("γ"),
                QStringLiteral("Γ"), QStringLiteral("δ"), QStringLiteral("Δ"), QStringLiteral("ε"), QStringLiteral("Ε"),
                QStringLiteral("ζ"), QStringLiteral("Ζ"), QStringLiteral("η"), QStringLiteral("Η"), QStringLiteral("θ"),
                QStringLiteral("Θ"), QStringLiteral("ι"), QStringLiteral("Ι"), QStringLiteral("κ"), QStringLiteral("Κ"),
                QStringLiteral("λ"), QStringLiteral("Λ"), QStringLiteral("μ"), QStringLiteral("Μ"), QStringLiteral("ν"),
                QStringLiteral("Ν"), QStringLiteral("ξ"), QStringLiteral("Ξ"), QStringLiteral("ο"), QStringLiteral("Ο"),
                QStringLiteral("π"), QStringLiteral("Π"), QStringLiteral("ρ"), QStringLiteral("Ρ"), QStringLiteral("σ"),
                QStringLiteral("Σ"), QStringLiteral("τ"), QStringLiteral("Τ"), QStringLiteral("υ"), QStringLiteral("Υ"),
                QStringLiteral("φ"), QStringLiteral("Φ"), QStringLiteral("χ"), QStringLiteral("Χ"), QStringLiteral("ψ"),
                QStringLiteral("Ψ"), QStringLiteral("ω"), QStringLiteral("Ω")});
    const auto math = makeSymbolPicker(tr("Math symbols"), QStringLiteral("documentOcrMathSymbols"),
                                       tr("Insert a mathematical symbol at the correction field's cursor."));
    addSymbols(
        math,
        {QStringLiteral("+"),       QStringLiteral("−"),       QStringLiteral("±"),       QStringLiteral("∓"),
         QStringLiteral("×"),       QStringLiteral("÷"),       QStringLiteral("·"),       QStringLiteral("⋅"),
         QStringLiteral("="),       QStringLiteral("≠"),       QStringLiteral("<"),       QStringLiteral(">"),
         QStringLiteral("≤"),       QStringLiteral("≥"),       QStringLiteral("≈"),       QStringLiteral("≡"),
         QStringLiteral("∝"),       QStringLiteral("∞"),       QStringLiteral("√"),       QStringLiteral("∛"),
         QStringLiteral("∑"),       QStringLiteral("∏"),       QStringLiteral("∫"),       QStringLiteral("∮"),
         QStringLiteral("∂"),       QStringLiteral("∇"),       QStringLiteral("∈"),       QStringLiteral("∉"),
         QStringLiteral("⊂"),       QStringLiteral("⊆"),       QStringLiteral("⊃"),       QStringLiteral("⊇"),
         QStringLiteral("∪"),       QStringLiteral("∩"),       QStringLiteral("∀"),       QStringLiteral("∃"),
         QStringLiteral("←"),       QStringLiteral("↑"),       QStringLiteral("→"),       QStringLiteral("↓"),
         QStringLiteral("↔"),       QStringLiteral("↕"),       QStringLiteral("↖"),       QStringLiteral("↗"),
         QStringLiteral("↘"),       QStringLiteral("↙"),       QStringLiteral("⇒"),       QStringLiteral("⇐"),
         QStringLiteral("⇑"),       QStringLiteral("⇓"),       QStringLiteral("⇔"),       QStringLiteral("⇕"),
         QStringLiteral("↦"),       QStringLiteral("↩"),       QStringLiteral("↪"),       QStringLiteral("⇌"),
         QStringLiteral("⟵"),       QStringLiteral("⟶"),       QStringLiteral("⟷"),       QStringLiteral("₀"),
         QStringLiteral("₁"),       QStringLiteral("₂"),       QStringLiteral("₃"),       QStringLiteral("ₙ"),
         QStringLiteral("⁰"),       QStringLiteral("¹"),       QStringLiteral("²"),       QStringLiteral("³"),
         QStringLiteral("ⁿ"),       QStringLiteral("⁺"),       QStringLiteral("⁻"),       QStringLiteral("0\u0305"),
         QStringLiteral("1\u0305"), QStringLiteral("2\u0305"), QStringLiteral("3\u0305"), QStringLiteral("4\u0305"),
         QStringLiteral("5\u0305"), QStringLiteral("6\u0305"), QStringLiteral("7\u0305"), QStringLiteral("8\u0305"),
         QStringLiteral("9\u0305")});
    const auto units = makeSymbolPicker(tr("Units / constants"), QStringLiteral("documentOcrUnitSymbols"),
                                        tr("Insert a unit or physical constant at the correction field's cursor."));
    addSymbols(units, {QStringLiteral("Å"),  QStringLiteral("°C"), QStringLiteral("°F"), QStringLiteral("°"),
                       QStringLiteral("′"),  QStringLiteral("″"),  QStringLiteral("µ"),  QStringLiteral("Ω"),
                       QStringLiteral("kΩ"), QStringLiteral("MΩ"), QStringLiteral("ℓ"),  QStringLiteral("‰"),
                       QStringLiteral("‱"),  QStringLiteral("h"),  QStringLiteral("ħ"),  QStringLiteral("µm"),
                       QStringLiteral("µs"), QStringLiteral("Å²"), QStringLiteral("Å³"), QStringLiteral("cm⁻¹")});
    const auto currencies = makeSymbolPicker(tr("Currencies"), QStringLiteral("documentOcrCurrencySymbols"),
                                             tr("Insert a currency symbol at the correction field's cursor."));
    addSymbols(currencies, {QStringLiteral("€"), QStringLiteral("$"), QStringLiteral("£"), QStringLiteral("¥"),
                            QStringLiteral("₹"), QStringLiteral("₽"), QStringLiteral("₩"), QStringLiteral("₺"),
                            QStringLiteral("₫"), QStringLiteral("₪"), QStringLiteral("₴"), QStringLiteral("₦"),
                            QStringLiteral("₱"), QStringLiteral("₡"), QStringLiteral("Kč")});
    const auto fractions = makeSymbolPicker(tr("Fractions"), QStringLiteral("documentOcrFractionSymbols"),
                                            tr("Insert a common fraction at the correction field's cursor."));
    addSymbols(fractions, {QStringLiteral("½"), QStringLiteral("⅓"), QStringLiteral("⅔"), QStringLiteral("¼"),
                           QStringLiteral("¾"), QStringLiteral("⅕"), QStringLiteral("⅖"), QStringLiteral("⅗"),
                           QStringLiteral("⅘"), QStringLiteral("⅙"), QStringLiteral("⅚"), QStringLiteral("⅛"),
                           QStringLiteral("⅜"), QStringLiteral("⅝"), QStringLiteral("⅞"), QStringLiteral("⅐"),
                           QStringLiteral("⅑"), QStringLiteral("⅒"), QStringLiteral("↉"), QStringLiteral("⁄")});
    symbolControls->addStretch();
    auto* actions = new QHBoxLayout;
    layout->addLayout(actions);
    auto* apply = new QPushButton(tr("Approve current output text (Ctrl+Enter)"), dialog);
    apply->setObjectName(QStringLiteral("documentOcrApplyConsensus"));
    actions->addWidget(apply);
    auto* addOutput = new QPushButton(tr("Add to selected output"), dialog);
    addOutput->setObjectName(QStringLiteral("documentOcrAddOutputText"));
    addOutput->setToolTip(tr("Add this OCR-only text and its detected box to the selected PDF output."));
    addOutput->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    addOutput->setMaximumWidth(220);
    actions->addWidget(addOutput);
    auto* omit = new QPushButton(tr("Exclude from PDF"), dialog);
    omit->setObjectName(QStringLiteral("documentOcrOmit"));
    omit->setToolTip(tr("Exclude this text from the PDF; it remains marked in the review list so you can restore it."));
    actions->addWidget(omit);
    auto* remove = new QPushButton(tr("Discard unmatched correction…"), dialog);
    remove->setObjectName(QStringLiteral("documentOcrDiscardCorrection"));
    actions->addWidget(remove);
    auto* close = new QPushButton(tr("Close"), dialog);
    actions->addWidget(close);
    const auto selectedGroup = [editedView, editedText, positions, output]() -> std::optional<Issue> {
      const QTextCursor cursor = editedView->textCursor();
      if (!cursor.hasSelection()) {
        return std::nullopt;
      }
      const auto begin = editedText.ranges.cbegin();
      const auto end = editedText.ranges.cend();
      const auto first = std::upper_bound(begin, end, cursor.selectionStart(),
                                          [](int start, const auto& range) { return start < range.second; });
      const auto last = std::lower_bound(first, end, cursor.selectionEnd(),
                                         [](const auto& range, int finish) { return range.first < finish; });
      const int count = int(last - first);
      if (count < 2 || count > maxOutputGroupWords) {
        return std::nullopt;
      }
      const int index = int(first - begin);
      const auto& start = positions[index];
      if (!isOutputWordGroupValid(output, start.paragraph, start.line, start.word, count)) {
        return std::nullopt;
      }
      QRect box;
      for (int i = index; i < index + count; ++i) {
        box |= editedText.boxes[i];
      }
      return Issue{start, index, box, editedText.words.mid(index, count).join(QLatin1Char(' ')), -1, count};
    };
    const auto updateApply = [this, list, text, apply, addOutput, omit, remove, sourceButtons, issues, outputCurrent,
                              editedText, selectedGroup] {
      const int row = list->currentRow();
      const QString value = text->text().trimmed();
      const bool editable = outputCurrent && !page.confirmed && row >= 0 && row < int(issues.size())
                            && issues[std::size_t(row)].outputIndex >= 0;
      const bool addable = outputCurrent && !page.confirmed && row >= 0 && row < int(issues.size())
                           && issues[std::size_t(row)].outputIndex < 0
                           && !issues[std::size_t(row)].sourceModel.isEmpty()
                           && !issues[std::size_t(row)].sourceRasterSize.isEmpty() && !value.isEmpty();
      const auto group
          = row < 0 && outputCurrent && !page.confirmed && !value.isEmpty() ? selectedGroup() : std::nullopt;
      const bool replaceGroup = group && group->label != value;
      apply->setEnabled(editable || replaceGroup);
      addOutput->setEnabled(addable);
      const QString current
          = editable ? editedText.words.mid(issues[std::size_t(row)].outputIndex, issues[std::size_t(row)].outputCount)
                           .join(QLatin1Char(' '))
                     : QString();
      apply->setText((editable && !value.isEmpty() && value != current) || replaceGroup
                         ? tr("Apply correction to PDF (Ctrl+Enter)")
                         : tr("Approve current output text (Ctrl+Enter)"));
      omit->setEnabled(editable);
      for (auto* button : sourceButtons) {
        if (button) {
          button->setEnabled(editable && !button->property("reading").toString().trimmed().isEmpty());
        }
      }
      const int correctionIndex = row >= 0 && row < int(issues.size()) ? issues[std::size_t(row)].correctionIndex : -1;
      remove->setEnabled(!page.confirmed && correctionIndex >= 0 && correctionIndex < page.corrections.size());
      const bool omitted = remove->isEnabled() && page.corrections[correctionIndex].omitted;
      const bool matchedOutputCorrection = remove->isEnabled() && issues[std::size_t(row)].outputIndex >= 0 && !omitted;
      remove->setText(omitted                   ? tr("Undo omission")
                      : matchedOutputCorrection ? tr("Undo OCR correction…")
                                                : tr("Discard unmatched correction…"));
      remove->setToolTip(omitted                   ? tr("Restore this text to the PDF output.")
                         : matchedOutputCorrection ? tr("Restore the original OCR text and word boxes.")
                                                   : tr("Discard this unmatched correction."));
    };
    connect(text, &QLineEdit::textChanged, dialog, updateApply);
    connect(readings, &QComboBox::currentIndexChanged, dialog,
            [readings, text](int index) { text->setText(readings->itemData(index).toString()); });
    const auto clearTextSelection = [](QPlainTextEdit* view) {
      if (view && view->textCursor().hasSelection()) {
        QTextCursor cursor = view->textCursor();
        cursor.clearSelection();
        view->setTextCursor(cursor);
      }
    };
    const auto resetReview
        = [sourceButtons, setSourceReading, updateSourceButtonColors, readings, text, chandraStatusLabel, chandraStatus,
           chandraView, models, editedView, editedHighlights, setActiveHighlight, clearTextSelection](bool manual) {
            for (auto* button : sourceButtons) {
              setSourceReading(button, QString());
            }
            updateSourceButtonColors();
            readings->clear();
            readings->addItem(tr("Choose an OCR reading"), QString());
            readings->setEnabled(!manual);
            text->clear();
            chandraStatusLabel->setText(chandraStatus);
            clearTextSelection(chandraView);
            for (const auto& model : models) {
              clearTextSelection(model.view);
            }
            setActiveHighlight(editedView, editedHighlights, -1, -1);
            for (const auto& model : models) {
              setActiveHighlight(model.view, model.highlights, -1, -1);
            }
            setActiveHighlight(chandraView, {}, -1, -1);
          };
    const auto showCrop = [this, crop](const QRect& box) {
      const QRect region = box.adjusted(-30, -20, 30, 20).intersected(pageImage.rect());
      if (region.isEmpty()) {
        crop->setProperty("cropBox", QRect());
        crop->setCursor(Qt::ArrowCursor);
        crop->setText(tr("The scan crop is unavailable."));
      } else {
        crop->setProperty("cropBox", box);
        crop->setCursor(Qt::PointingHandCursor);
        crop->setToolTip(tr("Click to view a larger scan context."));
        crop->setPixmap(
            QPixmap::fromImage(pageImage.copy(region)).scaled(500, 100, Qt::KeepAspectRatio, Qt::SmoothTransformation));
      }
    };
    crop->setClickHandler([this, dialog, crop, currentOutput] {
      const QRect box = crop->property("cropBox").toRect();
      if (box.isEmpty() || crop->pixmap(Qt::ReturnByValue).isNull()) {
        return;
      }
      const int marginX = std::max(80, box.width() * 2);
      const int marginY = std::max(50, box.height() * 2);
      const QRect region = box.adjusted(-marginX, -marginY, marginX, marginY).intersected(pageImage.rect());
      if (region.isEmpty()) {
        return;
      }

      auto* contextDialog = new QDialog(dialog, Qt::Popup);
      contextDialog->setObjectName(QStringLiteral("documentOcrReviewContextPopup"));
      contextDialog->setWindowTitle(tr("Larger scan context"));
      contextDialog->setAttribute(Qt::WA_DeleteOnClose);
      auto* contextLayout = new QVBoxLayout(contextDialog);
      auto* contextImage = new QGraphicsView(contextDialog);
      contextImage->setObjectName(QStringLiteral("documentOcrReviewContextImage"));
      contextImage->setDragMode(QGraphicsView::ScrollHandDrag);
      contextImage->setToolTip(tr("Drag the image to pan around the page."));
      auto* contextScene = new QGraphicsScene(contextImage);
      contextImage->setScene(contextScene);
      contextScene->addPixmap(QPixmap::fromImage(pageImage));
      contextScene->addRect(QRectF(box), QPen(Qt::red, 0), Qt::NoBrush);
      contextScene->setSceneRect(QRectF(pageImage.rect()));
      QSize maximumSize(1200, 700);
      if (const QScreen* screen = contextDialog->screen()) {
        const QSize available = screen->availableGeometry().size();
        maximumSize = QSize(std::min(maximumSize.width(), available.width() * 4 / 5),
                            std::min(maximumSize.height(), available.height() * 4 / 5));
      }
      contextImage->setFixedSize(maximumSize);
      contextLayout->addWidget(contextImage);
      auto* caption = new QLabel(tr("%1 — drag to pan; click outside or press Esc to close.")
                                     .arg(currentOutput->property("ocrRawText").toString()),
                                 contextDialog);
      caption->setAlignment(Qt::AlignCenter);
      contextLayout->addWidget(caption);
      contextDialog->adjustSize();
      QPoint position = dialog->mapToGlobal(dialog->rect().center()) - contextDialog->rect().center();
      if (const QScreen* screen = contextDialog->screen()) {
        const QRect available = screen->availableGeometry();
        position.setX(std::clamp(position.x(), available.left(), available.right() - contextDialog->width() + 1));
        position.setY(std::clamp(position.y(), available.top(), available.bottom() - contextDialog->height() + 1));
      }
      contextDialog->move(position);
      contextDialog->show();
      contextImage->fitInView(QRectF(region), Qt::KeepAspectRatio);
      contextImage->centerOn(box.center());
    });
    connect(editedView, &QPlainTextEdit::selectionChanged, dialog,
            [this, editedView, list, outputCurrent, text, crop, currentOutput, setCurrentOutputText, suggestion,
             selectedGroup, resetReview, showCrop, updateApply] {
              if (!editedView->textCursor().hasSelection() && list->currentRow() >= 0) {
                return;
              }
              const QSignalBlocker guard(list);
              list->setCurrentRow(-1);
              list->clearSelection();
              resetReview(true);
              const auto group = selectedGroup();
              const bool editable = outputCurrent && !page.confirmed && group.has_value();
              if (group) {
                showCrop(group->box);
                setCurrentOutputText(group->label);
                text->setText(group->label);
                suggestion->setText(editable ? tr("Enter one word to merge the selected boxes, then press Ctrl+Enter.")
                                             : tr("The selected output cannot be edited."));
              } else {
                crop->clear();
                setCurrentOutputText(QString());
                suggestion->setText(tr("Select 2 to %1 neighboring words on the same visual line, or choose a "
                                       "difference in the list.")
                                        .arg(maxOutputGroupWords));
              }
              text->setEnabled(editable);
              updateApply();
            });
    connect(
        list, &QListWidget::currentRowChanged, dialog,
        [this, issues, models, editedText, editedHighlights, chandraReadings, chandraRanges, chandraLineEndWords,
         chandraView, editedView, chandraStatus, chandraStatusLabel, chandraCurrent, outputCurrent, outputRasterSize,
         crop, currentOutput, setCurrentOutputText, updateCurrentOutputDisplay, suggestion, readings, readingsModel,
         text, chandraButton, unresolved, resetReview, clearTextSelection, setActiveHighlight, setSourceReading,
         updateSourceButtonColors, showCrop, updateApply](int row) {
          const QSignalBlocker guard(editedView);
          resetReview(false);
          QFont currentOutputFont = currentOutput->font();
          currentOutputFont.setStrikeOut(false);
          currentOutput->setFont(currentOutputFont);
          text->setEnabled(true);
          clearTextSelection(editedView);
          if (row < 0 || row >= int(issues.size())) {
            crop->clear();
            setCurrentOutputText(QString());
            suggestion->clear();
            updateApply();
            return;
          }
          const Issue& issue = issues[std::size_t(row)];
          const QSize issueRasterSize = issue.outputIndex >= 0              ? outputRasterSize
                                        : !issue.sourceRasterSize.isEmpty() ? issue.sourceRasterSize
                                        : !page.rasterSize.isEmpty()        ? page.rasterSize
                                                                            : pageImage.size();
          showCrop(scaleRectForRaster(issue.box, issueRasterSize, pageImage.size()));
          if (issue.outputIndex < 0) {
            const bool omitted = issue.correctionIndex >= 0 && issue.correctionIndex < page.corrections.size()
                                 && page.corrections[issue.correctionIndex].omitted;
            if (omitted) {
              const auto& correction = page.corrections[issue.correctionIndex];
              setCurrentOutputText(tr("Omitted from output: %1").arg(correction.text));
              QFont omittedFont = currentOutput->font();
              omittedFont.setStrikeOut(true);
              currentOutput->setFont(omittedFont);
              suggestion->setText(unresolved.contains(issue.correctionIndex)
                                      ? tr("This omission cannot be matched safely. Click Undo omission to restore it "
                                           "before exporting.")
                                      : tr("This text is excluded from the PDF. Click Undo omission to restore it."));
            } else {
              setCurrentOutputText(tr("No matching output word"));
              if (!issue.sourceModel.isEmpty()) {
                text->setText(issue.sourceText);
                suggestion->setText(
                    issue.manualInspection
                        ? tr("Opened directly for inspection, not because an automatic difference was found. Check or "
                             "edit the OCR reading, then add it to the selected PDF output if the scan confirms it.")
                        : tr("Check or edit this OCR reading, then add it to the selected PDF output if the scan "
                             "confirms it."));
              } else {
                suggestion->setText(
                    issue.correctionIndex >= 0
                        ? tr("This approved correction cannot be matched. Check the scan; discard it only if it is no "
                             "longer needed.")
                        : tr("Informational only: this OCR text has no matching output word. Press Ctrl+Down to skip "
                             "to the next item awaiting review."));
              }
            }
            updateApply();
            return;
          }
          const QString currentOutputValue
              = editedText.words.mid(issue.outputIndex, issue.outputCount).join(QLatin1Char(' '));
          setCurrentOutputText(currentOutputValue);
          text->setText(currentOutputValue);
          QTextCursor outputCursor = editedView->textCursor();
          outputCursor.setPosition(editedText.ranges[issue.outputIndex].first);
          outputCursor.setPosition(editedText.ranges[issue.outputIndex + issue.outputCount - 1].second,
                                   QTextCursor::KeepAnchor);
          editedView->setTextCursor(outputCursor);
          setActiveHighlight(editedView, editedHighlights, outputCursor.selectionStart(), outputCursor.selectionEnd());
          clearTextSelection(editedView);
          int chandraStart = issue.chandraStart;
          int chandraEnd = issue.chandraEnd;
          if (chandraStart < 0 && issue.outputIndex < chandraRanges.size()) {
            chandraStart = chandraRanges[issue.outputIndex].first;
            chandraEnd = chandraRanges[issue.outputIndex].second;
          }
          if (chandraView && chandraStart >= 0 && chandraEnd > chandraStart) {
            QTextCursor cursor = chandraView->textCursor();
            cursor.setPosition(chandraStart);
            cursor.setPosition(chandraEnd, QTextCursor::KeepAnchor);
            chandraView->setTextCursor(cursor);
            setActiveHighlight(chandraView, {}, chandraStart, chandraEnd);
            clearTextSelection(chandraView);
          } else if (chandraView && chandraCurrent && outputCurrent) {
            chandraStatusLabel->setText(chandraStatus + QLatin1Char(' ')
                                        + tr("Could not locate this selection unambiguously in Chandra."));
          }
          QStringList votes;
          QStringList unmatchedSources;
          int availableSources = 0;
          for (const auto& model : models) {
            if (!model.current) {
              continue;
            }
            ++availableSources;
            const auto lineEnd
                = issue.outputCount == 1 ? lineEndReading(editedText, model.text, issue.outputIndex) : std::nullopt;
            if (lineEnd) {
              votes.append(lineEnd->text);
              readings->addItem(QStringLiteral("%1: %2").arg(model.name, lineEnd->text), lineEnd->text);
              setSourceReading(model.button, lineEnd->text);
              QTextCursor cursor = model.view->textCursor();
              cursor.setPosition(model.text.ranges[lineEnd->first].first);
              cursor.setPosition(model.text.ranges[lineEnd->last].second, QTextCursor::KeepAnchor);
              model.view->setTextCursor(cursor);
              setActiveHighlight(model.view, model.highlights, model.text.ranges[lineEnd->first].first,
                                 model.text.ranges[lineEnd->last].second);
              clearTextSelection(model.view);
              continue;
            }
            const auto match = comparisonMatch(editedText, model.text, issue.outputIndex, issue.outputCount);
            if (match) {
              int start = model.text.ranges[match->first].first;
              int end = model.text.ranges[match->last].second;
              const bool mismatchedLineEnd = issue.outputCount == 1 && hasLineBreak(editedText, issue.outputIndex)
                                             && hasLineBreak(model.text, match->last)
                                             && isLineHyphen(model.text.words[match->last].back());
              const bool unambiguous = match->unambiguous && !mismatchedLineEnd;
              const auto joinedPart = !unambiguous && issue.outputCount == 1 && match->first == match->last
                                          ? joinedWordRange(editedText, model.text, issue.outputIndex, match->first)
                                          : std::nullopt;
              if (joinedPart) {
                start = joinedPart->first;
                end = joinedPart->second;
              }
              const QString reading = model.text.text.mid(start, end - start);
              if (unambiguous || joinedPart) {
                votes.append(reading);
                readings->addItem(QStringLiteral("%1: %2").arg(model.name, reading), reading);
                setSourceReading(model.button, reading);
              } else {
                readings->addItem(tr("%1 (different segmentation; not counted): %2").arg(model.name, reading));
                readingsModel->item(readings->count() - 1)->setEnabled(false);
              }
              QTextCursor cursor = model.view->textCursor();
              cursor.setPosition(start);
              cursor.setPosition(end, QTextCursor::KeepAnchor);
              model.view->setTextCursor(cursor);
              setActiveHighlight(model.view, model.highlights, start, end);
              clearTextSelection(model.view);
              if (!unambiguous && !joinedPart) {
                unmatchedSources.append(model.name);
              }
            } else {
              unmatchedSources.append(model.name);
            }
          }
          const QString chandra = !issue.chandraText.isEmpty()                 ? issue.chandraText
                                  : issue.outputIndex < chandraReadings.size() ? chandraReadings[issue.outputIndex]
                                                                               : QString();
          if (chandraCurrent && outputCurrent) {
            ++availableSources;
          }
          if (!chandra.isEmpty()) {
            const QString lineEndWord = chandraLineEndWords.value(issue.outputIndex);
            readings->addItem(lineEndWord.isEmpty() ? tr("Chandra (context): %1").arg(chandra)
                                                    : tr("Chandra (line break): %1 → %2").arg(lineEndWord, chandra),
                              chandra);
            votes.append(chandra);
            setSourceReading(chandraButton, chandra);
          } else if (chandraCurrent && outputCurrent) {
            unmatchedSources.append(QStringLiteral("Chandra"));
          }
          updateSourceButtonColors();
          updateCurrentOutputDisplay(votes.count(currentOutput->property("ocrRawText").toString()));
          const auto consensus = resolveConsensusReading(votes, {}, {}, {});
          QString message = consensus && consensus->votes * 2 > availableSources
                                ? tr("Suggestion: %1 (%2 of %3 available sources agree). Verify against the scan.")
                                      .arg(consensus->text)
                                      .arg(consensus->votes)
                                      .arg(availableSources)
                                : tr("No majority. Compare the readings with the scan.");
          if (!unmatchedSources.isEmpty()) {
            message += QLatin1Char(' ')
                       + tr("Could not match %1 of %2 sources: %3.")
                             .arg(unmatchedSources.size())
                             .arg(availableSources)
                             .arg(unmatchedSources.join(QStringLiteral(", ")));
          }
          if (issue.manualInspection) {
            message += QLatin1Char(' ')
                       + tr("Opened directly for inspection; it is not counted as an automatic difference.");
          }
          suggestion->setText(message);
          updateApply();
        });
    const auto applyValue = [this, dialog, columns, list, issues, editedText, outputCurrent, outputRasterSize,
                             selectedGroup](const QString& value, bool omitWord, bool stayOnWord) {
      const int row = list->currentRow();
      const auto group = row < 0 && !omitWord && !value.isEmpty() ? selectedGroup() : std::nullopt;
      const Issue* target = row >= 0 && row < int(issues.size()) ? &issues[std::size_t(row)]
                            : group && group->label != value     ? &*group
                                                                 : nullptr;
      if (outputCurrent && !page.confirmed && target && target->outputIndex >= 0) {
        const auto& issue = *target;
        const auto& pos = issue.position;
        const QString current = editedText.words.mid(issue.outputIndex, issue.outputCount).join(QLatin1Char(' '));
        bool succeeded
            = omitWord ? omitOutputGroup(page, pos.paragraph, pos.line, pos.word, issue.outputCount, geometryKey)
              : value.isEmpty() || value == current
                  ? approveOutputGroup(page, pos.paragraph, pos.line, pos.word, issue.outputCount, geometryKey)
                  : correctOutputGroup(page, pos.paragraph, pos.line, pos.word, issue.outputCount, value, geometryKey);
        if (!succeeded && !omitWord && value != current && issue.outputCount > 1) {
          int containedCorrections = 0;
          for (const auto& correction : page.corrections) {
            if (correction.geometryKey != geometryKey || correction.omitted) {
              continue;
            }
            const QRect overlap = correction.box.intersected(issue.box);
            const double area = double(overlap.width()) * overlap.height();
            if (!overlap.isEmpty() && area >= 0.8 * correction.box.width() * correction.box.height()) {
              ++containedCorrections;
            }
          }
          if (containedCorrections == 1) {
            const auto replace = QMessageBox::question(
                dialog, tr("Replace existing OCR correction?"),
                tr("The selected word group contains an existing OCR correction. Replace it with the new grouped "
                   "reading \"%1\"?")
                    .arg(value),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (replace != QMessageBox::Yes) {
              return;
            }
            succeeded
                = replaceOutputGroup(page, pos.paragraph, pos.line, pos.word, issue.outputCount, value, geometryKey);
          }
        }
        if (succeeded) {
          const QByteArray geometry = dialog->saveGeometry();
          const QByteArray columnState = columns->saveState();
          const int nextIndex = issue.outputIndex - (omitWord ? 1 : 0);
          int focusCorrection = -1;
          if (omitWord) {
            for (int index = 0; index < page.corrections.size(); ++index) {
              const auto& correction = page.corrections[index];
              if (correction.omitted && correction.box == issue.box) {
                focusCorrection = index;
                break;
              }
            }
          }
          dialog->accept();
          if (stayOnWord && !omitWord) {
            const CompareTarget target{{}, value, issue.box, outputRasterSize};
            compareResults(-2, geometry, columnState, true, -1, target);
          } else {
            compareResults(omitWord ? -2 : nextIndex, geometry, columnState, true, focusCorrection);
          }
        } else {
          QMessageBox::warning(dialog, tr("Review not applied"),
                               tr("The selected text cannot be matched unambiguously, overlaps another correction, "
                                  "or the output is no longer current."));
        }
      }
    };
    connect(apply, &QPushButton::clicked, dialog,
            [text, applyValue] { applyValue(text->text().trimmed(), false, false); });
    connect(text, &QLineEdit::returnPressed, dialog, [text, apply] {
      if ((QApplication::keyboardModifiers() & ~Qt::KeypadModifier) == Qt::ControlModifier) {
        apply->click();
      }
    });
    connect(omit, &QPushButton::clicked, dialog, [applyValue] { applyValue({}, true, false); });
    connect(addOutput, &QPushButton::clicked, dialog, [this, dialog, columns, list, text, issues] {
      const int row = list->currentRow();
      if (row < 0 || row >= int(issues.size())) {
        return;
      }
      const Issue& issue = issues[std::size_t(row)];
      if (issue.sourceModel.isEmpty()
          || !addOutputText(page, issue.box, issue.sourceRasterSize, text->text(), issue.sourceModel, geometryKey)) {
        QMessageBox::warning(dialog, tr("Text not added"),
                             tr("The OCR-only text could not be added because it overlaps existing text or the "
                                "selected output is no longer current."));
        return;
      }
      const QByteArray geometry = dialog->saveGeometry();
      const QByteArray columnState = columns->saveState();
      dialog->accept();
      compareResults(-2, geometry, columnState, true);
    });
    for (auto* button : sourceButtons) {
      if (button) {
        connect(button, &QPushButton::clicked, dialog,
                [button, applyValue] { applyValue(button->property("reading").toString().trimmed(), false, true); });
      }
    }
    for (const int key : {int(Qt::Key_Return), int(Qt::Key_Enter)}) {
      auto* shortcut = new QShortcut(QKeySequence(Qt::ControlModifier | key), dialog);
      connect(shortcut, &QShortcut::activated, apply, &QPushButton::click);
    }
    connect(remove, &QPushButton::clicked, dialog, [this, dialog, columns, list, issues] {
      const int row = list->currentRow();
      if (row < 0 || row >= int(issues.size()) || issues[std::size_t(row)].correctionIndex < 0) {
        return;
      }
      const int index = issues[std::size_t(row)].correctionIndex;
      const bool omitted = page.corrections[index].omitted;
      if (omitted) {
        if (page.confirmed || index >= page.corrections.size()) {
          return;
        }
        const QByteArray geometry = dialog->saveGeometry();
        const QByteArray columnState = columns->saveState();
        if (page.corrections[index].restoreCorrection) {
          page.corrections[index].omitted = false;
          page.corrections[index].restoreCorrection = false;
          page.corrections[index].omissionModel.clear();
          page.corrections[index].omissionSource.clear();
        } else {
          page.corrections.removeAt(index);
        }
        dialog->accept();
        compareResults(-2, geometry, columnState, true);
        return;
      }
      const bool matchedOutputCorrection = issues[std::size_t(row)].outputIndex >= 0;
      const QString title = matchedOutputCorrection ? tr("Undo OCR correction?") : tr("Discard correction?");
      const QString message = matchedOutputCorrection
                                  ? tr("Undo this OCR correction? The original OCR text and boxes will be restored.")
                                  : tr("Discard this approved correction? The original OCR results are kept.");
      auto* confirmation
          = new QMessageBox(QMessageBox::Question, title, message, QMessageBox::Yes | QMessageBox::No, dialog);
      confirmation->setDefaultButton(QMessageBox::No);
      confirmation->setAttribute(Qt::WA_DeleteOnClose);
      connect(confirmation, &QDialog::finished, dialog, [this, dialog, columns, index](int result) {
        if (result == QMessageBox::Yes && !page.confirmed && index >= 0 && index < page.corrections.size()) {
          page.corrections.removeAt(index);
          const QByteArray geometry = dialog->saveGeometry();
          const QByteArray columnState = columns->saveState();
          dialog->accept();
          compareResults(-2, geometry, columnState, true);
        }
      });
      confirmation->open();
    });
    connect(close, &QPushButton::clicked, dialog, &QDialog::accept);
    int initialRow = -1;
    if (focusCorrection >= 0) {
      for (int i = 0; i < int(issues.size()); ++i) {
        if (issues[std::size_t(i)].correctionIndex == focusCorrection) {
          initialRow = i;
          break;
        }
      }
    }
    if (initialRow < 0 && targetRow >= 0) {
      initialRow = targetRow;
    }
    if (initialRow < 0 && reviewAfter >= -1) {
      for (int i = 0; i < int(issues.size()); ++i) {
        if (issues[std::size_t(i)].outputIndex > reviewAfter) {
          initialRow = i;
          break;
        }
      }
    } else if (initialRow < 0) {
      for (int i = 0; i < int(issues.size()); ++i) {
        if (issues[std::size_t(i)].review == IssueReview::Pending) {
          initialRow = i;
          break;
        }
      }
      if (initialRow < 0 && !issues.empty()) {
        initialRow = 0;
      }
    }
    if (initialRow >= 0) {
      list->setCurrentRow(initialRow);
    } else {
      if (reviewAfter >= -1) {
        suggestion->setText(tr("No further output words to review. Select any item to revisit it."));
      }
      updateApply();
    }
    if (!previousGeometry.isEmpty() && !dialog->restoreGeometry(previousGeometry)) {
      qWarning("Could not restore the OCR comparison dialog geometry.");
    }
    if (!previousColumns.isEmpty() && !columns->restoreState(previousColumns)) {
      qWarning("Could not restore the OCR comparison column sizes.");
    }
    open(dialog);
    if (initialRow >= 0) {
      list->setFocus(Qt::OtherFocusReason);
    } else {
      close->setFocus(Qt::OtherFocusReason);
      list->setCurrentRow(-1);
    }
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

  void changed(bool preserveComparison = false) {
    page.confirmed = false;
    if (!preserveComparison) {
      page.comparisonReview.reset();
    }
    refreshOutputTextOverlay();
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
  QImage pageImage;
  QComboBox* modelSelector = new QComboBox;
  QComboBox* paragraphs = new QComboBox;
  QTreeWidget* words = new QTreeWidget;
  QPushButton* editWord;
  QPushButton* splitParagraph;
  QPushButton* compare;
  QCheckBox* outputOverlayToggle = nullptr;
  QPushButton* outputOverlayColorButton = nullptr;
  QPushButton* outputOverlayResetButton = nullptr;
  QLabel* outputOverlayOpacityLabel = nullptr;
  QSlider* outputOverlayOpacitySlider = nullptr;
  QColor outputOverlayColor{Qt::blue};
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
