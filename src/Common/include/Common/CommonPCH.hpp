/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

// NOTE: GCC repeats the template instantiations of every header here in each source file, even if it's unused there.
// Only add headers that are used almost everywhere. Leave out our own headers, as changing them would rebuild
// everything.

#pragma warning(push, 0)
#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <bit>
#include <concepts>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cassert>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <csetjmp>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <initializer_list>
#include <locale>
#include <limits>
#include <map>
#include <unordered_map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <numeric>
#include <optional>
#include <queue>
#include <ranges>
#include <span>
#include <stack>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>
#include <latch>
#include <expected>
#include <print>
#include <set>
#include <unordered_set>
#ifndef _WIN32
// Implementation of C11 Annex K for Linux
#include <safe_str_lib.h>
#endif

#include <SDL3/SDL.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_video.h>
#include <SDL3/SDL_audio.h>

#pragma warning(pop)
