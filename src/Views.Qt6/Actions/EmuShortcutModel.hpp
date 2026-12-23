/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <utility>

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantMap>
#include <qqmlintegration.h>

class EmuAction;
class EmuActionManager;
class EmuMenu;

/**
 * @brief Every registered action with its shortcut, grouped by parent menu, kept up to date incrementally by the
 * manager; it watches its own actions and menus for changes.
 * @note Hidden actions are included. Each group's rows are contiguous, so views can section on GroupRole.
 */
class EmuShortcutModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by EmuActionManager.")

    /** @brief The number of rows. */
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    /** @brief Each group's label, by GroupKeyRole. */
    Q_PROPERTY(QVariantMap groupLabels READ groupLabels NOTIFY groupLabelsChanged)

  public:
    enum Role
    {
        /** @brief The row's EmuAction. */
        ItemRole = Qt::UserRole,
        /** @brief The action's key. */
        KeyRole,
        /** @brief The action's display text. */
        TextRole,
        /** @brief The parent menus' display texts, joined with " > ". */
        GroupRole,
        /** @brief The parent menu's key; unique and stable, unlike GroupRole. */
        GroupKeyRole,
        /** @brief The first shortcut's display text; empty if it has none. */
        ShortcutTextRole,
        /** @brief Whether the action's shortcuts are its defaults. */
        DefaultedRole,
    };
    Q_ENUM(Role)

    /**
     * @brief Creates an empty model; the manager fills it.
     * @param manager Owns the model, and resolves the parent menus of inserted actions.
     */
    explicit EmuShortcutModel(EmuActionManager *manager);

    int count() const;
    QVariantMap groupLabels() const;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

  signals:
    void countChanged();
    void groupLabelsChanged();

  private:
    friend class EmuActionManager;

    /** @brief Adds an action at the end of its group, creating the group at the end if it's new. */
    void insertAction(EmuAction *action);
    /** @brief Removes an action's row, and its group if now empty; does nothing if it isn't listed. */
    void removeAction(EmuAction *action);

    // A listed action, and the parent menu whose group it is in.
    struct Row
    {
        EmuAction *action;
        const EmuMenu *group;
    };

    // The actions under one parent menu.
    struct Group
    {
        const EmuMenu *menu;
        // the menu and its ancestors, outermost first; kept since the manager forgets removed items' parents
        QList<const EmuMenu *> chain;
        QString label;
    };

    /** @brief Signals a change to an action's row. */
    void refreshAction(EmuAction *action);
    /** @brief Recomputes the labels of groups whose chain includes a menu, signalling their rows. */
    void refreshGroups(const EmuMenu *menu);

    /** @brief Watches a menu's text for one more group, connecting on the first. */
    void watchMenu(const EmuMenu *menu);
    /** @brief Watches a menu's text for one fewer group, disconnecting on the last. */
    void unwatchMenu(const EmuMenu *menu);

    /** @brief The index of a group in m_groups, or -1. */
    qsizetype groupIndex(const EmuMenu *menu) const;
    /** @brief The rows of a group as [first, end); empty at the end of the list if it has none. */
    std::pair<qsizetype, qsizetype> groupRows(const EmuMenu *menu) const;
    /** @brief The row of an action, or -1. */
    qsizetype rowOf(const EmuAction *action) const;

    const EmuActionManager *m_manager;
    // all listed actions in display order; each group's rows are contiguous
    QList<Row> m_rows;
    // groups in display order
    QList<Group> m_groups;
    // the number of groups whose chain includes each menu
    QHash<const EmuMenu *, qsizetype> m_watched;
};
