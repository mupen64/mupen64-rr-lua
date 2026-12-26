/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <components/CrashManager.hpp>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

#include <windows.h>
#include <commctrl.h>
#include <dbghelp.h>
#include <psapi.h>

#include <Common/IOUtils.hpp>
#include <Common.Views/App.hpp>
#include <Common.Views/Config.hpp>
#include <WinDarkMode.h>

#include "Loggers.hpp"
#include "Main.hpp"

#if defined(_MSC_VER)
#define MUPEN_FORCEINLINE __forceinline
#elif defined(__GNUC__)
#define MUPEN_FORCEINLINE __attribute__((always_inline)) inline
#else
#define MUPEN_FORCEINLINE inline
#endif

static constexpr ULONG stack_guarantee_bytes = 64 * 1024;

static constexpr DWORD status_fatal_app_exit = 0x40000015;
static constexpr DWORD status_bad_stack = 0xC0000028;
static constexpr DWORD status_invalid_image_format = 0xC000007B;
static constexpr DWORD status_dll_not_found = 0xC0000135;
static constexpr DWORD status_possible_deadlock = 0xC0000194;
static constexpr DWORD status_float_multiple_faults = 0xC00002B4;
static constexpr DWORD status_float_multiple_traps = 0xC00002B5;
static constexpr DWORD status_heap_corruption = 0xC0000374;
static constexpr DWORD status_stack_buffer_overrun = 0xC0000409;
static constexpr DWORD status_invalid_cruntime_parameter = 0xC0000417;
static constexpr DWORD status_assertion_failure = 0xC0000420;
static constexpr DWORD status_fail_fast_exception = 0xC0000602;
static constexpr DWORD msvc_cpp_exception_code = 0xE06D7363;
static constexpr DWORD gcc_cpp_exception_code = 0x20474343;

struct StacktraceInfo
{
    void *rtl_stacktrace[32]{};
};

struct StackOverflowRequest
{
    EXCEPTION_POINTERS *exception_pointers{};
    DWORD thread_id{};
};

struct StackOverflowState
{
    HANDLE trigger_event{};
    HANDLE done_event{};
    HANDLE worker_thread{};
    StackOverflowRequest request{};
};

static StacktraceInfo g_stacktrace_info;
static HMODULE g_module_handles[1024]{};
static std::atomic<DWORD> g_crashing_thread_id{0};
static StackOverflowState g_stack_overflow{};

[[nodiscard]] static constexpr std::string_view get_exception_code_name(DWORD code)
{
    switch (code)
    {
    case EXCEPTION_ACCESS_VIOLATION:
        return "EXCEPTION_ACCESS_VIOLATION";
    case EXCEPTION_DATATYPE_MISALIGNMENT:
        return "EXCEPTION_DATATYPE_MISALIGNMENT";
    case EXCEPTION_BREAKPOINT:
        return "EXCEPTION_BREAKPOINT";
    case EXCEPTION_SINGLE_STEP:
        return "EXCEPTION_SINGLE_STEP";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
        return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
    case EXCEPTION_FLT_DENORMAL_OPERAND:
        return "EXCEPTION_FLT_DENORMAL_OPERAND";
    case EXCEPTION_FLT_DIVIDE_BY_ZERO:
        return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
    case EXCEPTION_FLT_INEXACT_RESULT:
        return "EXCEPTION_FLT_INEXACT_RESULT";
    case EXCEPTION_FLT_INVALID_OPERATION:
        return "EXCEPTION_FLT_INVALID_OPERATION";
    case EXCEPTION_FLT_OVERFLOW:
        return "EXCEPTION_FLT_OVERFLOW";
    case EXCEPTION_FLT_STACK_CHECK:
        return "EXCEPTION_FLT_STACK_CHECK";
    case EXCEPTION_FLT_UNDERFLOW:
        return "EXCEPTION_FLT_UNDERFLOW";
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
        return "EXCEPTION_INT_DIVIDE_BY_ZERO";
    case EXCEPTION_INT_OVERFLOW:
        return "EXCEPTION_INT_OVERFLOW";
    case EXCEPTION_PRIV_INSTRUCTION:
        return "EXCEPTION_PRIV_INSTRUCTION";
    case EXCEPTION_IN_PAGE_ERROR:
        return "EXCEPTION_IN_PAGE_ERROR";
    case EXCEPTION_ILLEGAL_INSTRUCTION:
        return "EXCEPTION_ILLEGAL_INSTRUCTION";
    case EXCEPTION_NONCONTINUABLE_EXCEPTION:
        return "EXCEPTION_NONCONTINUABLE_EXCEPTION";
    case EXCEPTION_STACK_OVERFLOW:
        return "EXCEPTION_STACK_OVERFLOW";
    case EXCEPTION_INVALID_DISPOSITION:
        return "EXCEPTION_INVALID_DISPOSITION";
    case EXCEPTION_GUARD_PAGE:
        return "EXCEPTION_GUARD_PAGE";
    case EXCEPTION_INVALID_HANDLE:
        return "EXCEPTION_INVALID_HANDLE";
    case status_possible_deadlock:
        return "STATUS_POSSIBLE_DEADLOCK";
    case status_fatal_app_exit:
        return "STATUS_FATAL_APP_EXIT";
    case status_bad_stack:
        return "STATUS_BAD_STACK";
    case status_invalid_image_format:
        return "STATUS_INVALID_IMAGE_FORMAT";
    case status_dll_not_found:
        return "STATUS_DLL_NOT_FOUND";
    case status_float_multiple_faults:
        return "STATUS_FLOAT_MULTIPLE_FAULTS";
    case status_float_multiple_traps:
        return "STATUS_FLOAT_MULTIPLE_TRAPS";
    case status_heap_corruption:
        return "STATUS_HEAP_CORRUPTION";
    case status_stack_buffer_overrun:
        return "STATUS_STACK_BUFFER_OVERRUN";
    case status_invalid_cruntime_parameter:
        return "STATUS_INVALID_CRUNTIME_PARAMETER";
    case status_assertion_failure:
        return "STATUS_ASSERTION_FAILURE";
    case status_fail_fast_exception:
        return "STATUS_FAIL_FAST_EXCEPTION";
    case msvc_cpp_exception_code:
        return "MSVC_CPP_EXCEPTION";
    case gcc_cpp_exception_code:
        return "GCC_CPP_EXCEPTION";
    default:
        return "Unknown exception";
    }
}

[[nodiscard]] static std::string format_exception_code(DWORD code)
{
    return std::format("{} ({:#010x})", get_exception_code_name(code), code);
}

[[nodiscard]] static void *get_context_instruction_pointer(const CONTEXT &context)
{
#if defined(_M_X64) || defined(__x86_64__)
    return reinterpret_cast<void *>(context.Rip);
#elif defined(_M_IX86) || defined(__i386__)
    return reinterpret_cast<void *>(static_cast<uintptr_t>(context.Eip));
#else
    (void)context;
    return nullptr;
#endif
}

static std::filesystem::path get_minidump_path()
{
    return IOUtils::exe_path().parent_path() / "logs" / "mupen.dmp";
}

static bool try_enter_crash_handler()
{
    const DWORD current_thread = GetCurrentThreadId();
    DWORD expected = 0;
    if (g_crashing_thread_id.compare_exchange_strong(expected, current_thread))
    {
        return true;
    }

    if (expected == current_thread)
    {
        return false;
    }

    Sleep(INFINITE);
    return false;
}

static void enter_fatal_crash_handler_or_terminate(DWORD exit_code)
{
    if (!try_enter_crash_handler())
    {
        TerminateProcess(GetCurrentProcess(), exit_code);
        std::abort();
    }
}

static void create_minidump(EXCEPTION_POINTERS *e, DWORD thread_id)
{
    const auto minidump_path = get_minidump_path();
    std::error_code ec;
    std::filesystem::create_directories(minidump_path.parent_path(), ec);

    const HANDLE h_dump_file = CreateFileW(
        minidump_path.c_str(), GENERIC_WRITE, FILE_SHARE_WRITE | FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h_dump_file == INVALID_HANDLE_VALUE)
    {
        if (g_view_logger) g_view_logger->error("Couldn't open minidump file (error code: {})", GetLastError());
        return;
    }

    MINIDUMP_EXCEPTION_INFORMATION info{};
    info.ThreadId = thread_id;
    info.ExceptionPointers = e;
    info.ClientPointers = FALSE;

    if (!MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), h_dump_file, MiniDumpWithDataSegs,
            e ? &info : nullptr, nullptr, nullptr))
    {
        if (g_view_logger) g_view_logger->error("Couldn't create minidump (error code: {})", GetLastError());
    }

    CloseHandle(h_dump_file);
}

static void create_minidump_for_current_context(DWORD exception_code)
{
    CONTEXT context{};
    RtlCaptureContext(&context);

    EXCEPTION_RECORD record{};
    record.ExceptionCode = exception_code;
    record.ExceptionFlags = EXCEPTION_NONCONTINUABLE;
    record.ExceptionAddress = get_context_instruction_pointer(context);

    EXCEPTION_POINTERS pointers{};
    pointers.ExceptionRecord = &record;
    pointers.ContextRecord = &context;

    create_minidump(&pointers, GetCurrentThreadId());
}

static std::string get_metadata_for_exception_address(void *addr)
{
    const HANDLE h_process = GetCurrentProcess();
    const auto target_addr = reinterpret_cast<uintptr_t>(addr);
    DWORD cb_needed = 0;

    if (EnumProcessModules(h_process, g_module_handles, sizeof(g_module_handles), &cb_needed))
    {
        HMODULE maxbase = nullptr;
        uintptr_t maxbase_addr = 0;
        const auto module_count =
            std::min(static_cast<size_t>(cb_needed / sizeof(HMODULE)), std::size(g_module_handles));
        for (size_t i = 0; i < module_count; ++i)
        {
            const auto base_addr = reinterpret_cast<uintptr_t>(g_module_handles[i]);
            if (base_addr > maxbase_addr && base_addr <= target_addr)
            {
                maxbase = g_module_handles[i];
                maxbase_addr = base_addr;
            }
        }

        if (maxbase)
        {
            char modname[MAX_PATH]{};
            if (GetModuleBaseNameA(h_process, maxbase, modname, static_cast<DWORD>(std::size(modname))))
            {
                return std::format("Address: {:#08x} (closest: {} {:#08x})", target_addr, modname, maxbase_addr);
            }
        }
    }

    return std::format("Address: {:#08x}", target_addr);
}

static MUPEN_FORCEINLINE void fill_stacktrace_info()
{
    g_stacktrace_info = {};
    CaptureStackBackTrace(
        0, static_cast<DWORD>(std::size(g_stacktrace_info.rtl_stacktrace)), g_stacktrace_info.rtl_stacktrace, nullptr);
}

static void log_crash(std::string_view additional_exception_info)
{
    if (!g_view_logger) return;

    SYSTEMTIME time{};
    GetSystemTime(&time);

    g_view_logger->critical("Crash!");
    g_view_logger->critical("{}", get_mupen_name());
    g_view_logger->critical(
        "{:02}/{:02}/{} {:02}:{:02}:{:02}", time.wDay, time.wMonth, time.wYear, time.wHour, time.wMinute, time.wSecond);
    g_view_logger->critical("Video: {}", g_config.selected_video_plugin.string());
    g_view_logger->critical("Audio: {}", g_config.selected_audio_plugin.string());
    g_view_logger->critical("Input: {}", g_config.selected_input_plugin.string());
    g_view_logger->critical("RSP: {}", g_config.selected_rsp_plugin.string());
    if (g_main_ctx.core_ctx)
    {
        g_view_logger->critical("VCR Task: {}", static_cast<int>(g_main_ctx.core_ctx->vcr_get_task()));
        g_view_logger->critical("Core Executing: {}", g_main_ctx.core_ctx->vr_get_launched());
    }
    g_view_logger->critical("{}", additional_exception_info);

    g_view_logger->critical("RTL Stacktrace:");
    for (auto frame : g_stacktrace_info.rtl_stacktrace)
    {
        if (!frame)
        {
            break;
        }
        g_view_logger->critical("  {:#08x}", reinterpret_cast<uintptr_t>(frame));
    }

    g_view_logger->flush();
}

static void show_crash_dialog()
{
    if (g_config.silent_mode)
    {
        return;
    }

    const HWND owner = (is_on_gui_thread() && IsWindow(g_main_ctx.hwnd)) ? g_main_ctx.hwnd : nullptr;
    const wchar_t *content = L"Crash dumps have been automatically generated. The program will now exit.";

    const HRESULT hr = WinDarkMode::task_dialog(owner, g_main_ctx.hinst, L"Error", L"An error has occurred", content,
        TDCBF_CLOSE_BUTTON, TD_ERROR_ICON, nullptr);
    if (FAILED(hr))
    {
        MessageBoxW(owner, content, L"Error", MB_OK | MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST);
    }
}

static std::string format_exception_info(const EXCEPTION_POINTERS *e, std::string_view source)
{
    return std::format("{} {} {}", get_metadata_for_exception_address(e->ExceptionRecord->ExceptionAddress),
        format_exception_code(e->ExceptionRecord->ExceptionCode), source);
}

[[noreturn]] static void report_fatal_crash(std::string_view info, DWORD exit_code, EXCEPTION_POINTERS *e = nullptr)
{
    log_crash(info);
    if (e)
    {
        create_minidump(e, GetCurrentThreadId());
    }
    else
    {
        create_minidump_for_current_context(exit_code);
    }
    show_crash_dialog();
    TerminateProcess(GetCurrentProcess(), exit_code);
    std::abort();
}

static bool is_always_fatal_vectored_exception(DWORD code)
{
    switch (code)
    {
    case status_heap_corruption:
    case status_stack_buffer_overrun:
    case status_invalid_cruntime_parameter:
    case status_assertion_failure:
    case status_fatal_app_exit:
    case status_fail_fast_exception:
        return true;
    default:
        return false;
    }
}

static DWORD WINAPI stack_overflow_worker_proc(LPVOID)
{
    if (WaitForSingleObject(g_stack_overflow.trigger_event, INFINITE) != WAIT_OBJECT_0)
    {
        return 0;
    }

    EXCEPTION_POINTERS *const e = g_stack_overflow.request.exception_pointers;
    const DWORD faulting_thread_id = g_stack_overflow.request.thread_id;

    if (e && e->ExceptionRecord)
    {
        log_crash(format_exception_info(e, "(from SetUnhandledExceptionFilter on dedicated stack)"));
        create_minidump(e, faulting_thread_id);
    }
    else
    {
        log_crash("EXCEPTION_STACK_OVERFLOW (from SetUnhandledExceptionFilter on dedicated stack)");
        create_minidump(nullptr, faulting_thread_id);
    }

    show_crash_dialog();

    SetEvent(g_stack_overflow.done_event);
    return 0;
}

static void init_stack_overflow_handler()
{
    g_stack_overflow.trigger_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_stack_overflow.done_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (g_stack_overflow.trigger_event && g_stack_overflow.done_event)
    {
        g_stack_overflow.worker_thread = CreateThread(nullptr, 0, stack_overflow_worker_proc, nullptr, 0, nullptr);
    }

    if (!g_stack_overflow.worker_thread)
    {
        if (g_stack_overflow.trigger_event)
        {
            CloseHandle(g_stack_overflow.trigger_event);
            g_stack_overflow.trigger_event = nullptr;
        }
        if (g_stack_overflow.done_event)
        {
            CloseHandle(g_stack_overflow.done_event);
            g_stack_overflow.done_event = nullptr;
        }
    }
}

static LONG WINAPI exception_handler(EXCEPTION_POINTERS *e)
{
    if (!e || !e->ExceptionRecord) return EXCEPTION_CONTINUE_SEARCH;
    if (!try_enter_crash_handler()) return EXCEPTION_CONTINUE_SEARCH;

    if (e->ExceptionRecord->ExceptionCode == EXCEPTION_STACK_OVERFLOW && g_stack_overflow.worker_thread)
    {
        g_stack_overflow.request.exception_pointers = e;
        g_stack_overflow.request.thread_id = GetCurrentThreadId();
        SetEvent(g_stack_overflow.trigger_event);
        WaitForSingleObject(g_stack_overflow.done_event, INFINITE);
        TerminateProcess(GetCurrentProcess(), e->ExceptionRecord->ExceptionCode);
        return EXCEPTION_EXECUTE_HANDLER;
    }

    fill_stacktrace_info();
    report_fatal_crash(
        format_exception_info(e, "(from SetUnhandledExceptionFilter)"), e->ExceptionRecord->ExceptionCode, e);
}

static LONG WINAPI vectored_exception_handler(EXCEPTION_POINTERS *e)
{
    if (!e || !e->ExceptionRecord) return EXCEPTION_CONTINUE_SEARCH;

    const DWORD code = e->ExceptionRecord->ExceptionCode;
    if (!is_always_fatal_vectored_exception(code)) return EXCEPTION_CONTINUE_SEARCH;
    if (!try_enter_crash_handler()) return EXCEPTION_CONTINUE_SEARCH;

    fill_stacktrace_info();
    report_fatal_crash(format_exception_info(e, "(from AddVectoredExceptionHandler)"), code, e);
}

static void invalid_parameter_handler(
    const wchar_t *expression, const wchar_t *function, const wchar_t *file, unsigned int line, uintptr_t)
{
    enter_fatal_crash_handler_or_terminate(status_invalid_cruntime_parameter);
    fill_stacktrace_info();

    const auto exception_info = std::format(
        "File: {} Function: {} Expression: {} Line: {} (from _set_invalid_parameter_handler)",
        file ? IOUtils::to_utf8_string(file) : "(unknown)", function ? IOUtils::to_utf8_string(function) : "(unknown)",
        expression ? IOUtils::to_utf8_string(expression) : "(unknown)", line);

    report_fatal_crash(exception_info, status_invalid_cruntime_parameter);
}

static void purecall_handler()
{
    enter_fatal_crash_handler_or_terminate(status_fatal_app_exit);
    fill_stacktrace_info();

    report_fatal_crash("Pure virtual function call (from _set_purecall_handler)", status_fatal_app_exit);
}

static void mupen64_terminate_handler()
{
    enter_fatal_crash_handler_or_terminate(status_fatal_app_exit);
    fill_stacktrace_info();

    std::string exception_info = "std::terminate called";
    if (const auto current_exception = std::current_exception())
    {
        try
        {
            std::rethrow_exception(current_exception);
        }
        catch (const std::exception &ex)
        {
            exception_info += std::format(": {}", ex.what());
        }
        catch (...)
        {
            exception_info += ": unknown exception type";
        }
    }
    exception_info += " (from std::set_terminate)";

    report_fatal_crash(exception_info, status_fatal_app_exit);
}

static constexpr std::string_view signal_name(int sig)
{
    switch (sig)
    {
    case SIGABRT:
        return "SIGABRT";
#ifdef SIGABRT_COMPAT
    case SIGABRT_COMPAT:
        return "SIGABRT_COMPAT";
#endif
    case SIGFPE:
        return "SIGFPE";
    case SIGILL:
        return "SIGILL";
    case SIGSEGV:
        return "SIGSEGV";
    default:
        return "Unknown signal";
    }
}

static void signal_handler(int sig)
{
    enter_fatal_crash_handler_or_terminate(status_fatal_app_exit);
    fill_stacktrace_info();

    auto *exception_pointers = static_cast<EXCEPTION_POINTERS *>(_pxcptinfoptrs);
    if (exception_pointers && exception_pointers->ExceptionRecord)
    {
        report_fatal_crash(format_exception_info(exception_pointers, std::format("(from signal {})", signal_name(sig))),
            exception_pointers->ExceptionRecord->ExceptionCode, exception_pointers);
    }

    report_fatal_crash(
        std::format("Signal {} ({}) (from signal handler)", signal_name(sig), sig), status_fatal_app_exit);
}

// See https://randomascii.wordpress.com/2012/07/05/when-even-crashing-doesnt-work/
static void enable_crashing_on_crashes()
{
    constexpr DWORD exception_swallowing = 0x1;
    using GetPolicyFn = BOOL(WINAPI *)(LPDWORD lp_flags);
    using SetPolicyFn = BOOL(WINAPI *)(DWORD dw_flags);

    const HMODULE k32 = GetModuleHandleA("kernel32.dll");
    if (!k32) return;

    const auto p_get_policy = reinterpret_cast<GetPolicyFn>(
        reinterpret_cast<void *>(GetProcAddress(k32, "GetProcessUserModeExceptionPolicy")));
    const auto p_set_policy = reinterpret_cast<SetPolicyFn>(
        reinterpret_cast<void *>(GetProcAddress(k32, "SetProcessUserModeExceptionPolicy")));
    if (p_get_policy && p_set_policy)
    {
        DWORD dw_flags = 0;
        if (p_get_policy(&dw_flags))
        {
            p_set_policy(dw_flags & ~exception_swallowing);
        }
    }
}

void CrashManager::init()
{
    enable_crashing_on_crashes();

    ULONG guarantee = stack_guarantee_bytes;
    SetThreadStackGuarantee(&guarantee);

    init_stack_overflow_handler();

    SetUnhandledExceptionFilter(exception_handler);
    constexpr ULONG call_last = 0;
    AddVectoredExceptionHandler(call_last, vectored_exception_handler);

    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _set_invalid_parameter_handler(invalid_parameter_handler);
    _set_purecall_handler(purecall_handler);
    std::set_terminate(mupen64_terminate_handler);

    std::signal(SIGABRT, signal_handler);
#ifdef SIGABRT_COMPAT
    std::signal(SIGABRT_COMPAT, signal_handler);
#endif
    std::signal(SIGSEGV, signal_handler);
    std::signal(SIGILL, signal_handler);
    std::signal(SIGFPE, signal_handler);
}
