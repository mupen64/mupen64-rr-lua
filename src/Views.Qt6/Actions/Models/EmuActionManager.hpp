/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QQmlListProperty>
#include <QQmlParserStatus>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVariantMap>
#include <qqmlintegration.h>

#include "Models/EmuAction.hpp"
#include "Models/EmuMenu.hpp"
#include "EmuMenuModel.hpp"
#include "EmuShortcutModel.hpp"

class EmuShortcutTracker;

/**
 * @brief Registry of all menus and actions.
 * 
 * Implemented as a non-singleton, but will throw a tantrum if instantiated more than once.
 */
class EmuActionManager : public QObject, public QQmlParserStatus // NOLINT(misc-multiple-inheritance)
{
    Q_OBJECT
    QML_ELEMENT
    Q_INTERFACES(QQmlParserStatus)
    // marks `elements` as default in QML
    Q_CLASSINFO("DefaultProperty", "elements")

    /** @brief The elements declared in QML, in declaration order. */
    Q_PROPERTY(QQmlListProperty<EmuActionElement> elements READ elements CONSTANT)
    /** @brief Whether the declared elements have been registered. */
    Q_PROPERTY(bool ready READ isReady NOTIFY readyChanged)

  public:
    /**
     * @brief The key of the implicit menu holding all built-in items.
     *
     * It is registered first, never removed, and never displayed; its children are the menu bar's menus.
     */
    //% "Mupen64"
    static constexpr QStringView AppKey = u"" QT_TRID_NOOP("mupen64");
    /** @brief The settings group holding shortcuts that differ from their defaults, by action key. */
    static constexpr QStringView ShortcutsGroup = u"shortcuts";

    explicit EmuActionManager(QObject *parent = nullptr);
    ~EmuActionManager() override;

    /** @brief The declared instance, or null if none exists. */
    static EmuActionManager *instance();

    QQmlListProperty<EmuActionElement> elements();
    bool isReady() const;

    /** @brief The shortcut tracker; null until the component completes. */
    EmuShortcutTracker *tracker() const;

    void classBegin() override;
    void componentComplete() override;

    /** @brief Registers an element after startup; returns false if any item it expands to is invalid. */
    Q_INVOKABLE bool add(EmuActionElement *element);
    /** @brief Unregisters the items matching a filter; returns their keys. */
    Q_INVOKABLE QStringList remove(const QString &filter);

    /** @brief Finds a menu or action by key. */
    Q_INVOKABLE EmuMenu *find(const QString &key) const;
    /** @brief Finds an action by key. */
    Q_INVOKABLE EmuAction *findAction(const QString &key) const;
    /** @brief The direct children of a menu, in registration order; an empty key gives the top level. */
    Q_INVOKABLE QList<EmuMenu *> children(const QString &key) const;
    /** @brief The parent menu of an item, or null at the top level. */
    Q_INVOKABLE EmuMenu *parentMenu(const EmuMenu *item) const;
    /** @brief All registered actions, in registration order. */
    Q_INVOKABLE QList<EmuAction *> actions() const;
    /** @brief The keys of items matching a filter such as `mupen64.file.*`. */
    Q_INVOKABLE QStringList match(const QString &filter) const;

    /** @brief Presses or releases an action by key. */
    Q_INVOKABLE bool invoke(const QString &key, bool up = false, const QVariantMap &args = {});
    /**
     * @brief Activates an action as a menu or the command palette would: requests its parameters if it has any, latches
     * a Hold action (pressing it, or releasing it if it was latched), otherwise presses and releases it.
     * @return False if the action is disabled or refuses the press.
     */
    Q_INVOKABLE bool trigger(EmuAction *action);
    /** @brief Hands a Hold action latched by trigger() to the caller, who then releases it; false if not latched. */
    bool takeLatch(EmuAction *action);

    /**
     * @brief The displayed contents of a menu, updated incrementally; an empty key gives the top level.
     * @return Null if the key isn't a registered menu. The model is owned by the manager and lives as long as the menu.
     */
    Q_INVOKABLE EmuMenuModel *menuModel(const QString &key);
    /**
     * @brief The menus for a menu bar showing the children of `rootKey`; for the app menu, other top-level menus
     * follow them.
     * @return Null if the key isn't a registered menu. The model is owned by the manager and lives as long as the menu.
     */
    Q_INVOKABLE EmuMenuModel *menuBarModel(const QString &rootKey = AppKey.toString());
    /** @brief All actions with their shortcuts, for the hotkeys page. The model is owned by the manager. */
    Q_INVOKABLE EmuShortcutModel *shortcutModel();

    /**
     * @brief Sets the combo of an action's first shortcut, keeping its contexts; an empty combo removes it.
     * @return False if the action isn't registered or the combo is invalid.
     */
    Q_INVOKABLE bool setShortcut(EmuAction *action, const QString &combo);
    /** @brief The keys of other actions whose shortcuts conflict with `combo` as the action's first shortcut. */
    Q_INVOKABLE QStringList conflicts(EmuAction *action, const QString &combo) const;
    /** @brief The keys of other actions whose shortcuts conflict with the action's default shortcuts. */
    Q_INVOKABLE QStringList defaultConflicts(EmuAction *action) const;

  signals:
    void readyChanged();
    void itemAdded(EmuMenu *item);
    void itemRemoved(EmuMenu *item);
    /** @brief An action with parameters was triggered; the UI should prompt for them and invoke it. */
    void parametersRequested(EmuAction *action);

  private:
    // QQmlListProperty functions for `elements`; append-only until componentComplete()
    static void appendElement(QQmlListProperty<EmuActionElement> *list, EmuActionElement *element);
    static qsizetype elementCount(QQmlListProperty<EmuActionElement> *list);
    static EmuActionElement *elementAt(QQmlListProperty<EmuActionElement> *list, qsizetype index);

    /**
     * @brief Whether items can be registered in order: valid, unused keys whose parent menus exist first.
     * @note Actions can't be top-level, matching the Windows two-segment minimum.
     */
    bool canRegister(const QList<EmuMenu *> &items) const;
    /** @brief Inserts one item that passed canRegister(). */
    void registerItem(EmuMenu *item);
    /** @brief Appends an item and all its descendants, children before parents (post-order). */
    void collectSubtree(EmuMenu *item, QList<EmuMenu *> &out) const;
    /** @brief Inserts a newly registered item into the existing models that show it. */
    void notifyModelsAdded(EmuMenu *item);
    /** @brief Removes an unregistered item from all models, and drops its own models. */
    void notifyModelsRemoved(EmuMenu *item);

    QList<EmuActionElement *> m_elements;
    // all registered items, in registration order
    QList<EmuMenu *> m_items;
    QHash<QString, EmuMenu *> m_itemsByKey;
    // the actions among m_items, so the shortcut tracker can scan them without filtering
    QList<EmuAction *> m_actions;
    // each menu's direct children in registration order; top-level items are under nullptr
    QHash<const EmuMenu *, QList<EmuMenu *>> m_children;
    bool m_ready{false};
    // the implicit menu at AppKey
    EmuMenu *m_appMenu;
    // created once the declared items are registered
    EmuShortcutTracker *m_tracker{nullptr};
    // Hold actions pressed by trigger() and not yet released by it
    QSet<EmuAction *> m_latched;
    // created on request, keyed by menu (null for the top level)
    QHash<const EmuMenu *, EmuMenuModel *> m_models;
    QHash<const EmuMenu *, EmuMenuModel *> m_barModels;
    // created on request
    EmuShortcutModel *m_shortcutModel{nullptr};
};
