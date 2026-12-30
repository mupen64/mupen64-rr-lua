/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Models/EmuActionParam.hpp"
#include "Logging.hpp"

#include <functional>
#include <utility>

#include <QDebug>

namespace
{
// Calls a JS function with a single string argument; logs and returns undefined if it throws.
QJSValue callWithInput(const QJSValue &fn, QStringView input, const char *what)
{
    QJSValue result = fn.call({QJSValue(input.toString())});
    if (result.isError())
    {
        qCWarning(Logging::lcView).noquote() << "EmuActionParam:" << what << "threw:" << result.toString();
        return {};
    }
    return result;
}

// Whether a QML value can be used as a parameter function; warns if it isn't callable or unset.
bool isUsableFunction(const QJSValue &value, const char *what)
{
    if (value.isCallable()) return true;
    if (!value.isUndefined() && !value.isNull())
        qCWarning(Logging::lcView) << "EmuActionParam:" << what << "is not a function";
    return false;
}
} // namespace

QString EmuActionParam::key() const
{
    return m_key;
}

void EmuActionParam::setKey(const QString &key)
{
    if (m_key == key) return;
    m_key = key;
    keyChanged();
}

QString EmuActionParam::text() const
{
    return m_text;
}

void EmuActionParam::setText(const QString &text)
{
    if (m_text == text) return;
    m_text = text;
    textChanged();
}

QJSValue EmuActionParam::converter() const
{
    return m_converterValue;
}

void EmuActionParam::setConverter(const QJSValue &converter)
{
    if (m_converterValue.strictlyEquals(converter)) return;
    m_converterValue = converter;
    m_converter = nullptr;
    if (isUsableFunction(converter, "converter"))
    {
        m_converter = [converter](
                          QStringView input) { return callWithInput(converter, input, "converter").toVariant(); };
    }
    converterChanged();
}

QString EmuActionParam::defaultValue() const
{
    return m_defaultValue;
}

void EmuActionParam::setDefaultValue(const QString &defaultValue)
{
    if (m_defaultValue == defaultValue) return;
    m_defaultValue = defaultValue;
    defaultValueChanged();
}

QJSValue EmuActionParam::hints() const
{
    return m_hintsValue;
}

void EmuActionParam::setHints(const QJSValue &hints)
{
    if (m_hintsValue.strictlyEquals(hints)) return;
    m_hintsValue = hints;
    m_hints = nullptr;
    if (isUsableFunction(hints, "hints"))
    {
        m_hints = [hints](
                      QStringView input) { return callWithInput(hints, input, "hints").toVariant().toStringList(); };
    }
    hintsChanged();
}

QStringList EmuActionParam::hintsFor(QStringView input) const
{
    return m_hints ? m_hints(input) : QStringList{};
}

QVariant EmuActionParam::convert(QStringView input) const
{
    return m_converter ? m_converter(input) : QVariant(input.toString());
}

void EmuActionParam::setValidatorFunction(std::function<QVariant(QStringView)> fn)
{
    m_converterValue = QJSValue();
    m_converter = std::move(fn);
    converterChanged();
}

void EmuActionParam::setHintsFunction(std::function<QStringList(QStringView)> fn)
{
    m_hintsValue = QJSValue();
    m_hints = std::move(fn);
    hintsChanged();
}
