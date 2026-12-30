/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Core/Graphics.hpp>
#include <Core/Plugin.hpp>

namespace QtWindowAPI
{
/**
 * @brief Returns a table containing the windowing functions.
 */
const M64RRSpec::WindowingAPI &functions();

/**
 * @brief Creates a new OpenGL context using the provided surface format and makes it current.
 * @note The provided context is offscreen, and thus may not have a default framebuffer.
 *
 * @param format The surface format to use.
 * @param contextOut The context will be returned through this pointer. It cannot be null.
 * @return A result. If the result is GraphicsResult::Ok, the pointer written to `contextOut` will be valid.
 */
M64RRSpec::GraphicsResult newGlContext(M64RRSpec::GLSurfaceFormat *format, M64RRSpec::GLContext **contextOut);
/**
 * @brief Frees the provided OpenGL context.
 * @return Frees OpenGL context.
 */
M64RRSpec::GraphicsResult freeGlContext(M64RRSpec::GLContext *context);
/**
 * @brief Makes the provided OpenGL context current.
 * @note OpenGL is single threaded. Calls to this function should occur from at most one thread.
 */
M64RRSpec::GraphicsResult glMakeCurrent(M64RRSpec::GLContext *context);
/**
 * @brief Gets a pointer to an OpenGL function.
 * @note This must be called *after* a context is made current.
 */
void *glGetProcAddress(const char *symbol);
} // namespace QtWindowAPI
