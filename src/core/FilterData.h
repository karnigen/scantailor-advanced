// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <BinaryThreshold.h>
#include <GrayImage.h>

#include <QImage>
#include <memory>

#include "ImageSettings.h"
#include "ImageTransformation.h"

namespace dewarp {
class PageWarp;
}

class FilterData {
  // Member-wise copying is OK.
 public:
  explicit FilterData(const QImage& image);

  FilterData(const FilterData& other, const ImageTransformation& xform);

  FilterData(const FilterData& other, const QImage& image, std::shared_ptr<const dewarp::PageWarp> warp);

  FilterData(const FilterData& other);

  imageproc::BinaryThreshold bwThreshold() const;

  const ImageTransformation& xform() const;

  // After Dewarp, this is the corrected raster; pageWarp() maps it back to the scan.
  const QImage& origImage() const;

  const std::shared_ptr<const dewarp::PageWarp>& pageWarp() const { return m_warp; }

  const imageproc::GrayImage& grayImage() const;

  bool isBlackOnWhite() const;

  imageproc::BinaryThreshold bwThresholdBlackOnWhite() const;

  imageproc::GrayImage grayImageBlackOnWhite() const;

  void updateImageParams(const ImageSettings::PageParams& imageParams);

 private:
  QImage m_origImage;
  imageproc::GrayImage m_grayImage;
  ImageTransformation m_xform;
  ImageSettings::PageParams m_imageParams;
  std::shared_ptr<const dewarp::PageWarp> m_warp;
};


inline const ImageTransformation& FilterData::xform() const {
  return m_xform;
}

inline const QImage& FilterData::origImage() const {
  return m_origImage;
}

inline const imageproc::GrayImage& FilterData::grayImage() const {
  return m_grayImage;
}

inline void FilterData::updateImageParams(const ImageSettings::PageParams& imageParams) {
  m_imageParams = imageParams;
}
