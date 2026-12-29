/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Pif.hpp"
#include "Core/Types.hpp"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <format>
#include <thread>

#include <Core.hpp>
#include <Memory/Memory.hpp>
#include <Memory/Pif.hpp>
#include <Memory/PifLut.hpp>
#include <Memory/Savestates.hpp>
#include <Cheats.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Timers.hpp>
#include <R4300/VCR.hpp>
#include <Memory/ParityChecker.hpp>

namespace Core::Pif
{
#ifdef DEBUG_PIF
void print_pif()
{
    int32_t i;
    for (i = 0; i < (64 / 8); i++)
        g_params->log_info("{:#06x} {:#06x} {:#06x} {:#06x} | {:#06x} {:#06x} {:#06x} {:#06x}",
            R4300::g_state.PIF_RAMb[i * 8 + 0], R4300::g_state.PIF_RAMb[i * 8 + 1], R4300::g_state.PIF_RAMb[i * 8 + 2],
            R4300::g_state.PIF_RAMb[i * 8 + 3], R4300::g_state.PIF_RAMb[i * 8 + 4], R4300::g_state.PIF_RAMb[i * 8 + 5],
            R4300::g_state.PIF_RAMb[i * 8 + 6], R4300::g_state.PIF_RAMb[i * 8 + 7]);
    // getchar();
}
#endif

// 16kb eeprom flag
constexpr bool extended_eeprom = false;

/**
 * @brief Checks whether a Joybus packet fits within RAM.
 */
static bool pif_packet_fits(const int32_t offset, const size_t minimum_length)
{
    if (offset < 0 || offset + 2 > 0x40) return false;

    // PIF packet structure: TX RX [TX bytes to send] [RX bytes to receive]
    const size_t length = (size_t)R4300::g_state.PIF_RAMb[offset] + (R4300::g_state.PIF_RAMb[offset + 1] & 0x3F) + 2;
    return length >= minimum_length && length <= 0x40 - (size_t)offset;
}

void EepromCommand(uint8_t *Command)
{
    switch (Command[2])
    {
    case 0: // check
        if (Command[1] != 3)
        {
            Command[1] |= 0x40;
            if ((Command[1] & 3) > 0) Command[3] = 0;
            if ((Command[1] & 3) > 1) Command[4] = extended_eeprom ? 0xc0 : 0x80;
            if ((Command[1] & 3) > 2) Command[5] = 0;
        }
        else
        {
            Command[3] = 0;
            Command[4] = extended_eeprom ? 0xc0 : 0x80;
            Command[5] = 0;
        }
        break;
    case 4: // read
    {
        fseek(R4300::g_state.eeprom_file, 0, SEEK_SET);
        fread(R4300::g_state.eeprom, 1, 0x800, R4300::g_state.eeprom_file);
        memcpy(&Command[4], R4300::g_state.eeprom + Command[3] * 8, 8);
    }
    break;
    case 5: // write
    {
        fseek(R4300::g_state.eeprom_file, 0, SEEK_SET);
        fread(R4300::g_state.eeprom, 1, 0x800, R4300::g_state.eeprom_file);
        memcpy(R4300::g_state.eeprom + Command[3] * 8, &Command[4], 8);

        fseek(R4300::g_state.eeprom_file, 0, SEEK_SET);
        fwrite(R4300::g_state.eeprom, 1, 0x800, R4300::g_state.eeprom_file);
    }
    break;
    default:
        g_params->log_warn(std::format("unknown command in EepromCommand : {:#06x}", Command[2]));
    }
}

void format_mempacks()
{
    unsigned char init[] = {0x81, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e,
        0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0xff,
        0xff, 0xff, 0xff, 0x05, 0x1a, 0x5f, 0x13, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01, 0xff, 0x66, 0x25, 0x99, 0xcd, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0x05, 0x1a, 0x5f, 0x13, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01,
        0xff, 0x66, 0x25, 0x99, 0xcd, 0xff, 0xff, 0xff, 0xff, 0x05, 0x1a, 0x5f, 0x13, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01, 0xff, 0x66, 0x25, 0x99,
        0xcd, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff,
        0xff, 0x05, 0x1a, 0x5f, 0x13, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0x01, 0xff, 0x66, 0x25, 0x99, 0xcd, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x71, 0x00, 0x03, 0x00, 0x03, 0x00, 0x03, 0x00, 0x03, 0x00,
        0x03, 0x00, 0x03, 0x00, 0x03};
    int32_t i, j;
    for (i = 0; i < 4; i++)
    {
        for (j = 0; j < 0x8000; j += 2)
        {
            R4300::g_state.mempack[i][j] = 0;
            R4300::g_state.mempack[i][j + 1] = 0x03;
        }
        memcpy(R4300::g_state.mempack[i], init, 272);
    }
}

unsigned char mempack_crc(unsigned char *data)
{
    int32_t i;
    unsigned char CRC = 0;
    for (i = 0; i <= 0x20; i++)
    {
        int32_t mask;
        for (mask = 0x80; mask >= 1; mask >>= 1)
        {
            int32_t xor_tap = (CRC & 0x80) ? 0x85 : 0x00;
            CRC <<= 1;
            if (i != 0x20 && (data[i] & mask)) CRC |= 1;
            CRC ^= xor_tap;
        }
    }
    return CRC;
}

void internal_ReadController(int32_t Control, uint8_t *Command)
{
    switch (Command[2])
    {
    case 1:
        if (g_params->controls[Control].present)
        {
            Cheats::execute();

            R4300::g_state.lag_count = 0;
            CoreButtons input = {0};
            VCR::on_controller_poll(Control, &input);
            ParityChecker::on_sample(VCR::g_state.current_sample);
            memcpy(Command + 3, &input.value, sizeof(input.value));
        }
        break;
    case 2: // read controller pack
    case 3: // write controller pack
        if (g_params->controls[Control].present)
        {
            if (g_params->controls[Control].plugin == CoreControllerExtension::Raw &&
                g_params->input_controller_command)
                g_params->input_read_controller(Control, Command);
        }
        break;
    }
}

void internal_ControllerCommand(int32_t Control, uint8_t *Command)
{
    switch (Command[2])
    {
    case 0x00: // check
    case 0xFF:
        if ((Command[1] & 0x80)) break;
        if (g_params->controls[Control].present)
        {
            Command[3] = 0x05;
            Command[4] = 0x00;
            switch (g_params->controls[Control].plugin)
            {
            case CoreControllerExtension::Mempak:
                Command[5] = 1;
                break;
            case CoreControllerExtension::Raw:
                Command[5] = 1;
                break;
            default:
                Command[5] = 0;
                break;
            }
        }
        else
            Command[1] |= 0x80;
        break;
    case 0x01: // controller state
        if (!g_params->controls[Control].present) Command[1] |= 0x80;
        break;
    case 0x02: // read controller pack
        if (g_params->controls[Control].present)
        {
            switch (g_params->controls[Control].plugin)
            {
            case CoreControllerExtension::Mempak: {
                int32_t address = (Command[3] << 8) | Command[4];
                if (address == 0x8001)
                {
                    memset(&Command[5], 0, 0x20);
                    Command[0x25] = mempack_crc(&Command[5]);
                }
                else
                {
                    address &= 0xFFE0;
                    if (address <= 0x7FE0)
                    {
                        fseek(R4300::g_state.mpak_file, 0, SEEK_SET);
                        fread(R4300::g_state.mempack[0], 1, 0x8000, R4300::g_state.mpak_file);
                        fread(R4300::g_state.mempack[1], 1, 0x8000, R4300::g_state.mpak_file);
                        fread(R4300::g_state.mempack[2], 1, 0x8000, R4300::g_state.mpak_file);
                        fread(R4300::g_state.mempack[3], 1, 0x8000, R4300::g_state.mpak_file);

                        memcpy(&Command[5], &R4300::g_state.mempack[Control][address], 0x20);
                    }
                    else
                    {
                        memset(&Command[5], 0, 0x20);
                    }
                    Command[0x25] = mempack_crc(&Command[5]);
                }
            }
            break;
            case CoreControllerExtension::Raw:
                if (g_params->input_controller_command) g_params->input_controller_command(Control, Command);
                break;
            default:
                memset(&Command[5], 0, 0x20);
                Command[0x25] = 0;
            }
        }
        else
            Command[1] |= 0x80;
        break;
    case 0x03: // write controller pack
        if (g_params->controls[Control].present)
        {
            switch (g_params->controls[Control].plugin)
            {
            case CoreControllerExtension::Mempak: {
                int32_t address = (Command[3] << 8) | Command[4];
                if (address == 0x8001)
                    Command[0x25] = mempack_crc(&Command[5]);
                else
                {
                    address &= 0xFFE0;
                    if (address <= 0x7FE0)
                    {
                        fseek(R4300::g_state.mpak_file, 0, SEEK_SET);
                        fread(R4300::g_state.mempack[0], 1, 0x8000, R4300::g_state.mpak_file);
                        fread(R4300::g_state.mempack[1], 1, 0x8000, R4300::g_state.mpak_file);
                        fread(R4300::g_state.mempack[2], 1, 0x8000, R4300::g_state.mpak_file);
                        fread(R4300::g_state.mempack[3], 1, 0x8000, R4300::g_state.mpak_file);

                        memcpy(&R4300::g_state.mempack[Control][address], &Command[5], 0x20);

                        fseek(R4300::g_state.mpak_file, 0, SEEK_SET);
                        fwrite(R4300::g_state.mempack[0], 1, 0x8000, R4300::g_state.mpak_file);
                        fwrite(R4300::g_state.mempack[1], 1, 0x8000, R4300::g_state.mpak_file);
                        fwrite(R4300::g_state.mempack[2], 1, 0x8000, R4300::g_state.mpak_file);
                        fwrite(R4300::g_state.mempack[3], 1, 0x8000, R4300::g_state.mpak_file);
                    }
                    Command[0x25] = mempack_crc(&Command[5]);
                }
            }
            break;
            case CoreControllerExtension::Raw:
                if (g_params->input_controller_command) g_params->input_controller_command(Control, Command);
                break;
            default:
                Command[0x25] = mempack_crc(&Command[5]);
            }
        }
        else
            Command[1] |= 0x80;
        break;
    }
}

void update_write()
{
    int32_t i = 0, channel = 0;
    /*#ifdef DEBUG_PIF
        if (input_delay) {
            g_params->log_info("------------- write -------------");
        }
        else {
            g_params->log_info("---------- before write ---------");
        }
        print_pif();
        g_params->log_info("---------------------------------");
    #endif*/
    if (R4300::g_state.PIF_RAMb[0x3F] > 1)
    {
        // handle PIF commands with bits set past (1 << 0)
        switch (R4300::g_state.PIF_RAMb[0x3F])
        {
        case 0x02:
            for (i = 0; i < sizeof(lookup_table) / 32; i++)
            {
                if (!memcmp(R4300::g_state.PIF_RAMb + 64 - 2 * 8, lookup_table[i][0], 16))
                {
                    memcpy(R4300::g_state.PIF_RAMb + 64 - 2 * 8, lookup_table[i][1], 16);
                    return;
                }
            }
            g_params->log_info("unknown pif2 code:");
            for (i = (64 - 2 * 8) / 8; i < (64 / 8); i++)
            {
                g_params->log_info(std::format("{:#06x} {:#06x} {:#06x} {:#06x} | {:#06x} {:#06x} {:#06x} {:#06x}",
                    R4300::g_state.PIF_RAMb[i * 8 + 0], R4300::g_state.PIF_RAMb[i * 8 + 1],
                    R4300::g_state.PIF_RAMb[i * 8 + 2], R4300::g_state.PIF_RAMb[i * 8 + 3],
                    R4300::g_state.PIF_RAMb[i * 8 + 4], R4300::g_state.PIF_RAMb[i * 8 + 5],
                    R4300::g_state.PIF_RAMb[i * 8 + 6], R4300::g_state.PIF_RAMb[i * 8 + 7]));
            }
            break;
        case 0x08:
            R4300::g_state.PIF_RAMb[0x3F] = 0;
            break;
        default:
            g_params->log_info(std::format("error in update_pif_write : {:#06x}", R4300::g_state.PIF_RAMb[0x3F]));
        }
        return;
    }
    // parse joybus command list
    while (i < 0x40)
    {
        switch (R4300::g_state.PIF_RAMb[i])
        {
        case 0x00:
            // skip this channel
            channel++;
            if (channel > 6) i = 0x40;
            break;
        case 0xFF:
            // NOP
            break;
        default:
            if (!(R4300::g_state.PIF_RAMb[i] & 0xC0))
            {
                if (!pif_packet_fits(i, 3))
                {
                    // https://github.com/GenericHeroGuy/pif-sm5-rom/blob/69dfe40baeb806271e55a3bb69733ce08b1390c3/cmodel.c#L825-L830
                    // if the packet would exceed PIF RAM bounds, fail silently
                    i = 0x40;
                    break;
                }

                if (channel < 4)
                {
                    // send joybus command to controller
                    const uint8_t command = R4300::g_state.PIF_RAMb[i + 2];
                    const size_t minimum_length = command == 2 || command == 3
                                                      ? 0x26
                                                      : (command == 1 ? 7 : (command == 0 || command == 0xFF ? 6 : 3));
                    if (!pif_packet_fits(i, minimum_length))
                    {
                        assert(false && "PIF controller write packet is shorter than its command requires");
                        i = 0x40;
                        break;
                    }

                    if (g_params->controls[channel].present && g_params->controls[channel].raw)
                        g_params->input_controller_command(channel, &R4300::g_state.PIF_RAMb[i]);
                    else
                        internal_ControllerCommand(channel, &R4300::g_state.PIF_RAMb[i]);
                }
                else if (channel == 4)
                {
                    // send joybus command to cartridge peripherals
                    const uint8_t command = R4300::g_state.PIF_RAMb[i + 2];
                    if (!pif_packet_fits(i, command == 4 || command == 5 ? 12 : (command == 0 ? 6 : 3)))
                    {
                        assert(false && "PIF EEPROM write packet is shorter than its command requires");
                        i = 0x40;
                        break;
                    }
                    EepromCommand(&R4300::g_state.PIF_RAMb[i]);
                }
                else
                    g_params->log_info("channel > 4 in update_pif_write");
                i += R4300::g_state.PIF_RAMb[i] + (R4300::g_state.PIF_RAMb[(i + 1)] & 0x3F) + 1;
                channel++;
            }
            else
                i = 0x40;
        }
        i++;
    }
    // PIF_RAMb[0x3F] = 0;
    g_params->input_controller_command(-1, NULL);
    /*#ifdef DEBUG_PIF
        if (!one_frame_delay) {
            g_params->log_info("---------- after write ----------");
        }
        print_pif();
        if (!one_frame_delay) {
            g_params->log_info("---------------------------------");
        }
    #endif*/
}

void update_read()
{
    // g_core->log_info("pif entry");
    int32_t i = 0, channel = 0;
    bool once = R4300::g_state.emu_paused || (R4300::g_state.frame_advance_outstanding > 0) ||
                R4300::g_state.wait_counter; // used to pause only once during controller routine
    bool stAllowed = true; // used to disallow .st being loaded after any controller has already been read
#ifdef DEBUG_PIF
    g_params->log_info("---------- before read ----------");
    print_pif();
    g_params->log_info("---------------------------------");
#endif
    while (i < 0x40)
    {
        switch (R4300::g_state.PIF_RAMb[i])
        {
        case 0x00:
            channel++;
            if (channel > 6) i = 0x40;
            break;
        case 0xFE:
            i = 0x40;
            break;
        case 0xFF:
            break;
        case 0xB4:
        case 0x56:
        case 0xB8:
            break;
        default:
            // 01 04 01 is read controller 4 bytes
            if (!(R4300::g_state.PIF_RAMb[i] & 0xC0)) // mask error bits (isn't this wrong? error bits are on i+1???)
            {
                if (!pif_packet_fits(i, 3))
                {
                    assert(false && "PIF read packet exceeds PIF RAM");
                    i = 0x40;
                    break;
                }

                if (channel < 4)
                {
                    const uint8_t command = R4300::g_state.PIF_RAMb[i + 2];
                    const size_t minimum_length = command == 2 || command == 3
                                                      ? 0x26
                                                      : (command == 1 ? 7 : (command == 0 || command == 0xFF ? 6 : 3));
                    if (!pif_packet_fits(i, minimum_length))
                    {
                        assert(false && "PIF controller read packet is shorter than its command requires");
                        i = 0x40;
                        break;
                    }

                    // frame advance - pause before every 'frame of input',
                    // which is manually resumed to enter 1 input and emulate until being
                    // paused here again before the next input
                    if (once && channel <= R4300::g_state.previous_controller_channel &&
                        (&R4300::g_state.PIF_RAMb[i])[2] == 1)
                    {
                        once = false;

                        if (R4300::g_state.wait_counter == 0)
                        {
                            if (R4300::g_state.frame_advance_outstanding == 1)
                            {
                                --R4300::g_state.frame_advance_outstanding;
                                R4300::update_effective_speed_mode();
                                g_params->callbacks.frame_advance_completed();
                                g_ctx.vr_pause_emu();
                            }
                            else if (R4300::g_state.frame_advance_outstanding > 1)
                            {
                                --R4300::g_state.frame_advance_outstanding;
                                R4300::update_effective_speed_mode();
                            }
                        }

                        while (R4300::g_state.wait_counter && !R4300::g_state.stop)
                        {
                            std::this_thread::sleep_for(std::chrono::milliseconds(1));
                            if (stAllowed)
                            {
                                Savestates::do_work();
                            }
                        }

                        const bool was_paused = R4300::g_state.emu_paused;
                        while (R4300::g_state.emu_paused && !R4300::g_state.stop)
                        {
                            std::this_thread::sleep_for(std::chrono::milliseconds(10));

                            g_params->callbacks.interval();

                            if (stAllowed)
                            {
                                Savestates::do_work();
                            }
                        }

                        if (was_paused && R4300::g_state.frame_advance_outstanding == 0) Timers::on_resumed();
                    }
                    if (stAllowed)
                    {
                        Savestates::do_work();
                    }
                    if (R4300::g_state.savestate_resume.legacy_input_pending)
                    {
                        // if old savestate, don't fetch controller (matches old behaviour), makes delay fix not work
                        // for that st but syncs all m64s
                        g_params->log_info("old st detected");
                        R4300::g_state.savestate_resume.legacy_input_pending = false;
                        return;
                    }
                    stAllowed = false;
                    R4300::g_state.previous_controller_channel = channel;

                    // we handle raw data-mode controllers here:
                    // this is incompatible with VCR!
                    if (g_params->controls[channel].present && g_params->controls[channel].raw &&
                        g_ctx.vcr_get_task() == CoreVCRTask::Idle)
                    {
                        g_params->input_read_controller(channel, &R4300::g_state.PIF_RAMb[i]);
                        CoreButtons input;
                        memcpy(&input, &R4300::g_state.PIF_RAMb[i + 3], sizeof(input));
                        g_params->callbacks.input(&input, channel);
                        memcpy(&R4300::g_state.PIF_RAMb[i + 3], &input, sizeof(input));
                    }
                    else
                        internal_ReadController(channel, &R4300::g_state.PIF_RAMb[i]);
                }
                i += R4300::g_state.PIF_RAMb[i] + (R4300::g_state.PIF_RAMb[(i + 1)] & 0x3F) + 1;
                channel++;
            }
            else
                i = 0x40;
        }
        i++;
    }
    g_params->input_read_controller(-1, NULL);

#ifdef DEBUG_PIF
    g_params->log_info("---------- after read -----------");
    print_pif();
    g_params->log_info("---------------------------------");
#endif
    // g_core->log_info("pif exit");
}
} // namespace Core::Pif
