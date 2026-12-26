/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "EmuMenuModel.hpp"

#include <algorithm>

#include "Models/EmuAction.hpp"
#include "Models/EmuMenu.hpp"

EmuMenuModel::EmuMenuModel(bool bar, QObject *parent) : QAbstractListModel(parent), m_bar(bar)
{
}

int EmuMenuModel::count() const
{
    return static_cast<int>(m_rows.size());
}

int EmuMenuModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant EmuMenuModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid)) return {};
    const Row &row = m_rows[index.row()];
    switch (role)
    {
    case ItemRole:
        return QVariant::fromValue(row.separator ? nullptr : row.owner);
    case KindRole:
        if (row.separator) return Separator;
        return qobject_cast<const EmuAction *>(row.owner) ? Action : Menu;
    default:
        return {};
    }
}

QHash<int, QByteArray> EmuMenuModel::roleNames() const
{
    return {{ItemRole, "item"}, {KindRole, "kind"}};
}

void EmuMenuModel::insertChild(qsizetype index, EmuMenu *child)
{
    m_children.insert(std::clamp<qsizetype>(index, 0, m_children.size()), child);
    connect(child, &EmuMenu::hiddenChanged, this, [this, child] { resizeBlock(child, rowsFor(child)); });
    connect(child, &EmuMenu::sepChanged, this, [this, child] { resizeBlock(child, rowsFor(child)); });
    resizeBlock(child, rowsFor(child));
}

void EmuMenuModel::removeChild(EmuMenu *child)
{
    if (!m_children.contains(child)) return;
    disconnect(child, nullptr, this, nullptr);
    resizeBlock(child, 0);
    m_children.removeOne(child);
}

qsizetype EmuMenuModel::childCount() const
{
    return m_children.size();
}

qsizetype EmuMenuModel::rowsFor(const EmuMenu *child) const
{
    if (child->isHidden()) return 0;
    if (m_bar) return qobject_cast<const EmuAction *>(child) ? 0 : 1;
    return child->hasSep() ? 2 : 1;
}

void EmuMenuModel::resizeBlock(EmuMenu *child, qsizetype target)
{
    // A child's rows are contiguous and always [child, separator?], so growing or shrinking happens at the block's end.
    const qsizetype childIndex = m_children.indexOf(child);
    qsizetype first = 0;
    while (first < m_rows.size() && m_children.indexOf(m_rows[first].owner) < childIndex) ++first;
    qsizetype current = 0;
    while (first + current < m_rows.size() && m_rows[first + current].owner == child) ++current;
    if (current == target) return;

    const auto firstRow = static_cast<int>(first);
    if (target > current)
    {
        beginInsertRows({}, firstRow + static_cast<int>(current), firstRow + static_cast<int>(target) - 1);
        for (qsizetype i = current; i < target; ++i) m_rows.insert(first + i, Row{child, i == 1});
        endInsertRows();
    }
    else
    {
        beginRemoveRows({}, firstRow + static_cast<int>(target), firstRow + static_cast<int>(current) - 1);
        m_rows.remove(first + target, current - target);
        endRemoveRows();
    }
    countChanged();
}
