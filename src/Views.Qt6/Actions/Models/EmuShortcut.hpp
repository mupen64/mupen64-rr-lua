/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <variant>

#include <QKeyCombination>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <qqmlintegration.h>

class QKeyEvent;
class QMouseEvent;

/**
 * @brief A shortcut.
 *
 * We can't simply use Qt's shortcut handler, as some shortcuts require handling key releases.
 */
class EmuShortcut : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    /**
     * @brief The key or mouse button and modifiers, in portable text, e.g. "Ctrl+G" or "Ctrl+MiddleButton".
     * @note Key combos should use the platform's preferred form, the first of KeyMapping::possibleKeys() for the key
     * press (e.g. "Shift+1", not "Shift+!"). Other forms may never match, or may evade conflictsWith(). The shortcut
     * capture dialog (not yet implemented) must store this form.
     */
    Q_PROPERTY(QString combo READ combo WRITE setCombo NOTIFY comboChanged)
    /** @brief The localized text of the combo, for display in menus. */
    Q_PROPERTY(QString displayText READ displayText NOTIFY comboChanged)
    Q_PROPERTY(QList<QString> contexts READ contexts WRITE setContexts NOTIFY contextsChanged)
  public:
    /** @brief The key value of an unset trigger, matching an empty QKeySequence slot. */
    static constexpr Qt::Key NoKey = Qt::Key(0);

    using QObject::QObject;

    QString combo() const;
    void setCombo(const QString &combo);

    QString displayText() const;

    QList<QString> contexts() const;
    void setContexts(const QList<QString> &contexts);

    std::variant<Qt::Key, Qt::MouseButton> trigger() const;
    Qt::KeyboardModifiers modifiers() const;
    /** @brief Sets the trigger and modifiers directly, without parsing a combo. */
    void setTrigger(std::variant<Qt::Key, Qt::MouseButton> trigger, Qt::KeyboardModifiers modifiers);

    /** @brief Whether this shortcut has a trigger. */
    bool isSet() const;

    /**
     * @brief Whether a key press triggers this shortcut.
     * @note Auto-repeated presses also match; the tracker must not count them as new presses.
     * @note Releases are matched by the tracker against its held shortcuts, since modifiers may be released first.
     */
    bool matches(const QKeyEvent &event) const;
    /**
     * @brief Whether a key press triggers this shortcut, from the press's KeyMapping::possibleKeys().
     * @param candidates The press's KeyMapping::possibleKeys().
     * @param keypad Whether the press came from the numpad.
     * @note Lets the tracker query the key mapper once per press instead of once per shortcut.
     */
    bool matches(const QList<QKeyCombination> &candidates, bool keypad) const;
    /**
     * @brief Whether a mouse button press triggers this shortcut.
     * @note Releases are matched by the tracker against its held shortcuts, since modifiers may be released first.
     */
    bool matches(const QMouseEvent &event) const;

    /** @brief Whether this shortcut can trigger in a window with the given scope. */
    bool appliesTo(QStringView windowContext) const;

    /**
     * @brief Whether the same input can trigger both shortcuts in at least one window.
     * @note Compares stored combos, so it relies on both using the platform's preferred form (see `combo`).
     */
    bool conflictsWith(const EmuShortcut &other) const;

    /** @brief Whether both shortcuts have the same trigger, modifiers and contexts. */
    bool operator==(const EmuShortcut &other) const;

  signals:
    void comboChanged();
    void contextsChanged();

  private:
    // the key or mouse button that triggers this shortcut; NoKey when unset
    std::variant<Qt::Key, Qt::MouseButton> m_trigger{NoKey};
    // includes KeypadModifier for numpad keys, which are distinct from their main-keyboard counterparts
    Qt::KeyboardModifiers m_modifiers;
    QList<QString> m_contexts{"window.builtin.main", "window.lua.*"};
};
