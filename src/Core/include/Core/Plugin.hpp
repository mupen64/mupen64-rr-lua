/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/*
 * Describes the M64RR plugin specification. This specification is volatile, with no compatibility guarantees across
 * Mupen64 versions or C++ ABIs.
 */

#pragma once

#ifndef __cplusplus
#error "The M64RR specification is only for C++"
#endif

#include <Core/Types.hpp>
#include <Core/Graphics.hpp>

#if defined(_WIN32)
#define EXPORT __declspec(dllexport)
#define CALL __cdecl

#include <windows.h>

#elif defined(__linux__)
#define EXPORT
#define CALL
#else
#error "Unsupported platform"
#endif

#ifdef MUPEN64RR_BUILD_QT6
#include <QQuickWindow>
#endif

namespace M64RRSpec
{
extern "C"
{
    /**
     * \brief Represents the platform the plugin is running on.
     */
    enum class Platform : uint8_t
    {
        Windows,
        Qt6,
    };

    struct WindowHandle
    {
        void *ptr1;
        void *ptr2;

        WindowHandle()
        {
            ptr1 = nullptr;
            ptr2 = nullptr;
        }

#ifdef MUPEN64RR_BUILD_WIN32
        WindowHandle(HWND hwnd) : ptr1(reinterpret_cast<void *>(hwnd)), ptr2(nullptr) {}
        HWND hwnd() const { return reinterpret_cast<HWND>(ptr1); }
#endif
#ifdef MUPEN64RR_BUILD_QT6
        WindowHandle(QQuickWindow *window) : ptr1(window), ptr2(nullptr) {}
        QQuickWindow *qt_window() const { return (QQuickWindow *)ptr1; }
#endif
    };

    /**
     * \brief Represents a plugin type.
     */
    enum class PluginType : uint8_t
    {
        Video,
        Audio,
        Input,
        RSP,
    };

    struct PluginMetadata
    {
        PluginType type;
        char name[128];
        char description[1024];
    };

    /**
     * \brief Represents the emulator context provided to the plugin.
     */
    struct PluginInit
    {
        Platform platform;
        WindowHandle main_window;

        // TODO: just a CoreCtx pointer instead...

        uint8_t *rom;
        uint8_t *rdram;
        uint8_t *dmem;
        uint8_t *imem;

        Core::CoreRDRAMReg *rdram_register;
        Core::CoreMIPSReg *mi_register;
        Core::CorePIReg *pi_register;
        Core::CoreSPReg *sp_register;
        Core::CoreRSPReg *rsp_register;
        Core::CoreSIReg *si_register;
        Core::CoreVIReg *vi_register;
        Core::CoreRIReg *ri_register;
        Core::CoreAIReg *ai_register;
        Core::CoreDPCReg *dpc_register;
        Core::CoreDPSReg *dps_register;

        /**
         * \brief Logs the specified message at the trace level.
         */
        void (*log_trace)(const char *);

        /**
         * \brief Logs the specified message at the info level.
         */
        void (*log_info)(const char *);

        /**
         * \brief Logs the specified message at the warning level.
         */
        void (*log_warn)(const char *);

        /**
         * \brief Logs the specified message at the error level.
         */
        void (*log_error)(const char *);

        /**
         * \brief Gets the effective speed mode.
         * \return The current effective speed mode.
         */
        Core::CoreSpeedMode (*get_effective_speed_mode)();

        /**
         * @brief Gets the path to the configuration directory, as a UTF-8 string.
         *
         * Writes the path to the configuration directory to `data`, provided that there is
         * enough space for path and terminating null character (up to `len`). Returns the
         * number of characters written (including the terminating null), or 0 if the buffer
         * wasn't big enough.
         *
         * If `data` is null, returns the expected size of the buffer.
         */
        size_t (*config_path)(char *data, size_t len);

        /**
         * \brief Counter for RCP work in an arbitrary unit, ideally proportional to real-time lag per unit.
         */
        size_t *rcp_counter;

        /**
         * \brief Requests the main window to asynchronously resize to the specified width and height.
         * \param width The desired width of the window.
         * \param height The desired height of the window.
         */
        void (*request_size)(uint32_t width, uint32_t height);

        /**
         * \brief Notifies the host that input was applied for a controller.
         * \param controller_index The index of the controller that received the input.
         * \param buttons The input that was applied to the controller.
         */
        void (*apply_input)(uint8_t controller_index, Core::CoreButtons buttons);

        PluginInit() = default;
        PluginInit(const PluginInit &) = delete;
        PluginInit &operator=(const PluginInit &) = delete;
    };

    /**
     * \brief Represents an event related to the plugin.
     */
    union Event {
        enum class Type : uint8_t
        {
            // The plugin is being initialized.
            // This event may be sent multiple times, and it's recommended to only store the init pointer when handling
            // this event. The valid field is `initiate`.
            Initiate,

            // The plugin is being shut down. There will be no more calls to it after this event.
            Shutdown,

            // The plugin is being asked to provide the controller configuration.
            InitializeControllers,

            // The plugin is being provided with function to initialize graphics APIs.
            InitializeDisplay,

            // Emulation has started.
            RomOpened,

            // Emulation has stopped.
            RomClosed,
        };

        struct InitiateEvent
        {
            Type type;
            PluginInit *init;
        };

        struct InitializeControllersEvent
        {
            Type type;
            // Write into these controllers to configure them.
            Core::CoreController *controllers; // [4]
        };

        struct InitializeDisplayEvent
        {
            Type type;
            // A pointer to a function table containing the windowing API functions.
            const WindowingAPI *wsi;
        };

        // The type of the event.
        Type type;

        // The initiate event details. Only valid when `type` is `Initiate`.
        InitiateEvent initiate;

        // The initialize-controllers event details. Only valid when `type` is `InitializeControllers`.
        InitializeControllersEvent initialize_controllers;

        // The initialize-display event details. Only valid when `type` is `InitializeDisplay`.
        InitializeDisplayEvent initialize_display;
    };

    typedef void(CALL *PtrGetMetadata)(PluginMetadata *metadata);
    typedef void(CALL *PtrProcessEvent)(Event event);

    // Win32-specific methods
    typedef void(CALL *PtrShowConfig)(WindowHandle parent_window);
    typedef void(CALL *PtrGetWindows)(WindowHandle *windows, size_t *count);

    typedef void(CALL *PtrProcessRDPList)();
    typedef void(CALL *PtrReadVideo)(void *buffer, int32_t *width, int32_t *height);
    typedef uint64_t(CALL *PtrGetVideoSequence)();
    typedef void(CALL *PtrVerticalInterrupt)();

    typedef void(CALL *PtrFBRead)(uint32_t addr);
    typedef void(CALL *PtrFBWrite)(uint32_t addr, uint32_t size);
    typedef void(CALL *PtrFBGetFrameBufferInfo)(Core::CoreFBInfo info[6]);

    typedef void(CALL *PtrAIDacrateChanged)(Core::CoreSystemType system_type);
    typedef void(CALL *PtrAILenChanged)();

    typedef void(CALL *PtrGetKeys)(int32_t index, Core::CoreButtons *buttons);
    typedef void(CALL *PtrSetKeys)(int32_t index, Core::CoreButtons buttons);
    typedef void(CALL *PtrReadController)(int32_t controller, unsigned char *command);

    typedef uint32_t(CALL *PtrDoRSPCycles)(uint32_t);
};

} // namespace M64RRSpec

#ifdef PLUGIN_WITH_CALLBACKS

#ifdef PLUGIN_NAMESPACE
namespace PLUGIN_NAMESPACE
{
#else
namespace M64RRSpec
{
extern "C"
{
#endif
// ReSharper disable CppInconsistentNaming

/**
 * \brief Retrieves the plugin metadata. Always called before any other plugin function.
 * \param metadata The plugin metadata to be filled in.
 */
EXPORT void CALL M64RRGetMetadata(::M64RRSpec::PluginMetadata *metadata);

/**
 * \brief Notifies the plugin of an event.
 * \param event The event.
 */
EXPORT void CALL M64RRProcessEvent(::M64RRSpec::Event event);

/**
 * \brief Shows the configuration window.
 * \param parent_window The parent window handle.
 */
EXPORT void CALL M64RRShowConfig(::M64RRSpec::WindowHandle parent_window);

/**
 * \brief Retrieves all active windows that belong to the plugin.
 * Implementation isn't required on non-Windows platforms.
 * \param windows The array of window handles to be filled in. Must be of element count `count`. If `nullptr`, the
 * window handles will not be filled in.
 * \param count The number of active windows. If `nullptr`, the number of active windows will not be returned.
 */
EXPORT void CALL M64RRGetWindows(::M64RRSpec::WindowHandle *windows, size_t *count);

// ---

/**
 * \brief Processes low-level display lists.
 * \note This should only be implemented for LLE graphics plugins.
 */
EXPORT void CALL M64RRProcessRDPList(void);

/**
 * \brief Reads video data.
 * \param buffer The destination for the latest frame. Pass `nullptr` to query dimensions without requesting pixels.
 * \param width The width of the video. Can be `nullptr`.
 * \param height The height of the video. Can be `nullptr`.
 */
EXPORT void CALL M64RRReadVideo(void *buffer, int32_t *width, int32_t *height);

/**
 * \brief Gets a number that changes whenever the frame `M64RRReadVideo` would return changes.
 * \note Lets the frontend skip reading back unchanged frames and tell frames produced after a point in time (e.g. a
 * savestate load) apart from older ones.
 * \threadsafe This function is thread-safe.
 */
EXPORT uint64_t CALL M64RRGetVideoSequence(void);

/**
 * \brief Called on VI.
 */
EXPORT void CALL M64RRVerticalInterrupt(void);

/**
 * \brief Notifies the plugin of a framebuffer read.
 * \param addr The address being read.
 */
EXPORT void CALL M64RRFBRead(uint32_t addr);

/**
 * \brief Notifies the plugin of a framebuffer write.
 * \param addr The address being written.
 * \param size The size of the write in bytes.
 */
EXPORT void CALL M64RRFBWrite(uint32_t addr, uint32_t size);

/**
 * \brief Retrieves information about up to six framebuffers.
 * \param info The array to receive framebuffer information.
 */
EXPORT void CALL M64RRFBGetFrameBufferInfo(::Core::CoreFBInfo info[6]);

/**
 * \brief Called when the audio DAC rate changes.
 * \param system_type The system type.
 */
EXPORT void CALL M64RRAIDacrateChanged(::Core::CoreSystemType system_type);

/**
 * \brief Called when the audio length changes.
 */
EXPORT void CALL M64RRAILenChanged(void);

// ---

/**
 * \brief Reads inputs for the specified controller.
 * \param controller The controller index.
 * \param keys The buttons to be filled in.
 */
EXPORT void CALL M64RRGetKeys(int32_t index, ::Core::CoreButtons *buttons);

/**
 * \brief Notifies the plugin that the keys for the specified controller have changed.
 * \param controller The controller index.
 * \param keys The buttons to be set.
 */
EXPORT void CALL M64RRSetKeys(int32_t index, ::Core::CoreButtons buttons);

/**
 * \brief Notifies the plugin of a controller command.
 * \param controller The controller index.
 * \param command The controller command.
 */
EXPORT void CALL M64RRReadController(int32_t controller, unsigned char *command);

// ---

/**
 * \brief Advances the RSP.
 * \param cycles The number of RSP cycles to do.
 */
EXPORT uint32_t CALL M64RRDoRSPCycles(uint32_t cycles);

// ReSharper restore CppInconsistentNaming
}

#ifndef PLUGIN_NAMESPACE
} // namespace M64RRSpec
#endif

#endif

// #undef EXPORT
// #undef CALL
