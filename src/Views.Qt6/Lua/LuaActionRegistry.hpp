/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <memory>
#include <string>
#include <vector>

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <sol/sol.hpp>

#include <Common.Views/ActionManager.hpp>

#include <Models/EmuAction.hpp>

class LuaRealm;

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
    bool separator{};
    bool hidden{};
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

    /** @brief Calls `getDisplayName`; gives `fallbackName` if it is unset, fails, or returns no text. */
    QString queryDisplayName() const;
    /** @brief Calls `getEnabled`; true if it is unset, false if it fails or returns a non-boolean. */
    bool queryEnabled() const;
    /** @brief Calls `getActive`; false if it is unset, fails, or returns a non-boolean. */
    bool queryActive() const;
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

  private:
    /** @brief The script actions matching a filter, in the order they were added. */
    std::vector<std::shared_ptr<LuaAction>> matching(const QString &filter) const;

    // Shared, so that an action can be removed while one of its callbacks is running.
    QHash<QString, std::shared_ptr<LuaAction>> m_actions;
};
