/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Main.hpp"
#include "HLE.hpp"
#include "ADPCM.hpp"

#include <cstdint>
#include <cstring>
#include <smmintrin.h>

using namespace BuiltinTAS::TASRSP;

/******** DMEM Memory Map for ABI 1 ***************
Address/Range		Description
-------------		-------------------------------
0x000..0x2BF		UCodeData
    0x000-0x00F		Constants  - 0000 0001 0002 FFFF 0020 0800 7FFF 4000
    0x010-0x02F		Function Jump Table (16 Functions * 2 bytes each = 32) 0x20
    0x030-0x03F		Constants  - F000 0F00 00F0 000F 0001 0010 0100 1000
    0x040-0x03F		Used by the Envelope Mixer (But what for?)
    0x070-0x07F		Used by the Envelope Mixer (But what for?)
0x2C0..0x31F		<Unknown>
0x320..0x35F		Segments
0x360				Audio In Buffer (Location)
0x362				Audio Out Buffer (Location)
0x364				Audio Buffer Size (Location)
0x366				Initial Volume for Left Channel
0x368				Initial Volume for Right Channel
0x36A				Auxillary Buffer #1 (Location)
0x36C				Auxillary Buffer #2 (Location)
0x36E				Auxillary Buffer #3 (Location)
0x370				Loop Value (shared location)
0x370				Target Volume (Left)
0x372				Ramp?? (Left)
0x374				Rate?? (Left)
0x376				Target Volume (Right)
0x378				Ramp?? (Right)
0x37A				Rate?? (Right)
0x37C				Dry??
0x37E				Wet??
0x380..0x4BF		Alist data
0x4C0..0x4FF		ADPCM CodeBook
0x500..0x5BF		<Unknown>
0x5C0..0xF7F		Buffers...
0xF80..0xFFF		<Unknown>
***************************************************/

static void SPNOOP()
{
}

uint32_t SEGMENTS[0x10]; // 0x0320
uint16_t AudioInBuffer;  // 0x0000(T8)
uint16_t AudioOutBuffer; // 0x0002(T8)
uint16_t AudioCount;     // 0x0004(T8)
int16_t Vol_Left;        // 0x0006(T8)
int16_t Vol_Right;       // 0x0008(T8)
uint16_t AudioAuxA;      // 0x000A(T8)
uint16_t AudioAuxC;      // 0x000C(T8)
uint16_t AudioAuxE;      // 0x000E(T8)
uint32_t loopval;        // 0x0010(T8) // Value set by A_SETLOOP : Possible conflict with SETVOLUME???
int16_t VolTrg_Left;     // 0x0010(T8)
int32_t VolRamp_Left;    // m_LeftVolTarget
int16_t VolTrg_Right;    // m_RightVol
int32_t VolRamp_Right;   // m_RightVolTarget
int16_t Env_Dry;         // 0x001C(T8)
int16_t Env_Wet;         // 0x001E(T8)

uint8_t BufferSpace[0x10008];

int16_t hleMixerWorkArea[256];
uint16_t adpcmtable[0x100];
AdpcmBook adpcm_books[16];

uint16_t ResampleLUT[0x200] = {0x0C39, 0x66AD, 0x0D46, 0xFFDF, 0x0B39, 0x6696, 0x0E5F, 0xFFD8, 0x0A44, 0x6669, 0x0F83,
    0xFFD0, 0x095A, 0x6626, 0x10B4, 0xFFC8, 0x087D, 0x65CD, 0x11F0, 0xFFBF, 0x07AB, 0x655E, 0x1338, 0xFFB6, 0x06E4,
    0x64D9, 0x148C, 0xFFAC, 0x0628, 0x643F, 0x15EB, 0xFFA1, 0x0577, 0x638F, 0x1756, 0xFF96, 0x04D1, 0x62CB, 0x18CB,
    0xFF8A, 0x0435, 0x61F3, 0x1A4C, 0xFF7E, 0x03A4, 0x6106, 0x1BD7, 0xFF71, 0x031C, 0x6007, 0x1D6C, 0xFF64, 0x029F,
    0x5EF5, 0x1F0B, 0xFF56, 0x022A, 0x5DD0, 0x20B3, 0xFF48, 0x01BE, 0x5C9A, 0x2264, 0xFF3A, 0x015B, 0x5B53, 0x241E,
    0xFF2C, 0x0101, 0x59FC, 0x25E0, 0xFF1E, 0x00AE, 0x5896, 0x27A9, 0xFF10, 0x0063, 0x5720, 0x297A, 0xFF02, 0x001F,
    0x559D, 0x2B50, 0xFEF4, 0xFFE2, 0x540D, 0x2D2C, 0xFEE8, 0xFFAC, 0x5270, 0x2F0D, 0xFEDB, 0xFF7C, 0x50C7, 0x30F3,
    0xFED0, 0xFF53, 0x4F14, 0x32DC, 0xFEC6, 0xFF2E, 0x4D57, 0x34C8, 0xFEBD, 0xFF0F, 0x4B91, 0x36B6, 0xFEB6, 0xFEF5,
    0x49C2, 0x38A5, 0xFEB0, 0xFEDF, 0x47ED, 0x3A95, 0xFEAC, 0xFECE, 0x4611, 0x3C85, 0xFEAB, 0xFEC0, 0x4430, 0x3E74,
    0xFEAC, 0xFEB6, 0x424A, 0x4060, 0xFEAF, 0xFEAF, 0x4060, 0x424A, 0xFEB6, 0xFEAC, 0x3E74, 0x4430, 0xFEC0, 0xFEAB,
    0x3C85, 0x4611, 0xFECE, 0xFEAC, 0x3A95, 0x47ED, 0xFEDF, 0xFEB0, 0x38A5, 0x49C2, 0xFEF5, 0xFEB6, 0x36B6, 0x4B91,
    0xFF0F, 0xFEBD, 0x34C8, 0x4D57, 0xFF2E, 0xFEC6, 0x32DC, 0x4F14, 0xFF53, 0xFED0, 0x30F3, 0x50C7, 0xFF7C, 0xFEDB,
    0x2F0D, 0x5270, 0xFFAC, 0xFEE8, 0x2D2C, 0x540D, 0xFFE2, 0xFEF4, 0x2B50, 0x559D, 0x001F, 0xFF02, 0x297A, 0x5720,
    0x0063, 0xFF10, 0x27A9, 0x5896, 0x00AE, 0xFF1E, 0x25E0, 0x59FC, 0x0101, 0xFF2C, 0x241E, 0x5B53, 0x015B, 0xFF3A,
    0x2264, 0x5C9A, 0x01BE, 0xFF48, 0x20B3, 0x5DD0, 0x022A, 0xFF56, 0x1F0B, 0x5EF5, 0x029F, 0xFF64, 0x1D6C, 0x6007,
    0x031C, 0xFF71, 0x1BD7, 0x6106, 0x03A4, 0xFF7E, 0x1A4C, 0x61F3, 0x0435, 0xFF8A, 0x18CB, 0x62CB, 0x04D1, 0xFF96,
    0x1756, 0x638F, 0x0577, 0xFFA1, 0x15EB, 0x643F, 0x0628, 0xFFAC, 0x148C, 0x64D9, 0x06E4, 0xFFB6, 0x1338, 0x655E,
    0x07AB, 0xFFBF, 0x11F0, 0x65CD, 0x087D, 0xFFC8, 0x10B4, 0x6626, 0x095A, 0xFFD0, 0x0F83, 0x6669, 0x0A44, 0xFFD8,
    0x0E5F, 0x6696, 0x0B39, 0xFFDF, 0x0D46, 0x66AD, 0x0C39};

static void CLEARBUFF()
{
    uint32_t addr = (uint32_t)(inst1 & 0xffff);
    uint32_t count = (uint32_t)(inst2 & 0xffff);
    addr &= 0xFFFC;
    memset(BufferSpace + addr, 0, (count + 3) & 0xFFFC);
}

static void ENVMIXER()
{
    uint8_t flags = (uint8_t)((inst1 >> 16) & 0xff);
    uint32_t addy = (inst2 & 0xFFFFFF);
    int16_t *inp = (int16_t *)(BufferSpace + AudioInBuffer);
    int16_t *out = (int16_t *)(BufferSpace + AudioOutBuffer);
    int16_t *aux1 = (int16_t *)(BufferSpace + AudioAuxA);
    int16_t *aux2 = (int16_t *)(BufferSpace + AudioAuxC);
    int16_t *aux3 = (int16_t *)(BufferSpace + AudioAuxE);

    int32_t LTrg, RTrg;
    int16_t Wet, Dry;
    int32_t LRamp, RRamp;
    int32_t LAdderStart, RAdderStart, LAdderEnd, RAdderEnd;

    if (flags & A_INIT)
    {
        Wet = (int16_t)Env_Wet;
        Dry = (int16_t)Env_Dry;
        LTrg = VolTrg_Left << 16;
        RTrg = VolTrg_Right << 16;
        LAdderStart = Vol_Left << 16;
        RAdderStart = Vol_Right << 16;
        LAdderEnd = Vol_Left * (int32_t)VolRamp_Left;
        RAdderEnd = Vol_Right * (int32_t)VolRamp_Right;
        LRamp = VolRamp_Left;
        RRamp = VolRamp_Right;
    }
    else
    {
        memcpy((uint8_t *)hleMixerWorkArea, g_plugin->rdram + addy, 80);
        Wet = *(int16_t *)(hleMixerWorkArea + 0);
        Dry = *(int16_t *)(hleMixerWorkArea + 2);
        LTrg = *(int32_t *)(hleMixerWorkArea + 4);
        RTrg = *(int32_t *)(hleMixerWorkArea + 6);
        LRamp = *(int32_t *)(hleMixerWorkArea + 8);
        RRamp = *(int32_t *)(hleMixerWorkArea + 10);
        LAdderEnd = *(int32_t *)(hleMixerWorkArea + 12);
        RAdderEnd = *(int32_t *)(hleMixerWorkArea + 14);
        LAdderStart = *(int32_t *)(hleMixerWorkArea + 16);
        RAdderStart = *(int32_t *)(hleMixerWorkArea + 18);
    }

    const __m128i vDry = _mm_set1_epi16(Dry);
    const __m128i vWet = _mm_set1_epi16(Wet);

    const auto advance = [](int32_t &start, int32_t &end, int32_t target, int32_t ramp) {
        if (start == target)
        {
            return _mm_set1_epi16(static_cast<int16_t>(target >> 16));
        }

        const int32_t step = static_cast<int32_t>(static_cast<uint32_t>(end) - static_cast<uint32_t>(start)) >> 3;
        const int32_t next_start = static_cast<int32_t>((static_cast<int64_t>(start) * ramp) >> 16);
        end = static_cast<int32_t>((static_cast<int64_t>(end) * ramp) >> 16);
        const auto last = static_cast<int64_t>(start) + 8 * static_cast<int64_t>(step);
        if (last < INT32_MIN || last > INT32_MAX)
        {
            auto acc = start;
            start = next_start;
            int16_t volume[8];
            for (int32_t x = 0; x < 8; ++x)
            {
                acc = static_cast<int32_t>(static_cast<uint32_t>(acc) + static_cast<uint32_t>(step));
                if (step <= 0 ? acc < target : acc > target)
                {
                    acc = target;
                    start = target;
                }
                volume[x ^ 1] = static_cast<int16_t>(acc >> 16);
            }
            return _mm_loadu_si128(reinterpret_cast<const __m128i *>(volume));
        }

        const auto step_vector = _mm_set1_epi32(step);
        auto first = _mm_add_epi32(
            _mm_set1_epi32(start), _mm_add_epi32(step_vector, _mm_set_epi32(2 * step, 3 * step, 0, step)));
        auto second = _mm_add_epi32(first, _mm_set1_epi32(4 * step));
        const auto targets = _mm_set1_epi32(target);
        if (step <= 0)
        {
            first = _mm_max_epi32(first, targets);
            second = _mm_max_epi32(second, targets);
            start = last < target ? target : next_start;
        }
        else
        {
            first = _mm_min_epi32(first, targets);
            second = _mm_min_epi32(second, targets);
            start = last > target ? target : next_start;
        }
        return _mm_packs_epi32(_mm_srai_epi32(first, 16), _mm_srai_epi32(second, 16));
    };

    const auto mix_loop = [&]<bool HasAux>() {
        const auto mix_vec = [](int16_t *dst, __m128i vinp, __m128i vgain) {
            auto *ptr_vec = reinterpret_cast<__m128i *>(dst);
            _mm_storeu_si128(ptr_vec, _mm_adds_epi16(_mm_loadu_si128(ptr_vec), _mm_mulhrs_epi16(vinp, vgain)));
        };

        uint32_t ptr = 0;
        int32_t y = 0;
        for (; y < AudioCount && (LAdderStart != LTrg || RAdderStart != RTrg); y += 0x10, ptr += 8)
        {
            const auto vlv = advance(LAdderStart, LAdderEnd, LTrg, LRamp);
            const auto vrv = advance(RAdderStart, RAdderEnd, RTrg, RRamp);
            const auto vmainL = _mm_mulhrs_epi16(vDry, vlv);
            const auto vmainR = _mm_mulhrs_epi16(vDry, vrv);
            const auto vinp = _mm_loadu_si128(reinterpret_cast<const __m128i *>(inp + ptr));
            mix_vec(out + ptr, vinp, vmainR);
            mix_vec(aux1 + ptr, vinp, vmainL);
            if constexpr (HasAux)
            {
                mix_vec(aux2 + ptr, vinp, _mm_mulhrs_epi16(vWet, vrv));
                mix_vec(aux3 + ptr, vinp, _mm_mulhrs_epi16(vWet, vlv));
            }
        }

        if (y < AudioCount)
        {
            const auto vlv = _mm_set1_epi16(static_cast<int16_t>(LTrg >> 16));
            const auto vrv = _mm_set1_epi16(static_cast<int16_t>(RTrg >> 16));
            const auto vmainL = _mm_mulhrs_epi16(vDry, vlv);
            const auto vmainR = _mm_mulhrs_epi16(vDry, vrv);
            const auto vauxL = _mm_mulhrs_epi16(vWet, vlv);
            const auto vauxR = _mm_mulhrs_epi16(vWet, vrv);
            for (; y < AudioCount; y += 0x10, ptr += 8)
            {
                const auto vinp = _mm_loadu_si128(reinterpret_cast<const __m128i *>(inp + ptr));
                mix_vec(out + ptr, vinp, vmainR);
                mix_vec(aux1 + ptr, vinp, vmainL);
                if constexpr (HasAux)
                {
                    mix_vec(aux2 + ptr, vinp, vauxR);
                    mix_vec(aux3 + ptr, vinp, vauxL);
                }
            }
        }
    };

    if (flags & A_AUX)
        mix_loop.template operator()<true>();
    else
        mix_loop.template operator()<false>();

    *(int16_t *)(hleMixerWorkArea + 0) = Wet;
    *(int16_t *)(hleMixerWorkArea + 2) = Dry;
    *(int32_t *)(hleMixerWorkArea + 4) = LTrg;
    *(int32_t *)(hleMixerWorkArea + 6) = RTrg;
    *(int32_t *)(hleMixerWorkArea + 8) = LRamp;
    *(int32_t *)(hleMixerWorkArea + 10) = RRamp;
    *(int32_t *)(hleMixerWorkArea + 12) = LAdderEnd;
    *(int32_t *)(hleMixerWorkArea + 14) = RAdderEnd;
    *(int32_t *)(hleMixerWorkArea + 16) = LAdderStart;
    *(int32_t *)(hleMixerWorkArea + 18) = RAdderStart;
    memcpy(g_plugin->rdram + addy, (uint8_t *)hleMixerWorkArea, 80);
}

static void ENVMIXERo()
{
    // Borrowed from RCP...
    uint8_t flags = (uint8_t)((inst1 >> 16) & 0xff);
    uint32_t addy = (inst2 & 0xffffff); // + SEGMENTS[(inst2>>24)&0xf];

    int16_t *inp = (int16_t *)(BufferSpace + AudioInBuffer);
    int16_t *out = (int16_t *)(BufferSpace + AudioOutBuffer);
    int16_t *aux1 = (int16_t *)(BufferSpace + AudioAuxA);
    int16_t *aux2 = (int16_t *)(BufferSpace + AudioAuxC);
    int16_t *aux3 = (int16_t *)(BufferSpace + AudioAuxE);

    int32_t i1, o1, a1, a2, a3;
    int32_t MainR;
    int32_t MainL;
    int32_t AuxR;
    int32_t AuxL;

    uint16_t AuxIncRate = 1;
    int16_t zero[8];
    memset(zero, 0, 16);
    if (flags & A_INIT)
    {
        MainR = (Env_Dry * VolTrg_Right + 0x10000) >> 15;
        MainL = (Env_Dry * VolTrg_Left + 0x10000) >> 15;
        AuxR = (Env_Wet * VolTrg_Right + 0x8000) >> 16;
        AuxL = (Env_Wet * VolTrg_Left + 0x8000) >> 16;
    }
    else
    {
        memcpy((uint8_t *)hleMixerWorkArea, (g_plugin->rdram + addy), 80);
        MainR = hleMixerWorkArea[0];
        MainL = hleMixerWorkArea[2];
        AuxR = hleMixerWorkArea[4];
        AuxL = hleMixerWorkArea[6];
    }
    if (!(flags & A_AUX))
    {
        AuxIncRate = 0;
        aux2 = aux3 = zero;
    }
    for (int32_t i = 0; i < AudioCount / 2; i++)
    {
        i1 = (int32_t)(*inp);
        inp++;
        o1 = (int32_t)*out;
        a1 = (int32_t)*aux1;
        a2 = (int32_t)*aux2;
        a3 = (int32_t)*aux3;

        o1 = ((o1 * 0x7fff) + (i1 * MainR) + 0x10000) >> 15;
        a2 = ((a2 * 0x7fff) + (i1 * AuxR) + 0x8000) >> 16;

        a1 = ((a1 * 0x7fff) + (i1 * MainL) + 0x10000) >> 15;
        a3 = ((a3 * 0x7fff) + (i1 * AuxL) + 0x8000) >> 16;

        if (o1 > 32767)
            o1 = 32767;
        else if (o1 < -32768)
            o1 = -32768;

        if (a1 > 32767)
            a1 = 32767;
        else if (a1 < -32768)
            a1 = -32768;

        if (a2 > 32767)
            a2 = 32767;
        else if (a2 < -32768)
            a2 = -32768;

        if (a3 > 32767)
            a3 = 32767;
        else if (a3 < -32768)
            a3 = -32768;

        *(out++) = o1;
        *(aux1++) = a1;
        *aux2 = a2;
        *aux3 = a3;
        aux2 += AuxIncRate;
        aux3 += AuxIncRate;
    }
    hleMixerWorkArea[0] = MainR;
    hleMixerWorkArea[2] = MainL;
    hleMixerWorkArea[4] = AuxR;
    hleMixerWorkArea[6] = AuxL;
    memcpy(g_plugin->rdram + addy, (uint8_t *)hleMixerWorkArea, 80);
}

template <bool shift_per_tap>
static void resample_audio(
    uint32_t address, uint32_t pitch, uint32_t source, uint32_t destination, int output_samples, bool initialize)
{
    auto *const buffer = reinterpret_cast<int16_t *>(BufferSpace);
    auto *const rdram = reinterpret_cast<uint16_t *>(g_plugin->rdram);
    auto *const saved_fraction = g_plugin->rdram + address + 10;
    const uint32_t state = address / 2;
    uint16_t fraction = 0;
    source -= 4;

    if (initialize)
    {
        for (uint32_t tap = 0; tap < 4; tap++) buffer[(source + tap) ^ 1] = 0;
    }
    else
    {
        for (uint32_t tap = 0; tap < 4; tap++) buffer[(source + tap) ^ 1] = rdram[(state + tap) ^ 1];
        std::memcpy(&fraction, saved_fraction, sizeof(fraction));
    }

    uint32_t position = (source << 16) | fraction;

    const auto eval_pair = [](__m128i samples, __m128i coeffs) {
        if constexpr (shift_per_tap)
        {
            const auto high = _mm_mulhi_epi16(samples, coeffs);
            const auto low = _mm_mullo_epi16(samples, coeffs);
            const auto scaled = _mm_add_epi16(_mm_slli_epi16(high, 1), _mm_srli_epi16(low, 15));
            const auto sum = _mm_madd_epi16(scaled, _mm_set1_epi16(1));
            return _mm_packs_epi32(_mm_hadd_epi32(sum, sum), _mm_setzero_si128());
        }
        else
        {
            const auto sum = _mm_madd_epi16(samples, coeffs);
            return _mm_packs_epi32(_mm_srai_epi32(_mm_hadd_epi32(sum, sum), 15), _mm_setzero_si128());
        }
    };

    const uint32_t first_src = source;
    const uint64_t end_pos =
        output_samples > 0 ? uint64_t{position} + static_cast<uint64_t>(output_samples - 1) * pitch : position;
    const uint32_t last_src = static_cast<uint32_t>(end_pos >> 16);
    const bool valid_span = output_samples > 0 && end_pos <= 0xFFFFFFFFull && last_src >= first_src &&
                            (last_src - first_src + 4) <= 2048 && (last_src + 4) < 0x8000;
    const uint32_t src_span = valid_span ? (last_src - first_src + 4) : 0;
    const bool overlaps =
        destination < last_src + 4 && (destination + static_cast<uint32_t>(output_samples)) > first_src;

    if (valid_span && !overlaps && (destination & 1) == 0)
    {
        int16_t linear_in[2064];
        const uint32_t aligned_start = first_src & ~1u;
        const uint32_t aligned_count = ((first_src - aligned_start) + src_span + 7) & ~7u;
        const auto swap16 = _mm_setr_epi8(2, 3, 0, 1, 6, 7, 4, 5, 10, 11, 8, 9, 14, 15, 12, 13);
        for (uint32_t j = 0; j < aligned_count; j += 8)
        {
            const auto v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(buffer + aligned_start + j));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(linear_in + j), _mm_shuffle_epi8(v, swap16));
        }
        const int16_t *const src_linear = linear_in + (first_src - aligned_start);

        int i = 0;
        if (pitch == 0x10000)
        {
            const auto *coefficients = ResampleLUT + (((position >> 10) & 0x3f) * 4);
            const auto c = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(coefficients));
            const auto coeffs = _mm_unpacklo_epi64(c, c);
            uint32_t idx = 0;
            for (; i + 1 < output_samples; i += 2, idx += 2, destination += 2, position += 2 * pitch)
            {
                const auto s0 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(src_linear + idx));
                const auto s1 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(src_linear + idx + 1));
                const auto packed = eval_pair(_mm_unpacklo_epi64(s0, s1), coeffs);
                const uint32_t swapped =
                    static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_shufflelo_epi16(packed, _MM_SHUFFLE(3, 2, 0, 1))));
                std::memcpy(buffer + destination, &swapped, sizeof(swapped));
            }
        }
        else
        {
            for (; i + 1 < output_samples; i += 2, destination += 2)
            {
                const uint32_t pos0 = position;
                const uint32_t pos1 = pos0 + pitch;
                position = pos1 + pitch;
                const auto s0 =
                    _mm_loadl_epi64(reinterpret_cast<const __m128i *>(src_linear + ((pos0 >> 16) - first_src)));
                const auto s1 =
                    _mm_loadl_epi64(reinterpret_cast<const __m128i *>(src_linear + ((pos1 >> 16) - first_src)));
                const auto c0 =
                    _mm_loadl_epi64(reinterpret_cast<const __m128i *>(ResampleLUT + (((pos0 >> 10) & 0x3f) * 4)));
                const auto c1 =
                    _mm_loadl_epi64(reinterpret_cast<const __m128i *>(ResampleLUT + (((pos1 >> 10) & 0x3f) * 4)));
                const auto packed = eval_pair(_mm_unpacklo_epi64(s0, s1), _mm_unpacklo_epi64(c0, c1));
                const uint32_t swapped =
                    static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_shufflelo_epi16(packed, _MM_SHUFFLE(3, 2, 0, 1))));
                std::memcpy(buffer + destination, &swapped, sizeof(swapped));
            }
        }

        if (i < output_samples)
        {
            const auto s0 =
                _mm_loadl_epi64(reinterpret_cast<const __m128i *>(src_linear + ((position >> 16) - first_src)));
            const auto c0 =
                _mm_loadl_epi64(reinterpret_cast<const __m128i *>(ResampleLUT + (((position >> 10) & 0x3f) * 4)));
            buffer[destination ^ 1] = static_cast<int16_t>(_mm_cvtsi128_si32(eval_pair(s0, c0)));
            destination++;
            position += pitch;
        }
    }
    else
    {
        const __m128i sample_order[2] = {
            _mm_setr_epi8(2, 3, 0, 1, 6, 7, 4, 5, -1, -1, -1, -1, -1, -1, -1, -1),
            _mm_setr_epi8(0, 1, 6, 7, 4, 5, 10, 11, -1, -1, -1, -1, -1, -1, -1, -1),
        };

        for (int i = 0; i < output_samples; i++)
        {
            source = position >> 16;
            const uint32_t odd = source & 1;
            const auto *base = buffer + (source - odd);
            const auto samples =
                _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(base)), sample_order[odd]);

            const auto *coefficients = ResampleLUT + (((position >> 10) & 0x3f) * 4);
            const auto coeffs = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(coefficients));
            buffer[destination ^ 1] = static_cast<int16_t>(_mm_cvtsi128_si32(eval_pair(samples, coeffs)));
            destination++;
            position += pitch;
        }
    }

    source = position >> 16;
    for (uint32_t tap = 0; tap < 4; tap++) rdram[(state + tap) ^ 1] = buffer[(source + tap) ^ 1];
    fraction = static_cast<uint16_t>(position);
    std::memcpy(saved_fraction, &fraction, sizeof(fraction));
}

void resample_audio_per_tap(
    uint32_t address, uint32_t pitch, uint32_t source, uint32_t destination, int output_samples, bool initialize)
{
    resample_audio<true>(address, pitch, source, destination, output_samples, initialize);
}

static void RESAMPLE()
{
    resample_audio<false>(inst2 & 0xffffff, (inst1 & 0xffff) << 1, AudioInBuffer / 2, AudioOutBuffer / 2,
        ((AudioCount + 0xf) & 0xfff0) / 2, inst1 & 0x10000);
}

static void SETVOL()
{
    // Might be better to unpack these depending on the flags...
    uint8_t flags = (uint8_t)((inst1 >> 16) & 0xff);
    uint16_t vol = (int16_t)(inst1 & 0xffff);
    uint16_t voltarg = (uint16_t)((inst2 >> 16) & 0xffff);
    uint16_t volrate = (uint16_t)((inst2 & 0xffff));

    if (flags & A_AUX)
    {
        Env_Dry = (int16_t)vol;     // m_MainVol
        Env_Wet = (int16_t)volrate; // m_AuxVol
        return;
    }

    if (flags & A_VOL)
    {
        // Set the Source(start) Volumes
        if (flags & A_LEFT)
        {
            Vol_Left = (int16_t)vol; // m_LeftVolume
        }
        else
        {
            // A_RIGHT
            Vol_Right = (int16_t)vol; // m_RightVolume
        }
        return;
    }

    // 0x370				Loop Value (shared location)
    // 0x370				Target Volume (Left)
    // uint16_t VolRamp_Left;	// 0x0012(T8)
    if (flags & A_LEFT)
    {
        // Set the Ramping values Target, Ramp
        VolTrg_Left = *(int16_t *)&inst1;
        VolRamp_Left = *(int32_t *)&inst2;
    }
    else
    {
        // A_RIGHT
        VolTrg_Right = *(int16_t *)&inst1;
        VolRamp_Right = *(int32_t *)&inst2;
    }
}

static void UNKNOWN()
{
}

static void SETLOOP()
{
    loopval = (inst2 & 0xffffff); // + SEGMENTS[(inst2>>24)&0xf];
}

static void ADPCM()
{
    const uint8_t flags = inst1 >> 16;
    const uint32_t address = inst2 & 0xffffff;
    decode_adpcm<4>(BufferSpace, AudioInBuffer, 0, AudioOutBuffer, static_cast<int16_t>(AudioCount), flags,
        g_plugin->rdram, address, loopval & 0x7fffff);
}

static void LOADBUFF()
{
    // memcpy causes static... endianess issue :(
    uint32_t v0;
    uint32_t cnt;
    if (AudioCount == 0) return;
    v0 = (inst2 & 0xfffffc); // + SEGMENTS[(inst2>>24)&0xf];
    memcpy(BufferSpace + (AudioInBuffer & 0xFFFC), g_plugin->rdram + v0, (AudioCount + 3) & 0xFFFC);
}

static void SAVEBUFF()
{
    // memcpy causes static... endianess issue :(
    uint32_t v0;
    uint32_t cnt;
    if (AudioCount == 0) return;
    v0 = (inst2 & 0xfffffc); // + SEGMENTS[(inst2>>24)&0xf];
    memcpy(g_plugin->rdram + v0, BufferSpace + (AudioOutBuffer & 0xFFFC), (AudioCount + 3) & 0xFFFC);
}

static void SEGMENT()
{
    // Should work
    SEGMENTS[(inst2 >> 24) & 0xf] = (inst2 & 0xffffff);
}

static void SETBUFF()
{
    // Should work ;-)
    if ((inst1 >> 0x10) & 0x8)
    {
        // A_AUX - Auxillary Sound Buffer Settings
        AudioAuxA = uint16_t(inst1);
        AudioAuxC = uint16_t((inst2 >> 0x10));
        AudioAuxE = uint16_t(inst2);
    }
    else
    {
        // A_MAIN - Main Sound Buffer Settings
        AudioInBuffer = uint16_t(inst1);            // 0x00
        AudioOutBuffer = uint16_t((inst2 >> 0x10)); // 0x02
        AudioCount = uint16_t(inst2);               // 0x04
    }
}

void dmem_move_buffer(uint8_t *buffer, uint32_t dst, uint32_t src, uint32_t count)
{
    if (((dst | src) & 3) == 0 && (dst <= src || dst >= src + count))
    {
        std::memmove(buffer + dst, buffer + src, count);
        return;
    }
    for (uint32_t cnt = 0; cnt < count; cnt++)
    {
        buffer[(cnt + dst) ^ 3] = buffer[(cnt + src) ^ 3];
    }
}

void interleave_audio_buffer(uint16_t *dst, const uint16_t *src_l, const uint16_t *src_r, uint32_t byte_count)
{
    uint32_t pairs = byte_count / 4;
    while (pairs >= 4)
    {
        const auto l = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src_l));
        const auto r = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src_r));
        const auto lo = _mm_shuffle_epi32(_mm_unpacklo_epi16(r, l), _MM_SHUFFLE(2, 3, 0, 1));
        const auto hi = _mm_shuffle_epi32(_mm_unpackhi_epi16(r, l), _MM_SHUFFLE(2, 3, 0, 1));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst), lo);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 8), hi);
        src_l += 8;
        src_r += 8;
        dst += 16;
        pairs -= 4;
    }
    for (uint32_t x = 0; x < pairs; x++)
    {
        const uint16_t left = *(src_l++);
        const uint16_t right = *(src_r++);
        *(dst++) = *(src_r++);
        *(dst++) = *(src_l++);
        *(dst++) = right;
        *(dst++) = left;
    }
}

void mix_audio_buffer(int16_t *dst, const int16_t *src, int32_t byte_count, int16_t gain)
{
    int32_t samples = byte_count / 2;
    int32_t i = 0;
    if (gain != -32768)
    {
        const auto vgain = _mm_set1_epi16(gain);
        for (; i + 8 <= samples; i += 8)
        {
            const auto vin = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + i));
            const auto vout = _mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + i));
            const auto hi = _mm_mulhi_epi16(vin, vgain);
            const auto lo = _mm_mullo_epi16(vin, vgain);
            const auto scaled = _mm_or_si128(_mm_slli_epi16(hi, 1), _mm_srli_epi16(lo, 15));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + i), _mm_adds_epi16(vout, scaled));
        }
    }
    else
    {
        const auto vgain = _mm_set1_epi32(gain);
        for (; i + 4 <= samples; i += 4)
        {
            const auto vin = _mm_cvtepi16_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(src + i)));
            const auto vout = _mm_cvtepi16_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(dst + i)));
            const auto scaled = _mm_srai_epi32(_mm_mullo_epi32(vin, vgain), 15);
            const auto sum = _mm_add_epi32(vout, scaled);
            _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + i), _mm_packs_epi32(sum, sum));
        }
    }
    const int32_t gain32 = gain;
    for (; i < samples; ++i)
    {
        int32_t temp = ((static_cast<int32_t>(src[i]) * gain32) >> 15) + dst[i];
        if (temp > 32767) temp = 32767;
        if (temp < -32768) temp = -32768;
        dst[i] = static_cast<int16_t>(temp);
    }
}

static void DMEMMOVE()
{
    if ((inst2 & 0xffff) == 0) return;
    const uint32_t v0 = inst1 & 0xFFFF;
    const uint32_t v1 = inst2 >> 0x10;
    const uint32_t count = (inst2 + 3) & 0xfffc;
    dmem_move_buffer(BufferSpace, v1, v0, count);
}

static void LOADADPCM()
{
    const uint32_t v0 = inst2 & 0xffffff;
    load_adpcm_table(reinterpret_cast<const uint16_t *>(g_plugin->rdram + v0), inst1 & 0xffff);
}

static void INTERLEAVE()
{
    const uint32_t inL = inst2 & 0xFFFF;
    const uint32_t inR = (inst2 >> 16) & 0xFFFF;
    interleave_audio_buffer(reinterpret_cast<uint16_t *>(BufferSpace + AudioOutBuffer),
        reinterpret_cast<const uint16_t *>(BufferSpace + inL), reinterpret_cast<const uint16_t *>(BufferSpace + inR),
        AudioCount);
}

static void MIXER()
{
    if (AudioCount == 0) return;
    const uint32_t dmemin = static_cast<uint16_t>(inst2 >> 0x10);
    const uint32_t dmemout = static_cast<uint16_t>(inst2 & 0xFFFF);
    const int16_t gain = static_cast<int16_t>(inst1 & 0xFFFF);
    mix_audio_buffer(reinterpret_cast<int16_t *>(BufferSpace + dmemout),
        reinterpret_cast<const int16_t *>(BufferSpace + dmemin), AudioCount, gain);
}

// TOP Performance Hogs:
// Command: ADPCM    - Calls:  48 - Total Time: 331226 - Avg Time:  6900.54 - Percent: 31.53%
// Command: ENVMIXER - Calls:  48 - Total Time: 408563 - Avg Time:  8511.73 - Percent: 38.90%
// Command: LOADBUFF - Calls:  56 - Total Time:  21551 - Avg Time:   384.84 - Percent:  2.05%
// Command: RESAMPLE - Calls:  48 - Total Time: 225922 - Avg Time:  4706.71 - Percent: 21.51%

// Command: ADPCM    - Calls:  48 - Total Time: 391600 - Avg Time:  8158.33 - Percent: 32.52%
// Command: ENVMIXER - Calls:  48 - Total Time: 444091 - Avg Time:  9251.90 - Percent: 36.88%
// Command: LOADBUFF - Calls:  58 - Total Time:  29945 - Avg Time:   516.29 - Percent:  2.49%
// Command: RESAMPLE - Calls:  48 - Total Time: 276354 - Avg Time:  5757.38 - Percent: 22.95%

void (*ABI1[0x20])() = {// TOP Performace Hogs: MIXER, RESAMPLE, ENVMIXER
    SPNOOP, ADPCM, CLEARBUFF, ENVMIXER, LOADBUFF, RESAMPLE, SAVEBUFF, UNKNOWN, SETBUFF, SETVOL, DMEMMOVE, LOADADPCM,
    MIXER, INTERLEAVE, UNKNOWN, SETLOOP, SPNOOP, SPNOOP, SPNOOP, SPNOOP, SPNOOP, SPNOOP, SPNOOP, SPNOOP, SPNOOP, SPNOOP,
    SPNOOP, SPNOOP, SPNOOP, SPNOOP, SPNOOP, SPNOOP};
