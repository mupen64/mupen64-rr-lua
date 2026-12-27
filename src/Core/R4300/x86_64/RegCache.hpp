/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

struct precomp_instr;
struct precomp_block;

enum class FprWidth : uint8_t
{
    Single,
    Double,
};

void init_cache(precomp_instr *start);
void analyze_block_liveness(const int32_t *source, const precomp_block &block, int32_t start);
void clear_block_liveness();
void begin_instruction_cop1_state();
bool try_skip_cop1_check();
int32_t allocate_fpr(uint8_t fpr, FprWidth width);
int32_t allocate_fpr_w(uint8_t fpr, FprWidth width);
void mark_fpr_dirty(int32_t xmm);
void flush_aliasing_fprs(uint8_t fpr, FprWidth width);
void free_all_registers();
void free_register(int32_t reg);
int32_t allocate_register(uintptr_t addr);
int32_t allocate_64_register1(uintptr_t addr);
int32_t allocate_64_register2(uintptr_t addr);
int32_t is64(uintptr_t addr);
void build_wrapper(precomp_instr *, precomp_block *);
void build_wrappers(precomp_instr *, int32_t, int32_t, precomp_block *);
int32_t lru_register();
int32_t allocate_register_w(uintptr_t addr);
void allocate_64_register_overwrite(uintptr_t addr, int32_t &low, int32_t &high);
int32_t allocate_64_register1_w(uintptr_t addr);
int32_t allocate_64_register2_w(uintptr_t addr);
void set_register_state(int32_t reg, uintptr_t addr, int32_t dirty);
void lock_register(int32_t reg);
void unlock_register(int32_t reg);
void allocate_register_manually(int32_t reg, uintptr_t addr);
void allocate_register_manually_w(int32_t reg, uintptr_t addr, int32_t load);
void force_32(int32_t reg);
int32_t lru_register_exc1(int32_t exc1);
void simplify_access();
void write_back_registers_for_call();
void reload_registers_after_call(uintptr_t overwritten = 0);
