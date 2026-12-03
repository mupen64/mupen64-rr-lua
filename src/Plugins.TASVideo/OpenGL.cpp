/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.hpp"

#include <algorithm>
#include <cmath>
#include <Common/Assert.hpp>
#include <cstddef>
#include <cstdint>

#include "Config.hpp"
#include "Core/Graphics.hpp"
#include "FrameBuffer.hpp"
#include "GBI.hpp"
#include "TASVideo.hpp"
#include "OpenGL.hpp"
#include "gSP.hpp"
#include "gDP.hpp"
#include "Textures.hpp"
#include "Combiner.hpp"
#include "VI.hpp"

GLInfo OGL{};

// static SDL_Window *g_sdl_window;
// static SDL_GLContext g_sdl_context;

static M64RRSpec::GLContext *g_wsi_context;

static GLuint g_fbo = 0;
static u32 native_width, native_height;
static GLuint g_color_rbo = 0;
static GLuint g_aux_rbo = 0;
static GLenum g_read_format = GL_RGBA;
static GLuint g_vao = 0;
static GLuint g_vbo = 0;

static void OGL_UploadVertices(GLsizei count)
{
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, count * sizeof(GLVertex), OGL.vertices);
}

void OGL_ReadPixels(void *pixels_buffer)
{
    if (!pixels_buffer) return;

    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    glReadPixels(0, 0, OGL.width, OGL.height, g_read_format, GL_UNSIGNED_BYTE, pixels_buffer);
    if (g_read_format == GL_BGRA) return;

    auto pixels = (uint8_t *)pixels_buffer;
    const size_t count = (size_t)OGL.width * OGL.height;
    for (size_t i = 0; i < count; i++)
    {
        const uint8_t r = pixels[i * 4 + 0];
        pixels[i * 4 + 0] = pixels[i * 4 + 2];
        pixels[i * 4 + 2] = r;
    }
}

void OGL_InitExtensions()
{
    if (OGL.isGLES)
    {
        if (!gladLoadGLES2Loader((GLADloadproc)g_wsi->gl_get_proc_address))
        {
            g_plugin->log_error("Error initializing GLAD (OpenGL ES 2.0+)");
            return;
        }
    }
    else
    {
        if (!gladLoadGLLoader((GLADloadproc)g_wsi->gl_get_proc_address))
        {
            g_plugin->log_error("Error initializing GLAD (OpenGL)");
            return;
        }
    }

    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &OGL.maxTextureUnits);
    OGL.maxTextureUnits = std::min(8, OGL.maxTextureUnits); // The plugin only supports 8, and 4 is really enough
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
    glBufferData(GL_ARRAY_BUFFER, sizeof(OGL.vertices), nullptr, GL_STREAM_DRAW);

    // configure vertex attributes
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(GLVertex), (void *)offsetof(GLVertex, x));
    glEnableVertexAttribArray(0);

    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(GLVertex), (void *)offsetof(GLVertex, color.r));
    glEnableVertexAttribArray(1);

    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(GLVertex), (void *)offsetof(GLVertex, secondaryColor.r));
    glEnableVertexAttribArray(2);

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

    if ((VI.width != 0) && (VI.height != 0) && (OGL.width != 0) && (OGL.height != 0))
    {
        const float sourceAspect = (float)VI.width / (float)VI.height;
        const float displayAspect = (float)OGL.width / (float)OGL.height;

        if (displayAspect > sourceAspect)
        {
            switch (OGL.aspectMode)
            {
            case AspectMode::Pillarbox:
                OGL.adjustScale = ((float)OGL.height * sourceAspect) / (float)OGL.width;
                OGL.adjustOffset = (float)OGL.width * (1.0f - OGL.adjustScale) / 2.0f;
                OGL.adjustScreen = TRUE;
                break;
            case AspectMode::Widescreen:
                OGL.widescreenScale = sourceAspect / displayAspect;
                break;
            case AspectMode::Stretch:
                break;
            }
        }
    }

    OGL.scaleX = (OGL.width * OGL.adjustScale) / (float)VI.width;
    OGL.scaleY = OGL.height / (float)VI.height;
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

    // Bind FBO and link to RBOs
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

    // clear main buffer to black
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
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
    if (g_wsi->new_gl_context(&request_format, &g_wsi_context) == M64RRSpec::GraphicsResult::Ok)
    {
        OGL.isGLES = true;
    }
    else
    {
        g_plugin->log_info("OpenGL ES 3.0 context unavailable; falling back to desktop OpenGL 4.1 Core.");
        request_format.major_version = 4;
        request_format.minor_version = 1;
        request_format.context_type = M64RRSpec::GLContextType::OpenGLCore;

        need(g_wsi->new_gl_context(&request_format, &g_wsi_context) == M64RRSpec::GraphicsResult::Ok,
            "Creating fallback desktop OpenGL context failed.");
        OGL.isGLES = false;
    }
    if (OGL.msaa > 0) g_plugin->log_warn("MSAA is not supported with FBO rendering yet; ignoring it.");

    OGL_InitExtensions();
    OGL_InitStates();
    glDisable(GL_FRAMEBUFFER_SRGB);

    g_plugin->log_info(OGL.isGLES ? "TASVideo: running on an OpenGL ES 2.0 context."
                                  : "TASVideo: running on a desktop OpenGL 4.1 Core context.");

    OGL.context_initialized = TRUE;

    return TRUE;
}

static void OGL_ClearStates()
{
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

    return TRUE;
}

bool OGL_Start()
{
    if (!OGL.context_initialized && !OGL_InitContext()) return FALSE;

    TextureCache_Init();
    Combiner_Init();

    gSP.changed = gDP.changed = 0xFFFFFFFF;
    OGL_UpdateScale();

    return TRUE;
}

void OGL_Stop()
{
    if (!OGL.context_initialized) return;
    native_width = native_height = 0;
    Combiner_Destroy();
    FrameBuffer_Commit();
    FrameBuffer_Discard();
    TextureCache_Destroy();
    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);

    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glFinish();
}

void OGL_ClearOutput()
{
    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    const auto scissor = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (scissor) glEnable(GL_SCISSOR_TEST);
}

void OGL_Present(bool restore_from_ram)
{
    VI_UpdateSize();
    OGL_UpdateScale();
    FrameBuffer_Present(
        g_fbo, OGL.adjustOffset, OGL.adjustOffset + OGL.width * OGL.adjustScale, OGL.height, restore_from_ram);
}

static bool OGL_BindDrawTarget(float bottom)
{
    if (!FrameBuffer_Enabled())
    {
        glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
        return false;
    }

    const float clipped = std::clamp(std::min(bottom, gDP.scissor.lry), 1.0f, 4096.0f);
    const u32 rows = static_cast<u32>(std::ceil(clipped));
    if (native_height && rows > native_height && OGL.numVertices) OGL_DrawTriangles();

    u32 width = 0, height = 0;
    const bool native = FrameBuffer_BindColor(rows, width, height);
    if (!native) glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    if (native_width != width || native_height != height)
    {
        native_width = width;
        native_height = height;
        gSP.changed |= CHANGED_VIEWPORT;
        gDP.changed |= CHANGED_SCISSOR;
    }
    return native;
}

static float OGL_DrawWidth()
{
    return native_width ? float(native_width) : VI.width;
}
static float OGL_DrawHeight()
{
    return native_height ? float(native_height) : VI.height;
}

static float OGL_PrimitiveBottom(SPVertex *vertices, const int *indices, int count)
{
    float bottom = 0;
    for (int i = 0; i < count; ++i)
    {
        const auto &v = vertices[indices[i]];
        if (v.w <= 0) return gSP.viewport.y + gSP.viewport.height;
        bottom = std::max(bottom, gSP.viewport.y + (1.0f - v.y / v.w) * gSP.viewport.height * 0.5f);
    }
    return std::min(bottom, gSP.viewport.y + gSP.viewport.height);
}

static void OGL_SetRectViewport()
{
    if (native_height)
        glViewport(0, 0, native_width, native_height);
    else if (OGL.adjustScreen)
        glViewport((GLint)OGL.adjustOffset, 0, (GLint)((float)OGL.width * OGL.adjustScale), (GLint)OGL.height);
    else
        glViewport(0, 0, (GLint)OGL.width, (GLint)OGL.height);
}

static float OGL_AdjustRectX(float x, float rectWidth)
{
    if (native_width) return x;
    const bool stretch = OGL.stretchFullscreenRects && fabs(rectWidth) >= VI.width * 9.0f / 10.0f;
    if (OGL.widescreenScale != 1.0f && !stretch)
        return x * OGL.widescreenScale + (float)VI.width * (1.0f - OGL.widescreenScale) / 2.0f;

    return x;
}

void OGL_UpdateCullFace()
{
    if (gSP.geometryMode & G_CULL_BOTH)
    {
        glEnable(GL_CULL_FACE);

        if (gSP.geometryMode & G_CULL_BACK)
            glCullFace(GL_BACK);
        else
            glCullFace(GL_FRONT);
    }
    else
        glDisable(GL_CULL_FACE);
}

void OGL_UpdateViewport()
{
    const float scale_x = native_width ? 1.0f : OGL.scaleX;
    const float scale_y = native_height ? 1.0f : OGL.scaleY;
    const float viewportX = (!native_width && OGL.adjustScreen) ? OGL.adjustOffset + (gSP.viewport.x * scale_x)
                                                                : (gSP.viewport.x * scale_x);
    const float viewportY = (OGL_DrawHeight() - (gSP.viewport.y + gSP.viewport.height)) * scale_y;
    const float viewportWidth = gSP.viewport.width * scale_x;
    const float viewportHeight = gSP.viewport.height * scale_y;

    glViewport((GLint)viewportX, (GLint)viewportY, (GLint)viewportWidth, (GLint)viewportHeight);
    OGL_DepthRange(0.0f, 1.0f); // gSP.viewport.nearz, gSP.viewport.farz );
}

void OGL_UpdateDepthUpdate()
{
    if (gDP.otherMode.depthUpdate)
        glDepthMask(TRUE);
    else
        glDepthMask(FALSE);
}

void OGL_UpdateStates()
{
    if (gSP.changed & CHANGED_GEOMETRYMODE)
    {
        OGL_UpdateCullFace();

        Combiner_SetFogEnabled((gSP.geometryMode & G_FOG) && OGL.fog);

        gSP.changed &= ~CHANGED_GEOMETRYMODE;
    }

    if (gSP.geometryMode & G_ZBUFFER)
        glEnable(GL_DEPTH_TEST);
    else
        glDisable(GL_DEPTH_TEST);

    if (gDP.changed & CHANGED_RENDERMODE)
    {
        if (gDP.otherMode.depthCompare)
            glDepthFunc(GL_LEQUAL);
        else
            glDepthFunc(GL_ALWAYS);

        OGL_UpdateDepthUpdate();

        if (gDP.otherMode.depthMode == ZMODE_DEC)
            glEnable(GL_POLYGON_OFFSET_FILL);
        else
        {
            //			glPolygonOffset( -3.0f, -3.0f );
            glDisable(GL_POLYGON_OFFSET_FILL);
        }
    }

    if ((gDP.changed & CHANGED_ALPHACOMPARE) || (gDP.changed & CHANGED_RENDERMODE))
    {
        if ((gDP.otherMode.alphaCompare == G_AC_THRESHOLD) && !(gDP.otherMode.alphaCvgSel))
            Combiner_SetAlphaTest((gDP.blendColor.a > 0.0f) ? 1 : 2, gDP.blendColor.a);
        else if (OGL.usePolygonStipple && (gDP.otherMode.alphaCompare == G_AC_DITHER) && !(gDP.otherMode.alphaCvgSel))
            Combiner_SetAlphaTest(3, 0.0f);
        // Used in TEX_EDGE and similar render modes
        else if (gDP.otherMode.cvgXAlpha)
            Combiner_SetAlphaTest(1, 0.5f); // arbitrary threshold that gives nice results
        else
            Combiner_SetAlphaTest(0, 0.0f);
    }

    if (gDP.changed & CHANGED_SCISSOR)
    {
        const float scale_x = native_width ? 1.0f : OGL.scaleX;
        const float scale_y = native_height ? 1.0f : OGL.scaleY;
        const float scissorX = (!native_width && OGL.adjustScreen) ? OGL.adjustOffset + (gDP.scissor.ulx * scale_x)
                                                                   : (gDP.scissor.ulx * scale_x);
        const float scissorY = (OGL_DrawHeight() - gDP.scissor.lry) * scale_y;
        const float scissorWidth = (gDP.scissor.lrx - gDP.scissor.ulx) * scale_x;
        const float scissorHeight = (gDP.scissor.lry - gDP.scissor.uly) * scale_y;

        glScissor((GLint)scissorX, (GLint)scissorY, (GLint)scissorWidth, (GLint)scissorHeight);
    }

    if (gSP.changed & CHANGED_VIEWPORT)
    {
        OGL_UpdateViewport();
    }

    if ((gDP.changed & CHANGED_COMBINE) || (gDP.changed & CHANGED_CYCLETYPE))
    {
        if (gDP.otherMode.cycleType == G_CYC_COPY)
            Combiner_SetCombine(EncodeCombineMode(0, 0, 0, TEXEL0, 0, 0, 0, TEXEL0, 0, 0, 0, TEXEL0, 0, 0, 0, TEXEL0));
        else if (gDP.otherMode.cycleType == G_CYC_FILL)
            Combiner_SetCombine(EncodeCombineMode(0, 0, 0, SHADE, 0, 0, 0, 1, 0, 0, 0, SHADE, 0, 0, 0, 1));
        else
            Combiner_SetCombine(gDP.combine.mux);
    }

    if ((gDP.changed & CHANGED_COMBINE_COLORS) || (gDP.changed & CHANGED_FOGCOLOR))
    {
        Combiner_UpdateCombineColors();
        gDP.changed &= ~CHANGED_FOGCOLOR;
    }

    if ((gSP.changed & CHANGED_TEXTURE) || (gDP.changed & CHANGED_TILE) || (gDP.changed & CHANGED_TMEM))
    {
        Combiner_BeginTextureUpdate();

        if (combiner.usesT0)
        {
            TextureCache_Update(0);

            gSP.changed &= ~CHANGED_TEXTURE;
            gDP.changed &= ~CHANGED_TILE;
            gDP.changed &= ~CHANGED_TMEM;
        }
        else
        {
            TextureCache_ActivateDummy(0);
        }

        if (combiner.usesT1)
        {
            TextureCache_Update(1);

            gSP.changed &= ~CHANGED_TEXTURE;
            gDP.changed &= ~CHANGED_TILE;
            gDP.changed &= ~CHANGED_TMEM;
        }
        else
        {
            TextureCache_ActivateDummy(1);
        }

        Combiner_EndTextureUpdate();
    }

    if ((gDP.changed & CHANGED_RENDERMODE) || (gDP.changed & CHANGED_CYCLETYPE))
    {
        if ((gDP.otherMode.forceBlender) && (gDP.otherMode.cycleType != G_CYC_COPY) &&
            (gDP.otherMode.cycleType != G_CYC_FILL) && !(gDP.otherMode.alphaCvgSel))
        {
            glEnable(GL_BLEND);

            switch (gDP.otherMode.l >> 16)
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

        if (gDP.otherMode.cycleType == G_CYC_FILL)
        {
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glEnable(GL_BLEND);
        }
    }

    gDP.changed &= CHANGED_TILE | CHANGED_TMEM;
    gSP.changed &= CHANGED_TEXTURE | CHANGED_MATRIX;
}

static void OGL_QueueTriangle(SPVertex *vertices, const int (&v)[3], bool stretch)
{

    if (gSP.changed || gDP.changed) OGL_UpdateStates();

    //	Playing around with lod fraction junk...
    //	float ds = max( max( fabs( vertices[v0].s - vertices[v1].s ), fabs( vertices[v0].s - vertices[v2].s ) ), fabs(
    // vertices[v1].s - vertices[v2].s ) ) * cache.current[0]->shiftScaleS * gSP.texture.scales; 	float dx = max( max(
    // fabs( vertices[v0].x / vertices[v0].w - vertices[v1].x / vertices[v1].w ), fabs( vertices[v0].x / vertices[v0].w
    // - vertices[v2].x / vertices[v2].w ) ), fabs( vertices[v1].x / vertices[v1].w - vertices[v2].x / vertices[v2].w )
    // ) * gSP.viewport.vscale[0]; 	float lod = ds / dx; 	float lod_fraction = min( 1.0f, max( 0.0f, lod - 1.0f ) /
    // max( 1.0f, gSP.texture.level ) );

    for (int i = 0; i < 3; i++)
    {
        OGL.vertices[OGL.numVertices].x = (stretch || native_width) ? vertices[v[i]].originalX : vertices[v[i]].x;
        OGL.vertices[OGL.numVertices].y = vertices[v[i]].y;
        OGL.vertices[OGL.numVertices].z =
            gDP.otherMode.depthSource == G_ZS_PRIM ? gDP.primDepth.z * vertices[v[i]].w : vertices[v[i]].z;
        OGL.vertices[OGL.numVertices].w = vertices[v[i]].w;

        // The vertex color carries SHADE and nothing else: the shader reads PRIM/ENV straight from
        // their uniforms, so the old fixed-function trick of smuggling a constant color in through
        // the vertex color must not overwrite it here.
        OGL.vertices[OGL.numVertices].color.r = vertices[v[i]].r;
        OGL.vertices[OGL.numVertices].color.g = vertices[v[i]].g;
        OGL.vertices[OGL.numVertices].color.b = vertices[v[i]].b;
        OGL.vertices[OGL.numVertices].color.a = vertices[v[i]].a;

        OGL.vertices[OGL.numVertices].secondaryColor.r = 0.0f;
        OGL.vertices[OGL.numVertices].secondaryColor.g = 0.0f;
        OGL.vertices[OGL.numVertices].secondaryColor.b = 0.0f;
        OGL.vertices[OGL.numVertices].secondaryColor.a = 1.0f;

        if ((gSP.geometryMode & G_FOG) && OGL.fog)
        {
            if (vertices[v[i]].z < -vertices[v[i]].w)
                OGL.vertices[OGL.numVertices].fog = std::max(0.0f, -(float)gSP.fog.multiplier + (float)gSP.fog.offset);
            else
                OGL.vertices[OGL.numVertices].fog = std::max(
                    0.0f, vertices[v[i]].z / vertices[v[i]].w * (float)gSP.fog.multiplier + (float)gSP.fog.offset);
        }

        if (combiner.usesT0)
        {
            OGL.vertices[OGL.numVertices].s0 = (vertices[v[i]].s * cache.current[0]->shiftScaleS * gSP.texture.scales -
                                                   gSP.textureTile[0]->fuls + cache.current[0]->offsetS) *
                                               cache.current[0]->scaleS;
            OGL.vertices[OGL.numVertices].t0 = (vertices[v[i]].t * cache.current[0]->shiftScaleT * gSP.texture.scalet -
                                                   gSP.textureTile[0]->fult + cache.current[0]->offsetT) *
                                               cache.current[0]->scaleT;
        }

        if (combiner.usesT1)
        {
            OGL.vertices[OGL.numVertices].s1 = (vertices[v[i]].s * cache.current[1]->shiftScaleS * gSP.texture.scales -
                                                   gSP.textureTile[1]->fuls + cache.current[1]->offsetS) *
                                               cache.current[1]->scaleS;
            OGL.vertices[OGL.numVertices].t1 = (vertices[v[i]].t * cache.current[1]->shiftScaleT * gSP.texture.scalet -
                                                   gSP.textureTile[1]->fult + cache.current[1]->offsetT) *
                                               cache.current[1]->scaleT;
        }
        OGL.numVertices++;
    }
    OGL.numTriangles++;

    if (OGL.numVertices >= 255) OGL_DrawTriangles();
}

void OGL_AddTriangle(SPVertex *vertices, int v0, int v1, int v2, bool stretch)
{
    const int v[]{v0, v1, v2};
    if (FrameBuffer_Enabled()) OGL_BindDrawTarget(OGL_PrimitiveBottom(vertices, v, 3));
    OGL_QueueTriangle(vertices, v, stretch);
}

void OGL_DrawSprite(SPVertex *vertices)
{
    if (FrameBuffer_Enabled() && OGL.numVertices) OGL_DrawTriangles();
    const float bottom = std::max({vertices[0].y, vertices[1].y, vertices[2].y, vertices[3].y});
    const bool native = FrameBuffer_Enabled() && OGL_BindDrawTarget(bottom);
    OGL_SetOrthoProjection(0.0f, OGL_DrawWidth(), OGL_DrawHeight(), 0.0f, 0.0f, 32767.0f);
    OGL_QueueTriangle(vertices, {0, 1, 2}, false);
    OGL_QueueTriangle(vertices, {0, 2, 3}, false);
    if (native) OGL_SetRectViewport();
    OGL_DrawTriangles();
    OGL_SetIdentityProjection();
    if (native) OGL_UpdateViewport();
}

void OGL_DrawTriangles()
{
    if (!OGL.numVertices) return;
    if (OGL.usePolygonStipple && (gDP.otherMode.alphaCompare == G_AC_DITHER) && !(gDP.otherMode.alphaCvgSel))
        Combiner_UpdateDither(gDP.envColor.a);

    const bool native = OGL_BindDrawTarget(native_height ? float(native_height) : 1.0f);
    OGL_UploadVertices(OGL.numVertices);
    glDrawArrays(GL_TRIANGLES, 0, OGL.numVertices);
    if (native) FrameBuffer_Drawn();
    OGL.numTriangles = OGL.numVertices = 0;
}

void OGL_DrawLine(SPVertex *vertices, int v0, int v1, float width)
{
    int v[] = {v0, v1};
    if (FrameBuffer_Enabled() && OGL.numVertices) OGL_DrawTriangles();
    const bool native = FrameBuffer_Enabled() && OGL_BindDrawTarget(OGL_PrimitiveBottom(vertices, v, 2));

    if (gSP.changed || gDP.changed) OGL_UpdateStates();

    glLineWidth(OGL.isGLES ? width * (native ? 1.0f : OGL.scaleX) : 1.0f);

    for (int i = 0; i < 2; i++)
    {
        OGL.vertices[i].color.r = vertices[v[i]].r;
        OGL.vertices[i].color.g = vertices[v[i]].g;
        OGL.vertices[i].color.b = vertices[v[i]].b;
        OGL.vertices[i].color.a = vertices[v[i]].a;

        OGL.vertices[i].secondaryColor.r = 0.0f;
        OGL.vertices[i].secondaryColor.g = 0.0f;
        OGL.vertices[i].secondaryColor.b = 0.0f;
        OGL.vertices[i].secondaryColor.a = 1.0f;

        OGL.vertices[i].x = native ? vertices[v[i]].originalX : vertices[v[i]].x;
        OGL.vertices[i].y = vertices[v[i]].y;
        OGL.vertices[i].z = vertices[v[i]].z;
        OGL.vertices[i].w = vertices[v[i]].w;
        OGL.vertices[i].fog = 0.0f;
    }
    OGL_UploadVertices(2);
    glDrawArrays(GL_LINES, 0, 2);
    if (native) FrameBuffer_Drawn();
}

bool OGL_FillNativeRect(int left, int top, int right, int bottom, u32 value)
{
    if (!FrameBuffer_Enabled()) return false;
    if (OGL.numVertices) OGL_DrawTriangles();
    if (!OGL_BindDrawTarget(bottom)) return false;

    left = std::max({left, 0, static_cast<int>(gDP.scissor.ulx)});
    top = std::max({top, 0, static_cast<int>(gDP.scissor.uly)});
    right = std::min({right, static_cast<int>(native_width), static_cast<int>(gDP.scissor.lrx)});
    bottom = std::min({bottom, static_cast<int>(native_height), static_cast<int>(gDP.scissor.lry)});
    if (right <= left || bottom <= top) return true;

    FrameBuffer_Fill(left, top, right - left, bottom - top, value);
    return true;
}

void OGL_DrawRect(int ulx, int uly, int lrx, int lry, float *color)
{
    if (FrameBuffer_Enabled() && OGL.numVertices) OGL_DrawTriangles();
    const bool native = OGL_BindDrawTarget(lry);
    OGL_UpdateStates();

    if (!native) glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    OGL_SetOrthoProjection(0.0f, OGL_DrawWidth(), OGL_DrawHeight(), 0.0f, 1.0f, -1.0f);

    OGL_SetRectViewport();
    OGL_DepthRange(0.0f, 1.0f);

    const float rectZ = (gDP.otherMode.depthSource == G_ZS_PRIM) ? gDP.primDepth.z : 0.0f;

    const float ulxa = OGL_AdjustRectX((float)ulx, (float)(lrx - ulx));
    const float lrxa = OGL_AdjustRectX((float)lrx, (float)(lrx - ulx));

    OGL.vertices[0].x = ulxa;
    OGL.vertices[0].y = uly;
    OGL.vertices[1].x = lrxa;
    OGL.vertices[1].y = uly;
    OGL.vertices[2].x = ulxa;
    OGL.vertices[2].y = lry;

    OGL.vertices[3].x = lrxa;
    OGL.vertices[3].y = uly;
    OGL.vertices[4].x = lrxa;
    OGL.vertices[4].y = lry;
    OGL.vertices[5].x = ulxa;
    OGL.vertices[5].y = lry;

    for (int i = 0; i < 6; i++)
    {
        OGL.vertices[i].z = rectZ;
        OGL.vertices[i].w = 1.0f;
        OGL.vertices[i].color.r = color[0];
        OGL.vertices[i].color.g = color[1];
        OGL.vertices[i].color.b = color[2];
        OGL.vertices[i].color.a = color[3];
        OGL.vertices[i].fog = 0.0f;
    }

    OGL_UploadVertices(6);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    if (native) FrameBuffer_Drawn();

    OGL_SetIdentityProjection();
    OGL_UpdateCullFace();
    OGL_UpdateViewport();
    glEnable(GL_SCISSOR_TEST);
}

void OGL_DrawTexturedRect(
    float ulx, float uly, float lrx, float lry, float uls, float ult, float lrs, float lrt, bool flip)
{
    GLVertex rect[2] = {
        {ulx, uly, gDP.otherMode.depthSource == G_ZS_PRIM ? gDP.primDepth.z : gSP.viewport.nearz, 1.0f,
            {/*gDP.blendColor.r, gDP.blendColor.g, gDP.blendColor.b, gDP.blendColor.a */ 1.0f, 1.0f, 1.0f, 0.0f},
            {1.0f, 1.0f, 1.0f, 1.0f}, uls, ult, uls, ult, 0.0f},
        {lrx, lry, gDP.otherMode.depthSource == G_ZS_PRIM ? gDP.primDepth.z : gSP.viewport.nearz, 1.0f,
            {/*gDP.blendColor.r, gDP.blendColor.g, gDP.blendColor.b, gDP.blendColor.a*/ 1.0f, 1.0f, 1.0f, 0.0f},
            {1.0f, 1.0f, 1.0f, 1.0f}, lrs, lrt, lrs, lrt, 0.0f},
    };

    if (FrameBuffer_Enabled() && OGL.numVertices) OGL_DrawTriangles();
    const bool native = OGL_BindDrawTarget(lry);
    OGL_UpdateStates();

    glDisable(GL_CULL_FACE);
    OGL_SetOrthoProjection(0.0f, OGL_DrawWidth(), OGL_DrawHeight(), 0.0f, 1.0f, -1.0f);

    OGL_SetRectViewport();

    const float rectWidth = rect[1].x - rect[0].x;
    rect[0].x = OGL_AdjustRectX(rect[0].x, rectWidth);
    rect[1].x = OGL_AdjustRectX(rect[1].x, rectWidth);

    if (combiner.usesT0)
    {
        rect[0].s0 = rect[0].s0 * cache.current[0]->shiftScaleS - gSP.textureTile[0]->fuls;
        rect[0].t0 = rect[0].t0 * cache.current[0]->shiftScaleT - gSP.textureTile[0]->fult;
        rect[1].s0 = (rect[1].s0 + 1.0f) * cache.current[0]->shiftScaleS - gSP.textureTile[0]->fuls;
        rect[1].t0 = (rect[1].t0 + 1.0f) * cache.current[0]->shiftScaleT - gSP.textureTile[0]->fult;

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

        glActiveTexture(GL_TEXTURE0);

        if ((rect[0].s0 >= 0.0f) && (rect[1].s0 <= cache.current[0]->width))
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        // glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT );
        // glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT );

        if ((rect[0].t0 >= 0.0f) && (rect[1].t0 <= cache.current[0]->height))
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        //		GLint height;

        //		glGetTexLevelParameteriv( GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height );

        rect[0].s0 *= cache.current[0]->scaleS;
        rect[0].t0 *= cache.current[0]->scaleT;
        rect[1].s0 *= cache.current[0]->scaleS;
        rect[1].t0 *= cache.current[0]->scaleT;
    }

    if (combiner.usesT1)
    {
        rect[0].s1 = rect[0].s1 * cache.current[1]->shiftScaleS - gSP.textureTile[1]->fuls;
        rect[0].t1 = rect[0].t1 * cache.current[1]->shiftScaleT - gSP.textureTile[1]->fult;
        rect[1].s1 = (rect[1].s1 + 1.0f) * cache.current[1]->shiftScaleS - gSP.textureTile[1]->fuls;
        rect[1].t1 = (rect[1].t1 + 1.0f) * cache.current[1]->shiftScaleT - gSP.textureTile[1]->fult;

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

        glActiveTexture(GL_TEXTURE1);

        if ((rect[0].s1 == 0.0f) && (rect[1].s1 <= cache.current[1]->width))
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);

        if ((rect[0].t1 == 0.0f) && (rect[1].t1 <= cache.current[1]->height))
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        rect[0].s1 *= cache.current[1]->scaleS;
        rect[0].t1 *= cache.current[1]->scaleT;
        rect[1].s1 *= cache.current[1]->scaleS;
        rect[1].t1 *= cache.current[1]->scaleT;
    }

    if (gDP.otherMode.cycleType == G_CYC_COPY)
    {
        glActiveTexture(GL_TEXTURE0);

        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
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
        OGL.vertices[i].secondaryColor = rect[0].secondaryColor;
    }

    OGL_UploadVertices(4);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (native) FrameBuffer_Drawn();

    OGL_SetIdentityProjection();
    OGL_UpdateCullFace();
    OGL_UpdateViewport();
}

void OGL_ClearDepthBuffer()
{
    if (FrameBuffer_Enabled())
    {
        if (OGL.numVertices) OGL_DrawTriangles();
        const int right = std::max(0.0f, gDP.scissor.lrx);
        const int bottom = std::max(0.0f, gDP.scissor.lry);
        if (FrameBuffer_ClearDepth(gDP.colorImage.width, bottom, gDP.scissor.ulx, gDP.scissor.uly, right, bottom))
        {
            OGL_UpdateDepthUpdate();
            return;
        }
        OGL_BindDrawTarget(bottom);
    }
    OGL_UpdateStates();
    glDepthMask(TRUE);
    //	glEnable( GL_DEPTH_TEST );
    glClear(GL_DEPTH_BUFFER_BIT);

    OGL_UpdateDepthUpdate();
}

void OGL_ClearColorBuffer(float *color)
{
    if (FrameBuffer_Enabled() && OGL.numVertices) OGL_DrawTriangles();
    const bool native = OGL_BindDrawTarget(gDP.scissor.lry);
    if (native) OGL_UpdateStates();
    glClearColor(color[0], color[1], color[2], color[3]);
    glClear(GL_COLOR_BUFFER_BIT);
    if (native) FrameBuffer_Drawn();
}
