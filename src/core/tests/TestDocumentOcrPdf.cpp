// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "ImageAllocationLimit.h"
#include "filters/document_ocr/Model.h"
#include "filters/document_ocr/Pdf.h"

#include <QFile>
#include <QGuiApplication>
#include <QImageReader>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QXmlStreamReader>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>

namespace {
QByteArray runPoppler(const QString& program, const QStringList& arguments) {
  QProcess process;
  process.start(program, arguments);
  REQUIRE(process.waitForFinished());
  INFO(process.readAllStandardError().toStdString());
  REQUIRE(process.exitCode() == 0);
  return process.readAllStandardOutput();
}
}  // namespace

TEST_CASE("Searchable page PDF rejects oversized resampling before replacing the output", "[document-ocr-pdf]") {
  const int initialLimit = QImageReader::allocationLimit();
  const auto restore = qScopeGuard([initialLimit] { ImageAllocationLimit::setLimitMb(initialLimit, nullptr); });
  int effectiveLimit = 0;
  REQUIRE(ImageAllocationLimit::setLimitMb(1, &effectiveLimit) == ImageAllocationLimit::UpdateResult::Applied);
  if (effectiveLimit != 1) {
    SKIP("The environment overrides the Qt allocation limit.");
  }
  QTemporaryDir directory(QStringLiteral("ocr-pdf-test-XXXXXX"));
  REQUIRE(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("keep.pdf"));
  QFile existing(path);
  REQUIRE(existing.open(QIODevice::WriteOnly));
  REQUIRE(existing.write("original") == 8);
  existing.close();
  QImage raster(150, 150, QImage::Format_RGB32);
  raster.fill(Qt::white);
  raster.setDotsPerMeterX(qRound(150 / 0.0254));
  raster.setDotsPerMeterY(raster.dotsPerMeterX());
  QString error;
  CHECK_FALSE(document_ocr::exportPagePdf(path, raster, {}, 2400, error));
  CHECK(error.contains("limit"));
  REQUIRE(existing.open(QIODevice::ReadOnly));
  CHECK(existing.readAll() == "original");
}

TEST_CASE("Searchable page PDF refuses unmatched approved OCR corrections", "[document-ocr-pdf]") {
  QTemporaryDir directory;
  REQUIRE(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("keep.pdf"));
  QFile existing(path);
  REQUIRE(existing.open(QIODevice::WriteOnly));
  REQUIRE(existing.write("original") == 8);
  existing.close();
  document_ocr::Page page;
  page.geometryKey = QByteArrayLiteral("current");
  page.corrections.append({QByteArrayLiteral("current"), QRect(10, 10, 20, 20), QStringLiteral("corrected")});
  QImage raster(100, 100, QImage::Format_RGB32);
  raster.fill(Qt::white);
  raster.setDotsPerMeterX(qRound(300 / 0.0254));
  raster.setDotsPerMeterY(raster.dotsPerMeterX());
  QString error;
  CHECK_FALSE(document_ocr::exportPagePdf(path, raster, page, 300, error));
  CHECK(error.contains("corrections"));
  REQUIRE(existing.open(QIODevice::ReadOnly));
  CHECK(existing.readAll() == "original");
}

TEST_CASE("Searchable page PDF keeps corrected Unicode, physical geometry and invisible text", "[document-ocr-pdf]") {
  const QString textTool = QStandardPaths::findExecutable(QStringLiteral("pdftotext"));
  const QString imagesTool = QStandardPaths::findExecutable(QStringLiteral("pdfimages"));
  const QString renderTool = QStandardPaths::findExecutable(QStringLiteral("pdftoppm"));
  if (textTool.isEmpty() || imagesTool.isEmpty() || renderTool.isEmpty()) {
    SKIP("Poppler command-line utilities are not installed.");
  }
  int argc = 3;
  char name[] = "core_tests", platformOption[] = "-platform", platform[] = "offscreen";
  char* argv[] = {name, platformOption, platform, nullptr};
  QGuiApplication app(argc, argv);
  QTemporaryDir directory(QStringLiteral("ocr-pdf-test-XXXXXX"));
  REQUIRE(directory.isValid());
  QImage raster(1200, 600, QImage::Format_RGB32);
  raster.fill(Qt::white);
  for (int y = 0; y < raster.height(); ++y) {
    std::fill_n(reinterpret_cast<QRgb*>(raster.scanLine(y)), 100, qRgb(0, 0, 0));
  }
  raster.setDotsPerMeterX(qRound(300 / 0.0254));
  raster.setDotsPerMeterY(qRound(200 / 0.0254));
  document_ocr::Line line;
  line.box = QRect(120, 195, 780, 35);
  line.intercept = -10;
  line.slope = 0.06;
  line.words
      = {{QStringLiteral("Příliš"), QRect(120, 199, 210, 26)}, {QStringLiteral("Grüße"), QRect(600, 228, 260, 26)}};
  document_ocr::Paragraph paragraph;
  paragraph.lines.append(line);
  document_ocr::Page page;
  page.paragraphs.append(paragraph);
  for (const int dpi : {150, 300}) {
    CAPTURE(dpi);
    const QString path = directory.filePath(QString::number(dpi) + ".pdf");
    QString error;
    const bool success = document_ocr::exportPagePdf(path, raster, page, dpi, error);
    INFO(error.toStdString());
    REQUIRE(success);
    const QByteArray listing = runPoppler(imagesTool, {"-list", path});
    const QRegularExpression dimensions(QStringLiteral(R"(\bimage\s+%1\s+%2\b)").arg(4 * dpi).arg(3 * dpi));
    CHECK(dimensions.match(QString::fromLatin1(listing)).hasMatch());

    const QByteArray extracted = runPoppler(textTool, {"-bbox", "-enc", "UTF-8", path, "-"});
    INFO(extracted.toStdString());
    QXmlStreamReader xml(extracted);
    QMap<QString, QRectF> boxes;
    int pages = 0;
    while (!xml.atEnd()) {
      xml.readNext();
      if (!xml.isStartElement()) {
        continue;
      }
      const auto attr = xml.attributes();
      if (xml.name() == QLatin1String("page")) {
        ++pages;
        CHECK(attr.value("width").toDouble() == Catch::Approx(288).margin(0.1));
        CHECK(attr.value("height").toDouble() == Catch::Approx(216).margin(0.1));
      } else if (xml.name() == QLatin1String("word")) {
        const QRectF box(QPointF(attr.value("xMin").toDouble(), attr.value("yMin").toDouble()),
                         QPointF(attr.value("xMax").toDouble(), attr.value("yMax").toDouble()));
        boxes.insert(xml.readElementText(), box);
      }
    }

    REQUIRE_FALSE(xml.hasError());
    CHECK(pages == 1);
    REQUIRE(boxes.size() == 2);
    for (const auto& word : line.words) {
      REQUIRE(boxes.contains(word.text));
      const auto box = boxes.value(word.text);
      CHECK(box.left() == Catch::Approx(word.box.x() * 72.0 / 300).margin(1));
      CHECK(box.width() == Catch::Approx(word.box.width() * 72.0 / 300).margin(1));
      CHECK(box.top() == Catch::Approx(word.box.y() * 72.0 / 200).margin(2));
    }
    const double offset = boxes.value(line.words[1].text).top() - boxes.value(line.words[0].text).top();
    CHECK(offset == Catch::Approx(480 * line.slope * 72.0 / 200).margin(1));

    const QImage rendered = QImage::fromData(runPoppler(renderTool, {"-r", "72", path}), "PPM");
    REQUIRE(rendered.size() == QSize(288, 216));
    CHECK(rendered.pixelColor(10, 100) == QColor(Qt::black));
    const QString reference = directory.filePath(QStringLiteral("raster-only.pdf"));
    REQUIRE(document_ocr::exportPagePdf(reference, raster, {}, dpi, error));
    const QImage rasterOnly = QImage::fromData(runPoppler(renderTool, {"-r", "72", reference}), "PPM");
    CHECK(rendered == rasterOnly);
  }
}

TEST_CASE("Searchable page PDF uses the selected OCR result", "[document-ocr-pdf]") {
  const QString textTool = QStandardPaths::findExecutable(QStringLiteral("pdftotext"));
  if (textTool.isEmpty()) {
    SKIP("Poppler text extraction utility is not installed.");
  }
  int argc = 3;
  char name[] = "core_tests", platformOption[] = "-platform", platform[] = "offscreen";
  char* argv[] = {name, platformOption, platform, nullptr};
  QGuiApplication app(argc, argv);
  QTemporaryDir directory(QStringLiteral("ocr-selected-output-test-XXXXXX"));
  REQUIRE(directory.isValid());

  QImage raster(600, 200, QImage::Format_RGB32);
  raster.fill(Qt::white);
  raster.setDotsPerMeterX(qRound(300 / 0.0254));
  raster.setDotsPerMeterY(raster.dotsPerMeterX());
  const auto paragraphWithWord = [](const QString& text, const QRect& box) {
    document_ocr::Paragraph paragraph;
    paragraph.box = box;
    paragraph.lines.append(document_ocr::Line{box, 0, 0, {{text, box}}});
    return paragraph;
  };
  document_ocr::Page page;
  page.geometryKey = QByteArrayLiteral("current-raster");
  page.paragraphs.append(paragraphWithWord(QStringLiteral("TesseractResult"), QRect(50, 80, 250, 40)));
  page.outputModel = document_ocr::OutputModel::DocTR;
  document_ocr::OcrModelResult doctr;
  doctr.model = QStringLiteral("doctr");
  doctr.geometryKey = page.geometryKey;
  doctr.rasterSize = raster.size();
  doctr.paragraphs.append(paragraphWithWord(QStringLiteral("DocTRResult"), QRect(50, 140, 250, 40)));
  page.modelResults.emplace(doctr.model, doctr);

  const QString path = directory.filePath(QStringLiteral("selected.pdf"));
  QString error;
  REQUIRE(document_ocr::exportPagePdf(path, raster, page, 300, error));
  const QByteArray extracted = runPoppler(textTool, {"-enc", "UTF-8", path, "-"});
  CHECK(extracted.contains("DocTRResult"));
  CHECK_FALSE(extracted.contains("TesseractResult"));
  REQUIRE(document_ocr::correctOutputWord(page, 0, 0, 0, QStringLiteral("ApprovedCorrection"), page.geometryKey));
  REQUIRE(document_ocr::exportPagePdf(path, raster, page, 300, error));
  const QByteArray corrected = runPoppler(textTool, {"-enc", "UTF-8", path, "-"});
  CHECK(corrected.contains("ApprovedCorrection"));
  CHECK_FALSE(corrected.contains("DocTRResult"));

  page.corrections.clear();
  page.modelResults.at(QStringLiteral("doctr")).paragraphs[0].lines[0].words
      = {{QStringLiteral("500"), QRect(50, 140, 180, 40)}, {QStringLiteral("C."), QRect(230, 140, 70, 40)}};
  REQUIRE(document_ocr::correctOutputGroup(page, 0, 0, 0, 2, QStringLiteral("500°C."), page.geometryKey));
  REQUIRE(document_ocr::exportPagePdf(path, raster, page, 300, error));
  const QByteArray grouped = runPoppler(textTool, {"-enc", "UTF-8", path, "-"});
  CHECK(grouped.contains(QStringLiteral("500°C.").toUtf8()));
  CHECK_FALSE(grouped.contains(" C."));

  page.corrections.clear();
  page.modelResults.at(QStringLiteral("doctr")).paragraphs[0].lines[0].words = {
      {QStringLiteral("Keep"), QRect(50, 140, 180, 40)}, {QStringLiteral("Hallucination"), QRect(240, 140, 200, 40)}};
  REQUIRE(document_ocr::approveOutputGroup(page, 0, 0, 0, 1, page.geometryKey));
  REQUIRE(document_ocr::exportPagePdf(path, raster, page, 300, error));
  const QByteArray approved = runPoppler(textTool, {"-enc", "UTF-8", path, "-"});
  CHECK(approved.contains("Keep"));
  CHECK(approved.contains("Hallucination"));
  REQUIRE(document_ocr::omitOutputGroup(page, 0, 0, 1, 1, page.geometryKey));
  REQUIRE(document_ocr::exportPagePdf(path, raster, page, 300, error));
  const QByteArray omitted = runPoppler(textTool, {"-enc", "UTF-8", path, "-"});
  CHECK(omitted.contains("Keep"));
  CHECK_FALSE(omitted.contains("Hallucination"));

  page.corrections.clear();
  page.modelResults.at(QStringLiteral("doctr")).paragraphs[0].lines[0].words
      = {{QStringLiteral("-"), QRect(50, 140, 5, 40)}, {QStringLiteral("VZUPsměřuje"), QRect(58, 140, 220, 40)}};
  REQUIRE(document_ocr::correctOutputGroup(page, 0, 0, 0, 2, QStringLiteral("- VZUP směřuje"), page.geometryKey));
  REQUIRE(document_ocr::exportPagePdf(path, raster, page, 300, error));
  const QByteArray split = runPoppler(textTool, {"-enc", "UTF-8", path, "-"});
  CHECK(split.contains(QStringLiteral("VZUP směřuje").toUtf8()));
  CHECK_FALSE(split.contains(QStringLiteral("VZUPsměřuje").toUtf8()));
}
