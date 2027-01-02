/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <smmintrin.h>

struct alignas(16) AdpcmBook
{
    __m128i hist_lo, hist_hi;
    __m128i res_lo[2];
    __m128i res_hi[4];
};

extern uint16_t adpcmtable[0x100];
extern AdpcmBook adpcm_books[16];

static inline void precompute_adpcm_book(uint32_t entry)
{
    const auto *book = adpcmtable + entry * 16;
    const __m128i book1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(book));
    const __m128i book2 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(book + 8));

    auto &dst = adpcm_books[entry];
    dst.hist_lo = _mm_shuffle_epi32(_mm_unpacklo_epi16(book1, book2), _MM_SHUFFLE(2, 3, 0, 1));
    dst.hist_hi = _mm_shuffle_epi32(_mm_unpackhi_epi16(book1, book2), _MM_SHUFFLE(2, 3, 0, 1));

    __m128i coefficients = _mm_or_si128(_mm_slli_si128(book2, 2), _mm_cvtsi32_si128(2048));
    for (int i = 0; i < 4; ++i)
    {
        const __m128i next = _mm_slli_si128(coefficients, 2);
        if (i < 2) dst.res_lo[i] = _mm_shuffle_epi32(_mm_unpacklo_epi16(coefficients, next), _MM_SHUFFLE(2, 3, 0, 1));
        dst.res_hi[i] = _mm_shuffle_epi32(_mm_unpackhi_epi16(coefficients, next), _MM_SHUFFLE(2, 3, 0, 1));
        coefficients = _mm_slli_si128(coefficients, 4);
    }
}

static inline void load_adpcm_table(const uint16_t *table, uint32_t byte_count)
{
    const uint32_t groups = std::min<uint32_t>(byte_count >> 4, 32);
    for (uint32_t x = 0; x < groups; ++x)
    {
        adpcmtable[0x1 + (x << 3)] = table[0];
        adpcmtable[0x0 + (x << 3)] = table[1];
        adpcmtable[0x3 + (x << 3)] = table[2];
        adpcmtable[0x2 + (x << 3)] = table[3];
        adpcmtable[0x5 + (x << 3)] = table[4];
        adpcmtable[0x4 + (x << 3)] = table[5];
        adpcmtable[0x7 + (x << 3)] = table[6];
        adpcmtable[0x6 + (x << 3)] = table[7];
        table += 8;
    }

    const uint32_t entries = std::min<uint32_t>((groups + 1) >> 1, 16);
    for (uint32_t e = 0; e < entries; ++e) precompute_adpcm_book(e);
}

template <int SampleBits>
static inline __m128i decode_adpcm_residuals(const uint8_t *buffer, int input_base, uint16_t &input_offset, int shift)
{
    const int pos = input_base + input_offset;
    const int aligned = pos & ~3;
    const int align = pos & 3;
    const __m128i raw = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(buffer + aligned));

    if constexpr (SampleBits == 4)
    {
        input_offset += 4;
        // Bytes in the 8-byte word-swapped window for logical bytes b0, b1, b2, b3:
        // align 0: 3, 2, 1, 0 | align 1: 2, 1, 0, 7 | align 2: 1, 0, 7, 6 | align 3: 0, 7, 6, 5
        // Place bk into high byte of even lane (<< 8) and low byte of odd lane (then * 4096 = << 12).
        static const __m128i masks[4] = {
            _mm_setr_epi8(-1, 3, 3, -1, -1, 2, 2, -1, -1, 1, 1, -1, -1, 0, 0, -1),
            _mm_setr_epi8(-1, 2, 2, -1, -1, 1, 1, -1, -1, 0, 0, -1, -1, 7, 7, -1),
            _mm_setr_epi8(-1, 1, 1, -1, -1, 0, 0, -1, -1, 7, 7, -1, -1, 6, 6, -1),
            _mm_setr_epi8(-1, 0, 0, -1, -1, 7, 7, -1, -1, 6, 6, -1, -1, 5, 5, -1),
        };
        const __m128i unpacked = _mm_shuffle_epi8(raw, masks[align]);
        const __m128i shifted = _mm_mullo_epi16(unpacked, _mm_setr_epi16(1, 4096, 1, 4096, 1, 4096, 1, 4096));
        const __m128i masked = _mm_and_si128(shifted, _mm_set1_epi16(static_cast<int16_t>(0xF000)));
        return _mm_sra_epi16(masked, _mm_cvtsi32_si128(shift));
    }
    else
    {
        static_assert(SampleBits == 2);
        input_offset += 2;
        static const __m128i masks[4] = {
            _mm_setr_epi8(3, -1, 3, -1, 3, -1, 3, -1, 2, -1, 2, -1, 2, -1, 2, -1),
            _mm_setr_epi8(2, -1, 2, -1, 2, -1, 2, -1, 1, -1, 1, -1, 1, -1, 1, -1),
            _mm_setr_epi8(1, -1, 1, -1, 1, -1, 1, -1, 0, -1, 0, -1, 0, -1, 0, -1),
            _mm_setr_epi8(0, -1, 0, -1, 0, -1, 0, -1, 7, -1, 7, -1, 7, -1, 7, -1),
        };
        const __m128i unpacked = _mm_shuffle_epi8(raw, masks[align]);
        const __m128i shifted = _mm_mullo_epi16(
            unpacked, _mm_setr_epi16(1 << 8, 1 << 10, 1 << 12, 1 << 14, 1 << 8, 1 << 10, 1 << 12, 1 << 14));
        const __m128i masked = _mm_and_si128(shifted, _mm_set1_epi16(static_cast<int16_t>(0xC000)));
        return _mm_sra_epi16(masked, _mm_cvtsi32_si128(shift));
    }
}

static inline __m128i filter_adpcm_residuals(__m128i residuals, const AdpcmBook &book, __m128i previous_samples)
{
    const __m128i history =
        _mm_shuffle_epi32(_mm_shufflehi_epi16(previous_samples, _MM_SHUFFLE(2, 3, 0, 1)), _MM_SHUFFLE(3, 3, 3, 3));
    const __m128i p0 = _mm_shuffle_epi32(residuals, _MM_SHUFFLE(0, 0, 0, 0));
    const __m128i p1 = _mm_shuffle_epi32(residuals, _MM_SHUFFLE(1, 1, 1, 1));
    const __m128i p2 = _mm_shuffle_epi32(residuals, _MM_SHUFFLE(2, 2, 2, 2));
    const __m128i p3 = _mm_shuffle_epi32(residuals, _MM_SHUFFLE(3, 3, 3, 3));

    __m128i low = _mm_madd_epi16(book.hist_lo, history);
    low = _mm_add_epi32(low, _mm_madd_epi16(book.res_lo[0], p0));
    low = _mm_add_epi32(low, _mm_madd_epi16(book.res_lo[1], p1));

    __m128i high = _mm_madd_epi16(book.hist_hi, history);
    high = _mm_add_epi32(high, _mm_madd_epi16(book.res_hi[0], p0));
    high = _mm_add_epi32(high, _mm_madd_epi16(book.res_hi[1], p1));
    high = _mm_add_epi32(high, _mm_madd_epi16(book.res_hi[2], p2));
    high = _mm_add_epi32(high, _mm_madd_epi16(book.res_hi[3], p3));

    return _mm_packs_epi32(_mm_srai_epi32(low, 11), _mm_srai_epi32(high, 11));
}

template <int SampleBits>
static inline void decode_adpcm(uint8_t *buffer, int input_base, uint16_t input_offset, int output_offset, int count,
    uint8_t flags, uint8_t *rdram, uint32_t address, uint32_t loop_address)
{
    auto *out = buffer + output_offset;
    if (flags & 1)
        std::memset(out, 0, 32);
    else
        std::memcpy(out, rdram + (flags & 2 ? loop_address : address), 32);

    __m128i history = _mm_loadu_si128(reinterpret_cast<const __m128i *>(out + 16));
    out += 32;
    for (; count > 0; count -= 32)
    {
        const uint8_t header = buffer[(input_base + input_offset++) ^ 3];
        const int shift = std::max(16 - SampleBits - (header >> 4), 0);
        const auto &book = adpcm_books[header & 0xf];

        const __m128i first = decode_adpcm_residuals<SampleBits>(buffer, input_base, input_offset, shift);
        const __m128i second = decode_adpcm_residuals<SampleBits>(buffer, input_base, input_offset, shift);

        const __m128i first_samples = filter_adpcm_residuals(first, book, history);
        const __m128i second_samples = filter_adpcm_residuals(second, book, first_samples);

        _mm_storeu_si128(reinterpret_cast<__m128i *>(out), first_samples);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(out + 16), second_samples);
        history = second_samples;
        out += 32;
    }
    std::memcpy(rdram + address, out - 32, 32);
}
