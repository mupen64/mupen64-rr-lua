/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaActionRegistry.hpp"

#include <functional>
#include <type_traits>
#include <utility>

#include <QList>
#include <QMetaObject>
#include <QQmlListProperty>
#include <QVariant>

#include <lua.hpp>

#include <EmuContext.hpp>
#include <Models/EmuActionManager.hpp>
#include <Models/EmuActionParam.hpp>
#include <Models/EmuMenu.hpp>

#include "LuaInternal.hpp"
#include "LuaRealm.hpp"

namespace
{
// Marks the menus created for scripts, which are removed once empty.
constexpr const char *SCRIPT_MENU_PROPERTY = "__mupen_script_menu";

bool queryBool(const sol::main_protected_function &func)
{
    const sol::protected_function_result result = func();
    return result.valid() && result.get_type() == sol::type::boolean && result.get<bool>();
}

// The functions below run on the GUI thread.

// Removes a menu if it was created for a script and is now empty, then does the same for its parents.
void removeEmptyMenus(EmuActionManager &manager, EmuMenu *menu)
{
    while (menu && menu->property(SCRIPT_MENU_PROPERTY).toBool() && manager.children(menu->key()).isEmpty())
    {
        EmuMenu *parent = manager.parentMenu(menu);
        manager.remove(menu->key());
        menu->deleteLater();
        menu = parent;
    }
}

// Registers the menus missing above a key; returns false, leaving none of them behind, if one is refused.
bool createMenus(EmuActionManager &manager, const QString &key, const LuaActionPlacement &placement)
{
    EmuMenu *parent = nullptr;
    size_t i = 0;
    for (qsizetype dot = key.indexOf(u'.'); dot >= 0; dot = key.indexOf(u'.', dot + 1), ++i)
    {
        const QString menuKey = key.left(dot);
        if (EmuMenu *existing = manager.find(menuKey))
        {
            parent = existing;
            continue;
        }

        // the parent also keeps QML from taking ownership
        auto *menu = new EmuMenu(&manager);
        menu->setKey(menuKey);
        menu->setProperty(SCRIPT_MENU_PROPERTY, true);
        if (i < placement.segments.size())
        {
            menu->setText(QString::fromStdString(placement.segments[i].label));
            menu->setSep(placement.segments[i].has_separator);
        }
        if (!manager.add(menu))
        {
            delete menu;
            removeEmptyMenus(manager, parent);
            return false;
        }
        parent = menu;
    }
    return true;
}

// Registers an action along with its menus; returns null, leaving nothing behind, if it is refused.
EmuAction *createAction(
    const LuaAction &source, const LuaActionPlacement &placement, const QString &text, bool enabled, bool active)
{
    EmuActionManager *manager = EmuActionManager::instance();
    if (!manager || !createMenus(*manager, source.key, placement)) return nullptr;

    // the parent also keeps QML from taking ownership
    auto *action = new EmuAction(manager);
    action->setKey(source.key);
    action->setText(text);
    action->setSep(placement.separator);
    action->setHidden(placement.hidden);
    action->setEnabled(enabled);
    action->setActive(active);
    // menus latch actions that need a release, as on Windows
    action->setType(source.onRelease.valid() ? EmuAction::Hold : EmuAction::Press);

    QQmlListProperty<EmuActionParam> params = action->params();
    for (const LuaActionParam &param : source.params)
    {
        auto *item = new EmuActionParam(action);
        item->setKey(param.key);
        item->setText(param.name);
        params.append(&params, item);
    }

    if (manager->add(action)) return action;

    delete action;
    const qsizetype dot = source.key.lastIndexOf(u'.');
    if (dot >= 0) removeEmptyMenus(*manager, manager->find(source.key.left(dot)));
    return nullptr;
}

void removeActions(const QList<QPointer<EmuAction>> &actions)
{
    EmuActionManager *manager = EmuActionManager::instance();
    if (!manager) return;

    for (const QPointer<EmuAction> &action : actions)
    {
        if (!action || manager->findAction(action->key()) != action) continue;
        EmuMenu *menu = manager->parentMenu(action);
        manager->remove(action->key());
        action->deleteLater();
        removeEmptyMenus(*manager, menu);
    }
}

// Runs a query for each action on this thread, then passes the results to a setter on the GUI thread.
template <typename Query, typename Setter>
void pushValues(const std::vector<std::shared_ptr<LuaAction>> &actions, Query query, Setter setter)
{
    using Value = std::invoke_result_t<Query, const LuaAction &>;
    std::vector<std::pair<QPointer<EmuAction>, Value>> values;
    values.reserve(actions.size());
    for (const auto &action : actions) values.emplace_back(action->action, std::invoke(query, *action));
    if (values.empty()) return;

    LuaInternal::onGui([&] {
        for (const auto &[action, value] : values)
        {
            if (action) std::invoke(setter, *action, value);
        }
    });
}
} // namespace

// LuaAction
// ============================================

QString LuaAction::queryDisplayName() const
{
    if (!getDisplayName.valid()) return fallbackName;
    const sol::protected_function_result result = getDisplayName();
    if (!result.valid() || result.return_count() == 0) return fallbackName;

    // accepts numbers too, as on Windows
    size_t size = 0;
    const char *name = lua_tolstring(result.lua_state(), result.stack_index(), &size);
    return size > 0 ? QString::fromUtf8(name, static_cast<qsizetype>(size)) : fallbackName;
}

bool LuaAction::queryEnabled() const
{
    return !getEnabled.valid() || queryBool(getEnabled);
}

bool LuaAction::queryActive() const
{
    return getActive.valid() && queryBool(getActive);
}

// LuaActionRegistry
// ============================================

bool LuaActionRegistry::add(std::shared_ptr<LuaAction> action, const LuaActionPlacement &placement)
{
    if (!action->owner || !action->owner->state() || m_actions.contains(action->key)) return false;

    const QString text = action->queryDisplayName();
    const bool enabled = action->queryEnabled();
    const bool active = action->queryActive();

    const bool added = LuaInternal::onGui([&] {
        action->action = createAction(*action, placement, text, enabled, active);
        return !action->action.isNull();
    });
    if (added) m_actions.insert(action->key, std::move(action));
    return added;
}

QStringList LuaActionRegistry::remove(const QString &filter)
{
    const auto actions = matching(filter);
    if (actions.empty()) return {};

    QStringList keys;
    QList<QPointer<EmuAction>> removed;
    for (const auto &action : actions)
    {
        m_actions.remove(action->key);
        keys.append(action->key);
        removed.append(action->action);
    }
    LuaInternal::onGui([&] { removeActions(removed); });
    return keys;
}

void LuaActionRegistry::removeOwnedBy(const LuaRealm *realm)
{
    QList<QPointer<EmuAction>> removed;
    for (auto it = m_actions.begin(); it != m_actions.end();)
    {
        if ((*it)->owner != realm)
        {
            ++it;
            continue;
        }
        removed.append((*it)->action);
        it = m_actions.erase(it);
    }
    if (removed.isEmpty()) return;

    // queued on the same object as onGui(), so a later add() runs after this
    if (EmuContext *context = EmuContext::instance())
        QMetaObject::invokeMethod(context, [removed] { removeActions(removed); }, Qt::QueuedConnection);
}

std::shared_ptr<LuaAction> LuaActionRegistry::find(const QString &key) const
{
    return m_actions.value(key);
}

void LuaActionRegistry::refreshDisplayNames(const QString &filter)
{
    pushValues(matching(filter), &LuaAction::queryDisplayName, &EmuAction::setText);
}

void LuaActionRegistry::refreshEnabled(const QString &filter)
{
    pushValues(matching(filter), &LuaAction::queryEnabled, &EmuAction::setEnabled);
}

void LuaActionRegistry::refreshActive(const QString &filter)
{
    pushValues(matching(filter), &LuaAction::queryActive, &EmuAction::setActive);
}

std::vector<std::shared_ptr<LuaAction>> LuaActionRegistry::matching(const QString &filter) const
{
    if (filter.isEmpty() || m_actions.isEmpty()) return {};

    // the manager's order is the order they were added in
    const QStringList keys = LuaInternal::onGui([&] {
        const EmuActionManager *manager = EmuActionManager::instance();
        return manager ? manager->match(filter) : QStringList();
    });

    std::vector<std::shared_ptr<LuaAction>> actions;
    for (const QString &key : keys)
    {
        // menus and built-in actions aren't in the registry
        if (auto action = find(key)) actions.push_back(std::move(action));
    }
    return actions;
}
