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
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QVector>
#include <QWheelEvent>

#include <DpiPresets.h>
#include <core/ApplicationSettings.h>

#include <algorithm>
#include <cmath>
#include <functional>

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
  }

  bool setImage(const QImage& image) {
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

  void setGeometryKey(const QByteArray& geometryKey) { m_geometryKey = geometryKey; }

  void setComparisonEnabled(bool enabled) {
    m_showComparison = enabled;
    viewport()->update();
  }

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
      if (!exposed.intersects(para.box)) {
        continue;
      }
      QPen pen(p == paragraph ? QColor(20, 118, 210) : QColor(0, 130, 100));
      pen.setCosmetic(true);
      pen.setWidth(p == paragraph ? 2 : 1);
      painter->setPen(pen);
      painter->drawRect(QRectF(para.box));
      if (p == paragraph && line >= 0 && line < para.lines.size()) {
        const auto& active = para.lines[line];
        const QRect box = word >= 0 && word < active.words.size() ? active.words[word].box : active.box;
        painter->fillRect(box, QColor(255, 162, 0, 65));
        painter->drawRect(QRectF(box));
      }
    }
    if (!m_showComparison || m_page.stale || m_page.geometryKey != m_geometryKey || !m_page.gptResult
        || m_page.gptResult->geometryKey != m_geometryKey) {
      return;
    }

    QList<Word> currentWords;
    for (const Paragraph& paragraph : m_page.paragraphs) {
      for (const Line& line : paragraph.lines) {
        currentWords.append(line.words);
      }
    }
    const QList<Word>& gptWords = m_page.gptResult->words;
    QVector<int> matches(currentWords.size(), -1);
    QVector<int> gptMatches(gptWords.size(), -1);
    QVector<bool> gptUsed(gptWords.size(), false);
    QVector<bool> matchingText(currentWords.size(), false);
    for (int currentIndex = 0; currentIndex < currentWords.size(); ++currentIndex) {
      double bestOverlap = 0.1;
      for (int gptIndex = 0; gptIndex < gptWords.size(); ++gptIndex) {
        if (gptUsed[gptIndex] || !m_page.gptResult->words[gptIndex].box.isValid()
            || !sceneRect().contains(QRectF(gptWords[gptIndex].box))) {
          continue;
        }
        const QRect intersection = currentWords[currentIndex].box.intersected(gptWords[gptIndex].box);
        if (intersection.isEmpty()) {
          continue;
        }
        const double intersectionArea = double(intersection.width()) * intersection.height();
        const double unionArea
            = double(currentWords[currentIndex].box.width()) * currentWords[currentIndex].box.height()
              + double(gptWords[gptIndex].box.width()) * gptWords[gptIndex].box.height() - intersectionArea;
        const double overlap = unionArea > 0 ? intersectionArea / unionArea : 0;
        if (overlap > bestOverlap) {
          bestOverlap = overlap;
          matches[currentIndex] = gptIndex;
        }
      }
      if (matches[currentIndex] >= 0) {
        const int gptIndex = matches[currentIndex];
        gptUsed[gptIndex] = true;
        gptMatches[gptIndex] = currentIndex;
        matchingText[currentIndex]
            = currentWords[currentIndex].text.normalized(QString::NormalizationForm_C).toCaseFolded()
              == gptWords[gptIndex].text.normalized(QString::NormalizationForm_C).toCaseFolded();
      }
    }

    for (int currentIndex = 0; currentIndex < currentWords.size(); ++currentIndex) {
      const Word& word = currentWords[currentIndex];
      if (!exposed.intersects(word.box)) {
        continue;
      }
      const QColor color = matches[currentIndex] < 0    ? QColor(235, 155, 30)
                           : matchingText[currentIndex] ? QColor(35, 155, 90)
                                                        : QColor(220, 60, 60);
      QPen pen(color);
      pen.setCosmetic(true);
      pen.setWidth(2);
      painter->setPen(pen);
      painter->drawRect(QRectF(word.box));
    }
    for (int gptIndex = 0; gptIndex < gptWords.size(); ++gptIndex) {
      const Word& word = gptWords[gptIndex];
      if (!exposed.intersects(word.box) || !sceneRect().contains(QRectF(word.box))) {
        continue;
      }
      QColor color(40, 145, 210);
      if (gptMatches[gptIndex] >= 0) {
        color = matchingText[gptMatches[gptIndex]] ? QColor(35, 155, 90) : QColor(220, 60, 60);
      }
      QPen pen(color, 2, Qt::DashLine);
      pen.setCosmetic(true);
      painter->setPen(pen);
      painter->drawRect(QRectF(word.box));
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
      if (!QRectF(para.box).contains(point)) {
        continue;
      }
      hit = p;
      for (int l = 0; l < para.lines.size(); ++l) {
        for (int w = 0; w < para.lines[l].words.size(); ++w) {
          if (QRectF(para.lines[l].words[w].box).contains(point)) {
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
  QByteArray m_geometryKey;
  qint64 m_imageKey = 0;
  QPoint m_press;
  bool m_fit = true;
  bool m_dragged = false;
  bool m_showComparison = false;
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
  layout->addWidget(inherit);
  inherit->setVisible(allowInherit);
  inherit->setChecked(allowInherit && value.isEmpty());
  auto* list = new QListWidget;
  list->setAccessibleName(Editor::tr("Installed OCR languages"));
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

QString pageText(const Page& page) {
  QStringList paragraphs;
  for (const Paragraph& paragraph : page.paragraphs) {
    QStringList lines;
    for (const Line& line : paragraph.lines) {
      QStringList words;
      for (const Word& word : line.words) {
        words.append(word.text);
      }
      lines.append(words.join(QLatin1Char(' ')));
    }
    paragraphs.append(lines.join(QLatin1Char('\n')));
  }
  return paragraphs.join(QStringLiteral("\n\n"));
}

int wordEditDistance(const QString& first, const QString& second) {
  const QStringList firstWords = first.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
  const QStringList secondWords = second.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
  if (qMax(firstWords.size(), secondWords.size()) > 5000) {
    return -1;
  }
  QVector<int> previous(secondWords.size() + 1);
  QVector<int> current(secondWords.size() + 1);
  for (int column = 0; column <= secondWords.size(); ++column) {
    previous[column] = column;
  }
  for (int row = 1; row <= firstWords.size(); ++row) {
    current[0] = row;
    for (int column = 1; column <= secondWords.size(); ++column) {
      const int substitution = firstWords[row - 1] == secondWords[column - 1] ? 0 : 1;
      current[column] = qMin(qMin(previous[column] + 1, current[column - 1] + 1), previous[column - 1] + substitution);
    }
    std::swap(previous, current);
  }
  return previous[secondWords.size()];
}

QString formatDuration(const qint64 milliseconds) {
  return milliseconds < 1000 ? Editor::tr("%1 ms").arg(milliseconds)
                             : Editor::tr("%1 s").arg(double(milliseconds) / 1000.0, 0, 'f', 1);
}
}  // namespace

class Editor::Impl {
 public:
  explicit Impl(Editor& editor) : owner(editor), view(new PageView(page)) {
    auto* layout = new QVBoxLayout(&owner);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* split = new QSplitter;
    split->setChildrenCollapsible(false);
    layout->addWidget(split);
    auto* imagePanel = new QWidget;
    auto* imageLayout = new QVBoxLayout(imagePanel);
    imageLayout->setContentsMargins(0, 0, 0, 0);
    imageLayout->addWidget(view);
    auto* zoomBar = new QHBoxLayout;
    imageLayout->addLayout(zoomBar);
    button(zoomBar, tr("Zoom out"), [this] { view->zoom(1 / 1.25); });
    button(zoomBar, tr("Fit page"), [this] { view->fit(); });
    button(zoomBar, tr("Zoom in"), [this] { view->zoom(1.25); });
    split->addWidget(imagePanel);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    auto* panel = new QWidget;
    auto* controls = new QVBoxLayout(panel);
    scroll->setWidget(panel);
    split->addWidget(scroll);
    split->setStretchFactor(0, 1);
    split->setSizes({800, 280});

    controls->addWidget(status);
    controls->addWidget(review);
    for (QLabel* label : {status, review, languageInfo}) {
      label->setTextFormat(Qt::PlainText);
      label->setWordWrap(true);
    }
    projectButton = button(controls, tr("Project OCR languages…"), [this] {
      open(languageDialog(&owner, installed, project, false, [this](const QString& result) {
        if (result != project) {
          project = result;
          refresh();
          emit owner.projectLanguagesChanged(project);
        }
      }));
    });
    pageOcr = button(controls, tr("Recognize page"), [this] {
      if (page.paragraphs.isEmpty() && !page.stale) {
        emit owner.recognizePage(project);
      } else {
        overwrite(tr("Recognizing this page replaces all its OCR paragraphs, splits and manual corrections."),
                  [this] { emit owner.recognizePage(project); });
      }
    });
    gptOcr = button(controls, tr("Run GPT-6 Luna (cloud)…"), [this] {
      const auto run = [this] { emit owner.recognizeGptPage(project); };
      if (page.gptResult) {
        overwrite(tr("This sends the processed page image to GitHub Copilot and replaces only the saved GPT result. "
                     "The Tesseract+Ovis result and its corrections are kept."),
                  run);
      } else {
        run();
      }
    });
    gptOcr->setObjectName(QStringLiteral("documentOcrGptButton"));
    gptOcr->setToolTip(
        tr("Sends this processed page to GitHub Copilot using GPT-6 Luna. The result is saved separately."));
    compareButton = button(controls, tr("Compare OCR results…"), [this] { compareResults(); });
    compareButton->setObjectName(QStringLiteral("documentOcrCompareButton"));
    compareOverlay = new QCheckBox(tr("Show word-box comparison"));
    compareOverlay->setObjectName(QStringLiteral("documentOcrCompareOverlay"));
    compareOverlay->setAccessibleName(tr("Show word-box comparison"));
    controls->addWidget(compareOverlay);
    auto* comparisonLegend = new QLabel(tr(
        "Overlay colors: green = overlapping text matches, red = overlapping text differs, amber = current OCR only, "
        "blue = GPT-only. Dashed outlines are GPT-6 Luna's model-estimated boxes."));
    comparisonLegend->setWordWrap(true);
    controls->addWidget(comparisonLegend);
    QObject::connect(compareOverlay, &QCheckBox::toggled, &owner,
                     [this](const bool enabled) { view->setComparisonEnabled(enabled); });
    runStats = new QLabel;
    runStats->setWordWrap(true);
    runStats->setTextFormat(Qt::PlainText);
    runStats->setAccessibleName(tr("OCR run statistics"));
    controls->addWidget(runStats);
    auto* group = new QGroupBox(tr("Paragraph"));
    controls->addWidget(group);
    auto* section = new QVBoxLayout(group);
    section->addWidget(paragraphs);
    paragraphs->setAccessibleName(tr("Selected paragraph"));
    paragraphs->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    section->addWidget(words);
    words->setHeaderLabel(tr("Lines and words"));
    words->setAccessibleName(tr("Recognized text"));
    words->setMinimumHeight(120);
    editWord = button(section, tr("Correct word…"), [this] { correctWord(); });
    splitParagraph = button(section, tr("Split before selection"), [this] { splitAtSelection(); });
    section->addWidget(languageInfo);
    overrideButton = button(section, tr("Paragraph OCR languages…"), [this] {
      open(languageDialog(&owner, installed, page.paragraphs[view->paragraph].languageOverride, true,
                          [this](const QString& result) {
                            auto& para = page.paragraphs[view->paragraph];
                            if (result != para.languageOverride) {
                              para.languageOverride = result;
                              changed();
                            }
                          }));
    });
    textLang = button(section, tr("Set text language…"), [this] {
      input(tr("Text language"), tr("Language tag for the text (e.g. cs or en-US); leave blank if unknown:"),
            page.paragraphs[view->paragraph].textLanguage, [this](const QString& value) {
              auto& para = page.paragraphs[view->paragraph];
              if (value.trimmed() != para.textLanguage) {
                para.textLanguage = value.trimmed();
                changed();
              }
            });
    });
    paragraphOcr = button(section, tr("Recognize this paragraph"), [this] {
      overwrite(
          tr("Recognizing this paragraph replaces its text, including manual corrections. Other paragraphs are kept."),
          [this] { emit owner.recognizeParagraph(view->paragraph, effective()); });
    });
    confirm = button(controls, tr("Confirm page"), [this] {
      page.confirmed = !page.confirmed;
      refresh();
      emit owner.edited(page);
    });
    auto* dpiLabel = new QLabel(tr("PDF resolution (DPI):"));
    dpiLabel->setBuddy(dpi);
    controls->addWidget(dpiLabel);
    dpi->setObjectName(QStringLiteral("documentOcrPdfResolution"));
    dpi->setAccessibleName(tr("PDF resolution (DPI)"));
    dpi->setInsertPolicy(QComboBox::NoInsert);
    dpiValidator = new QIntValidator(72, 1200, &owner);
    int defaultDpiIndex = -1;
    for (const int preset : constants::COMMON_DPI_PRESETS) {
      if (preset == 300) {
        defaultDpiIndex = dpi->count();
      }
      dpi->addItem(QString::number(preset), preset);
    }
    customDpiItemIndex = dpi->count();
    dpi->addItem(tr("Custom"), customDpiString);
    dpi->setCurrentIndex(defaultDpiIndex);
    dpi->setEditable(false);
    controls->addWidget(dpi);
    connect(dpi, &QComboBox::activated, &owner, [this](const int index) {
      const bool custom = index == customDpiItemIndex;
      dpi->setEditable(custom);
      if (custom) {
        dpi->setValidator(dpiValidator);
        if (dpiEditConnection) {
          disconnect(dpiEditConnection);
        }
        dpiEditConnection = connect(dpi->lineEdit(), &QLineEdit::textEdited, &owner,
                                    [this](const QString& text) { customDpiString = text; });
        dpi->setEditText(customDpiString);
        dpi->lineEdit()->selectAll();
      } else if (dpiEditConnection) {
        disconnect(dpiEditConnection);
      }
    });
    exportButton = button(controls, tr("Export current page as PDF…"), [this] {
      bool valid = false;
      const int resolution = dpi->currentText().toInt(&valid);
      if (!valid || resolution < 72 || resolution > 1200) {
        QMessageBox::warning(&owner, tr("Export PDF"), tr("Choose a resolution between 72 and 1200 DPI."));
        return;
      }
      emit owner.exportPdf(resolution);
    });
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
  QPushButton* button(QBoxLayout* layout, const QString& text, Fn fn) {
    auto* btn = new QPushButton(text);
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
    geometryKey = geometry;
    view->setGeometryKey(geometryKey);
    hasImage = !image.isNull();
    page = data;
    project = langs;
    installed = available;
    installed.removeAll(QString());
    installed.removeDuplicates();
    status->setText(message);
    status->setVisible(!message.isEmpty());
    rebuild(newImage ? 0 : view->paragraph);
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

  bool available(const QString& langs) const {
    const auto codes = langs.split('+');
    return std::all_of(codes.begin(), codes.end(), [this](const QString& code) { return installed.contains(code); });
  }

  bool comparisonAvailable() const {
    return hasImage && !page.stale && !page.paragraphs.isEmpty() && page.geometryKey == geometryKey && page.gptResult
           && page.gptResult->geometryKey == geometryKey;
  }

  void compareResults() {
    if (!comparisonAvailable()) {
      return;
    }
    const QString currentText = pageText(page);
    const QString gptText = page.gptResult->markdown;
    const int distance = wordEditDistance(currentText, gptText);
    const int maximumWords
        = qMax(currentText.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts).size(),
               gptText.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts).size());

    QDialog dialog(&owner);
    dialog.setWindowTitle(tr("OCR comparison: Tesseract + Ovis and GPT-6 Luna"));
    dialog.resize(1100, 720);
    auto* layout = new QVBoxLayout(&dialog);
    auto* summary = new QLabel;
    summary->setWordWrap(true);
    if (distance < 0) {
      summary->setText(
          tr("Word-level text difference was not calculated because the page exceeds 5000 tokens. "
             "This comparison does not measure OCR accuracy."));
    } else {
      summary->setText(tr("Word-token edit distance: %1 of %2 tokens. This measures the difference between the two "
                          "outputs, not OCR accuracy.")
                           .arg(distance)
                           .arg(maximumWords));
    }
    layout->addWidget(summary);

    auto* split = new QSplitter(Qt::Horizontal);
    const auto addTextPane = [split](const QString& title, const QString& text) {
      auto* panel = new QWidget;
      auto* paneLayout = new QVBoxLayout(panel);
      paneLayout->addWidget(new QLabel(title));
      auto* editor = new QPlainTextEdit;
      editor->setReadOnly(true);
      editor->setPlainText(text);
      paneLayout->addWidget(editor);
      split->addWidget(panel);
    };
    addTextPane(tr("Current Tesseract + Ovis OCR"), currentText);
    addTextPane(tr("GPT-6 Luna Markdown"), gptText);
    layout->addWidget(split, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    layout->addWidget(buttons);
    dialog.exec();
  }

  void refresh() {
    const bool selected = view->paragraph >= 0;
    const QString langs = effective();
    projectButton->setText(tr("Project OCR languages: %1…").arg(project.isEmpty() ? tr("not set") : project));
    projectButton->setEnabled(!installed.isEmpty());
    pageOcr->setEnabled(hasImage && available(project));
    pageOcr->setToolTip(available(project) ? QString() : tr("Select installed project OCR languages first."));
    const bool localOnly = ApplicationSettings::getInstance().isDocumentOcrLocalOnly();
    gptOcr->setEnabled(hasImage && !localOnly);
    gptOcr->setText(page.gptResult ? tr("Run GPT-6 Luna again…") : tr("Run GPT-6 Luna (cloud)…"));
    gptOcr->setToolTip(localOnly ? tr("Disabled because 'Use only local models' is enabled.")
                                 : tr("Sends this processed page to GitHub Copilot using GPT-6 Luna."));
    const bool canCompare = comparisonAvailable();
    compareButton->setEnabled(canCompare);
    compareOverlay->setEnabled(canCompare);
    view->setComparisonEnabled(canCompare && compareOverlay->isChecked());
    paragraphOcr->setEnabled(hasImage && selected && !page.stale && available(langs));
    overrideButton->setEnabled(selected);
    textLang->setEnabled(selected);
    paragraphs->setEnabled(selected);
    editWord->setEnabled(view->word >= 0);
    splitParagraph->setEnabled(view->line > 0 || view->word > 0);
    confirm->setEnabled(hasImage && !page.stale && !page.paragraphs.isEmpty());
    confirm->setText(page.confirmed ? tr("Mark as unconfirmed") : tr("Confirm page"));
    exportButton->setEnabled(hasImage && selected && !page.stale);
    QStringList statistics;
    if (page.hasRecognitionStatistics) {
      const RecognitionStatistics& run = page.recognitionStatistics;
      statistics.append(tr("Tesseract Otsu: %1 boxes (%2); Adaptive Otsu: %3 boxes (%4); candidates: %5.")
                            .arg(run.otsuBoxes)
                            .arg(formatDuration(run.otsuMilliseconds))
                            .arg(run.adaptiveOtsuBoxes)
                            .arg(formatDuration(run.adaptiveOtsuMilliseconds))
                            .arg(run.candidateBoxes));
      statistics.append(tr("OvisOCR3: %1 confirmed, %2 rejected, %3 corrected; %4 requests (%5); total %6.")
                            .arg(run.confirmedWords)
                            .arg(run.rejectedWords)
                            .arg(run.correctedWords)
                            .arg(run.ovisRequests)
                            .arg(formatDuration(run.ovisMilliseconds))
                            .arg(formatDuration(run.totalMilliseconds)));
    }
    if (page.gptResult) {
      const GptResult& gpt = *page.gptResult;
      statistics.append(tr("GPT-6 Luna: %1 word boxes, %2 uncertain readings; total %3; API %4.")
                            .arg(gpt.words.size())
                            .arg(gpt.uncertain.size())
                            .arg(formatDuration(gpt.elapsedMilliseconds),
                                 gpt.usageAvailable ? formatDuration(gpt.apiMilliseconds) : tr("unavailable")));
      if (gpt.usageAvailable) {
        statistics.append(tr("GPT usage: %1 API calls; %2 input and %3 output tokens.")
                              .arg(gpt.apiCalls)
                              .arg(gpt.inputTokens)
                              .arg(gpt.outputTokens));
      } else if (!gpt.usageError.isEmpty()) {
        statistics.append(tr("GPT usage statistics unavailable: %1").arg(gpt.usageError));
      }
      if (gpt.geometryKey != geometryKey) {
        statistics.append(tr("The saved GPT result is stale because the processed page changed."));
      }
    }
    runStats->setText(statistics.join(QLatin1Char('\n')));
    runStats->setVisible(!statistics.isEmpty());
    review->setText(page.stale ? tr("Stale OCR: page geometry changed. Recognize the page again to align the text.")
                    : page.paragraphs.isEmpty() ? tr("No OCR paragraphs.")
                    : page.confirmed            ? tr("Page confirmed.")
                                                : tr("Page not confirmed."));
    languageInfo->setVisible(selected);
    if (selected) {
      const Paragraph& para = page.paragraphs[view->paragraph];
      languageInfo->setText(tr("OCR: %1\nRecognized with: %2\nText language: %3")
                                .arg(para.languageOverride.isEmpty() ? tr("project (%1)").arg(project) : langs,
                                     para.recognizedWith, para.textLanguage));
    }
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
    connect(dialog, &QInputDialog::textValueSelected, &owner, std::move(apply));
    open(dialog);
  }

  void correctWord() {
    if (view->word < 0) {
      return;
    }
    input(tr("Correct word"), tr("Text:"), page.paragraphs[view->paragraph].lines[view->line].words[view->word].text,
          [this](const QString& value) {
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
  bool hasImage = false;
  QPointer<QDialog> activeDialog;
  PageView* view;
  QLabel* status = new QLabel;
  QLabel* review = new QLabel;
  QLabel* languageInfo = new QLabel;
  QComboBox* paragraphs = new QComboBox;
  QTreeWidget* words = new QTreeWidget;
  QComboBox* dpi = new QComboBox;
  int customDpiItemIndex = -1;
  QString customDpiString = QStringLiteral("300");
  QIntValidator* dpiValidator = nullptr;
  QMetaObject::Connection dpiEditConnection;
  QPushButton* editWord;
  QPushButton* splitParagraph;
  QPushButton* overrideButton;
  QPushButton* textLang;
  QPushButton* projectButton;
  QPushButton* paragraphOcr;
  QPushButton* pageOcr;
  QPushButton* gptOcr;
  QPushButton* compareButton;
  QCheckBox* compareOverlay;
  QLabel* runStats;
  QPushButton* confirm;
  QPushButton* exportButton;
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
}  // namespace document_ocr
