// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "../NullTaskStatus.h"
#include "../TiffReader.h"
#include "../filters/document_ocr/Engine.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <iostream>
#include <vector>

TEST_CASE("Document OCR converts docTR JSON geometry and validates its input", "[document-ocr]") {
  const QByteArray json = R"({
    "doctr_info": {"version":"0.11.0", "detection_model":"det", "recognition_model":"multilingual"},
    "pages": [{"dimensions":[200,100], "blocks":[
      {"geometry":[[0.1,0.2],[0.9,0.5]], "lines":[
        {"geometry":[[0.1,0.2],[0.9,0.4]], "words":[
          {"value":"číslo", "confidence":0.95, "geometry":[[0.11,0.21],[0.5,0.39]]}
        ]}
      ]}
    ]}]
  })";
  document_ocr::OcrModelResult result;
  QString error;
  REQUIRE(document_ocr::parseDoctrJson(json, QSize(100, 200), result, error));
  CHECK(error.isEmpty());
  CHECK(result.model == "doctr");
  CHECK(result.engineVersion == "0.11.0");
  CHECK(result.detectionModel == "det");
  CHECK(result.recognitionModel == "multilingual");
  REQUIRE(result.paragraphs.size() == 1);
  const auto& paragraph = result.paragraphs.first();
  CHECK(paragraph.box == QRect(10, 40, 80, 60));
  REQUIRE(paragraph.lines.size() == 1);
  REQUIRE(paragraph.lines.first().words.size() == 1);
  const auto& word = paragraph.lines.first().words.first();
  CHECK(word.text == QStringLiteral("číslo"));
  CHECK(word.box == QRect(11, 42, 39, 36));
  REQUIRE(word.confidence);
  CHECK(*word.confidence == Catch::Approx(0.95));

  REQUIRE_FALSE(document_ocr::parseDoctrJson(json, QSize(200, 100), result, error));
  CHECK(result.paragraphs.isEmpty());
  CHECK_FALSE(error.isEmpty());
  QByteArray invalid = json;
  invalid.replace("[0.11,0.21],[0.5,0.39]", "[0.11,0.21],[1.5,0.39]");
  REQUIRE_FALSE(document_ocr::parseDoctrJson(invalid, QSize(100, 200), result, error));
  CHECK(result.paragraphs.isEmpty());
  invalid = json;
  invalid.replace("\"confidence\":0.95", "\"confidence\":1.95");
  REQUIRE_FALSE(document_ocr::parseDoctrJson(invalid, QSize(100, 200), result, error));
  CHECK_FALSE(error.isEmpty());

  REQUIRE(document_ocr::parseDoctrJson(R"({"pages":[{"dimensions":[200,100],"blocks":[]}]})", QSize(100, 200), result,
                                       error));
  CHECK(result.paragraphs.isEmpty());
}

TEST_CASE("Document OCR splits a docTR text block at paragraph-sized line gaps", "[document-ocr]") {
  const QByteArray json = R"({
    "pages": [{"dimensions":[200,100], "blocks":[
      {"geometry":[[0.05,0.05],[0.95,0.4]], "lines":[
        {"geometry":[[0.1,0.1],[0.9,0.15]], "words":[
          {"value":"first", "confidence":0.9, "geometry":[[0.1,0.1],[0.9,0.15]]}
        ]},
        {"geometry":[[0.1,0.16],[0.9,0.21]], "words":[
          {"value":"line", "confidence":0.9, "geometry":[[0.1,0.16],[0.9,0.21]]}
        ]},
        {"geometry":[[0.1,0.25],[0.9,0.3]], "words":[
          {"value":"next", "confidence":0.9, "geometry":[[0.1,0.25],[0.9,0.3]]}
        ]},
        {"geometry":[[0.1,0.31],[0.9,0.36]], "words":[
          {"value":"paragraph", "confidence":0.9, "geometry":[[0.1,0.31],[0.9,0.36]]}
        ]}
      ]}
    ]}]
  })";
  document_ocr::OcrModelResult result;
  QString error;
  REQUIRE(document_ocr::parseDoctrJson(json, QSize(100, 200), result, error));
  REQUIRE(result.paragraphs.size() == 2);

  const auto& first = result.paragraphs[0];
  CHECK(first.block == 0);
  CHECK(first.box == QRect(10, 20, 80, 22));
  REQUIRE(first.lines.size() == 2);
  CHECK(first.lines[0].words.first().text == QStringLiteral("first"));
  CHECK(first.lines[1].words.first().text == QStringLiteral("line"));

  const auto& second = result.paragraphs[1];
  CHECK(second.block == 0);
  CHECK(second.box == QRect(10, 50, 80, 22));
  REQUIRE(second.lines.size() == 2);
  CHECK(second.lines[0].words.first().text == QStringLiteral("next"));
  CHECK(second.lines[1].words.first().text == QStringLiteral("paragraph"));
}

TEST_CASE("Document OCR parses PERO JSON without requiring word confidence", "[document-ocr]") {
  const QByteArray json = R"({
    "pero_info": {"version":"0.8.0"},
    "pages": [{"dimensions":[200,100], "blocks":[
      {"geometry":[[0.1,0.2],[0.9,0.5]], "lines":[
        {"geometry":[[0.1,0.2],[0.9,0.4]], "words":[
          {"value":"číslo", "geometry":[[0.11,0.21],[0.5,0.39]]}
        ]}
      ]}
    ]}]
  })";
  document_ocr::OcrModelResult result;
  QString error;
  REQUIRE(document_ocr::parsePeroJson(json, QSize(100, 200), result, error));
  CHECK(error.isEmpty());
  CHECK(result.model == "pero");
  CHECK(result.engineVersion == "0.8.0");
  REQUIRE(result.paragraphs.size() == 1);
  REQUIRE(result.paragraphs.first().lines.size() == 1);
  REQUIRE(result.paragraphs.first().lines.first().words.size() == 1);
  const auto& word = result.paragraphs.first().lines.first().words.first();
  CHECK(word.text == QStringLiteral("číslo"));
  CHECK(word.box == QRect(11, 42, 39, 36));
  CHECK_FALSE(word.confidence);

  QByteArray invalid = json;
  invalid.replace("\"value\":\"číslo\"", "\"value\":\"číslo\",\"confidence\":1.5");
  REQUIRE_FALSE(document_ocr::parsePeroJson(invalid, QSize(100, 200), result, error));
  CHECK_FALSE(error.isEmpty());
}

TEST_CASE("Document OCR invokes docTR and reports failures", "[document-ocr]") {
#if defined(Q_OS_WIN)
  SKIP("The fixture uses POSIX executable scripts.");
#else
  QTemporaryDir directory;
  REQUIRE(directory.isValid());
  const QString executable = directory.filePath(QStringLiteral("fake doctr"));
  QFile script(executable);
  REQUIRE(script.open(QIODevice::WriteOnly));
  const QByteArray contents
      = "#!/bin/sh\n"
        "test -f \"$1\" && test \"$2\" = --output || exit 3\n"
        "printf '%s' '{\"pages\":[{\"dimensions\":[20,10],\"blocks\":[{\"geometry\":[[0,0],[1,1]],"
        "\"lines\":[{\"geometry\":[[0,0],[1,1]],\"words\":[{\"value\":\"text\",\"confidence\":0.8,"
        "\"geometry\":[[0,0],[1,1]]}]}]}]}]}' > \"$3\"\n";
  REQUIRE(script.write(contents) == contents.size());
  script.close();
  REQUIRE(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
  QImage image(10, 20, QImage::Format_RGB32);
  image.fill(Qt::white);
  NullTaskStatus status;
  document_ocr::OcrModelResult result;
  QString error;
  REQUIRE(document_ocr::recognizeDoctr(image, executable, result, error, status));
  REQUIRE(result.paragraphs.size() == 1);
  CHECK(result.paragraphs.first().lines.first().words.first().text == "text");
  REQUIRE_FALSE(document_ocr::recognizeDoctr(image, directory.filePath("missing"), result, error, status));
  CHECK(result.paragraphs.isEmpty());
  CHECK_FALSE(error.isEmpty());
#endif
}

TEST_CASE("Document OCR invokes PERO with the selected model and device", "[document-ocr]") {
#if defined(Q_OS_WIN)
  SKIP("The fixture uses POSIX executable scripts.");
#else
  QTemporaryDir directory;
  REQUIRE(directory.isValid());
  const QString executable = directory.filePath(QStringLiteral("fake pero"));
  QFile script(executable);
  REQUIRE(script.open(QIODevice::WriteOnly));
  const QByteArray contents
      = "#!/bin/sh\n"
        "test -f \"$1\" && test \"$2\" = --config && test \"$3\" = /tmp/model.ini && "
        "test \"$4\" = --device && test \"$5\" = gpu && test \"$6\" = --output || exit 3\n"
        "printf '%s' '{\"pero_info\":{\"version\":\"test\"},\"pages\":[{\"dimensions\":[20,10],"
        "\"blocks\":[{\"geometry\":[[0,0],[1,1]],\"lines\":[{\"geometry\":[[0,0],[1,1]],"
        "\"words\":[{\"value\":\"text\",\"geometry\":[[0,0],[1,1]]}]}]}]}]}' > \"$7\"\n";
  REQUIRE(script.write(contents) == contents.size());
  script.close();
  REQUIRE(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
  QImage image(10, 20, QImage::Format_RGB32);
  image.fill(Qt::white);
  NullTaskStatus status;
  document_ocr::OcrModelResult result;
  QString error;
  REQUIRE(document_ocr::recognizePero(image, executable, QStringLiteral("/tmp/model.ini"), QStringLiteral("gpu"),
                                      result, error, status));
  REQUIRE(result.paragraphs.size() == 1);
  CHECK(result.engineVersion == "test");
  CHECK(result.paragraphs.first().lines.first().words.first().text == "text");
  REQUIRE_FALSE(document_ocr::recognizePero(image, executable, QStringLiteral("/tmp/model.ini"),
                                            QStringLiteral("automatic"), result, error, status));
  CHECK(result.paragraphs.isEmpty());
  CHECK_FALSE(error.isEmpty());
#endif
}

TEST_CASE("Document OCR finds Chandra helpers when launched through a symbolic link", "[document-ocr]") {
#if defined(Q_OS_WIN)
  SKIP("The fixture uses POSIX symbolic links.");
#else
  QTemporaryDir directory;
  REQUIRE(directory.isValid());
  const QDir root(directory.path());
  REQUIRE(root.mkpath(QStringLiteral("build/share/scantailor2/chandra")));
  REQUIRE(root.mkpath(QStringLiteral("links")));
  const QString executable = root.filePath(QStringLiteral("build/scantailor2"));
  QFile executableFile(executable);
  REQUIRE(executableFile.open(QIODevice::WriteOnly));
  executableFile.close();
  const QString client = root.filePath(QStringLiteral("build/share/scantailor2/chandra/client.py"));
  QFile clientFile(client);
  REQUIRE(clientFile.open(QIODevice::WriteOnly));
  clientFile.close();
  const QString linkedExecutable = root.filePath(QStringLiteral("links/scantailor2"));
  REQUIRE(QFile::link(executable, linkedExecutable));

  CHECK(document_ocr::chandraClientPath(executable) == client);
  CHECK(document_ocr::chandraClientPath(linkedExecutable) == client);
  REQUIRE(clientFile.remove());
  CHECK(document_ocr::chandraClientPath(linkedExecutable).isEmpty());
#endif
}

TEST_CASE("Document OCR runs the Chandra client and reads its page Markdown", "[document-ocr]") {
  if (QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty()
      && QStandardPaths::findExecutable(QStringLiteral("python")).isEmpty()) {
    SKIP("Python is required for the optional Chandra client test.");
  }
  QTemporaryDir directory;
  REQUIRE(directory.isValid());
  const QString client = directory.filePath(QStringLiteral("fake client.py"));
  QFile script(client);
  REQUIRE(script.open(QIODevice::WriteOnly));
  const QByteArray contents
      = "import hashlib, json, pathlib, sys\n"
        "args = sys.argv[1:]\n"
        "assert pathlib.Path(args[0]).is_file()\n"
        "assert args[1:5] == ['--host', 'test-host', '--remote-project', '/remote/project']\n"
        "assert args[5] == '--output-dir' and args[7] == '--page-name'\n"
        "with pathlib.Path(__file__).with_name('hashes').open('a') as log:\n"
        "    log.write(hashlib.sha256(pathlib.Path(args[0]).read_bytes()).hexdigest() + '\\n')\n"
        "folder = pathlib.Path(args[6]); folder.mkdir(parents=True, exist_ok=True)\n"
        "(folder / (args[8] + '.md')).write_text('Chandra text', encoding='utf-8')\n"
        "print(json.dumps({'cache': 'hit'}))\n";
  REQUIRE(script.write(contents) == contents.size());
  script.close();
  QImage image(10, 20, QImage::Format_RGB32);
  image.fill(Qt::white);
  image.setText(QStringLiteral("source"), QStringLiteral("first"));
  NullTaskStatus status;
  document_ocr::OcrModelResult result;
  QString cache;
  QString error;
  const QString output = directory.filePath(QStringLiteral("scan_0060.tif"));
  REQUIRE(document_ocr::recognizeChandra(image, client, QStringLiteral("test-host"), QStringLiteral("/remote/project"),
                                         output, result, cache, error, status));
  CHECK(result.model == QStringLiteral("chandra"));
  CHECK(result.markdown == QStringLiteral("Chandra text"));
  CHECK(cache == QStringLiteral("hit"));
  QImage equivalent(10, 20, QImage::Format_ARGB32);
  equivalent.fill(Qt::white);
  equivalent.setDotsPerMeterX(image.dotsPerMeterX());
  equivalent.setDotsPerMeterY(image.dotsPerMeterY());
  equivalent.setText(QStringLiteral("source"), QStringLiteral("different metadata"));
  REQUIRE(document_ocr::recognizeChandra(equivalent, client, QStringLiteral("test-host"),
                                         QStringLiteral("/remote/project"), output, result, cache, error, status));
  QFile hashes(directory.filePath(QStringLiteral("hashes")));
  REQUIRE(hashes.open(QIODevice::ReadOnly));
  const QList<QByteArray> lines = hashes.readAll().trimmed().split('\n');
  REQUIRE(lines.size() == 2);
  CHECK(lines[0] == lines[1]);
  CHECK(image.text(QStringLiteral("source")) == QStringLiteral("first"));
  REQUIRE_FALSE(document_ocr::recognizeChandra(image, client, {}, QStringLiteral("/remote/project"), output, result,
                                               cache, error, status));
  CHECK_FALSE(error.isEmpty());
}

TEST_CASE("Document OCR runs Chandra on a configured SSH host and reuses the result", "[document-ocr-integration]") {
  const QString host = qEnvironmentVariable("SCANTAILOR_TEST_CHANDRA_HOST");
  const QString project = qEnvironmentVariable("SCANTAILOR_TEST_CHANDRA_PROJECT");
  const QString imagePath = qEnvironmentVariable("SCANTAILOR_TEST_CHANDRA_IMAGE");
  const QString client = qEnvironmentVariable("SCANTAILOR_TEST_CHANDRA_CLIENT");
  if (host.isEmpty() || project.isEmpty() || imagePath.isEmpty() || client.isEmpty()) {
    SKIP("Set SCANTAILOR_TEST_CHANDRA_HOST, _PROJECT, _IMAGE and _CLIENT for the remote GPU integration test.");
  }
  QFile imageFile(imagePath);
  REQUIRE(imageFile.open(QIODevice::ReadOnly));
  const QImage image = TiffReader::readImage(imageFile);
  REQUIRE_FALSE(image.isNull());
  QTemporaryDir directory;
  REQUIRE(directory.isValid());
  const QString output = directory.filePath(QStringLiteral("page.tif"));
  REQUIRE(QFileInfo::exists(client));
  NullTaskStatus status;
  document_ocr::OcrModelResult result;
  QString cache;
  QString error;
  REQUIRE(document_ocr::recognizeChandra(image, client, host, project, output, result, cache, error, status));
  REQUIRE_FALSE(result.markdown.isEmpty());
  const QString markdown = result.markdown;
  REQUIRE(document_ocr::recognizeChandra(image, client, host, project, output, result, cache, error, status));
  CHECK(cache == QStringLiteral("hit"));
  CHECK(result.markdown == markdown);
  REQUIRE(document_ocr::mergeChandraPages(client, output, {QStringLiteral("page")}, true, error, status));
  QFile combined(directory.filePath(QStringLiteral("chandra/document.md")));
  REQUIRE(combined.open(QIODevice::ReadOnly));
  const QString combinedText = QString::fromUtf8(combined.readAll());
  CHECK(combinedText.contains(QStringLiteral("<!-- Page 1: page -->")));
  const QRegularExpression imageLink(QStringLiteral(R"(!\[[^\]]*\]\(([^)]+)\))"));
  auto matches = imageLink.globalMatch(combinedText);
  while (matches.hasNext()) {
    const QString relative = matches.next().captured(1);
    CHECK(QFile::exists(directory.filePath(QStringLiteral("chandra/") + relative)));
  }
}

TEST_CASE("Document OCR runs the configured local docTR helper", "[document-ocr-integration]") {
  const QString executable = qEnvironmentVariable("SCANTAILOR_TEST_DOCTR");
  if (executable.isEmpty()) {
    SKIP("Set SCANTAILOR_TEST_DOCTR to a locally configured docTR launcher.");
  }
  const QString sampleImagePath = qEnvironmentVariable("SCANTAILOR_TEST_DOCTR_IMAGE");
  QImage image;
  if (!sampleImagePath.isEmpty()) {
    REQUIRE(image.load(sampleImagePath));
  } else {
    constexpr const char* rows[] = {"X...X...XXX...X......X.......XXX.", "X...X..X...X..X......X......X...X",
                                    "X...X..X...X..X......X......X...X", "XXXXX..XXXXX..X......X......X...X",
                                    "X...X..X...X..X......X......X...X", "X...X..X...X..X......X......X...X",
                                    "X...X..X...X..XXXXX..XXXXX...XXX."};
    image = QImage(500, 220, QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter painter(&image);
    for (int y = 0; y < 7; ++y) {
      for (int x = 0; rows[y][x]; ++x) {
        if (rows[y][x] == 'X') {
          painter.fillRect(100 + x * 8, 70 + y * 8, 8, 8, Qt::black);
        }
      }
    }
    painter.end();
  }
  NullTaskStatus status;
  document_ocr::OcrModelResult result;
  QString error;
  const bool recognized = document_ocr::recognizeDoctr(image, executable, result, error, status);
  INFO(error.toStdString());
  REQUIRE(recognized);
  REQUIRE_FALSE(result.paragraphs.isEmpty());
  CHECK_FALSE(result.paragraphs.first().lines.first().words.isEmpty());
  if (!sampleImagePath.isEmpty()) {
    CHECK(result.paragraphs.size() > 1);
  }
}

TEST_CASE("Document OCR compares configured real local engines on one page", "[document-ocr-integration]") {
  const QString imagePath = qEnvironmentVariable("SCANTAILOR_TEST_OCR_IMAGE");
  const QString doctr = qEnvironmentVariable("SCANTAILOR_TEST_DOCTR");
  const QString pero = qEnvironmentVariable("SCANTAILOR_TEST_PERO");
  const QString peroConfig = qEnvironmentVariable("SCANTAILOR_TEST_PERO_CONFIG");
  if (imagePath.isEmpty() || doctr.isEmpty() || pero.isEmpty() || peroConfig.isEmpty()) {
    SKIP("Set SCANTAILOR_TEST_OCR_IMAGE, SCANTAILOR_TEST_DOCTR, _PERO and _PERO_CONFIG.");
  }
  QFile file(imagePath);
  REQUIRE(file.open(QIODevice::ReadOnly));
  const QImage image = TiffReader::readImage(file);
  REQUIRE_FALSE(image.isNull());
  NullTaskStatus status;
  QString error;
  QList<document_ocr::Paragraph> tesseract;
  const bool tesseractOk
      = document_ocr::recognize(image, image.rect(), QStringLiteral("ces"), false, tesseract, error, status);
  INFO(error.toStdString());
  REQUIRE(tesseractOk);
  REQUIRE_FALSE(tesseract.isEmpty());
  document_ocr::OcrModelResult doctrResult;
  const bool doctrOk = document_ocr::recognizeDoctr(image, doctr, doctrResult, error, status);
  INFO(error.toStdString());
  REQUIRE(doctrOk);
  REQUIRE_FALSE(doctrResult.paragraphs.isEmpty());
  document_ocr::OcrModelResult peroResult;
  const bool peroOk
      = document_ocr::recognizePero(image, pero, peroConfig, QStringLiteral("cpu"), peroResult, error, status);
  INFO(error.toStdString());
  REQUIRE(peroOk);
  REQUIRE_FALSE(peroResult.paragraphs.isEmpty());

  const QByteArray geometry = QByteArrayLiteral("real-ocr-test");
  document_ocr::Page page;
  page.geometryKey = geometry;
  page.paragraphs = tesseract;
  document_ocr::OcrModelResult original;
  original.model = QStringLiteral("tesseract");
  original.geometryKey = geometry;
  original.paragraphs = tesseract;
  page.modelResults.emplace(original.model, original);
  doctrResult.geometryKey = geometry;
  peroResult.geometryKey = geometry;
  page.modelResults.emplace(QStringLiteral("doctr"), doctrResult);
  page.modelResults.emplace(QStringLiteral("pero"), peroResult);
  REQUIRE_FALSE(page.paragraphs.first().lines.isEmpty());
  REQUIRE_FALSE(page.paragraphs.first().lines.first().words.isEmpty());
  page.paragraphs.first().lines.first().words.first().text = QStringLiteral("manual-edit");
  const int changed = document_ocr::applyOcrMajority(page, geometry);
  REQUIRE(changed >= 0);
  CHECK(page.paragraphs.first().lines.first().words.first().text == QStringLiteral("manual-edit"));
  CHECK(page.modelResults.at(QStringLiteral("tesseract")).paragraphs.first().lines.first().words.first().text
        == tesseract.first().lines.first().words.first().text);
  const auto countWords = [](const QList<document_ocr::Paragraph>& paragraphs) {
    qsizetype count = 0;
    for (const auto& paragraph : paragraphs) {
      for (const auto& line : paragraph.lines) {
        count += line.words.size();
      }
    }
    return count;
  };
  std::cout << "Real OCR words (Tesseract/docTR/PERO): " << countWords(tesseract) << '/'
            << countWords(doctrResult.paragraphs) << '/' << countWords(peroResult.paragraphs)
            << "; majority changes: " << changed << '\n';
}

TEST_CASE("Document OCR preserves reading order, block identity and crop geometry") {
  const QByteArray hocr = R"(<html lang="en"><body><div class="ocr_page">
    <div class="ocr_carea"><p class="ocr_par" lang="ces" title="bbox 10 5 90 40">
      <span class="ocr_line" title="bbox 10 5 90 20; baseline -0.02 -3.5">
        <span class="ocrx_word" title="bbox 10 5 39 20">Příliš</span>
        <span class="ocrx_word" title="bbox 42 5 90 20">žluťoučký</span></span>
      <span class="ocr_line" title="bbox 10 25 40 40">
        <span class="ocrx_word" title="bbox 10 25 40 40">kůň.</span></span></p>
    <p class="ocr_par" lang="deu" title="bbox 5 45 80 60">
      <span class="ocr_line" title="bbox 5 45 80 60">
        <span class="ocrx_word" title="bbox 5 45 80 60">Grüße!</span></span></p></div>
    <div class="ocr_carea"><p class="ocr_par" title="bbox 1 1 30 18">
      <span class="ocr_line" title="bbox 1 1 30 18">
        <span class="ocrx_word" title="bbox 1 1 30 18">&amp;</span></span></p></div>
    </div></body></html>)";
  QList<document_ocr::Paragraph> result;
  QString error;
  const QString models = QStringLiteral("ces+deu");
  REQUIRE(document_ocr::parseHocr(hocr, QRect(120, 80, 100, 75), models, result, error));
  REQUIRE(result.size() == 3);
  CHECK(result[0].block == result[1].block);
  CHECK(result[0].block != result[2].block);
  CHECK(result[0].recognizedWith == models);
  CHECK(result[0].languageOverride.isEmpty());
  CHECK(result[0].box == QRect(130, 85, 80, 35));
  REQUIRE(result[0].lines.size() == 2);
  const auto& line = result[0].lines.first();
  CHECK(line.box == QRect(130, 85, 80, 15));
  CHECK(line.slope == Catch::Approx(-0.02));
  CHECK(line.intercept == Catch::Approx(-3.5));
  REQUIRE(line.words.size() == 2);
  CHECK(line.words[0].text == QStringLiteral("Příliš"));
  CHECK(line.words[1].text == QStringLiteral("žluťoučký"));
  CHECK(line.words[1].box == QRect(162, 85, 48, 15));
  CHECK(result[0].lines[1].words.first().text == QStringLiteral("kůň."));
  CHECK(result[1].lines.first().words.first().text == QStringLiteral("Grüße!"));
  CHECK(result[2].lines.first().words.first().text == "&");
}

TEST_CASE("Document OCR ignores language tags and rejects out-of-crop geometry") {
  const QByteArray hocr = R"(<div class="ocr_page"><div class="ocr_carea">
    <p class="ocr_par" lang="ces" title="bbox 0 0 100 20"><span class="ocr_line" title="bbox 0 0 100 20">
    <span class="ocrx_word" title="bbox 0 0 40 20">Praha</span>
    <span class="ocrx_word" lang="deu" title="bbox 50 0 100 20">Köln</span></span></p></div></div>)";
  QList<document_ocr::Paragraph> result;
  QString error;
  REQUIRE(document_ocr::parseHocr(hocr, QRect(50, 90, 100, 20), QStringLiteral("ces+deu"), result, error));
  REQUIRE(result.size() == 1);
  REQUIRE_FALSE(document_ocr::parseHocr(hocr, QRect(50, 90, 80, 20), QStringLiteral("ces+deu"), result, error));
  CHECK(result.isEmpty());
  CHECK_FALSE(error.isEmpty());
}

TEST_CASE("Document OCR recognizes a cropped page with one local Tesseract pass") {
  QString error;
  const auto available = document_ocr::installedLanguages(error);
  if (available.isEmpty()) {
    SKIP(error.toStdString());
  }
  const QString models = available.contains("eng") ? QStringLiteral("eng") : available.first();
  constexpr const char* rows[]
      = {"X...X...XXX...X......X.......XXX.", "X...X..X...X..X......X......X...X", "X...X..X...X..X......X......X...X",
         "XXXXX..XXXXX..X......X......X...X", "X...X..X...X..X......X......X...X", "X...X..X...X..X......X......X...X",
         "X...X..X...X..XXXXX..XXXXX...XXX."};
  const QRect crop(90, 60, 328, 96);
  QImage page(500, 220, QImage::Format_RGB32);
  page.fill(Qt::white);
  QPainter painter(&page);
  for (int y = 0; y < 7; ++y) {
    for (int x = 0; rows[y][x]; ++x) {
      if (rows[y][x] == 'X') {
        painter.fillRect(crop.x() + 32 + x * 8, crop.y() + 20 + y * 8, 8, 8, Qt::black);
      }
    }
  }
  painter.end();

  QList<document_ocr::Paragraph> result;
  NullTaskStatus status;
  document_ocr::RecognitionStatistics statistics;
  std::vector<document_ocr::RecognitionStage> progressStages;
  const document_ocr::RecognitionProgressCallback progress
      = [&progressStages](document_ocr::RecognitionStage stage, int, int, const document_ocr::RecognitionStatistics&) {
          progressStages.push_back(stage);
        };
  REQUIRE_FALSE(document_ocr::recognize(page, crop, models + "+no-such-model", true, result, error, status));
  CHECK(error.contains("no-such-model"));

  REQUIRE(document_ocr::recognize(page, crop, models, true, result, error, status, &statistics, progress));
  CHECK(statistics.otsuAttempted);
  CHECK(statistics.otsuCompleted);
  CHECK_FALSE(statistics.adaptiveOtsuAttempted);
  CHECK_FALSE(statistics.ovisAttempted);
  CHECK(statistics.otsuBoxes > 0);
  CHECK(statistics.candidateBoxes == statistics.otsuBoxes);
  CHECK(statistics.totalMilliseconds >= statistics.otsuMilliseconds);
  CHECK(std::find(progressStages.cbegin(), progressStages.cend(), document_ocr::RecognitionStage::Otsu)
        != progressStages.cend());
  CHECK(std::find(progressStages.cbegin(), progressStages.cend(), document_ocr::RecognitionStage::Complete)
        != progressStages.cend());
  REQUIRE_FALSE(result.isEmpty());
  REQUIRE_FALSE(result.first().lines.isEmpty());
  REQUIRE_FALSE(result.first().lines.first().words.isEmpty());
  CHECK(result.first().recognizedWith == models);
  CHECK(crop.contains(result.first().lines.first().words.first().box));
}
