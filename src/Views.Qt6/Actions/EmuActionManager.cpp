/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "EmuActionManager.hpp"
#include "EmuAction.hpp"
#include "EmuMenu.hpp"
#include "EmuShortcutTracker.hpp"

#include <algorithm>
#include <utility>

#include <QDebug>
#include <QJSEngine>
#include <QSet>

namespace
{

EmuActionManager *g_instance = nullptr;

// A kebab-case segment, as on Windows: a-z, 0-9 and single inner hyphens.
bool isValidSegment(QStringView segment)
{
    if (segment.isEmpty() || segment.startsWith(u'-') || segment.endsWith(u'-') || segment.contains(u"--"))
        return false;
    return std::ranges::all_of(
        segment, [](QChar c) { return (c >= u'a' && c <= u'z') || (c >= u'0' && c <= u'9') || c == u'-'; });
}

// A dot-separated key; filters may also end in a `*` segment, or be `*` alone.
bool isValidKey(QStringView key, bool allowWildcard)
{
    if (allowWildcard && key == u"*") return true;
    const QList<QStringView> segments = key.split(u'.');
    for (qsizetype i = 0; i < segments.size(); ++i)
    {
        const bool lastWildcard = allowWildcard && i == segments.size() - 1 && segments[i] == u"*";
        if (!lastWildcard && !isValidSegment(segments[i])) return false;
    }
    return true;
}

// The key of an item's parent menu; empty for top-level items.
QStringView parentKeyOf(QStringView key)
{
    const qsizetype dot = key.lastIndexOf(u'.');
    return dot < 0 ? QStringView() : key.left(dot);
}

// Whether a valid key matches a valid filter: `*` matches everything, `a.*` anything below `a`, otherwise exactly.
bool keyMatches(QStringView key, QStringView filter)
{
    if (filter == u"*") return true;
    if (filter.endsWith(u".*"))
    {
        const QStringView prefix = filter.chopped(1); // keeps the dot
        return key.size() > prefix.size() && key.startsWith(prefix);
    }
    return key == filter;
}
} // namespace

EmuActionManager::EmuActionManager(QObject *parent) : QObject(parent)
{
    // Two managers would each track shortcuts, firing every action twice.
    if (g_instance) qFatal("EmuActionManager should not be created twice!");
    g_instance = this;

    // Registered before any declared element, so built-in keys never need to declare it.
    m_appMenu = new EmuMenu(this);
    m_appMenu->setKey(AppKey.toString());
    registerItem(m_appMenu);
}

EmuActionManager::~EmuActionManager()
{
    if (g_instance == this) g_instance = nullptr;
}

EmuActionManager *EmuActionManager::instance()
{
    return g_instance;
}

QQmlListProperty<EmuActionElement> EmuActionManager::elements()
{
    return {this, nullptr, &EmuActionManager::appendElement, &EmuActionManager::elementCount,
        &EmuActionManager::elementAt, nullptr};
}

bool EmuActionManager::isReady() const
{
    return m_ready;
}

EmuShortcutTracker *EmuActionManager::tracker() const
{
    return m_tracker;
}

int EmuActionManager::revision() const
{
    return m_revision;
}

void EmuActionManager::classBegin()
{
}

void EmuActionManager::componentComplete()
{
    // Each declared element is registered on its own, so one invalid declaration doesn't drop the rest.
    for (EmuActionElement *element : std::as_const(m_elements))
    {
        QList<EmuMenu *> items;
        element->collect(items);
        if (!canRegister(items)) continue;
        for (EmuMenu *item : std::as_const(items)) registerItem(item);
    }
    // Shortcuts work from the moment the manager reports ready.
    m_tracker = new EmuShortcutTracker(this, this);
    m_ready = true;
    readyChanged();
}

bool EmuActionManager::add(EmuActionElement *element)
{
    if (!element) return false;
    if (!m_ready)
    {
        // registered with the declared elements, after them.
        m_elements.append(element);
        return true;
    }

    QList<EmuMenu *> items;
    element->collect(items);
    if (!canRegister(items)) return false;

    if (!element->parent() && QJSEngine::objectOwnership(element) == QJSEngine::JavaScriptOwnership)
    {
        // elements created in JS would otherwise be garbage-collected while registered.
        element->setParent(this);
        QJSEngine::setObjectOwnership(element, QJSEngine::CppOwnership);
    }

    // register all declared items, one by one.
    for (EmuMenu *item : std::as_const(items))
    {
        registerItem(item);
        itemAdded(item);
    }
    ++m_revision;
    registryChanged();
    return true;
}

QStringList EmuActionManager::remove(const QString &filter)
{
    if (!isValidKey(filter, true))
    {
        qWarning() << "EmuActionManager: invalid filter" << filter;
        return {};
    }

    // Both are necessary: removed preserves the post-order traversal, seen provides fast lookup.
    QList<EmuMenu *> removed;
    QSet<const EmuMenu *> seen;

    // A removed menu takes its descendants with it, children first.
    for (EmuMenu *item : std::as_const(m_items))
    {
        // the app menu stays; descendants matched on their own are still removed.
        if (item == m_appMenu || seen.contains(item) || !keyMatches(item->key(), filter)) continue;
        const qsizetype start = removed.size();

        // recursively collect descendants
        collectSubtree(item, removed);
        for (qsizetype i = start; i < removed.size(); ++i) seen.insert(removed[i]);
    }
    if (removed.isEmpty())
    {
        // special case: you tried to remove the app menu
        if (filter == AppKey) qWarning() << "EmuActionManager: the" << AppKey << "menu can't be removed";
        return {};
    }

    m_items.removeIf([&](EmuMenu *item) { return seen.contains(item); });
    m_actions.removeIf([&](EmuAction *action) { return seen.contains(action); });
    QStringList keys;
    keys.reserve(removed.size());
    for (const EmuMenu *item : std::as_const(removed))
    {
        m_itemsByKey.remove(item->key());
        m_children.remove(item);
        keys.append(item->key());
    }

    // Parents of the removed subtrees' roots lose those children; removed parents are already gone.
    for (auto &children : m_children) children.removeIf([&](EmuMenu *item) { return seen.contains(item); });

    // Keys were already collected in post-order, so signals are naturally invoked in the right order.
    if (m_ready)
    {
        for (EmuMenu *item : std::as_const(removed)) itemRemoved(item);
        ++m_revision;
        registryChanged();
    }
    return keys;
}

EmuMenu *EmuActionManager::find(const QString &key) const
{
    return m_itemsByKey.value(key, nullptr);
}

EmuAction *EmuActionManager::findAction(const QString &key) const
{
    return qobject_cast<EmuAction *>(find(key));
}

QList<EmuMenu *> EmuActionManager::children(const QString &key) const
{
    const EmuMenu *menu = nullptr;
    if (!key.isEmpty())
    {
        menu = find(key);
        if (!menu) return {};
    }
    return m_children.value(menu);
}

EmuMenu *EmuActionManager::parentMenu(const EmuMenu *item) const
{
    if (!item) return nullptr;
    const QStringView parentKey = parentKeyOf(item->key());
    return parentKey.isEmpty() ? nullptr : m_itemsByKey.value(parentKey.toString(), nullptr);
}

QList<EmuAction *> EmuActionManager::actions() const
{
    return m_actions;
}

QStringList EmuActionManager::match(const QString &filter) const
{
    if (!isValidKey(filter, true))
    {
        qWarning() << "EmuActionManager: invalid filter" << filter;
        return {};
    }
    QStringList keys;
    for (const EmuMenu *item : std::as_const(m_items))
    {
        if (keyMatches(item->key(), filter)) keys.append(item->key());
    }
    return keys;
}

bool EmuActionManager::trigger(EmuAction *action)
{
    if (!action || !action->isEnabled()) return false;
    QQmlListProperty<EmuActionParam> params = action->params();
    if (params.count(&params) > 0)
    {
        parametersRequested(action);
        return true;
    }
    if (!action->press()) return false;
    action->release();
    return true;
}

bool EmuActionManager::invoke(const QString &key, bool up, const QVariantMap &args)
{
    EmuAction *action = findAction(key);
    if (!action) return false;
    if (up)
    {
        action->release();
        return true;
    }
    return action->press(args);
}

void EmuActionManager::appendElement(QQmlListProperty<EmuActionElement> *list, EmuActionElement *element)
{
    auto *self = static_cast<EmuActionManager *>(list->object);
    if (self->m_ready)
    {
        qWarning() << "EmuActionManager: elements can't be appended after startup; use add()";
        return;
    }
    if (element) self->m_elements.append(element);
}

qsizetype EmuActionManager::elementCount(QQmlListProperty<EmuActionElement> *list)
{
    return static_cast<EmuActionManager *>(list->object)->m_elements.size();
}

EmuActionElement *EmuActionManager::elementAt(QQmlListProperty<EmuActionElement> *list, qsizetype index)
{
    return static_cast<EmuActionManager *>(list->object)->m_elements.value(index, nullptr);
}

bool EmuActionManager::canRegister(const QList<EmuMenu *> &items) const
{
    // Keys registered earlier in the same batch, mapped to whether they are actions.
    QHash<QString, bool> pending;
    for (const EmuMenu *item : items)
    {
        const QString key = item->key();
        if (!isValidKey(key, false))
        {
            qWarning() << "EmuActionManager: invalid key" << key;
            return false;
        }
        if (m_itemsByKey.contains(key) || pending.contains(key))
        {
            if (key == AppKey)
                qWarning() << "EmuActionManager:" << AppKey << "is registered implicitly and must not be declared";
            else
                qWarning() << "EmuActionManager: key" << key << "is already registered";
            return false;
        }

        // As on Windows, action keys need at least two segments.
        const QString parentKey = parentKeyOf(key).toString();
        const bool isAction = qobject_cast<const EmuAction *>(item) != nullptr;
        if (isAction && parentKey.isEmpty())
        {
            qWarning() << "EmuActionManager: action" << key << "must be inside a menu";
            return false;
        }
        // The app menu's children are the menu bar's menus, and a menu bar can't hold actions.
        if (isAction && parentKey == AppKey)
        {
            qWarning() << "EmuActionManager: action" << key << "can't be directly under" << AppKey;
            return false;
        }

        // check that the parent menu is properly declared
        if (!parentKey.isEmpty())
        {
            bool parentIsAction = false;
            if (const EmuMenu *parent = m_itemsByKey.value(parentKey, nullptr))
            {
                parentIsAction = qobject_cast<const EmuAction *>(parent) != nullptr;
            }
            else if (pending.contains(parentKey))
            {
                parentIsAction = pending.value(parentKey);
            }
            else
            {
                qWarning() << "EmuActionManager:" << key << "is declared before its parent menu" << parentKey;
                return false;
            }
            if (parentIsAction)
            {
                qWarning() << "EmuActionManager:" << key << "is under" << parentKey << "which is an action";
                return false;
            }
        }
        pending.insert(key, isAction);
    }
    return true;
}

void EmuActionManager::registerItem(EmuMenu *item)
{
    m_items.append(item);
    m_itemsByKey.insert(item->key(), item);
    if (auto *action = qobject_cast<EmuAction *>(item)) m_actions.append(action);
    const QStringView parentKey = parentKeyOf(item->key());
    const EmuMenu *parent = parentKey.isEmpty() ? nullptr : m_itemsByKey.value(parentKey.toString());
    m_children[parent].append(item);
}

void EmuActionManager::collectSubtree(EmuMenu *item, QList<EmuMenu *> &out) const
{
    for (EmuMenu *child : m_children.value(item)) collectSubtree(child, out);
    out.append(item);
}
