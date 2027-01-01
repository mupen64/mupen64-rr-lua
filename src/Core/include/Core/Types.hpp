/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

// ReSharper disable CppInconsistentNaming
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace Core
{
/**
 * An enum containing results that can be returned by the core.
 */
enum class CoreResult
{

    // Generic
    // ==========================================

    // The operation completed successfully
    Res_Ok,

    // The operation was cancelled by the user
    Res_Cancelled,

    // VCR
    // ==========================================

    // The provided data has an invalid format
    VCR_InvalidFormat,
    // The provided file is inaccessible or does not exist
    VCR_BadFile,
    // The cheat data couldn't be written to disk
    VCR_CheatWriteFailed,
    // The controller configuration is invalid
    VCR_InvalidControllers,
    // The movie's savestate is missing or invalid
    VCR_InvalidSavestate,
    // The resulting frame is outside the bounds of the movie
    VCR_InvalidFrame,
    // There is no rom which matches this movie
    VCR_NoMatchingRom,
    // The VCR engine is idle, but must be active to complete this operation
    VCR_Idle,
    // The provided freeze buffer is not from the currently active movie
    VCR_NotFromThisMovie,
    // The movie's version is invalid
    VCR_InvalidVersion,
    // The operation requires a playback or recording task
    VCR_NeedsPlaybackOrRecording,
    // The operation requires a playback task
    VCR_NeedsPlayback,
    // The provided start type is invalid.
    VCR_InvalidStartType,
    // Another warp modify operation is already running
    VCR_WarpModifyAlreadyRunning,
    // Warp modifications can only be performed during recording
    VCR_WarpModifyNeedsRecordingTask,
    // The provided input buffer is empty
    VCR_WarpModifyEmptyInputBuffer,
    // The seek operation could not be initiated due to a savestate not being loaded successfully
    VCR_SeekSavestateLoadFailed,
    // The seek operation can't be initiated because the seek savestate interval is 0
    VCR_SeekSavestateIntervalZero,
    // The seek string is malformed
    VCR_SeekStringMalformed,

    // VR
    // ==========================================

    // Couldn't find a rom matching the provided movie
    VR_NoMatchingRom,
    // An error occured during plugin loading
    VR_PluginError,
    // The ROM or alternative rom source is invalid
    VR_RomInvalid,
    // The emulator isn't running yet
    VR_NotRunning,
    // Failed to open core streams
    VR_FileOpenFailed,

    // Savestates
    // ==========================================

    // The core isn't launched
    ST_CoreNotLaunched,
    // The savestate file wasn't found
    ST_NotFound,
    // The savestate couldn't be written to disk
    ST_FileWriteError,
    // Couldn't decompress the savestate
    ST_DecompressionError,
    // The event queue was too long
    ST_EventQueueTooLong,
    // The CPU registers contained invalid values
    ST_InvalidRegisters,

    // Plugins
    // ==========================================

    // The plugin library couldn't be loaded
    Pl_LoadLibraryFailed,
    // The plugin doesn't export a GetDllInfo function
    Pl_NoGetDllInfo,

    // Init
    // ==========================================

    // The core params are missing a critical component.
    IN_MissingComponent,
};

/**
 * \brief Represents an extension for a controller.
 */
enum class CoreControllerExtension : int32_t
{
    None = 1,
    Mempak = 2,
    Rumblepak = 3,
    Transferpak = 4,
    Raw = 5
};

/**
 * \brief Describes a controller.
 */
struct CoreController
{
    int32_t present;
    int32_t raw;
    CoreControllerExtension plugin;
};

/**
 * \brief Describes framebuffer information.
 */
struct CoreFBInfo
{
    uint32_t addr;
    uint32_t size;
    uint32_t width;
    uint32_t height;
};

/**
 * \brief Represents a controller state.
 */
union CoreButtons {
    uint32_t value;

    struct
    {
        unsigned dr : 1;
        unsigned dl : 1;
        unsigned dd : 1;
        unsigned du : 1;
        unsigned start : 1;
        unsigned z : 1;
        unsigned b : 1;
        unsigned a : 1;
        unsigned cr : 1;
        unsigned cl : 1;
        unsigned cd : 1;
        unsigned cu : 1;
        unsigned r : 1;
        unsigned l : 1;
        unsigned reserved_1 : 1;
        unsigned reserved_2 : 1;
        signed x : 8;
        signed y : 8;
    };
};

inline bool operator==(const CoreButtons &lhs, const CoreButtons &rhs)
{
    return lhs.value == rhs.value;
}

/**
 * \brief The speed mode of the core.
 */
enum class CoreSpeedMode
{
    /**
     * \brief Normal speed mode. The speed cap is affected by the FPS modifier.
     */
    Normal = 0,

    /**
     * \brief Fast forward speed mode. The speed cap is not affected by the FPS modifier.
     */
    FastForward = 1,

    /**
     * \brief Ultra fast forward speed mode. The speed cap is not affected by the FPS modifier.
     * Achieves maximum performance by unconditionally skipping certain aspects of emulation, like audio.
     * May affect video or audio fidelity.
     */
    UltraFastForward = 2
};

struct CoreCfg
{
    /// <summary>
    /// Statistic - Amount of state loads during recording
    /// </summary>
    uint64_t total_rerecords;

    /// <summary>
    /// Statistic - Amount of emulated frames
    /// </summary>
    uint64_t total_frames;

    /// <summary>
    /// The currently selected core type
    /// <para/>
    /// 0 - Cached Interpreter
    /// 1 - Dynamic Recompiler (treated as 0 in builds without `MUPEN64RR_ENABLE_DYNAREC`)
    /// 2 - Pure Interpreter
    /// </summary>
#ifdef MUPEN64RR_ENABLE_DYNAREC
    int32_t core_type = 1;
#else
    int32_t core_type = 0;
#endif

    /// <summary>
    /// The target FPS modifier as a percentage
    /// <para/>
    /// (100 = default)
    /// </summary>
    int32_t fps_modifier = 100;

    /// <summary>
    /// Maximum number of entries into the rom cache
    /// <para/>
    /// 0 = disabled
    /// </summary>
    int32_t rom_cache_size;

    /// <summary>
    /// Saves video buffer to savestates, slow!
    /// </summary>
    int32_t st_screenshot;

    // Compress savestates using LZ4, faster than GZip.
    int32_t st_lz4 = 1;

    /// <summary>
    /// Whether a playing movie will loop upon ending
    /// </summary>
    int32_t is_movie_loop_enabled;

    /// <summary>
    /// Whether rom resets are not recorded in movies
    /// </summary>
    int32_t is_reset_recording_enabled;

    /// <summary>
    /// Whether undo savestate load functionality is enabled.
    /// </summary>
    int32_t st_undo_load = 1;

    /// <summary>
    /// SD card emulation
    /// </summary>
    int32_t use_summercart;

    /// <summary>
    /// Whether WiiVC emulation is enabled. Causes truncation instead of rounding when performing certain casts.
    /// </summary>
    int32_t wii_vc_emulation;

    int32_t rcp_lag_emulation;
    double cpu_cf = 1.0;

    /// <summary>
    /// The factor by which RCP lag is multiplied.
    /// </summary>
    double rcp_lag_factor = 1.0;

    /// <summary>
    /// Determines whether floating point exceptions are emulated.
    /// </summary>
    int32_t float_exception_emulation;

    /// <summary>
    /// The accuracy mode, which decides whether inaccuracies that older movies depend on are emulated.
    /// <para/>
    /// 0 - Legacy
    /// 1 - Modern
    /// </summary>
    int32_t accuracy_mode = 0;

    /// <summary>
    /// Whether audio interrupts will be delayed
    /// </summary>
    int32_t is_audio_delay_enabled = 1;

    /// <summary>
    /// Whether jmp instructions will cause the following code to be JIT'd by dynarec
    /// </summary>
    int32_t is_compiled_jump_enabled = 1;

    /// <summary>
    /// The save interval for warp modify savestates in frames
    /// </summary>
    int32_t seek_savestate_interval = 0;

    /// <summary>
    /// The maximum amount of warp modify savestates to keep in memory
    /// </summary>
    int32_t seek_savestate_max_count = 20;

    /// <summary>
    /// Whether VCR operates in read-only mode
    /// </summary>
    int32_t vcr_readonly;

    /// <summary>
    /// Whether recording replaces existing movie input samples in place
    /// </summary>
    int32_t vcr_overwrite_in_place = 0;

    /// <summary>
    /// Whether VCR creates movie backups
    /// </summary>
    int32_t vcr_backups = 1;

    /// Whether playback automatically adjusts settings to try to synchronize the movie.
    int32_t vcr_adjust_settings_for_sync = 1;

    /// <summary>
    /// Whether movies are written using the new extended format.
    /// If disabled, the extended format sections are set to 0.
    /// </summary>
    int32_t vcr_write_extended_format = 1;

    /// <summary>
    /// Makes the emulator wait at the last frame of a movie.
    /// </summary>
    int32_t wait_at_movie_end{};

    /// <summary>
    /// The maximum amount of VIs allowed to be generated since the last input poll before a warning dialog is shown
    /// 0 - no warning
    /// </summary>
    int32_t max_lag = 480;

    /// <summary>
    /// Allows UltraFastForward. Capture disables it to keep audio output.
    /// </summary>
    int32_t allow_ultra_fast_forward = 1;

    bool operator==(const CoreCfg &) const = default;
};

// #pragma region Emulator
// ==========================================

struct CoreRDRAMReg
{
    uint32_t rdram_config;
    uint32_t rdram_device_id;
    uint32_t rdram_delay;
    uint32_t rdram_mode;
    uint32_t rdram_ref_interval;
    uint32_t rdram_ref_row;
    uint32_t rdram_ras_interval;
    uint32_t rdram_min_interval;
    uint32_t rdram_addr_select;
    uint32_t rdram_device_manuf;
};

struct CoreSPReg
{
    uint32_t sp_mem_addr_reg;
    uint32_t sp_dram_addr_reg;
    uint32_t sp_rd_len_reg;
    uint32_t sp_wr_len_reg;
    uint32_t w_sp_status_reg;
    uint32_t sp_status_reg;
    char halt;
    char broke;
    char dma_busy;
    char dma_full;
    char io_full;
    char single_step;
    char intr_break;
    char signal0;
    char signal1;
    char signal2;
    char signal3;
    char signal4;
    char signal5;
    char signal6;
    char signal7;
    uint32_t sp_dma_full_reg;
    uint32_t sp_dma_busy_reg;
    uint32_t sp_semaphore_reg;
};

struct CoreRSPReg
{
    uint32_t rsp_pc;
    uint32_t rsp_ibist;
};

struct CoreDPCReg
{
    uint32_t dpc_start;
    uint32_t dpc_end;
    uint32_t dpc_current;
    uint32_t w_dpc_status;
    uint32_t dpc_status;
    char xbus_dmem_dma;
    char freeze;
    char flush;
    char start_glck;
    char tmem_busy;
    char pipe_busy;
    char cmd_busy;
    char cbuf_busy;
    char dma_busy;
    char end_valid;
    char start_valid;
    uint32_t dpc_clock;
    uint32_t dpc_bufbusy;
    uint32_t dpc_pipebusy;
    uint32_t dpc_tmem;
};

struct CoreDPSReg
{
    uint32_t dps_tbist;
    uint32_t dps_test_mode;
    uint32_t dps_buftest_addr;
    uint32_t dps_buftest_data;
};

struct CoreMIPSReg
{
    uint32_t w_mi_init_mode_reg;
    uint32_t mi_init_mode_reg;
    char init_length;
    char init_mode;
    char ebus_test_mode;
    char RDRAM_reg_mode;
    uint32_t mi_version_reg;
    uint32_t mi_intr_reg;
    uint32_t mi_intr_mask_reg;
    uint32_t w_mi_intr_mask_reg;
    char SP_intr_mask;
    char SI_intr_mask;
    char AI_intr_mask;
    char VI_intr_mask;
    char PI_intr_mask;
    char DP_intr_mask;
};

struct CoreVIReg
{
    uint32_t vi_status;
    uint32_t vi_origin;
    uint32_t vi_width;
    uint32_t vi_v_intr;
    uint32_t vi_current;
    uint32_t vi_burst;
    uint32_t vi_v_sync;
    uint32_t vi_h_sync;
    uint32_t vi_leap;
    uint32_t vi_h_start;
    uint32_t vi_v_start;
    uint32_t vi_v_burst;
    uint32_t vi_x_scale;
    uint32_t vi_y_scale;
    uint32_t vi_delay;
};

struct CoreAIReg
{
    uint32_t ai_dram_addr;
    // source address (in rdram) of sound sample to be played
    uint32_t ai_len; // amount of bytes(?) to be played
    uint32_t ai_control;
    uint32_t ai_status; // info about whether dma active and is fifo full
    uint32_t ai_dacrate;
    // clock rate / audio rate, tells sound controller how to interpret the audio samples
    uint32_t ai_bitrate;
    // possible values 2 to 16, bits per sample?, this is always (dacRate / 66)-1 (by libultra)
    uint32_t next_delay;
    uint32_t next_len;
    uint32_t current_delay;
    uint32_t current_len;
};

struct CorePIReg
{
    uint32_t pi_dram_addr_reg;
    uint32_t pi_cart_addr_reg;
    uint32_t pi_rd_len_reg;
    uint32_t pi_wr_len_reg;
    uint32_t read_pi_status_reg;
    uint32_t pi_bsd_dom1_lat_reg;
    uint32_t pi_bsd_dom1_pwd_reg;
    uint32_t pi_bsd_dom1_pgs_reg;
    uint32_t pi_bsd_dom1_rls_reg;
    uint32_t pi_bsd_dom2_lat_reg;
    uint32_t pi_bsd_dom2_pwd_reg;
    uint32_t pi_bsd_dom2_pgs_reg;
    uint32_t pi_bsd_dom2_rls_reg;
};

struct CoreRIReg
{
    uint32_t ri_mode;
    uint32_t ri_config;
    uint32_t ri_current_load;
    uint32_t ri_select;
    uint32_t ri_refresh;
    uint32_t ri_latency;
    uint32_t ri_error;
    uint32_t ri_werror;
};

struct CoreSIReg
{
    uint32_t si_dram_addr;
    uint32_t si_pif_addr_rd64b;
    uint32_t si_pif_addr_wr64b;
    uint32_t si_status;
};

/**
 * \brief Represents a system type.
 */
enum class CoreSystemType
{
    NTSC,
    PAL,
};

struct CoreROMHeader
{
    uint8_t init_PI_BSB_DOM1_LAT_REG;
    uint8_t init_PI_BSB_DOM1_PGS_REG;
    uint8_t init_PI_BSB_DOM1_PWD_REG;
    uint8_t init_PI_BSB_DOM1_PGS_REG2;
    uint32_t ClockRate;
    uint32_t PC;
    uint32_t Release;
    uint32_t CRC1;
    uint32_t CRC2;
    uint32_t Unknown[2];
    uint8_t nom[20];
    uint32_t unknown;
    uint32_t Manufacturer_ID;
    uint16_t Cartridge_ID;
    uint16_t Country_code;
    uint32_t Boot_Code[1008];
};

#pragma endregion

// #pragma region VCR
// ==========================================

enum
{
    MOVIE_START_FROM_SNAPSHOT = (1 << 0),
    MOVIE_START_FROM_NOTHING = (1 << 1),
    MOVIE_START_FROM_EEPROM = (1 << 2),
};

constexpr int controller_present_mask(int index)
{
    return 1 << index;
}
constexpr int controller_mempak_mask(int index)
{
    return 1 << (index + 4);
}
constexpr int controller_rumble_mask(int index)
{
    return 1 << (index + 8);
}

#pragma pack(push, 1)
/**
 * The movie flag bitfield for extended movies.
 */
union CoreVCRExtendedMovieFlags {
    uint8_t data;

    struct
    {
        /**
         * Whether the movie was recorded with WiiVC mode enabled.
         */
        bool wii_vc : 1;
        /**
         * Whether the movie was recorded with the modern accuracy mode. Only valid if the extended version is at least
         * 5. Older versions store the accuracy of `c.eq.s` in this bit.
         */
        bool modern : 1;
        bool unused_2 : 1;
        bool unused_3 : 1;
        bool unused_4 : 1;
        bool unused_5 : 1;
        bool unused_6 : 1;
        bool unused_7 : 1;
    };
};

/**
 * Additional data for extended movies. Must be 32 bytes large.
 */
struct CoreVCRExtendedMovieData
{
    /**
     * Special authorship information, such as the program which created the movie.
     */
    uint8_t authorship_tag[4] = {0x4D, 0x55, 0x50, 0x4E};

    /**
     * Additional data regarding bruteforcing.
     */
    uint32_t bruteforce_extra_data;

    /**
     * The high word of the amount of loaded states during recording.
     */
    uint32_t rerecord_count;

    /**
     * The CPU counter factor the movie was recorded with. Only valid if the extended version is at least 4.
     */
    double cpu_cf;

    /**
     * The factor by which RCP lag was multiplied when the movie was recorded. Only valid if the extended version is
     * at least 4.
     */
    double rcp_lag_factor;

    uint32_t unused_3;
};

/**
 * \brief
 */
typedef struct CoreVCRMovieHeader
{
    /**
     * \brief <c>M64\0x1a</c>
     */
    uint32_t magic;

    /**
     * \brief Currently <c>3</c>
     */
    uint32_t version;

    /**
     * \brief Movie creation time, used to correlate savestates to a movie
     */
    uint32_t uid;

    /**
     * \brief Amount of VIs in the movie
     */
    uint32_t length_vis;

    /**
     * \brief The low word of the amount of loaded states during recording.
     */
    uint32_t rerecord_count;

    /**
     * \brief The VIs per second of the rom this movie was recorded on
     * \remarks (unused)
     * \remarks This field makes no sense, as VI/s are already known via ROM cc
     */
    unsigned char vis_per_second;

    /**
     * \brief The amount of controllers connected during recording
     * \remarks (pretty much unused)
     * \remarks This field makes no sense, as this value can already be figured out by checking controller flags
     * post-load
     */
    unsigned char num_controllers;

    /**
     * The extended format version. Old movies have it set to <c>0</c>.
     */
    uint8_t extended_version = 5;

    /**
     * The extended movie flags. Only valid if <c>extended_version != 0</c>.
     */
    CoreVCRExtendedMovieFlags extended_flags;

    /**
     * \brief Amount of input samples in the movie, ideally equal to <c>(file_length - 1024) / 4</c>
     */
    uint32_t length_samples;

    /**
     * \brief What state the movie is expected to start from
     * \remarks vcr.hpp:32
     */
    uint16_t start_flags;

    uint16_t reserved2;

    /**
     * \brief Bitfield of flags for each controller. Sequence of present, mempak and rumble bits with per-controller
     * values respectively (c1,c2,c3,c4,r1,...)
     */
    uint32_t controller_flags;

    /**
     * The extended movie data. Only valid if <c>extended_version != 0</c>.
     */
    CoreVCRExtendedMovieData extended_data{};

    /**
     * \brief The name of the movie's author
     * \remarks Used in .rec (version 2)
     */
    char old_author_info[48];

    /**
     * \brief A description of what the movie is about
     * \remarks Used in .rec (version 2)
     */
    char old_description[80];

    /**
     * \brief The internal name of the rom the movie was recorded on
     */
    char rom_name[32];

    /**
     * \brief The primary checksum of the rom the movie was recorded on
     */
    uint32_t rom_crc1;

    /**
     * \brief The rom country of the rom the movie was recorded on
     */
    uint16_t rom_country;

    char reserved_bytes[56];

    /**
     * \brief The name of the video plugin the movie was recorded with, as specified by the plugin
     */
    char video_plugin_name[64];

    /**
     * \brief The name of the audio plugin the movie was recorded with, as specified by the plugin
     */
    char audio_plugin_name[64];

    /**
     * \brief The name of the input plugin the movie was recorded with, as specified by the plugin
     */
    char input_plugin_name[64];

    /**
     * \brief The name of the RSP plugin the movie was recorded with, as specified by the plugin
     */
    char rsp_plugin_name[64];

    /**
     * \brief The name of the movie's author as a UTF-8 string
     */
    char author[222];

    /**
     * \brief A description of what the movie is about as a UTF-8 string
     */
    char description[256];
} CoreVCRMovieHeader;
#pragma pack(pop)

static_assert(sizeof(CoreVCRExtendedMovieFlags) == 1);
static_assert(sizeof(CoreVCRExtendedMovieData) == 32);
static_assert(sizeof(CoreVCRMovieHeader) == 1024);

/**
 * \brief Represents a VCR task.
 */
enum class CoreVCRTask
{
    Idle,
    StartRecordingFromReset,
    StartRecordingFromSnapshot,
    Recording,
    StartPlaybackFromReset,
    StartPlaybackFromSnapshot,
    Playback,
};

/**
 * \brief Represents information about a seek operation.
 */
struct CoreVCRSeekInfo
{
    /**
     * \brief The current sample.
     */
    size_t current_sample{};

    /**
     * \brief The sample the current seek operation was started at. SIZE_MAX if no seek is active.
     */
    size_t seek_start_sample{};

    /**
     * \brief The target sample to seek to. SIZE_MAX if no seek is active.
     */
    size_t seek_target_sample{};
};

/**
 * \brief Represents the paths of files generated by the VCR engine when starting a recording.
 */
struct CoreVCRGeneratedFileInfo
{
    /**
     * \brief The path of the generated movie file.
     */
    std::filesystem::path movie_path;

    /**
     * \brief The path of the generated savestate file. Can be empty.
     */
    std::filesystem::path st_path;

    /**
     * \brief The path of the generated cheat file. Can be empty.
     */
    std::filesystem::path cht_path;
};

/**
 * \brief Represents the synchronization parameters for a movie.
 */
struct CoreVCRSyncParams
{
    bool wii_vc_emulation{};

    /**
     * \brief Whether the C_EQ_S instruction produces `(NaN == any) == false`.
     * The legacy behaviour is `(NaN == any) == true`.
     */
    bool c_eq_s_nan_accurate{};

    /**
     * \brief Whether RDP task completion is signalled after RSP task completion instead of at the same instant.
     * The RDP consumes the RSP's output, so on hardware it always finishes later. The legacy behaviour signals both at
     * once, which breaks games chaining several RSP tasks per frame.
     */
    bool accurate_rdp_completion{};

    double cpu_cf = 1.0;

    /**
     * \brief The factor by which RCP lag is multiplied, or 0 if it isn't emulated.
     */
    double rcp_lag_factor = 0.0;

    bool operator==(const CoreVCRSyncParams &) const = default;
};

#pragma endregion

// #pragma region Debugger
// ==========================================

struct CoreDbgCPUState
{
    uintptr_t address;
    uint32_t opcode;
};

using CoreBreakpointCallback = std::function<void(const CoreDbgCPUState &state)>;
using CoreBreakpointId = size_t;

#pragma endregion

// #pragma region Cheats
// ==========================================

/**
 * \brief Represents a cheat.
 */
struct CoreCheat
{
    // The script's name. FIXME: This should be read from the script
    std::string name = "Unnamed Cheat";

    // The script's code. Mutating after creation does nothing unless instructions are recompiled.
    std::string code;

    // Whether the cheat is active.
    bool active = true;

    // The cheat's instructions. The pair's 1st element tells us whether instruction is a conditional, which is required
    // for special handling of buggy kaze blj anywhere code
    std::vector<std::tuple<bool, std::function<bool()>>> instructions;
};

#pragma endregion

// #pragma region Savestates
// ==========================================

enum class CoreSTJob
{
    // A save operation
    Save,
    // A load operation
    Load
};

enum class CoreSTMedium
{
    // The target medium is a file with a path.
    Path,
    // The target medium is in-memory.
    Memory,
};

struct CoreSTJobParams
{
    /// The path to the savestate file.
    /// Valid if the task's medium is <see cref="CoreSTMedium::path"/>.
    std::filesystem::path path{};

    /// The buffer containing the savestate data.
    /// Valid if the task's medium is <see cref="CoreSTMedium::memory"/> and the job is <see cref="CoreSTJob::load"/>.
    std::vector<uint8_t> buffer{};
};

struct CoreSTCallbackInfo
{
    CoreResult result{};
    CoreSTJob job{};
    CoreSTMedium medium{};
    CoreSTJobParams params{};
};

using CoreSTCallback = std::function<void(const CoreSTCallbackInfo &, const std::vector<uint8_t> &)>;

#pragma endregion

// #pragma region Host API Types
// ==========================================

/**
 * The tone of a message.
 */
enum class CoreMessageTone
{
    // The message is an error.
    Error,
    // The message is a warning.
    Warn,
    // The message is purely informational.
    Info
};

#pragma endregion
} // namespace Core
