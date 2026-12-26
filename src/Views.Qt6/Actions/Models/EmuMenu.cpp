/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Models/EmuMenu.hpp"
#include "Logging.hpp"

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
        qCWarning(Logging::lcView) << "EmuMenu: refusing to change key" << m_key << "to" << key;
        return;
    }
    m_key = key;
    keyChanged();
    if (!m_text) textChanged();
}

QString EmuMenu::text() const
{
    if (m_text) return *m_text;
    // try to translate the text
    QString translated = qtTrId(m_key.toUtf8().constData());
    if (translated != m_key) return translated;
    // use the last key segment as a fallback
    return m_key.sliced(m_key.lastIndexOf(u'.') + 1);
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

bool EmuMenu::isHidden() const
{
    return m_hidden;
}

void EmuMenu::setHidden(bool hidden)
{
    if (m_hidden == hidden) return;
    m_hidden = hidden;
    hiddenChanged();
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
