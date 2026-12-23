/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "LuaThread.hpp"

#include "Main.hpp"
#include <Common/Assert.hpp>
#include <exception>
#include <future>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace
{
std::thread thread;
thread_local bool on_lua_thread{};
thread_local bool servicing_lua{};
std::mutex mutex;
std::shared_ptr<Dispatcher> dispatcher;
bool accepting_work{};

struct Invocation
{
    const std::function<void()> &func;
    HANDLE event;
    std::exception_ptr exception;

    void run() noexcept
    {
        try
        {
            func();
        }
        catch (...)
        {
            exception = std::current_exception();
        }
        if (!SetEvent(event)) std::terminate();
    }
};

void wait_for_work(HANDLE event) noexcept
{
    for (;;)
    {
        const auto result = MsgWaitForMultipleObjectsEx(1, &event, INFINITE, QS_SENDMESSAGE, 0);
        if (result == WAIT_OBJECT_0) return;
        if (result != WAIT_OBJECT_0 + 1)
        {
            if (WaitForSingleObject(event, INFINITE) != WAIT_OBJECT_0) std::terminate();
            return;
        }
        MSG msg{};
        PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
    }
}

void submit_and_wait(const std::function<void()> &func)
{
    if (on_lua_thread)
    {
        func();
        return;
    }

    need(!servicing_lua, "Use a deferred callback while Lua waits for the UI thread");

    thread_local std::unique_ptr<void, decltype([](HANDLE handle) { CloseHandle(handle); })> cached_event;
    auto event = std::move(cached_event);
    if (!event)
    {
        event.reset(CreateEvent(nullptr, FALSE, FALSE, nullptr));
        if (!event)
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "CreateEvent for Lua");
    }

    Invocation request{func, event.get(), {}};
    {
        const std::lock_guard lock(mutex);
        if (!accepting_work) return;
        dispatcher->post([&request] { request.run(); });
    }
    wait_for_work(event.get());
    cached_event = std::move(event);
    if (request.exception) std::rethrow_exception(request.exception);
}

LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    if (msg == Dispatcher::message_id)
    {
        auto *target = reinterpret_cast<Dispatcher *>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
        target->execute(lparam);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wparam, lparam);
}
} // namespace

void LuaThread::start()
{
    std::promise<std::shared_ptr<Dispatcher>> ready;
    auto started = ready.get_future();
    thread = std::thread([ready = std::move(ready)]() mutable {
        on_lua_thread = true;
        const auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

        HWND hwnd{};
        std::shared_ptr<Dispatcher> target;
        try
        {
            WNDCLASS window_class{};
            window_class.lpfnWndProc = wndproc;
            window_class.hInstance = g_main_ctx.hinst;
            window_class.lpszClassName = "MupenLuaDispatcher";
            if (!RegisterClass(&window_class) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
                throw std::system_error(
                    static_cast<int>(GetLastError()), std::system_category(), "RegisterClass for Lua dispatcher");

            hwnd = CreateWindowEx(
                0, window_class.lpszClassName, "", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, g_main_ctx.hinst, nullptr);
            if (!hwnd)
                throw std::system_error(
                    static_cast<int>(GetLastError()), std::system_category(), "CreateWindowEx for Lua dispatcher");

            target = std::make_shared<Dispatcher>(hwnd);
            SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(target.get()));
            ready.set_value(target);
        }
        catch (...)
        {
            ready.set_exception(std::current_exception());
        }

        if (target)
        {
            MSG msg{};
            while (GetMessage(&msg, nullptr, 0, 0) > 0) DispatchMessage(&msg);
        }
        if (hwnd) DestroyWindow(hwnd);
        if (SUCCEEDED(hr)) CoUninitialize();
    });

    try
    {
        auto target = started.get();
        const std::lock_guard lock(mutex);
        dispatcher = std::move(target);
        accepting_work = true;
    }
    catch (...)
    {
        thread.join();
        throw;
    }
}

void LuaThread::stop_async(const std::function<void()> &cleanup, const std::function<void()> &on_stopped)
{
    const std::lock_guard lock(mutex);
    if (!accepting_work) return;

    dispatcher->post([cleanup, on_stopped] {
        cleanup();
        PostQuitMessage(0);
        g_main_ctx.dispatcher->post([on_stopped] {
            thread.join();
            {
                const std::lock_guard lock(mutex);
                dispatcher.reset();
            }
            on_stopped();
        });
    });
    accepting_work = false;
}

bool LuaThread::is_current()
{
    return on_lua_thread;
}

void LuaThread::post(const std::function<void()> &func)
{
    const std::lock_guard lock(mutex);
    if (accepting_work) dispatcher->post(func);
}

void LuaThread::invoke(const std::function<void()> &func)
{
    submit_and_wait(func);
}

void LuaThread::invoke_reentrant(const std::function<void()> &func)
{
    if (servicing_lua)
        dispatcher->invoke(func);
    else
        invoke(func);
}

void LuaThread::invoke_ui(const std::function<void()> &func)
{
    g_main_ctx.dispatcher->invoke([&] {
        const bool previous = servicing_lua;
        servicing_lua = true;
        try
        {
            func();
        }
        catch (...)
        {
            servicing_lua = previous;
            throw;
        }
        servicing_lua = previous;
    });
}
