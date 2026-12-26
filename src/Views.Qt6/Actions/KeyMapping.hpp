/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QKeyCombination>
#include <QList>

class QKeyEvent;

/**
 * @brief Key event matching that follows Qt's own shortcut handling, using Qt's private key mapper.
 */
namespace KeyMapping
{
/**
 * @brief The key combinations a key event may represent on the current keyboard layout.
 * @return Empty for presses of modifier keys alone, which can't be shortcuts.
 */
QList<QKeyCombination> possibleKeys(const QKeyEvent &event);

/**
 * @brief Whether a key event can represent the given combination.
 * @note Unlike Qt, a numpad key never matches its main-keyboard counterpart.
 */
bool matches(const QKeyEvent &event, QKeyCombination combo);

/**
 * @brief Whether a key press can represent the given combination, from its precomputed possibleKeys().
 * @param candidates The press's possibleKeys().
 * @param keypad Whether the press came from the numpad, i.e. the event's own modifiers include KeypadModifier.
 * @param combo The combination to match.
 */
bool matches(const QList<QKeyCombination> &candidates, bool keypad, QKeyCombination combo);
} // namespace KeyMapping
