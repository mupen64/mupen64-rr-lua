/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Models/EmuActionManager.hpp"
#include "Models/EmuAction.hpp"
#include "Models/EmuMenu.hpp"
#include "Models/EmuShortcut.hpp"
#include "EmuShortcutModel.hpp"
#include "EmuShortcutTracker.hpp"
#include "Logging.hpp"

#include <algorithm>
#include <utility>

#include <QDebug>
#include <QJSEngine>
#include <QQmlEngine>
#include <QSet>
#include <QSettings>

namespace
{

EmuActionManager *g_instance = nullptr;

// Whether any shortcut in `a` conflicts with any in `b`.
bool anyConflict(QQmlListProperty<EmuShortcut> a, QQmlListProperty<EmuShortcut> b)
{
    for (qsizetype i = 0; i < a.count(&a); ++i)
    {
        for (qsizetype j = 0; j < b.count(&b); ++j)
        {
            if (a.at(&a, i)->conflictsWith(*b.at(&b, j))) return true;
        }
    }
    return false;
}

// Applies an action's saved shortcuts, or its defaults if none are saved.
void loadShortcuts(EmuAction *action)
{
    QSettings settings;
    settings.beginGroup(EmuActionManager::ShortcutsGroup);
    const QString key = action->key();
    if (!settings.contains(key + u"/size"))
    {
        action->resetShortcuts();
        return;
    }

    QQmlListProperty<EmuShortcut> list = action->shortcuts();
    list.clear(&list);
    const int count = settings.beginReadArray(key);
    for (int i = 0; i < count; ++i)
    {
        settings.setArrayIndex(i);
        auto *shortcut = new EmuShortcut(action);
        shortcut->setCombo(settings.value("combo").toString());
        if (settings.contains("contexts")) shortcut->setContexts(settings.value("contexts").toStringList());
        list.append(&list, shortcut);
    }
    settings.endArray();
}

// Saves an action's shortcuts, or forgets them if they're the defaults.
void saveShortcuts(EmuAction *action)
{
    QSettings settings;
    settings.beginGroup(EmuActionManager::ShortcutsGroup);
    const QString key = action->key();
    settings.remove(key);
    if (action->isShortcutDefaulted()) return;

    QQmlListProperty<EmuShortcut> list = action->shortcuts();
    const auto count = static_cast<int>(list.count(&list));
    const QList<QString> defaultContexts = EmuShortcut().contexts();
    // An empty array still records that the user cleared the defaults.
    settings.beginWriteArray(key, count);
    for (int i = 0; i < count; ++i)
    {
        settings.setArrayIndex(i);
        const EmuShortcut *shortcut = list.at(&list, i);
        settings.setValue("combo", shortcut->combo());
        if (shortcut->contexts() != defaultContexts) settings.setValue("contexts", shortcut->contexts());
    }
    settings.endArray();
}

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
    return true;
}

QStringList EmuActionManager::remove(const QString &filter)
{
    if (!isValidKey(filter, true))
    {
        qCWarning(Logging::lcView) << "EmuActionManager: invalid filter" << filter;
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
        if (filter == AppKey)
            qCWarning(Logging::lcView) << "EmuActionManager: the" << AppKey << "menu can't be removed";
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
    // Models update while the removed items are still alive, children first.
    for (EmuMenu *item : std::as_const(removed)) notifyModelsRemoved(item);
    // Release latches on removed actions, so whatever they hold down doesn't stay on.
    for (EmuMenu *item : std::as_const(removed))
    {
        auto *action = qobject_cast<EmuAction *>(item);
        if (!action) continue;
        // Saved shortcuts are kept, so a script's bindings return when it registers its actions again.
        disconnect(action, &EmuAction::shortcutsChanged, this, nullptr);
        if (m_latched.remove(action)) action->release();
    }

    if (m_ready)
    {
        for (EmuMenu *item : std::as_const(removed)) itemRemoved(item);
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
        qCWarning(Logging::lcView) << "EmuActionManager: invalid filter" << filter;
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
    if (!action) return false;
    // Releasing is allowed even if the action was disabled since, so it can't get stuck.
    if (m_latched.remove(action))
    {
        action->release();
        return true;
    }
    if (!action->isEnabled()) return false;
    QQmlListProperty<EmuActionParam> params = action->params();
    if (params.count(&params) > 0)
    {
        parametersRequested(action);
        return true;
    }
    if (!action->press()) return false;
    // As on Windows, where menus press and a repeated press releases: Hold actions stay down until triggered again.
    if (action->getType() == EmuAction::Hold)
        m_latched.insert(action);
    else
        action->release();
    return true;
}

bool EmuActionManager::takeLatch(EmuAction *action)
{
    return m_latched.remove(action);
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
        qCWarning(Logging::lcView) << "EmuActionManager: elements can't be appended after startup; use add()";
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
            qCWarning(Logging::lcView) << "EmuActionManager: invalid key" << key;
            return false;
        }
        if (m_itemsByKey.contains(key) || pending.contains(key))
        {
            if (key == AppKey)
                qCWarning(Logging::lcView)
                    << "EmuActionManager:" << AppKey << "is registered implicitly and must not be declared";
            else
                qCWarning(Logging::lcView) << "EmuActionManager: key" << key << "is already registered";
            return false;
        }

        // As on Windows, action keys need at least two segments.
        const QString parentKey = parentKeyOf(key).toString();
        const bool isAction = qobject_cast<const EmuAction *>(item) != nullptr;
        if (isAction && parentKey.isEmpty())
        {
            qCWarning(Logging::lcView) << "EmuActionManager: action" << key << "must be inside a menu";
            return false;
        }
        // The app menu's children are the menu bar's menus, and a menu bar can't hold actions.
        if (isAction && parentKey == AppKey)
        {
            qCWarning(Logging::lcView) << "EmuActionManager: action" << key << "can't be directly under" << AppKey;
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
                qCWarning(Logging::lcView)
                    << "EmuActionManager:" << key << "is declared before its parent menu" << parentKey;
                return false;
            }
            if (parentIsAction)
            {
                qCWarning(Logging::lcView)
                    << "EmuActionManager:" << key << "is under" << parentKey << "which is an action";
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
    if (auto *action = qobject_cast<EmuAction *>(item))
    {
        for (EmuAction *other : std::as_const(m_actions))
        {
            if (anyConflict(action->defaultShortcuts(), other->defaultShortcuts()))
                qCWarning(Logging::lcView)
                    << "EmuActionManager: default shortcuts of" << action->key() << "conflict with" << other->key();
        }
        m_actions.append(action);
        loadShortcuts(action);
        // Connected after loading, so applying saved shortcuts doesn't write them back.
        connect(action, &EmuAction::shortcutsChanged, this, [this, action] { saveShortcuts(action); });
    }
    const QStringView parentKey = parentKeyOf(item->key());
    const EmuMenu *parent = parentKey.isEmpty() ? nullptr : m_itemsByKey.value(parentKey.toString());
    m_children[parent].append(item);
    notifyModelsAdded(item);
}

void EmuActionManager::collectSubtree(EmuMenu *item, QList<EmuMenu *> &out) const
{
    for (EmuMenu *child : m_children.value(item)) collectSubtree(child, out);
    out.append(item);
}

EmuMenuModel *EmuActionManager::menuModel(const QString &key)
{
    const EmuMenu *menu = nullptr;
    if (!key.isEmpty())
    {
        menu = find(key);
        if (!menu || qobject_cast<const EmuAction *>(menu))
        {
            qCWarning(Logging::lcView) << "EmuActionManager: no menu" << key << "to model";
            return nullptr;
        }
    }
    if (EmuMenuModel *model = m_models.value(menu, nullptr)) return model;

    auto *model = new EmuMenuModel(false, this);
    QQmlEngine::setObjectOwnership(model, QQmlEngine::CppOwnership);
    for (EmuMenu *child : m_children.value(menu)) model->insertChild(model->childCount(), child);
    m_models.insert(menu, model);
    return model;
}

EmuMenuModel *EmuActionManager::menuBarModel(const QString &rootKey)
{
    const EmuMenu *root = find(rootKey);
    if (!root || qobject_cast<const EmuAction *>(root))
    {
        qCWarning(Logging::lcView) << "EmuActionManager: no menu" << rootKey << "to model as a menu bar";
        return nullptr;
    }
    if (EmuMenuModel *model = m_barModels.value(root, nullptr)) return model;

    auto *model = new EmuMenuModel(true, this);
    QQmlEngine::setObjectOwnership(model, QQmlEngine::CppOwnership);
    for (EmuMenu *child : m_children.value(root)) model->insertChild(model->childCount(), child);
    if (root == m_appMenu)
    {
        for (EmuMenu *topLevel : m_children.value(nullptr))
        {
            if (topLevel != m_appMenu) model->insertChild(model->childCount(), topLevel);
        }
    }
    m_barModels.insert(root, model);
    return model;
}

EmuShortcutModel *EmuActionManager::shortcutModel()
{
    if (m_shortcutModel) return m_shortcutModel;
    m_shortcutModel = new EmuShortcutModel(this);
    QQmlEngine::setObjectOwnership(m_shortcutModel, QQmlEngine::CppOwnership);
    // In registration order, so groups appear in the order of their first action, as on Windows.
    for (EmuAction *action : std::as_const(m_actions)) m_shortcutModel->insertAction(action);
    return m_shortcutModel;
}

bool EmuActionManager::setShortcut(EmuAction *action, const QString &combo)
{
    if (!action || findAction(action->key()) != action) return false;
    QQmlListProperty<EmuShortcut> list = action->shortcuts();
    const qsizetype count = list.count(&list);

    if (combo.trimmed().isEmpty())
    {
        if (count == 0) return true;
        // The list can only drop its last entry, so the rest shift down first.
        for (qsizetype i = 0; i + 1 < count; ++i) list.replace(&list, i, list.at(&list, i + 1));
        list.removeLast(&list);
        return true;
    }

    EmuShortcut parsed;
    parsed.setCombo(combo);
    if (!parsed.isSet()) return false;

    if (count > 0)
    {
        // Edited in place, keeping its contexts.
        list.at(&list, 0)->setTrigger(parsed.trigger(), parsed.modifiers());
        return true;
    }
    auto *shortcut = new EmuShortcut(action);
    shortcut->setTrigger(parsed.trigger(), parsed.modifiers());
    list.append(&list, shortcut);
    return true;
}

QStringList EmuActionManager::conflicts(EmuAction *action, const QString &combo) const
{
    if (!action) return {};
    EmuShortcut probe;
    probe.setCombo(combo);
    if (!probe.isSet()) return {};
    // The edited shortcut keeps its contexts, so conflicts are checked in those.
    QQmlListProperty<EmuShortcut> own = action->shortcuts();
    if (own.count(&own) > 0) probe.setContexts(own.at(&own, 0)->contexts());

    QStringList keys;
    for (EmuAction *other : m_actions)
    {
        if (other == action) continue;
        QQmlListProperty<EmuShortcut> list = other->shortcuts();
        for (qsizetype i = 0; i < list.count(&list); ++i)
        {
            if (!probe.conflictsWith(*list.at(&list, i))) continue;
            keys.append(other->key());
            break;
        }
    }
    return keys;
}

QStringList EmuActionManager::defaultConflicts(EmuAction *action) const
{
    if (!action) return {};
    QStringList keys;
    for (EmuAction *other : m_actions)
    {
        if (other != action && anyConflict(action->defaultShortcuts(), other->shortcuts())) keys.append(other->key());
    }
    return keys;
}

void EmuActionManager::notifyModelsAdded(EmuMenu *item)
{
    auto *action = qobject_cast<EmuAction *>(item);
    if (action && m_shortcutModel) m_shortcutModel->insertAction(action);
    const EmuMenu *parent = parentMenu(item);
    if (EmuMenuModel *model = m_models.value(parent, nullptr)) model->insertChild(model->childCount(), item);
    if (EmuMenuModel *bar = m_barModels.value(parent, nullptr))
    {
        // The app bar lists the app menu's children before the other top-level menus.
        const qsizetype index = parent == m_appMenu ? m_children.value(parent).size() - 1 : bar->childCount();
        bar->insertChild(index, item);
    }
    if (!parent && item != m_appMenu)
    {
        if (EmuMenuModel *appBar = m_barModels.value(m_appMenu, nullptr))
            appBar->insertChild(appBar->childCount(), item);
    }
}

void EmuActionManager::notifyModelsRemoved(EmuMenu *item)
{
    auto *action = qobject_cast<EmuAction *>(item);
    if (action && m_shortcutModel) m_shortcutModel->removeAction(action);
    for (EmuMenuModel *model : std::as_const(m_models)) model->removeChild(item);
    for (EmuMenuModel *model : std::as_const(m_barModels)) model->removeChild(item);
    // Views of the item's own contents are torn down along with its row, so the models can go after this event.
    if (EmuMenuModel *model = m_models.take(item)) model->deleteLater();
    if (EmuMenuModel *model = m_barModels.take(item)) model->deleteLater();
}
