/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <functional>

#include <QJSValue>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVariant>
#include <qqmlintegration.h>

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
    using QObject::QObject;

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
     * @return The converted value, invalid if the converter rejects the input (returns undefined or throws), or the
     * input string if no converter is available.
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
