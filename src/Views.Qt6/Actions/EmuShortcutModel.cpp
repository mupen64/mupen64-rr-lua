/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "EmuShortcutModel.hpp"

#include <QQmlListProperty>
#include <QStringList>

#include "Models/EmuAction.hpp"
#include "Models/EmuActionManager.hpp"
#include "Models/EmuMenu.hpp"
#include "Models/EmuShortcut.hpp"

namespace
{
// Joins the menus' texts, outermost first, as Windows labels its hotkey groups.
QString labelFor(const QList<const EmuMenu *> &chain)
{
    QStringList texts;
    texts.reserve(chain.size());
    for (const EmuMenu *menu : chain) texts.append(menu->text());
    return texts.join(u" > ");
}
} // namespace

EmuShortcutModel::EmuShortcutModel(EmuActionManager *manager) : QAbstractListModel(manager), m_manager(manager)
{
}

int EmuShortcutModel::count() const
{
    return static_cast<int>(m_rows.size());
}

QVariantMap EmuShortcutModel::groupLabels() const
{
    QVariantMap labels;
    for (const Group &group : m_groups) labels.insert(group.menu->key(), group.label);
    return labels;
}

int EmuShortcutModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant EmuShortcutModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid)) return {};
    const Row &row = m_rows[index.row()];
    switch (role)
    {
    case ItemRole:
        return QVariant::fromValue(row.action);
    case KeyRole:
        return row.action->key();
    case TextRole:
        return row.action->text();
    case GroupRole:
        return m_groups[groupIndex(row.group)].label;
    case GroupKeyRole:
        return row.group->key();
    case ShortcutTextRole: {
        QQmlListProperty<EmuShortcut> list = row.action->shortcuts();
        return list.count(&list) > 0 ? list.at(&list, 0)->displayText() : QString();
    }
    case DefaultedRole:
        return row.action->isShortcutDefaulted();
    default:
        return {};
    }
}

QHash<int, QByteArray> EmuShortcutModel::roleNames() const
{
    return {
        {ItemRole, "item"},
        {KeyRole, "key"},
        {TextRole, "text"},
        {GroupRole, "group"},
        {GroupKeyRole, "groupKey"},
        {ShortcutTextRole, "shortcutText"},
        {DefaultedRole, "defaulted"},
    };
}

void EmuShortcutModel::insertAction(EmuAction *action)
{
    if (!action || rowOf(action) >= 0) return;
    const EmuMenu *parent = m_manager->parentMenu(action);
    if (!parent) return;

    const bool newGroup = groupIndex(parent) < 0;
    if (newGroup)
    {
        Group group{.menu = parent, .chain = {}, .label = {}};
        for (const EmuMenu *menu = parent; menu; menu = m_manager->parentMenu(menu)) group.chain.prepend(menu);
        group.label = labelFor(group.chain);
        for (const EmuMenu *menu : std::as_const(group.chain)) watchMenu(menu);
        m_groups.append(std::move(group));
    }

    // A new group has no rows, so its block starts at the end of the list, matching its place in m_groups.
    const auto row = static_cast<int>(groupRows(parent).second);
    beginInsertRows({}, row, row);
    m_rows.insert(row, Row{.action = action, .group = parent});
    endInsertRows();

    connect(action, &EmuMenu::textChanged, this, [this, action] { refreshAction(action); });
    connect(action, &EmuAction::shortcutsChanged, this, [this, action] { refreshAction(action); });
    connect(action, &EmuAction::shortcutDefaultedChanged, this, [this, action] { refreshAction(action); });
    countChanged();
    if (newGroup) groupLabelsChanged();
}

void EmuShortcutModel::removeAction(EmuAction *action)
{
    const qsizetype row = rowOf(action);
    if (row < 0) return;
    disconnect(action, nullptr, this, nullptr);

    const EmuMenu *parent = m_rows[row].group;
    beginRemoveRows({}, static_cast<int>(row), static_cast<int>(row));
    m_rows.remove(row);
    endRemoveRows();

    const auto [first, end] = groupRows(parent);
    if (first == end)
    {
        const qsizetype index = groupIndex(parent);
        for (const EmuMenu *menu : std::as_const(m_groups[index].chain)) unwatchMenu(menu);
        m_groups.remove(index);
    }
    countChanged();
    if (first == end) groupLabelsChanged();
}

void EmuShortcutModel::refreshAction(EmuAction *action)
{
    const qsizetype row = rowOf(action);
    if (row < 0) return;
    const QModelIndex changed = index(static_cast<int>(row));
    dataChanged(changed, changed, {TextRole, ShortcutTextRole, DefaultedRole});
}

void EmuShortcutModel::refreshGroups(const EmuMenu *menu)
{
    bool changed = false;
    for (Group &group : m_groups)
    {
        if (!group.chain.contains(menu)) continue;
        QString label = labelFor(group.chain);
        if (label == group.label) continue;
        group.label = std::move(label);
        changed = true;

        const auto [first, end] = groupRows(group.menu);
        if (first == end) continue;
        dataChanged(index(static_cast<int>(first)), index(static_cast<int>(end - 1)), {GroupRole});
    }
    if (changed) groupLabelsChanged();
}

void EmuShortcutModel::watchMenu(const EmuMenu *menu)
{
    if (m_watched[menu]++ > 0) return;
    connect(menu, &EmuMenu::textChanged, this, [this, menu] { refreshGroups(menu); });
}

void EmuShortcutModel::unwatchMenu(const EmuMenu *menu)
{
    const auto it = m_watched.find(menu);
    if (it == m_watched.end() || --*it > 0) return;
    m_watched.erase(it);
    disconnect(menu, &EmuMenu::textChanged, this, nullptr);
}

qsizetype EmuShortcutModel::groupIndex(const EmuMenu *menu) const
{
    for (qsizetype i = 0; i < m_groups.size(); ++i)
    {
        if (m_groups[i].menu == menu) return i;
    }
    return -1;
}

std::pair<qsizetype, qsizetype> EmuShortcutModel::groupRows(const EmuMenu *menu) const
{
    qsizetype first = 0;
    while (first < m_rows.size() && m_rows[first].group != menu) ++first;
    qsizetype end = first;
    while (end < m_rows.size() && m_rows[end].group == menu) ++end;
    return {first, end};
}

qsizetype EmuShortcutModel::rowOf(const EmuAction *action) const
{
    for (qsizetype i = 0; i < m_rows.size(); ++i)
    {
        if (m_rows[i].action == action) return i;
    }
    return -1;
}
