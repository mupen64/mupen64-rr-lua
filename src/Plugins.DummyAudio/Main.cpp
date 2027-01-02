/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common/VersionNameHelpers.hpp"
#include "Core/Plugin.hpp"
#include <Common/DummyPluginStub.hpp>

#define PLUGIN_NAME VERSION_NAME_HELPER_GEN_NAME("No Audio")

namespace BuiltinTAS::DummyAudio
{
DUMMY_PLUGIN_STUB_IMPL(M64RRSpec::PluginType::Audio)
}
