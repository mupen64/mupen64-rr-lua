/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <functional>
#include <optional>

#include <QList>
#include <QObject>
#include <QJSValue>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QQmlComponent>
#include <QQmlListProperty>
#include <qqmlintegration.h>

#include "EmuMenu.hpp"
#include "EmuShortcut.hpp"

/**
 * @brief A parameter of an action.
 */
class EmuActionParam : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    /** @brief The key for this parameter. */
    Q_PROPERTY(QString key READ key WRITE setKey NOTIFY keyChanged REQUIRED)
    /** @brief The display text for this parameter. */
    Q_PROPERTY(QString text READ text WRITE setText NOTIFY textChanged)
    /** @brief A callable converting a string to a typed input value. */
    Q_PROPERTY(QJSValue converter READ converter WRITE setConverter NOTIFY converterChanged)
    /** @brief The default (string) to use when prompting for this parameter. */
    Q_PROPERTY(QString defaultValue READ defaultValue WRITE setDefaultValue NOTIFY defaultValueChanged)
    /** @brief The hints to show when prompting for this parameter. */
    Q_PROPERTY(QJSValue hints READ hints WRITE setHints NOTIFY hintsChanged)
  public:
    QString key() const;
    void setKey(const QString &key);

    QString text() const;
    void setText(const QString &text);

    QJSValue converter() const;
    void setConverter(const QJSValue &converter);

    QString defaultValue() const;
    void setDefaultValue(const QString &defaultValue);

    QJSValue hints() const;
    void setHints(const QJSValue &hints);

    /**
     * @brief Checks hints for a given input.
     * @return A list of hints, or the empty list if no hints are available.
     */
    Q_INVOKABLE QStringList hintsFor(QStringView input) const;
    /**
     * @brief Converts the input value to its typed counterpart.
     * @return The converted value, or the input string if no converter is available.
     */
    Q_INVOKABLE QVariant convert(QStringView input) const;

    /** @brief Sets the validator function from C++. */
    void setValidatorFunction(std::function<QVariant(QStringView)> fn);
    /** @brief Sets the hints function from C++. */
    void setHintsFunction(std::function<QStringList(QStringView)> fn);

  signals:
    void keyChanged();
    void textChanged();
    void converterChanged();
    void defaultValueChanged();
    void hintsChanged();

  private:
    QString m_key;
    QString m_text;
    QString m_defaultValue;

    // the values last set from QML; undefined when set from C++
    QJSValue m_converterValue;
    QJSValue m_hintsValue;

    // Actual functions used for conversion.
    std::function<QVariant(QStringView)> m_converter;
    std::function<QStringList(QStringView)> m_hints;
};

/**
 * @brief An action.
 */
class EmuAction : public EmuMenu
{
    Q_OBJECT
    QML_ELEMENT

    /** @brief Whether this action shows in the menu or not. */
    Q_PROPERTY(bool hidden READ isHidden WRITE setHidden NOTIFY hiddenChanged)
    /** @brief Whether this action is enabled. */
    Q_PROPERTY(bool enabled READ isEnabled WRITE setEnabled NOTIFY enabledChanged)
    /** @brief Whether the action is active. */
    Q_PROPERTY(bool active READ isActive WRITE setActive NOTIFY activeChanged)
    /** @brief The action's type, determining how its press/release handlers are invoked. */
    Q_PROPERTY(Type type READ getType WRITE setType NOTIFY typeChanged)
    /** @brief The parameters this action takes. */
    Q_PROPERTY(QQmlListProperty<EmuActionParam> params READ params CONSTANT)
    /** @brief The current shortcuts that trigger this action. */
    Q_PROPERTY(QQmlListProperty<EmuShortcut> shortcuts READ shortcuts NOTIFY shortcutsChanged)
    /** @brief The default shortcuts that trigger this action. */
    Q_PROPERTY(QQmlListProperty<EmuShortcut> defaultShortcuts READ defaultShortcuts CONSTANT)
    /** @brief Whether the currently active shortcuts *are* the defaults. */
    Q_PROPERTY(bool shortcutDefaulted READ isShortcutDefaulted NOTIFY shortcutDefaultedChanged)
  public:
    enum Type
    {
        Press,
        Hold,
        Toggle,
    };
    Q_ENUM(Type)

    bool isHidden() const;
    void setHidden(bool hidden);

    bool isEnabled() const;
    void setEnabled(bool enabled);

    bool isActive() const;
    void setActive(bool active);

    Type getType() const;
    void setType(Type type);

    QQmlListProperty<EmuActionParam> params();

    QQmlListProperty<EmuShortcut> shortcuts();

    QQmlListProperty<EmuShortcut> defaultShortcuts();

    bool isShortcutDefaulted() const;
    void setShortcutDefaulted();

    /** @brief Resets shortcuts to their defaults. */
    Q_INVOKABLE void resetShortcuts();

  signals:
    void pressed(const QVariantMap &args);
    void released();

    void hiddenChanged();
    void enabledChanged();
    void activeChanged();
    void typeChanged();
    void shortcutsChanged();
    void shortcutDefaultedChanged();

  private:
    // QQmlListProperty functions for `shortcuts`
    static void appendShortcut(QQmlListProperty<EmuShortcut> *list, EmuShortcut *shortcut);
    static qsizetype shortcutCount(QQmlListProperty<EmuShortcut> *list);
    static EmuShortcut *shortcutAt(QQmlListProperty<EmuShortcut> *list, qsizetype index);
    static void clearShortcuts(QQmlListProperty<EmuShortcut> *list);
    static void replaceShortcut(QQmlListProperty<EmuShortcut> *list, qsizetype index, EmuShortcut *shortcut);
    static void removeLastShortcut(QQmlListProperty<EmuShortcut> *list);

    bool m_hidden{false};
    bool m_enabled{true};
    bool m_active{false};
    Type m_type{Press};
    QList<EmuActionParam *> m_params;
    QList<EmuShortcut*> m_shortcuts;
    QList<EmuShortcut*> m_defaultShortcuts;

    // internal, counts the number of sources currently "pressing" for this action
    uint32_t m_pressCount{0};
};

/**
 * @brief Instantiates a delegate once per model index, in place of itself.
 */
class EmuActionRepeater : public EmuActionElement
{
    Q_OBJECT
    QML_ELEMENT

    /** @brief The number of delegate instances. */
    Q_PROPERTY(int model READ model WRITE setModel NOTIFY modelChanged)
    /** @brief The element to instantiate; receives a required `index` property. */
    Q_PROPERTY(QQmlComponent *delegate READ delegate WRITE setDelegate NOTIFY delegateChanged REQUIRED)

  public:
    using EmuActionElement::EmuActionElement;

    int model() const;
    void setModel(int model);

    QQmlComponent *delegate() const;
    void setDelegate(QQmlComponent *delegate);

    void collect(QList<EmuMenu *> &out) override;

  signals:
    void modelChanged();
    void delegateChanged();

  private:
    int m_model{0};
    QQmlComponent *m_delegate{nullptr};
    // owned by this repeater, recreated when the model or delegate changes
    QList<EmuActionElement *> m_instances;
};
