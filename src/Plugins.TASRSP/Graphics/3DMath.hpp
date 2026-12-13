/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cmath>
#include <cstring>
#include <xmmintrin.h>

static void mat_cpy(float m0[4][4], const float m1[4][4])
{
    std::memcpy(m0, m1, 16 * sizeof(float));
}

template <int Lane> static __m128 broadcast_lane(__m128 row)
{
    return _mm_shuffle_ps(row, row, _MM_SHUFFLE(Lane, Lane, Lane, Lane));
}

static void mat_mul(float m0[4][4], const float m1[4][4])
{
    const auto row0 = _mm_loadu_ps(m0[0]);
    const auto row1 = _mm_loadu_ps(m0[1]);
    const auto row2 = _mm_loadu_ps(m0[2]);
    const auto row3 = _mm_loadu_ps(m0[3]);

    const __m128 lhs[] = {_mm_loadu_ps(m1[0]), _mm_loadu_ps(m1[1]), _mm_loadu_ps(m1[2]), _mm_loadu_ps(m1[3])};

    for (int i = 0; i < 4; ++i)
    {
        const auto src = lhs[i];

        auto row = _mm_add_ps(_mm_setzero_ps(), _mm_mul_ps(broadcast_lane<0>(src), row0));
        row = _mm_add_ps(row, _mm_mul_ps(broadcast_lane<1>(src), row1));
        row = _mm_add_ps(row, _mm_mul_ps(broadcast_lane<2>(src), row2));
        row = _mm_add_ps(row, _mm_mul_ps(broadcast_lane<3>(src), row3));
        _mm_storeu_ps(m0[i], row);
    }
}

static void vert_transform(float vtx[4], const float mtx[4][4])
{
    const float x = vtx[0];
    const float y = vtx[1];
    const float z = vtx[2];
    float result[4];
    for (int col = 0; col < 4; ++col)
    {
        result[col] = x * mtx[0][col] + y * mtx[1][col] + z * mtx[2][col] + mtx[3][col];
    }
    std::memcpy(vtx, result, sizeof result);
}

static void vec_transform(float vec[3], const float mtx[4][4])
{
    const auto x = _mm_mul_ps(_mm_set1_ps(vec[0]), _mm_loadu_ps(mtx[0]));
    const auto y = _mm_mul_ps(_mm_set1_ps(vec[1]), _mm_loadu_ps(mtx[1]));
    const auto z = _mm_mul_ps(_mm_set1_ps(vec[2]), _mm_loadu_ps(mtx[2]));
    const auto result = _mm_add_ps(_mm_add_ps(x, y), z);

    vec[0] = _mm_cvtss_f32(result);
    vec[1] = _mm_cvtss_f32(broadcast_lane<1>(result));
    vec[2] = _mm_cvtss_f32(broadcast_lane<2>(result));
}

static float dot_product(const float v0[3], const float v1[3])
{
    return v0[0] * v1[0] + v0[1] * v1[1] + v0[2] * v1[2];
}

static void vec_normalize(float v[3])
{
    const float length_squared = dot_product(v, v);
    if (length_squared != 0.0f) [[likely]]
    {
        const float inverse_length = 1.0f / std::sqrt(length_squared);
        v[0] *= inverse_length;
        v[1] *= inverse_length;
        v[2] *= inverse_length;
    }
}
