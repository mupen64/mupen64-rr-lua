/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QQuickItem>
#include <QString>
#include <qqmlintegration.h>

/**
 * @brief Item that records key and mouse presses as shortcut combos while it has active focus.
 * @note Shortcuts are suspended while it has active focus, so pressing a bound combo records it instead.
 */
class EmuShortcutRecorder : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT

    /** @brief The held modifiers, then the last recorded combo, as localized text; empty after reset(). */
    Q_PROPERTY(QString displayText READ displayText NOTIFY displayTextChanged)

  public:
    explicit EmuShortcutRecorder(QQuickItem *parent = nullptr);
    ~EmuShortcutRecorder() override;

    QString displayText() const;

    /** @brief Clears the display text, e.g. before recording again. */
    Q_INVOKABLE void reset();

  signals:
    /** @brief A key, or a middle, back or forward mouse button, was pressed; `combo` is in EmuShortcut's form. */
    void recorded(const QString &combo);
    /** @brief Esc was pressed without modifiers, to unbind. */
    void cleared();
    void displayTextChanged();

  protected:
    bool event(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;

  private:
    void setDisplayText(const QString &text);
    /** @brief Shows held modifiers, unless a combo was recorded since the last modifier press or reset(). */
    void showModifiers(Qt::KeyboardModifiers modifiers);
    /** @brief Suspends or resumes the shortcut tracker, if this recorder is the one suspending it. */
    void setSuspending(bool suspending);

    QString m_displayText;
    // whether displayText shows a recorded combo rather than held modifiers
    bool m_showingCombo{false};
    bool m_suspending{false};
};
