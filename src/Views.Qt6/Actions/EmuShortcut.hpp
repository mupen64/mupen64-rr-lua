/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <variant>

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <qqmlintegration.h>

class QKeyEvent;
class QMouseEvent;

class EmuShortcut : public QObject
{
    Q_OBJECT
    QML_ELEMENT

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
     * @brief Whether a mouse button press triggers this shortcut.
     * @note Releases are matched by the tracker against its held shortcuts, since modifiers may be released first.
     */
    bool matches(const QMouseEvent &event) const;

    /** @brief Whether this shortcut can trigger in a window with the given scope. */
    bool appliesTo(QStringView windowContext) const;

    /** @brief Whether the same input can trigger both shortcuts in at least one window. */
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
