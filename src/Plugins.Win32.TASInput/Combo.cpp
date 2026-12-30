/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.hpp"
#include "Core/Types.hpp"
#include <Combo.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <variant>
#include <vector>

bool Combo::uses_joystick() const
{
    return std::any_of(
        samples.begin(), samples.end(), [](const Core::CoreButtons sample) { return sample.x != 0 || sample.y != 0; });
}

std::vector<uint8_t> Combo::serialize() const
{
    // 1. Write the name of the combo as a null-terminated string.
    std::vector<uint8_t> buffer{};
    for (const auto &c : this->name)
    {
        buffer.emplace_back(c);
    }
    buffer.emplace_back(0);

    // 2. Write the size of the samples vector.
    uint32_t samples_size = this->samples.size();
    buffer.insert(buffer.end(), reinterpret_cast<uint8_t *>(&samples_size),
        reinterpret_cast<uint8_t *>(&samples_size) + sizeof(samples_size));

    // 3. Write the samples vector.
    const auto input_begin_offset = buffer.size();
    buffer.resize(buffer.size() + sizeof(this->samples[0]) * this->samples.size());
    std::memcpy(
        buffer.data() + input_begin_offset, this->samples.data(), sizeof(this->samples[0]) * this->samples.size());

    return buffer;
}

std::variant<Combo, std::string> Combo::deserialize(const std::span<uint8_t> &data)
{
    Combo result{};

    size_t offset = 0;

    // 1. Read the name, stopping if we're about to overflow
    while (offset < data.size() && data[offset] != 0)
    {
        result.name += static_cast<char>(data[offset]);
        ++offset;
    }

    // Check for null-terminator
    if (offset >= data.size() || data[offset] != 0)
    {
        return "Malformed name.";
    }
    ++offset;

    // 2. Read the size of the samples vector (uint32_t)
    if (offset + sizeof(uint32_t) > data.size())
    {
        return "Malformed sample size.";
    }

    uint32_t samples_size = 0;
    std::memcpy(&samples_size, data.data() + offset, sizeof(uint32_t));
    offset += sizeof(uint32_t);

    // 3. Read the samples data
    size_t samples_byte_size = samples_size * sizeof(Core::CoreButtons);
    if (offset + samples_byte_size > data.size())
    {
        return "Malformed samples.";
    }

    result.samples.resize(samples_size);
    std::memcpy(result.samples.data(), data.data() + offset, samples_byte_size);

    return result;
}

std::vector<uint8_t> Combo::serialize_combos(const std::vector<Combo> &combos)
{
    std::vector<uint8_t> buffer{};
    for (const auto &combo : combos)
    {
        const auto serialized = combo.serialize();
        buffer.insert(buffer.end(), serialized.begin(), serialized.end());
    }
    return buffer;
}

std::vector<Combo> Combo::deserialize_combos(const std::span<uint8_t> &data)
{
    std::vector<Combo> combos{};

    size_t offset = 0;
    while (offset < data.size())
    {
        auto result = deserialize(data.subspan(offset));
        if (std::holds_alternative<std::string>(result))
        {
            return {};
        }

        combos.emplace_back(std::get<Combo>(result));
        offset += combos.back().serialize().size();
    }

    return combos;
}
