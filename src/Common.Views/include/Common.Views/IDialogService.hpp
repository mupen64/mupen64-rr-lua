/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <Core/Types.hpp>

namespace ViewNotificationId
{
inline constexpr auto lua_notification = "lua_notification";
inline constexpr auto lua_statusbar_message = "lua_statusbar_message";
} // namespace ViewNotificationId

/**
 * \brief Provides dialog and notification-related functionality.
 */
namespace DialogService
{
inline constexpr auto movie_association_id = "VIEW_DLG_MOVIE_ASSOCIATION";

/**
 * \brief Prompts the user to select from a provided collection of choices.
 * \param id The dialog's unique identifier. Used for correlating a user's choice with a dialog.
 * \param choices The collection of choices.
 * \param str The dialog content.
 * \param title The dialog title.
 * \param hwnd The parent window. If nullptr, the main window will be used.
 * \param details The details section. If std::nullopt, no details section will be shown.
 * \return The index of the chosen choice. If the user has chosen to not use modals, this function will return the
 * index specified by the user's preferences in the view. If the user has chosen to not show the dialog again, this
 * function will return the last choice.
 */
size_t show_multiple_choice_dialog(std::string_view id, const std::vector<std::string> &choices, std::string_view str,
    std::optional<std::string_view> title = std::nullopt, Core::CoreMessageTone type = Core::CoreMessageTone::Warn,
    void *hwnd = nullptr, std::optional<std::string_view> details = std::nullopt);

/**
 * \brief Asks the user a Yes/No question.
 * \param id The dialog's unique identifier. Used for correlating a user's choice with a dialog.
 * \param str The dialog content.
 * \param title The dialog title.
 * \param warning Whether the tone of the message is perceived as a warning.
 * \param hwnd The parent window. If nullptr, the main window will be used.
 * \return Whether the user answered Yes. If the user has chosen to not use modals, this function will return the
 * value specified by the user's preferences in the view. If the user has chosen to not show the dialog again, this
 * function will return the last choice.
 */
bool show_ask_dialog(std::string_view id, std::string_view str, std::optional<std::string_view> title = std::nullopt,
    bool warning = false, void *hwnd = nullptr);

/**
 * \brief Shows the user a dialog with the specified content.
 * \param str The dialog content.
 * \param title The dialog title.
 * \param type The dialog tone.
 * \param hwnd The parent window. If nullptr, the main window will be used.
 */
void show_dialog(std::string_view str, std::optional<std::string_view> title = std::nullopt,
    Core::CoreMessageTone type = Core::CoreMessageTone::Warn, void *hwnd = nullptr);

/**
 * \brief Shows a non-modal notification to the user.
 * \param id The id for this kind of notification.
 * \param str The notification text.
 * \param title The notification title. If `std::nullopt`, no title will be shown.
 * \param type The notification tone.
 * \param subtitle Optional smaller text shown below the content.
 */
void show_notification(std::string_view id, std::string str, std::optional<std::string> title = std::nullopt,
    Core::CoreMessageTone type = Core::CoreMessageTone::Warn, std::optional<std::string> subtitle = std::nullopt);
} // namespace DialogService
