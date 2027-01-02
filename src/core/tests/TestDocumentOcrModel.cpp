// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "filters/document_ocr/Model.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("Document OCR chooses a stable output default per page", "[document-ocr]") {
  using namespace document_ocr;
  Page defaultPage;
  CHECK(outputModelForPage(defaultPage) == OutputModel::Tesseract);
  CHECK(outputModelId(OutputModel::Pero) == QStringLiteral("pero"));
  CHECK(outputModelName(OutputModel::Pero) == QStringLiteral("PERO"));
  defaultPage.lastOcrAttempt = OcrAttemptStatus::NoText;
  CHECK(outputModelForPage(defaultPage) == OutputModel::DocTR);
  defaultPage.outputModel = OutputModel::Tesseract;
  CHECK(outputModelForPage(defaultPage) == OutputModel::Tesseract);

  Page peroOnly;
  OcrModelResult pero;
  pero.model = QStringLiteral("pero");
  pero.paragraphs.append(Paragraph{});
  peroOnly.modelResults.emplace(pero.model, pero);
  CHECK(outputModelForPage(peroOnly) == OutputModel::Pero);
  CHECK(outputParagraphs(peroOnly).size() == 1);
}

TEST_CASE("Document OCR prefers an OCR majority before consulting Chandra Markdown", "[document-ocr]") {
  using namespace document_ocr;
  const auto majority
      = resolveConsensusReading({QStringLiteral("Slitiny,"), QStringLiteral("slitiny"), QStringLiteral("SLITINY.")}, {},
                                {}, QStringLiteral("different"));
  REQUIRE(majority);
  CHECK(majority->text == QStringLiteral("Slitiny,"));
  CHECK(majority->source == ConsensusSource::OcrMajority);
  CHECK(majority->votes == 3);

  const auto chandra = resolveConsensusReading(
      {QStringLiteral("soo“c,"), QStringLiteral("soo°¢."), QStringLiteral("500 C.")},
      {QStringLiteral("do"), QStringLiteral("teplot")}, {QStringLiteral("vody"), QStringLiteral("a")},
      QStringLiteral("## Page\n\nDo teplot 500°C vody a dalších hodnot.\n\n![Do teplot 500°C vody a graf](plot.webp)"));
  REQUIRE(chandra);
  CHECK(chandra->text == QStringLiteral("500°C"));
  CHECK(chandra->source == ConsensusSource::ChandraMarkdown);
  CHECK(chandra->votes == 0);
}

TEST_CASE("Document OCR leaves ambiguous Chandra context unresolved", "[document-ocr]") {
  using namespace document_ocr;
  CHECK_FALSE(resolveConsensusReading(
      {QStringLiteral("první"), QStringLiteral("druhé"), QStringLiteral("třetí")},
      {QStringLiteral("v"), QStringLiteral("textu")}, {QStringLiteral("na"), QStringLiteral("stránce")},
      QStringLiteral("V textu jediné řešení na stránce.\n\nV textu jiné řešení na stránce.")));
  CHECK_FALSE(resolveConsensusReading({QStringLiteral("první"), QStringLiteral("druhé"), QStringLiteral("třetí")},
                                      {QStringLiteral("bez")}, {QStringLiteral("kontextu")},
                                      QStringLiteral("Bez kontextu nehledej náhodná slova.")));
}

TEST_CASE("Approved OCR corrections are independent of the selected engine", "[document-ocr]") {
  using namespace document_ocr;
  const QByteArray geometry = QByteArrayLiteral("current");
  Paragraph paragraph;
  paragraph.box = QRect(0, 0, 200, 30);
  paragraph.lines.append(Line{paragraph.box, 0, 0, {{QStringLiteral("wrong"), QRect(10, 5, 40, 20)}}});
  Page page;
  page.geometryKey = geometry;
  page.rasterSize = QSize(200, 30);
  page.paragraphs = {paragraph};
  for (const QString& name : {QStringLiteral("tesseract"), QStringLiteral("doctr"), QStringLiteral("pero")}) {
    OcrModelResult result;
    result.model = name;
    result.geometryKey = geometry;
    result.paragraphs = {paragraph};
    if (name != QStringLiteral("tesseract")) {
      result.paragraphs[0].lines[0].words[0].text = name;
      result.paragraphs[0].lines[0].words[0].box.translate(2, 0);
    }
    page.modelResults.emplace(name, result);
  }
  REQUIRE(correctOutputWord(page, 0, 0, 0, QStringLiteral("right"), geometry));
  CHECK(page.paragraphs[0].lines[0].words[0].text == QStringLiteral("wrong"));
  CHECK(page.modelResults.at(QStringLiteral("doctr")).paragraphs[0].lines[0].words[0].text == QStringLiteral("doctr"));
  for (const OutputModel model : {OutputModel::Tesseract, OutputModel::DocTR, OutputModel::Pero}) {
    page.outputModel = model;
    CHECK(unresolvedOcrCorrections(page) == 0);
    CHECK(outputParagraphs(page)[0].lines[0].words[0].text == QStringLiteral("right"));
  }
  REQUIRE(correctOutputWord(page, 0, 0, 0, QStringLiteral("revised"), geometry));
  REQUIRE(page.corrections.size() == 1);
  page.outputModel = OutputModel::Tesseract;
  CHECK(outputParagraphs(page)[0].lines[0].words[0].text == QStringLiteral("revised"));
  QDomDocument document;
  const auto restored = fromXml(toXml(page, document));
  REQUIRE(restored);
  CHECK(restored->corrections.size() == 1);
  CHECK(outputParagraphs(*restored)[0].lines[0].words[0].text == QStringLiteral("revised"));
  Page scaled = *restored;
  scalePageForRaster(scaled, QSize(400, 60));
  CHECK(scaled.corrections[0].box == QRect(20, 10, 80, 40));
  CHECK(unresolvedOcrCorrections(scaled) == 0);
  Page legacy = page;
  legacy.modelResults.clear();
  QDomDocument legacyDocument;
  const auto restoredLegacy = fromXml(toXml(legacy, legacyDocument));
  REQUIRE(restoredLegacy);
  REQUIRE(restoredLegacy->corrections.size() == 1);
  scalePageForRaster(legacy, QSize(400, 60));
  CHECK(legacy.corrections[0].box == QRect(20, 10, 80, 40));

  page.outputModel = OutputModel::DocTR;
  auto& doctrWords = page.modelResults.at(QStringLiteral("doctr")).paragraphs[0].lines[0].words;
  doctrWords[0].box = QRect(10, 5, 20, 20);
  doctrWords.append({QStringLiteral("split"), QRect(30, 5, 20, 20)});
  CHECK(unresolvedOcrCorrections(page) == 1);
  CHECK(outputParagraphs(page)[0].lines[0].words[0].text == QStringLiteral("doctr"));
  CHECK_FALSE(correctOutputWord(page, 0, 0, 0, QStringLiteral("replacement"), geometry));
  doctrWords.removeLast();
  doctrWords[0].box = QRect(10, 5, 65, 20);
  CHECK(unresolvedOcrCorrections(page) == 1);
  CHECK(outputParagraphs(page)[0].lines[0].words[0].text == QStringLiteral("doctr"));
  page.outputModel = OutputModel::Tesseract;
  page.confirmed = true;
  CHECK_FALSE(correctOutputWord(page, 0, 0, 0, QStringLiteral("replacement"), geometry));
}

TEST_CASE("OCR review approvals preserve output and follow exact text, geometry and model", "[document-ocr]") {
  using namespace document_ocr;
  Page page;
  page.geometryKey = QByteArrayLiteral("current");
  page.rasterSize = QSize(200, 40);
  Paragraph paragraph;
  paragraph.box = QRect(0, 0, 200, 40);
  paragraph.lines.append(Line{paragraph.box, 0, 0, {{"500", QRect(10, 5, 30, 20)}, {"C.", QRect(42, 5, 20, 20)}}});
  page.paragraphs = {paragraph};
  for (const QString& name : {QStringLiteral("tesseract"), QStringLiteral("doctr")}) {
    OcrModelResult result;
    result.model = name;
    result.geometryKey = page.geometryKey;
    result.paragraphs = page.paragraphs;
    page.modelResults.emplace(name, result);
  }
  const QRect box = QRect(10, 5, 30, 20).united(QRect(42, 5, 20, 20));
  REQUIRE(approveOutputGroup(page, 0, 0, 0, 2, page.geometryKey));
  REQUIRE(approveOutputGroup(page, 0, 0, 0, 2, page.geometryKey));
  REQUIRE(page.reviewApprovals.size() == 1);
  CHECK(page.corrections.isEmpty());
  CHECK(unresolvedOcrCorrections(page) == 0);
  CHECK(isOutputReviewApproved(page, outputParagraphs(page), box, QStringLiteral("500 C."), page.geometryKey));
  CHECK(currentOutputReviewApprovals(page, outputParagraphs(page), page.geometryKey).size() == 1);
  CHECK_FALSE(isOutputReviewApproved(page, outputParagraphs(page), box, QStringLiteral("other"), page.geometryKey));
  CHECK_FALSE(isOutputReviewApproved(page, outputParagraphs(page), box, QStringLiteral("500 C."), "old"));
  CHECK(outputParagraphs(page)[0].lines[0].words.size() == 2);

  QDomDocument document;
  const auto restored = fromXml(toXml(page, document));
  REQUIRE(restored);
  CHECK(restored->reviewApprovals.size() == 1);
  CHECK(
      isOutputReviewApproved(*restored, outputParagraphs(*restored), box, QStringLiteral("500 C."), page.geometryKey));
  Page switched = *restored;
  switched.outputModel = OutputModel::DocTR;
  CHECK_FALSE(
      isOutputReviewApproved(switched, outputParagraphs(switched), box, QStringLiteral("500 C."), page.geometryKey));
  switched.outputModel = OutputModel::Tesseract;
  switched.paragraphs[0].lines[0].words[0].text = QStringLiteral("600");
  CHECK_FALSE(
      isOutputReviewApproved(switched, outputParagraphs(switched), box, QStringLiteral("500 C."), page.geometryKey));
  switched = *restored;
  switched.stale = true;
  CHECK_FALSE(approveOutputGroup(switched, 0, 0, 0, 2, page.geometryKey));
  CHECK_FALSE(
      isOutputReviewApproved(switched, outputParagraphs(switched), box, QStringLiteral("500 C."), page.geometryKey));
  switched = *restored;
  switched.confirmed = true;
  CHECK_FALSE(approveOutputGroup(switched, 0, 0, 0, 2, page.geometryKey));

  Page scaled = *restored;
  scalePageForRaster(scaled, QSize(400, 80));
  CHECK(isOutputReviewApproved(scaled, outputParagraphs(scaled), QRect(20, 10, 104, 40), QStringLiteral("500 C."),
                               page.geometryKey));
  Page ambiguous = *restored;
  ambiguous.paragraphs[0].lines[0].words.append(ambiguous.paragraphs[0].lines[0].words[0]);
  ambiguous.paragraphs[0].lines[0].words.append(ambiguous.paragraphs[0].lines[0].words[1]);
  CHECK_FALSE(
      isOutputReviewApproved(ambiguous, outputParagraphs(ambiguous), box, QStringLiteral("500 C."), page.geometryKey));
  CHECK(currentOutputReviewApprovals(ambiguous, outputParagraphs(ambiguous), page.geometryKey).isEmpty());
  CHECK_FALSE(approveOutputGroup(ambiguous, 0, 0, 0, 2, page.geometryKey));
}

TEST_CASE("Omitted OCR words are reversible persistent corrections", "[document-ocr]") {
  using namespace document_ocr;
  Page page;
  page.geometryKey = QByteArrayLiteral("current");
  Paragraph paragraph;
  paragraph.box = QRect(0, 0, 200, 30);
  paragraph.lines.append(
      Line{paragraph.box,
           0,
           0,
           {{"keep", QRect(5, 5, 30, 20)}, {"ghost", QRect(40, 5, 40, 20)}, {"word", QRect(85, 5, 35, 20)}}});
  page.paragraphs = {paragraph};
  REQUIRE(omitOutputGroup(page, 0, 0, 1, 2, page.geometryKey));
  REQUIRE(page.corrections.size() == 1);
  CHECK(page.corrections[0].omitted);
  CHECK_FALSE(page.corrections[0].restoreCorrection);
  CHECK(outputParagraphs(page)[0].lines[0].words.size() == 1);
  CHECK(page.paragraphs[0].lines[0].words.size() == 3);
  CHECK(unresolvedOcrCorrections(page) == 0);
  QDomDocument document;
  const auto restored = fromXml(toXml(page, document));
  REQUIRE(restored);
  CHECK(restored->corrections[0].omitted);
  CHECK(restored->corrections[0].omissionSource == QStringLiteral("ghost word"));
  CHECK(restored->corrections[0].omissionModel == QStringLiteral("tesseract"));
  CHECK(outputParagraphs(*restored)[0].lines[0].words.size() == 1);
  Page changed = *restored;
  changed.paragraphs[0].lines[0].words[1].text = QStringLiteral("different");
  CHECK(unresolvedOcrCorrections(changed) == 1);
  CHECK(outputParagraphs(changed)[0].lines[0].words.size() == 3);
  changed = *restored;
  OcrModelResult doctr;
  doctr.model = QStringLiteral("doctr");
  doctr.geometryKey = page.geometryKey;
  doctr.paragraphs = page.paragraphs;
  changed.modelResults.emplace(doctr.model, doctr);
  changed.outputModel = OutputModel::DocTR;
  CHECK(unresolvedOcrCorrections(changed) == 1);
  CHECK(outputParagraphs(changed)[0].lines[0].words.size() == 3);
  changed = *restored;
  changed.paragraphs[0].lines[0].words[1].box.translate(100, 0);
  CHECK(unresolvedOcrCorrections(changed) == 1);
  changed = *restored;
  changed.corrections.clear();
  REQUIRE(correctOutputWord(changed, 0, 0, 1, QStringLiteral("corrected"), changed.geometryKey));
  REQUIRE(omitOutputGroup(changed, 0, 0, 1, 1, changed.geometryKey));
  CHECK(changed.corrections[0].restoreCorrection);
  CHECK(changed.corrections[0].text == QStringLiteral("corrected"));
  QDomDocument second;
  const auto restoredCorrection = fromXml(toXml(changed, second));
  REQUIRE(restoredCorrection);
  CHECK(restoredCorrection->corrections[0].restoreCorrection);
  CHECK(restoredCorrection->corrections[0].omissionSource == QStringLiteral("ghost"));
  changed.confirmed = true;
  CHECK_FALSE(omitOutputGroup(changed, 0, 0, 0, 1, changed.geometryKey));
}

TEST_CASE("OCR consensus does not treat a tie as a majority", "[document-ocr]") {
  using namespace document_ocr;
  CHECK_FALSE(resolveConsensusReading({"one", "one", "two", "two"}, {}, {}, {}));
  const auto chandra = alignChandraWords({"before", "wrong", "after"}, "before right after");
  REQUIRE(chandra.size() == 3);
  CHECK(chandra[1] == QStringLiteral("right"));
  CHECK(alignChandraWords({"before", "wrong", "after"}, "before right after before other after")[1].isEmpty());

  const QString markdown = QStringLiteral("right ![image](right) before [right](https://example.invalid/right) after");
  QList<QPair<int, int>> ranges;
  const auto linked = alignChandraWords({"before", "wrong", "after"}, markdown, &ranges);
  REQUIRE(linked[1] == QStringLiteral("right"));
  REQUIRE(ranges.size() == 3);
  CHECK((ranges[0] == QPair<int, int>{-1, -1}));
  CHECK(ranges[1].first == markdown.indexOf(QStringLiteral("[right]")) + 1);
  CHECK(markdown.mid(ranges[1].first, ranges[1].second - ranges[1].first) == QStringLiteral("right"));
  alignChandraWords({"before", "wrong", "after"}, "before right after before other after", &ranges);
  CHECK((ranges[1] == QPair<int, int>{-1, -1}));
  const auto hyphen = alignChandraWords({"soustavy", "zirkonium", "-", "železo"}, "soustavy zirkonium - železo");
  CHECK(hyphen[1] == QStringLiteral("zirkonium"));
  CHECK(hyphen[2].isEmpty());
  const auto punctuation = alignChandraWords({"before", "wrong", "after"}, "before right, after", &ranges);
  CHECK(punctuation[1] == QStringLiteral("right,"));
  CHECK(ranges[1].second - ranges[1].first == 6);
}

TEST_CASE("Chandra context suggests a whole split OCR reading without losing punctuation", "[document-ocr]") {
  using namespace document_ocr;
  const QStringList words{"páru", "do", "teplot", "500", "C.", "Výhodou", "je", "nízký"};
  const auto groups = alignChandraGroups(words, "páru do teplot 500°C. Výhodou je nízký");
  REQUIRE(groups.size() == 1);
  CHECK(groups[0].start == 3);
  CHECK(groups[0].count == 2);
  CHECK(groups[0].text == QStringLiteral("500°C."));
  const QString linkedMarkdown = QStringLiteral("páru do teplot [500°C.](unit) Výhodou je nízký");
  const auto linkedGroups = alignChandraGroups(words, linkedMarkdown);
  REQUIRE(linkedGroups.size() == 1);
  CHECK(linkedMarkdown.mid(linkedGroups[0].markdownStart, linkedGroups[0].markdownEnd - linkedGroups[0].markdownStart)
        == QStringLiteral("500°C."));
  const auto expanded = alignChandraGroups({"the", "word", "NewYork", "today", "is"}, "the word New York today is");
  REQUIRE(expanded.size() == 1);
  CHECK(expanded[0].start == 2);
  CHECK(expanded[0].count == 1);
  CHECK(expanded[0].text == QStringLiteral("New York"));
  CHECK(
      alignChandraGroups({"do", "teplot", "500", "C.", "Výhodou"}, "do teplot 500°C. Výhodou do teplot 600°C. Výhodou")
          .isEmpty());
  CHECK(alignChandraGroups({"500", "C.", "Výhodou"}, "500°C. Výhodou").isEmpty());
  CHECK(
      alignChandraGroups({"páru", "do", "teplot", "500", "C.", "Výhodou"}, "páru do teplot 500 C. Výhodou").isEmpty());
  CHECK(alignChandraGroups({"soustavy", "zirkonium", "-", "železo"}, "soustavy zirkonium - železo").isEmpty());
  const auto hyphen = alignChandraGroups({"soustavy", "zirkonium", "železo"}, "soustavy zirkonium - železo");
  REQUIRE(hyphen.size() == 1);
  CHECK(hyphen[0].text == QStringLiteral("zirkonium -"));
  const auto joinedHyphen = alignChandraGroups({"soustavy", "zirkonium -", "železo"}, "soustavy zirkonium - železo");
  REQUIRE(joinedHyphen.size() == 1);
  CHECK(joinedHyphen[0].text == QStringLiteral("zirkonium -"));
  CHECK(alignChandraGroups(
            {"určené", "pro", "vodu", "a", "přehřátou", "průřez", "pro", "tepelné", "neutrony", "a", "dobrá"},
            "určené pro vodu a přehřátou průřez pro tepelné neutrony a dobrá")
            .isEmpty());
  const auto differentWords
      = alignChandraGroups({"určené", "pro", "vodu", "a", "přehřátou"}, "určené pro tepelné neutrony a přehřátou");
  REQUIRE(differentWords.size() == 1);
  CHECK(differentWords[0].text == QStringLiteral("tepelné neutrony"));
}

TEST_CASE("Grouped OCR corrections survive persistence and different segmentation", "[document-ocr]") {
  using namespace document_ocr;
  Page page;
  page.geometryKey = QByteArrayLiteral("current");
  page.rasterSize = QSize(200, 40);
  Paragraph paragraph;
  paragraph.box = QRect(0, 0, 200, 40);
  paragraph.lines.append(Line{paragraph.box,
                              0,
                              0,
                              {{"teplot", QRect(0, 5, 25, 20)},
                               {"500", QRect(30, 5, 30, 20)},
                               {"C.", QRect(62, 5, 10, 20)},
                               {"Výhodou", QRect(80, 5, 45, 20)}}});
  page.paragraphs = {paragraph};
  OcrModelResult doctr;
  doctr.model = QStringLiteral("doctr");
  doctr.geometryKey = page.geometryKey;
  doctr.paragraphs = {paragraph};
  auto& doctrWords = doctr.paragraphs[0].lines[0].words;
  doctrWords[1] = {QStringLiteral("incorrect"), QRect(30, 5, 42, 20)};
  doctrWords.removeAt(2);
  page.modelResults.emplace(doctr.model, doctr);
  REQUIRE(correctOutputGroup(page, 0, 0, 1, 2, QStringLiteral("500°C."), page.geometryKey));
  REQUIRE(page.corrections.size() == 1);
  CHECK(page.corrections[0].group);
  REQUIRE(outputParagraphs(page)[0].lines[0].words.size() == 3);
  CHECK(outputParagraphs(page)[0].lines[0].words[1].text == QStringLiteral("500°C."));
  CHECK(page.paragraphs[0].lines[0].words.size() == 4);
  REQUIRE(correctOutputWord(page, 0, 0, 1, QStringLiteral("500°C!"), page.geometryKey));
  REQUIRE(page.corrections.size() == 1);
  REQUIRE(correctOutputWord(page, 0, 0, 2, QStringLiteral("Benefit"), page.geometryKey));
  CHECK(outputParagraphs(page)[0].lines[0].words[2].text == QStringLiteral("Benefit"));

  QDomDocument doc;
  const auto restored = fromXml(toXml(page, doc));
  REQUIRE(restored);
  CHECK(restored->corrections[0].group);
  CHECK(outputParagraphs(*restored)[0].lines[0].words[1].text == QStringLiteral("500°C!"));
  Page switched = *restored;
  switched.outputModel = OutputModel::DocTR;
  CHECK(unresolvedOcrCorrections(switched) == 0);
  CHECK(outputParagraphs(switched)[0].lines[0].words[1].text == QStringLiteral("500°C!"));
  CHECK(outputParagraphs(switched)[0].lines[0].words[2].text == QStringLiteral("Benefit"));
  switched.modelResults.at(QStringLiteral("doctr")).paragraphs[0].lines[0].words[1].box = QRect(30, 5, 80, 20);
  CHECK(unresolvedOcrCorrections(switched) > 0);
  CHECK_FALSE(correctOutputGroup(page, 0, 0, 2, 2, QStringLiteral("bad"), page.geometryKey));

  Page expanded = *restored;
  expanded.corrections.clear();
  expanded.outputModel = OutputModel::DocTR;
  REQUIRE(correctOutputGroup(expanded, 0, 0, 1, 1, QStringLiteral("five hundred"), page.geometryKey));
  CHECK(expanded.corrections[0].group);
  expanded.outputModel = OutputModel::Tesseract;
  CHECK(unresolvedOcrCorrections(expanded) == 0);
  CHECK(outputParagraphs(expanded)[0].lines[0].words[1].text == QStringLiteral("five hundred"));

  Page conflict = page;
  conflict.corrections.clear();
  REQUIRE(correctOutputWord(conflict, 0, 0, 1, QStringLiteral("500"), page.geometryKey));
  CHECK_FALSE(correctOutputGroup(conflict, 0, 0, 1, 2, QStringLiteral("500°C."), page.geometryKey));
  REQUIRE(conflict.corrections.size() == 1);
  CHECK(outputParagraphs(conflict)[0].lines[0].words[1].text == QStringLiteral("500"));
}

TEST_CASE("Grouped OCR corrections prefer a unique exact box over partial matches", "[document-ocr]") {
  using namespace document_ocr;
  Page page;
  page.geometryKey = QByteArrayLiteral("current");
  Paragraph paragraph;
  paragraph.box = QRect(0, 0, 240, 30);
  paragraph.lines.append(Line{paragraph.box,
                              0,
                              0,
                              {{"paliv", QRect(0, 5, 35, 20)},
                               {"-", QRect(40, 5, 4, 20)},
                               {"VZUPsměřuje", QRect(46, 5, 100, 20)},
                               {"k", QRect(155, 5, 8, 20)}}});
  page.paragraphs = {paragraph};

  SECTION("a short punctuation mark is corrected with the adjacent long word") {
    REQUIRE(correctOutputWord(page, 0, 0, 0, QStringLiteral("paliva"), page.geometryKey));
    REQUIRE(correctOutputGroup(page, 0, 0, 1, 2, QStringLiteral("- VZUP směřuje"), page.geometryKey));
    CHECK(unresolvedOcrCorrections(page) == 0);
    CHECK(outputParagraphs(page)[0].lines[0].words[0].text == QStringLiteral("paliva"));
    CHECK(outputParagraphs(page)[0].lines[0].words[1].text == QStringLiteral("- VZUP směřuje"));
    QDomDocument document;
    const auto restored = fromXml(toXml(page, document));
    REQUIRE(restored);
    CHECK(unresolvedOcrCorrections(*restored) == 0);
    CHECK(outputParagraphs(*restored)[0].lines[0].words[1].text == QStringLiteral("- VZUP směřuje"));
    Page changed = *restored;
    changed.paragraphs[0].lines[0].words[2].text = QStringLiteral("different");
    CHECK(unresolvedOcrCorrections(changed) == 1);
    CHECK(outputParagraphs(changed)[0].lines[0].words[2].text == QStringLiteral("different"));
    changed = *restored;
    OcrModelResult doctr;
    doctr.model = QStringLiteral("doctr");
    doctr.geometryKey = page.geometryKey;
    doctr.paragraphs = page.paragraphs;
    changed.modelResults.emplace(doctr.model, doctr);
    changed.outputModel = OutputModel::DocTR;
    CHECK(unresolvedOcrCorrections(changed) == 1);
    CHECK(outputParagraphs(changed)[0].lines[0].words[2].text == QStringLiteral("VZUPsměřuje"));
  }
  SECTION("omission uses the same unambiguous exact match") {
    REQUIRE(omitOutputGroup(page, 0, 0, 1, 2, page.geometryKey));
    CHECK(unresolvedOcrCorrections(page) == 0);
    CHECK(outputParagraphs(page)[0].lines[0].words.size() == 2);
  }
  SECTION("multiple exact matches remain ambiguous") {
    page.paragraphs[0].lines[0].words[1].box = QRect(46, 5, 4, 20);
    CHECK_FALSE(correctOutputGroup(page, 0, 0, 1, 2, QStringLiteral("- VZUP směřuje"), page.geometryKey));
    CHECK(page.corrections.isEmpty());
    CHECK_FALSE(omitOutputGroup(page, 0, 0, 1, 2, page.geometryKey));
    CHECK(page.corrections.isEmpty());
  }
}

TEST_CASE("A selected OCR group can explicitly replace its contained correction", "[document-ocr]") {
  using namespace document_ocr;
  const QByteArray geometry = QByteArrayLiteral("current");
  const QRect numberBox(10, 5, 17, 20);
  const QRect phaseBox(53, 5, 137, 20);
  const QRect groupBox = numberBox.united(phaseBox);
  Paragraph paragraph;
  paragraph.box = QRect(0, 0, 220, 40);
  paragraph.lines = {{paragraph.box, 0, 0, {{"2", numberBox}, {"-fáze.", phaseBox}}}};
  OcrModelResult pero;
  pero.model = QStringLiteral("pero");
  pero.geometryKey = geometry;
  pero.paragraphs = {paragraph};
  Page page;
  page.geometryKey = geometry;
  page.rasterSize = QSize(220, 40);
  page.outputModel = OutputModel::Pero;
  page.modelResults.emplace(pero.model, pero);
  OcrCorrection existing{geometry, phaseBox, QStringLiteral("β-fáze.")};
  existing.anchorModel = QStringLiteral("pero");
  existing.anchorSource = QStringLiteral("-fáze.");
  existing.anchorCount = 1;
  page.corrections.append(existing);

  REQUIRE(unresolvedOcrCorrections(page) == 0);
  CHECK_FALSE(correctOutputGroup(page, 0, 0, 0, 2, QStringLiteral("β-fáze."), geometry));
  REQUIRE(page.corrections.size() == 1);
  CHECK(page.corrections[0].box == phaseBox);
  CHECK(outputParagraphs(page)[0].lines[0].words.size() == 2);

  REQUIRE(replaceOutputGroup(page, 0, 0, 0, 2, QStringLiteral("β-fáze."), geometry));
  REQUIRE(page.corrections.size() == 1);
  CHECK(page.corrections[0].box == groupBox);
  CHECK(page.corrections[0].group);
  CHECK(page.corrections[0].anchorSource == QStringLiteral("2 -fáze."));
  CHECK(page.corrections[0].anchorCount == 2);
  CHECK(unresolvedOcrCorrections(page) == 0);
  const auto corrected = outputParagraphs(page);
  REQUIRE(corrected[0].lines[0].words.size() == 1);
  CHECK(corrected[0].lines[0].words[0].text == QStringLiteral("β-fáze."));
  CHECK(corrected[0].lines[0].words[0].box == groupBox);
}

TEST_CASE("A selected OCR group can replace an unresolved correction from a segmentation change", "[document-ocr]") {
  using namespace document_ocr;
  const QByteArray geometry = QByteArrayLiteral("current");
  const QRect firstBox(10, 5, 60, 20);
  const QRect secondBox(65, 5, 10, 20);
  const QRect groupBox = firstBox.united(secondBox);
  Paragraph paragraph;
  paragraph.box = QRect(0, 0, 140, 40);
  paragraph.lines = {{paragraph.box, 0, 0, {{"xi", firstBox}, {"leži", secondBox}, {"zbytek", QRect(80, 5, 40, 20)}}}};
  OcrModelResult pero;
  pero.model = QStringLiteral("pero");
  pero.geometryKey = geometry;
  pero.paragraphs = {paragraph};
  Page page;
  page.geometryKey = geometry;
  page.rasterSize = QSize(140, 40);
  page.outputModel = OutputModel::Pero;
  page.modelResults.emplace(pero.model, pero);
  OcrCorrection existing{geometry, groupBox, QStringLiteral("old correction")};
  existing.group = true;
  page.corrections.append(existing);

  REQUIRE(unresolvedOcrCorrections(page) == 1);
  REQUIRE(replaceOutputGroup(page, 0, 0, 0, 2, QStringLiteral("xī leži"), geometry));
  REQUIRE(page.corrections.size() == 1);
  CHECK(page.corrections[0].group);
  CHECK(page.corrections[0].anchorSource == QStringLiteral("xi leži"));
  CHECK(page.corrections[0].anchorCount == 2);
  CHECK(unresolvedOcrCorrections(page) == 0);
  const auto corrected = outputParagraphs(page);
  REQUIRE(corrected[0].lines[0].words.size() == 2);
  CHECK(corrected[0].lines[0].words[0].text == QStringLiteral("xī leži"));
  CHECK(corrected[0].lines[0].words[1].text == QStringLiteral("zbytek"));
}

TEST_CASE("A selected OCR group replaces an applied correction using its exact box", "[document-ocr]") {
  using namespace document_ocr;
  const QByteArray geometry = QByteArrayLiteral("current");
  const QRect firstBox(10, 5, 80, 20);
  const QRect secondBox(90, 5, 20, 20);
  const QRect groupBox = firstBox.united(secondBox);
  Paragraph paragraph;
  paragraph.box = QRect(0, 0, 180, 40);
  paragraph.lines
      = {{paragraph.box, 0, 0, {{"raw", firstBox}, {"second", secondBox}, {"tail", QRect(120, 5, 40, 20)}}}};
  OcrModelResult pero;
  pero.model = QStringLiteral("pero");
  pero.geometryKey = geometry;
  pero.paragraphs = {paragraph};
  Page page;
  page.geometryKey = geometry;
  page.rasterSize = QSize(180, 40);
  page.outputModel = OutputModel::Pero;
  page.modelResults.emplace(pero.model, pero);
  OcrCorrection existing{geometry, firstBox, QStringLiteral("edited")};
  existing.anchorModel = QStringLiteral("pero");
  existing.anchorSource = QStringLiteral("raw");
  existing.anchorCount = 1;
  page.corrections.append(existing);

  REQUIRE(unresolvedOcrCorrections(page) == 0);
  REQUIRE(outputParagraphs(page)[0].lines[0].words[0].text == QStringLiteral("edited"));
  REQUIRE(replaceOutputGroup(page, 0, 0, 0, 2, QStringLiteral("new group"), geometry));
  REQUIRE(page.corrections.size() == 1);
  CHECK(page.corrections[0].box == groupBox);
  CHECK(page.corrections[0].anchorSource == QStringLiteral("raw second"));
  CHECK(page.corrections[0].anchorCount == 2);
  CHECK(unresolvedOcrCorrections(page) == 0);
  const auto corrected = outputParagraphs(page);
  REQUIRE(corrected[0].lines[0].words.size() == 2);
  CHECK(corrected[0].lines[0].words[0].text == QStringLiteral("new group"));
  CHECK(corrected[0].lines[0].words[1].text == QStringLiteral("tail"));
}

TEST_CASE("Grouped OCR corrections can cross a spurious line break", "[document-ocr]") {
  using namespace document_ocr;
  const QByteArray geometry = QByteArrayLiteral("current");
  const QRect firstBox(265, 114, 108, 105);
  const QRect secondBox(449, 114, 244, 105);
  Paragraph paragraph;
  paragraph.box = QRect(265, 114, 726, 105);
  paragraph.lines = {{QRect(firstBox), 0, 0, {{QStringLiteral("VY"), firstBox}}},
                     {QRect(449, 114, 542, 105),
                      0,
                      0,
                      {{QStringLiteral("OJOVY"), secondBox}, {QStringLiteral("ZAVOD"), QRect(740, 114, 251, 105)}}}};
  OcrModelResult pero;
  pero.model = QStringLiteral("pero");
  pero.geometryKey = geometry;
  pero.paragraphs = {paragraph};
  Page page;
  page.geometryKey = geometry;
  page.model = QStringLiteral("pero");
  page.paragraphs = {paragraph};
  page.outputModel = OutputModel::Pero;
  page.modelResults.emplace(pero.model, pero);

  Page differentLines = page;
  differentLines.modelResults.at(QStringLiteral("pero")).paragraphs[0].lines[1].words[0].box.translate(0, 180);
  CHECK_FALSE(correctOutputGroup(differentLines, 0, 0, 0, 2, QStringLiteral("VYVOJOVY"), geometry));
  CHECK(isOutputWordGroupValid(pero.paragraphs, 0, 0, 0, 2));
  REQUIRE(correctOutputGroup(page, 0, 0, 0, 2, QStringLiteral("VYVOJOVY"), geometry));
  CHECK(unresolvedOcrCorrections(page) == 0);

  const auto corrected = outputParagraphs(page);
  REQUIRE(corrected[0].lines[0].words.size() == 1);
  CHECK(corrected[0].lines[0].words[0].text == QStringLiteral("VYVOJOVY"));
  CHECK(corrected[0].lines[0].words[0].box == firstBox.united(secondBox));
  REQUIRE(corrected[0].lines[1].words.size() == 1);
  CHECK(corrected[0].lines[1].words[0].text == QStringLiteral("ZAVOD"));

  QDomDocument document;
  const auto restored = fromXml(toXml(page, document));
  REQUIRE(restored);
  CHECK(unresolvedOcrCorrections(*restored) == 0);
  CHECK(outputParagraphs(*restored)[0].lines[0].words[0].text == QStringLiteral("VYVOJOVY"));
}

TEST_CASE("Document OCR applies only unambiguous majority readings without overwriting edits", "[document-ocr]") {
  using namespace document_ocr;
  const QByteArray geometry = QByteArrayLiteral("current");
  const QRect firstBox(10, 10, 40, 20);
  const QRect secondBox(70, 10, 40, 20);
  Paragraph paragraph;
  paragraph.lines.append(
      Line{QRect(10, 10, 100, 20), 0, 0, {{QStringLiteral("wrong,"), firstBox}, {QStringLiteral("old"), secondBox}}});
  Page page;
  page.geometryKey = geometry;
  page.paragraphs.append(paragraph);
  for (const QString& name : {QStringLiteral("tesseract"), QStringLiteral("doctr"), QStringLiteral("pero")}) {
    OcrModelResult result;
    result.model = name;
    result.geometryKey = geometry;
    result.paragraphs.append(paragraph);
    if (name != QStringLiteral("tesseract")) {
      result.paragraphs[0].lines[0].words[0].text = QStringLiteral("right");
      result.paragraphs[0].lines[0].words[1].text = QStringLiteral("new");
    }
    page.modelResults.emplace(name, result);
  }
  page.paragraphs[0].lines[0].words[1].text = QStringLiteral("manual");
  CHECK(applyOcrMajority(page, geometry) == 1);
  CHECK(page.paragraphs[0].lines[0].words[0].text == QStringLiteral("right,"));
  CHECK(page.paragraphs[0].lines[0].words[1].text == QStringLiteral("manual"));
  CHECK(page.modelResults.at(QStringLiteral("tesseract")).paragraphs[0].lines[0].words[0].text
        == QStringLiteral("wrong,"));
  CHECK(applyOcrMajority(page, geometry) == 0);

  page.paragraphs[0].lines[0].words[0].text = QStringLiteral("wrong,");
  page.confirmed = true;
  CHECK(applyOcrMajority(page, geometry) == 0);
  page.confirmed = false;
  page.outputModel = OutputModel::DocTR;
  CHECK(applyOcrMajority(page, geometry) == 0);
  page.outputModel = OutputModel::Tesseract;
  page.modelResults.at(QStringLiteral("pero")).geometryKey = QByteArrayLiteral("old");
  CHECK(applyOcrMajority(page, geometry) == 0);

  page.modelResults.at(QStringLiteral("pero")).geometryKey = geometry;
  page.modelResults.at(QStringLiteral("doctr"))
      .paragraphs[0]
      .lines[0]
      .words.append({QStringLiteral("duplicate"), firstBox});
  CHECK(applyOcrMajority(page, geometry) == 0);
  CHECK(page.paragraphs[0].lines[0].words[0].text == QStringLiteral("wrong,"));

  page.modelResults.at(QStringLiteral("doctr")).paragraphs[0].lines[0].words.removeLast();
  page.modelResults.at(QStringLiteral("tesseract")).paragraphs[0].lines[0].words[0].text = QStringLiteral("--");
  page.paragraphs[0].lines[0].words[0].text = QStringLiteral("--");
  CHECK(applyOcrMajority(page, geometry) == 0);
  CHECK(page.paragraphs[0].lines[0].words[0].text == QStringLiteral("--"));
}

TEST_CASE("Document OCR majority handles box overlap, segmentation, and punctuation conservatively", "[document-ocr]") {
  using namespace document_ocr;
  const QByteArray geometry = QByteArrayLiteral("current");
  const QRect sourceBox(10, 10, 40, 20);
  const auto makePage = [&] {
    Paragraph paragraph;
    paragraph.box = QRect(10, 10, 100, 20);
    paragraph.lines.append(Line{paragraph.box, 0, 0, {{QStringLiteral("wrong"), sourceBox}}});
    Page page;
    page.geometryKey = geometry;
    page.paragraphs.append(paragraph);
    for (const QString& name : {QStringLiteral("tesseract"), QStringLiteral("doctr"), QStringLiteral("pero")}) {
      OcrModelResult result;
      result.model = name;
      result.geometryKey = geometry;
      result.paragraphs.append(paragraph);
      if (name != QStringLiteral("tesseract")) {
        result.paragraphs[0].lines[0].words[0].text = QStringLiteral("right");
      }
      page.modelResults.emplace(name, result);
    }
    return page;
  };
  SECTION("substantial unique overlap is sufficient") {
    Page page = makePage();
    for (const QString& name : {QStringLiteral("doctr"), QStringLiteral("pero")}) {
      page.modelResults.at(name).paragraphs[0].lines[0].words[0].box = QRect(28, 10, 40, 20);
    }
    CHECK(applyOcrMajority(page, geometry) == 1);
    CHECK(page.paragraphs[0].lines[0].words[0].text == QStringLiteral("right"));
  }
  SECTION("a split alternative cannot replace the original word") {
    Page page = makePage();
    auto& words = page.modelResults.at(QStringLiteral("doctr")).paragraphs[0].lines[0].words;
    words[0].box = QRect(10, 10, 24, 20);
    words.append({QStringLiteral("suffix"), QRect(34, 10, 16, 20)});
    CHECK(applyOcrMajority(page, geometry) == 0);
    CHECK(page.paragraphs[0].lines[0].words[0].text == QStringLiteral("wrong"));
  }
  SECTION("an alternative spanning two source words cannot be used") {
    Page page = makePage();
    page.paragraphs[0].lines[0].words.append({QStringLiteral("next"), QRect(50, 10, 30, 20)});
    page.modelResults.at(QStringLiteral("tesseract"))
        .paragraphs[0]
        .lines[0]
        .words.append({QStringLiteral("next"), QRect(50, 10, 30, 20)});
    for (const QString& name : {QStringLiteral("doctr"), QStringLiteral("pero")}) {
      page.modelResults.at(name).paragraphs[0].lines[0].words[0].box = QRect(10, 10, 70, 20);
    }
    CHECK(applyOcrMajority(page, geometry) == 0);
    CHECK(page.paragraphs[0].lines[0].words[0].text == QStringLiteral("wrong"));
  }
  SECTION("unanimous missing punctuation is restored") {
    Page page = makePage();
    for (const QString& name : {QStringLiteral("doctr"), QStringLiteral("pero")}) {
      page.modelResults.at(name).paragraphs[0].lines[0].words[0].text = QStringLiteral("/19/");
    }
    CHECK(applyOcrMajority(page, geometry) == 1);
    CHECK(page.paragraphs[0].lines[0].words[0].text == QStringLiteral("/19/"));
  }
  SECTION("disagreeing missing punctuation is left for review") {
    Page page = makePage();
    page.modelResults.at(QStringLiteral("doctr")).paragraphs[0].lines[0].words[0].text = QStringLiteral("/19/");
    page.modelResults.at(QStringLiteral("pero")).paragraphs[0].lines[0].words[0].text = QStringLiteral("/19");
    CHECK(applyOcrMajority(page, geometry) == 0);
    CHECK(page.paragraphs[0].lines[0].words[0].text == QStringLiteral("wrong"));
  }
}

TEST_CASE("Document OCR skips oversized majority comparisons without modifying the page", "[document-ocr]") {
  using namespace document_ocr;
  Page page;
  page.geometryKey = QByteArrayLiteral("current");
  Paragraph paragraph;
  Line line;
  line.box = QRect(0, 0, 3000, 10);
  for (int index = 0; index < 3000; ++index) {
    line.words.append({QStringLiteral("original"), QRect(index, 0, 1, 10)});
  }
  paragraph.box = line.box;
  paragraph.lines.append(line);
  page.paragraphs.append(paragraph);
  for (const QString& name : {QStringLiteral("tesseract"), QStringLiteral("doctr"), QStringLiteral("pero")}) {
    OcrModelResult result;
    result.model = name;
    result.geometryKey = page.geometryKey;
    result.paragraphs.append(paragraph);
    if (name != QStringLiteral("tesseract")) {
      result.paragraphs[0].lines[0].words[0].text = QStringLiteral("changed");
    }
    page.modelResults.emplace(name, result);
  }
  CHECK(applyOcrMajority(page, page.geometryKey) == -1);
  CHECK(page.paragraphs[0].lines[0].words[0].text == QStringLiteral("original"));
}

TEST_CASE("Document OCR persists text-only Chandra attempt results", "[document-ocr]") {
  using namespace document_ocr;
  Page page;
  page.geometryKey = QByteArrayLiteral("page-geometry");
  OcrModelResult chandra;
  chandra.model = QStringLiteral("chandra");
  chandra.geometryKey = page.geometryKey;
  chandra.markdown = QStringLiteral("# Page\n\nText without word boxes.");
  page.modelResults.emplace(chandra.model, chandra);
  setModelAttemptStatus(page, chandra.model, OcrAttemptStatus::TextFound);
  QDomDocument document;
  document.appendChild(toXml(page, document));
  CHECK(document.documentElement().attribute(QStringLiteral("chandra-attempt")) == QStringLiteral("text-found"));
  CHECK(document.documentElement().firstChildElement(QStringLiteral("ocr-attempts")).isNull());
  const auto restored = fromXml(document.documentElement());
  REQUIRE(restored);
  CHECK(modelAttemptStatus(*restored, QStringLiteral("chandra")) == OcrAttemptStatus::TextFound);
  CHECK(restored->modelResults.at(QStringLiteral("chandra")).markdown == chandra.markdown);
  document.documentElement().setAttribute(QStringLiteral("chandra-attempt"), QStringLiteral("invalid"));
  CHECK_FALSE(fromXml(document.documentElement()));
}

TEST_CASE("Document OCR preserves corrected Tesseract text and model-specific results", "[document-ocr]") {
  using namespace document_ocr;
  Page page;
  page.geometryKey = "page-at-source-resolution";
  page.model = "tesseract";
  page.confirmed = true;
  Paragraph paragraph;
  paragraph.box = QRect(50, 80, 320, 130);
  paragraph.recognizedWith = "ces+deu";
  paragraph.block = 2;
  const QRect box(55, 85, 180, 34);
  paragraph.lines.append(Line{box, 0.02, -4.1, {{QStringLiteral("číslo"), box}}});
  page.paragraphs.append(paragraph);

  OcrModelResult markdown;
  markdown.model = "python-markdown-model";
  setModelAttemptStatus(page, QStringLiteral("chandra"), OcrAttemptStatus::NoText);
  markdown.markdown = "# Recognized page\n\nText without OCR coordinates.";
  page.modelResults.emplace(markdown.model, markdown);
  OcrModelResult boxed;
  boxed.model = "python-layout-model";
  boxed.geometryKey = "processed-raster-key";
  boxed.words.append({QStringLiteral("word"), QRect(5, 10, 40, 20)});
  page.modelResults.emplace(boxed.model, boxed);

  QDomDocument doc;
  doc.appendChild(toXml(page, doc));
  doc.elementsByTagName("paragraph").at(0).toElement().setAttribute("text-language", "cs");
  QDomDocument parsed;
  REQUIRE(parsed.setContent(doc.toByteArray()));
  const auto restored = fromXml(parsed.documentElement());
  REQUIRE(restored);
  CHECK(modelAttemptStatus(*restored, QStringLiteral("chandra")) == OcrAttemptStatus::NoText);
  REQUIRE(restored->paragraphs.size() == 1);
  CHECK(restored->confirmed);
  CHECK(restored->geometryKey == page.geometryKey);
  CHECK(restored->model == "tesseract");
  CHECK(restored->lastOcrAttempt == OcrAttemptStatus::NotAttempted);
  CHECK(restored->paragraphs.first().recognizedWith == "ces+deu");
  CHECK(restored->paragraphs.first().lines.first().words.first().text == QStringLiteral("číslo"));
  QDomDocument saved;
  saved.appendChild(toXml(*restored, saved));
  CHECK_FALSE(saved.elementsByTagName("paragraph").at(0).toElement().hasAttribute("text-language"));

  REQUIRE(restored->modelResults.size() == 2);
  const auto markdownResult = restored->modelResults.find(QStringLiteral("python-markdown-model"));
  REQUIRE(markdownResult != restored->modelResults.end());
  CHECK(markdownResult->second.geometryKey.isEmpty());
  CHECK(markdownResult->second.markdown == markdown.markdown);
  const auto boxedResult = restored->modelResults.find(QStringLiteral("python-layout-model"));
  REQUIRE(boxedResult != restored->modelResults.end());
  CHECK(boxedResult->second.geometryKey == "processed-raster-key");
  REQUIRE(boxedResult->second.words.size() == 1);
  CHECK(boxedResult->second.words.first().box == QRect(5, 10, 40, 20));

  doc.elementsByTagName("word").at(1).toElement().setAttribute("w", "-1");
  CHECK_FALSE(fromXml(doc.documentElement()));
}

TEST_CASE("Document OCR persists independent raw results and editable corrections", "[document-ocr]") {
  using namespace document_ocr;
  Page page;
  page.geometryKey = "same-image";
  page.rasterSize = QSize(100, 200);
  Paragraph paragraph;
  paragraph.box = QRect(5, 10, 80, 20);
  paragraph.lines.append(Line{paragraph.box, 0, 0, {{QStringLiteral("číslo"), paragraph.box}}});
  page.paragraphs.append(paragraph);
  page.outputModel = OutputModel::DocTR;
  OcrModelResult tesseract;
  tesseract.model = "tesseract";
  tesseract.geometryKey = page.geometryKey;
  tesseract.rasterSize = page.rasterSize;
  tesseract.paragraphs = page.paragraphs;
  page.modelResults.emplace(tesseract.model, tesseract);
  page.paragraphs.first().lines.first().words.first().text = QStringLiteral("opraveno");
  OcrModelResult doctr;
  doctr.model = "doctr";
  doctr.geometryKey = page.geometryKey;
  doctr.rasterSize = page.rasterSize;
  doctr.engineVersion = "0.11.0";
  doctr.recognitionModel = "multilingual";
  doctr.paragraphs = tesseract.paragraphs;
  doctr.paragraphs.first().lines.first().words.first().confidence = 0.91;
  page.modelResults.emplace(doctr.model, doctr);
  OcrModelResult pero;
  pero.model = QStringLiteral("pero");
  pero.geometryKey = page.geometryKey;
  pero.rasterSize = page.rasterSize;
  pero.paragraphs = tesseract.paragraphs;
  pero.paragraphs.first().lines.first().words.first().text = QStringLiteral("PERO");
  page.modelResults.emplace(pero.model, pero);
  setModelAttemptStatus(page, QStringLiteral("doctr"), OcrAttemptStatus::NoText);
  setModelAttemptStatus(page, QStringLiteral("pero"), OcrAttemptStatus::Failed);

  QDomDocument doc;
  doc.appendChild(toXml(page, doc));
  const auto restored = fromXml(doc.documentElement());
  REQUIRE(restored);
  CHECK(restored->paragraphs.first().lines.first().words.first().text == QStringLiteral("opraveno"));
  REQUIRE(restored->outputModel);
  CHECK(*restored->outputModel == OutputModel::DocTR);
  CHECK(outputParagraphs(*restored).first().lines.first().words.first().text == QStringLiteral("číslo"));
  CHECK(hasCurrentOutputText(*restored));
  CHECK(hasModelText(*restored, QStringLiteral("tesseract")));
  CHECK(modelAttemptStatus(*restored, QStringLiteral("tesseract")) == OcrAttemptStatus::TextFound);
  CHECK(modelAttemptStatus(*restored, QStringLiteral("doctr")) == OcrAttemptStatus::NoText);
  CHECK(modelAttemptStatus(*restored, QStringLiteral("pero")) == OcrAttemptStatus::Failed);
  const auto& original = restored->modelResults.at(QStringLiteral("tesseract"));
  CHECK(original.paragraphs.first().lines.first().words.first().text == QStringLiteral("číslo"));
  const auto& alternative = restored->modelResults.at(QStringLiteral("doctr"));
  CHECK(alternative.geometryKey == page.geometryKey);
  CHECK(alternative.engineVersion == "0.11.0");
  CHECK(alternative.recognitionModel == "multilingual");
  REQUIRE(alternative.paragraphs.first().lines.first().words.first().confidence);
  CHECK(*alternative.paragraphs.first().lines.first().words.first().confidence == 0.91);
  CHECK(restored->modelResults.at(QStringLiteral("pero")).paragraphs.first().lines.first().words.first().text
        == QStringLiteral("PERO"));
  QDomDocument invalidAttempts;
  invalidAttempts.appendChild(toXml(page, invalidAttempts));
  invalidAttempts.documentElement()
      .firstChildElement("ocr-attempts")
      .firstChildElement("attempt")
      .setAttribute("status", QStringLiteral("unknown"));
  CHECK_FALSE(fromXml(invalidAttempts.documentElement()));
  Page tesseractOutput = *restored;
  tesseractOutput.outputModel = OutputModel::Tesseract;
  CHECK(outputParagraphs(tesseractOutput).first().lines.first().words.first().text == QStringLiteral("opraveno"));
  Page peroOutput = *restored;
  peroOutput.outputModel = OutputModel::Pero;
  CHECK(outputParagraphs(peroOutput).first().lines.first().words.first().text == QStringLiteral("PERO"));
  Page doctrOnly;
  doctrOnly.geometryKey = "same-image";
  doctrOnly.model = QStringLiteral("doctr");
  doctrOnly.outputModel = OutputModel::Tesseract;
  OcrModelResult onlyDoctrResult;
  onlyDoctrResult.model = QStringLiteral("doctr");
  onlyDoctrResult.geometryKey = doctrOnly.geometryKey;
  onlyDoctrResult.paragraphs = doctr.paragraphs;
  doctrOnly.modelResults.emplace(onlyDoctrResult.model, onlyDoctrResult);
  CHECK(outputParagraphs(doctrOnly).isEmpty());
  CHECK_FALSE(hasCurrentOutputText(doctrOnly));
  Page scaled = *restored;
  scalePageForRaster(scaled, QSize(50, 100));
  CHECK(scaled.modelResults.at(QStringLiteral("doctr")).paragraphs.first().lines.first().words.first().box
        == QRect(3, 5, 40, 10));
  CHECK(alternative.paragraphs.first().lines.first().words.first().box == paragraph.box);
}

TEST_CASE("Document OCR parses legacy empty confirmations for recovery", "[document-ocr]") {
  using namespace document_ocr;
  Page confirmedPage;
  confirmedPage.confirmed = true;

  QDomDocument doc;
  doc.appendChild(toXml(confirmedPage, doc));
  const auto restored = fromXml(doc.documentElement());
  REQUIRE(restored);
  CHECK(restored->confirmed);
  CHECK(restored->geometryKey.isEmpty());
  CHECK_FALSE(restored->outputModel);
  CHECK_FALSE(hasOcrResult(*restored));

  Page invalidPage;
  Paragraph paragraph;
  paragraph.box = QRect(5, 10, 80, 20);
  invalidPage.paragraphs.append(paragraph);
  QDomDocument invalidDoc;
  invalidDoc.appendChild(toXml(invalidPage, invalidDoc));
  CHECK_FALSE(fromXml(invalidDoc.documentElement()));
}

TEST_CASE("Document OCR persists empty and failed full-page attempts", "[document-ocr]") {
  using namespace document_ocr;
  Page noText;
  noText.lastOcrAttempt = OcrAttemptStatus::NoText;
  noText.hasRecognitionStatistics = true;
  noText.recognitionStatistics.otsuAttempted = true;
  noText.recognitionStatistics.otsuCompleted = true;

  QDomDocument doc;
  doc.appendChild(toXml(noText, doc));
  const auto restoredNoText = fromXml(doc.documentElement());
  REQUIRE(restoredNoText);
  CHECK(restoredNoText->lastOcrAttempt == OcrAttemptStatus::NoText);
  CHECK(restoredNoText->hasRecognitionStatistics);
  CHECK(restoredNoText->recognitionStatistics.otsuBoxes == 0);

  noText.geometryKey = "previous-ocr-geometry";
  Paragraph previousText;
  previousText.box = QRect(5, 10, 80, 20);
  noText.paragraphs.append(previousText);
  QDomDocument noTextWithSavedTextDoc;
  noTextWithSavedTextDoc.appendChild(toXml(noText, noTextWithSavedTextDoc));
  const auto restoredNoTextWithSavedText = fromXml(noTextWithSavedTextDoc.documentElement());
  REQUIRE(restoredNoTextWithSavedText);
  CHECK(restoredNoTextWithSavedText->lastOcrAttempt == OcrAttemptStatus::NoText);
  REQUIRE(restoredNoTextWithSavedText->paragraphs.size() == 1);
  CHECK(restoredNoTextWithSavedText->paragraphs.first().box == previousText.box);

  Page failed;
  failed.lastOcrAttempt = OcrAttemptStatus::Failed;
  QDomDocument failedDoc;
  failedDoc.appendChild(toXml(failed, failedDoc));
  const auto restoredFailure = fromXml(failedDoc.documentElement());
  REQUIRE(restoredFailure);
  CHECK(restoredFailure->lastOcrAttempt == OcrAttemptStatus::Failed);

  failed.geometryKey = "previous-ocr-geometry";
  Paragraph failedPreviousText;
  failedPreviousText.box = QRect(5, 10, 80, 20);
  failed.paragraphs.append(failedPreviousText);
  QDomDocument retainedDoc;
  retainedDoc.appendChild(toXml(failed, retainedDoc));
  const auto restoredRetainedText = fromXml(retainedDoc.documentElement());
  REQUIRE(restoredRetainedText);
  CHECK(restoredRetainedText->lastOcrAttempt == OcrAttemptStatus::Failed);
  REQUIRE(restoredRetainedText->paragraphs.size() == 1);
  CHECK(restoredRetainedText->paragraphs.first().box == failedPreviousText.box);

  failedDoc.documentElement().setAttribute("last-ocr-attempt", QStringLiteral("unknown"));
  CHECK_FALSE(fromXml(failedDoc.documentElement()));
}

TEST_CASE("Document OCR thumbnail status recognizes saved outputs", "[document-ocr]") {
  using namespace document_ocr;
  Page page;
  CHECK_FALSE(hasOcrResult(page));

  OcrModelResult markdown;
  markdown.model = "python-markdown-model";
  markdown.markdown = "# Page";
  page.modelResults.emplace(markdown.model, markdown);
  CHECK(hasOcrResult(page));

  page.modelResults.clear();
  page.paragraphs.append(Paragraph{});
  CHECK(hasOcrResult(page));
}

TEST_CASE("Document OCR keeps confirmed geometry locked", "[document-ocr]") {
  using namespace document_ocr;

  Page confirmed;
  confirmed.geometryKey = "old-output-geometry";
  confirmed.confirmed = true;
  updateOcrStaleness(confirmed, "new-output-dpi");
  CHECK(confirmed.confirmed);
  CHECK_FALSE(confirmed.stale);

  Page unconfirmed;
  unconfirmed.geometryKey = "old-output-geometry";
  updateOcrStaleness(unconfirmed, "new-output-dpi");
  CHECK_FALSE(unconfirmed.confirmed);
  CHECK(unconfirmed.stale);
}

TEST_CASE("Document OCR scales saved boxes to the current Output raster", "[document-ocr]") {
  using namespace document_ocr;
  Page page;
  page.rasterSize = QSize(300, 600);
  page.rasterDpiX = 300;
  page.rasterDpiY = 300;
  page.geometryKey = "ocr-raster";
  Paragraph paragraph;
  paragraph.box = QRect(30, 60, 150, 300);
  Line line;
  line.box = QRect(30, 60, 150, 300);
  line.slope = 0.25;
  line.intercept = 12.0;
  line.words.append(Word{QStringLiteral("text"), QRect(30, 60, 75, 150)});
  paragraph.lines.append(line);
  page.paragraphs.append(paragraph);

  const QRect scaled = scaleRectForRaster(paragraph.box, QSize(300, 600), QSize(150, 300));
  CHECK(scaled == QRect(15, 30, 75, 150));

  scalePageForRaster(page, QSize(150, 300));
  CHECK(page.rasterSize == QSize(150, 300));
  CHECK(page.paragraphs.first().box == QRect(15, 30, 75, 150));
  CHECK(page.paragraphs.first().lines.first().words.first().box == QRect(15, 30, 38, 75));
  CHECK(page.paragraphs.first().lines.first().slope == 0.25);
  CHECK(page.paragraphs.first().lines.first().intercept == 6.0);

  QDomDocument doc;
  auto saved = toXml(page, doc);
  doc.appendChild(saved);
  const auto restored = fromXml(saved);
  REQUIRE(restored);
  CHECK(restored->rasterSize == QSize(150, 300));
  CHECK(restored->rasterDpiX == 300);
  CHECK(restored->rasterDpiY == 300);
}

TEST_CASE("Document OCR loads legacy Ovis pages and GPT output as named models", "[document-ocr]") {
  using namespace document_ocr;
  Page page;
  page.geometryKey = "raster-key";
  page.model = "tesseract+ovis3";
  page.hasRecognitionStatistics = true;
  page.recognitionStatistics.ovisAttempted = true;
  Paragraph paragraph;
  paragraph.box = QRect(5, 10, 80, 20);
  paragraph.lines.append(Line{paragraph.box, 0, 0, {{QStringLiteral("text"), QRect(5, 10, 40, 20)}}});
  page.paragraphs.append(paragraph);

  QDomDocument doc;
  doc.appendChild(toXml(page, doc));
  doc.documentElement().removeAttribute("model");
  auto statistics = doc.documentElement().firstChildElement("recognition-statistics");
  statistics.setAttribute("adaptive-otsu-attempted", 0);
  statistics.setAttribute("adaptive-otsu-completed", 0);
  statistics.setAttribute("otsu-attempted", 1);
  statistics.setAttribute("otsu-completed", 1);
  statistics.setAttribute("otsu-boxes", 1);
  statistics.setAttribute("adaptive-otsu-boxes", 0);
  statistics.setAttribute("candidate-boxes", 1);
  statistics.setAttribute("ovis-completed", 1);
  statistics.setAttribute("confirmed-words", 1);
  statistics.setAttribute("total-ms", 4100);
  auto legacyGpt = doc.createElement("gpt-6-luna");
  legacyGpt.setAttribute("geometry", "raster-key");
  legacyGpt.setAttribute("model", "gpt-6-luna");
  legacyGpt.setAttribute("usage-available", 1);
  legacyGpt.setAttribute("elapsed-ms", 50000);
  legacyGpt.setAttribute("api-ms", 49000);
  legacyGpt.setAttribute("input-tokens", 100);
  legacyGpt.setAttribute("output-tokens", 30);
  legacyGpt.setAttribute("cache-read-tokens", 10);
  legacyGpt.setAttribute("cache-write-tokens", 20);
  legacyGpt.setAttribute("reasoning-tokens", 5);
  legacyGpt.setAttribute("api-calls", 2);
  legacyGpt.setAttribute("premium-request-cost", 1);
  auto markdown = doc.createElement("markdown");
  markdown.appendChild(doc.createTextNode("A page with text."));
  legacyGpt.appendChild(markdown);
  auto words = doc.createElement("words");
  auto word = doc.createElement("word");
  word.setAttribute("x", 5);
  word.setAttribute("y", 10);
  word.setAttribute("w", 40);
  word.setAttribute("h", 20);
  word.appendChild(doc.createTextNode("text"));
  words.appendChild(word);
  legacyGpt.appendChild(words);
  doc.documentElement().appendChild(legacyGpt);

  auto restored = fromXml(doc.documentElement());
  REQUIRE(restored);
  CHECK(restored->model == "tesseract+ovis3");
  CHECK(restored->recognitionStatistics.ovisAttempted);
  const auto legacyResult = restored->modelResults.find(QStringLiteral("gpt-6-luna"));
  REQUIRE(legacyResult != restored->modelResults.end());
  CHECK(legacyResult->second.markdown == "A page with text.");
  CHECK(legacyResult->second.words.size() == 1);
  CHECK(legacyResult->second.elapsedMilliseconds == 50000);
  CHECK(legacyResult->second.apiMilliseconds == 49000);
  CHECK(legacyResult->second.inputTokens == 100);
  CHECK(legacyResult->second.outputTokens == 30);
  CHECK(legacyResult->second.apiCalls == 2);

  preserveCurrentModelResult(*restored);
  const auto preserved = restored->modelResults.find(QStringLiteral("tesseract+ovis3"));
  REQUIRE(preserved != restored->modelResults.end());
  CHECK(preserved->second.geometryKey == "raster-key");
  CHECK(preserved->second.markdown == "text");
  REQUIRE(preserved->second.words.size() == 1);
  CHECK(preserved->second.words.first().text == "text");
  restored->paragraphs.first().lines.first().words.first().text = QStringLiteral("changed");
  preserveCurrentModelResult(*restored);
  CHECK(restored->modelResults.find(QStringLiteral("tesseract+ovis3"))->second.markdown == "text");
}
