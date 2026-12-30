/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInternal.hpp"
#include "LuaUtils.hpp"
#include "EmuContext.hpp"
#include <optional>
#include <stdexcept>
#include <string>

#include <QString>
#include <QVariant>

#include <sol/sol.hpp>

namespace LuaInternal
{

namespace
{

lua_Integer play(std::optional<std::string> path)
{
    if (!path) return static_cast<lua_Integer>(Core::CoreResult::VCR_BadFile);

    // as on Windows, the movie plays read-only and failures aren't reported
    onGui([path = QString::fromStdString(*path)] {
        auto *emu = EmuContext::instance();
        emu->setVcrReadonly(true);
        emu->vcrStartPlayback(path, QVariant(), QVariant(), false);
    });
    return static_cast<lua_Integer>(Core::CoreResult::Res_Ok);
}

lua_Integer stop()
{
    // vcr_stop_all always succeeds, so the result is known before the queued stop runs
    EmuContext::instance()->vcrStopAll();
    return static_cast<lua_Integer>(Core::CoreResult::Res_Ok);
}

std::string getFilename()
{
    auto *emu = EmuContext::instance();
    if (emu->vcrTask() == QmlCoreVCRTask::Idle) throw std::runtime_error("No movie is currently playing");

    const auto path = emu->vcrPath().u8string();
    return std::string(path.begin(), path.end());
}

bool getReadonly()
{
    return EmuContext::instance()->isVcrReadonly();
}

void setReadonly(bool readonly)
{
    onGui([readonly] { EmuContext::instance()->setVcrReadonly(readonly); });
}

} // namespace

void registerMovieAPIs(sol::state_view &lua)
{
    // clang-format off
    createNamedFunctionTable(lua, "movie", {
        reg<"play", play>,
        reg<"stop", stop>,
        reg<"get_filename", getFilename>,
        reg<"get_readonly", getReadonly>,
        reg<"set_readonly", setReadonly>,
    });
    // clang-format on
}

} // namespace LuaInternal
