/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <QHash>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <sol/sol.hpp>

#include <Common.Views/ActionManager.hpp>
#include <Common.Views/Hotkey.hpp>

#include <Models/EmuAction.hpp>

class LuaRealm;

/** @brief The arguments for an action's parameters, by key. */
using LuaActionArgs = QMap<QString, QString>;

/** @brief A parameter of a script's action. */
struct LuaActionParam
{
    QString key;
    QString name;
    // As passed by the script; nil if absent.
    sol::main_reference validator;
    sol::main_reference getInitialValue;
    sol::main_reference getHints;
};

/** @brief Where and how a new action appears in menus. */
struct LuaActionPlacement
{
    /** @brief For legacy paths, the label and separator of each segment, including the action's; otherwise empty. */
    std::vector<ActionManager::MenuSegment> segments;
    ActionManager::PresentationParams presentation{};
};

/**
 * @brief The Lua side of an action added by a script; an EmuAction with the same key is its GUI side.
 * @note Unless noted, use on the Lua thread.
 */
struct LuaAction
{
    QString key;
    /** @brief The path the script passed, if it was a legacy one; otherwise empty. */
    std::string legacyPath;
    /** @brief The display name when `getDisplayName` doesn't provide one. */
    QString fallbackName;
    LuaRealm *owner{};
    std::vector<LuaActionParam> params;

    // Unset if the script didn't provide them.
    sol::main_protected_function onPress;
    sol::main_protected_function onRelease;
    sol::main_protected_function getDisplayName;
    sol::main_protected_function getEnabled;
    sol::main_protected_function getActive;

    /** @brief The GUI side; only dereference it on the GUI thread. */
    QPointer<EmuAction> action;

    /** @brief Whether the action was pressed and hasn't been released since; only used if `onRelease` is set. */
    bool pressed{};

    /** @brief Calls `getDisplayName`; gives `fallbackName` if it is unset, fails, or returns no text. */
    QString queryDisplayName() const;
    /** @brief Calls `getEnabled`; true if it is unset, false if it fails or returns a non-boolean. */
    bool queryEnabled() const;
    /** @brief Calls `getActive`; false if it is unset, fails, or returns a non-boolean. */
    bool queryActive() const;

    /**
     * @brief Whether `args` has exactly the keys of `params`, and passes their validators.
     * @note Always true without parameters. A validator that fails accepts its argument, as on Windows.
     */
    bool acceptsArgs(const LuaActionArgs &args) const;
};

/**
 * @brief Every action added by scripts, shared between them as they can use each other's actions.
 * @note Call its methods on the Lua thread. Unless noted, they wait for the GUI, and throw std::runtime_error if the
 * application is closing.
 */
class LuaActionRegistry : public QObject
{
    Q_OBJECT

  public:
    using QObject::QObject;

    /**
     * @brief Adds an action to the GUI with its current name and state, creating the menus it needs.
     * @return False if the action manager refuses it, or if its owner's Lua state is closing.
     */
    bool add(std::shared_ptr<LuaAction> action, const LuaActionPlacement &placement);

    /**
     * @brief Removes the script actions matching a filter, and script-created menus left empty.
     * @note Built-in actions are skipped, unlike on Windows, as the app depends on them.
     * @return The keys of the removed actions, in the order they were added.
     */
    QStringList remove(const QString &filter);

    /**
     * @brief Sets how an action or a menu is presented, replacing all previous parameters. If the key has no item yet,
     * they are kept for the menu that a script creates there.
     */
    void setPresentation(const QString &key, const ActionManager::PresentationParams &params);

    /** @brief How an action or a menu is presented; the defaults if there is none. */
    ActionManager::PresentationParams presentation(const QString &key) const;

    /** @brief Removes a script's actions and frees their callbacks; doesn't wait for the GUI, and never throws. */
    void removeOwnedBy(const LuaRealm *realm);

    /** @brief The script action with this key, or null; doesn't use the GUI. */
    std::shared_ptr<LuaAction> find(const QString &key) const;

    /** @brief Updates the GUI with the current display names of the script actions matching a filter. */
    void refreshDisplayNames(const QString &filter);
    /** @brief Updates the GUI with the current enabled states of the script actions matching a filter. */
    void refreshEnabled(const QString &filter);
    /** @brief Updates the GUI with the current active states of the script actions matching a filter. */
    void refreshActive(const QString &filter);

    /**
     * @brief Presses or releases a script action, running its callbacks before returning; doesn't wait for the GUI.
     *
     * Does nothing if the arguments aren't accepted or `getEnabled` gives false. Callback errors go to the console.
     * @param up Releases the action, even if it isn't pressed.
     * @param releaseOnRepress Whether pressing an action that is already pressed releases it instead.
     */
    void invoke(const std::shared_ptr<LuaAction> &action, bool up, bool releaseOnRepress, const LuaActionArgs &args);

    /**
     * @brief Locks hotkeys for every script, replacing any previous lock; doesn't wait for the GUI if nothing changes.
     * @param hotkeys Locks only shortcuts that conflict with these; if empty, locks all of them. Null unlocks.
     */
    void setLockedHotkeys(std::optional<std::vector<Hotkey>> hotkeys);
    /** @brief The hotkeys last passed to setLockedHotkeys(); doesn't use the GUI. */
    const std::optional<std::vector<Hotkey>> &lockedHotkeys() const;

  private:
    /** @brief Queues presses and releases from the GUI to the Lua thread; call on the GUI thread. */
    void connectGui(const std::shared_ptr<LuaAction> &action);

    /** @brief Handles a press from the GUI, which releases the action if a script already pressed it. */
    void onGuiPressed(const std::shared_ptr<LuaAction> &action, const LuaActionArgs &args);

    /** @brief Handles a release from the GUI, even if the action was disabled since; ignored if it isn't pressed. */
    void onGuiReleased(const std::shared_ptr<LuaAction> &action);

    /** @brief Marks an action as released and calls `onRelease`. */
    void release(LuaAction &action);

    /** @brief Queues the end of a menu's hold on an action, after it was released without the menu. */
    void dropMenuLatch(const LuaAction &action);

    /** @brief The script actions matching a filter, in the order they were added. */
    std::vector<std::shared_ptr<LuaAction>> matching(const QString &filter) const;

    // For menus that don't exist yet. The GUI thread reads it, but only while the Lua thread waits for it.
    QHash<QString, ActionManager::PresentationParams> m_pendingPresentations;
    // Shared, so that an action can be removed while one of its callbacks is running.
    QHash<QString, std::shared_ptr<LuaAction>> m_actions;
    // Kept as scripts passed them, as some can't be converted to shortcuts and back.
    std::optional<std::vector<Hotkey>> m_lockedHotkeys;
};
