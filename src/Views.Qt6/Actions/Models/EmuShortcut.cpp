/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Models/EmuShortcut.hpp"
#include "KeyMapping.hpp"
#include "Logging.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

#include <QDebug>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>

using namespace Qt::Literals::StringLiterals;

namespace
{
using Trigger = std::variant<Qt::Key, Qt::MouseButton>;

// Mouse shortcuts ignore KeypadModifier, which only applies to keys.
constexpr Qt::KeyboardModifiers MOUSE_MODIFIER_MASK =
    Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier;

struct MouseButtonName
{
    Qt::MouseButton button;
    QLatin1StringView name;
};

// The buttons Windows allows as hotkeys; left and right would conflict with normal clicks.
constexpr std::array MOUSE_BUTTON_NAMES{
    MouseButtonName{Qt::MiddleButton, "MiddleButton"_L1},
    MouseButtonName{Qt::BackButton, "BackButton"_L1},
    MouseButtonName{Qt::ForwardButton, "ForwardButton"_L1},
};

std::optional<QLatin1StringView> mouseButtonName(Qt::MouseButton button)
{
    const auto it = std::ranges::find(MOUSE_BUTTON_NAMES, button, &MouseButtonName::button);
    if (it == MOUSE_BUTTON_NAMES.end()) return std::nullopt;
    return it->name;
}

std::optional<Qt::MouseButton> mouseButtonFromName(QStringView name)
{
    const auto it = std::ranges::find_if(MOUSE_BUTTON_NAMES,
        [&](const MouseButtonName &entry) { return name.compare(entry.name, Qt::CaseInsensitive) == 0; });
    if (it == MOUSE_BUTTON_NAMES.end()) return std::nullopt;
    return it->button;
}

QString mouseButtonDisplayName(Qt::MouseButton button)
{
    switch (button)
    {
    case Qt::MiddleButton:
        //% "Middle Mouse"
        return qtTrId("shortcut.mouse.middle");
    case Qt::BackButton:
        //% "Mouse Back"
        return qtTrId("shortcut.mouse.back");
    case Qt::ForwardButton:
        //% "Mouse Forward"
        return qtTrId("shortcut.mouse.forward");
    default:
        return {};
    }
}

// Formats modifiers the way QKeySequence would, by formatting them with a placeholder key and removing it.
QString modifierPrefix(Qt::KeyboardModifiers modifiers, QKeySequence::SequenceFormat format)
{
    QString text = QKeySequence(QKeyCombination(modifiers, Qt::Key_A)).toString(format);
    text.chop(1);
    return text;
}

// Parses modifiers written the way modifierPrefix() formats them in portable text, e.g. "Ctrl+Shift+".
std::optional<Qt::KeyboardModifiers> parseModifierPrefix(QStringView prefix)
{
    const QKeySequence sequence = QKeySequence::fromString(prefix.toString() + u'A', QKeySequence::PortableText);
    if (sequence.count() != 1 || sequence[0].key() != Qt::Key_A) return std::nullopt;
    return sequence[0].keyboardModifiers();
}

std::optional<std::pair<Trigger, Qt::KeyboardModifiers>> parseCombo(QStringView combo)
{
    // Mouse combos end with a button name, e.g. "Ctrl+MiddleButton".
    const qsizetype lastPlus = combo.lastIndexOf(u'+');
    if (const auto button = mouseButtonFromName(combo.sliced(lastPlus + 1)))
    {
        const auto modifiers = parseModifierPrefix(combo.first(lastPlus + 1));
        if (!modifiers) return std::nullopt;
        return std::pair{Trigger{*button}, *modifiers & MOUSE_MODIFIER_MASK};
    }

    const QKeySequence sequence = QKeySequence::fromString(combo.toString(), QKeySequence::PortableText);
    if (sequence.count() != 1) return std::nullopt;

    const QKeyCombination keyCombo = sequence[0];
    if (keyCombo.key() == EmuShortcut::NoKey || keyCombo.key() == Qt::Key_unknown) return std::nullopt;
    return std::pair{Trigger{keyCombo.key()}, keyCombo.keyboardModifiers()};
}

bool scopeCovers(QStringView scope, QStringView windowContext)
{
    if (scope == windowContext) return true;
    // "window.lua.*" covers "window.lua.<id>" and narrower wildcards such as "window.lua.foo.*".
    return scope.endsWith(u".*") && windowContext.startsWith(scope.chopped(1));
}
} // namespace

QString EmuShortcut::combo() const
{
    if (!isSet()) return {};

    if (const auto *key = std::get_if<Qt::Key>(&m_trigger))
        return QKeySequence(QKeyCombination(m_modifiers, *key)).toString(QKeySequence::PortableText);

    const auto button = std::get<Qt::MouseButton>(m_trigger);
    return modifierPrefix(m_modifiers, QKeySequence::PortableText) + *mouseButtonName(button);
}

void EmuShortcut::setCombo(const QString &combo)
{
    if (combo.trimmed().isEmpty())
    {
        setTrigger(NoKey, {});
        return;
    }

    const auto parsed = parseCombo(combo.trimmed());
    if (!parsed)
    {
        qCWarning(Logging::lcView) << "EmuShortcut: invalid combo" << combo;
        setTrigger(NoKey, {});
        return;
    }

    setTrigger(parsed->first, parsed->second);
}

QString EmuShortcut::displayText() const
{
    if (!isSet()) return {};

    if (const auto *key = std::get_if<Qt::Key>(&m_trigger))
        return QKeySequence(QKeyCombination(m_modifiers, *key)).toString(QKeySequence::NativeText);

    const auto button = std::get<Qt::MouseButton>(m_trigger);
    return modifierPrefix(m_modifiers, QKeySequence::NativeText) + mouseButtonDisplayName(button);
}

QList<QString> EmuShortcut::contexts() const
{
    return m_contexts;
}

void EmuShortcut::setContexts(const QList<QString> &contexts)
{
    if (m_contexts == contexts) return;
    m_contexts = contexts;
    contextsChanged();
}

std::variant<Qt::Key, Qt::MouseButton> EmuShortcut::trigger() const
{
    return m_trigger;
}

Qt::KeyboardModifiers EmuShortcut::modifiers() const
{
    return m_modifiers;
}

void EmuShortcut::setTrigger(std::variant<Qt::Key, Qt::MouseButton> trigger, Qt::KeyboardModifiers modifiers)
{
    if (const auto *button = std::get_if<Qt::MouseButton>(&trigger))
    {
        if (mouseButtonName(*button))
        {
            modifiers &= MOUSE_MODIFIER_MASK;
        }
        else
        {
            qCWarning(Logging::lcView) << "EmuShortcut: mouse button" << *button << "can't be used as a shortcut";
            trigger = NoKey;
        }
    }

    // An unset trigger has no modifiers, so all unset shortcuts compare equal.
    if (const auto *key = std::get_if<Qt::Key>(&trigger); key && *key == NoKey) modifiers = {};

    if (m_trigger == trigger && m_modifiers == modifiers) return;
    m_trigger = trigger;
    m_modifiers = modifiers;
    comboChanged();
}

bool EmuShortcut::isSet() const
{
    const auto *key = std::get_if<Qt::Key>(&m_trigger);
    return !key || *key != NoKey;
}

bool EmuShortcut::matches(const QKeyEvent &event) const
{
    const auto *key = std::get_if<Qt::Key>(&m_trigger);
    if (!key || *key == NoKey) return false;
    return KeyMapping::matches(event, QKeyCombination(m_modifiers, *key));
}

bool EmuShortcut::matches(const QList<QKeyCombination> &candidates, const bool keypad) const
{
    const auto *key = std::get_if<Qt::Key>(&m_trigger);
    if (!key || *key == NoKey) return false;
    return KeyMapping::matches(candidates, keypad, QKeyCombination(m_modifiers, *key));
}

bool EmuShortcut::matches(const QMouseEvent &event) const
{
    const auto *button = std::get_if<Qt::MouseButton>(&m_trigger);
    if (!button) return false;
    return event.button() == *button && (event.modifiers() & MOUSE_MODIFIER_MASK) == m_modifiers;
}

bool EmuShortcut::appliesTo(QStringView windowContext) const
{
    return std::ranges::any_of(m_contexts, [&](const QString &scope) { return scopeCovers(scope, windowContext); });
}

bool EmuShortcut::conflictsWith(const EmuShortcut &other) const
{
    if (!isSet() || !other.isSet()) return false;
    if (m_trigger != other.m_trigger || m_modifiers != other.m_modifiers) return false;

    return std::ranges::any_of(m_contexts, [&](const QString &scope) {
        return std::ranges::any_of(other.m_contexts, [&](const QString &otherScope) {
            return scopeCovers(scope, otherScope) || scopeCovers(otherScope, scope);
        });
    });
}

bool EmuShortcut::operator==(const EmuShortcut &other) const
{
    return m_trigger == other.m_trigger && m_modifiers == other.m_modifiers && m_contexts == other.m_contexts;
}
