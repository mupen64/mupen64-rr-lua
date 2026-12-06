/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "FrameBuffer.hpp"
#include "Common.hpp"
#include "GBI.hpp"
#include "N64.hpp"
#include "VI.hpp"
#include "gDP.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <cmath>
#include <list>
#include <mutex>
#include <vector>

namespace
{
constexpr u32 page_size = 4096;
constexpr u32 image_limit = 6;
constexpr u32 depth_limit = 6;
constexpr u32 max_dimension = 4096;

struct Bindings
{
    GLint read, draw, texture, renderbuffer;

    Bindings()
    {
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
        glGetIntegerv(GL_RENDERBUFFER_BINDING, &renderbuffer);
    }

    ~Bindings()
    {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw);
        glBindTexture(GL_TEXTURE_2D, texture);
        glBindRenderbuffer(GL_RENDERBUFFER, renderbuffer);
    }
};

struct Image
{
    u32 address, width, height, bytes;
    GLuint fbo{}, texture{};
    std::vector<u8> packed;
    std::bitset<RDRAMSize / page_size> dirty;
    bool staged{};
    bool ram_checked{};

    u32 end() const { return address + width * height * bytes; }
};

struct Depth
{
    u32 address, width, height;
    GLuint fbo{}, buffer{};
};

std::atomic_bool enabled{};
std::mutex info_mutex;
std::array<CoreFBInfo, image_limit> published{};
std::list<Image> images;
std::list<Depth> depths;
Image *current{};

u32 physical(u32 address)
{
    return address & 0x1fffffff;
}

u32 lane(u32 address)
{
    return address ^ 3;
}

u16 pack5551(const u8 *rgba)
{
    return ((rgba[0] >> 3) << 11) | ((rgba[1] >> 3) << 6) | ((rgba[2] >> 3) << 1) | (rgba[3] >> 7);
}

void pack_pixels(Image &image, const std::vector<u8> &rgba)
{
    const u32 stride = image.width * 4;
    for (u32 y = 0; y < image.height; ++y)
    {
        const auto *src = rgba.data() + (image.height - 1 - y) * stride;
        auto *dst = image.packed.data() + y * image.width * image.bytes;
        if (image.bytes == 4)
            std::copy_n(src, stride, dst);
        else
            for (u32 x = 0; x < image.width; ++x)
            {
                const u16 pixel = pack5551(src + x * 4);
                dst[x * 2] = pixel >> 8;
                dst[x * 2 + 1] = pixel & 0xff;
            }
    }
}

void stage(Image &image)
{
    if (image.staged) return;

    std::vector<u8> rgba(image.width * image.height * 4);
    Bindings bindings;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, image.fbo);
    glReadPixels(0, 0, image.width, image.height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    pack_pixels(image, rgba);
    image.staged = true;
}

void materialize(Image &image, u32 begin, u32 end)
{
    begin = std::max(begin, image.address);
    end = std::min(end, image.end());
    while (begin < end)
    {
        const u32 page = begin / page_size;
        const u32 next = std::min(end, (page + 1) * page_size);
        if (image.dirty.test(page))
        {
            stage(image);
            for (u32 addr = begin; addr < next; ++addr) RDRAM[lane(addr)] = image.packed[addr - image.address];
            image.dirty.reset(page);
        }
        begin = next;
    }
}

void resolve_pages(u32 begin, u32 end)
{
    if (begin >= end) return;
    begin &= ~(page_size - 1);
    end = (end + page_size - 1) & ~(page_size - 1);
    for (auto &image : images) materialize(image, begin, end);
}

void release(Image &image)
{
    glDeleteFramebuffers(1, &image.fbo);
    glDeleteTextures(1, &image.texture);
}

void release(Depth &depth)
{
    glDeleteFramebuffers(1, &depth.fbo);
    glDeleteRenderbuffers(1, &depth.buffer);
}

void resolve_overlaps(u32 start, u32 end, const Image *keep)
{
    if (start >= end) return;
    for (auto it = images.begin(); it != images.end();)
    {
        if (&*it == keep || it->end() <= start || it->address >= end)
        {
            ++it;
            continue;
        }
        materialize(*it, it->address, it->end());
        if (current == &*it) current = nullptr;
        release(*it);
        it = images.erase(it);
    }
}

u32 height_limit(u32 address, u32 width, u32 bytes)
{
    if (width == 0 || width > max_dimension || address >= RDRAMSize) return 0;
    return std::min<uint64_t>(max_dimension, (RDRAMSize - address) / (uint64_t{width} * bytes));
}

// Raw RDRAM users can change clean pages without an FBWrite callback.
void upload(Image &image, bool allocate)
{
    if (!allocate && image.ram_checked) return;
    if (!allocate) materialize(image, image.address, image.end());
    image.ram_checked = true;
    const u32 stride = image.width * image.bytes;
    u32 first = image.height;
    u32 last = 0;
    for (u32 row = 0; row < image.height; ++row)
    {
        const u32 offset = row * stride;
        for (u32 i = offset; i < offset + stride; ++i)
        {
            const u32 addr = image.address + i;
            const u8 value = RDRAM[lane(addr)];
            if (!allocate && image.packed[i] == value) continue;
            image.packed[i] = value;
            first = std::min(first, row);
            last = row + 1;
        }
    }
    if (first == image.height) return;

    Bindings bindings;
    glBindTexture(GL_TEXTURE_2D, image.texture);
    const auto upload_rows = [&](auto &pixels, GLenum type, GLint format) {
        if (allocate)
            glTexImage2D(GL_TEXTURE_2D, 0, format, image.width, image.height, 0, GL_RGBA, type, pixels.data());
        else
            glTexSubImage2D(
                GL_TEXTURE_2D, 0, 0, image.height - last, image.width, last - first, GL_RGBA, type, pixels.data());
    };

    if (image.bytes == 2)
    {
        std::vector<u16> pixels(image.width * (last - first));
        for (u32 row = first; row < last; ++row)
            for (u32 x = 0; x < image.width; ++x)
            {
                const u32 i = row * stride + x * 2;
                pixels[(last - 1 - row) * image.width + x] = (u16{image.packed[i]} << 8) | image.packed[i + 1];
            }
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        upload_rows(pixels, GL_UNSIGNED_SHORT_5_5_5_1, GL_RGB5_A1);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    }
    else
    {
        std::vector<u8> pixels(stride * (last - first));
        for (u32 row = first; row < last; ++row)
            std::copy_n(image.packed.data() + row * stride, stride, pixels.data() + (last - 1 - row) * stride);
        upload_rows(pixels, GL_UNSIGNED_BYTE, GL_RGBA8);
    }
    image.staged = false;
}

bool resize(Image &image, u32 height)
{
    materialize(image, image.address, image.end());
    const u32 end = image.address + image.width * height * image.bytes;

    Bindings bindings;
    image.height = height;
    image.packed.resize(end - image.address);
    if (!image.texture)
    {
        glGenTextures(1, &image.texture);
        glBindTexture(GL_TEXTURE_2D, image.texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &image.fbo);
    }
    upload(image, true);
    glBindFramebuffer(GL_FRAMEBUFFER, image.fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, image.texture, 0);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

Depth &get_depth(u32 address, u32 width, u32 height)
{
    const auto exact = std::ranges::find_if(depths,
        [&](const Depth &depth) { return depth.address == address && depth.width == width && depth.height == height; });
    if (exact != depths.end())
    {
        depths.splice(depths.begin(), depths, exact);
        return depths.front();
    }

    Bindings bindings;
    const auto previous = std::ranges::find_if(
        depths, [&](const Depth &depth) { return depth.address == address && depth.width == width; });
    auto &depth = depths.emplace_front(address, width, height);
    glGenRenderbuffers(1, &depth.buffer);
    glBindRenderbuffer(GL_RENDERBUFFER, depth.buffer);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
    glGenFramebuffers(1, &depth.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, depth.fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth.buffer);
    const GLenum none = GL_NONE;
    glDrawBuffers(1, &none);
    glReadBuffer(GL_NONE);

    const auto scissor = glIsEnabled(GL_SCISSOR_TEST);
    const auto mask = [] {
        GLboolean value;
        glGetBooleanv(GL_DEPTH_WRITEMASK, &value);
        return value;
    }();
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
    if (previous != depths.end())
    {
        const u32 rows = std::min(height, previous->height);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, previous->fbo);
        glBlitFramebuffer(0, previous->height - rows, width, previous->height, 0, height - rows, width, height,
            GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        // Keep one authoritative attachment for this address and stride.
        release(*previous);
        depths.erase(previous);
    }
    glDepthMask(mask);
    if (scissor) glEnable(GL_SCISSOR_TEST);

    if (depths.size() > depth_limit)
    {
        release(depths.back());
        depths.pop_back();
    }
    return depth;
}

bool is_color()
{
    return gDP.colorImage.format == G_IM_FMT_RGBA &&
           (gDP.colorImage.size == G_IM_SIZ_16b || gDP.colorImage.size == G_IM_SIZ_32b) &&
           (!gDP.depthImageSet || gDP.depthImageAddress != gDP.colorImage.address);
}

bool display_sized()
{
    return gDP.colorImage.width == *VI_WIDTH || gDP.colorImage.width == VI.width;
}
} // namespace

bool FrameBuffer_Enabled()
{
    return enabled;
}

void FrameBuffer_SetEnabled(bool value)
{
    enabled = value;
}

void FrameBuffer_Discard()
{
    for (auto &image : images) release(image);
    for (auto &depth : depths) release(depth);
    images.clear();
    depths.clear();
    current = nullptr;
    FrameBuffer_Publish();
}

void FrameBuffer_Commit()
{
    for (auto &image : images)
    {
        materialize(image, image.address, image.end());
        image.ram_checked = false;
    }
}

void FrameBuffer_Publish()
{
    std::lock_guard lock(info_mutex);
    published.fill({});
    if (!enabled) return;
    auto slot = published.begin();
    const auto publish = [&](const Image &image) {
        if (image.address) *slot++ = {image.address, image.bytes, image.width, image.height};
    };
    if (current) publish(*current);
    for (const auto &image : images)
        if (&image != current) publish(image);
}

void FrameBuffer_GetInfo(CoreFBInfo info[6])
{
    std::lock_guard lock(info_mutex);
    std::copy(published.begin(), published.end(), info);
}

void FrameBuffer_Read(u32 address)
{
    const u32 start = physical(address) & ~(page_size - 1);
    if (start < RDRAMSize) resolve_pages(start, start + page_size);
}

void FrameBuffer_Write(u32 address, u32 size)
{
    if (size != 1 && size != 2 && size != 4 && size != 8) return;
    const u32 start = physical(address) ^ (size == 1 ? 3 : size == 2 ? 2 : 0);
    if (start >= RDRAMSize) return;
    // The core stores after this callback. Clean pages are compared with the packed shadow on use.
    const u32 end = std::min(start + size, RDRAMSize);
    resolve_pages(start, end);
    for (auto &image : images)
        if (image.address < end && image.end() > start) image.ram_checked = false;
}

void FrameBuffer_Resolve(u32 address, u32 size)
{
    if (!enabled || !size || address >= RDRAMSize) return;
    const u32 end = address + std::min(size, RDRAMSize - address);
    resolve_pages(address, end);
    const auto used =
        std::ranges::find_if(images, [&](const Image &image) { return image.address < end && image.end() > address; });
    if (used != images.end()) images.splice(images.begin(), images, used);
}

static bool select_color(u32 rows);

void FrameBuffer_SetColorImage()
{
    current = nullptr;
    if (!enabled) return;
    if (!is_color())
    {
        select_color(1);
        return;
    }
    const auto &color = gDP.colorImage;
    const u32 bytes = 1u << (color.size - 1);
    const auto match = std::ranges::find_if(images, [&](const Image &image) {
        return image.address == color.address && image.bytes == bytes && image.width == color.width;
    });
    if (match != images.end())
    {
        images.splice(images.begin(), images, match);
        current = &images.front();
    }
    select_color(1);
}

static bool select_color(u32 rows)
{
    if (!enabled) return false;
    const auto &color = gDP.colorImage;
    if (!is_color())
    {
        const uint64_t stride = ((uint64_t{color.width} << color.size) + 1) / 2;
        if (color.address < RDRAMSize && (!gDP.depthImageSet || color.address != gDP.depthImageAddress))
            resolve_overlaps(
                color.address, color.address + std::min<uint64_t>(stride * rows, RDRAMSize - color.address), nullptr);
        return false;
    }

    const u32 bytes = 1u << (color.size - 1);
    if (display_sized()) rows = std::max(rows, std::clamp(VI.height, 1u, max_dimension));
    rows = std::min(rows, height_limit(color.address, color.width, bytes));
    if (!rows) return false;

    if (!current) current = &images.emplace_front(color.address, color.width, 0, bytes);
    if (rows > current->height)
    {
        images.splice(images.begin(), images,
            std::ranges::find_if(images, [&](const Image &image) { return &image == current; }));
        resolve_overlaps(color.address, color.address + color.width * rows * bytes, current);
        if (!resize(*current, rows))
        {
            release(*current);
            images.pop_front();
            current = nullptr;
            return false;
        }
    }

    if (images.size() > image_limit)
    {
        auto &old = images.back();
        materialize(old, old.address, old.end());
        release(old);
        images.pop_back();
    }

    return true;
}

bool FrameBuffer_BindColor(u32 rows, u32 &width, u32 &height)
{
    if (!select_color(rows)) return false;
    upload(*current, false);
    width = current->width;
    height = current->height;
    const auto &depth = get_depth(gDP.depthImageSet ? gDP.depthImageAddress : UINT32_MAX, width, height);
    glBindFramebuffer(GL_FRAMEBUFFER, current->fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth.buffer);
    return true;
}

bool FrameBuffer_ClearDepth(u32 width, u32 height, int left, int top, int right, int bottom)
{
    if (!enabled || !width || width > max_dimension || !height || height > max_dimension) return false;
    if (gDP.depthImageSet && gDP.colorImage.address == gDP.depthImageAddress && gDP.depthImageAddress < RDRAMSize)
    {
        const u32 length = std::min(width * height * 2, RDRAMSize - gDP.depthImageAddress);
        resolve_overlaps(gDP.depthImageAddress, gDP.depthImageAddress + length, nullptr);
    }

    const auto &depth = get_depth(gDP.depthImageSet ? gDP.depthImageAddress : UINT32_MAX, width, height);
    Bindings bindings;
    GLint box[4];
    GLboolean depth_mask;
    glGetIntegerv(GL_SCISSOR_BOX, box);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_mask);
    const auto scissor = glIsEnabled(GL_SCISSOR_TEST);

    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, depth.fbo);
    glEnable(GL_SCISSOR_TEST);
    glScissor(left, int(height) - bottom, std::max(right - left, 0), std::max(bottom - top, 0));
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
    glDepthMask(depth_mask);
    glScissor(box[0], box[1], box[2], box[3]);
    if (!scissor) glDisable(GL_SCISSOR_TEST);
    return true;
}

void FrameBuffer_Drawn()
{
    if (!current) return;
    for (u32 page = current->address / page_size; page <= (current->end() - 1) / page_size; ++page)
        current->dirty.set(page);
    current->staged = false;
}

void FrameBuffer_Fill(u32 left, u32 top, u32 width, u32 height, u32 value)
{
    auto &image = *current;
    Bindings bindings;
    glBindTexture(GL_TEXTURE_2D, image.texture);
    const u32 bottom = image.height - top - height;
    if (image.bytes == 4)
    {
        const std::array<u8, 4> color{static_cast<u8>(value >> 24), static_cast<u8>(value >> 16),
            static_cast<u8>(value >> 8), static_cast<u8>(value)};
        std::vector<std::array<u8, 4>> pixels(width * height, color);
        glTexSubImage2D(GL_TEXTURE_2D, 0, left, bottom, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    }
    else
    {
        const u16 colors[]{static_cast<u16>(value >> 16), static_cast<u16>(value)};
        std::vector<u16> pixels(width * height);
        for (u32 y = 0; y < height; ++y)
        {
            const u32 first = image.address / 2 + (top + height - 1 - y) * image.width + left;
            for (u32 x = 0; x < width; ++x) pixels[y * width + x] = colors[(first + x) & 1];
        }
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexSubImage2D(
            GL_TEXTURE_2D, 0, left, bottom, width, height, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, pixels.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    }
    FrameBuffer_Drawn();
}

void FrameBuffer_Present(u32 output, int left, int right, int height, bool restore_from_ram)
{
    if (!enabled) return;
    const u32 origin = *VI_ORIGIN & 0x00ffffff;
    const u32 bytes = (*VI_STATUS & 3) == 2 ? 2 : (*VI_STATUS & 3) == 3 ? 4 : 0;
    const auto it = std::ranges::find_if(images,
        [&](const Image &image) { return image.bytes == bytes && origin >= image.address && origin < image.end(); });
    Image restored{origin, *VI_WIDTH, 0, bytes};
    if (it == images.end())
    {
        if (!restore_from_ram || !bytes) return;
        const u32 rows = std::min(VI.height, height_limit(origin, restored.width, bytes));
        if (!rows) return;
        if (!resize(restored, rows))
        {
            release(restored);
            return;
        }
    }
    else
    {
        images.splice(images.begin(), images, it);
        it->ram_checked = false;
        upload(*it, false);
        it->ram_checked = false;
    }
    const auto &image = it == images.end() ? restored : *it;

    const u32 offset = (origin - image.address) / image.bytes;
    const int x = offset % image.width;
    const int y = image.height - offset / image.width;
    const int width = std::clamp<int>(VI.width, 1, image.width - x);
    const int rows = std::clamp<int>(VI.height, 1, y);

    {
        Bindings bindings;
        const auto scissor = glIsEnabled(GL_SCISSOR_TEST);
        glDisable(GL_SCISSOR_TEST);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, output);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, image.fbo);
        glBlitFramebuffer(x, y - rows, x + width, y, left, 0, right, height, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        if (scissor) glEnable(GL_SCISSOR_TEST);
    }
    if (restored.fbo) release(restored);
}
