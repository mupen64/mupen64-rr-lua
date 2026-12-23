/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/IDialogService.hpp>
#include <components/UpdateChecker.hpp>
#include <filesystem>
#include <format>
#include <string>
#include <windows.h>
#include "Main.hpp"

namespace UpdateChecker
{
static bool start_installer()
{
#ifdef NIGHTLY
    constexpr auto channel = L"nightly";
#else
    constexpr auto channel = L"stable";
#endif
#ifdef _WIN64
    constexpr auto architecture = L"x64";
#else
    constexpr auto architecture = L"x86";
#endif

    std::wstring exe_path(32768, L'\0');
    const auto exe_size = GetModuleFileNameW(nullptr, exe_path.data(), static_cast<DWORD>(exe_path.size()));
    if (exe_size == 0 || exe_size >= exe_path.size()) return false;
    exe_path.resize(exe_size);
    const auto directory = std::filesystem::path(exe_path).parent_path();

    std::wstring system_directory(MAX_PATH, L'\0');
    const auto system_size = GetSystemDirectoryW(system_directory.data(), static_cast<UINT>(system_directory.size()));
    if (system_size == 0 || system_size >= system_directory.size()) return false;
    system_directory.resize(system_size);
    const auto powershell = std::filesystem::path(system_directory) / L"WindowsPowerShell/v1.0/powershell.exe";

    auto command = std::format(
        LR"("powershell.exe" -NoLogo -NoProfile -NoExit -Command "& ([scriptblock]::Create((Get-Content -Raw -LiteralPath './install.ps1' -ErrorAction Stop))) -Channel {}-windows-{} -MupenProcessId {}")",
        channel, architecture, GetCurrentProcessId());

    STARTUPINFOW startup_info{};
    startup_info.cb = sizeof(startup_info);
    PROCESS_INFORMATION process_info{};
    if (!CreateProcessW(powershell.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr,
            directory.c_str(), &startup_info, &process_info))
    {
        return false;
    }

    CloseHandle(process_info.hThread);
    CloseHandle(process_info.hProcess);
    return true;
}

void launch_installer()
{
    if (!start_installer())
    {
        DialogService::show_notification(ViewNotificationId::update_check_failed,
            "Could not start Windows PowerShell for the Mupen64 installer.", "Update Error", CoreMessageTone::Error);
    }
}
} // namespace UpdateChecker
