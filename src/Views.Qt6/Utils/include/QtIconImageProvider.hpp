/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QQuickImageProvider>

/**
 * @brief Provides icons from the system icon theme.
 */
class QtIconImageProvider : public QQuickImageProvider
{
    Q_OBJECT
  public:
    QtIconImageProvider() : QQuickImageProvider(ImageType::Pixmap) {}

    QPixmap requestPixmap(const QString &id, QSize *size, const QSize &requestedSize) override;
};