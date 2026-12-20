/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <optional>

#include <QList>
#include <QObject>
#include <QString>
#include <qqmlintegration.h>

class EmuMenu;

/**
 * @brief An object that can be declared in the action manager.
 */
class EmuActionElement : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("EmuActionElement is abstract.")

  public:
    using QObject::QObject;

    /** @brief Appends the menu items this element expands to, in declaration order. */
    virtual void collect(QList<EmuMenu *> &out) = 0;
};

/**
 * @brief An item in the menu.
 */
class EmuMenu : public EmuActionElement
{
    Q_OBJECT
    QML_ELEMENT

    /**
     * @brief The action key; also the default translation key. Declare in QML with QT_TRID_NOOP().
     * @note Keys should never be changed after declaration.
     * @note `mupen64.*` marks keys that belong to Mupen. Lua scripts should use their own prefixes.
     */
    Q_PROPERTY(QString key READ key WRITE setKey NOTIFY keyChanged REQUIRED)
    /** @brief The display text; if unset, the translation of `key`, or its last segment if there is none. */
    Q_PROPERTY(QString text READ text WRITE setText RESET resetText NOTIFY textChanged)
    /** @brief In the main menu, whether this item is followed by a separator. */
    Q_PROPERTY(bool sep READ hasSep WRITE setSep NOTIFY sepChanged)

  public:
    using EmuActionElement::EmuActionElement;

    QString key() const;
    void setKey(const QString &key);

    QString text() const;
    void setText(const QString &text);
    void resetText();

    bool hasSep() const;
    void setSep(bool sep);

    void collect(QList<EmuMenu *> &out) override;

  signals:
    void keyChanged();
    void textChanged();
    void sepChanged();

  private:
    QString m_key;
    std::optional<QString> m_text{std::nullopt};
    bool m_sep{false};
};
