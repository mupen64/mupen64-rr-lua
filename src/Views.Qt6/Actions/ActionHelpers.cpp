/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ActionHelpers.hpp"
#include <array>
#include <print>
#include <qcontainerfwd.h>
#include <qkeysequence.h>
#include <qobject.h>
#include <qtypes.h>
#include <qvariant.h>
#include <stdexcept>

static QVariant sequenceToKeyImpl(const QKeySequence &seq)
{
    if (seq.count() != 1) return {};

    auto combo = seq[0];
    if (combo.keyboardModifiers() != 0) return {};

    return combo.key();
}

QVariant ActionHelpers::sequenceToKey(const QVariant &variant)
{
    // bool converted = false;
    auto type = variant.metaType();
    if (type.id() == QMetaType::Int)
    {
        const auto bindings = QKeySequence::keyBindings((QKeySequence::StandardKey)variant.toInt());
        if (bindings.isEmpty()) return {};
        return sequenceToKeyImpl(bindings[0]);
    }

    if (type.id() == QMetaType::QString || type.id() == QMetaType::QChar)
    {
        return sequenceToKeyImpl(QKeySequence::fromString(variant.toString()));
    }
    return {};
}

QVariant ActionHelpers::sequenceListToKeys(const QVariantList &qmlSequence)
{
    QVariantList output{};
    output.reserve(qmlSequence.size());

    for (qsizetype i = 0; i < qmlSequence.size(); ++i)
    {
        auto key = sequenceToKey(qmlSequence[i]);
        if (key.isNull()) return {};
        output.push_back(key);
    }

    return output;
}

QString ActionHelpers::fromIntKeys(const QVariantList &keyList)
{
    if (keyList.size() >= 4) throw std::logic_error("Invalid key sequence!");

    std::array<QKeyCombination, 4> combos{};
    for (qsizetype i = 0; i < 4; i++)
    {
        if (i < keyList.size())
            combos[i] = QKeyCombination::fromCombined(keyList[i].toInt());
        else
            combos[i] = QKeyCombination::fromCombined(0);
    }

    return QKeySequence(combos[0], combos[1], combos[2], combos[3]).toString(QKeySequence::NativeText);
}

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
