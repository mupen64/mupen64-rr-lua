/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ActionHelpers.hpp"
#include <QKeySequence>
#include <QObject>
#include <QVariant>

QStringList ActionHelpers::standardKeyCombos(QKeySequence::StandardKey key)
{
    QStringList combos;
    for (const QKeySequence &sequence : QKeySequence::keyBindings(key))
    {
        if (sequence.count() != 1) continue;
        combos.append(sequence.toString(QKeySequence::PortableText));
    }
    return combos;
}
