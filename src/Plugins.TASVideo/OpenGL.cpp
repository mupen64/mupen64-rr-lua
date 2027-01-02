/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.hpp"
#include "Renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>

#include "Config.hpp"
#include "Core/Graphics.hpp"
#include "FrameBuffer.hpp"
#include "GBI.hpp"
#include "TASVideo.hpp"
#include "OpenGL.hpp"
#include "Types.hpp"
#include "gSP.hpp"
#include "gDP.hpp"
#include "Textures.hpp"
#include "FrameBuffer.hpp"
#include "Combiner.hpp"

GLInfo OGL{};

// static SDL_Window *g_sdl_window;
// static SDL_GLContext g_sdl_context;

static M64RRSpec::GLContext *g_wsi_context;

static GLuint g_fbo = 0;
static GLuint g_color_rbo = 0;
static GLuint g_aux_rbo = 0;
static GLenum g_read_format = GL_RGBA;
// Sampler state belongs to the unit, even if both units share a cached image.
static GLuint samplers[8];
static GLuint bound_samplers[2];
static GLuint g_vao = 0;
static GLuint g_vbo = 0;

// Append draws to disjoint ranges so that uploading a small primitive does not overwrite
// vertices still in flight. Orphan the storage on wrap, keeping the VAO and its offsets intact.
static constexpr GLsizei stream_capacity = 4096;
static GLint stream_start;

static void draw_vertices(GLenum mode, GLsizei count)
{
    if (stream_start + count > stream_capacity)
    {
        glBufferData(GL_ARRAY_BUFFER, stream_capacity * sizeof(GLVertex), nullptr, GL_STREAM_DRAW);
        stream_start = 0;
    }
    glBufferSubData(GL_ARRAY_BUFFER, stream_start * sizeof(GLVertex), count * sizeof(GLVertex), OGL.vertices);
    glDrawArrays(mode, stream_start, count);
    stream_start += count;
}

void OGL_ReadPixels(void *buffer)
{
    if (!buffer) return;

    glReadPixels(0, 0, OGL.width, OGL.height, g_read_format, GL_UNSIGNED_BYTE, buffer);
    if (g_read_format == GL_BGRA) return;

    auto pixels = (uint8_t *)buffer;
    const size_t count = (size_t)OGL.width * OGL.height;
    for (size_t i = 0; i < count; i++)
    {
        const uint8_t r = pixels[i * 4 + 0];
        pixels[i * 4 + 0] = pixels[i * 4 + 2];
        pixels[i * 4 + 2] = r;
    }
}

static bool OGL_InitExtensions(bool is_gles)
{
    const auto load = g_wsi->gl_get_proc_address;
    const bool loaded = is_gles ? gladLoadGLES2Loader(load) : gladLoadGLLoader(load);
    const auto required = is_gles ? "OpenGL ES 3.0" : "desktop OpenGL 4.1 Core";
    if (!loaded)
    {
        g_plugin->log_warn(std::format("TASVideo: could not load {} entry points.", required).c_str());
        return false;
    }

    const bool supported_version = is_gles ? GLAD_GL_ES_VERSION_3_0 : GLAD_GL_VERSION_4_1;
    if (!supported_version)
    {
        g_plugin->log_warn(std::format("TASVideo: {} is required, but the context provides version {}.{}.", required,
            GLVersion.major, GLVersion.minor)
                .c_str());
        return false;
    }

    const struct
    {
        const char *name;
        bool available;
    } entry_points[] = {
#define TASVIDEO_GL_ENTRY(name) {#name, name != nullptr}
        TASVIDEO_GL_ENTRY(glActiveTexture),
        TASVIDEO_GL_ENTRY(glAttachShader),
        TASVIDEO_GL_ENTRY(glBindAttribLocation),
        TASVIDEO_GL_ENTRY(glBindBuffer),
        TASVIDEO_GL_ENTRY(glBindFramebuffer),
        TASVIDEO_GL_ENTRY(glBindRenderbuffer),
        TASVIDEO_GL_ENTRY(glBindTexture),
        TASVIDEO_GL_ENTRY(glBindVertexArray),
        TASVIDEO_GL_ENTRY(glBlendFunc),
        TASVIDEO_GL_ENTRY(glBufferData),
        TASVIDEO_GL_ENTRY(glBufferSubData),
        TASVIDEO_GL_ENTRY(glClear),
        TASVIDEO_GL_ENTRY(glClearColor),
        TASVIDEO_GL_ENTRY(glCompileShader),
        TASVIDEO_GL_ENTRY(glCreateProgram),
        TASVIDEO_GL_ENTRY(glCreateShader),
        TASVIDEO_GL_ENTRY(glCullFace),
        TASVIDEO_GL_ENTRY(glDeleteBuffers),
        TASVIDEO_GL_ENTRY(glDeleteFramebuffers),
        TASVIDEO_GL_ENTRY(glDeleteProgram),
        TASVIDEO_GL_ENTRY(glDeleteRenderbuffers),
        TASVIDEO_GL_ENTRY(glDeleteShader),
        TASVIDEO_GL_ENTRY(glDeleteTextures),
        TASVIDEO_GL_ENTRY(glDeleteVertexArrays),
        TASVIDEO_GL_ENTRY(glDepthFunc),
        TASVIDEO_GL_ENTRY(glDepthMask),
        TASVIDEO_GL_ENTRY(glDisable),
        TASVIDEO_GL_ENTRY(glDrawArrays),
        TASVIDEO_GL_ENTRY(glEnable),
        TASVIDEO_GL_ENTRY(glEnableVertexAttribArray),
        TASVIDEO_GL_ENTRY(glFinish),
        TASVIDEO_GL_ENTRY(glFramebufferRenderbuffer),
        TASVIDEO_GL_ENTRY(glGenBuffers),
        TASVIDEO_GL_ENTRY(glGenFramebuffers),
        TASVIDEO_GL_ENTRY(glGenRenderbuffers),
        TASVIDEO_GL_ENTRY(glGenTextures),
        TASVIDEO_GL_ENTRY(glGenVertexArrays),
        TASVIDEO_GL_ENTRY(glGetIntegerv),
        TASVIDEO_GL_ENTRY(glGetProgramInfoLog),
        TASVIDEO_GL_ENTRY(glGetProgramiv),
        TASVIDEO_GL_ENTRY(glGetShaderInfoLog),
        TASVIDEO_GL_ENTRY(glGetShaderiv),
        TASVIDEO_GL_ENTRY(glGetUniformLocation),
        TASVIDEO_GL_ENTRY(glIsEnabled),
        TASVIDEO_GL_ENTRY(glLineWidth),
        TASVIDEO_GL_ENTRY(glLinkProgram),
        TASVIDEO_GL_ENTRY(glPolygonOffset),
        TASVIDEO_GL_ENTRY(glReadPixels),
        TASVIDEO_GL_ENTRY(glRenderbufferStorage),
        TASVIDEO_GL_ENTRY(glScissor),
        TASVIDEO_GL_ENTRY(glShaderSource),
        TASVIDEO_GL_ENTRY(glTexImage2D),
        TASVIDEO_GL_ENTRY(glGenSamplers),
        TASVIDEO_GL_ENTRY(glDeleteSamplers),
        TASVIDEO_GL_ENTRY(glSamplerParameteri),
        TASVIDEO_GL_ENTRY(glBindSampler),
        TASVIDEO_GL_ENTRY(glUniform1f),
        TASVIDEO_GL_ENTRY(glUniform1i),
        TASVIDEO_GL_ENTRY(glUniform4f),
        TASVIDEO_GL_ENTRY(glUniformMatrix4fv),
        TASVIDEO_GL_ENTRY(glUseProgram),
        TASVIDEO_GL_ENTRY(glVertexAttribPointer),
        TASVIDEO_GL_ENTRY(glViewport),
#undef TASVIDEO_GL_ENTRY
        {"glDepthRangef", !is_gles || glDepthRangef != nullptr},
        {"glDepthRange", is_gles || glDepthRange != nullptr},
    };
    for (const auto &entry : entry_points)
    {
        if (entry.available) continue;
        g_plugin->log_warn(std::format("TASVideo: {} is unavailable in the {} context.", entry.name, required).c_str());
        return false;
    }

    if (!is_gles)
    {
        GLint profile = 0;
        glGetIntegerv(GL_CONTEXT_PROFILE_MASK, &profile);
        if (!(profile & GL_CONTEXT_CORE_PROFILE_BIT))
        {
            g_plugin->log_warn("TASVideo: the desktop OpenGL context does not have a Core profile.");
            return false;
        }
    }

    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &OGL.maxTextureUnits);
    OGL.maxTextureUnits = std::min(8, OGL.maxTextureUnits); // The plugin only supports 8, and 4 is really enough
    return true;
}

void OGL_SetIdentityProjection()
{
    static const float identity[16] = {
        1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    Combiner_SetProjection(identity);
}

void OGL_SetOrthoProjection(float left, float right, float bottom, float top, float znear, float zfar)
{
    float m[16] = {};
    m[0] = 2.0f / (right - left);
    m[5] = 2.0f / (top - bottom);
    m[10] = -2.0f / (zfar - znear);
    m[12] = -(right + left) / (right - left);
    m[13] = -(top + bottom) / (top - bottom);
    m[14] = -(zfar + znear) / (zfar - znear);
    m[15] = 1.0f;
    Combiner_SetProjection(m);
}

void OGL_DepthRange(float znear, float zfar)
{
    if (OGL.isGLES)
        glDepthRangef(znear, zfar);
    else
        glDepthRange(znear, zfar);
}

void OGL_InitStates()
{
    // setup rendering FBO/RBOs
    glGenFramebuffers(1, &g_fbo);
    glGenRenderbuffers(1, &g_color_rbo);
    glGenRenderbuffers(1, &g_aux_rbo);

    glGenVertexArrays(1, &g_vao);
    glBindVertexArray(g_vao);
    glGenBuffers(1, &g_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    stream_start = 0;
    glBufferData(GL_ARRAY_BUFFER, stream_capacity * sizeof(GLVertex), nullptr, GL_STREAM_DRAW);

    glGenSamplers(8, samplers);
    for (unsigned i = 0; i < 8; ++i)
    {
        const GLint filter = i & 1 ? GL_LINEAR : GL_NEAREST;
        glSamplerParameteri(samplers[i], GL_TEXTURE_MIN_FILTER, filter);
        glSamplerParameteri(samplers[i], GL_TEXTURE_MAG_FILTER, filter);
        glSamplerParameteri(samplers[i], GL_TEXTURE_WRAP_S, i & 2 ? GL_CLAMP_TO_EDGE : GL_REPEAT);
        glSamplerParameteri(samplers[i], GL_TEXTURE_WRAP_T, i & 4 ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    }
    bound_samplers[0] = bound_samplers[1] = 0;

    // configure vertex attributes
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(GLVertex), (void *)offsetof(GLVertex, x));
    glEnableVertexAttribArray(0);

    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(GLVertex), (void *)offsetof(GLVertex, color.r));
    glEnableVertexAttribArray(1);

    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(GLVertex), (void *)offsetof(GLVertex, s0));
    glEnableVertexAttribArray(3);

    glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, sizeof(GLVertex), (void *)offsetof(GLVertex, s1));
    glEnableVertexAttribArray(4);

    glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, sizeof(GLVertex), (void *)offsetof(GLVertex, fog));
    glEnableVertexAttribArray(5);

    glPolygonOffset(-3.0f, -3.0f);
    glEnable(GL_SCISSOR_TEST);
}

void OGL_UpdateScale()
{
    OGL.adjustScreen = FALSE;
    OGL.adjustScale = 1.0f;
    OGL.adjustOffset = 0.0f;
    OGL.widescreenScale = 1.0f;

    if ((render_vi.width != 0) && (render_vi.height != 0) && (OGL.width != 0) && (OGL.height != 0))
    {
        const float source_aspect = (float)render_vi.width / (float)render_vi.height;
        const float displayAspect = (float)OGL.width / (float)OGL.height;

        if (displayAspect > source_aspect)
        {
            switch (OGL.aspectMode)
            {
            case AspectMode::Pillarbox:
                OGL.adjustScale = ((float)OGL.height * source_aspect) / (float)OGL.width;
                OGL.adjustOffset = (float)OGL.width * (1.0f - OGL.adjustScale) / 2.0f;
                OGL.adjustScreen = TRUE;
                break;
            case AspectMode::Widescreen:
                OGL.widescreenScale = source_aspect / displayAspect;
                break;
            case AspectMode::Stretch:
                break;
            }
        }
    }

    OGL.scaleX = (OGL.width * OGL.adjustScale) / (float)render_vi.width;
    OGL.scaleY = OGL.height / (float)render_vi.height;
}

void OGL_ResizeWindow()
{
    OGL.width = OGL.windowedWidth;
    OGL.height = OGL.windowedHeight;
    g_plugin->request_size(OGL.width, OGL.height);

    // Bind and setup RBOs
    glBindRenderbuffer(GL_RENDERBUFFER, g_color_rbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, (int)OGL.width, (int)OGL.height);
    glBindRenderbuffer(GL_RENDERBUFFER, g_aux_rbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, (int)OGL.width, (int)OGL.height);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g_color_rbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g_aux_rbo);

    g_read_format = GL_BGRA;
    if (OGL.isGLES)
    {
        GLint format = 0, type = 0;
        glGetIntegerv(GL_IMPLEMENTATION_COLOR_READ_FORMAT, &format);
        glGetIntegerv(GL_IMPLEMENTATION_COLOR_READ_TYPE, &type);
        if (format != GL_BGRA || type != GL_UNSIGNED_BYTE) g_read_format = GL_RGBA;
    }

    // clear main buffer to black; the new renderbuffer's contents are undefined
    OGL_BlackoutColorBuffer();
}

bool OGL_InitContext()
{
    M64RRSpec::GLSurfaceFormat request_format{
        .major_version = 3,
        .minor_version = 0,
        .context_type = M64RRSpec::GLContextType::OpenGLES,

        .red_bits = 8,
        .green_bits = 8,
        .blue_bits = 8,
        .alpha_bits = 0,

        .depth_bits = 24,
        .stencil_bits = 8,

        // TODO: handle MSAA
        .msaa_samples = 0,
    };
    const auto try_context = [&request_format](bool is_gles) {
        if (g_wsi->new_gl_context(&request_format, &g_wsi_context) != M64RRSpec::GraphicsResult::Ok) return false;
        if (OGL_InitExtensions(is_gles))
        {
            OGL.isGLES = is_gles;
            return true;
        }

        g_wsi->free_gl_context(g_wsi_context);
        g_wsi_context = nullptr;
        return false;
    };
    if (!try_context(true))
    {
        g_plugin->log_info("OpenGL ES 3.0 context unavailable; falling back to desktop OpenGL 4.1 Core.");
        request_format.major_version = 4;
        request_format.minor_version = 1;
        request_format.context_type = M64RRSpec::GLContextType::OpenGLCore;

        if (!try_context(false))
        {
            g_plugin->log_error("TASVideo could not start. OpenGL ES 3.0 or desktop OpenGL 4.1 Core is required.");
            return false;
        }
    }
    if (OGL.msaa > 0) g_plugin->log_warn("MSAA is not supported with FBO rendering yet; ignoring it.");

    OGL_InitStates();
    if (!OGL.isGLES) glDisable(GL_FRAMEBUFFER_SRGB);

    g_plugin->log_info(OGL.isGLES ? "TASVideo: running on an OpenGL ES 3.0 context."
                                  : "TASVideo: running on a desktop OpenGL 4.1 Core context.");

    OGL.context_initialized = TRUE;

    return TRUE;
}

static void OGL_ClearStates()
{
    glDeleteSamplers(8, samplers);
    if (g_vbo != 0)
    {
        glDeleteBuffers(1, &g_vbo);
        g_vbo = 0;
    }
    if (g_vao != 0)
    {
        glDeleteVertexArrays(1, &g_vao);
        g_vao = 0;
    }
    if (g_fbo != 0)
    {
        glDeleteFramebuffers(1, &g_fbo);
        g_fbo = 0;
    }
    if (g_color_rbo != 0)
    {
        glDeleteRenderbuffers(1, &g_color_rbo);
        g_color_rbo = 0;
    }
    if (g_aux_rbo != 0)
    {
        glDeleteRenderbuffers(1, &g_aux_rbo);
        g_aux_rbo = 0;
    }
}

bool OGL_DestroyContext()
{
    OGL_ClearStates();

    g_wsi->free_gl_context(g_wsi_context);
    g_wsi_context = nullptr;

    OGL.context_initialized = FALSE;
    OGL.width = 0;
    OGL.height = 0;

    return TRUE;
}

bool OGL_Start()
{
    if (!OGL.context_initialized && !OGL_InitContext()) return FALSE;

    TextureCache_Init();
    FrameBuffer_Init();
    Combiner_Init();

    render_sp.changed = render_dp.changed = 0xFFFFFFFF;
    OGL_UpdateScale();

    return TRUE;
}

void OGL_Stop()
{
    Combiner_Destroy();
    FrameBuffer_Destroy();
    TextureCache_Destroy();

    OGL_BlackoutColorBuffer();
    glFinish();
}

static void OGL_SetRectViewport()
{
    if (OGL.adjustScreen)
        glViewport((GLint)OGL.adjustOffset, 0, (GLint)((float)OGL.width * OGL.adjustScale), (GLint)OGL.height);
    else
        glViewport(0, 0, (GLint)OGL.width, (GLint)OGL.height);
}

static float OGL_AdjustRectX(float x, float rectWidth)
{
    const bool stretch = OGL.stretchFullscreenRects && fabs(rectWidth) >= render_vi.width * 9.0f / 10.0f;
    if (OGL.widescreenScale != 1.0f && !stretch)
        return x * OGL.widescreenScale + (float)render_vi.width * (1.0f - OGL.widescreenScale) / 2.0f;

    return x;
}

void OGL_UpdateCullFace()
{
    if (render_sp.geometryMode & renderer.cull_both)
    {
        glEnable(GL_CULL_FACE);

        if (render_sp.geometryMode & renderer.cull_back)
            glCullFace(GL_BACK);
        else
            glCullFace(GL_FRONT);
    }
    else
        glDisable(GL_CULL_FACE);
}

void OGL_UpdateViewport()
{
    const float viewportX =
        OGL.adjustScreen ? OGL.adjustOffset + (render_sp.viewport.x * OGL.scaleX) : (render_sp.viewport.x * OGL.scaleX);
    const float viewportY = (render_vi.height - (render_sp.viewport.y + render_sp.viewport.height)) * OGL.scaleY;
    const float viewportWidth = render_sp.viewport.width * OGL.scaleX;
    const float viewportHeight = render_sp.viewport.height * OGL.scaleY;

    glViewport((GLint)viewportX, (GLint)viewportY, (GLint)viewportWidth, (GLint)viewportHeight);
    OGL_DepthRange(0.0f, 1.0f); // render_sp.viewport.nearz, render_sp.viewport.farz );
}

// Point-sampled glyphs are often drawn as two triangles covering an entire IA tile.
// The usual half-texel bias can move the outer pixels into the next row or across
// a wrap boundary. Interpolate between tile edges, as for a texture rectangle.
static void align_glyph_uvs(GLVertex *v)
{
    const auto &tex = *cache.current[0];
    if (tex.format != G_IM_FMT_IA || tex.size > G_IM_SIZ_8b || tex.frameBufferTexture || tex.mirrorS || tex.mirrorT ||
        tex.width != tex.realWidth || tex.height != tex.realHeight || render_dp.textureMode != TEXTUREMODE_NORMAL)
        return;

    // Accept both the last texel and the far edge. The RSP unity scale can be 65535/65536.
    const auto full_axis = [](float a, float b, float c, u32 extent) {
        if (a != b && b != c && c != a) return false;
        const auto [low, high] = std::minmax({a, b, c});
        const float last = high * extent - 0.5f;
        return extent > 1 && low * extent == 0.5f &&
               (std::abs(last - extent) < 1.0f / 32 || std::abs(last - (extent - 1)) < 1.0f / 32);
    };
    if (!full_axis(v[0].s0, v[1].s0, v[2].s0, tex.width) || !full_axis(v[0].t0, v[1].t0, v[2].t0, tex.height)) return;

    // Require a rectangular mapping, allowing the two axes to be transposed.
    bool straight = true, rotated = true;
    for (int i = 0; i < 3; ++i)
    {
        const auto &a = v[i];
        const auto &b = v[(i + 1) % 3];
        if (a.w != 1.0f || a.z != b.z || (a.x == b.x && a.y == b.y)) return;
        straight &= (a.x == b.x) == (a.s0 == b.s0) && (a.y == b.y) == (a.t0 == b.t0);
        rotated &= (a.y == b.y) == (a.s0 == b.s0) && (a.x == b.x) == (a.t0 == b.t0);
    }
    if (!straight && !rotated) return;

    for (int i = 0; i < 3; ++i)
    {
        v[i].s0 = std::round(v[i].s0);
        v[i].t0 = std::round(v[i].t0);
    }
}

void OGL_UpdateDepthUpdate()
{
    if (render_dp.otherMode.depthUpdate)
        glDepthMask(TRUE);
    else
        glDepthMask(FALSE);
}

static void bind_sampler(unsigned unit, bool clamp_s = false, bool clamp_t = false, bool point = false)
{
    const auto *texture = cache.current[unit];
    const auto filter = render_dp.otherMode.textureFilter;
    const bool linear =
        !point && texture != cache.dummy &&
        (OGL.smoothing == 1 || (OGL.smoothing == 0 && (filter == G_TF_BILERP || filter == G_TF_AVERAGE)));
    const auto sampler = samplers[linear | ((clamp_s || texture->clampS) << 1) | ((clamp_t || texture->clampT) << 2)];
    if (bound_samplers[unit] != sampler)
    {
        glBindSampler(unit, sampler);
        bound_samplers[unit] = sampler;
    }
}

static void OGL_UpdateStates(bool textured_rect = false)
{
    if (render_sp.changed & CHANGED_GEOMETRYMODE)
    {
        OGL_UpdateCullFace();

        Combiner_SetFogEnabled((render_sp.geometryMode & G_FOG) && OGL.fog);

        if (render_sp.geometryMode & G_ZBUFFER)
            glEnable(GL_DEPTH_TEST);
        else
            glDisable(GL_DEPTH_TEST);
    }

    if (render_dp.changed & CHANGED_RENDERMODE)
    {
        if (render_dp.otherMode.depthCompare)
            glDepthFunc(GL_LEQUAL);
        else
            glDepthFunc(GL_ALWAYS);

        OGL_UpdateDepthUpdate();

        if (render_dp.otherMode.depthMode == ZMODE_DEC)
            glEnable(GL_POLYGON_OFFSET_FILL);
        else
        {
            //			glPolygonOffset( -3.0f, -3.0f );
            glDisable(GL_POLYGON_OFFSET_FILL);
        }
    }

    if ((render_dp.changed & CHANGED_ALPHACOMPARE) || (render_dp.changed & CHANGED_RENDERMODE))
    {
        if ((render_dp.otherMode.alphaCompare == G_AC_THRESHOLD) && !(render_dp.otherMode.alphaCvgSel))
            Combiner_SetAlphaTest((render_dp.blendColor.a > 0.0f) ? 1 : 2, render_dp.blendColor.a);
        else if (OGL.usePolygonStipple && (render_dp.otherMode.alphaCompare == G_AC_DITHER) &&
                 !(render_dp.otherMode.alphaCvgSel))
            Combiner_SetAlphaTest(3, 0.0f);
        // Used in TEX_EDGE and similar render modes
        else if (render_dp.otherMode.cvgXAlpha)
            Combiner_SetAlphaTest(1, 0.5f); // arbitrary threshold that gives nice results
        else
            Combiner_SetAlphaTest(0, 0.0f);
    }

    if (render_dp.changed & CHANGED_SCISSOR)
    {
        const float scissorX = OGL.adjustScreen ? OGL.adjustOffset + (render_dp.scissor.ulx * OGL.scaleX)
                                                : (render_dp.scissor.ulx * OGL.scaleX);
        const float scissorY = (render_vi.height - render_dp.scissor.lry) * OGL.scaleY;
        const float scissorWidth = (render_dp.scissor.lrx - render_dp.scissor.ulx) * OGL.scaleX;
        const float scissorHeight = (render_dp.scissor.lry - render_dp.scissor.uly) * OGL.scaleY;

        glScissor((GLint)scissorX, (GLint)scissorY, (GLint)scissorWidth, (GLint)scissorHeight);
    }

    if (render_sp.changed & CHANGED_VIEWPORT)
    {
        OGL_UpdateViewport();
    }

    if ((render_dp.changed & CHANGED_COMBINE) || (render_dp.changed & CHANGED_CYCLETYPE))
    {
        const bool used_t0 = combiner.usesT0;
        const bool used_t1 = combiner.usesT1;
        if (render_dp.otherMode.cycleType == G_CYC_COPY)
            Combiner_SetCombine(EncodeCombineMode(0, 0, 0, TEXEL0, 0, 0, 0, TEXEL0, 0, 0, 0, TEXEL0, 0, 0, 0, TEXEL0));
        else if (render_dp.otherMode.cycleType == G_CYC_FILL)
            Combiner_SetCombine(EncodeCombineMode(0, 0, 0, SHADE, 0, 0, 0, 1, 0, 0, 0, SHADE, 0, 0, 0, 1));
        else
            Combiner_SetCombine(render_dp.combine.mux);

        // A newly sampled unit needs its tile even if no texture command accompanied the mux change.
        if (used_t0 != combiner.usesT0 || used_t1 != combiner.usesT1) render_sp.changed |= CHANGED_TEXTURE;
    }

    if ((render_dp.changed & CHANGED_COMBINE_COLORS) || (render_dp.changed & CHANGED_FOGCOLOR))
    {
        Combiner_UpdateCombineColors();
        render_dp.changed &= ~CHANGED_FOGCOLOR;
    }

    if (render_dp.changed & CHANGED_TMEM) TextureCache_InvalidateTmem();

    if ((render_sp.changed & CHANGED_TEXTURE) || (render_dp.changed & CHANGED_TILE) ||
        (render_dp.changed & CHANGED_TMEM))
    {
        if (combiner.usesT0)
            TextureCache_Update(0);
        else
            cache.current[0] = cache.dummy;
        if (combiner.usesT1)
            TextureCache_Update(1);
        else
            cache.current[1] = cache.dummy;

        // Rectangles choose their final wrap modes after computing texture coordinates.
        if (!textured_rect)
        {
            if (combiner.usesT0) bind_sampler(0);
            if (combiner.usesT1) bind_sampler(1);
        }
    }

    if ((render_dp.changed & CHANGED_RENDERMODE) || (render_dp.changed & CHANGED_CYCLETYPE))
    {
        if ((render_dp.otherMode.forceBlender) && (render_dp.otherMode.cycleType != G_CYC_COPY) &&
            (render_dp.otherMode.cycleType != G_CYC_FILL) && !(render_dp.otherMode.alphaCvgSel))
        {
            glEnable(GL_BLEND);

            switch (render_dp.otherMode.l >> 16)
            {
            case 0x0448: // Add
            case 0x055A:
                glBlendFunc(GL_ONE, GL_ONE);
                break;
            case 0x0C08: // 1080 Sky
            case 0x0F0A: // Used LOTS of places
                glBlendFunc(GL_ONE, GL_ZERO);
                break;
            case 0xC810: // Blends fog
            case 0xC811: // Blends fog
            case 0x0C18: // Standard interpolated blend
            case 0x0C19: // Used for antialiasing
            case 0x0050: // Standard interpolated blend
            case 0x0055: // Used for antialiasing
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                break;
            case 0x0FA5: // Seems to be doing just blend color - maybe combiner can be used for this?
            case 0x5055: // Used in Paper Mario intro, I'm not sure if this is right...
                glBlendFunc(GL_ZERO, GL_ONE);
                break;
            default:
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                break;
            }
        }
        else
            glDisable(GL_BLEND);

        if (render_dp.otherMode.cycleType == G_CYC_FILL)
        {
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glEnable(GL_BLEND);
        }
    }

    // Matrix invalidation belongs to the geometry stage (geom.changed in Renderer.cpp).
    render_dp.changed = render_sp.changed = 0;
}

void OGL_AddTriangle(const DrawVertex *vertices)
{
    constexpr int v[] = {0, 1, 2};

    if (render_sp.changed || render_dp.changed) OGL_UpdateStates();

    //	Playing around with lod fraction junk...
    //	float ds = max( max( fabs( vertices[v0].s - vertices[v1].s ), fabs( vertices[v0].s - vertices[v2].s ) ), fabs(
    // vertices[v1].s - vertices[v2].s ) ) * cache.current[0]->shiftScaleS * render_sp.texture.scales; 	float dx = max(
    // max( fabs( vertices[v0].x / vertices[v0].w - vertices[v1].x / vertices[v1].w ), fabs( vertices[v0].x /
    // vertices[v0].w
    // - vertices[v2].x / vertices[v2].w ) ), fabs( vertices[v1].x / vertices[v1].w - vertices[v2].x / vertices[v2].w )
    // ) * render_sp.viewport.vscale[0]; 	float lod = ds / dx; 	float lod_fraction = min( 1.0f, max( 0.0f, lod
    // - 1.0f ) / max( 1.0f, render_sp.texture.level ) );

    for (int i = 0; i < 3; i++)
    {
        OGL.vertices[OGL.numVertices].x = vertices[v[i]].x;
        OGL.vertices[OGL.numVertices].y = vertices[v[i]].y;
        OGL.vertices[OGL.numVertices].z =
            render_dp.otherMode.depthSource == G_ZS_PRIM ? render_dp.primDepth.z * vertices[v[i]].w : vertices[v[i]].z;
        OGL.vertices[OGL.numVertices].w = vertices[v[i]].w;

        // The vertex color carries SHADE and nothing else: the shader reads PRIM/ENV straight from
        // their uniforms, so the old fixed-function trick of smuggling a constant color in through
        // the vertex color must not overwrite it here.
        OGL.vertices[OGL.numVertices].color.r = vertices[v[i]].r;
        OGL.vertices[OGL.numVertices].color.g = vertices[v[i]].g;
        OGL.vertices[OGL.numVertices].color.b = vertices[v[i]].b;
        OGL.vertices[OGL.numVertices].color.a = vertices[v[i]].a;

        if ((render_sp.geometryMode & G_FOG) && OGL.fog)
        {
            if (vertices[v[i]].z < -vertices[v[i]].w)
                OGL.vertices[OGL.numVertices].fog =
                    std::max(0.0f, -(float)render_sp.fog.multiplier + (float)render_sp.fog.offset);
            else
                OGL.vertices[OGL.numVertices].fog =
                    std::max(0.0f, vertices[v[i]].z / vertices[v[i]].w * (float)render_sp.fog.multiplier +
                                       (float)render_sp.fog.offset);
        }

        if (combiner.usesT0)
        {
            if (cache.current[0]->frameBufferTexture)
            {
                /*				OGL.vertices[OGL.numVertices].s0 = (cache.current[0]->offsetS + (vertices[v[i]].s *
                   cache.current[0]->shiftScaleS * render_sp.texture.scales - render_sp.textureTile[0]->fuls)) *
                   cache.current[0]->scaleS; OGL.vertices[OGL.numVertices].t0 = (cache.current[0]->offsetT -
                   (vertices[v[i]].t * cache.current[0]->shiftScaleT * render_sp.texture.scalet -
                   render_sp.textureTile[0]->fult)) * cache.current[0]->scaleT;*/

                if (render_sp.textureTile[0]->masks)
                    OGL.vertices[OGL.numVertices].s0 =
                        (cache.current[0]->offsetS +
                            (vertices[v[i]].s * cache.current[0]->shiftScaleS * render_sp.texture.scales -
                                fmod(render_sp.textureTile[0]->fuls, 1 << render_sp.textureTile[0]->masks))) *
                        cache.current[0]->scaleS;
                else
                    OGL.vertices[OGL.numVertices].s0 =
                        (cache.current[0]->offsetS +
                            (vertices[v[i]].s * cache.current[0]->shiftScaleS * render_sp.texture.scales -
                                render_sp.textureTile[0]->fuls)) *
                        cache.current[0]->scaleS;

                if (render_sp.textureTile[0]->maskt)
                    OGL.vertices[OGL.numVertices].t0 =
                        (cache.current[0]->offsetT -
                            (vertices[v[i]].t * cache.current[0]->shiftScaleT * render_sp.texture.scalet -
                                fmod(render_sp.textureTile[0]->fult, 1 << render_sp.textureTile[0]->maskt))) *
                        cache.current[0]->scaleT;
                else
                    OGL.vertices[OGL.numVertices].t0 =
                        (cache.current[0]->offsetT -
                            (vertices[v[i]].t * cache.current[0]->shiftScaleT * render_sp.texture.scalet -
                                render_sp.textureTile[0]->fult)) *
                        cache.current[0]->scaleT;
            }
            else
            {
                OGL.vertices[OGL.numVertices].s0 =
                    (vertices[v[i]].s * cache.current[0]->shiftScaleS * render_sp.texture.scales -
                        render_sp.textureTile[0]->fuls + cache.current[0]->offsetS) *
                    cache.current[0]->scaleS;
                OGL.vertices[OGL.numVertices].t0 =
                    (vertices[v[i]].t * cache.current[0]->shiftScaleT * render_sp.texture.scalet -
                        render_sp.textureTile[0]->fult + cache.current[0]->offsetT) *
                    cache.current[0]->scaleT;
            }
        }

        if (combiner.usesT1)
        {
            if (cache.current[1]->frameBufferTexture)
            {
                OGL.vertices[OGL.numVertices].s1 =
                    (cache.current[1]->offsetS +
                        (vertices[v[i]].s * cache.current[1]->shiftScaleS * render_sp.texture.scales -
                            render_sp.textureTile[1]->fuls)) *
                    cache.current[1]->scaleS;
                OGL.vertices[OGL.numVertices].t1 =
                    (cache.current[1]->offsetT -
                        (vertices[v[i]].t * cache.current[1]->shiftScaleT * render_sp.texture.scalet -
                            render_sp.textureTile[1]->fult)) *
                    cache.current[1]->scaleT;
            }
            else
            {
                OGL.vertices[OGL.numVertices].s1 =
                    (vertices[v[i]].s * cache.current[1]->shiftScaleS * render_sp.texture.scales -
                        render_sp.textureTile[1]->fuls + cache.current[1]->offsetS) *
                    cache.current[1]->scaleS;
                OGL.vertices[OGL.numVertices].t1 =
                    (vertices[v[i]].t * cache.current[1]->shiftScaleT * render_sp.texture.scalet -
                        render_sp.textureTile[1]->fult + cache.current[1]->offsetT) *
                    cache.current[1]->scaleT;
            }
        }
        OGL.numVertices++;
    }
    if (combiner.usesT0 && !combiner.usesT1 && !render_dp.otherMode.depthCompare && !render_dp.otherMode.depthUpdate &&
        render_dp.otherMode.textureFilter == G_TF_POINT && OGL.smoothing != 1 &&
        OGL.textureFilter == TextureFilter::None)
        align_glyph_uvs(&OGL.vertices[OGL.numVertices - 3]);
    OGL.numTriangles++;

    if (OGL.numVertices >= 255) OGL_DrawTriangles();
}

void OGL_DrawTriangles()
{
    if (OGL.usePolygonStipple && (render_dp.otherMode.alphaCompare == G_AC_DITHER) &&
        !(render_dp.otherMode.alphaCvgSel))
        Combiner_UpdateDither(render_dp.envColor.a);

    draw_vertices(GL_TRIANGLES, OGL.numVertices);
    OGL.numTriangles = OGL.numVertices = 0;
}

void OGL_DrawLine(const DrawVertex *vertices, float width)
{
    constexpr int v[] = {0, 1};

    if (render_sp.changed || render_dp.changed) OGL_UpdateStates();

    glLineWidth(OGL.isGLES ? width * OGL.scaleX : 1.0f);

    for (int i = 0; i < 2; i++)
    {
        OGL.vertices[i].color.r = vertices[v[i]].r;
        OGL.vertices[i].color.g = vertices[v[i]].g;
        OGL.vertices[i].color.b = vertices[v[i]].b;
        OGL.vertices[i].color.a = vertices[v[i]].a;

        OGL.vertices[i].x = vertices[v[i]].x;
        OGL.vertices[i].y = vertices[v[i]].y;
        OGL.vertices[i].z = vertices[v[i]].z;
        OGL.vertices[i].w = vertices[v[i]].w;
        OGL.vertices[i].fog = 0.0f;
    }
    draw_vertices(GL_LINES, 2);
}

void OGL_AddRect(int ulx, int uly, int lrx, int lry, const float *color)
{
    if (OGL.numRectVertices + 6 > std::size(OGL.vertices)) OGL_DrawRects();

    // Join strips with degenerate triangles so each rectangle keeps its original diagonal.
    auto *vertices = OGL.vertices + OGL.numRectVertices;
    if (OGL.numRectVertices) vertices += 2;
    const float rectZ = (render_dp.otherMode.depthSource == G_ZS_PRIM) ? render_dp.primDepth.z : 0.0f;

    const float ulxa = OGL_AdjustRectX((float)ulx, (float)(lrx - ulx));
    const float lrxa = OGL_AdjustRectX((float)lrx, (float)(lrx - ulx));

    vertices[0].x = ulxa;
    vertices[0].y = uly;
    vertices[1].x = lrxa;
    vertices[1].y = uly;
    vertices[2].x = ulxa;
    vertices[2].y = lry;

    vertices[3].x = lrxa;
    vertices[3].y = lry;

    for (int i = 0; i < 4; i++)
    {
        vertices[i].z = rectZ;
        vertices[i].w = 1.0f;
        vertices[i].color.r = color[0];
        vertices[i].color.g = color[1];
        vertices[i].color.b = color[2];
        vertices[i].color.a = color[3];
        vertices[i].fog = 0.0f;
    }

    if (OGL.numRectVertices)
    {
        vertices[-2] = vertices[-3];
        vertices[-1] = vertices[0];
        OGL.numRectVertices += 2;
    }
    OGL.numRectVertices += 4;
}

void OGL_DrawRects()
{
    if (!OGL.numRectVertices) return;
    if (render_sp.changed || render_dp.changed) OGL_UpdateStates();

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    OGL_SetOrthoProjection(0.0f, render_vi.width, render_vi.height, 0.0f, 1.0f, -1.0f);

    OGL_SetRectViewport();
    OGL_DepthRange(0.0f, 1.0f);

    draw_vertices(GL_TRIANGLE_STRIP, OGL.numRectVertices);
    OGL.numRectVertices = 0;

    OGL_SetIdentityProjection();
    OGL_UpdateCullFace();
    OGL_UpdateViewport();
    glEnable(GL_SCISSOR_TEST);
}

void OGL_DrawTexturedRect(
    float ulx, float uly, float lrx, float lry, float uls, float ult, float lrs, float lrt, bool flip)
{
    GLVertex rect[2] = {
        {ulx, uly, render_dp.otherMode.depthSource == G_ZS_PRIM ? render_dp.primDepth.z : render_sp.viewport.nearz,
            1.0f, {1.0f, 1.0f, 1.0f, 0.0f}, uls, ult, uls, ult, 0.0f},
        {lrx, lry, render_dp.otherMode.depthSource == G_ZS_PRIM ? render_dp.primDepth.z : render_sp.viewport.nearz,
            1.0f, {1.0f, 1.0f, 1.0f, 0.0f}, lrs, lrt, lrs, lrt, 0.0f},
    };

    if (render_sp.changed || render_dp.changed) OGL_UpdateStates(true);

    glDisable(GL_CULL_FACE);
    OGL_SetOrthoProjection(0.0f, render_vi.width, render_vi.height, 0.0f, 1.0f, -1.0f);

    OGL_SetRectViewport();

    const float rectWidth = rect[1].x - rect[0].x;
    rect[0].x = OGL_AdjustRectX(rect[0].x, rectWidth);
    rect[1].x = OGL_AdjustRectX(rect[1].x, rectWidth);

    if (combiner.usesT0)
    {
        rect[0].s0 = rect[0].s0 * cache.current[0]->shiftScaleS - render_sp.textureTile[0]->fuls;
        rect[0].t0 = rect[0].t0 * cache.current[0]->shiftScaleT - render_sp.textureTile[0]->fult;
        rect[1].s0 = (rect[1].s0 + 1.0f) * cache.current[0]->shiftScaleS - render_sp.textureTile[0]->fuls;
        rect[1].t0 = (rect[1].t0 + 1.0f) * cache.current[0]->shiftScaleT - render_sp.textureTile[0]->fult;

        if ((cache.current[0]->maskS) && (fmod(rect[0].s0, cache.current[0]->width) == 0.0f) &&
            !(cache.current[0]->mirrorS))
        {
            rect[1].s0 -= rect[0].s0;
            rect[0].s0 = 0.0f;
        }

        if ((cache.current[0]->maskT) && (fmod(rect[0].t0, cache.current[0]->height) == 0.0f) &&
            !(cache.current[0]->mirrorT))
        {
            rect[1].t0 -= rect[0].t0;
            rect[0].t0 = 0.0f;
        }

        if (cache.current[0]->frameBufferTexture)
        {
            rect[0].s0 = cache.current[0]->offsetS + rect[0].s0;
            rect[0].t0 = cache.current[0]->offsetT - rect[0].t0;
            rect[1].s0 = cache.current[0]->offsetS + rect[1].s0;
            rect[1].t0 = cache.current[0]->offsetT - rect[1].t0;
        }

        bind_sampler(0, rect[0].s0 >= 0.0f && rect[1].s0 <= cache.current[0]->width,
            rect[0].t0 >= 0.0f && rect[1].t0 <= cache.current[0]->height, render_dp.otherMode.cycleType == G_CYC_COPY);

        rect[0].s0 *= cache.current[0]->scaleS;
        rect[0].t0 *= cache.current[0]->scaleT;
        rect[1].s0 *= cache.current[0]->scaleS;
        rect[1].t0 *= cache.current[0]->scaleT;
    }

    if (combiner.usesT1)
    {
        rect[0].s1 = rect[0].s1 * cache.current[1]->shiftScaleS - render_sp.textureTile[1]->fuls;
        rect[0].t1 = rect[0].t1 * cache.current[1]->shiftScaleT - render_sp.textureTile[1]->fult;
        rect[1].s1 = (rect[1].s1 + 1.0f) * cache.current[1]->shiftScaleS - render_sp.textureTile[1]->fuls;
        rect[1].t1 = (rect[1].t1 + 1.0f) * cache.current[1]->shiftScaleT - render_sp.textureTile[1]->fult;

        if ((cache.current[1]->maskS) && (fmod(rect[0].s1, cache.current[1]->width) == 0.0f) &&
            !(cache.current[1]->mirrorS))
        {
            rect[1].s1 -= rect[0].s1;
            rect[0].s1 = 0.0f;
        }

        if ((cache.current[1]->maskT) && (fmod(rect[0].t1, cache.current[1]->height) == 0.0f) &&
            !(cache.current[1]->mirrorT))
        {
            rect[1].t1 -= rect[0].t1;
            rect[0].t1 = 0.0f;
        }

        if (cache.current[1]->frameBufferTexture)
        {
            rect[0].s1 = cache.current[1]->offsetS + rect[0].s1;
            rect[0].t1 = cache.current[1]->offsetT - rect[0].t1;
            rect[1].s1 = cache.current[1]->offsetS + rect[1].s1;
            rect[1].t1 = cache.current[1]->offsetT - rect[1].t1;
        }

        bind_sampler(1, rect[0].s1 == 0.0f && rect[1].s1 <= cache.current[1]->width,
            rect[0].t1 == 0.0f && rect[1].t1 <= cache.current[1]->height);

        rect[0].s1 *= cache.current[1]->scaleS;
        rect[0].t1 *= cache.current[1]->scaleT;
        rect[1].s1 *= cache.current[1]->scaleS;
        rect[1].t1 *= cache.current[1]->scaleT;
    }

    OGL.vertices[0].s0 = rect[0].s0;
    OGL.vertices[0].t0 = rect[0].t0;
    OGL.vertices[0].s1 = rect[0].s1;
    OGL.vertices[0].t1 = rect[0].t1;
    OGL.vertices[0].x = rect[0].x;
    OGL.vertices[0].y = rect[0].y;

    const auto &right = rect[flip ? 0 : 1];
    const auto &left = rect[flip ? 1 : 0];
    OGL.vertices[1].s0 = right.s0;
    OGL.vertices[1].t0 = left.t0;
    OGL.vertices[1].s1 = right.s1;
    OGL.vertices[1].t1 = left.t1;
    OGL.vertices[1].x = rect[1].x;
    OGL.vertices[1].y = rect[0].y;

    OGL.vertices[2].s0 = left.s0;
    OGL.vertices[2].t0 = right.t0;
    OGL.vertices[2].s1 = left.s1;
    OGL.vertices[2].t1 = right.t1;
    OGL.vertices[2].x = rect[0].x;
    OGL.vertices[2].y = rect[1].y;

    OGL.vertices[3].s0 = rect[1].s0;
    OGL.vertices[3].t0 = rect[1].t0;
    OGL.vertices[3].s1 = rect[1].s1;
    OGL.vertices[3].t1 = rect[1].t1;
    OGL.vertices[3].x = rect[1].x;
    OGL.vertices[3].y = rect[1].y;

    for (int i = 0; i < 4; i++)
    {
        OGL.vertices[i].z = rect[0].z;
        OGL.vertices[i].w = 1.0f;
        OGL.vertices[i].fog = 0.0f;
        OGL.vertices[i].color = rect[0].color;
    }

    draw_vertices(GL_TRIANGLE_STRIP, 4);

    OGL_SetIdentityProjection();
    OGL_UpdateCullFace();
    OGL_UpdateViewport();
}

void OGL_ClearDepthBuffer()
{
    if (render_sp.changed || render_dp.changed) OGL_UpdateStates();
    glDepthMask(TRUE);
    //	glEnable( GL_DEPTH_TEST );
    glClear(GL_DEPTH_BUFFER_BIT);

    OGL_UpdateDepthUpdate();
}

void OGL_ClearFramebuffer(GLbitfield mask)
{
    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    const auto scissor = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 1);
    glClear(mask);
    if (scissor) glEnable(GL_SCISSOR_TEST);
}

void OGL_BlackoutColorBuffer()
{
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (scissor) glEnable(GL_SCISSOR_TEST);
}
