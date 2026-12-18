/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "EmuContext.hpp"
#include "Common.Views/SavestateSlots.hpp"
#include "Core/API.hpp"
#include "Core/Plugin.hpp"
#include "Core/Types.hpp"
#include "CoreEnums.hpp"
#include "RomManager.hpp"
#include "plugin/BuiltinTAS.hpp"
#include "plugin/Plugin.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <functional>
#include <future>
#include <mutex>
#include <optional>
#include <print>

#include <QCoreApplication>
#include <QEvent>
#include <QIcon>
#include <QMetaMethod>
#include <QQmlEngine>
#include <QThread>
#include <QThreadPool>
#include <QUrl>
#include <qimage.h>
#include <qlist.h>
#include <qobject.h>
#include <qobjectdefs.h>
#include <qpointer.h>
#include <qquickitem.h>
#include <qttranslation.h>
#include <qvariant.h>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

static std::atomic<EmuContext *> g_core_instance = nullptr;

static CoreCfg g_core_cfg{};
static CoreParams g_core_params{};

static void set_core_instance(EmuContext *ptr)
{
    EmuContext *expect = nullptr;
    if (!g_core_instance.compare_exchange_strong(expect, ptr))
        throw std::logic_error("EmuContext should not be created twice!");
}

EmuContext::EmuContext(QQuickItem *parent)
    : QQuickItem(parent), m_core_cfg(&g_core_cfg), m_core_params(&g_core_params), m_core_ctx(nullptr),
      m_video_source(std::make_shared<VideoSource>()), m_plugins(std::nullopt), m_options(new EmuOptions(this)),
      m_paths(new EmuPaths(this)), m_rom_manager(nullptr)
{
    set_core_instance(this);

    m_core_params->cfg = m_core_cfg;

#pragma region General integration
    m_core_params->submit_task = [&](const std::function<void()> &cb) { QThreadPool::globalInstance()->start(cb); };
    m_core_params->find_available_rom =
        [&](const std::function<bool(const CoreROMHeader &)> &predicate) -> std::filesystem::path {
        // fetch ROM list from UI. If the UI is loading the ROM list, this will wait for that loading to finish.
        auto request = std::make_shared<RomListRequest>();
        auto romListFuture = request->promise.get_future();
        {
            // registered first, so disableGuiDispatch() can release this thread (it holds g_emu_cs)
            std::lock_guard lock(m_gui_dispatch_mutex);
            if (!m_gui_dispatch_enabled) return {};
            std::erase_if(m_rom_list_requests, [](const auto &r) { return r->finished.test(); });
            m_rom_list_requests.push_back(request);
        }
        QMetaObject::invokeMethod(this, [this, request] {
            if (request->finished.test()) return;
            if (!m_rom_manager)
            {
                request->complete({});
                return;
            }
            m_rom_manager->requestRomData([request](const RomManager::RomList &list) { request->complete(list); });
        });

        // Filter according to the core-provided predicate.
        auto romList = romListFuture.get();
        auto candidate = std::ranges::find_if(
            romList, [&predicate](const auto &romData) { return predicate(romData->rawHeader()); });
        if (candidate == romList.end()) return {};

        // Convert from QString to std::filesystem::path
        auto qstrPath = (*candidate)->path();
        return std::filesystem::path{std::u16string_view{qstrPath}};
    };
#pragma endregion

#pragma region Directories
    m_core_params->get_saves_directory = [this] { return m_paths->saveDirStdPath(); };
    m_core_params->get_backups_directory = [this] { return m_paths->backupDirStdPath(); };
    m_core_params->get_summercart_directory = [this] { return m_paths->saveDirStdPath(); };
    m_core_params->get_summercart_path = [this]() { return m_paths->saveDirStdPath() / "cart.vhd"; };
#pragma endregion

#pragma region Logging
    m_core_params->log_trace = [](std::string_view msg) { std::println(stderr, "[TRACE] {}", msg); };
    m_core_params->log_info = [](std::string_view msg) { std::println(stderr, "[INFO]  {}", msg); };
    m_core_params->log_warn = [](std::string_view msg) { std::println(stderr, "[WARN]  {}", msg); };
    m_core_params->log_error = [](std::string_view msg) { std::println(stderr, "[ERROR] {}", msg); };
#pragma endregion

#pragma region Plugin integration

    m_core_params->callbacks.emu_starting = [this] {
        m_plugins.value().emu_started(*m_core_params);

        // only once the renderer runs: starting it needs the GUI thread, which a display read would block
        const auto lock = m_video_source->lock();
        m_video_source->setFunctions((M64RRSpec::PtrReadVideo)m_plugins->video().load_symbol("M64RRReadVideo"),
            (M64RRSpec::PtrGetVideoSequence)m_plugins->video().load_symbol("M64RRGetVideoSequence"));
        m_fn_vertical_interrupt =
            (M64RRSpec::PtrVerticalInterrupt)m_plugins->video().load_symbol("M64RRVerticalInterrupt");
    };
    m_core_params->callbacks.emu_stopped = [this] {
        const auto lock = m_video_source->lock();
        m_plugins.value().emu_stopped(*m_core_params);
        m_plugins.reset();
        m_video_source->setFunctions(nullptr, nullptr);
        m_fn_vertical_interrupt = nullptr;
    };
    m_core_params->callbacks.frame_advance_completed = [&] {
        if (m_fn_vertical_interrupt) m_fn_vertical_interrupt();
    };

    m_core_params->load_plugins = [this] {
        try
        {
            auto video_plugin = Plugin(BuiltinTAS::PluginID::TASVideo);
            auto audio_plugin = Plugin(BuiltinTAS::PluginID::TASAudio);
            auto input_plugin = Plugin(BuiltinTAS::PluginID::TASInput);
            auto rsp_plugin = Plugin(BuiltinTAS::PluginID::TASRSP);
            const auto lock = m_video_source->lock();
            m_plugins.emplace(
                std::move(video_plugin), std::move(audio_plugin), std::move(input_plugin), std::move(rsp_plugin));
            return true;
        }
        catch (const std::exception &err)
        {
            std::println(stderr, "[ERROR] Plugin load failed: {}", err.what());
            return false;
        }
    };
    m_core_params->initiate_plugins = [this] { m_plugins.value().initiate_plugins(m_core_ctx, *m_core_params); };
    CoreUtil::clear_plugin_funcs(*m_core_params);

#pragma endregion

#pragma region Dialog service
    m_core_params->show_multiple_choice_dialog = [this](std::string_view id, const std::vector<std::string> &choices,
                                                     const char *str, const char *title,
                                                     CoreMessageTone type) -> size_t {
        auto qt_choices = choices | std::views::transform(QString::fromStdString) | std::ranges::to<QList>();
        std::println("fire! {}", id);
        return this->startMultiDialog(title, str, qt_choices, QmlCoreMessageTone::from_core(type)).get();
    };
    m_core_params->show_ask_dialog = [this](std::string_view id, const char *str, const char *title,
                                         bool warning) -> bool {
        return this->startAskDialog(title, str, warning ? QmlCoreMessageTone::Warn : QmlCoreMessageTone::Info).get();
    };
    m_core_params->show_dialog = [this](const char *str, const char *title, CoreMessageTone type) {
        this->startInfoDialog(title, str, QmlCoreMessageTone::from_core(type)).get();
    };
#pragma endregion

#pragma region Signals and properties
    // propagate signals from core
    m_core_params->callbacks.emu_launched_changed = [&](bool value) {
        QMetaObject::invokeMethod(this, &EmuContext::launchedChanged, value);
        static const auto s_emuLaunchedSignal = QMetaMethod::fromSignal(&EmuContext::emuLaunched);
        if (value) emitOnGuiBlocking(s_emuLaunchedSignal, [this] { emuLaunched(); });
    };
    m_core_params->callbacks.emu_stopping = [&] {
        static const auto s_emuStoppingSignal = QMetaMethod::fromSignal(&EmuContext::emuStopping);
        emitOnGuiBlocking(s_emuStoppingSignal, [this] { emuStopping(); });
    };
    m_core_params->callbacks.emu_paused_changed = [&](bool value) {
        QMetaObject::invokeMethod(this, &EmuContext::pausedChanged, value);
    };
    m_core_params->callbacks.core_executing_changed = [&](bool value) {
        QMetaObject::invokeMethod(this, &EmuContext::coreExecutingChanged, value);
    };
    m_core_params->callbacks.vi = [&](bool) {
        if (m_fn_vertical_interrupt) m_fn_vertical_interrupt();
        static const auto s_intervalSignal = QMetaMethod::fromSignal(&EmuContext::interval);
        static const auto s_newVISignal = QMetaMethod::fromSignal(&EmuContext::newVI);
        if (!isSignalConnected(s_intervalSignal) && !isSignalConnected(s_newVISignal)) return;
        invokeOnGuiBlocking([this] {
            interval();
            newVI();
        });
    };
    m_core_params->callbacks.input = [&](CoreButtons *input, int index) {
        m_input_poll_count.fetch_add(1, std::memory_order_relaxed);
        // stash the raw input first, so joypad.get() in atinput sees this poll (as on Win32)
        luaStashControllerInput(index, *input);
        // run atinput and wait for it, so that joypad.set() calls made there apply to this poll
        static const auto s_overrideInputSignal = QMetaMethod::fromSignal(&EmuContext::overrideInput);
        emitOnGuiBlocking(s_overrideInputSignal, [this, index] { overrideInput(static_cast<int32_t>(index)); });
        // then apply any pending joypad.set() override, and stash the overridden input
        if (luaApplyControllerInput(index, input)) luaStashControllerInput(index, *input);
    };
    // these feed Lua handlers, so they block like on Win32; LuaInstanceManager only connects them while handlers exist
    m_core_params->callbacks.interval = [&] {
        static const auto s_signal = QMetaMethod::fromSignal(&EmuContext::interval);
        emitOnGuiBlocking(s_signal, [this] { interval(); });
    };
    m_core_params->callbacks.save_state = [&] {
        static const auto s_signal = QMetaMethod::fromSignal(&EmuContext::stateSaved);
        emitOnGuiBlocking(s_signal, [this] { stateSaved(); });
    };
    m_core_params->callbacks.load_state = [&] {
        static const auto s_signal = QMetaMethod::fromSignal(&EmuContext::stateLoaded);
        emitOnGuiBlocking(s_signal, [this] { stateLoaded(); });
    };
    m_core_params->callbacks.reset = [&] {
        static const auto s_signal = QMetaMethod::fromSignal(&EmuContext::emuReset);
        emitOnGuiBlocking(s_signal, [this] { emuReset(); });
    };
    m_core_params->callbacks.play_movie = [&] {
        static const auto s_signal = QMetaMethod::fromSignal(&EmuContext::moviePlayed);
        emitOnGuiBlocking(s_signal, [this] { moviePlayed(); });
    };
    m_core_params->callbacks.stop_movie = [&] {
        static const auto s_signal = QMetaMethod::fromSignal(&EmuContext::movieStopped);
        emitOnGuiBlocking(s_signal, [this] { movieStopped(); });
    };
    m_core_params->callbacks.task_changed = [&](CoreVCRTask value) {
        QMetaObject::invokeMethod(this, &EmuContext::vcrTaskChanged, QmlCoreVCRTask::from_core(value));
    };

    // propagate signals to core
    connect(
        this, &EmuContext::speedModifierChanged, this, [&](int32_t) { m_core_ctx->vr_on_speed_modifier_changed(); });
#pragma endregion

    core_create(m_core_params, &m_core_ctx);

    // close the ROM while the event loop still runs, see eventFilter()
    QCoreApplication::instance()->installEventFilter(this);
}

bool EmuContext::eventFilter(QObject *watched, QEvent *event)
{
    // Closing the ROM waits for the core thread, which may itself be waiting for the GUI thread (dialogs, Lua
    // callbacks). Once the event loop has stopped, nothing would serve those requests, so postpone quitting until the
    // ROM is closed. Both QCoreApplication::quit() and closing the last window send QEvent::Quit.
    if (watched == QCoreApplication::instance() && event->type() == QEvent::Quit && !m_quit_after_close && isLaunched())
    {
        m_quit_after_close = true;
        CoreCtx *coreCtx = m_core_ctx;
        m_task_pool.start([coreCtx] {
            coreCtx->vr_close_rom(true);
            QMetaObject::invokeMethod(QCoreApplication::instance(), &QCoreApplication::quit);
        });
        return true;
    }
    return QQuickItem::eventFilter(watched, event);
}

EmuContext::~EmuContext()
{
    // the event loop no longer runs, so release threads waiting on it before waiting for the core
    closePendingRequests();
    // tasks use this object, so they must finish before it is destroyed
    m_task_pool.waitForDone();

    // ensure ROM is closed
    m_core_ctx->vr_close_rom(true);
    g_core_instance.store(nullptr);
}

EmuContext *EmuContext::instance()
{
    return g_core_instance;
}

// vr_* functions
// ==========================

void EmuContext::startROM(const QString &pathIn)
{
    std::filesystem::path path = std::u16string_view{pathIn};
    CoreCtx *coreCtx = m_core_ctx;
    m_task_pool.start([this, coreCtx, path] {
        auto result = coreCtx->vr_start_rom(path);
        startDialogForCoreResult(result);
    });
}

void EmuContext::closeROM(bool resetVCR)
{
    CoreCtx *coreCtx = m_core_ctx;
    m_task_pool.start([this, coreCtx, resetVCR] {
        auto result = coreCtx->vr_close_rom(resetVCR);
        startDialogForCoreResult(result);
    });
}

void EmuContext::resetROM(bool resetSaveData, bool stopVCR)
{
    CoreCtx *coreCtx = m_core_ctx;
    m_task_pool.start([this, coreCtx, resetSaveData, stopVCR] {
        auto result = coreCtx->vr_reset_rom(resetSaveData, stopVCR);
        startDialogForCoreResult(result);
    });
}

void EmuContext::frameAdvance(size_t frames)
{
    m_core_ctx->vr_frame_advance(frames);
}

void EmuContext::recompile(uint32_t addr)
{
    m_core_ctx->vr_recompile(addr);
}

std::string EmuContext::disassemble(const CoreDbgCPUState &state)
{
    return m_core_ctx->dbg_disassemble(state);
}

// Lua-related state
// ============================================

void EmuContext::luaSetControllerInput(int32_t controller, CoreButtons keys)
{
    if (controller < 0 || controller >= 4) return;

    std::lock_guard lock(m_lua_controller_mutex);
    m_lua_controller_data[controller] = keys;
    m_lua_controller_overwrite[controller] = true;
}

CoreButtons EmuContext::luaControllerInput(int32_t controller) const
{
    if (controller < 0 || controller >= 4) return {};

    std::lock_guard lock(m_lua_controller_mutex);
    return m_lua_last_controller_data[controller];
}

// st_* functions
// ==========================

void EmuContext::moveSavestateRow(bool down)
{
    const int delta = down ? -SavestateSlots::slots_per_row : SavestateSlots::slots_per_row;
    m_savestate_slot_offset =
        (m_savestate_slot_offset + delta + SavestateSlots::slot_count) % SavestateSlots::slot_count;
    savestateSlotOffsetChanged();
}

void EmuContext::saveSlot(uint32_t index)
{
    queueSavestateSlotJob(index, CoreSTJob::Save);
}

void EmuContext::loadSlot(uint32_t index)
{
    queueSavestateSlotJob(index, CoreSTJob::Load);
}

void EmuContext::queueSavestateSlotJob(uint32_t index, CoreSTJob job)
{
    if (!isLaunched() || index >= SavestateSlots::slots_per_row) return;
    const auto path =
        m_paths->saveDirStdPath() / SavestateSlots::filename_for_slot(*m_core_ctx, m_savestate_slot_offset + index);
    queueSavestateJob(path, job);
}

void EmuContext::saveFile(const QString &pathIn)
{
    queueSavestateJob(std::u16string_view{pathIn}, CoreSTJob::Save);
}

void EmuContext::loadFile(const QString &pathIn)
{
    queueSavestateJob(std::u16string_view{pathIn}, CoreSTJob::Load);
}

void EmuContext::queueSavestateJob(const std::filesystem::path &path, CoreSTJob job)
{
    doSavestateFile(path, job, nullptr, false);
}

CoreSTCallback EmuContext::toCoreCallback(SavestateCallback callback)
{
    if (!callback) return nullptr;
    return [self = QPointer<EmuContext>(this), callback = std::move(callback)](
               const CoreSTCallbackInfo &info, const std::vector<uint8_t> &buffer) {
        QMetaObject::invokeMethod(self, [callback, result = info.result, buffer] { callback(result, buffer); });
    };
}

void EmuContext::doSavestateFile(
    const std::filesystem::path &path, CoreSTJob job, SavestateCallback callback, bool ignoreWarnings)
{
    m_core_ctx->vr_wait_increment();
    CoreCtx *coreCtx = m_core_ctx;
    m_task_pool.start([coreCtx, path, job, coreCallback = toCoreCallback(std::move(callback)), ignoreWarnings] {
        coreCtx->vr_wait_decrement();
        coreCtx->st_do_file(path, job, coreCallback, ignoreWarnings);
    });
}

void EmuContext::doSavestateSlot(size_t slot, CoreSTJob job, SavestateCallback callback, bool ignoreWarnings)
{
    const auto path = m_paths->saveDirStdPath() / SavestateSlots::filename_for_slot(*m_core_ctx, slot);
    doSavestateFile(path, job, std::move(callback), ignoreWarnings);
}

void EmuContext::doSavestateMemory(
    std::vector<uint8_t>&& buffer, CoreSTJob job, SavestateCallback callback, bool ignoreWarnings)
{
    m_core_ctx->vr_wait_increment();
    CoreCtx *coreCtx = m_core_ctx;
    m_task_pool.start(
        [coreCtx, buffer = std::move(buffer), job, coreCallback = toCoreCallback(std::move(callback)), ignoreWarnings] {
            coreCtx->vr_wait_decrement();
            coreCtx->st_do_memory(buffer, job, coreCallback, ignoreWarnings);
        });
}

// vcr_* functions
// ==========================

// -> vcr_start_playback
void EmuContext::vcrStartPlayback(
    const QString &path, const QVariant &author, const QVariant &description, bool showErrors)
{
    m_task_pool.start([this, path = (std::filesystem::path)(std::u16string_view)path,
                          author = author.isNull() ? std::nullopt : std::make_optional(author.toString().toStdString()),
                          description = description.isNull() ? std::nullopt
                                                             : std::make_optional(description.toString().toStdString()),
                          showErrors] {
        m_core_ctx->vcr_replace_author_info(path, author, description);
        const auto result = m_core_ctx->vcr_start_playback(path);
        if (showErrors && result != CoreResult::Res_Ok) startDialogForCoreResult(result);
    });
}

// -> vcr_start_recording
void EmuContext::vcrStartRecording(
    const QString &path_qstr, uint32_t flags_quint, const QString &author_qstr, const QString &description_qstr)
{
    if (path_qstr.isEmpty()) return;

    // operation needs to be executed asynchronously to avoid blocking the UI thread
    m_task_pool.start(
        [this, path = (std::filesystem::path)(std::u16string_view)path_qstr, flags = (uint16_t)flags_quint,
            author = author_qstr.toStdString(), description = description_qstr.toStdString()

    ] {
            const auto fileInfo = m_core_ctx->vcr_get_generated_file_info(path, flags);
            const auto anyFileExists = std::filesystem::exists(fileInfo.movie_path) ||
                                       (!fileInfo.st_path.empty() && std::filesystem::exists(fileInfo.st_path)) ||
                                       (!fileInfo.cht_path.empty() && std::filesystem::exists(fileInfo.cht_path));

            // show warning if *any* files could be overwritten
            if (anyFileExists)
            {
                //% "Overwrite Movie"
                auto title = qtTrId("core.dialog.movieOverwriteWarning.title");
                //% "The specified movie file (or one of its accompanying files) already exists."
                //% " Do you want to overwrite it?"
                auto content = qtTrId("core.dialog.movieOverwriteWarning");
                const auto overwrite = startAskDialog(title, content, QmlCoreMessageTone::Warn).get();

                if (!overwrite) return;
            }

            m_core_ctx->vr_wait_increment();
            auto vcr_result = m_core_ctx->vcr_start_record(path, flags, author, description);
            m_core_ctx->vr_wait_decrement();
            if (vcr_result != CoreResult::Res_Ok)
            {
                startDialogForCoreResult(vcr_result);
                return;
            }
        });
}

// -> vcr_continue_recording
void EmuContext::vcrContinueRecording()
{
    CoreCtx *coreCtx = m_core_ctx;

    coreCtx->vr_wait_increment();
    m_task_pool.start([this, coreCtx] {
        auto result = coreCtx->vcr_continue_recording();
        coreCtx->vr_wait_decrement();
        startDialogForCoreResult(result);
    });
}

// -> vcr_stop_all
void EmuContext::vcrStopAll()
{
    m_core_ctx->vr_wait_increment();
    CoreCtx *coreCtx = m_core_ctx;
    m_task_pool.start([coreCtx] {
        coreCtx->vcr_stop_all();
        coreCtx->vr_wait_decrement();
    });
}

// -> vcr_write_backup
void EmuContext::vcrWriteBackup()
{
    CoreCtx *coreCtx = m_core_ctx;
    m_task_pool.start([this, coreCtx] {
        auto result = coreCtx->vcr_write_backup();
        startDialogForCoreResult(result);
    });
}

// vr_* properties
// ==========================

bool EmuContext::isLaunched() const
{
    return m_core_ctx->vr_get_launched();
}

bool EmuContext::isPaused() const
{
    return m_core_ctx->vr_get_paused();
}
void EmuContext::setPaused(bool paused)
{
    if (paused)
        m_core_ctx->vr_pause_emu();
    else
        m_core_ctx->vr_resume_emu();
}

bool EmuContext::isCoreExecuting()
{
    return m_core_ctx->vr_get_core_executing();
}

bool EmuContext::isGSButton() const
{
    return m_core_ctx->vr_get_gs_button();
}
void EmuContext::setGSButton(bool pressed)
{
    if (pressed != m_core_ctx->vr_get_gs_button())
    {
        m_core_ctx->vr_set_gs_button(pressed);
        gsButtonChanged(pressed);
    }
}

QmlCoreSpeedMode::Value EmuContext::speedMode() const
{
    return QmlCoreSpeedMode::from_core(m_core_ctx->vr_get_speed_mode());
}
void EmuContext::setSpeedMode(QmlCoreSpeedMode::Value speedMode)
{
    if (speedMode != QmlCoreSpeedMode::from_core(m_core_ctx->vr_get_speed_mode()))
    {
        m_core_ctx->vr_set_speed_mode(QmlCoreSpeedMode::to_core(speedMode));
        speedModeChanged(speedMode);
    }
}

QmlCoreVCRTask::Value EmuContext::vcrTask() const
{
    return QmlCoreVCRTask::from_core(m_core_ctx->vcr_get_task());
}

std::filesystem::path EmuContext::vcrPath() const
{
    return m_core_ctx->vcr_get_path();
}

// CoreCfg properties
// ==========================
int32_t EmuContext::speedModifier() const
{
    return m_core_cfg->fps_modifier;
}
void EmuContext::setSpeedModifier(int32_t valueIn)
{
    int32_t value = std::clamp<int32_t>(valueIn, 5, 1000);
    if (value != m_core_cfg->fps_modifier)
    {
        m_core_cfg->fps_modifier = value;
        speedModifierChanged(value);
    }
}

// -> .vcr_readonly
bool EmuContext::isVcrReadonly() const
{
    return m_core_cfg->vcr_readonly;
}
void EmuContext::setVcrReadonly(bool value)
{
    if (m_core_cfg->vcr_readonly == value) return;
    m_core_cfg->vcr_readonly = value;
    vcrReadonlyChanged(value);
}

// -> .vcr_overwrite_in_place
bool EmuContext::isVcrOverwriteInPlace() const
{
    return m_core_cfg->vcr_overwrite_in_place;
}
void EmuContext::setVcrOverwriteInPlace(bool value)
{
    if (m_core_cfg->vcr_overwrite_in_place == value) return;
    m_core_cfg->vcr_overwrite_in_place = value;
    vcrOverwriteInPlaceChanged(value);
}

// -> .is_movie_loop_enabled
bool EmuContext::isMovieLoopEnabled() const
{
    return (bool)m_core_cfg->is_movie_loop_enabled;
}
void EmuContext::setMovieLoopEnabled(bool value)
{
    if (m_core_cfg->is_movie_loop_enabled == value) return;
    m_core_cfg->is_movie_loop_enabled = value;
    movieLoopEnabledChanged(value);
}

// -> .wait_at_movie_end
bool EmuContext::isWaitAtMovieEnd() const
{
    return (bool)m_core_cfg->wait_at_movie_end;
}
void EmuContext::setWaitAtMovieEnd(bool value)
{
    if (m_core_cfg->wait_at_movie_end == value) return;
    m_core_cfg->wait_at_movie_end = value;
    waitAtMovieEndChanged(value);
}

std::future<size_t> EmuContext::startMultiDialog(
    QAnyStringView title, QAnyStringView content, const QList<QString> &choices, QmlCoreMessageTone::Value type)
{
    std::promise<size_t> promise;
    auto future = promise.get_future();

    // registered on the calling thread, so disableGuiDispatch() also cancels dialogs not yet opened
    const int id = registerDialog(
        [promise = std::move(promise)](int result) mutable { promise.set_value(static_cast<size_t>(result)); });
    if (id < 0) return future;
    QMetaObject::invokeMethod(this, [=, this, title = title.toString(), content = content.toString()] {
        openMultiDialog(id, title, content, choices, type);
    });

    return future;
}

std::future<bool> EmuContext::startAskDialog(
    QAnyStringView title, QAnyStringView content, QmlCoreMessageTone::Value type)
{
    std::promise<bool> promise;
    auto future = promise.get_future();

    const int id =
        registerDialog([promise = std::move(promise)](int result) mutable { promise.set_value(result == 1); });
    if (id < 0) return future;
    QMetaObject::invokeMethod(this,
        [=, this, title = title.toString(), content = content.toString()] { openAskDialog(id, title, content, type); });

    return future;
}
std::future<void> EmuContext::startInfoDialog(
    QAnyStringView title, QAnyStringView content, QmlCoreMessageTone::Value type)
{
    std::promise<void> promise;
    auto future = promise.get_future();

    const int id = registerDialog([promise = std::move(promise)](int) mutable { promise.set_value(); });
    if (id < 0) return future;
    QMetaObject::invokeMethod(this, [=, this, title = title.toString(), content = content.toString()] {
        openInfoDialog(id, title, content, type);
    });

    return future;
}

void EmuContext::finishDialog(int id, int result)
{
    std::move_only_function<void(int)> finish;
    {
        std::lock_guard lock(m_gui_dispatch_mutex);
        auto it = m_pending_dialogs.find(id);
        if (it == m_pending_dialogs.end()) return;
        finish = std::move(it->second.finish);
        m_pending_dialogs.erase(it);
    }
    finish(result);
}

// Misc. functions
// ==========================
EmuOptions *EmuContext::options()
{
    return m_options;
}

EmuPaths *EmuContext::paths()
{
    return m_paths;
}

void EmuContext::notifyDisplayFrame()
{
    displayFrame();
}

// Misc. properties
// ==========================

RomManager *EmuContext::romManager()
{
    return m_rom_manager;
}
void EmuContext::setRomManager(RomManager *value)
{
    if (value == m_rom_manager) return;
    m_rom_manager = value;
    romManagerChanged();
}

// Internal utilities
// ==========================

int EmuContext::registerDialog(std::move_only_function<void(int)> finish)
{
    {
        std::lock_guard lock(m_gui_dispatch_mutex);
        if (m_gui_dispatch_enabled)
        {
            const int id = m_next_dialog_id++;
            m_pending_dialogs.emplace(id, PendingDialog{std::move(finish)});
            return id;
        }
    }
    finish(-1);
    return -1;
}

void EmuContext::startDialogForCoreResult(CoreResult result)
{
    using namespace Qt::Literals;

    if (result == CoreResult::Res_Ok) return;

    auto message = QmlCoreResult::messageCpp(QmlCoreResult::from_core(result));
    if (!message.has_value()) return;

    auto [module, error] = message.value();

    auto title = u"%1 Error %2"_s.arg(module, static_cast<int32_t>(result));
    this->startInfoDialog(title, error, QmlCoreMessageTone::Error);
}

// Lua-related state
// ============================================

bool EmuContext::luaApplyControllerInput(int32_t controller, CoreButtons *input)
{
    if (controller < 0 || controller >= 4) return false;

    std::lock_guard lock(m_lua_controller_mutex);
    if (!m_lua_controller_overwrite[controller]) return false;

    *input = m_lua_controller_data[controller];
    m_lua_controller_overwrite[controller] = false;
    return true;
}

void EmuContext::luaStashControllerInput(int32_t controller, const CoreButtons &input)
{
    if (controller < 0 || controller >= 4) return;

    std::lock_guard lock(m_lua_controller_mutex);
    m_lua_last_controller_data[controller] = input;
}

void EmuContext::invokeOnGuiBlocking(const std::function<void()> &fn)
{
    if (QThread::currentThread() == thread())
    {
        bool enabled;
        {
            std::lock_guard lock(m_gui_dispatch_mutex);
            enabled = m_gui_dispatch_enabled;
        }
        if (enabled) fn();
        return;
    }

    // the invocation owns a copy of fn, as disableGuiDispatch() can release this thread before the GUI runs it
    auto invocation = std::make_shared<GuiInvocation>(GuiInvocation{fn, {}});
    auto future = invocation->done.get_future();
    {
        // checked and registered under one lock, so disableGuiDispatch() can't miss this invocation
        std::lock_guard lock(m_gui_dispatch_mutex);
        if (!m_gui_dispatch_enabled) return;
        m_gui_invocations.push_back(invocation);
    }

    QMetaObject::invokeMethod(this, [this, invocation] {
        {
            std::lock_guard lock(m_gui_dispatch_mutex);
            if (invocation->finished) return;
        }
        invocation->fn();

        std::lock_guard lock(m_gui_dispatch_mutex);
        if (invocation->finished) return;
        invocation->finished = true;
        invocation->done.set_value();
        std::erase(m_gui_invocations, invocation);
    });
    // wait() rather than get(): if this object is destroyed first, the queued call is dropped and its promise broken
    future.wait();
}

void EmuContext::emitOnGuiBlocking(const QMetaMethod &signal, const std::function<void()> &emitFn)
{
    // may be stale by the time the GUI runs; a missed or empty emission is harmless
    if (isSignalConnected(signal)) invokeOnGuiBlocking(emitFn);
}

void EmuContext::closePendingRequests()
{
    std::unordered_map<int, PendingDialog> dialogs;
    std::vector<std::shared_ptr<RomListRequest>> romListRequests;
    {
        std::lock_guard lock(m_gui_dispatch_mutex);
        m_gui_dispatch_enabled = false;
        for (const auto &invocation : m_gui_invocations)
        {
            if (invocation->finished) continue;
            invocation->finished = true;
            invocation->done.set_value();
        }
        m_gui_invocations.clear();
        dialogs = std::exchange(m_pending_dialogs, {});
        romListRequests = std::exchange(m_rom_list_requests, {});
    }

    // completed outside the lock, as their continuations may register new requests
    for (auto &[id, dialog] : dialogs) dialog.finish(-1);
    // an empty list makes vr_start_rom() fail with VR_NoMatchingRom
    for (const auto &request : romListRequests) request->complete({});
}

void CoreUtil::clear_plugin_funcs(CoreParams &params)
{
    params.video_process_rdp_list = [](auto...) {};
    params.video_show_cfb = [](auto...) {};
    params.video_vi_status_changed = [](auto...) {};
    params.video_vi_width_changed = [](auto...) {};
    params.video_get_video_size = [](auto...) {};
    params.video_fb_read = [](auto...) {};
    params.video_fb_write = [](auto...) {};
    params.video_fb_get_frame_buffer_info = [](auto...) {};
    params.audio_ai_dacrate_changed = [](auto...) {};
    params.audio_ai_len_changed = [](auto...) {};
    params.audio_ai_read_length = [](auto...) { return 0; };
    params.audio_process_alist = [](auto...) {};
    params.input_controller_command = [](auto...) {};
    params.input_get_keys = [](auto...) {};
    params.input_set_keys = [](auto...) {};
    params.input_read_controller = [](auto...) {};
    params.rsp_do_rsp_cycles = [](auto...) { return 0; };
}
