/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cmath>
#include <cstring>
#include <emmintrin.h>

static void mat_cpy(float m0[4][4], const float m1[4][4])
{
    std::memcpy(m0, m1, 16 * sizeof(float));
}

template <int Lane> static __m128 broadcast_lane(__m128 row)
{
    return _mm_shuffle_ps(row, row, _MM_SHUFFLE(Lane, Lane, Lane, Lane));
}

static void mat_mul(float dst[4][4], const float m0[4][4], const float m1[4][4])
{
    const auto row0 = _mm_loadu_ps(m0[0]);
    const auto row1 = _mm_loadu_ps(m0[1]);
    const auto row2 = _mm_loadu_ps(m0[2]);
    const auto row3 = _mm_loadu_ps(m0[3]);

    const __m128 lhs[] = {_mm_loadu_ps(m1[0]), _mm_loadu_ps(m1[1]), _mm_loadu_ps(m1[2]), _mm_loadu_ps(m1[3])};

    for (int i = 0; i < 4; ++i)
    {
        const auto src = lhs[i];

        auto row = _mm_mul_ps(broadcast_lane<0>(src), row0);
        row = _mm_add_ps(row, _mm_mul_ps(broadcast_lane<1>(src), row1));
        row = _mm_add_ps(row, _mm_mul_ps(broadcast_lane<2>(src), row2));
        row = _mm_add_ps(row, _mm_mul_ps(broadcast_lane<3>(src), row3));
        _mm_storeu_ps(dst[i], row);
    }
}

static void mat_mul(float m0[4][4], const float m1[4][4])
{
    mat_mul(m0, m0, m1);
}

static inline void store_vec3(float *v, __m128 value)
{
    _mm_storel_epi64(reinterpret_cast<__m128i *>(v), _mm_castps_si128(value));
    _mm_store_ss(v + 2, broadcast_lane<2>(value));
}

static inline __m128 vec_transform(__m128 v, const float mtx[4][4])
{
    const auto x = _mm_mul_ps(broadcast_lane<0>(v), _mm_loadu_ps(mtx[0]));
    const auto y = _mm_mul_ps(broadcast_lane<1>(v), _mm_loadu_ps(mtx[1]));
    const auto z = _mm_mul_ps(broadcast_lane<2>(v), _mm_loadu_ps(mtx[2]));
    return _mm_add_ps(_mm_add_ps(x, y), z);
}

static inline __m128 vert_transform(__m128 position, const float mtx[4][4])
{
    return _mm_add_ps(vec_transform(position, mtx), _mm_loadu_ps(mtx[3]));
}

static inline __m128 dot_product(__m128 a, __m128 b)
{
    const auto products = _mm_mul_ps(a, b);
    return _mm_add_ss(_mm_add_ss(products, broadcast_lane<1>(products)), broadcast_lane<2>(products));
}

static inline __m128 vec_normalize(__m128 v)
{
    const auto length_squared = dot_product(v, v);
    if (_mm_cvtss_f32(length_squared) != 0.0f) [[likely]]
    {
        const auto inverse_length = _mm_div_ss(_mm_set_ss(1.0f), _mm_sqrt_ss(length_squared));
        v = _mm_mul_ps(v, broadcast_lane<0>(inverse_length));
    }
    return v;
}
