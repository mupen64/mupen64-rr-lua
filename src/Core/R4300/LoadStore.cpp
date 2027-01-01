/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

// The loads and stores of the cached interpreter.

#include "BlockCache.hpp"
#include "Exception.hpp"
#include "Macros.hpp"
#include "Ops.hpp"
#include "R4300.hpp"
#include <Memory/Memory.hpp>
#include <Memory/TLB.hpp>
#include <R4300/Precomp.hpp>
#ifdef MUPEN64RR_ENABLE_DYNAREC
#include <R4300/Dynarec/Codegen.hpp>
#endif
#include <cstdint>
#include <type_traits>

namespace Core::R4300
{
namespace
{
void check_memory()
{
    // The code might have been compiled for the other one of the cached and uncached addresses.
    constexpr uint32_t alias_bit = 0x20000000;
    for (const uint32_t address : {g_state.address, g_state.address ^ alias_bit})
    {
        const auto page = address >> 12;
        if (g_state.invalid_code[page] || !is_compiled_from(address)) continue;

        invalidate_page(page);
#ifdef MUPEN64RR_ENABLE_DYNAREC
        Dynarec::invalidate_rdram_page(address);
#endif
    }
}

uint64_t *load_target(int64_t *rt, uint64_t &sink)
{
    return rt == g_state.reg ? &sink : reinterpret_cast<uint64_t *>(rt);
}

// Raises an address error exception if the address isn't aligned to the size of T.
template <typename T> bool check_alignment(uint32_t address, int32_t write)
{
    if constexpr (sizeof(T) > 1)
    {
        if (address & (sizeof(T) - 1))
        {
            g_state.PC--;
            Exception::address_error_exception(address, write);
            return false;
        }
    }
    return true;
}

template <typename T> void read_memory()
{
    if constexpr (sizeof(T) == 1)
        Memory::read_byte_in_memory();
    else if constexpr (sizeof(T) == 2)
        Memory::read_hword_in_memory();
    else if constexpr (sizeof(T) == 4)
        Memory::read_word_in_memory();
    else
        Memory::read_dword_in_memory();
}

// Stores a value at the current address and invalidates the code that it overwrites.
template <typename T> void write_memory(T value)
{
    if constexpr (sizeof(T) == 1)
    {
        g_state.byte = value;
        Memory::write_byte_in_memory();
    }
    else if constexpr (sizeof(T) == 2)
    {
        g_state.hword = value;
        Memory::write_hword_in_memory();
    }
    else if constexpr (sizeof(T) == 4)
    {
        g_state.word = value;
        Memory::write_word_in_memory();
    }
    else
    {
        g_state.dword = value;
        Memory::write_dword_in_memory();
    }
    check_memory();
}

// LB to LD. Signed types sign-extend the value.
template <typename T> void load()
{
    uint64_t sink = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    const uint32_t address = lsaddr();
    if (!check_alignment<T>(address, 0)) return;
    g_state.address = address;
    g_state.rdword = load_target(rt, sink);
    read_memory<T>();
    if constexpr (std::is_signed_v<T> && sizeof(T) < sizeof(int64_t))
        if (g_state.address && rt != g_state.reg) lsrt() = static_cast<T>(lsrt());
}

// SB to SD.
template <typename T> void store()
{
    g_state.PC++;
    const uint32_t address = lsaddr();
    if (!check_alignment<T>(address, 1)) return;
    g_state.address = address;
    // SB and SH also set the whole word, which some devices read.
    if constexpr (sizeof(T) < sizeof(uint32_t)) g_state.word = static_cast<uint32_t>(lsrt());
    write_memory<T>(lsrt());
}

// LWL and LDL load the bytes from the address up to the end of the word or doubleword into the upper bytes of $rt.
template <typename T> void load_left()
{
    constexpr uint32_t offset_mask = sizeof(T) - 1;
    uint64_t word = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    const bool write_rt = rt != g_state.reg;
    const uint32_t offset = lsaddr() & offset_mask;
    g_state.address = lsaddr() & ~offset_mask;
    if (offset == 0)
    {
        g_state.rdword = load_target(rt, word);
        read_memory<T>();
    }
    else
    {
        g_state.rdword = &word;
        read_memory<T>();
        const uint32_t shift = offset * 8;
        if (g_state.address && write_rt) lsrt() = (lsrt() & ((uint64_t{1} << shift) - 1)) | (word << shift);
    }
    if constexpr (sizeof(T) == sizeof(uint32_t))
        if (g_state.address && write_rt) sign_extended(lsrt());
}

// LWR and LDR load the bytes from the start of the word or doubleword up to the address into the lower bytes of $rt.
// LWR only sign-extends the register if it loads the whole word.
template <typename T> void load_right()
{
    constexpr uint32_t offset_mask = sizeof(T) - 1;
    uint64_t word = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    const bool write_rt = rt != g_state.reg;
    const uint32_t offset = lsaddr() & offset_mask;
    g_state.address = lsaddr() & ~offset_mask;
    if (offset == offset_mask)
    {
        g_state.rdword = load_target(rt, word);
        read_memory<T>();
        if constexpr (sizeof(T) == sizeof(uint32_t))
            if (g_state.address && write_rt) sign_extended(lsrt());
    }
    else
    {
        g_state.rdword = &word;
        read_memory<T>();
        const uint32_t shift = (offset_mask - offset) * 8;
        const uint64_t loaded = static_cast<T>(~T{0}) >> shift;
        if (g_state.address && write_rt) lsrt() = (lsrt() & ~loaded) | ((word >> shift) & loaded);
    }
}

// SWL and SDL replace the bytes from the address up to the end of the word or doubleword with the upper bytes of $rt.
template <typename T> void store_left()
{
    constexpr uint32_t offset_mask = sizeof(T) - 1;
    uint64_t old_word = 0;
    g_state.PC++;
    if (!TLB::check_store(lsaddr())) return;
    const uint32_t offset = lsaddr() & offset_mask;
    // SWL writes a single byte at the last offset, unlike SDL.
    if constexpr (sizeof(T) == sizeof(uint32_t))
    {
        if (offset == offset_mask)
        {
            g_state.address = lsaddr();
            const auto value = static_cast<uint8_t>(lsrt() >> 24);
            g_state.word = value;
            write_memory<uint8_t>(value);
            return;
        }
    }
    g_state.address = lsaddr() & ~offset_mask;
    if (offset != 0)
    {
        g_state.rdword = &old_word;
        read_memory<T>();
        if (!g_state.address) return;
    }
    const uint32_t shift = offset * 8;
    const T kept = shift ? static_cast<T>(old_word) & static_cast<T>(~(static_cast<T>(~T{0}) >> shift)) : 0;
    write_memory<T>((static_cast<T>(lsrt()) >> shift) | kept);
}

// SWR and SDR replace the bytes from the start of the word or doubleword up to the address with the lower bytes of $rt.
template <typename T> void store_right()
{
    constexpr uint32_t offset_mask = sizeof(T) - 1;
    uint64_t old_word = 0;
    g_state.PC++;
    if (!TLB::check_store(lsaddr())) return;
    const uint32_t offset = lsaddr() & offset_mask;
    g_state.address = lsaddr() & ~offset_mask;
    if (offset != offset_mask)
    {
        g_state.rdword = &old_word;
        read_memory<T>();
        if (!g_state.address) return;
    }
    const uint32_t shift = (offset_mask - offset) * 8;
    const T kept = shift ? static_cast<T>(old_word) & static_cast<T>(~(static_cast<T>(~T{0}) << shift)) : 0;
    write_memory<T>((static_cast<T>(lsrt()) << shift) | kept);
}

// LL and LLD.
template <typename T> void load_linked()
{
    uint64_t sink = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    const uint32_t address = lsaddr();
    if (!check_alignment<T>(address, 0)) return;
    g_state.address = address;
    g_state.rdword = load_target(rt, sink);
    read_memory<T>();
    if (!g_state.address) return;

    const uint32_t paddr =
        ((address < 0x80000000u || address >= 0xC0000000u) ? g_state.address : address) & 0x1FFFFFFFu;
    LLAddr() = paddr >> 4;
    if constexpr (sizeof(T) == sizeof(uint32_t))
        if (rt != g_state.reg) sign_extended(lsrt());
    g_state.llbit = 1;
}

// SC and SCD.
template <typename T> void store_conditional()
{
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    if (!g_state.llbit)
    {
        if (rt != g_state.reg) lsrt() = 0;
        return;
    }

    const uint32_t address = lsaddr();
    if (!check_alignment<T>(address, 1)) return;
    g_state.address = address;
    write_memory<T>(lsrt());
    if (g_state.address)
    {
        g_state.llbit = 0;
        if (rt != g_state.reg) lsrt() = 1;
    }
}
} // namespace

void LB()
{
    load<int8_t>();
}

void LH()
{
    load<int16_t>();
}

void LW()
{
    load<int32_t>();
}

void LD()
{
    load<uint64_t>();
}

void LBU()
{
    load<uint8_t>();
}

void LHU()
{
    load<uint16_t>();
}

void LWU()
{
    load<uint32_t>();
}

void SB()
{
    store<uint8_t>();
}

void SH()
{
    store<uint16_t>();
}

void SW()
{
    store<uint32_t>();
}

void SD()
{
    store<uint64_t>();
}

void LWL()
{
    load_left<uint32_t>();
}

void LDL()
{
    load_left<uint64_t>();
}

void LWR()
{
    load_right<uint32_t>();
}

void LDR()
{
    load_right<uint64_t>();
}

void SWL()
{
    store_left<uint32_t>();
}

void SDL()
{
    store_left<uint64_t>();
}

void SWR()
{
    store_right<uint32_t>();
}

void SDR()
{
    store_right<uint64_t>();
}

void LL()
{
    load_linked<uint32_t>();
}

void LLD()
{
    load_linked<uint64_t>();
}

void SC()
{
    store_conditional<uint32_t>();
}

void SCD()
{
    store_conditional<uint64_t>();
}

void CACHE()
{
    g_state.PC++;
}

void LWC1()
{
    uint64_t temp;
    if (check_cop1_unusable()) return;
    g_state.PC++;
    const uint32_t address = lslfaddr();
    if (!check_alignment<uint32_t>(address, 0)) return;
    g_state.address = address;
    g_state.rdword = &temp;
    Memory::read_word_in_memory();
    if (g_state.address) *((int32_t *)g_state.reg_cop1_simple[lslfft()]) = *g_state.rdword;
}

void LDC1()
{
    if (check_cop1_unusable()) return;
    g_state.PC++;
    const uint32_t address = lslfaddr();
    if (!check_alignment<uint64_t>(address, 0)) return;
    g_state.address = address;
    g_state.rdword = (uint64_t *)g_state.reg_cop1_double[lslfft()];
    Memory::read_dword_in_memory();
}

void SWC1()
{
    if (check_cop1_unusable()) return;
    g_state.PC++;
    const uint32_t address = lslfaddr();
    if (!check_alignment<uint32_t>(address, 1)) return;
    g_state.address = address;
    write_memory<uint32_t>(*((int32_t *)g_state.reg_cop1_simple[lslfft()]));
}

void SDC1()
{
    if (check_cop1_unusable()) return;
    g_state.PC++;
    const uint32_t address = lslfaddr();
    if (!check_alignment<uint64_t>(address, 1)) return;
    g_state.address = address;
    write_memory<uint64_t>(*((uint64_t *)g_state.reg_cop1_double[lslfft()]));
}
} // namespace Core::R4300
