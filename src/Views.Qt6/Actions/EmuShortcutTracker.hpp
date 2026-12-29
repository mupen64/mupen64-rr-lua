/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <memory>
#include <variant>
#include <vector>

#include <QList>
#include <QObject>
#include <QPointer>

#include "Models/EmuShortcut.hpp"

class EmuAction;
class EmuActionManager;
class QKeyEvent;
class QMouseEvent;
class QWindow;

/**
 * @brief Receives application-wide input events to trigger shortcuts registered with `EmuActionManager`.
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

    /**
     * @brief Makes shortcuts ignore presses until unlock(), replacing any previous lock; held ones still release.
     * @param only Locks only shortcuts that conflict with these; if empty, locks all of them.
     * @note Independent of setSuspended().
     */
    void lock(std::vector<std::unique_ptr<EmuShortcut>> only = {});
    /** @brief Removes the lock; does nothing if there is none. */
    void unlock();
    /** @brief Whether any shortcuts are locked. */
    bool isLocked() const;
    /** @brief The shortcuts passed to lock(); empty if all or none are locked. */
    const std::vector<std::unique_ptr<EmuShortcut>> &lockedShortcuts() const;

    /** @brief Releases every held shortcut, e.g. when the application loses focus. */
    void releaseAll();

    /** @brief Handles input for every window; installed on the application by the constructor. */
    bool eventFilter(QObject *watched, QEvent *event) override;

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

    /** @brief Whether the lock covers a shortcut. */
    bool isShortcutLocked(const EmuShortcut &shortcut) const;

    /** @brief Whether a key event comes from the same physical key as a held shortcut. */
    static bool isSameKey(const HeldShortcut &held, const QKeyEvent &event);
    /** @brief Presses an action; returns false if it didn't trigger. */
    bool pressAction(EmuAction *action);
    /** @brief Releases the held entry at an index and removes it. */
    void releaseHeld(qsizetype index);

    QPointer<EmuActionManager> m_manager;
    QList<HeldShortcut> m_held;
    bool m_suspended{false};

    // TODO: track locks per script, so that a script's lock ends when it stops without undoing another's.
    bool m_locked{false};
    std::vector<std::unique_ptr<EmuShortcut>> m_lockedShortcuts;
};
