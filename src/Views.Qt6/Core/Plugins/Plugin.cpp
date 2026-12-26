/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Plugin.hpp"
#include "Core/API.hpp"
#include "Core/Plugin.hpp"
#include "Plugins/BuiltinTAS.hpp"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <qobjectdefs.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#ifndef _WIN32
#include <safeclib/safe_str_lib.h>
#endif

#include <QDir>
#include <QStandardPaths>

#include <decan.hpp>

#include <Common/MiscHelpers.hpp>

#include "Logging.hpp"
#include "Windowing.hpp"
#include "EmuContext.hpp"

/** @brief Points a plugin's log callbacks at a logging category. */
template <const QLoggingCategory &(*Category)()> static void bindLogFunctions(M64RRSpec::PluginInit &init)
{
    init.log_trace = Logging::writeTo<Category, QtDebugMsg>;
    init.log_info = Logging::writeTo<Category, QtInfoMsg>;
    init.log_warn = Logging::writeTo<Category, QtWarningMsg>;
    init.log_error = Logging::writeTo<Category, QtCriticalMsg>;
}

template <class T>
static inline void loadCoreFunction(Plugin &plugin, const char *symbol, std::function<std::remove_pointer_t<T>> &func)
{
    auto pointer = (T)plugin.loadSymbol(symbol);
    if (pointer != nullptr)
    {
        // std::println("found symbol {}", symbol);
        func = pointer;
    }
    else
    {
        // std::println("missing symbol {}", symbol);
    }
}

static size_t getConfigPath(char *data, size_t size)
{
    static const std::string s_configPath =
        QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation).toStdString();

    auto dir = QDir();
    auto configQstr = QString::fromStdString(s_configPath);
    if (!dir.exists(configQstr)) dir.mkpath(configQstr);

    if (data == nullptr) return s_configPath.size() + 1;
    if (size < s_configPath.size() + 1) return 0;

    memcpy(data, s_configPath.c_str(), s_configPath.size() + 1);
    return size + 1;
}

// namespace
// {
// struct PluginSet
// {
//     Plugin video;
//     Plugin audio;
//     Plugin input;
//     Plugin rsp;
// };
// } // namespace

// static std::optional<PluginSet> g_plugins = std::nullopt;
// static std::mutex g_plugin_lock;

Plugin::Plugin(const std::filesystem::path &path) : m_lib(std::in_place_type<decan::library>, path), m_path(path)
{
    initCommon();
}
Plugin::Plugin(BuiltinTAS::PluginID id) : m_lib(id), m_path()
{
    initCommon();
}
void Plugin::initCommon()
{
    // metadata (required)
    auto getMetadata = (M64RRSpec::PtrGetMetadata)loadSymbol("M64RRGetMetadata");
    if (getMetadata == nullptr) throw std::invalid_argument("Provided plugin does not define M64RRGetMetadata");

    M64RRSpec::PluginMetadata metadata;
    getMetadata(&metadata);

    std::string_view name = {metadata.name, strnlen(metadata.name, sizeof(metadata.name))};
    m_name = name;

    m_type = metadata.type;

    m_process_event = (M64RRSpec::PtrProcessEvent)loadSymbol("M64RRProcessEvent");
}

void Plugin::initiate(CoreCtx *ctx, CoreParams &params, const std::function<void(M64RRSpec::PluginInit *)> &postInit)
{
    if (!m_process_event) return;

    m_init_data.reset(new M64RRSpec::PluginInit);

    m_init_data->main_window = EmuContext::instance()->window();
    m_init_data->platform = M64RRSpec::Platform::Qt6;

    m_init_data->rom = ctx->rom;
    m_init_data->rdram = (uint8_t *)ctx->rdram;
    m_init_data->dmem = (uint8_t *)ctx->sp_dmem;
    m_init_data->imem = (uint8_t *)ctx->sp_imem;

    switch (m_type)
    {
    case M64RRSpec::PluginType::Video:
        bindLogFunctions<Logging::lcVideo>(*m_init_data);
        break;
    case M64RRSpec::PluginType::Audio:
        bindLogFunctions<Logging::lcAudio>(*m_init_data);
        break;
    case M64RRSpec::PluginType::Input:
        bindLogFunctions<Logging::lcInput>(*m_init_data);
        break;
    case M64RRSpec::PluginType::RSP:
        bindLogFunctions<Logging::lcRsp>(*m_init_data);
        break;
    default:
        bindLogFunctions<Logging::lcView>(*m_init_data);
        break;
    }

    m_init_data->mi_register = ctx->mi_register;
    m_init_data->pi_register = ctx->pi_register;
    m_init_data->sp_register = ctx->sp_register;
    m_init_data->rsp_register = ctx->rsp_register;
    m_init_data->si_register = ctx->si_register;
    m_init_data->vi_register = ctx->vi_register;
    m_init_data->ri_register = ctx->ri_register;
    m_init_data->ai_register = ctx->ai_register;
    m_init_data->dpc_register = ctx->dpc_register;
    m_init_data->dps_register = ctx->dps_register;

    m_init_data->rcp_counter = ctx->rcp_counter;

    m_init_data->get_effective_speed_mode = []() { return EmuContext::rawContext()->vr_get_effective_speed_mode(); };
    m_init_data->config_path = getConfigPath;

    m_init_data->request_size = nullptr;
    m_init_data->apply_input = [](uint8_t, CoreButtons) {};

    if (postInit) postInit(m_init_data.get());

    M64RRSpec::Event initEvent{
        .initiate =
            {
                .type = M64RRSpec::Event::Type::Initiate,
                .init = m_init_data.get(),
            },
    };
    m_process_event(initEvent);
}

void Plugin::bindFunctions(CoreParams &params)
{
    switch (m_type)
    {
    case M64RRSpec::PluginType::Video: {
        const auto fbRead = reinterpret_cast<M64RRSpec::PtrFBRead>(loadSymbol("M64RRFBRead"));
        const auto fbWrite = reinterpret_cast<M64RRSpec::PtrFBWrite>(loadSymbol("M64RRFBWrite"));
        const auto fbInfo =
            reinterpret_cast<M64RRSpec::PtrFBGetFrameBufferInfo>(loadSymbol("M64RRFBGetFrameBufferInfo"));
        if (fbRead && fbWrite && fbInfo)
        {
            params.video_fb_read = fbRead;
            params.video_fb_write = fbWrite;
            params.video_fb_get_frame_buffer_info = fbInfo;
        }
        break;
    }
    case M64RRSpec::PluginType::Audio:
        loadCoreFunction<M64RRSpec::PtrAIDacrateChanged>(
            *this, "M64RRAIDacrateChanged", params.audio_ai_dacrate_changed);
        loadCoreFunction<M64RRSpec::PtrAILenChanged>(*this, "M64RRAILenChanged", params.audio_ai_len_changed);
        break;
    case M64RRSpec::PluginType::Input:
        loadCoreFunction<M64RRSpec::PtrGetKeys>(*this, "M64RRGetKeys", params.input_get_keys);
        loadCoreFunction<M64RRSpec::PtrSetKeys>(*this, "M64RRSetKeys", params.input_set_keys);
        loadCoreFunction<M64RRSpec::PtrReadController>(*this, "M64RRReadController", params.input_read_controller);
        break;
    case M64RRSpec::PluginType::RSP:
        loadCoreFunction<M64RRSpec::PtrDoRSPCycles>(*this, "M64RRDoRSPCycles", params.rsp_do_rsp_cycles);
        break;
    }
}

void Plugin::sendEvent(M64RRSpec::Event event)
{
    if (m_process_event) m_process_event(event);
}

void *Plugin::loadSymbol(const char *symbol) const
{
    const auto visitor = MiscHelpers::Overload{
        [=](const decan::library &lib) -> void * {
            try
            {
                return lib.get(symbol);
            }
            catch (const decan::dll_error &)
            {
                return nullptr;
            }
        },
        [=](BuiltinTAS::PluginID id) -> void * { return BuiltinTAS::loadBuiltinFn(id, symbol); },
    };
    return std::visit(visitor, m_lib);
}

PluginSet::PluginSet(Plugin &&video, Plugin &&audio, Plugin &&input, Plugin &&rsp)
    : m_video(std::move(video)), m_audio(std::move(audio)), m_input(std::move(input)), m_rsp(std::move(rsp))
{
}

void PluginSet::initiatePlugins(CoreCtx *ctx, CoreParams &params)
{
    CoreUtil::clearPluginFuncs(params);

    // video init
    m_video.initiate(ctx, params, [](M64RRSpec::PluginInit *init) {
        init->request_size = [](uint32_t width, uint32_t height) {
            // must be called on GUI thread!
            QMetaObject::invokeMethod(EmuContext::instance(), &EmuContext::gfxRequestSize, width, height);
        };
    });
    m_video.sendEvent(M64RRSpec::Event{
        .initialize_display =
            {
                .type = M64RRSpec::Event::Type::InitializeDisplay,
                .wsi = &QtWindowAPI::functions(),
            },
    });

    // audio init
    m_audio.initiate(ctx, params);

    // input init (need to send InitializeControllers afterwards)
    m_input.initiate(ctx, params);
    m_input.sendEvent(M64RRSpec::Event{
        .initialize_controllers =
            {
                .type = M64RRSpec::Event::Type::InitializeControllers,
                .controllers = params.controls,
            },
    });

    // RSP init
    m_rsp.initiate(ctx, params);
}

void PluginSet::emuStarted(CoreParams &params)
{
    const auto openedEvent = M64RRSpec::Event{.type = M64RRSpec::Event::Type::RomOpened};

    m_video.bindFunctions(params);
    m_audio.bindFunctions(params);
    m_input.bindFunctions(params);
    m_rsp.bindFunctions(params);

    m_video.sendEvent(openedEvent);
    m_audio.sendEvent(openedEvent);
    m_input.sendEvent(openedEvent);
    m_rsp.sendEvent(openedEvent);
}

void PluginSet::emuStopped(CoreParams &params)
{
    const auto closedEvent = M64RRSpec::Event{.type = M64RRSpec::Event::Type::RomClosed};
    const auto shutdownEvent = M64RRSpec::Event{.type = M64RRSpec::Event::Type::Shutdown};

    m_video.sendEvent(closedEvent);
    m_audio.sendEvent(closedEvent);
    m_input.sendEvent(closedEvent);
    m_rsp.sendEvent(closedEvent);

    m_video.sendEvent(shutdownEvent);
    m_audio.sendEvent(shutdownEvent);
    m_input.sendEvent(shutdownEvent);
    m_rsp.sendEvent(shutdownEvent);

    CoreUtil::clearPluginFuncs(params);
}

void PluginSet::getPluginNames(char *video, char *audio, char *input, char *rsp)
{
    if (video) strncpy_s(video, 64, m_video.name().c_str(), 64);
    if (audio) strncpy_s(audio, 64, m_audio.name().c_str(), 64);
    if (input) strncpy_s(input, 64, m_input.name().c_str(), 64);
    if (rsp) strncpy_s(rsp, 64, m_rsp.name().c_str(), 64);
}
