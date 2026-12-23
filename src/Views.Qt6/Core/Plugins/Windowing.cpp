/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Windowing.hpp"
#include "Core/Graphics.hpp"

#include <expected>
#include <future>
#include <memory>

#include <QObject>
#include <QColorSpace>
#include <QGuiApplication>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QThread>
#include <qsurfaceformat.h>
#include <utility>

struct M64RRSpec::GLContext
{
    std::unique_ptr<QOffscreenSurface> surface;
    std::unique_ptr<QOpenGLContext> context;
};

static thread_local M64RRSpec::GLContext *g_last_context;

namespace QtWindowAPI
{
const M64RRSpec::WindowingAPI &functions()
{
    static const M64RRSpec::WindowingAPI s_instance{
        .new_gl_context = newGlContext,
        .free_gl_context = freeGlContext,
        .gl_make_current = glMakeCurrent,
        .gl_get_proc_address = glGetProcAddress,
    };
    return s_instance;
}

/**
 * @brief Creates a new OpenGL context using the provided surface format and makes it current.
 * @note The provided context is offscreen, and thus may not have a default framebuffer.
 *
 * @param format The surface format to use.
 * @param contextOut The context will be returned through this pointer. It cannot be null.
 * @return A result. If the result is GraphicsResult::Ok, the pointer written to `contextOut` will be valid.
 */
M64RRSpec::GraphicsResult newGlContext(M64RRSpec::GLSurfaceFormat *format, M64RRSpec::GLContext **contextOut)
{
    if (format == nullptr || contextOut == nullptr) return M64RRSpec::GraphicsResult::InvalidArgument;

    QThread *dstThread = QThread::currentThread();
    std::promise<std::expected<M64RRSpec::GLContext *, M64RRSpec::GraphicsResult>> promise;
    auto future = promise.get_future();

    QMetaObject::invokeMethod(qGuiApp, [format, contextOut, dstThread, promise = std::move(promise)]() mutable -> void {
        QSurfaceFormat qtFormat;

        // copy plugin's surface format to Qt
        if (format->major_version >= 0) qtFormat.setMajorVersion(format->major_version);
        if (format->minor_version >= 0) qtFormat.setMinorVersion(format->minor_version);
        switch (format->context_type)
        {
        case M64RRSpec::GLContextType::OpenGLCore:
            qtFormat.setRenderableType(QSurfaceFormat::OpenGL);
            qtFormat.setProfile(QSurfaceFormat::CoreProfile);
            break;
        case M64RRSpec::GLContextType::OpenGLCompat:
            qtFormat.setRenderableType(QSurfaceFormat::OpenGL);
            qtFormat.setProfile(QSurfaceFormat::CompatibilityProfile);
            break;
        case M64RRSpec::GLContextType::OpenGLES:
            qtFormat.setRenderableType(QSurfaceFormat::OpenGLES);
            break;
        default:
            break;
        }

        if (format->red_bits >= 0) qtFormat.setRedBufferSize(format->red_bits);
        if (format->green_bits >= 0) qtFormat.setGreenBufferSize(format->green_bits);
        if (format->blue_bits >= 0) qtFormat.setBlueBufferSize(format->blue_bits);
        if (format->alpha_bits >= 0) qtFormat.setAlphaBufferSize(format->alpha_bits);

        if (format->depth_bits >= 0) qtFormat.setDepthBufferSize(format->depth_bits);
        if (format->stencil_bits >= 0) qtFormat.setStencilBufferSize(format->stencil_bits);

        if (format->msaa_samples >= 0) qtFormat.setSamples(format->msaa_samples);

        qtFormat.setColorSpace(QColorSpace::SRgbLinear);

        // create surface and OpenGL context
        std::unique_ptr<QOffscreenSurface> surface{new QOffscreenSurface};
        surface->setFormat(qtFormat);
        surface->create();

        std::unique_ptr<QOpenGLContext> glContext{new QOpenGLContext};
        glContext->setShareContext(QOpenGLContext::globalShareContext());
        glContext->setFormat(qtFormat);
        if (!glContext->create())
        {
            promise.set_value(std::unexpected(M64RRSpec::GraphicsResult::GL_ContextCreationFailed));
            return;
        }

        // move to destination thread
        glContext->doneCurrent();
        surface->moveToThread(dstThread);
        glContext->moveToThread(dstThread);

        promise.set_value(new M64RRSpec::GLContext{std::move(surface), std::move(glContext)});
    });

    auto result = future.get();
    if (!result.has_value()) return result.error();

    auto *newContext = result.value();
    newContext->context->makeCurrent(newContext->surface.get());

    *contextOut = g_last_context = newContext;

    return M64RRSpec::GraphicsResult::Ok;
}
/**
 * @brief Frees the provided OpenGL context.
 * @return Frees OpenGL context.
 */
M64RRSpec::GraphicsResult freeGlContext(M64RRSpec::GLContext *context)
{
    if (context == nullptr) return M64RRSpec::GraphicsResult::InvalidArgument;

    if (context == g_last_context) g_last_context = nullptr;

    context->context->doneCurrent();
    context->context.reset();
    QOffscreenSurface *surface = context->surface.release();
    surface->moveToThread(qGuiApp->thread());
    surface->deleteLater();
    delete context;
    return M64RRSpec::GraphicsResult::Ok;
}
/**
 * @brief Makes the provided OpenGL context current.
 * @note OpenGL is single threaded. Calls to this function should occur from at most one thread.
 */
M64RRSpec::GraphicsResult glMakeCurrent(M64RRSpec::GLContext *context)
{
    if (context == nullptr) return M64RRSpec::GraphicsResult::InvalidArgument;
    g_last_context = context;
    if (!context->context->makeCurrent(context->surface.get())) return M64RRSpec::GraphicsResult::MiscError;
    return M64RRSpec::GraphicsResult::Ok;
}
/**
 * @brief Gets a pointer to an OpenGL function.
 * @note This must be called *after* a context is made current.
 */
void *glGetProcAddress(const char *symbol)
{
    if (!g_last_context) return nullptr;
    return (void *)g_last_context->context->getProcAddress(symbol);
}
} // namespace QtWindowAPI
