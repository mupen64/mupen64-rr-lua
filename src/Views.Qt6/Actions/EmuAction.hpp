/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <cstdint>

#include <QList>
#include <QObject>
#include <QQmlListProperty>
#include <QString>
#include <QVariant>
#include <qqmlintegration.h>

#include "EmuActionParam.hpp"
#include "EmuMenu.hpp"
#include "EmuShortcut.hpp"

/**
 * @brief An action.
 */
class EmuAction : public EmuMenu
{
    Q_OBJECT
    QML_ELEMENT

    /** @brief Whether this action shows in the menu or not. */
    Q_PROPERTY(bool hidden READ isHidden WRITE setHidden NOTIFY hiddenChanged)
    /** @brief Whether this action is enabled. */
    Q_PROPERTY(bool enabled READ isEnabled WRITE setEnabled NOTIFY enabledChanged)
    /** @brief Whether the action is active. */
    Q_PROPERTY(bool active READ isActive WRITE setActive NOTIFY activeChanged)
    /** @brief The action's type, determining how its press/release handlers are invoked. */
    Q_PROPERTY(Type type READ getType WRITE setType NOTIFY typeChanged)
    /** @brief The parameters this action takes. */
    Q_PROPERTY(QQmlListProperty<EmuActionParam> params READ params CONSTANT)
    /** @brief The current shortcuts that trigger this action. */
    Q_PROPERTY(QQmlListProperty<EmuShortcut> shortcuts READ shortcuts NOTIFY shortcutsChanged)
    /** @brief The default shortcuts that trigger this action. */
    Q_PROPERTY(QQmlListProperty<EmuShortcut> defaultShortcuts READ defaultShortcuts CONSTANT)
    /** @brief Whether the currently active shortcuts *are* the defaults. */
    Q_PROPERTY(bool shortcutDefaulted READ isShortcutDefaulted NOTIFY shortcutDefaultedChanged)
  public:
    using EmuMenu::EmuMenu;

    enum Type
    {
        Press,
        Hold,
        Toggle,
    };
    Q_ENUM(Type)

    bool isHidden() const;
    void setHidden(bool hidden);

    bool isEnabled() const;
    void setEnabled(bool enabled);

    bool isActive() const;
    void setActive(bool active);

    Type getType() const;
    void setType(Type type);

    QQmlListProperty<EmuActionParam> params();

    QQmlListProperty<EmuShortcut> shortcuts();

    QQmlListProperty<EmuShortcut> defaultShortcuts();

    bool isShortcutDefaulted() const;

    /** @brief Resets shortcuts to their defaults. */
    Q_INVOKABLE void resetShortcuts();

    /**
     * @brief Presses the action from one source.
     * @return False if disabled, or if `args` doesn't have exactly the keys of `params` (ignored when it has none).
     */
    Q_INVOKABLE bool press(const QVariantMap &args = {});
    /** @brief Releases one press; does nothing if none is outstanding. */
    Q_INVOKABLE void release();

  signals:
    void pressed(const QVariantMap &args);
    void released();

    void hiddenChanged();
    void enabledChanged();
    void activeChanged();
    void typeChanged();
    void shortcutsChanged();
    void shortcutDefaultedChanged();

  private:
    // QQmlListProperty functions for `shortcuts`
    static void appendShortcut(QQmlListProperty<EmuShortcut> *list, EmuShortcut *shortcut);
    static qsizetype shortcutCount(QQmlListProperty<EmuShortcut> *list);
    static EmuShortcut *shortcutAt(QQmlListProperty<EmuShortcut> *list, qsizetype index);
    static void clearShortcuts(QQmlListProperty<EmuShortcut> *list);
    static void replaceShortcut(QQmlListProperty<EmuShortcut> *list, qsizetype index, EmuShortcut *shortcut);
    static void removeLastShortcut(QQmlListProperty<EmuShortcut> *list);

    // QQmlListProperty functions for `defaultShortcuts`
    static void appendDefaultShortcut(QQmlListProperty<EmuShortcut> *list, EmuShortcut *shortcut);
    static qsizetype defaultShortcutCount(QQmlListProperty<EmuShortcut> *list);
    static EmuShortcut *defaultShortcutAt(QQmlListProperty<EmuShortcut> *list, qsizetype index);
    static void clearDefaultShortcuts(QQmlListProperty<EmuShortcut> *list);

    /** @brief Takes ownership of a shortcut entering either list and watches it for changes. */
    void attachShortcut(EmuShortcut *shortcut);
    /** @brief Stops watching a shortcut that left either list, deleting it if owned and no longer listed. */
    void detachShortcut(EmuShortcut *shortcut);
    /** @brief Emits the signals for a change to the `shortcuts` list. */
    void notifyShortcutsChanged();
    /** @brief Recomputes `shortcutDefaulted`, emitting its signal only if it changed. */
    void updateShortcutDefaulted();

    bool m_hidden{false};
    bool m_enabled{true};
    bool m_active{false};
    Type m_type{Press};
    QList<EmuActionParam *> m_params;
    QList<EmuShortcut *> m_shortcuts;
    QList<EmuShortcut *> m_defaultShortcuts;
    // cached; both lists start empty, so they match
    bool m_shortcutDefaulted{true};

    // internal, counts the number of sources currently "pressing" for this action
    uint32_t m_pressCount{0};
};
