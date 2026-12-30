/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Main.hpp"
#include "HLE.hpp"
#include "ADPCM.hpp"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <format>
#include <smmintrin.h>

using namespace BuiltinTAS::TASRSP;

extern uint8_t BufferSpace[0x10008];

static void SPNOOP()
{
    assert(false && std::format("Unknown/Unimplemented Audio Command {} in ABI 2", inst1 >> 24).c_str());
}

extern uint16_t AudioInBuffer;  // 0x0000(T8)
extern uint16_t AudioOutBuffer; // 0x0002(T8)
extern uint16_t AudioCount;     // 0x0004(T8)
extern uint32_t loopval;        // 0x0010(T8)
extern uint32_t SEGMENTS[0x10];

bool isMKABI = false;
bool isZeldaABI = false;

static void LOADADPCM2()
{
    const uint32_t v0 = inst2 & 0xffffff;
    load_adpcm_table(reinterpret_cast<const uint16_t *>(g_plugin->rdram + v0), inst1 & 0xffff);
}

static void SETLOOP2()
{
    loopval = inst2 & 0xffffff; // No segment?
}

static void SETBUFF2()
{
    AudioInBuffer = uint16_t(inst1);            // 0x00
    AudioOutBuffer = uint16_t((inst2 >> 0x10)); // 0x02
    AudioCount = uint16_t(inst2);               // 0x04
}

static void ADPCM2()
{
    const uint8_t flags = inst1 >> 16;
    const uint32_t address = inst2 & 0xffffff;
    const int16_t count = static_cast<int16_t>(AudioCount);
    if (flags & 4)
        decode_adpcm<2>(BufferSpace, AudioInBuffer, 0, AudioOutBuffer, count, flags, g_plugin->rdram, address, loopval);
    else
        decode_adpcm<4>(BufferSpace, AudioInBuffer, 0, AudioOutBuffer, count, flags, g_plugin->rdram, address, loopval);
}

static void CLEARBUFF2()
{
    uint16_t addr = (uint16_t)(inst1 & 0xffff);
    uint16_t count = (uint16_t)(inst2 & 0xffff);
    if (count > 0) memset(BufferSpace + addr, 0, count);
}

static void LOADBUFF2()
{
    // Needs accuracy verification...
    uint32_t v0;
    uint32_t cnt = (((inst1 >> 0xC) + 3) & 0xFFC);
    v0 = (inst2 & 0xfffffc); // + SEGMENTS[(inst2>>24)&0xf];
    memcpy(BufferSpace + (inst1 & 0xfffc), g_plugin->rdram + v0, (cnt + 3) & 0xFFFC);
}

static void SAVEBUFF2()
{
    // Needs accuracy verification...
    uint32_t v0;
    uint32_t cnt = (((inst1 >> 0xC) + 3) & 0xFFC);
    v0 = (inst2 & 0xfffffc); // + SEGMENTS[(inst2>>24)&0xf];
    memcpy(g_plugin->rdram + v0, BufferSpace + (inst1 & 0xfffc), (cnt + 3) & 0xFFFC);
}

static void MIXER2()
{
    const uint16_t dmemin = static_cast<uint16_t>(inst2 >> 0x10);
    const uint16_t dmemout = static_cast<uint16_t>(inst2 & 0xFFFF);
    const int32_t count = static_cast<int32_t>((inst1 >> 12) & 0xFF0);
    const int16_t gain = static_cast<int16_t>(inst1 & 0xFFFF);
    mix_audio_buffer(reinterpret_cast<int16_t *>(BufferSpace + dmemout),
        reinterpret_cast<const int16_t *>(BufferSpace + dmemin), count, gain);
}

static void RESAMPLE2()
{
    resample_audio_per_tap(inst2 & 0xffffff, (inst1 & 0xffff) << 1, AudioInBuffer / 2, AudioOutBuffer / 2,
        ((AudioCount + 0xf) & 0xfff0) / 2, inst1 & 0x10000);
}

static void DMEMMOVE2()
{
    if ((inst2 & 0xffff) == 0) return;
    const uint32_t v0 = inst1 & 0xFFFF;
    const uint32_t v1 = inst2 >> 0x10;
    const uint32_t count = (inst2 + 3) & 0xfffc;
    dmem_move_buffer(BufferSpace, v1, v0, count);
}

uint32_t t3, s5, s6;
uint16_t env[8];

static void ENVSETUP1()
{
    uint32_t tmp;

    // fprintf (dfile, "ENVSETUP1: inst1 = %08X, inst2 = %08X\n", inst1, inst2);
    t3 = inst1 & 0xFFFF;
    tmp = (inst1 >> 0x8) & 0xFF00;
    env[4] = (uint16_t)tmp;
    tmp += t3;
    env[5] = (uint16_t)tmp;
    s5 = inst2 >> 0x10;
    s6 = inst2 & 0xFFFF;
    // fprintf (dfile, "	t3 = %X / s5 = %X / s6 = %X / env[4] = %X / env[5] = %X\n", t3, s5, s6, env[4], env[5]);
}

static void ENVSETUP2()
{
    uint32_t tmp;

    // fprintf (dfile, "ENVSETUP2: inst1 = %08X, inst2 = %08X\n", inst1, inst2);
    tmp = (inst2 >> 0x10);
    env[0] = (uint16_t)tmp;
    tmp += s5;
    env[1] = (uint16_t)tmp;
    tmp = inst2 & 0xffff;
    env[2] = (uint16_t)tmp;
    tmp += s6;
    env[3] = (uint16_t)tmp;
    // fprintf (dfile, "	env[0] = %X / env[1] = %X / env[2] = %X / env[3] = %X\n", env[0], env[1], env[2], env[3]);
}

static void ENVMIXER2()
{
    auto *input = reinterpret_cast<int16_t *>(BufferSpace + ((inst1 >> 12) & 0xff0));
    auto *dry_l = reinterpret_cast<int16_t *>(BufferSpace + ((inst2 >> 20) & 0xff0));
    auto *dry_r = reinterpret_cast<int16_t *>(BufferSpace + ((inst2 >> 12) & 0xff0));
    auto *wet_l = reinterpret_cast<int16_t *>(BufferSpace + ((inst2 >> 4) & 0xff0));
    auto *wet_r = reinterpret_cast<int16_t *>(BufferSpace + ((inst2 << 4) & 0xff0));
    const auto dry_l_mask = _mm_set1_epi16(-static_cast<int16_t>((inst1 & 0x2) >> 1));
    const auto dry_r_mask = _mm_set1_epi16(-static_cast<int16_t>(inst1 & 0x1));
    const auto wet_l_mask = _mm_set1_epi16(-static_cast<int16_t>((inst1 & 0x8) >> 1));
    const auto wet_r_mask = _mm_set1_epi16(-static_cast<int16_t>((inst1 & 0x4) >> 1));

    int32_t count = (inst1 >> 8) & 0xff;
    const int32_t adder = isMKABI ? 8 : 16;
    if (isMKABI)
    {
        inst1 = 0;
        t3 = 0;
    }
    else
    {
        s5 *= 2;
        s6 *= 2;
        t3 *= 2;
    }

    const bool swap_wet = inst1 & 0x10;
    const auto scale = [](__m128i samples, uint16_t gain, __m128i mask) {
        const auto gains = _mm_set1_epi16(static_cast<int16_t>(gain));
        const auto correction = _mm_and_si128(_mm_srai_epi16(samples, 15), gains);
        return _mm_xor_si128(_mm_sub_epi16(_mm_mulhi_epu16(samples, gains), correction), mask);
    };
    const auto accumulate = [](int16_t *buffer, __m128i samples) {
        auto *vector = reinterpret_cast<__m128i *>(buffer);
        _mm_storeu_si128(vector, _mm_adds_epi16(_mm_loadu_si128(vector), samples));
    };

    while (count > 0)
    {
        for (int32_t offset = 0; offset < adder; offset += 8)
        {
            const auto channel = offset / 8;
            const auto samples = _mm_loadu_si128(reinterpret_cast<const __m128i *>(input + offset));
            const auto left = scale(samples, env[channel], dry_l_mask);
            const auto right = scale(samples, env[channel + 2], dry_r_mask);
            const auto wet_left = scale(left, env[channel + 4], wet_l_mask);
            const auto wet_right = scale(right, env[channel + 4], wet_r_mask);
            accumulate(dry_l + offset, left);
            accumulate(dry_r + offset, right);
            accumulate(wet_l + offset, swap_wet ? wet_right : wet_left);
            accumulate(wet_r + offset, swap_wet ? wet_left : wet_right);
        }

        dry_l += adder;
        dry_r += adder;
        wet_l += adder;
        wet_r += adder;
        input += adder;
        count -= adder;
        env[0] += (uint16_t)s5;
        env[1] += (uint16_t)s5;
        env[2] += (uint16_t)s6;
        env[3] += (uint16_t)s6;
        env[4] += (uint16_t)t3;
        env[5] += (uint16_t)t3;
    }
}

static void DUPLICATE2()
{
    uint16_t Count = (inst1 >> 16) & 0xff;
    uint16_t In = inst1 & 0xffff;
    uint16_t Out = (inst2 >> 16);

    uint16_t buff[64];

    memcpy(buff, BufferSpace + In, 128);

    while (Count)
    {
        memcpy(BufferSpace + Out, buff, 128);
        Out += 128;
        Count--;
    }
}

/*
static void INTERL2 () { // Make your own...
    int16_t Count = inst1 & 0xffff;
    uint16_t  Out   = inst2 & 0xffff;
    uint16_t In     = (inst2 >> 16);

    int16_t *src,*dst,tmp;
    src=(int16_t *)&BufferSpace[In];
    dst=(int16_t *)&BufferSpace[Out];
    while(Count)
    {
        *(dst++)=*(src++);
        src++;
        *(dst++)=*(src++);
        src++;
        *(dst++)=*(src++);
        src++;
        *(dst++)=*(src++);
        src++;
        *(dst++)=*(src++);
        src++;
        *(dst++)=*(src++);
        src++;
        *(dst++)=*(src++);
        src++;
        *(dst++)=*(src++);
        src++;
        Count-=8;
    }
}
*/

static void INTERL2()
{
    int16_t Count = inst1 & 0xffff;
    uint16_t Out = inst2 & 0xffff;
    uint16_t In = (inst2 >> 16);

    uint8_t *src, *dst, tmp;
    src = (uint8_t *)(BufferSpace); //[In];
    dst = (uint8_t *)(BufferSpace); //[Out];
    while (Count)
    {
        *(int16_t *)(dst + (Out ^ 3)) = *(int16_t *)(src + (In ^ 3));
        Out += 2;
        In += 4;
        Count--;
    }
}

static void INTERLEAVE2()
{
    uint32_t count = (inst1 >> 12) & 0xFF0;
    uint16_t *outbuff;
    if (count == 0)
    {
        outbuff = reinterpret_cast<uint16_t *>(BufferSpace + AudioOutBuffer);
        count = AudioCount;
    }
    else
    {
        outbuff = reinterpret_cast<uint16_t *>(BufferSpace + (inst1 & 0xFFFF));
    }

    const uint32_t inR = inst2 & 0xFFFF;
    const uint32_t inL = (inst2 >> 16) & 0xFFFF;
    interleave_audio_buffer(outbuff, reinterpret_cast<const uint16_t *>(BufferSpace + inL),
        reinterpret_cast<const uint16_t *>(BufferSpace + inR), count);
}

static void ADDMIXER()
{
    int16_t Count = (inst1 >> 12) & 0x00ff0;
    uint16_t InBuffer = (inst2 >> 16);
    uint16_t OutBuffer = inst2 & 0xffff;

    int16_t *inp, *outp;
    int32_t temp;
    inp = (int16_t *)(BufferSpace + InBuffer);
    outp = (int16_t *)(BufferSpace + OutBuffer);
    for (int32_t cntr = 0; cntr < Count; cntr += 2)
    {
        temp = *outp + *inp;
        if (temp > 32767) temp = 32767;
        if (temp < -32768) temp = -32768;
        outp++;
        inp++;
    }
}

static void HILOGAIN()
{
    uint16_t cnt = inst1 & 0xffff;
    const uint16_t out = (inst2 >> 16) & 0xffff;
    const int16_t hi = static_cast<int16_t>((inst1 >> 4) & 0xf000);
    const uint16_t lo = (inst1 >> 20) & 0xf;
    auto *src = reinterpret_cast<int16_t *>(BufferSpace + out);

    const auto vhi = _mm_set1_epi32(hi);
    const auto vlo = _mm_set1_epi32(lo);
    while (cnt >= 8)
    {
        const auto v = _mm_cvtepi16_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(src)));
        const auto tmp = _mm_add_epi32(_mm_srai_epi32(_mm_mullo_epi32(v, vhi), 16), _mm_mullo_epi32(v, vlo));
        _mm_storel_epi64(reinterpret_cast<__m128i *>(src), _mm_packs_epi32(tmp, tmp));
        src += 4;
        cnt -= 8;
    }
    while (cnt)
    {
        const int32_t val = static_cast<int32_t>(*src);
        int32_t tmp = ((val * static_cast<int32_t>(hi)) >> 16) + static_cast<uint32_t>(val * lo);
        if (tmp > 32767)
            tmp = 32767;
        else if (tmp < -32768)
            tmp = -32768;
        *src = static_cast<int16_t>(tmp);
        src++;
        cnt -= 2;
    }
}

static void FILTER2()
{
    static int32_t cnt = 0;
    static int16_t *lutt6;
    static int16_t *lutt5;
    uint8_t *save = (g_plugin->rdram + (inst2 & 0xFFFFFF));
    uint8_t t4 = (uint8_t)((inst1 >> 0x10) & 0xFF);
    int32_t x;

    if (t4 > 1)
    {
        // Then set the cnt variable
        cnt = (inst1 & 0xFFFF);
        lutt6 = (int16_t *)save;
        //				memcpy (dmem+0xFE0, rsp.rdram+(inst2&0xFFFFFF), 0x10);
        return;
    }

    if (t4 == 0)
    {
        //				memcpy (dmem+0xFB0, rsp.rdram+(inst2&0xFFFFFF), 0x20);
        lutt5 = (int16_t *)(save + 0x10);
    }

    lutt5 = (int16_t *)(save + 0x10);

    //			lutt5 = (int16_t *)(dmem + 0xFC0);
    //			lutt6 = (int16_t *)(dmem + 0xFE0);
    for (x = 0; x < 8; x++)
    {
        int32_t a;
        a = (lutt5[x] + lutt6[x]) >> 1;
        lutt5[x] = lutt6[x] = (int16_t)a;
    }
    int16_t outbuff[0x3c0], *outp;
    const uint32_t inPtr = static_cast<uint32_t>(inst1 & 0xffff);
    const auto *inp1 = reinterpret_cast<const int16_t *>(save);
    outp = outbuff;
    const auto *inp2 = reinterpret_cast<const int16_t *>(BufferSpace + inPtr);

    const auto coeffs = _mm_shuffle_epi32(
        _mm_loadu_si128(reinterpret_cast<const __m128i *>(lutt6)), _MM_SHUFFLE(0, 1, 2, 3)); // [6, 7, 4, 5, 2, 3, 0, 1]
    const auto swap16 = _mm_setr_epi8(2, 3, 0, 1, 6, 7, 4, 5, 10, 11, 8, 9, 14, 15, 12, 13);
    const auto pack_trunc_swap = _mm_setr_epi8(4, 5, 0, 1, 12, 13, 8, 9, -1, -1, -1, -1, -1, -1, -1, -1);
    const auto rounding = _mm_set1_epi32(0x4000);

    auto prev_lin = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(inp1)), swap16);
    for (x = 0; x < cnt; x += 0x10)
    {
        const auto curr_lin = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(inp2)), swap16);

        const auto m0 = _mm_madd_epi16(_mm_alignr_epi8(curr_lin, prev_lin, 2), coeffs);
        const auto m1 = _mm_madd_epi16(_mm_alignr_epi8(curr_lin, prev_lin, 4), coeffs);
        const auto m2 = _mm_madd_epi16(_mm_alignr_epi8(curr_lin, prev_lin, 6), coeffs);
        const auto m3 = _mm_madd_epi16(_mm_alignr_epi8(curr_lin, prev_lin, 8), coeffs);
        const auto lo32 =
            _mm_srai_epi32(_mm_add_epi32(_mm_hadd_epi32(_mm_hadd_epi32(m0, m1), _mm_hadd_epi32(m2, m3)), rounding), 15);

        const auto m4 = _mm_madd_epi16(_mm_alignr_epi8(curr_lin, prev_lin, 10), coeffs);
        const auto m5 = _mm_madd_epi16(_mm_alignr_epi8(curr_lin, prev_lin, 12), coeffs);
        const auto m6 = _mm_madd_epi16(_mm_alignr_epi8(curr_lin, prev_lin, 14), coeffs);
        const auto m7 = _mm_madd_epi16(curr_lin, coeffs);
        const auto hi32 =
            _mm_srai_epi32(_mm_add_epi32(_mm_hadd_epi32(_mm_hadd_epi32(m4, m5), _mm_hadd_epi32(m6, m7)), rounding), 15);

        const auto lo16 = _mm_shuffle_epi8(lo32, pack_trunc_swap);
        const auto hi16 = _mm_shuffle_epi8(hi32, pack_trunc_swap);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(outp), _mm_unpacklo_epi64(lo16, hi16));

        prev_lin = curr_lin;
        inp2 += 8;
        outp += 8;
    }
    //			memcpy (rsp.rdram+(inst2&0xFFFFFF), dmem+0xFB0, 0x20);
    memcpy(save, inp2 - 8, 0x10);
    memcpy(BufferSpace + (inst1 & 0xffff), outbuff, cnt);
}

static void SEGMENT2()
{
    if (isZeldaABI)
    {
        FILTER2();
        return;
    }
    if ((inst1 & 0xffffff) == 0)
    {
        isMKABI = true;
        // SEGMENTS[(inst2>>24)&0xf] = (inst2 & 0xffffff);
    }
    else
    {
        isMKABI = false;
        isZeldaABI = true;
        FILTER2();
    }
}

static void UNKNOWN()
{
}

/*
void (*ABI2[0x20])() = {
    SPNOOP, ADPCM2, CLEARBUFF2, SPNOOP, SPNOOP, RESAMPLE2, SPNOOP, SEGMENT2,
    SETBUFF2, SPNOOP, DMEMMOVE2, LOADADPCM2, MIXER2, INTERLEAVE2, HILOGAIN, SETLOOP2,
    SPNOOP, INTERL2, ENVSETUP1, ENVMIXER2, LOADBUFF2, SAVEBUFF2, ENVSETUP2, SPNOOP,
    SPNOOP, SPNOOP, SPNOOP, SPNOOP, SPNOOP, SPNOOP, SPNOOP, SPNOOP
};*/

void (*ABI2[0x20])() = {SPNOOP, ADPCM2, CLEARBUFF2, UNKNOWN, ADDMIXER, RESAMPLE2, UNKNOWN, SEGMENT2, SETBUFF2,
    DUPLICATE2, DMEMMOVE2, LOADADPCM2, MIXER2, INTERLEAVE2, HILOGAIN, SETLOOP2, SPNOOP, INTERL2, ENVSETUP1, ENVMIXER2,
    LOADBUFF2, SAVEBUFF2, ENVSETUP2, SPNOOP, HILOGAIN, SPNOOP, DUPLICATE2, UNKNOWN, SPNOOP, SPNOOP, SPNOOP, SPNOOP};
/*
void (*ABI2[0x20])() = {
    SPNOOP , ADPCM2, CLEARBUFF2, SPNOOP, SPNOOP, RESAMPLE2  , SPNOOP  , SEGMENT2,
    SETBUFF2 , DUPLICATE2, DMEMMOVE2, LOADADPCM2, MIXER2, INTERLEAVE2, SPNOOP, SETLOOP2,
    SPNOOP, INTERL2 , ENVSETUP1, ENVMIXER2, LOADBUFF2, SAVEBUFF2, ENVSETUP2, SPNOOP,
    SPNOOP , SPNOOP, SPNOOP , SPNOOP    , SPNOOP  , SPNOOP    , SPNOOP  , SPNOOP
};
*/
/* NOTES:

  FILTER/SEGMENT - Still needs to be finished up... add FILTER?
  UNKNOWWN #27	 - Is this worth doing?  Looks like a pain in the ass just for WaveRace64
*/
