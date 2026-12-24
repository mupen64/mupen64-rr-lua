/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaConsoleBinder.hpp"

#include "Logging.hpp"

#include <QDebug>
#include <QQuickTextDocument>
#include <QTextOption>
#include <QVariant>

namespace
{
/** @brief Returns the item's `textDocument`, or null if it isn't a TextArea or TextEdit. */
QQuickTextDocument *quickDocumentOf(const QQuickItem *item)
{
    return item ? item->property("textDocument").value<QQuickTextDocument *>() : nullptr;
}
} // namespace

LuaConsoleBinder::LuaConsoleBinder(QObject *parent) : QObject(parent)
{
}

LuaConsoleBinder::~LuaConsoleBinder()
{
    attach(emptyDocument());
}

void LuaConsoleBinder::setTextArea(QQuickItem *textArea)
{
    if (m_textArea == textArea) return;
    if (textArea && !quickDocumentOf(textArea))
        qCWarning(Logging::lcView) << "LuaConsoleBinder: not a TextArea or TextEdit:" << textArea;

    // the previous TextArea keeps its empty document
    attach(emptyDocument());
    m_emptyDocument = nullptr;

    m_textArea = textArea;
    updateDocument();
    textAreaChanged();
}

void LuaConsoleBinder::setScript(LuaScript *script)
{
    if (m_script == script) return;

    disconnect(m_scriptDestroyedConnection);
    m_script = script;
    if (m_script)
    {
        // m_script is already null by then, but the script's document still exists
        m_scriptDestroyedConnection = connect(m_script, &QObject::destroyed, this, [this] {
            updateDocument();
            scriptChanged();
        });
    }
    updateDocument();
    scriptChanged();
}

void LuaConsoleBinder::updateDocument()
{
    attach(m_script ? m_script->logDocument() : emptyDocument());
}

void LuaConsoleBinder::attach(QTextDocument *document)
{
    QQuickTextDocument *quickDocument = quickDocumentOf(m_textArea);
    if (!quickDocument || !document) return;

    const QTextDocument *previous = quickDocument->textDocument();
    if (previous == document) return;

    document->setDefaultFont(previous->defaultFont());
    document->setDocumentMargin(previous->documentMargin());
    document->setDefaultTextOption(previous->defaultTextOption());
    quickDocument->setTextDocument(document);

    // draws only the visible lines; TextEdit sets this itself only for text set through its text property
    m_textArea->setFlag(QQuickItem::ItemObservesViewport);
    // the view follows the cursor, which stays at the end as text is added
    m_textArea->setProperty("cursorPosition", document->characterCount() - 1);
}

QTextDocument *LuaConsoleBinder::emptyDocument()
{
    if (!m_emptyDocument && m_textArea)
    {
        m_emptyDocument = new QTextDocument(m_textArea);
        m_emptyDocument->setUndoRedoEnabled(false);
    }
    return m_emptyDocument;
}
