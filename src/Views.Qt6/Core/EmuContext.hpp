/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <functional>
#include <future>
#include <mutex>
#include <unordered_map>
#include <vector>

#include <QObject>
#include <QPointer>
#include <QMetaMethod>
#include <QQuickItem>
#include <QThreadPool>
#include <QUrl>
#include <qqmlintegration.h>

#include <Core/API.hpp>
#include "Plugins/Plugin.hpp"

#include "CoreEnums.hpp"
#include "RomManager.hpp"
#include "VideoSource.hpp"

class EmuOptions;
class EmuPaths;

/**
 * @brief QML-owned singleton holding the core and related objects.
 *
 * Implemented as a non-singleton, but will throw a tantrum if instantiated more than once.
 */
class EmuContext : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT

    friend class EmuOptions;

    // CoreCtx properties
    Q_PROPERTY(bool launched READ isLaunched NOTIFY launchedChanged)
    Q_PROPERTY(bool paused READ isPaused WRITE setPaused NOTIFY pausedChanged)
    Q_PROPERTY(bool coreExecuting READ isCoreExecuting NOTIFY coreExecutingChanged)
    Q_PROPERTY(bool gsButton READ isGSButton WRITE setGSButton NOTIFY gsButtonChanged)
    Q_PROPERTY(QmlCoreSpeedMode::Value speedMode READ speedMode WRITE setSpeedMode NOTIFY speedModeChanged)
    Q_PROPERTY(QmlCoreVCRTask::Value vcrTask READ vcrTask NOTIFY vcrTaskChanged)

    // CoreCfg properties
    Q_PROPERTY(int32_t speedModifier READ speedModifier WRITE setSpeedModifier NOTIFY speedModifierChanged)
    Q_PROPERTY(bool vcrReadonly READ isVcrReadonly WRITE setVcrReadonly NOTIFY vcrReadonlyChanged)
    Q_PROPERTY(bool vcrOverwriteInPlace READ isVcrOverwriteInPlace WRITE setVcrOverwriteInPlace NOTIFY
            vcrOverwriteInPlaceChanged)
    Q_PROPERTY(bool movieLoopEnabled READ isMovieLoopEnabled WRITE setMovieLoopEnabled NOTIFY movieLoopEnabledChanged)
    Q_PROPERTY(bool waitAtMovieEnd READ isWaitAtMovieEnd WRITE setWaitAtMovieEnd NOTIFY waitAtMovieEndChanged)

    // Auxiliary services
    Q_PROPERTY(RomManager *romManager READ romManager WRITE setRomManager NOTIFY romManagerChanged REQUIRED)

    // extra properties
    Q_PROPERTY(EmuOptions *options READ options)
    Q_PROPERTY(EmuPaths *paths READ paths)
    Q_PROPERTY(int savestateSlotOffset READ savestateSlotOffset NOTIFY savestateSlotOffsetChanged)
  public:
    EmuContext(QQuickItem *parent = nullptr);
    virtual ~EmuContext();

    static EmuContext *instance();

    static Core::CoreCtx *rawContext()
    {
        auto *inst = instance();
        return (inst != nullptr) ? inst->m_core_ctx : nullptr;
    }

    // vr_* functions
    // ==========================

    // -> vr_start_rom
    Q_INVOKABLE void startROM(const QString &path);

    // -> vr_close_rom
    Q_INVOKABLE void closeROM(bool resetVCR = true);

    // -> vr_reset_rom
    Q_INVOKABLE void resetROM(bool resetSaveData, bool stopVCR);

    // -> vr_frame_advance
    Q_INVOKABLE void frameAdvance(size_t frames);

    // -> vr_recompile; UINT32_MAX queues every block
    void recompile(uint32_t addr);

    // -> dbg_disassemble
    std::string disassemble(const Core::CoreDbgCPUState &state);

    // st_* functions
    // ==========================

    int savestateSlotOffset() const { return m_savestate_slot_offset; }
    Q_INVOKABLE void moveSavestateRow(bool down);

    // -> st_do_file (to save slot)
    Q_INVOKABLE void saveSlot(uint32_t index);

    // -> st_do_file
    Q_INVOKABLE void saveFile(const QString &path);

    // -> st_do_file (to load slot)
    Q_INVOKABLE void loadSlot(uint32_t index);

    // -> st_do_file
    Q_INVOKABLE void loadFile(const QString &path);

    /** @brief Receives a savestate job's result and buffer on the thread finishing it. */
    using SavestateCallback = std::function<void(Core::CoreResult result, const std::vector<uint8_t> &buffer)>;

    // -> st_do_file
    void doSavestateFile(
        const std::filesystem::path &path, Core::CoreSTJob job, SavestateCallback callback, bool ignoreWarnings);

    // -> st_do_file (to a slot, counted from 0 across all rows)
    void doSavestateSlot(size_t slot, Core::CoreSTJob job, SavestateCallback callback, bool ignoreWarnings);

    // -> st_do_memory
    void doSavestateMemory(
        std::vector<uint8_t> &&buffer, Core::CoreSTJob job, SavestateCallback callback, bool ignoreWarnings);

    // vcr_* functions
    // ==========================

    // -> vcr_start_playback; Lua scripts pass showErrors = false, as on Windows
    Q_INVOKABLE void vcrStartPlayback(
        const QString &path, const QVariant &author, const QVariant &description, bool showErrors = true);

    // -> vcr_start_recording
    Q_INVOKABLE void vcrStartRecording(
        const QString &path, uint32_t flags, const QString &author, const QString &description);

    // -> vcr_continue_recording
    Q_INVOKABLE void vcrContinueRecording();

    // -> vcr_stop_all
    Q_INVOKABLE void vcrStopAll();

    // -> vcr_write_backup
    Q_INVOKABLE void vcrWriteBackup();

    // vr_* properties
    // ==========================

    // -> vr_get_launched
    bool isLaunched() const;

    // -> vr_get_paused
    bool isPaused() const;
    // -> vr_pause_emu/vr_resume_emu
    void setPaused(bool paused);

    // -> vr_get_core_executing
    bool isCoreExecuting();

    // -> vr_get_gs_button
    bool isGSButton() const;
    // -> vr_set_gs_button
    void setGSButton(bool pressed);

    // -> vr_get_speed_mode
    QmlCoreSpeedMode::Value speedMode() const;
    // -> vr_set_speed_mode
    void setSpeedMode(QmlCoreSpeedMode::Value speedMode);

    QmlCoreVCRTask::Value vcrTask() const;
    // -> vcr_get_path
    std::filesystem::path vcrPath() const;

    // CoreCfg properties
    // ==========================

    // -> .fps_modifier
    int32_t speedModifier() const;
    void setSpeedModifier(int32_t value);

    // -> .vcr_readonly
    bool isVcrReadonly() const;
    void setVcrReadonly(bool value);

    // -> .vcr_overwrite_in_place
    bool isVcrOverwriteInPlace() const;
    void setVcrOverwriteInPlace(bool value);

    // -> .is_movie_loop_enabled
    bool isMovieLoopEnabled() const;
    void setMovieLoopEnabled(bool value);

    // -> .wait_at_movie_end
    bool isWaitAtMovieEnd() const;
    void setWaitAtMovieEnd(bool value);

    // Misc. functions
    // ==========================

    /**
     * @brief Gets the EmuOptions object associated with this context.
     *
     * This contains many config options that don't make sense being in the main object.
     */
    Q_INVOKABLE EmuOptions *options();

    /**
     * @brief Gets the EmuPaths object associated with this context.
     */
    Q_INVOKABLE EmuPaths *paths();

    /**
     * @brief The source of frames from the video plugin, for the display to read on its render thread.
     */
    std::shared_ptr<VideoSource> videoSource() const { return m_video_source; }

    /**
     * @brief Called by the display once per displayed frame while a ROM is running; emits displayFrame().
     */
    void notifyDisplayFrame();

    // Lua-related state
    // ============================================

    /**
     * @brief Queues a controller input override, to be applied by the next `callbacks.input` invocation.
     *
     * Used by Lua scripts (joypad.set).
     */
    void luaSetControllerInput(int32_t controller, Core::CoreButtons keys);

    /**
     * @brief Returns the last controller input observed by the Lua engine for a port (joypad.get).
     */
    Core::CoreButtons luaControllerInput(int32_t controller) const;

    /** @brief Input polls since the emulator context was created; thread-safe (emu.inputcount). */
    uint64_t inputPollCount() const { return m_input_poll_count.load(std::memory_order_relaxed); }

    // GUI thread
    // ============================================

    /**
     * @brief Runs `fn` on the GUI thread and waits for it to finish; callable from any thread.
     * @param fn Must not throw.
     * @return False if the application is closing, in which case `fn` may not have run.
     */
    bool invokeOnGuiBlocking(const std::function<void()> &fn);

    // Dialog service
    // ============================================

    std::future<size_t> startMultiDialog(
        QAnyStringView title, QAnyStringView content, const QList<QString> &choices, QmlCoreMessageTone::Value type);

    std::future<bool> startAskDialog(QAnyStringView title, QAnyStringView content, QmlCoreMessageTone::Value type);
    std::future<void> startInfoDialog(QAnyStringView title, QAnyStringView content, QmlCoreMessageTone::Value type);

    Q_INVOKABLE void finishDialog(int id, int result);

    // Misc. properties
    // ==========================

    RomManager *romManager();
    void setRomManager(RomManager *value);

    // Misc. overrides
    // ==========================

    bool eventFilter(QObject *watched, QEvent *event) override;

  signals:

    // vr_* properties
    // ==========================

    // -> callbacks.emu_launched_changed
    void launchedChanged(bool value);

    // -> callbacks.emu_paused_changed
    void pausedChanged(bool value);

    // -> callbacks.core_executing_changed
    void coreExecutingChanged(bool value);

    // -> set_gs_button() called
    void gsButtonChanged(bool value);

    // -> set_speed_mode() called
    void speedModeChanged(QmlCoreSpeedMode::Value value);

    // -> callbacks.task_changed
    void vcrTaskChanged(QmlCoreVCRTask::Value value);

    // CoreCfg properties
    // ==========================

    // -> .fps_modifier changed
    void speedModifierChanged(int32_t value);

    // -> .is_movie_loop_enabled
    void movieLoopEnabledChanged(bool value);

    // -> .vcr_readonly
    void vcrReadonlyChanged(bool value);

    // -> .vcr_overwrite_in_place
    void vcrOverwriteInPlaceChanged(bool value);

    // -> .wait_at_movie_end
    void waitAtMovieEndChanged(bool value);

    // Lua signals
    // ==========================

    // -> callbacks.vi
    void newVI();

    // -> callbacks.input
    void overrideInput(int32_t index);

    // -> callbacks.interval
    void interval();

    // -> callbacks.save_state
    void stateSaved();

    // -> callbacks.load_state
    void stateLoaded();

    // -> callbacks.reset
    void emuReset();

    // -> callbacks.play_movie
    void moviePlayed();

    // -> callbacks.stop_movie
    void movieStopped();

    // -> callbacks.emu_launched_changed(true); the core waits for handlers, so scripts restart before it runs
    void emuLaunched();

    // -> callbacks.emu_launched_changed(true), after emuLaunched; the core waits for handlers, so the scripts that
    // emuLaunched restarted finish their top level before it runs
    void scriptsRestored();

    // -> callbacks.emu_stopping; the core waits for handlers, so scripts stop before it does
    void emuStopping();

    /**
     * @brief Emitted once per displayed frame while a ROM is running.
     */
    void displayFrame();

    // extra properties
    // ==========================

    void romManagerChanged();
    void savestateSlotOffsetChanged();

    // Graphics signals
    // ============================================

    /**
     * @brief Requests that the window be resized (when the emulator is open).
     *
     * @param width The requested width.
     * @param height The requested height.
     */
    void gfxRequestSize(uint32_t width, uint32_t height);

    // Dialog service
    // ============================================

    /**
     * @brief Opens a multiple-choice dialog.
     *
     * @param id The dialog request ID.
     * @param title The dialog's title.
     * @param content The dialog's content text.
     * @param choices A list of choices to use for the bottom buttons.
     * @param type The dialog's type. Used to display an icon next to the text.
     */
    void openMultiDialog(
        int id, QString title, QString content, const QList<QString> &choices, QmlCoreMessageTone::Value type);

    /**
     * @brief Opens a yes/no dialog.
     *
     * @param id The dialog request ID.
     * @param title The dialog's title.
     * @param content The dialog's content text.
     * @param type The dialog's type. Used to display an icon next to the text.
     */
    void openAskDialog(int id, QString title, QString content, QmlCoreMessageTone::Value type);

    /**
     * @brief Opens an info dialog.
     *
     * @param id The dialog request ID.
     * @param title The dialog's title.
     * @param content The dialog's content text.
     * @param type The dialog's type. Used to display an icon next to the text.
     */
    void openInfoDialog(int id, QString title, QString content, QmlCoreMessageTone::Value type);

  protected:
  private:
    // Set once the application quit has been postponed to close the ROM first; only touched on the GUI thread.
    bool m_quit_after_close{false};

    /** @brief Registers a dialog from any thread; if dispatch is disabled, finishes it with -1 and returns -1. */
    int registerDialog(std::move_only_function<void(int)> finish);
    void startDialogForCoreResult(Core::CoreResult result);
    void queueSavestateJob(const std::filesystem::path &path, Core::CoreSTJob job);
    Core::CoreSTCallback toCoreCallback(SavestateCallback callback);
    void queueSavestateSlotJob(uint32_t index, Core::CoreSTJob job);
    int m_savestate_slot_offset = 0;

    // Lua-related state
    // ============================================

    /** @brief Applies a pending Lua controller input override on the core thread (see luaSetControllerInput()). */
    bool luaApplyControllerInput(int32_t controller, Core::CoreButtons *input);
    /** @brief Stashes the current controller input for Lua scripts (see luaControllerInput()). */
    void luaStashControllerInput(int32_t controller, const Core::CoreButtons &input);
    /** @brief Like invokeOnGuiBlocking(), but skips the round trip if `signal` has no receivers. */
    void emitOnGuiBlocking(const QMetaMethod &signal, const std::function<void()> &emitFn);
    /** @brief Releases all pending GUI requests (blocking calls, dialogs, ROM list) and refuses new ones. */
    void closePendingRequests();

    Core::CoreCfg *m_core_cfg;
    Core::CoreParams *m_core_params;
    Core::CoreCtx *m_core_ctx;

    // locked while the video plugin is loaded or unloaded, see VideoSource
    std::shared_ptr<VideoSource> m_video_source;

    // Lua controller overrides (joypad.set), protected against the core thread
    mutable std::mutex m_lua_controller_mutex;
    Core::CoreButtons m_lua_controller_data[4]{};
    bool m_lua_controller_overwrite[4]{};
    Core::CoreButtons m_lua_last_controller_data[4]{};
    std::atomic<uint64_t> m_input_poll_count{0};

    std::optional<PluginSet> m_plugins;
    M64RRSpec::PtrVerticalInterrupt m_fn_vertical_interrupt{};

    QPointer<RomManager> m_rom_manager;

    EmuOptions *m_options;
    EmuPaths *m_paths;

    struct PendingDialog
    {
        std::move_only_function<void(int)> finish;
    };

    struct GuiInvocation
    {
        std::function<void()> fn;
        // whether fn ran
        std::promise<bool> done;
        // set by whichever of the GUI thread or disableGuiDispatch() completes `done` first
        bool finished{};
    };

    struct RomListRequest
    {
        std::promise<RomManager::RomList> promise;
        std::atomic_flag finished;

        /** @brief Fulfils the request unless it was already fulfilled. */
        void complete(const RomManager::RomList &list)
        {
            if (!finished.test_and_set()) promise.set_value(list);
        }
    };

    // runs this object's background tasks; waited for on destruction, as the tasks use this object
    QThreadPool m_task_pool;

    // guards the fields below, which other threads read and write
    std::mutex m_gui_dispatch_mutex;
    bool m_gui_dispatch_enabled{true};
    std::vector<std::shared_ptr<GuiInvocation>> m_gui_invocations;
    std::unordered_map<int, PendingDialog> m_pending_dialogs;
    int m_next_dialog_id = 0;
    std::vector<std::shared_ptr<RomListRequest>> m_rom_list_requests;
};

/**
 * @brief Qt bindings for parts of CoreCfg that are only used for configuration.
 */
class EmuOptions : public QObject
{
    Q_OBJECT
    QML_ANONYMOUS

    Q_PROPERTY(int coreType READ coreType WRITE setCoreType NOTIFY coreTypeChanged)
    Q_PROPERTY(bool stUndoLoad READ stUndoLoad WRITE setStUndoLoad NOTIFY stUndoLoadChanged)
    Q_PROPERTY(int maxLag READ maxLag WRITE setMaxLag NOTIFY maxLagChanged)
    Q_PROPERTY(bool wiiVCEmulation READ wiiVCEmulation WRITE setWiiVCEmulation NOTIFY wiiVCEmulationChanged)
    Q_PROPERTY(bool rcpLagEmulation READ rcpLagEmulation WRITE setRcpLagEmulation NOTIFY rcpLagEmulationChanged)
    Q_PROPERTY(double cpuCF READ cpuCF WRITE setCpuCF NOTIFY cpuCFChanged)
    Q_PROPERTY(double rcpLagFactor READ rcpLagFactor WRITE setRcpLagFactor NOTIFY rcpLagFactorChanged)
    Q_PROPERTY(bool floatExceptionEmulation READ floatExceptionEmulation WRITE setFloatExceptionEmulation NOTIFY
            floatExceptionEmulationChanged)
    Q_PROPERTY(bool useSummercart READ useSummercart WRITE setUseSummercart NOTIFY useSummercartChanged)
    Q_PROPERTY(bool stScreenshot READ stScreenshot WRITE setStScreenshot NOTIFY stScreenshotChanged)
    Q_PROPERTY(bool stLZ4 READ stLZ4 WRITE setStLz4 NOTIFY stLZ4Changed)
    Q_PROPERTY(int romCacheSize READ romCacheSize WRITE setRomCacheSize NOTIFY romCacheSizeChanged)
    Q_PROPERTY(bool audioDelayEnabled READ audioDelayEnabled WRITE setAudioDelayEnabled NOTIFY audioDelayEnabledChanged)
    Q_PROPERTY(bool compiledJumpEnabled READ compiledJumpEnabled WRITE setCompiledJumpEnabled NOTIFY
            compiledJumpEnabledChanged)
    Q_PROPERTY(bool ceqsNaNAccurate READ ceqsNaNAccurate WRITE setCeqsNaNAccurate NOTIFY ceqsNaNAccurateChanged)
    Q_PROPERTY(bool accurateRDPCompletion READ accurateRDPCompletion WRITE setAccurateRdpCompletion NOTIFY
            accurateRDPCompletionChanged)
    Q_PROPERTY(bool vcrBackups READ vcrBackups WRITE setVcrBackups NOTIFY vcrBackupsChanged)
    Q_PROPERTY(bool vcrAdjustSettingsForSync READ vcrAdjustSettingsForSync WRITE setVcrAdjustSettingsForSync NOTIFY
            vcrAdjustSettingsForSyncChanged)
    Q_PROPERTY(bool vcrWriteExtendedFormat READ vcrWriteExtendedFormat WRITE setVcrWriteExtendedFormat NOTIFY
            vcrWriteExtendedFormatChanged)
  public:
    EmuOptions(EmuContext *parent) : QObject(parent), m_context(parent) {}

    int coreType() { return m_context->m_core_cfg->core_type; }
    void setCoreType(int value)
    {
        if (value == m_context->m_core_cfg->core_type) return;
        m_context->m_core_cfg->core_type = value;
        coreTypeChanged();
    }
    bool stUndoLoad() { return m_context->m_core_cfg->st_undo_load; }
    void setStUndoLoad(bool value)
    {
        if (value == m_context->m_core_cfg->st_undo_load) return;
        m_context->m_core_cfg->st_undo_load = value;
        stUndoLoadChanged();
    }
    int maxLag() { return m_context->m_core_cfg->max_lag; }
    void setMaxLag(int value)
    {
        if (value == m_context->m_core_cfg->max_lag) return;
        m_context->m_core_cfg->max_lag = value;
        maxLagChanged();
    }
    bool wiiVCEmulation() { return m_context->m_core_cfg->wii_vc_emulation; }
    void setWiiVCEmulation(bool value)
    {
        if (value == m_context->m_core_cfg->wii_vc_emulation) return;
        m_context->m_core_cfg->wii_vc_emulation = value;
        wiiVCEmulationChanged();
    }
    bool rcpLagEmulation() { return m_context->m_core_cfg->rcp_lag_emulation; }
    void setRcpLagEmulation(bool value)
    {
        if (value == m_context->m_core_cfg->rcp_lag_emulation) return;
        m_context->m_core_cfg->rcp_lag_emulation = value;
        rcpLagEmulationChanged();
    }
    double cpuCF() { return m_context->m_core_cfg->cpu_cf; }
    void setCpuCF(double value)
    {
        if (value == m_context->m_core_cfg->cpu_cf) return;
        m_context->m_core_cfg->cpu_cf = value;
        cpuCFChanged();
    }
    double rcpLagFactor() { return m_context->m_core_cfg->rcp_lag_factor; }
    void setRcpLagFactor(double value)
    {
        if (value == m_context->m_core_cfg->rcp_lag_factor) return;
        m_context->m_core_cfg->rcp_lag_factor = value;
        rcpLagFactorChanged();
    }
    bool floatExceptionEmulation() { return m_context->m_core_cfg->float_exception_emulation; }
    void setFloatExceptionEmulation(bool value)
    {
        if (value == m_context->m_core_cfg->float_exception_emulation) return;
        m_context->m_core_cfg->float_exception_emulation = value;
        floatExceptionEmulationChanged();
    }
    bool useSummercart() { return m_context->m_core_cfg->use_summercart; }
    void setUseSummercart(bool value)
    {
        if (value == m_context->m_core_cfg->use_summercart) return;
        m_context->m_core_cfg->use_summercart = value;
        useSummercartChanged();
    }
    bool stScreenshot() { return m_context->m_core_cfg->st_screenshot; }
    void setStScreenshot(bool value)
    {
        if (value == m_context->m_core_cfg->st_screenshot) return;
        m_context->m_core_cfg->st_screenshot = value;
        stScreenshotChanged();
    }
    bool stLZ4() { return m_context->m_core_cfg->st_lz4; }
    void setStLz4(bool value)
    {
        if (value == m_context->m_core_cfg->st_lz4) return;
        m_context->m_core_cfg->st_lz4 = value;
        stLZ4Changed();
    }
    int romCacheSize() { return m_context->m_core_cfg->rom_cache_size; }
    void setRomCacheSize(int value)
    {
        if (value == m_context->m_core_cfg->rom_cache_size) return;
        m_context->m_core_cfg->rom_cache_size = value;
        romCacheSizeChanged();
    }
    bool audioDelayEnabled() { return m_context->m_core_cfg->is_audio_delay_enabled; }
    void setAudioDelayEnabled(bool value)
    {
        if (value == m_context->m_core_cfg->is_audio_delay_enabled) return;
        m_context->m_core_cfg->is_audio_delay_enabled = value;
        audioDelayEnabledChanged();
    }
    bool compiledJumpEnabled() { return m_context->m_core_cfg->is_compiled_jump_enabled; }
    void setCompiledJumpEnabled(bool value)
    {
        if (value == m_context->m_core_cfg->is_compiled_jump_enabled) return;
        m_context->m_core_cfg->is_compiled_jump_enabled = value;
        compiledJumpEnabledChanged();
    }
    bool ceqsNaNAccurate() { return m_context->m_core_cfg->c_eq_s_nan_accurate; }
    void setCeqsNaNAccurate(bool value)
    {
        if (value == m_context->m_core_cfg->c_eq_s_nan_accurate) return;
        m_context->m_core_cfg->c_eq_s_nan_accurate = value;
        ceqsNaNAccurateChanged();
    }
    bool accurateRDPCompletion() { return m_context->m_core_cfg->accurate_rdp_completion; }
    void setAccurateRdpCompletion(bool value)
    {
        if (value == m_context->m_core_cfg->accurate_rdp_completion) return;
        m_context->m_core_cfg->accurate_rdp_completion = value;
        accurateRDPCompletionChanged();
    }
    bool vcrBackups() { return m_context->m_core_cfg->vcr_backups; }
    void setVcrBackups(bool value)
    {
        if (value == m_context->m_core_cfg->vcr_backups) return;
        m_context->m_core_cfg->vcr_backups = value;
        vcrBackupsChanged();
    }
    bool vcrAdjustSettingsForSync() { return m_context->m_core_cfg->vcr_adjust_settings_for_sync; }
    void setVcrAdjustSettingsForSync(bool value)
    {
        if (value == m_context->m_core_cfg->vcr_adjust_settings_for_sync) return;
        m_context->m_core_cfg->vcr_adjust_settings_for_sync = value;
        vcrAdjustSettingsForSyncChanged();
    }
    bool vcrWriteExtendedFormat() { return m_context->m_core_cfg->vcr_write_extended_format; }
    void setVcrWriteExtendedFormat(bool value)
    {
        if (value == m_context->m_core_cfg->vcr_write_extended_format) return;
        m_context->m_core_cfg->vcr_write_extended_format = value;
        vcrWriteExtendedFormatChanged();
    }
  signals:
    int coreTypeChanged();
    bool stUndoLoadChanged();
    int maxLagChanged();
    bool wiiVCEmulationChanged();
    bool rcpLagEmulationChanged();
    double cpuCFChanged();
    double rcpLagFactorChanged();
    bool floatExceptionEmulationChanged();
    bool useSummercartChanged();
    bool stScreenshotChanged();
    bool stLZ4Changed();
    int romCacheSizeChanged();
    bool audioDelayEnabledChanged();
    bool compiledJumpEnabledChanged();
    bool ceqsNaNAccurateChanged();
    bool accurateRDPCompletionChanged();
    bool vcrBackupsChanged();
    bool vcrAdjustSettingsForSyncChanged();
    bool vcrWriteExtendedFormatChanged();
    bool vcrResetRecordingEnabledChanged();

  private:
    EmuContext *m_context;
};

/**
 * @brief Qt bindings for various paths that must be exposed to the core.
 */
class EmuPaths : public QObject
{
    Q_OBJECT
    QML_ANONYMOUS

    Q_PROPERTY(QString saveDir READ saveDir WRITE setSaveDir NOTIFY saveDirChanged)
    Q_PROPERTY(QString screenshotDir READ screenshotDir WRITE setScreenshotDir NOTIFY screenshotDirChanged)
    Q_PROPERTY(QString backupDir READ backupDir WRITE setBackupDir NOTIFY backupDirChanged)
  public:
    EmuPaths(QObject *parent = nullptr) : QObject(parent) {}
    virtual ~EmuPaths() {}

    QString saveDir() const { return QString(m_save_dir.u16string()); }
    QString screenshotDir() const { return QString(m_screenshot_dir.u16string()); }
    QString backupDir() const { return QString(m_backup_dir.u16string()); }

    std::filesystem::path saveDirStdPath() const { return m_save_dir; }
    std::filesystem::path screenshotDirStdPath() const { return m_screenshot_dir; }
    std::filesystem::path backupDirStdPath() const { return m_backup_dir; }

    void setSaveDir(const QString &value)
    {
        if (value.toStdU16String() == m_save_dir) return;
        m_save_dir = value.toStdU16String();
        saveDirChanged();
    }
    void setScreenshotDir(const QString &value)
    {
        if (value.toStdU16String() == m_screenshot_dir) return;
        m_screenshot_dir = value.toStdU16String();
        screenshotDirChanged();
    }
    void setBackupDir(const QString &value)
    {
        if (value.toStdU16String() == m_backup_dir) return;
        m_backup_dir = value.toStdU16String();
        backupDirChanged();
    }
  signals:
    void romDirChanged();
    void saveDirChanged();
    void screenshotDirChanged();
    void backupDirChanged();

  private:
    std::filesystem::path m_save_dir;
    std::filesystem::path m_screenshot_dir;
    std::filesystem::path m_backup_dir;
};

/**
 * @brief Utility functions directly related to the core.
 */
namespace CoreUtil
{
/**
 * @brief Clears all the plugin callbacks in a `CoreParams`.
 */
void clearPluginFuncs(Core::CoreParams &params);
} // namespace CoreUtil
