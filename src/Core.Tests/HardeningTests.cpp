/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

// Inputs that a maliciously crafted ROM, savestate or movie can contain.

#include "Common.hpp"
#include "Core/API.hpp"
#include "Core/Types.hpp"

#include <Common/IOUtils.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Memory/Pif.hpp>
#include <Core/Memory/Savestates.hpp>
#include <Core/Memory/TLB.hpp>
#include <Core/R4300/BlockCache.hpp>
#include <Core/R4300/Interrupt.hpp>
#include <Core/R4300/Precomp.hpp>
#include <Core/R4300/R4300.hpp>
#include <Core/R4300/Rom.hpp>
#include <Core/R4300/VCR.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

static Core::CoreCfg g_cfg{};
static Core::CoreParams g_core_params{};
static Core::CoreCtx *g_core_ctx = nullptr;

struct HardeningFixture
{
    HardeningFixture()
    {
        g_cfg = {};
        g_core_params = {};
        g_core_params.cfg = &g_cfg;
        g_core_params.input_get_keys = [](int32_t, Core::CoreButtons *input) { input->value = 0x12345678; };
        g_core_params.input_set_keys = [](int32_t, Core::CoreButtons) {};
        g_core_params.input_read_controller = [](int32_t, uint8_t *) {};
        g_core_params.callbacks = {};
        Core::create(&g_core_params, &g_core_ctx);
    }

    ~HardeningFixture()
    {
        for (const auto *path : {"hardening_small.z64", "hardening_large.z64", "hardening.m64"})
            std::filesystem::remove(path);
    }
};

static auto &state()
{
    return Core::R4300::g_state;
}

static void write_file(const std::filesystem::path &path, const std::vector<uint8_t> &data)
{
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(data.data()), data.size());
}

// A big-endian ROM of the given size.
static std::vector<uint8_t> make_rom(size_t size, char name)
{
    std::vector<uint8_t> rom(size, 0);
    const uint8_t magic[] = {0x80, 0x37, 0x12, 0x40};
    std::memcpy(rom.data(), magic, sizeof(magic));
    if (size > 0x20) rom[0x20] = name;
    return rom;
}

TEST_CASE("rom_names_cannot_leave_their_directory", "[hardening]")
{
    char name[20] = "..\\../C:\\x";
    const auto component = IOUtils::rom_name_to_path_component(name);
    REQUIRE(component == component.filename());

    char drive[20] = "C:x";
    REQUIRE(!IOUtils::rom_name_to_path_component(drive).has_root_name());

    // Colons elsewhere are part of the save file names that some games already have.
    const char colon[] = "WCWvs.NWO:World Tour";
    REQUIRE(IOUtils::rom_name_to_path_component(colon) == std::filesystem::path("WCWvs.NWO:World Tour"));
}

TEST_CASE_METHOD(HardeningFixture, "short_roms_keep_their_bounds", "[hardening]")
{
    write_file("hardening_small.z64", make_rom(8, 0));
    write_file("hardening_large.z64", make_rom(0x20000, 'L'));

    REQUIRE(Core::Rom::load("hardening_small.z64"));
    REQUIRE(state().rom.size == 8);
    // The boot code gets copied from here.
    REQUIRE(state().rom.data[0xFFF] == 0);

    REQUIRE(Core::Rom::load("hardening_large.z64"));
    REQUIRE(Core::Rom::load("hardening_small.z64"));
    // Nothing of the ROM that was loaded before it may be left over.
    REQUIRE(state().rom.size == 8);
    REQUIRE(state().rom.capacity == 8);
    REQUIRE(state().rom.header.nom[0] == 0);
}

TEST_CASE_METHOD(HardeningFixture, "changed_roms_get_a_new_md5", "[hardening]")
{
    const auto load_md5 = [](uint8_t name) {
        write_file("hardening_changed.z64", make_rom(0x2000, name));
        REQUIRE(Core::Rom::load("hardening_changed.z64"));
        return std::string(state().rom.md5);
    };

    const auto first = load_md5('A');
    REQUIRE(load_md5('A') == first);
    REQUIRE(load_md5('B') != first);
    REQUIRE(load_md5('A') == first);
}

TEST_CASE_METHOD(HardeningFixture, "code_outside_of_memory_is_empty", "[hardening]")
{
    std::vector<uint32_t> words(0x1000, 0xFFFFFFFF);
    const auto previous = state().rom;
    state().rom.data = reinterpret_cast<uint8_t *>(words.data());
    state().rom.size = state().rom.capacity = words.size() * 4;

    for (const uint32_t address : {0x80800000u, 0x84000000u, 0x8FFFF000u, 0xB0004000u, 0xBFFFF000u})
    {
        Core::R4300::precomp_block block{};
        block.start = address;
        const auto *source = Core::R4300::find_source(block, address);
        REQUIRE(source != nullptr);
        for (size_t i = 0; i < 0x404; ++i) REQUIRE(source[i] == 0);
    }
    state().rom = previous;
}

TEST_CASE_METHOD(HardeningFixture, "pif_rom_reads_as_zero", "[hardening]")
{
    Core::Memory::init();
    for (const auto read :
        {Core::Memory::read_pif, Core::Memory::read_pifb, Core::Memory::read_pifh, Core::Memory::read_pifd})
    {
        uint64_t value = 1;
        state().rdword = &value;
        // The host's pointer to the RSP's instruction memory used to be here.
        state().address = 0xBFC007A8;
        read();
        REQUIRE(value == 0);
    }
}

TEST_CASE_METHOD(HardeningFixture, "tlb_entry_that_ends_before_it_starts_is_ignored", "[hardening]")
{
    const bool interpcore = state().interpcore;
    state().interpcore = true;
    auto &entry = state().tlb_e[0];
    entry = {};
    entry.v_even = entry.d_even = 1;
    entry.start_even = 0x00402000;
    entry.end_even = 0x00000FFF;
    state().reg_cop0[2] = state().reg_cop0[3] = state().reg_cop0[5] = state().reg_cop0[10] = 0;

    Core::TLB::write_entry(0);

    REQUIRE(entry.v_even == 0);
    state().interpcore = interpcore;
}

TEST_CASE_METHOD(HardeningFixture, "movie_length_is_limited_by_the_file_in_all_versions", "[hardening]")
{
    for (const uint8_t version : {1, 2, 3})
    {
        Core::CoreVCRMovieHeader header{};
        header.magic = 0x1a34364d;
        header.version = version;
        header.length_samples = 0x7FFFFFFF;
        std::memset(header.description, 'a', sizeof(header.description));

        std::vector<uint8_t> movie(sizeof(header) + 8, 0);
        std::memcpy(movie.data(), &header, sizeof(header));
        write_file("hardening.m64", movie);

        Core::CoreVCRMovieHeader parsed{};
        REQUIRE(Core::VCR::parse_header("hardening.m64", &parsed) == Core::CoreResult::Res_Ok);
        REQUIRE(parsed.length_samples == 2);
        REQUIRE(parsed.description[sizeof(parsed.description) - 1] == '\0');
    }
}

TEST_CASE_METHOD(HardeningFixture, "savestate_loaded_during_a_controller_read_cannot_overflow_pif_ram", "[hardening]")
{
    Core::Memory::init();
    state().interpcore = true;
    state().dynacore = 0;
    state().core_executing = true;
    state().emu_paused = false;
    state().frame_advance_outstanding = 0;
    state().wait_counter = 0;
    Core::Interrupt::init();
    g_core_params.controls[0].present = 1;

    // Both packets start behind 0x3D NOPs. Only the first one fits into PIF RAM.
    std::memset(state().PIF_RAMb, 0xFF, 0x40);
    state().PIF_RAMb[0x3D] = 1;
    state().PIF_RAMb[0x3E] = 0;

    // The savestate holds a controller read, whose input would be written behind PIF RAM.
    state().PIF_RAMb[0x3F] = 0x01;
    std::vector<uint8_t> savestate;
    Core::Savestates::do_memory(
        {}, Core::CoreSTJob::Save,
        [&](const Core::CoreSTCallbackInfo &, const std::vector<uint8_t> &buffer) { savestate = buffer; }, true);
    Core::Savestates::do_work();
    REQUIRE(!savestate.empty());

    state().PIF_RAMb[0x3F] = 0x77;
    Core::CoreResult result{};
    Core::Savestates::do_memory(
        savestate, Core::CoreSTJob::Load,
        [&](const Core::CoreSTCallbackInfo &info, const std::vector<uint8_t> &) { result = info.result; }, true);

    Core::Pif::update_read();

    REQUIRE(result == Core::CoreResult::Res_Ok);
    REQUIRE(state().PIF_RAMb[0x3F] == 0x01);
    REQUIRE(state().PIF_RAMb == reinterpret_cast<unsigned char *>(state().PIF_RAM));
    state().core_executing = false;
}

TEST_CASE_METHOD(HardeningFixture, "savestate_with_a_misplaced_special_event_cannot_block_the_queue", "[hardening]")
{
    Core::Memory::init();
    state().interpcore = true;
    state().dynacore = 0;
    state().core_executing = true;
    state().emu_paused = false;
    state().frame_advance_outstanding = 0;
    state().wait_counter = 0;
    Core::Interrupt::init();

    std::vector<uint8_t> savestate;
    Core::Savestates::do_memory(
        {}, Core::CoreSTJob::Save,
        [&](const Core::CoreSTCallbackInfo &, const std::vector<uint8_t> &buffer) { savestate = buffer; }, true);
    Core::Savestates::do_work();
    REQUIRE(!savestate.empty());

    // The queue is a list of type and count pairs, which ends with UINT32_MAX.
    size_t offset = 0xA02BB4;
    uint32_t type{};
    for (;; offset += 8)
    {
        REQUIRE(offset + 8 <= savestate.size());
        std::memcpy(&type, savestate.data() + offset, sizeof(type));
        REQUIRE(type != UINT32_MAX);
        if (type == Core::Interrupt::SPECIAL_INT) break;
    }
    const uint32_t count = 0x20000000;
    std::memcpy(savestate.data() + offset + 4, &count, sizeof(count));

    Core::CoreResult result{};
    Core::Savestates::do_memory(
        savestate, Core::CoreSTJob::Load,
        [&](const Core::CoreSTCallbackInfo &info, const std::vector<uint8_t> &) { result = info.result; }, true);
    Core::Savestates::do_work();

    REQUIRE(result == Core::CoreResult::Res_Ok);
    const auto *event = state().interrupts.queue;
    while (event && event->type != Core::Interrupt::SPECIAL_INT) event = event->next;
    REQUIRE(event != nullptr);
    REQUIRE(event->count == 0);
    state().core_executing = false;
}
