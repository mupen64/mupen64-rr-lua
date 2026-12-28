/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Savestates.hpp"
#include "AudioStream.hpp"
#include "Core/Types.hpp"
#include "Memory/TLB.hpp"

#include <Common/FNV1A.hpp>
#include <Common/IOUtils.hpp>
#include <Common/MiscHelpers.hpp>

#include <Core.hpp>
#include <Core/API.hpp>
#include <Memory/FlashRAM.hpp>
#include <Memory/Memory.hpp>
#include <Memory/Savestates.hpp>
#include <Memory/Summercart.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Interpreter/PureInterp.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Precomp.hpp>
#ifdef MUPEN64RR_ENABLE_DYNAREC
#include <R4300/Dynarec/Codegen.hpp>
#endif
#include <R4300/Rom.hpp>
#include <R4300/VCR.hpp>
#include <algorithm>
#include <bit>
#include <span>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <functional>
#include <mutex>
#include <vector>

namespace Core::Savestates
{
constexpr auto rdram_device_manuf_new_fix_bit = (1U << 31);

/// Represents a task to be performed by the savestate system.
struct SavestateTask
{
    /// The job to perform.
    CoreSTJob job;

    /// The savestate's source or target medium.
    CoreSTMedium medium;

    /// Callback to invoke when the task finishes. Unused for internal undo captures.
    CoreSTCallback callback;

    /// The task's parameters. Only one field in the struct is valid at a time.
    CoreSTJobParams params{};

    /// Whether warnings, such as those about ROM compatibility, shouldn't be shown.
    bool ignore_warnings;

    bool pure{};
    bool undo_point{};
    bool include_screenshot{true};
    std::vector<uint8_t> reusable_buffer{};
    std::function<void(CoreResult result, std::vector<uint8_t> &&buffer)> move_callback{};
};

// The task vector mutex. Locked when accessing the task vector.
std::recursive_mutex g_task_mutex;

// The task vector, which contains the task queue to be performed by the savestate system.
std::vector<SavestateTask> g_tasks;

// Demarcator for new screenshot section
constexpr char screen_section[] = "SCR";

// Buffer used for storing flashram data during loading
char g_flashram_buf[1024]{};

constexpr size_t first_block_size = 0xA02BB4 - 32;
constexpr size_t max_state_size = 256 * 1024 * 1024; // Reasonable size
constexpr size_t max_file_size = max_state_size + 2 * 1024 * 1024;

struct SavestateTail
{
    std::vector<Interrupt::SavedInterrupt> events;
    bool movie_active{};
    VCR::freeze_info freeze{};
    int32_t width{};
    int32_t height{};
    std::span<const uint8_t> pixels;
};

static CoreResult parse_tail(std::span<const uint8_t> bytes, SavestateTail &tail)
{
    const auto read = [&](auto &value) {
        if (bytes.size() < sizeof(value)) return false;
        std::memcpy(&value, bytes.data(), sizeof(value));
        bytes = bytes.subspan(sizeof(value));
        return true;
    };

    constexpr auto invalid = CoreResult::ST_DecompressionError;
    bool has_vi = false;
    for (;;)
    {
        Interrupt::SavedInterrupt event{};
        if (!read(event.type)) return invalid;
        if (event.type == -1) break;
        // Leave space for the SI interrupt that saving may enqueue on resume.
        if (tail.events.size() >= R4300::R4300State::InterruptState::pool_size - 1)
            return CoreResult::ST_EventQueueTooLong;
        if (event.type < Interrupt::VI_INT || event.type > Interrupt::DP_INT ||
            !std::has_single_bit(static_cast<uint32_t>(event.type)) || !read(event.count))
            return invalid;
        has_vi |= event.type == Interrupt::VI_INT;
        tail.events.push_back(event);
    }
    // The scheduler needs a recurring VI event to keep the queue populated.
    if (!has_vi) return invalid;

    uint32_t movie_active;
    if (!read(movie_active)) return invalid;
    tail.movie_active = movie_active != 0;
    if (tail.movie_active)
    {
        auto &freeze = tail.freeze;
        if (!read(freeze.size) || !read(freeze.uid) || !read(freeze.current_sample) || !read(freeze.current_vi) ||
            !read(freeze.length_samples))
            return invalid;

        // Historical freezes include one extra input, even for an empty movie.
        if (freeze.length_samples >= bytes.size() / sizeof(CoreButtons) ||
            freeze.current_sample > freeze.length_samples || freeze.current_vi > INT32_MAX)
            return invalid;
        const size_t count = static_cast<size_t>(freeze.length_samples) + 1;
        const size_t input_size = count * sizeof(CoreButtons);
        if (freeze.size != 4 * sizeof(uint32_t) + input_size) return invalid;
        freeze.input_buffer.resize(count);
        std::memcpy(freeze.input_buffer.data(), bytes.data(), input_size);
        bytes = bytes.subspan(input_size);
    }

    if (bytes.empty()) return CoreResult::Res_Ok;
    char tag[sizeof(screen_section)];
    if (!read(tag)) return invalid;
    // Older versions ignored unknown trailing sections.
    if (std::memcmp(tag, screen_section, sizeof(tag))) return CoreResult::Res_Ok;
    if (!read(tail.width) || !read(tail.height) || tail.width <= 0 || tail.height <= 0 ||
        static_cast<size_t>(tail.width) > bytes.size() / 4 / tail.height)
        return invalid;
    tail.pixels = bytes.first(static_cast<size_t>(tail.width) * tail.height * 4);
    return CoreResult::Res_Ok;
}

static bool valid_registers(std::span<const uint8_t> state)
{
    CoreSIReg si;
    std::memcpy(&si, state.data() + 0xDC, sizeof(si));
    if (!Memory::check_register_validity(&si) || !FlashRAM::check_infos(state.data() + 0x8021F0)) return false;

    const auto word = [&](size_t offset) {
        uint32_t value;
        std::memcpy(&value, state.data() + offset, sizeof(value));
        return value;
    };

    if ((word(0xA0230C) & 0x3F) >= 32 || word(0xA0230C + 6 * 8) >= 32 || (word(0xA02BA4) & 3)) return false;

    // Nonzero translations must resolve directly into a physical segment.
    for (size_t offset = 0x802208; offset < 0xA02208; offset += sizeof(uint32_t))
    {
        const auto mapping = word(offset);
        if (mapping && (mapping < 0x80000000 || mapping >= 0xC0000000)) return false;
    }
    return true;
}

// The undo savestate buffer.
std::vector<uint8_t> g_undo_savestate;
void get_paths_for_task(const SavestateTask &task, std::filesystem::path &st_path, std::filesystem::path &sd_path)
{
    sd_path = g_params->get_saves_directory() /
              IOUtils::rom_name_to_path_component((const char *)R4300::g_state.rom.header.nom);
    sd_path.replace_extension(".vhd");
}

void load_memory_from_buffer(const uint8_t *p)
{
    Memory::sync_rdram_framebuffers();
    MiscHelpers::memread(&p, &R4300::g_state.rdram_register, sizeof(CoreRDRAMReg));
    if (R4300::g_state.rdram_register.rdram_device_manuf & rdram_device_manuf_new_fix_bit)
    {
        R4300::g_state.rdram_register.rdram_device_manuf &= ~rdram_device_manuf_new_fix_bit; // remove the trick
        R4300::g_state.savestate_resume.skip_dma = true;                                     // tell dma.c to skip it
    }
    MiscHelpers::memread(&p, &R4300::g_state.MI_register, sizeof(CoreMIPSReg));
    MiscHelpers::memread(&p, &R4300::g_state.pi_register, sizeof(CorePIReg));
    MiscHelpers::memread(&p, &R4300::g_state.sp_register, sizeof(CoreSPReg));
    MiscHelpers::memread(&p, &R4300::g_state.rsp_register, sizeof(CoreRSPReg));
    MiscHelpers::memread(&p, &R4300::g_state.si_register, sizeof(CoreSIReg));
    MiscHelpers::memread(&p, &R4300::g_state.vi_register, sizeof(CoreVIReg));
    MiscHelpers::memread(&p, &R4300::g_state.ri_register, sizeof(CoreRIReg));
    MiscHelpers::memread(&p, &R4300::g_state.ai_register, sizeof(CoreAIReg));
    MiscHelpers::memread(&p, &R4300::g_state.dpc_register, sizeof(CoreDPCReg));
    MiscHelpers::memread(&p, &R4300::g_state.dps_register, sizeof(CoreDPSReg));
#ifdef MUPEN64RR_ENABLE_DYNAREC
    Dynarec::unprotect_all_rdram();
#endif
    MiscHelpers::memread(&p, R4300::g_state.rdram, 0x800000);
    MiscHelpers::memread(&p, R4300::g_state.SP_DMEM, 0x1000);
    MiscHelpers::memread(&p, R4300::g_state.SP_IMEM, 0x1000);
    MiscHelpers::memread(&p, R4300::g_state.PIF_RAM, 0x40);

    char buf[4 * 32];
    MiscHelpers::memread(&p, buf, 24);
    FlashRAM::load_infos(buf);

    MiscHelpers::memread(&p, R4300::g_state.tlb_lut_r, 0x100000);
    MiscHelpers::memread(&p, R4300::g_state.tlb_lut_w, 0x100000);

    int32_t llbit;
    MiscHelpers::memread(&p, &llbit, sizeof(llbit));
    R4300::g_state.llbit = llbit != 0;
    MiscHelpers::memread(&p, R4300::g_state.reg, 32 * 8);
    for (int32_t i = 0; i < 32; i++)
    {
        MiscHelpers::memread(&p, R4300::g_state.reg_cop0 + i, 4);
        MiscHelpers::memread(&p, buf, 4); // for compatibility with old versions purpose
    }
    MiscHelpers::memread(&p, &R4300::g_state.lo, 8);
    MiscHelpers::memread(&p, &R4300::g_state.hi, 8);
    MiscHelpers::memread(&p, R4300::g_state.reg_cop1_fgr_64, 32 * 8);
    MiscHelpers::memread(&p, &R4300::g_state.FCR0, 4);
    MiscHelpers::memread(&p, &R4300::g_state.FCR31, 4);
    MiscHelpers::memread(&p, R4300::g_state.tlb_e, 32 * sizeof(TLB::Entry));
    if (!R4300::g_state.dynacore && R4300::g_state.interpcore)
        MiscHelpers::memread(&p, &PureInterp::g_state.address, 4);
    else
    {
        uint32_t target_addr;
        MiscHelpers::memread(&p, &target_addr, 4);
        for (char &i : R4300::g_state.invalid_code) i = 1;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        Dynarec::free_blocks();
#endif
        R4300::jump_to(target_addr);
    }

    MiscHelpers::memread(&p, &R4300::g_state.next_interrupt, 4);
    MiscHelpers::memread(&p, &R4300::g_state.next_vi, 4);
    int32_t vi_field;
    MiscHelpers::memread(&p, &vi_field, sizeof(vi_field));
    R4300::g_state.vi_field = vi_field != 0;
}

/**
 * \brief Generates a savestate buffer.
 * \param pure If true, the generated buffer will not include the VCR freeze and video buffer. The DMA fixup will also
 * not be performed.
 * \return The generated savestate buffer.
 */
static std::vector<uint8_t> generate_savestate(
    bool pure, bool include_screenshot = true, std::vector<uint8_t> &&reusable_buffer = {})
{
    Memory::sync_rdram_framebuffers();
    std::vector<uint8_t> b = std::move(reusable_buffer);
    b.clear();

    if (b.capacity() < 0xB624F0) b.reserve(0xB624F0);

    memset(g_flashram_buf, 0, sizeof(g_flashram_buf));

    VCR::freeze_info freeze{};
    uint32_t movie_active = pure ? 0 : VCR::freeze(freeze);

    // NOTE: Some savestates don't have an SI interrupt in the queue, which means that a dma_si_read call which should
    // have happened prior to the save didn't happen. In that case, we "finish up" the dma by performing its final part
    // manually.
    if (!pure && Interrupt::get_event(Interrupt::SI_INT) == 0 &&
        Memory::check_register_validity(&R4300::g_state.si_register))
    {
        g_params->log_warn("[ST] Finishing up DMA...");
        for (size_t i = 0; i < 64 / 4; i++)
            R4300::g_state.rdram[R4300::g_state.si_register.si_dram_addr / 4 + i] =
                std::byteswap(R4300::g_state.PIF_RAM[i]);
        R4300::update_count();
        Interrupt::add_interrupt_event(Interrupt::SI_INT, 0x900);
        R4300::g_state.savestate_resume.skip_dma = true;
    }

    // NOTE: This saving needs to be done **after** the fixing block, as it is now. See previous regression in
    // f9d58f639c798cbc26bbb808b1c3dbd834ffe2d9.
    FlashRAM::save_infos(g_flashram_buf);

    MiscHelpers::vecwrite(b, R4300::g_state.rom.md5, 32);
    MiscHelpers::vecwrite(b, &R4300::g_state.rdram_register, sizeof(CoreRDRAMReg));
    MiscHelpers::vecwrite(b, &R4300::g_state.MI_register, sizeof(CoreMIPSReg));
    MiscHelpers::vecwrite(b, &R4300::g_state.pi_register, sizeof(CorePIReg));
    MiscHelpers::vecwrite(b, &R4300::g_state.sp_register, sizeof(CoreSPReg));
    MiscHelpers::vecwrite(b, &R4300::g_state.rsp_register, sizeof(CoreRSPReg));
    MiscHelpers::vecwrite(b, &R4300::g_state.si_register, sizeof(CoreSIReg));
    MiscHelpers::vecwrite(b, &R4300::g_state.vi_register, sizeof(CoreVIReg));
    MiscHelpers::vecwrite(b, &R4300::g_state.ri_register, sizeof(CoreRIReg));
    MiscHelpers::vecwrite(b, &R4300::g_state.ai_register, sizeof(CoreAIReg));
    MiscHelpers::vecwrite(b, &R4300::g_state.dpc_register, sizeof(CoreDPCReg));
    MiscHelpers::vecwrite(b, &R4300::g_state.dps_register, sizeof(CoreDPSReg));
    MiscHelpers::vecwrite(b, R4300::g_state.rdram, 0x800000);
    MiscHelpers::vecwrite(b, R4300::g_state.SP_DMEM, 0x1000);
    MiscHelpers::vecwrite(b, R4300::g_state.SP_IMEM, 0x1000);
    MiscHelpers::vecwrite(b, R4300::g_state.PIF_RAM, 0x40);
    MiscHelpers::vecwrite(b, g_flashram_buf, 24);
    MiscHelpers::vecwrite(b, R4300::g_state.tlb_lut_r, 0x100000);
    MiscHelpers::vecwrite(b, R4300::g_state.tlb_lut_w, 0x100000);
    const int32_t llbit = R4300::g_state.llbit;
    MiscHelpers::vecwrite(b, &llbit, sizeof(llbit));
    MiscHelpers::vecwrite(b, R4300::g_state.reg, 32 * 8);
    for (size_t i = 0; i < 32; i++)
    {
        // 8 bytes per register for compatibility with old versions
        const uint64_t value = R4300::g_state.reg_cop0[i];
        MiscHelpers::vecwrite(b, &value, 8);
    }
    MiscHelpers::vecwrite(b, &R4300::g_state.lo, 8);
    MiscHelpers::vecwrite(b, &R4300::g_state.hi, 8);
    MiscHelpers::vecwrite(b, R4300::g_state.reg_cop1_fgr_64, 32 * 8);
    MiscHelpers::vecwrite(b, &R4300::g_state.FCR0, 4);
    MiscHelpers::vecwrite(b, &R4300::g_state.FCR31, 4);
    MiscHelpers::vecwrite(b, R4300::g_state.tlb_e, 32 * sizeof(TLB::Entry));
    if (!R4300::g_state.dynacore && R4300::g_state.interpcore)
        MiscHelpers::vecwrite(b, &PureInterp::g_state.address, 4);
    else
        MiscHelpers::vecwrite(b, &R4300::g_state.PC->addr, 4);
    MiscHelpers::vecwrite(b, &R4300::g_state.next_interrupt, 4);
    MiscHelpers::vecwrite(b, &R4300::g_state.next_vi, 4);
    const int32_t vi_field = R4300::g_state.vi_field;
    MiscHelpers::vecwrite(b, &vi_field, sizeof(vi_field));
    Interrupt::save_eventqueue_infos(b);

    if (!pure)
    {
        MiscHelpers::vecwrite(b, &movie_active, sizeof(movie_active));
        if (movie_active)
        {
            MiscHelpers::vecwrite(b, &freeze.size, sizeof(freeze.size));
            MiscHelpers::vecwrite(b, &freeze.uid, sizeof(freeze.uid));
            MiscHelpers::vecwrite(b, &freeze.current_sample, sizeof(freeze.current_sample));
            MiscHelpers::vecwrite(b, &freeze.current_vi, sizeof(freeze.current_vi));
            MiscHelpers::vecwrite(b, &freeze.length_samples, sizeof(freeze.length_samples));
            MiscHelpers::vecwrite(b, freeze.input_buffer.data(), freeze.input_buffer.size() * sizeof(CoreButtons));
        }

        if (include_screenshot && g_params->mge_available() && g_params->cfg->st_screenshot)
        {
            int32_t width;
            int32_t height;
            g_params->video_get_video_size(&width, &height);
            g_params->log_trace(
                std::format("Writing screen buffer to savestate, width: {}, height: {}", width, height));

            constexpr size_t header_size = sizeof(screen_section) + sizeof(width) + sizeof(height);
            if (width <= 0 || height <= 0 || b.size() > max_state_size - header_size ||
                static_cast<size_t>(width) > (max_state_size - header_size - b.size()) / 4 / height)
            {
                g_params->log_warn("[ST] Skipping invalid or oversized screenshot.");
                return b;
            }

            MiscHelpers::vecwrite(b, screen_section, sizeof(screen_section));
            MiscHelpers::vecwrite(b, &width, sizeof(width));
            MiscHelpers::vecwrite(b, &height, sizeof(height));
            const auto offset = b.size();
            b.resize(offset + static_cast<size_t>(width) * height * 4);
            g_params->copy_video(b.data() + offset);
        }
    }

    return b;
}

void savestates_save_immediate_impl(SavestateTask &task)
{
    // TODO: Reimplement timing

    auto st = generate_savestate(task.pure, task.include_screenshot, std::move(task.reusable_buffer));
    if (st.size() > max_state_size)
    {
        if (task.undo_point)
            g_undo_savestate.clear();
        else if (task.move_callback)
            task.move_callback(CoreResult::ST_FileWriteError, {});
        else
            task.callback(CoreSTCallbackInfo{.result = CoreResult::ST_FileWriteError,
                              .job = task.job,
                              .medium = task.medium,
                              .params = task.params},
                {});
        return;
    }
    if (task.undo_point)
    {
        g_undo_savestate = std::move(st);
        g_params->callbacks.save_state();
        return;
    }

    if (task.move_callback)
    {
        task.move_callback(CoreResult::Res_Ok, std::move(st));
        g_params->callbacks.save_state();
        return;
    }

    if (task.medium == CoreSTMedium::Path)
    {
        // Always save summercart for some reason
        std::filesystem::path new_st_path = task.params.path;
        std::filesystem::path new_sd_path = "";
        get_paths_for_task(task, new_st_path, new_sd_path);
        if (g_params->cfg->use_summercart) Summercart::save(new_sd_path);

        const auto compressor = g_params->cfg->st_lz4 ? MiscHelpers::Compressor::Lz4 : MiscHelpers::Compressor::Gzip;
        const auto compressed = MiscHelpers::compress(compressor, st);

        if (compressed.empty())
        {
            task.callback(CoreSTCallbackInfo{.result = CoreResult::ST_FileWriteError,
                              .job = task.job,
                              .medium = task.medium,
                              .params = task.params},
                st);
            return;
        }

        // write compressed st to disk
        if (!IOUtils::write_entire_file(new_st_path, compressed))
        {
            task.callback(CoreSTCallbackInfo{.result = CoreResult::ST_FileWriteError,
                              .job = task.job,
                              .medium = task.medium,
                              .params = task.params},
                st);
            return;
        }
    }

    task.callback(
        CoreSTCallbackInfo{.result = CoreResult::Res_Ok, .job = task.job, .medium = task.medium, .params = task.params},
        st);
    g_params->callbacks.save_state();
}

void savestates_load_immediate_impl(const SavestateTask &task)
{
    std::vector<uint8_t> file_buf;
    if (task.medium == CoreSTMedium::Path) file_buf = IOUtils::read_entire_file(task.params.path, max_file_size);
    const auto &st_buf = task.medium == CoreSTMedium::Path ? file_buf : task.params.buffer;

    if (st_buf.empty())
    {
        task.callback(
            CoreSTCallbackInfo{
                .result = CoreResult::ST_NotFound, .job = task.job, .medium = task.medium, .params = task.params},
            {});
        return;
    }

    std::vector<uint8_t> decoded_storage;
    const auto &decompressed_buf = MiscHelpers::auto_decompress(st_buf, 0xB624F0, decoded_storage, max_state_size);

    if (decompressed_buf.size() < 32 + first_block_size)
    {
        task.callback(CoreSTCallbackInfo{.result = CoreResult::ST_DecompressionError,
                          .job = task.job,
                          .medium = task.medium,
                          .params = task.params},
            {});
        return;
    }

    const std::span<const uint8_t> state(decompressed_buf);
    SavestateTail tail;
    const auto status = valid_registers(state) ? parse_tail(state.subspan(32 + first_block_size), tail)
                                               : CoreResult::ST_InvalidRegisters;
    if (status != CoreResult::Res_Ok)
    {
        task.callback(
            CoreSTCallbackInfo{.result = status, .job = task.job, .medium = task.medium, .params = task.params}, {});
        return;
    }

    // compare current rom hash with one stored in state
    char md5[33] = {0};
    std::memcpy(md5, state.data(), 32);

    if (!task.ignore_warnings && memcmp(md5, R4300::g_state.rom.md5, 32))
    {
        auto result = g_params->show_ask_dialog(CORE_DLG_ST_HASH_MISMATCH,
            std::format("The savestate was created on a rom with hash {}, but is being loaded on another rom.\r\nThe "
                        "emulator may crash. Are you sure you want to continue?",
                md5)
                .c_str(),
            "Savestate", true);

        if (!result)
        {
            task.callback(
                CoreSTCallbackInfo{
                    .result = CoreResult::Res_Cancelled, .job = task.job, .medium = task.medium, .params = task.params},
                {});
            return;
        }
    }

    if (tail.movie_active)
    {
        const auto code = VCR::unfreeze(tail.freeze);

        if (!task.ignore_warnings && code != CoreResult::Res_Ok && VCR::get_task() != CoreVCRTask::Idle)
        {
            std::string err_str = "Failed to restore movie, ";
            switch (code)
            {
            case CoreResult::VCR_NotFromThisMovie:
                err_str += "the savestate is not from this movie.";
                break;
            case CoreResult::VCR_InvalidFrame:
                err_str += "the savestate frame is outside the bounds of the movie.";
                break;
            case CoreResult::VCR_InvalidFormat:
                err_str += "the savestate freeze buffer format is invalid.";
                break;
            default:
                err_str += "an unknown error has occured.";
                break;
            }
            err_str += " Loading the savestate might desynchronize the movie.\r\nAre you sure you want to continue?";

            const auto result =
                g_params->show_ask_dialog(CORE_DLG_ST_UNFREEZE_WARNING, err_str.c_str(), "Savestate", true);
            if (!result)
            {
                task.callback(CoreSTCallbackInfo{.result = CoreResult::Res_Cancelled,
                                  .job = task.job,
                                  .medium = task.medium,
                                  .params = task.params},
                    {});
                return;
            }
        }
    }
    else
    {
        if (!task.ignore_warnings &&
            (VCR::get_task() == CoreVCRTask::Recording || VCR::get_task() == CoreVCRTask::Playback))
        {
            const auto result = g_params->show_ask_dialog(CORE_DLG_ST_NOT_FROM_MOVIE,
                "The savestate is not from a movie. Loading it might desynchronize the "
                "movie.\r\nAre you sure you want to continue?",
                "Savestate", true);
            if (!result)
            {
                task.callback(CoreSTCallbackInfo{.result = CoreResult::Res_Cancelled,
                                  .job = task.job,
                                  .medium = task.medium,
                                  .params = task.params},
                    {});
                return;
            }
        }
    }

    if (g_params->cfg->use_summercart)
    {
        auto path = task.params.path;
        std::filesystem::path sd_path;
        get_paths_for_task(task, path, sd_path);
        Summercart::load(sd_path);
    }
    R4300::g_state.savestate_resume.skip_dma = false;
    Interrupt::load_eventqueue_infos(tail.events);
    load_memory_from_buffer(state.data() + 32);
    AudioStream::reset();

    if (!tail.pixels.empty() && g_params->mge_available() && !VCR::is_seeking())
    {
        int32_t width, height;
        g_params->video_get_video_size(&width, &height);
        if (width == tail.width && height == tail.height)
        {
            std::vector<uint8_t> video(tail.pixels.begin(), tail.pixels.end());
            g_params->load_screen(video.data());
        }
    }

    g_params->callbacks.load_state();
    task.callback(
        CoreSTCallbackInfo{.result = CoreResult::Res_Ok, .job = task.job, .medium = task.medium, .params = task.params},
        decompressed_buf);

    // legacy .st fix, makes BEQ instruction ignore jump, because .st writes new address explictly.
    // This should cause issues anyway but libultra seems to be flexible (this means there's a chance it fails).
    // For safety, load .sts in dynarec because it completely avoids this issue by being differently coded
    const auto address =
        !R4300::g_state.dynacore && R4300::g_state.interpcore ? PureInterp::g_state.address : R4300::g_state.PC->addr;
    R4300::g_state.savestate_resume.legacy_input_pending = address == 0x80000180;
    if (R4300::g_state.savestate_resume.legacy_input_pending && !R4300::g_state.dynacore)
        R4300::g_state.beq_ignore_jmp = true;
    R4300::g_state.last_addr = address;
}

/**
 * Simplifies the task queue by removing duplicates. Only slot-based tasks are affected for now.
 */
void savestates_simplify_tasks()
{
    std::scoped_lock lock(g_task_mutex);
    g_params->log_info("[ST] Simplifying task queue...");

    std::vector<size_t> duplicate_indicies{};

    // De-dup slot-based save tasks
    // 1. Loop through all tasks
    for (size_t i = 0; i < g_tasks.size(); i++)
    {
        const auto &task = g_tasks[i];

        if (task.medium != CoreSTMedium::Path) continue;

        // 2. If a path task is detected, loop through all other tasks up to the next load task to find duplicates
        for (size_t j = i + 1; j < g_tasks.size(); j++)
        {
            const auto &other_task = g_tasks[j];

            if (other_task.job == CoreSTJob::Load)
            {
                break;
            }

            if (other_task.medium == CoreSTMedium::Path && task.params.path == other_task.params.path)
            {
                g_params->log_trace(std::format("[ST] Found duplicate slot task at index {}", j));
                duplicate_indicies.push_back(j);
            }
        }
    }

    if (duplicate_indicies.empty()) return;
    g_tasks = MiscHelpers::erase_indices(g_tasks, duplicate_indicies);
}

/**
 * Warns if a savestate load task is scheduled after a save task.
 */
void savestates_warn_if_load_after_save()
{
    std::scoped_lock lock(g_task_mutex);

    bool encountered_load = false;
    for (auto &task : g_tasks)
    {
        if (task.job == CoreSTJob::Save && encountered_load)
        {
            // tood
            g_params->log_warn("[ST] A savestate save task is scheduled after a load task. This may cause "
                               "unexpected behavior for the caller.");
            break;
        }

        if (task.job == CoreSTJob::Load)
        {
            encountered_load = true;
        }
    }
}

/**
 * Logs the current task queue.
 */
void savestates_log_tasks()
{
    std::scoped_lock lock(g_task_mutex);
    g_params->log_info("[ST] Begin task dump");
    savestates_warn_if_load_after_save();
    for (auto &task : g_tasks)
    {
        std::string job_str = (task.job == CoreSTJob::Save) ? "Save" : "Load";
        std::string medium_str;
        switch (task.medium)
        {
        case CoreSTMedium::Path:
            medium_str = "Path";
            break;
        case CoreSTMedium::Memory:
            medium_str = "Memory";
            break;
        default:
            medium_str = "Unknown";
            break;
        }
        g_params->log_info(std::format("[ST] \tTask: Job = {}, Medium = {}", job_str, medium_str));
    }
    g_params->log_info("[ST] End task dump");
}

/**
 * Inserts a save operation at the start of the queue (which populates the undo savestate buffer) if the task
 * queue contains one or more load operations.
 */
void savestates_create_undo_point()
{
    if (!g_params->cfg->st_undo_load)
    {
        return;
    }

    bool queue_contains_load =
        std::ranges::any_of(g_tasks, [](const SavestateTask &task) { return task.job == CoreSTJob::Load; });

    if (!queue_contains_load)
    {
        g_params->log_trace("[ST] Skipping undo point creation: no load in queue.");
        return;
    }

    g_params->log_trace("[ST] Inserting undo point creation into task queue...");

    const SavestateTask task = {
        .job = CoreSTJob::Save,
        .medium = CoreSTMedium::Memory,
        .ignore_warnings = true,
        .undo_point = true,
    };

    g_tasks.insert(g_tasks.begin(), task);
}

void do_work()
{
    std::scoped_lock lock(g_task_mutex);

    if (g_tasks.empty())
    {
        return;
    }

    savestates_simplify_tasks();
    savestates_create_undo_point();
    savestates_simplify_tasks();
    savestates_log_tasks();

    for (auto &task : g_tasks)
    {
        g_params->log_info(std::format("---------- Savestate {}:", (task.job == CoreSTJob::Save) ? "save" : "load"));

        if (task.job == CoreSTJob::Save)
        {
            savestates_save_immediate_impl(task);
        }
        else
        {
            savestates_load_immediate_impl(task);
        }

        g_params->log_warn("[ST] INTERRUPT QUEUE AT END OF ST TASK:");
        Interrupt::print_queue();
    }
    g_tasks.clear();
    g_params->st_pending_changed(false);
}

void on_core_stop()
{
    std::scoped_lock lock(g_task_mutex);
    g_tasks.clear();
    g_params->st_pending_changed(false);
    g_undo_savestate.clear();
}

/**
 * Gets whether work can currently be enqueued.
 */
bool can_push_work()
{
    return R4300::g_state.core_executing;
}

bool do_file(
    const std::filesystem::path &path, const CoreSTJob job, const CoreSTCallback &callback, bool ignore_warnings)
{
    std::scoped_lock lock(g_task_mutex);

    if (!can_push_work())
    {
        g_params->log_trace("[ST] do_file: Can't enqueue work.");
        if (callback)
        {
            callback(CoreSTCallbackInfo{.result = CoreResult::ST_CoreNotLaunched,
                         .job = job,
                         .medium = CoreSTMedium::Path,
                         .params = {.path = path}},
                {});
        }
        return false;
    }

    auto internal_callback_wrapper = [=](const CoreSTCallbackInfo &info, const std::vector<uint8_t> &buffer) {
        g_params->st_pre_callback(info, buffer);
        if (callback)
        {
            callback(info, buffer);
        }
    };

    const SavestateTask task = {
        .job = job,
        .medium = CoreSTMedium::Path,
        .callback = internal_callback_wrapper,
        .params = {.path = path},
        .ignore_warnings = ignore_warnings,
    };

    g_params->st_pending_changed(true);
    g_tasks.insert(g_tasks.begin(), task);
    return true;
}

bool do_memory(
    const std::vector<uint8_t> &buffer, const CoreSTJob job, const CoreSTCallback &callback, bool ignore_warnings)
{
    std::scoped_lock lock(g_task_mutex);

    if (!can_push_work())
    {
        g_params->log_trace("[ST] do_memory: Can't enqueue work.");
        if (callback)
        {
            callback(CoreSTCallbackInfo{.result = CoreResult::ST_CoreNotLaunched,
                         .job = job,
                         .medium = CoreSTMedium::Memory,
                         .params = {.buffer = buffer}},
                {});
        }
        return false;
    }

    auto internal_callback_wrapper = [=](const CoreSTCallbackInfo &info, const std::vector<uint8_t> &buffer) {
        g_params->st_pre_callback(info, buffer);
        if (callback)
        {
            callback(info, buffer);
        }
    };

    const SavestateTask task = {
        .job = job,
        .medium = CoreSTMedium::Memory,
        .callback = internal_callback_wrapper,
        .params = {.buffer = buffer},
        .ignore_warnings = ignore_warnings,
    };

    g_params->st_pending_changed(true);
    g_tasks.insert(g_tasks.begin(), task);
    return true;
}

bool do_memory_save_move(std::vector<uint8_t> &&reusable_buffer, bool include_screenshot,
    std::function<void(CoreResult result, std::vector<uint8_t> &&buffer)> callback)
{
    std::scoped_lock lock(g_task_mutex);

    if (!can_push_work())
    {
        g_params->log_trace("[ST] do_memory_save_move: Can't enqueue work.");
        if (callback) callback(CoreResult::ST_CoreNotLaunched, {});
        return false;
    }

    SavestateTask task{};
    task.job = CoreSTJob::Save;
    task.medium = CoreSTMedium::Memory;
    task.include_screenshot = include_screenshot;
    task.reusable_buffer = std::move(reusable_buffer);
    task.move_callback = std::move(callback);

    g_params->st_pending_changed(true);
    g_tasks.insert(g_tasks.begin(), std::move(task));
    return true;
}

void get_undo_savestate(std::vector<uint8_t> &buffer)
{
    std::scoped_lock lock(g_task_mutex);
    buffer.clear();
    buffer = g_undo_savestate;
}

bool sync_hash(const std::function<void(uint64_t hash)> &callback)
{
    std::scoped_lock lock(g_task_mutex);
    if (!can_push_work()) return false;

    auto internal_callback_wrapper = [=](const CoreSTCallbackInfo &info, const std::vector<uint8_t> &buffer) {
        if (!callback) return;
        const auto hash = FNV1A::hash(buffer);
        callback(hash);
    };

    const SavestateTask task = {.job = CoreSTJob::Save,
        .medium = CoreSTMedium::Memory,
        .callback = internal_callback_wrapper,
        .params = {},
        .ignore_warnings = true,
        .pure = true};

    g_tasks.insert(g_tasks.begin(), task);
    return true;
}
} // namespace Core::Savestates
