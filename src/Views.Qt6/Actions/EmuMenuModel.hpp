/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QVariant>
#include <qqmlintegration.h>

class EmuMenu;

/**
 * @brief The displayed contents of one menu, or of a menu bar, kept up to date incrementally by the manager.
 * @note Rows map one-to-one onto menu positions: hidden children have no rows, and a child with `sep` is followed by
 * a separator row. Bar models have no separator rows and leave out actions.
 */
class EmuMenuModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by EmuActionManager.")

    /** @brief The number of rows. */
    Q_PROPERTY(int count READ count NOTIFY countChanged)

  public:
    enum Kind
    {
        Menu,
        Action,
        Separator,
    };
    Q_ENUM(Kind)

    enum Role
    {
        /** @brief The row's EmuMenu or EmuAction; null for separators. */
        ItemRole = Qt::UserRole,
        /** @brief The row's Kind. */
        KindRole,
    };

    /**
     * @brief Creates an empty model; the manager fills it.
     * @param bar Whether this models a menu bar rather than a menu.
     * @param parent The parent object.
     */
    explicit EmuMenuModel(bool bar, QObject *parent = nullptr);

    int count() const;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

  signals:
    void countChanged();

  private:
    friend class EmuActionManager;

    // A displayed row: a child, or the separator after it.
    struct Row
    {
        EmuMenu *owner;
        bool separator;
    };

    /** @brief Adds a child at a position among the children, inserting its rows. */
    void insertChild(qsizetype index, EmuMenu *child);
    /** @brief Removes a child and its rows; does nothing if it isn't one. */
    void removeChild(EmuMenu *child);
    qsizetype childCount() const;

    /** @brief The number of rows a child should currently have. */
    qsizetype rowsFor(const EmuMenu *child) const;
    /** @brief Adds or removes rows at the end of a child's block until it has `target` rows. */
    void resizeBlock(EmuMenu *child, qsizetype target);

    bool m_bar;
    // all children in display order, including hidden ones
    QList<EmuMenu *> m_children;
    QList<Row> m_rows;
};
