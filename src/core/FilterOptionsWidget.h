// SPDX-FileCopyrightText: 2019 Joseph Artsimovich <joseph.artsimovich@gmail.com>
// SPDX-FileCopyrightText: 2019 4lex4 <4lex49@zoho.com>
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QWidget>

#include <set>

#include "PageId.h"
#include "PageInfo.h"

class FilterOptionsWidget : public QWidget {
  Q_OBJECT
 signals:

  /**
   * \brief To be emitted by subclasses when they want to reload the page.
   */
  void reloadRequested();

  void invalidateThumbnail(const PageId& pageId);

  /**
   * This signature differs from invalidateThumbnail(PageId) in that
   * it will cause PageInfo stored by ThumbnailSequence to be updated.
   */
  void invalidateThumbnail(const PageInfo& pageInfo);

  void invalidateAllThumbnails();

  void projectSettingsChanged();

  void restoreSavedRequested(const std::set<PageId>& pages);

  /**
   * After we've got rid of "Widest Page" / "Tallest Page" links,
   * there is no one using this signal.  It's a candidate for removal.
   */
  void goToPage(const PageId& pageId);
};
