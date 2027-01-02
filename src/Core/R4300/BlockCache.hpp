/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace Core::R4300
{
struct precomp_block;
struct precomp_instr;
enum class InstructionOpcode : uint16_t;

struct Fragment
{
    int32_t end;
    // Whether the code can't continue behind the end, as opposed to having been cut off.
    bool complete;
};

/** Returns whether the block's code can continue in the following pages. */
bool can_leave_page(const precomp_block &block);
/** Finds the end of the code that gets compiled when entering a block at an instruction. */
Fragment find_fragment(const int32_t *source, const precomp_block &block, int32_t start);
/**
 * Finds the rest of the function that a fragment belongs to. Returns the end of each of its parts, starting with the
 * fragment itself. Every part ends with a jump, so the ones behind it only get entered by branches. They always are the
 * same fragments that entering the block there would find.
 */
std::vector<int32_t> find_function_parts(const int32_t *source, const precomp_block &block, int32_t start, int32_t end);
/** Returns whether code in the block can branch to an address without looking up another block. */
bool is_local_address(const precomp_block &block, uint32_t addr);
/** Marks the code of a page as outdated, along with the blocks that run into the page. */
void invalidate_page(uint32_t page);
precomp_block &get_or_create_block(uint32_t addr);
/** Returns whether code has been compiled from an address, whose page needs to have a valid block. */
bool is_compiled_from(uint32_t addr);
void init_blocks();
void free_blocks();
void init_block(precomp_block &block);
/** Decodes an instruction of a block, and picks its handler. Its address has to be set already. */
InstructionOpcode prepare_instruction(
    precomp_instr &instruction, uint32_t word, const precomp_block &block, bool delay_slot_nop);
void prepare_block(int32_t *source, precomp_block *block, uint32_t addr);
/**
 * Gets the memory that holds the instructions of a block, starting with the first one of its page. The address is in
 * that page. Raises a TLB exception and returns null if it isn't mapped.
 */
int32_t *find_source(const precomp_block &block, uint32_t addr);
void recompile(uint32_t addr);

#ifdef MUPEN64RR_ENABLE_DYNAREC
/** Reads the instruction at an address, which raises a TLB exception and returns nothing if it isn't mapped. */
std::optional<uint32_t> fetch_instruction(uint32_t addr);
/**
 * Decodes an instruction for running it on its own. Its address has to be set already. Without a block, branches use
 * the handlers that look up their target.
 */
void decode_detached(precomp_instr &instruction, uint32_t word, const precomp_block *block = nullptr);
#endif
} // namespace Core::R4300
