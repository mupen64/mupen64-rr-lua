/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <cstdint>
#include <vector>

#include <QObject>

#include <Core/Types.hpp>

/**
 * @brief Carries a savestate job's result from the thread finishing it to the realm that asked for it.
 * @note Connect it with Qt::BlockingQueuedConnection; if the realm is deleted, the finishing thread is released.
 */
class LuaSavestateReply : public QObject
{
    Q_OBJECT

  signals:
    /** @brief The job finished; `buffer` is only valid during emission. */
    void finished(Core::CoreResult result, const std::vector<uint8_t> &buffer);
};
