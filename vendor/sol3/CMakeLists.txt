#[=[
NOTE: this is a PATCHED version to enable support for Lua 5.5 since it hasn't
been merged upstream. I can't exactly revert the Lua version in vcpkg without
reverting a bunch of other libraries, so this is the best solution before it
gets properly merged.
]=]

cmake_minimum_required(VERSION 3.22.1 FATAL_ERROR)
project(sol3_single
    DESCRIPTION "Sol3 (sol2 v3.0) - a C++ <-> Lua API wrapper with advanced features and top notch performance"
    LANGUAGES CXX
)

add_library(sol3_single INTERFACE)
target_sources(sol3_single INTERFACE
    "include/sol/config.hpp"
    "include/sol/forward.hpp"
    "include/sol/sol.hpp"
)
target_include_directories(sol3_single INTERFACE "include")
