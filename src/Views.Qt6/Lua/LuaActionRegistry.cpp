/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaActionRegistry.hpp"

// LuaAction
// ============================================

QString LuaAction::queryDisplayName() const
{
    return fallbackName;
}

bool LuaAction::queryEnabled() const
{
    return true;
}

bool LuaAction::queryActive() const
{
    return false;
}

// LuaActionRegistry
// ============================================

bool LuaActionRegistry::add(std::shared_ptr<LuaAction> action, const LuaActionPlacement &placement)
{
    return false;
}

QStringList LuaActionRegistry::remove(const QString &filter)
{
    return {};
}

void LuaActionRegistry::removeOwnedBy(const LuaRealm *realm)
{
}

std::shared_ptr<LuaAction> LuaActionRegistry::find(const QString &key) const
{
    return nullptr;
}

void LuaActionRegistry::refreshDisplayNames(const QString &filter)
{
}

void LuaActionRegistry::refreshEnabled(const QString &filter)
{
}

void LuaActionRegistry::refreshActive(const QString &filter)
{
}

std::vector<std::shared_ptr<LuaAction>> LuaActionRegistry::matching(const QString &filter) const
{
    return {};
}
