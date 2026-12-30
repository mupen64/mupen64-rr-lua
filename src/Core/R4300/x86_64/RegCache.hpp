/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/Precomp.hpp>
#include <R4300/Dynarec/AsmJitCompat.hpp>

#include <cstdint>

namespace Core::Dynarec
{
enum class FprWidth : uint8_t
{
    Single,
    Double,
};

void init_cache(R4300::precomp_instr *start);
void analyze_block_liveness(const int32_t *source, const R4300::precomp_block &block, int32_t start, int32_t end);
void clear_block_liveness();
void record_entry_dirty_registers();
void discard_loop_registers();
bool prepare_loop_link(R4300::precomp_instr &target);
/** Marks all cached registers as used, so that they get loaded when entering the code behind their last access. */
void use_cached_registers();
void begin_instruction_cop1_state();
bool try_skip_cop1_check();
Xmm allocate_fpr(uint8_t fpr, FprWidth width);
Xmm allocate_fpr_w(uint8_t fpr, FprWidth width);
Xmm reserve_fpr_w(uint8_t fpr, FprWidth width);
void commit_fpr_w(const Xmm &xmm, uint8_t fpr, FprWidth width);
void mark_fpr_dirty(const Xmm &xmm);
void flush_aliasing_fprs(uint8_t fpr, FprWidth width);
void free_all_registers();
void free_register(const asmjit::x86::Gp &reg);
// Every cached GPR, HI and LO holds its architectural 64-bit value.
// Word producers must extend their result before the next instruction.
asmjit::x86::Gp allocate_register(int64_t *addr);
asmjit::x86::Gp allocate_register_w(int64_t *addr);
asmjit::x86::Gp reserve_register_w(int64_t *addr);
void commit_register_w(const asmjit::x86::Gp &reg, int64_t *addr);
void build_wrapper(R4300::precomp_instr *, R4300::precomp_block *);
void build_wrappers(R4300::precomp_instr *, int32_t, int32_t, R4300::precomp_block *);
void allocate_register_manually(const asmjit::x86::Gp &reg, int64_t *addr);
void allocate_register_manually_w(const asmjit::x86::Gp &reg, int64_t *addr, bool load);
void simplify_access();
void write_back_registers_for_call();
void reload_registers_after_call(const int64_t *overwritten = nullptr);

struct CacheStateSnapshot
{
    static constexpr int32_t max_gpr_slots = 15;
    static constexpr int32_t max_xmm_slots = R4300::reg_cache_struct::xmm_register_count;
    int64_t *reg_content[max_gpr_slots]{};
    R4300::precomp_instr *last_access[max_gpr_slots]{};
    R4300::precomp_instr *free_since[max_gpr_slots]{};
    bool dirty[max_gpr_slots]{};
    bool cop1_checked{};
    bool cop1_checked_this_instr{};
    R4300::precomp_instr *xmm_last_access[max_xmm_slots]{};
    R4300::precomp_instr *xmm_free_since[max_xmm_slots]{};
    uint8_t xmm_fpr[max_xmm_slots]{};
    FprWidth xmm_width[max_xmm_slots]{};
    bool xmm_dirty[max_xmm_slots]{};
};

void set_cache_metadata_suppressed(bool suppressed);
CacheStateSnapshot save_cache_state();
void restore_cache_state(const CacheStateSnapshot &snapshot);
bool can_match_cache_state(const CacheStateSnapshot &target);
void emit_match_cache_state_spills(const CacheStateSnapshot &target);
/**
 * Writes all registers back, but keeps them cached for the instruction after a branch.
 * If the delay slot is annulled when the branch isn't taken, `annulled` has to be the state in front of the slot. Only
 * registers that hold the same guest register in both states are kept.
 */
void retain_registers(const CacheStateSnapshot *annulled = nullptr);
} // namespace Core::Dynarec
