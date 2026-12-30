/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Main.hpp"

#include <Common/VersionNameHelpers.hpp>
#include <Core/Plugin.hpp>
#include <QQuickWindow>
#include <array>
#include <atomic>
#include <cstdint>
#include <format>
#include <qcontainerfwd.h>
#include <qnamespace.h>
#include <qobject.h>
#include <qobjectdefs.h>
#include <qpointer.h>

#include "Core/Types.hpp"
#include "UIManager.hpp"

#define PLUGIN_NAME VERSION_NAME_HELPER_GEN_NAME("TASInput (Qt6)")
namespace BuiltinTAS::TASInput_Qt6
{

Q_LOGGING_CATEGORY(lcTASInput, "mupen64.tasinput")

M64RRSpec::PluginInit *g_plugin = nullptr;
std::array<PortInput, 4> g_port_inputs;

// managed by the UI thread. DO NOT MODIFY from outside.
QPointer<TASInputUIManager> g_ui_manager = nullptr;
// managed by the plugin. DO NOT MODIFY from outside.
QPointer<TASInputUIManager> g_ext_ui_manager = nullptr;

namespace
{
QVariantMap buttonsToJSObject(Core::CoreButtons buttons)
{
    return QVariantMap{
        {"btnDR", QVariant::fromValue(buttons.dr)},
        {"btnDL", QVariant::fromValue(buttons.dl)},
        {"btnDD", QVariant::fromValue(buttons.dd)},
        {"btnDU", QVariant::fromValue(buttons.du)},
        {"btnS", QVariant::fromValue(buttons.start)},
        {"btnZ", QVariant::fromValue(buttons.z)},
        {"btnB", QVariant::fromValue(buttons.b)},
        {"btnA", QVariant::fromValue(buttons.a)},
        {"btnCR", QVariant::fromValue(buttons.cr)},
        {"btnCL", QVariant::fromValue(buttons.cl)},
        {"btnCD", QVariant::fromValue(buttons.cd)},
        {"btnCU", QVariant::fromValue(buttons.cu)},
        {"btnR", QVariant::fromValue(buttons.r)},
        {"btnL", QVariant::fromValue(buttons.l)},
        {"x", QVariant::fromValue(buttons.x)},
        {"y", QVariant::fromValue(buttons.y)},
    };
}

/** @brief Queues showing a port's current input in its window, without waiting for the UI thread. */
void queueInputUpdate(int32_t index)
{
    if (g_ext_ui_manager.isNull()) return;
    if (!g_port_inputs[index].requestUpdate()) return;

    QMetaObject::invokeMethod(
        g_ext_ui_manager.get(),
        [index] {
            const Core::CoreButtons buttons = g_port_inputs[index].takeUpdate();
            if (g_ui_manager) g_ui_manager->replaceInput(index, buttonsToJSObject(buttons));
        },
        Qt::QueuedConnection);
}
} // namespace

EXPORT void CALL M64RRGetMetadata(M64RRSpec::PluginMetadata *metadata)
{
    metadata->type = M64RRSpec::PluginType::Input;

    constexpr auto name = PLUGIN_NAME;
    constexpr auto description = "Built-in plugin for Mupen64."
                                 "\n\n"
                                 "https://mupen64.com";

    auto result = std::format_to_n(metadata->name, sizeof(metadata->name) - 1, "{}", name);
    metadata->name[result.size] = '\0';

    result = std::format_to_n(metadata->description, sizeof(metadata->description) - 1, "{}", description);
    metadata->description[result.size] = '\0';
}

EXPORT void CALL M64RRProcessEvent(M64RRSpec::Event event)
{
    switch (event.type)
    {
    case M64RRSpec::Event::Type::Initiate: {
        g_plugin = event.initiate.init;
        break;
    }
    case M64RRSpec::Event::Type::InitializeControllers: {
        auto *controllers = event.initialize_controllers.controllers;

        for (int i = 0; i < 4; ++i)
        {
            controllers[i].present = 0;
            controllers[i].raw = 0;
            controllers[i].plugin = Core::CoreControllerExtension::None;
        }

        controllers[0].present = 1;
        break;
    }
    case M64RRSpec::Event::Type::RomOpened: {
        auto *window = g_plugin->main_window.qt_window();

        // BlockingQueuedConnection isn't sufficient, as we may have to wait for a second event
        // for our "coroutine" to complete.
        std::atomic<bool> done_flag = false;
        std::atomic<TASInputUIManager *> ui_manager = nullptr;

        // We don't have coroutines, so this looks a bit funky.
        QMetaObject::invokeMethod(window, [window, &done_flag, &ui_manager] mutable {
            if (!g_ui_manager) g_ui_manager = new TASInputUIManager(window);
            ui_manager.store(g_ui_manager);

            auto open_windows = [&done_flag] mutable {
                g_ui_manager->open();
                done_flag = true;
                done_flag.notify_all();
            };

            // open the windows when the component has loaded (either now or later)
            if (g_ui_manager->isReady())
            {
                open_windows();
                return;
            }
            QObject::connect(
                g_ui_manager, &TASInputUIManager::readyChanged, g_ui_manager, open_windows, Qt::SingleShotConnection);
            g_ui_manager->loadComponent();
        });

        // wait until the windows are open
        while (!done_flag.load()) done_flag.wait(false);

        // ui_manager should have been previously set by the UI thread
        g_ext_ui_manager = ui_manager.load();

        break;
    }
    case M64RRSpec::Event::Type::RomClosed: {
        if (g_ext_ui_manager.isNull()) break;
        QMetaObject::invokeMethod(g_ext_ui_manager.get(), &TASInputUIManager::close);
        break;
    }
    case M64RRSpec::Event::Type::Shutdown: {
        if (g_ext_ui_manager.isNull()) break;
        auto *window = g_plugin->main_window.qt_window();
        QMetaObject::invokeMethod(
            window,
            [] {
                delete g_ui_manager;
                g_ui_manager = nullptr;
            },
            Qt::QueuedConnection);
        break;
    }
    default:
        break;
    }
}

void M64RRReadController(int32_t controller, unsigned char *command)
{
}

// The core holds its VCR lock during these, which the UI thread may be waiting for, so never wait for that thread here.
void M64RRGetKeys(int32_t index, Core::CoreButtons *buttons)
{
    *buttons = g_port_inputs[index].poll();
    if (g_port_inputs[index].hasAutofire()) queueInputUpdate(index);
}
void M64RRSetKeys(int32_t index, Core::CoreButtons buttons)
{
    g_port_inputs[index].set(buttons);
    queueInputUpdate(index);
}
} // namespace BuiltinTAS::TASInput_Qt6
