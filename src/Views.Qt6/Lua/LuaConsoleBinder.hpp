/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QTextDocument>
#include <qqmlintegration.h>

#include "LuaScript.hpp"

/**
 * @brief Shows a script's console document in a TextArea, following new output.
 */
class LuaConsoleBinder : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QQuickItem *textArea READ textArea WRITE setTextArea NOTIFY textAreaChanged)
    Q_PROPERTY(LuaScript *script READ script WRITE setScript NOTIFY scriptChanged)

  public:
    explicit LuaConsoleBinder(QObject *parent = nullptr);
    /** @brief Detaches the script's document, since the TextArea may outlive it. */
    ~LuaConsoleBinder() override;

    /** @brief The TextArea (or TextEdit) that shows the console. */
    QQuickItem *textArea() const { return m_textArea; }
    void setTextArea(QQuickItem *textArea);

    /** @brief The script whose console is shown; the console is empty if null. */
    LuaScript *script() const { return m_script; }
    void setScript(LuaScript *script);

  signals:
    void textAreaChanged();
    void scriptChanged();

  private:
    /** @brief Shows the current script's document, or the empty one if there is no script. */
    void updateDocument();
    /** @brief Swaps a document into the TextArea, carrying over its text settings, and scrolls to the end. */
    void attach(QTextDocument *document);
    /** @brief Returns the document shown without a script, creating it as a child of the TextArea if needed. */
    QTextDocument *emptyDocument();

    QPointer<QQuickItem> m_textArea;
    QPointer<LuaScript> m_script;
    QPointer<QTextDocument> m_emptyDocument;
    // Detaches the script's document just before it is deleted along with the script.
    QMetaObject::Connection m_scriptDestroyedConnection;
};
