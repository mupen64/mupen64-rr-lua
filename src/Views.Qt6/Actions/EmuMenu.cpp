/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "EmuMenu.hpp"

#include <QDebug>

QString EmuMenu::key() const
{
    return m_key;
}

void EmuMenu::setKey(const QString &key)
{
    if (m_key == key) return;
    // The manager indexes items by key, so a key can't change once declared.
    if (!m_key.isEmpty())
    {
        qWarning() << "EmuMenu: refusing to change key" << m_key << "to" << key;
        return;
    }
    m_key = key;
    keyChanged();
    if (!m_text) textChanged();
}

QString EmuMenu::text() const
{
    return m_text.value_or(qtTrId(m_key.toUtf8().constData()));
}

void EmuMenu::setText(const QString &text)
{
    if (m_text == text) return;
    m_text = text;
    textChanged();
}

void EmuMenu::resetText()
{
    if (!m_text) return;
    m_text.reset();
    textChanged();
}

bool EmuMenu::hasSep() const
{
    return m_sep;
}

void EmuMenu::setSep(bool sep)
{
    if (m_sep == sep) return;
    m_sep = sep;
    sepChanged();
}

void EmuMenu::collect(QList<EmuMenu *> &out)
{
    out.append(this);
}
