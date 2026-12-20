/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <variant>

#include <QList>
#include <QObject>
#include <QPointer>

class EmuAction;
class EmuActionManager;
class QKeyEvent;
class QMouseEvent;
class QWindow;

/**
 * @brief Triggers actions from key and mouse input in any window, via an application-wide event filter.
 */
class EmuShortcutTracker : public QObject
{
    Q_OBJECT

  public:
    /** @brief Installs the tracker on the running application. */
    explicit EmuShortcutTracker(EmuActionManager *manager, QObject *parent = nullptr);
    /** @brief Releases all held shortcuts and removes the tracker from the application. */
    ~EmuShortcutTracker() override;

    /** @brief Whether shortcuts are suspended, e.g. while the config window captures a new shortcut. */
    bool isSuspended() const;
    /** @brief Suspending releases all held shortcuts first. */
    void setSuspended(bool suspended);

    /** @brief Releases every held shortcut, e.g. when the application loses focus. */
    void releaseAll();

    /** @brief Handles input for every window; installed on the application by the constructor. */
    bool eventFilter(QObject *watched, QEvent *event) override;

  signals:
    /** @brief A shortcut was pressed for an action that needs parameters. */
    void parametersRequested(EmuAction *action);

  private:
    using Trigger = std::variant<Qt::Key, Qt::MouseButton>;

    // A shortcut whose action has been pressed and not yet released.
    struct HeldShortcut
    {
        QPointer<EmuAction> action;
        Trigger trigger;
        // the physical key, so the release matches even if modifiers changed first; 0 for mouse buttons
        quint32 nativeScanCode{};
        // identifies the physical key where there is no scan code (macOS)
        quint32 nativeVirtualKey{};
    };

    bool handleKeyPress(QWindow *window, QKeyEvent *event);
    bool handleKeyRelease(QKeyEvent *event);
    bool handleMousePress(QWindow *window, QMouseEvent *event);
    bool handleMouseRelease(QMouseEvent *event);

    /** @brief Whether a key event comes from the same physical key as a held shortcut. */
    static bool isSameKey(const HeldShortcut &held, const QKeyEvent &event);
    /** @brief Presses an action; returns false if it didn't trigger. */
    bool pressAction(EmuAction *action);
    /** @brief Releases the held entry at an index and removes it. */
    void releaseHeld(qsizetype index);

    QPointer<EmuActionManager> m_manager;
    QList<HeldShortcut> m_held;
    bool m_suspended{false};
};
