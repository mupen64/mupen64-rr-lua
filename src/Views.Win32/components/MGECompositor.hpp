/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>
#include <mutex>
#include <span>
#include <wrl/client.h>

struct LuaLayer;
struct ID3D11Device;

/**
 * \brief A module responsible for implementing game rendering using Mupen Graphics Extension.
 */
namespace MGECompositor
{
/**
 * \brief Initializes the subsystem.
 */
void init();

/**
 * \brief Creates the MGE control.
 * \param hwnd The control's parent.
 */
void create(HWND hwnd);

/**
 * \brief Updates the game screen.
 */
void update_screen();

/** \brief Presents the latest frame. Called by the render thread. */
void present(std::span<const LuaLayer> layers);

/**
 * \brief Redraws the Lua visuals, composes them over the latest game frame as on screen, and reads the result back.
 * Script windows are left out.
 * \param buffer Receives <c>width * height</c> bottom-up 32bpp BGRA pixels with opaque alpha. Left as is on failure.
 * \param width The width of the area to read, starting at the top left corner.
 * \param height The height of the area to read.
 * \remarks Blocks until the Lua thread and the GPU are done. The game and Lua visuals only belong together if the
 * emulation thread is blocked or held meanwhile.
 */
void sync_and_read_back(void *buffer, int32_t width, int32_t height);

/** \brief Releases the resources kept by <c>sync_and_read_back</c>. */
void release_read_back_resources();

/** \brief The shared BGRA device for offscreen Lua rendering and composition. */
Microsoft::WRL::ComPtr<ID3D11Device> device();

/** \brief Serializes whole Direct2D draw batches with the compositor on the shared immediate context. */
std::mutex &draw_mutex();

/** \brief Releases D3D resources on the render thread before the control is destroyed. */
void release_render_resources();

/**
 * \brief Returns the handle of the MGE control.
 */
HWND hwnd();

/**
 * Gets the current video size from the MGE compositor.
 * \param width The video width. If null, the width is not written.
 * \param height The video height. If null, the height is not written.
 */
void get_video_size(int32_t *width, int32_t *height);

/**
 * \brief Writes the MGE compositor's current emulation front buffer into the destination buffer.
 * \param buffer The video buffer. Must be at least of size <c>width * height * 4</c>, as acquired by
 * <c>mge_get_video_size</c>. The buffer format is 32bpp BGRA.
 */
void copy_video(void *buffer);

/**
 * \brief Draws the given data to the MGE surface.
 * \param data The buffer holding video data. Must be at least of size <c>width * height * 4</c>, as acquired by
 * <c>mge_get_video_size</c>. The buffer format is 32bpp BGRA. \remarks The video buffer's size must match the
 * current video size provided by <c>get_video_size</c>.
 */
void load_screen(void *data);
} // namespace MGECompositor
