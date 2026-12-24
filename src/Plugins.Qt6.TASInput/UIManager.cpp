/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "UIManager.hpp"

#include "GamepadManager.hpp"
#include "Main.hpp"
#include "PortInput.hpp"

#include <QDir>
#include <QQmlComponent>
#include <QUrl>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <qcontainerfwd.h>
#include <qlogging.h>
#include <qobject.h>
#include <qqml.h>
#include <qquickwindow.h>
#include <qsettings.h>
#include <string>

#define CONFIG_FILE_NAME "TASInputQt6.ini"

using namespace BuiltinTAS::TASInput_Qt6;

// indexed by TASGamepadManager::Button
static constexpr std::array<uint32_t, TASGamepadManager::CR + 1> BUTTON_MASKS{
    BUTTON_A,
    BUTTON_B,
    BUTTON_Z,
    BUTTON_S,
    BUTTON_L,
    BUTTON_R,
    BUTTON_DU,
    BUTTON_DD,
    BUTTON_DL,
    BUTTON_DR,
    BUTTON_CU,
    BUTTON_CD,
    BUTTON_CL,
    BUTTON_CR,
};

static QString get_config_path()
{
    const auto size = g_plugin->config_path(nullptr, 0);
    std::string path(size - 1, '\0');
    g_plugin->config_path(path.data(), size);
    return QDir(QString::fromStdString(path)).filePath(CONFIG_FILE_NAME);
}

TASInputUIManager::TASInputUIManager(QQuickWindow *main_window, QObject *parent)
    : QObject(parent), m_main_window(main_window), m_component(nullptr), m_windows{}, m_is_open(false),
      m_settings(new QSettings(get_config_path(), QSettings::IniFormat))
{
    auto *engine = qmlEngine(main_window);

    m_component = new QQmlComponent(engine, this);
    // The component might not be immediately ready. This will set off a signal when it is.
    QObject::connect(m_component, &QQmlComponent::statusChanged, this, &TASInputUIManager::onStatusUpdate);
}
TASInputUIManager::~TASInputUIManager()
{
    close();
}

bool TASInputUIManager::isReady()
{
    return m_component->isReady();
}

void TASInputUIManager::loadComponent()
{
    m_component->loadFromModule("TASInput", "MainWindow");
}

void TASInputUIManager::open()
{
    using namespace Qt::Literals;
    if (m_is_open) return;
    m_is_open = true;

    // the new windows start blank; this also drops updates that were queued to a deleted UI manager
    for (auto &input : g_port_inputs) input.reset();

    for (size_t i = 0; i < 4; i++)
    {
        // check if port is present
        bool present = m_settings->value(u"port%1/present"_s.arg(i), i == 0).toBool();
        if (!present) continue;

        QVariantMap properties{
            {"transientParent", QVariant::fromValue(m_main_window)},
            {"backend", QVariant::fromValue(this)},
            {"port", QVariant::fromValue((int)i)},
            {"configUrl", QVariant::fromValue(QUrl::fromLocalFile(get_config_path()))},
        };
        m_windows[i] = (QQuickWindow *)m_component->createWithInitialProperties(properties);
        ((QObject *)m_windows[i])->setParent(this);
    }
}

void TASInputUIManager::close()
{
    if (!m_is_open) return;
    m_is_open = false;
    for (auto *&window : m_windows)
    {
        if (window != nullptr)
        {
            delete window;
            window = nullptr;
        }
    }
}

bool TASInputUIManager::hasPort(int port)
{
    return m_windows[port] != nullptr;
}

void TASInputUIManager::setButton(int port, int button, bool pressed)
{
    g_port_inputs[port].setButton(BUTTON_MASKS[button], pressed);
}

void TASInputUIManager::setStick(int port, int x, int y)
{
    g_port_inputs[port].setStick(
        static_cast<int8_t>(std::clamp(x, -128, 127)), static_cast<int8_t>(std::clamp(y, -128, 127)));
}

void TASInputUIManager::setAutofire(int port, int button, bool enabled)
{
    g_port_inputs[port].setAutofire(BUTTON_MASKS[button], enabled);
}

void TASInputUIManager::onStatusUpdate()
{
    qCInfo(lcTASInput) << "status: " << m_component->status();
    if (m_component->status() == QQmlComponent::Error)
    {
        qCCritical(lcTASInput) << "error: " << m_component->errorString();
    }
    if (m_component->status() == QQmlComponent::Ready) readyChanged();
}
