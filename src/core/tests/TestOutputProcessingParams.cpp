// SPDX-FileCopyrightText: 2026 project contributors
// SPDX-License-Identifier: GPL-3.0-only

#include <QDomDocument>
#include <catch2/catch_test_macros.hpp>

#include "core/filters/output/OutputProcessingParams.h"

using namespace output;

TEST_CASE("OutputProcessingParams / polarity mode round trip") {
  QDomDocument doc;
  for (const OutputProcessingParams::PolarityMode mode :
       {OutputProcessingParams::POLARITY_AUTO, OutputProcessingParams::POLARITY_BLACK_ON_WHITE,
        OutputProcessingParams::POLARITY_WHITE_ON_BLACK}) {
    OutputProcessingParams source;
    source.setPolarityMode(mode);

    const QDomElement el(source.toXml(doc, "processing-params"));
    const OutputProcessingParams restored(el);

    CHECK(restored.getPolarityMode() == mode);
    CHECK(restored.hasPolarityMode());
  }
}

TEST_CASE("OutputProcessingParams / reads legacy manual and automatic settings") {
  QDomDocument doc;

  QDomElement automatic(doc.createElement("processing-params"));
  automatic.setAttribute("autoZonesFound", "0");
  automatic.setAttribute("blackOnWhiteSetManually", "0");
  const OutputProcessingParams automaticParams(automatic);
  CHECK_FALSE(automaticParams.hasPolarityMode());
  CHECK_FALSE(automaticParams.isBlackOnWhiteSetManually());

  QDomElement manual(doc.createElement("processing-params"));
  manual.setAttribute("autoZonesFound", "0");
  manual.setAttribute("blackOnWhiteSetManually", "1");
  const OutputProcessingParams manualParams(manual);
  CHECK_FALSE(manualParams.hasPolarityMode());
  CHECK(manualParams.isBlackOnWhiteSetManually());
}
