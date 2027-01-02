/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

struct Combiner;
struct GLSLProgram;

void GLSLCombiner_Init();
void GLSLCombiner_Uninit();
GLSLProgram *GLSLCombiner_Compile(Combiner *color, Combiner *alpha);
void GLSLCombiner_Set(GLSLProgram *program);
void GLSLCombiner_UpdateColors();
void GLSLCombiner_SetAlphaTest(int mode, float ref);
void GLSLCombiner_UpdateDither(float alpha);
void GLSLCombiner_SetFogEnabled(bool enabled);
void GLSLCombiner_SetProjection(const float *matrix);
