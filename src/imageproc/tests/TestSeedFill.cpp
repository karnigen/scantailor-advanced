// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#include <BWColor.h>
#include <BinaryImage.h>
#include <Connectivity.h>
#include <Grayscale.h>
#include <SeedFill.h>
#include <SeedFillGeneric.h>

#include <QImage>
#include <QPoint>
#include <QSize>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <random>
#include <vector>

#include "Utils.h"

namespace imageproc {
namespace tests {
using namespace utils;


TEST_CASE("SeedFillTestSuite / test_regression_1") {
  int seed_data[70 * 2] = {0};
  int mask_data[70 * 2] = {0};

  seed_data[32] = 1;
  seed_data[64] = 1;

  mask_data[32] = 1;
  mask_data[64] = 1;
  mask_data[70 + 31] = 1;
  mask_data[70 + 63] = 1;

  const BinaryImage seed(makeBinaryImage(seed_data, 70, 2));
  const BinaryImage mask(makeBinaryImage(mask_data, 70, 2));
  CHECK(seedFill(seed, mask, CONN8) == mask);
}

TEST_CASE("SeedFillTestSuite / test_regression_2") {
  int seed_data[70 * 2] = {0};
  int mask_data[70 * 2] = {0};

  seed_data[32] = 1;
  seed_data[64] = 1;

  mask_data[31] = 1;
  mask_data[63] = 1;
  mask_data[70 + 31] = 1;
  mask_data[70 + 63] = 1;

  const BinaryImage seed(makeBinaryImage(seed_data, 70, 2));
  const BinaryImage mask(makeBinaryImage(mask_data, 70, 2));
  CHECK(seedFill(seed, mask, CONN8) == BinaryImage(70, 2, WHITE));
}

TEST_CASE("SeedFillTestSuite / test_regression_3") {
  static const int seed_data[] = {1, 1, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 1, 1, 0, 0, 0, 0, 1, 1, 1, 0, 0};

  static const int mask_data[] = {0, 1, 0, 0, 1, 0, 1, 0, 0, 0, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 1};

  static const int fill_data[] = {0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0};

  const BinaryImage seed(makeBinaryImage(seed_data, 5, 5));
  const BinaryImage mask(makeBinaryImage(mask_data, 5, 5));
  const BinaryImage fill(makeBinaryImage(fill_data, 5, 5));

  REQUIRE(seedFill(seed, mask, CONN8) == fill);
}

TEST_CASE("SeedFillTestSuite / test_regression_4") {
  static const int seed_data[] = {0, 1, 1, 0, 0, 1, 0, 0, 1, 0, 1, 1, 0, 0, 0, 1, 0, 1, 1, 0, 0, 0, 1, 1, 1};

  static const int mask_data[] = {1, 1, 1, 0, 1, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1};

  static const int fill_data[] = {1, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1};

  const BinaryImage seed(makeBinaryImage(seed_data, 5, 5));
  const BinaryImage mask(makeBinaryImage(mask_data, 5, 5));
  const BinaryImage fill(makeBinaryImage(fill_data, 5, 5));
  REQUIRE(seedFill(seed, mask, CONN4) == fill);
}

TEST_CASE("SeedFillTestSuite / gray4 pixel can be queued again") {
  static const int seed_data[] = {7, 9, 8, 9, 8, 1, 5, 8, 7, 3, 2, 3, 3, 9, 7, 7, 1, 0, 7, 7, 9, 4, 9, 2, 3};
  static const int mask_data[] = {0, 2, 3, 1, 5, 9, 0, 6, 9, 9, 6, 2, 7, 5, 0, 0, 9, 3, 5, 9, 2, 2, 2, 4, 1};

  const GrayImage seed(makeGrayImage(seed_data, 5, 5));
  const GrayImage mask(makeGrayImage(mask_data, 5, 5));
  CHECK(seedFillGray(seed, mask, CONN4) == seedFillGraySlow(seed, mask, CONN4));
}

TEST_CASE("SeedFillTestSuite / gray8 pixel can be queued again") {
  static const int seed_data[] = {8, 2, 0, 7, 6, 7, 5, 9, 1, 2, 8, 5, 9, 2, 5, 6, 2, 4, 4, 3, 9, 4, 3, 8, 8};
  static const int mask_data[] = {5, 7, 7, 0, 8, 1, 3, 0, 3, 9, 1, 1, 4, 0, 3, 0, 5, 4, 0, 7, 3, 6, 7, 4, 3};

  const GrayImage seed(makeGrayImage(seed_data, 5, 5));
  const GrayImage mask(makeGrayImage(mask_data, 5, 5));
  CHECK(seedFillGray(seed, mask, CONN8) == seedFillGraySlow(seed, mask, CONN8));
}

TEST_CASE("SeedFillTestSuite / generic fill respects mask stride") {
  const auto darkest = [](const std::uint8_t a, const std::uint8_t b) { return std::min(a, b); };
  const auto lightest = [](const std::uint8_t a, const std::uint8_t b) { return std::max(a, b); };
  constexpr int width = 5;
  constexpr int height = 5;
  constexpr int paddedStride = width + 3;
  std::mt19937 rng(1);

  for (const Connectivity conn : {CONN4, CONN8}) {
    for (int i = 0; i < 200; ++i) {
      std::vector<std::uint8_t> seed(width * height);
      std::vector<std::uint8_t> mask(width * height);
      std::vector<std::uint8_t> paddedMask(paddedStride * height, 0);
      for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
          seed[y * width + x] = static_cast<std::uint8_t>(rng() % 10);
          mask[y * width + x] = static_cast<std::uint8_t>(rng() % 10);
          paddedMask[y * paddedStride + x] = mask[y * width + x];
        }
      }

      std::vector<std::uint8_t> fill(seed);
      std::vector<std::uint8_t> paddedFill(seed);
      seedFillGenericInPlace(darkest, lightest, conn, fill.data(), width, QSize(width, height), mask.data(), width);
      seedFillGenericInPlace(darkest, lightest, conn, paddedFill.data(), width, QSize(width, height), paddedMask.data(),
                             paddedStride);
      INFO("iteration " << i);
      CHECK(fill == paddedFill);
    }
  }
}

TEST_CASE("SeedFillTestSuite / test_gray4_random") {
  for (int i = 0; i < 200; ++i) {
    const GrayImage seed(randomGrayImage(5, 5));
    const GrayImage mask(randomGrayImage(5, 5));
    const GrayImage fillNew(seedFillGray(seed, mask, CONN4));
    const GrayImage fillOld(seedFillGraySlow(seed, mask, CONN4));
    if (fillNew != fillOld) {
      FAIL_CHECK("fillNew != fillOld at iteration " << i);
      dumpGrayImage(seed, "seed");
      dumpGrayImage(mask, "mask");
      dumpGrayImage(fillOld, "fillOld");
      dumpGrayImage(fillNew, "fillNew");
      break;
    }
  }
}

TEST_CASE("SeedFillTestSuite / test_gray8_random") {
  for (int i = 0; i < 200; ++i) {
    const GrayImage seed(randomGrayImage(5, 5));
    const GrayImage mask(randomGrayImage(5, 5));
    const GrayImage fillNew(seedFillGray(seed, mask, CONN8));
    const GrayImage fillOld(seedFillGraySlow(seed, mask, CONN8));
    if (fillNew != fillOld) {
      FAIL_CHECK("fillNew != fillOld at iteration " << i);
      dumpGrayImage(seed, "seed");
      dumpGrayImage(mask, "mask");
      dumpGrayImage(fillOld, "fillOld");
      dumpGrayImage(fillNew, "fillNew");
      break;
    }
  }
}

TEST_CASE("SeedFillTestSuite / test_gray_vs_binary") {
  for (int i = 0; i < 200; ++i) {
    const BinaryImage binSeed(randomBinaryImage(5, 5));
    const BinaryImage binMask(randomBinaryImage(5, 5));
    const GrayImage graySeed(toGrayscale(binSeed.toQImage()));
    const GrayImage grayMask(toGrayscale(binMask.toQImage()));
    const BinaryImage fillBin4(seedFill(binSeed, binMask, CONN4));
    const BinaryImage fillBin8(seedFill(binSeed, binMask, CONN8));
    const GrayImage fillGray4(seedFillGray(graySeed, grayMask, CONN4));
    const GrayImage fillGray8(seedFillGray(graySeed, grayMask, CONN8));

    if (fillGray4 != GrayImage(fillBin4.toQImage())) {
      FAIL_CHECK("grayscale 4-fill != binary 4-fill at index " << i);
      dumpBinaryImage(binSeed, "seed");
      dumpBinaryImage(binMask, "mask");
      dumpBinaryImage(fillBin4, "bin_fill");
      dumpBinaryImage(BinaryImage(fillGray4), "gray_fill");
      break;
    }

    if (fillGray8 != GrayImage(fillBin8.toQImage())) {
      FAIL_CHECK("grayscale 8-fill != binary 8-fill at index " << i);
      dumpBinaryImage(binSeed, "seed");
      dumpBinaryImage(binMask, "mask");
      dumpBinaryImage(fillBin8, "bin_fill");
      dumpBinaryImage(BinaryImage(fillGray8), "gray_fill");
      break;
    }
  }
}

}  // namespace tests
}  // namespace imageproc