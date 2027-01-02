/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <QHash>
#include <QQmlListProperty>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <lua.hpp>
#include <sol/sol.hpp>

#include <Common.Views/Hotkey.hpp>
#include <Common.Views/LegacyActionPath.hpp>

#include <Models/EmuAction.hpp>
#include <Models/EmuActionManager.hpp>
#include <Models/EmuActionParam.hpp>
#include <Models/EmuMenu.hpp>
#include <Models/EmuShortcut.hpp>

#include "LuaActionRegistry.hpp"
#include "LuaHotkey.hpp"
#include "LuaInternal.hpp"
#include "LuaRealm.hpp"
#include "LuaUtils.hpp"

namespace LuaInternal
{
namespace
{
// Argument and result conversion
// ============================================

/** @brief Whether a path or filter uses the legacy `A > B` syntax. */
bool isLegacyPath(std::string_view path)
{
    return path.contains('>');
}

/** @brief Whether a string is a dot-separated list of kebab-case segments; filters may end in, or be, a `*`. */
bool isValidKey(const QString &key, bool allowWildcard)
{
    static const QString segments = "[a-z0-9]+(-[a-z0-9]+)*(\\.[a-z0-9]+(-[a-z0-9]+)*)*";
    static const QRegularExpression path(QRegularExpression::anchoredPattern(segments));
    static const QRegularExpression filter(QRegularExpression::anchoredPattern(segments + "(\\.\\*)?|\\*"));
    return (allowWildcard ? filter : path).match(key).hasMatch();
}

/** @brief Converts a string or number to a string, as Windows does; nothing for other types. */
std::optional<std::string> toString(const sol::object &value)
{
    // converts a copy on the stack, as this changes numbers in place
    lua_State *L = value.lua_state();
    value.push(L);
    size_t size = 0;
    std::optional<std::string> result;
    if (const char *str = lua_tolstring(L, -1, &size)) result.emplace(str, size);
    lua_pop(L, 1);
    return result;
}

/** @brief Reads a required string field; accepts numbers too, as on Windows. */
std::string readString(const sol::table &table, const char *field)
{
    auto value = toString(table.get<sol::object>(field));
    if (!value) throw std::runtime_error(std::string("Expected '") + field + "' field to be a string");
    return std::move(*value);
}

/** @brief Reads a field by its truthiness; nothing if it is nil. */
std::optional<bool> readFlag(const sol::table &table, const char *field)
{
    const auto value = table.get<sol::object>(field);
    if (value.get_type() == sol::type::lua_nil) return std::nullopt;
    return value.get_type() != sol::type::boolean || value.as<bool>();
}

/** @brief Reads a function field; anything else counts as unset, as on Windows. */
sol::main_reference readFunction(const sol::table &table, const char *field)
{
    const auto value = table.get<sol::object>(field);
    if (value.get_type() != sol::type::function) return {};
    return sol::main_reference(value);
}

/**
 * @brief Reads an action path, converting a legacy one to its key.
 * @param placement If not null, receives the menu labels and flags that a legacy path contains.
 * @throws std::runtime_error if the path is malformed or has a wildcard.
 */
QString readActionPath(std::string_view path, LuaActionPlacement *placement = nullptr)
{
    if (isLegacyPath(path))
    {
        auto legacy = LegacyActionPath::parse(path);
        if (!legacy) throw std::runtime_error("Malformed action path");
        if (placement)
        {
            placement->presentation = {
                .has_separator = legacy->menu.back().has_separator, .menu_hidden = legacy->hidden};
            placement->segments = std::move(legacy->menu);
        }
        return QString::fromStdString(legacy->id);
    }

    const QString key = QString::fromUtf8(path);
    if (!isValidKey(key, false)) throw std::runtime_error("Expected a dot-separated action ID");
    return key;
}

/**
 * @brief Reads an action filter, converting a legacy one to a filter on keys; an empty filter stays empty.
 * @throws std::runtime_error if the filter is malformed.
 */
QString readActionFilter(std::string_view filter)
{
    if (filter.empty()) return {};
    if (isLegacyPath(filter))
    {
        const auto legacy = LegacyActionPath::parse(filter, true);
        if (!legacy) throw std::runtime_error("Malformed action path");
        return QString::fromStdString(legacy->id);
    }

    const QString key = QString::fromUtf8(filter);
    if (!isValidKey(key, true)) throw std::runtime_error("Expected a dot-separated action filter");
    return key;
}

/**
 * @brief Reads an `ActionParam` table.
 * @throws std::runtime_error if the key or name isn't a string.
 */
LuaActionParam readActionParam(const sol::table &table)
{
    return {
        .key = QString::fromStdString(readString(table, "key")),
        .name = QString::fromStdString(readString(table, "name")),
        .validator = readFunction(table, "validator"),
        .getInitialValue = readFunction(table, "get_initial_value"),
        .getHints = readFunction(table, "get_hints"),
    };
}

/** @brief Creates an `ActionParam` table holding the functions that the script passed. */
sol::table createParamTable(lua_State *L, const LuaActionParam &param)
{
    sol::table table(L, sol::new_table{0, 5});
    table["key"] = param.key;
    table["name"] = param.name;
    if (param.validator.valid()) table["validator"] = param.validator;
    if (param.getInitialValue.valid()) table["get_initial_value"] = param.getInitialValue;
    if (param.getHints.valid()) table["get_hints"] = param.getHints;
    return table;
}

/** @brief Reads the presentation fields of a table, keeping the given values for missing ones. */
ActionManager::PresentationParams readPresentation(
    const sol::table &table, ActionManager::PresentationParams params = {})
{
    if (const auto separator = readFlag(table, "has_separator")) params.has_separator = *separator;
    if (const auto hidden = readFlag(table, "menu_hidden")) params.menu_hidden = *hidden;
    return params;
}

/**
 * @brief Reads an `ActionAddParams` table, without adding the action.
 * @param placement Receives where the action goes in menus.
 * @throws std::runtime_error if the path or a parameter is malformed.
 */
std::shared_ptr<LuaAction> readAction(LuaRealm &realm, const sol::table &table, LuaActionPlacement &placement)
{
    auto action = std::make_shared<LuaAction>();
    action->owner = &realm;

    const std::string path = readString(table, "path");
    action->key = readActionPath(path, &placement);
    if (isLegacyPath(path)) action->legacyPath = path;

    // these override the flags in a legacy path
    placement.presentation = readPresentation(table, placement.presentation);

    const auto params = table.get<sol::object>("params");
    if (params.get_type() != sol::type::lua_nil)
    {
        if (params.get_type() != sol::type::table) throw std::runtime_error("Expected 'params' field to be a table");
        const auto list = params.as<sol::table>();
        for (size_t i = 1; i <= list.size(); ++i)
        {
            const auto param = list.get<sol::object>(i);
            if (param.get_type() != sol::type::table)
                throw std::runtime_error("Expected 'params' field to only contain tables");
            action->params.push_back(readActionParam(param.as<sol::table>()));
        }
    }

    action->fallbackName = placement.segments.empty() ? action->key.section(u'.', -1)
                                                      : QString::fromStdString(placement.segments.back().label);
    // as on Windows, marks actions that ask for parameters
    if (!action->params.empty()) action->fallbackName.prepend("> ");

    const auto readCallback = [&](const char *field) -> sol::main_protected_function {
        const auto func = readFunction(table, field);
        if (!func.valid()) return {};
        return sol::main_protected_function(realm.state(), func, realm.messageHandler());
    };
    action->onPress = readCallback("on_press");
    action->onRelease = readCallback("on_release");
    action->getDisplayName = readCallback("get_display_name");
    action->getEnabled = readCallback("get_enabled");
    action->getActive = readCallback("get_active");
    return action;
}

/** @brief The keys of the actions matching a filter, without menus, in the order they were added. */
QStringList matchActions(const QString &filter)
{
    if (filter.isEmpty()) return {};
    return onGui([&] {
        const EmuActionManager *manager = EmuActionManager::instance();
        if (!manager) return QStringList();
        QStringList keys = manager->match(filter);
        keys.removeIf([&](const QString &key) { return !manager->findAction(key); });
        return keys;
    });
}

/** @brief The menu item for an action, or null; call on the GUI thread. */
EmuAction *findGuiAction(const QString &key)
{
    const EmuActionManager *manager = EmuActionManager::instance();
    return manager ? manager->findAction(key) : nullptr;
}

/** @brief The legacy paths of this script's actions, by key; collect them before removing any. */
QHash<QString, std::string> legacyPaths(const LuaRealm &realm, const QStringList &keys)
{
    QHash<QString, std::string> paths;
    for (const QString &key : keys)
    {
        const auto action = realm.actions()->find(key);
        if (action && action->owner == &realm && !action->legacyPath.empty()) paths.insert(key, action->legacyPath);
    }
    return paths;
}

/** @brief Creates a list of action paths, using a key's legacy path if it has one in `legacy`. */
sol::stack_table createPathTable(lua_State *L, const QStringList &keys, const QHash<QString, std::string> &legacy)
{
    sol::stack_table table(L, sol::new_table{static_cast<int>(keys.size()), 0});
    int i = 1;
    for (const QString &key : keys)
    {
        if (const auto it = legacy.constFind(key); it != legacy.cend())
            table.raw_set(i++, *it);
        else
            table.raw_set(i++, key);
    }
    return table;
}

/**
 * @brief Reads an `ActionArgumentMap` table.
 * @throws std::runtime_error if a key or value isn't a string.
 */
LuaActionArgs readActionArgs(const sol::table &table)
{
    LuaActionArgs args;
    for (const auto &[key, value] : table)
    {
        const auto keyString = toString(key);
        const auto valueString = toString(value);
        if (!keyString || !valueString)
            throw std::runtime_error("Action parameter table must contain string-to-string entries");
        args.insert(QString::fromStdString(*keyString), QString::fromStdString(*valueString));
    }
    return args;
}

/**
 * @brief Presses or releases a built-in action; does nothing if it doesn't exist. Call on the GUI thread.
 *
 * Hold actions stay pressed until released, or pressed again with `releaseOnRepress`; others are released at once.
 */
void invokeBuiltIn(const QString &key, bool up, bool releaseOnRepress, const LuaActionArgs &args)
{
    EmuActionManager *manager = EmuActionManager::instance();
    EmuAction *action = findGuiAction(key);
    if (!action || (!up && !action->isEnabled())) return;

    if (action->getType() != EmuAction::Hold)
    {
        if (up) return;
        QVariantMap values;
        for (const auto &[name, value] : args.asKeyValueRange()) values.insert(name, value);
        if (action->press(values)) action->release();
        return;
    }

    const bool latched = manager->takeLatch(action);
    if (!up && (!latched || !releaseOnRepress)) manager->trigger(action);
    // ends the previous latch; if the action was just latched again, it stays pressed throughout
    if (latched) action->release();
}

/** @brief Reads a list of `Hotkey` tables; throws std::runtime_error if one is invalid. */
std::vector<Hotkey> readHotkeys(const sol::table &table)
{
    std::vector<Hotkey> hotkeys;
    const size_t size = table.size();
    for (size_t i = 1; i <= size; ++i)
    {
        const auto hotkey = table.get<sol::object>(i);
        if (hotkey.get_type() != sol::type::table) throw std::runtime_error("Expected a list of hotkey tables");
        hotkeys.push_back(readHotkey(hotkey.as<sol::table>()));
    }
    return hotkeys;
}

/**
 * @brief Replaces an action's shortcuts with a hotkey, or removes them if it has no trigger. Call on the GUI thread.
 *
 * The hotkey also becomes the action's default if it has none.
 * @param overwriteExisting If false, an action that already has a shortcut keeps it.
 * @return False if the action doesn't exist, or if the hotkey can't be a shortcut in Qt; its shortcuts are then kept.
 */
bool associateShortcut(const QString &key, const Hotkey &hotkey, bool overwriteExisting)
{
    EmuAction *action = findGuiAction(key);
    if (!action) return false;
    const auto createShortcut = [&] {
        EmuShortcut *shortcut = toShortcut(hotkey).release();
        shortcut->setParent(action);
        return shortcut;
    };

    const bool isSet = toShortcut(hotkey)->isSet();
    // an empty hotkey unbinds; any other that converts to nothing is unsupported
    if (hotkey.is_assigned() && !hotkey.is_empty() && !isSet) return false;

    // set even if the action keeps its shortcut, so that a customized one can be reset
    QQmlListProperty<EmuShortcut> defaults = action->defaultShortcuts();
    if (isSet && defaults.count(&defaults) == 0) defaults.append(&defaults, createShortcut());

    QQmlListProperty<EmuShortcut> shortcuts = action->shortcuts();
    const qsizetype count = shortcuts.count(&shortcuts);
    if (count > 0 && !overwriteExisting) return true;

    if (!isSet)
    {
        shortcuts.clear(&shortcuts);
        return true;
    }
    if (count == 0)
    {
        shortcuts.append(&shortcuts, createShortcut());
        return true;
    }
    for (qsizetype i = count; i > 1; --i) shortcuts.removeLast(&shortcuts);
    shortcuts.replace(&shortcuts, 0, createShortcut());
    return true;
}

// Bindings
// ============================================

bool add(sol::this_state L, const sol::table &params)
{
    LuaRealm &realm = *getRealm(L);
    LuaActionPlacement placement;
    auto action = readAction(realm, params, placement);
    return realm.actions()->add(std::move(action), placement);
}
sol::stack_table remove(sol::this_state L, std::string_view filter)
{
    const LuaRealm &realm = *getRealm(L);
    const QString keyFilter = readActionFilter(filter);
    QHash<QString, std::string> legacy;
    if (isLegacyPath(filter)) legacy = legacyPaths(realm, matchActions(keyFilter));
    return createPathTable(L, realm.actions()->remove(keyFilter), legacy);
}
bool associateHotkey(std::string_view path, const sol::table &hotkey, LuaOptional<bool> overwrite_existing)
{
    const QString key = readActionPath(path);
    const Hotkey value = readHotkey(hotkey);
    const auto *overwrite = std::get_if<bool>(&overwrite_existing);
    return onGui([&] { return associateShortcut(key, value, overwrite && *overwrite); });
}
void setPresentationParameters(sol::this_state L, std::string_view path, const sol::table &params)
{
    const QString key = readActionPath(path);
    getRealm(L)->actions()->setPresentation(key, readPresentation(params));
}
sol::stack_table getPresentationParameters(sol::this_state L, std::string_view path)
{
    const auto params = getRealm(L)->actions()->presentation(readActionPath(path));
    sol::stack_table table(L, sol::new_table{0, 2});
    table.raw_set("has_separator", params.has_separator);
    table.raw_set("menu_hidden", params.menu_hidden);
    return table;
}
void beginBatchWork()
{
}
void endBatchWork()
{
}
void notifyDisplayNameChanged(sol::this_state L, std::string_view filter)
{
    getRealm(L)->actions()->refreshDisplayNames(readActionFilter(filter));
}
void notifyEnabledChanged(sol::this_state L, std::string_view filter)
{
    getRealm(L)->actions()->refreshEnabled(readActionFilter(filter));
}
void notifyActiveChanged(sol::this_state L, std::string_view filter)
{
    getRealm(L)->actions()->refreshActive(readActionFilter(filter));
}
QString getDisplayName(sol::this_state L, std::string_view filter, LuaOptional<bool> ignore_override)
{
    QString key = readActionFilter(filter);
    // a filter matching a single action gives its name; otherwise it can only name a menu
    if (const QStringList matches = matchActions(key); matches.size() == 1) key = matches.front();

    const QString lastSegment = key.section(u'.', -1);
    const auto *ignoreOverride = std::get_if<bool>(&ignore_override);
    if (ignoreOverride && *ignoreOverride)
    {
        if (const auto action = getRealm(L)->actions()->find(key)) return action->fallbackName;
        if (onGui([&] { return findGuiAction(key) != nullptr; })) return lastSegment;
    }
    return onGui([&] {
        const EmuActionManager *manager = EmuActionManager::instance();
        const EmuMenu *item = manager ? manager->find(key) : nullptr;
        return item ? item->text() : lastSegment;
    });
}
bool getEnabled(std::string_view path)
{
    return onGui([key = readActionPath(path)] {
        const EmuAction *action = findGuiAction(key);
        return action && action->isEnabled();
    });
}
bool getActive(std::string_view path)
{
    return onGui([key = readActionPath(path)] {
        const EmuAction *action = findGuiAction(key);
        return action && action->isActive();
    });
}
bool getActivatability(sol::this_state L, std::string_view path)
{
    const QString key = readActionPath(path);
    if (const auto action = getRealm(L)->actions()->find(key)) return action->getActive.valid();
    return onGui([&] {
        const EmuAction *action = findGuiAction(key);
        return action && action->getType() == EmuAction::Toggle;
    });
}
sol::stack_table getParams(sol::this_state L, std::string_view path)
{
    const LuaRealm &realm = *getRealm(L);
    const QString key = readActionPath(path);

    std::vector<LuaActionParam> params;
    if (const auto action = realm.actions()->find(key); action && action->owner == &realm)
    {
        params = action->params;
    }
    else
    {
        // functions can't be passed between scripts, so other actions only give keys and names
        params = onGui([&] {
            std::vector<LuaActionParam> result;
            EmuAction *guiAction = findGuiAction(key);
            if (!guiAction) return result;
            QQmlListProperty<EmuActionParam> list = guiAction->params();
            for (qsizetype i = 0; i < list.count(&list); ++i)
            {
                const EmuActionParam *param = list.at(&list, i);
                result.push_back({.key = param->key(), .name = param->text()});
            }
            return result;
        });
    }

    sol::stack_table table(L, sol::new_table{static_cast<int>(params.size()), 0});
    int i = 1;
    for (const LuaActionParam &param : params) table.raw_set(i++, createParamTable(L, param));
    return table;
}
sol::stack_table getActionsMatchingFilter(sol::this_state L, std::string_view filter)
{
    const QStringList keys = matchActions(readActionFilter(filter));
    QHash<QString, std::string> legacy;
    if (isLegacyPath(filter)) legacy = legacyPaths(*getRealm(L), keys);
    return createPathTable(L, keys, legacy);
}
void invoke(sol::this_state L, std::string_view path, LuaOptional<bool> up, LuaOptional<bool> release_on_repress,
    LuaOptional<sol::table> params)
{
    const QString key = readActionPath(path);
    const auto *upValue = std::get_if<bool>(&up);
    const auto *releaseValue = std::get_if<bool>(&release_on_repress);
    const auto *paramsTable = std::get_if<sol::table>(&params);
    const bool isUp = upValue && *upValue;
    const bool releaseOnRepress = !releaseValue || *releaseValue;
    const LuaActionArgs args = paramsTable ? readActionArgs(*paramsTable) : LuaActionArgs();

    LuaActionRegistry &actions = *getRealm(L)->actions();
    if (const auto action = actions.find(key))
        actions.invoke(action, isUp, releaseOnRepress, args);
    else
        onGui([&] { invokeBuiltIn(key, isUp, releaseOnRepress, args); });
}
void lockHotkeys(sol::this_state L, bool lock, LuaOptional<sol::table> hotkeys)
{
    // read even when unlocking, so that invalid hotkeys always raise an error
    std::optional<std::vector<Hotkey>> locked(std::in_place);
    if (const auto *table = std::get_if<sol::table>(&hotkeys)) locked = readHotkeys(*table);
    if (!lock) locked.reset();
    getRealm(L)->actions()->setLockedHotkeys(std::move(locked));
}
LuaOptional<sol::table> getLockedHotkeys(sol::this_state L)
{
    const auto &locked = getRealm(L)->actions()->lockedHotkeys();
    if (!locked) return sol::lua_nil;

    sol::table table(L, sol::new_table{static_cast<int>(locked->size()), 0});
    int i = 1;
    for (const Hotkey &hotkey : *locked) table.raw_set(i++, createHotkeyTable(L, hotkey));
    return table;
}
bool getHotkeysLocked(sol::this_state L)
{
    return getRealm(L)->actions()->lockedHotkeys().has_value();
}
} // namespace

void registerActionAPIs(sol::state_view &lua)
{
    // clang-format off
    createNamedFunctionTable(lua, "action", {
        reg<"add", add>, 
        reg<"remove", remove>, 
        reg<"associate_hotkey", associateHotkey>, 
        reg<"set_presentation_parameters", setPresentationParameters>, 
        reg<"get_presentation_parameters", getPresentationParameters>, 
        reg<"begin_batch_work", beginBatchWork>, 
        reg<"end_batch_work", endBatchWork>, 
        reg<"notify_display_name_changed", notifyDisplayNameChanged>, 
        reg<"notify_enabled_changed", notifyEnabledChanged>, 
        reg<"notify_active_changed", notifyActiveChanged>, 
        reg<"get_display_name", getDisplayName>, 
        reg<"get_enabled", getEnabled>, 
        reg<"get_active", getActive>, 
        reg<"get_activatability", getActivatability>, 
        reg<"get_params", getParams>, 
        reg<"get_actions_matching_filter", getActionsMatchingFilter>, 
        reg<"invoke", invoke>, 
        reg<"lock_hotkeys", lockHotkeys>, 
        reg<"get_locked_hotkeys", getLockedHotkeys>, 
        reg<"get_hotkeys_locked", getHotkeysLocked>, 
    });
    // clang-format on
}
/*

*/
} // namespace LuaInternal