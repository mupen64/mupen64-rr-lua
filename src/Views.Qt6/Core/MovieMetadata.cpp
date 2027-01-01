/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "MovieMetadata.hpp"
#include "CoreTexts.hpp"

#include <QPointer>
#include <QThreadPool>
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <qabstractitemmodel.h>
#include <qanystringview.h>
#include <qhash.h>
#include <qlatin1stringview.h>
#include <qlist.h>
#include <qnamespace.h>
#include <qobject.h>
#include <qobjectdefs.h>
#include <qscopeguard.h>
#include <qstringview.h>
#include <qttranslation.h>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "Core/API.hpp"
#include "Core/Types.hpp"
#include "EmuContext.hpp"

static QString formatDuration(size_t seconds)
{
    using namespace Qt::Literals;
    size_t minutes = seconds / 60;
    size_t secondsPart = seconds % 60;

    size_t hours = minutes / 60;
    size_t minutesPart = minutes % 60;

    return u"%1:%2:%3"_s.arg(hours, 2, 10, '0').arg(minutesPart, 2, 10, '0').arg(secondsPart, 2, 10, '0');
}

template <class T> static void appendBlock(QList<T> &list, std::initializer_list<T> items)
{
    list.reserve(list.size() + items.size());
    for (const auto &item : items) list.append(item);
}

template <class F>
static QString formatExtendedData(const Core::CoreVCRMovieHeader &header, uint8_t version, F callback)
    requires std::is_convertible_v<std::invoke_result_t<F>, QString>
{
    using namespace Qt::Literals;

    if (header.extended_version < version) return u"Unknown"_s;
    return callback();
}

static size_t countButtonPresses(std::span<Core::CoreButtons> data, int bit)
{
    size_t count = 0;
    const uint32_t mask = (1 << bit);

    // writing the loop this way makes it easier for the compiler to autovectorize.
    for (size_t i = 0; i < data.size(); i++)
    {
        bool prevOff = (i == 0) || !(data[i - 1].value & mask);
        bool currOn = !!(data[i].value & mask);
        count += size_t(prevOff & currOn);
    }
    return count;
}

static size_t countEmptyFrames(std::span<Core::CoreButtons> data)
{
    size_t count = 0;
    for (size_t i = 0; i < data.size(); i++)
    {
        bool empty = data[i].value == 0;
        count += size_t(empty);
    }
    return count;
}
static size_t countJoystickFrames(std::span<Core::CoreButtons> data)
{
    size_t count = 0;
    for (size_t i = 0; i < data.size(); i++)
    {
        bool usesJoystick = (data[i].x != 0) || (data[i].y != 0);
        count += size_t(usesJoystick);
    }
    return count;
}
static size_t countInputChanges(std::span<Core::CoreButtons> data)
{
    size_t count = 0;
    for (size_t i = 0; i < data.size(); i++)
    {
        Core::CoreButtons lastFrame = (i == 0) ? Core::CoreButtons{.value = 0} : data[i - 1];
        count += size_t(data[i] != lastFrame);
    }
    return count;
}

MovieMetadata::MovieMetadata(QObject *parent) : QAbstractTableModel(parent), m_loading(false)
{
}

int MovieMetadata::rowCount(const QModelIndex &) const
{
    // this shouldn't be an issue
    return (int)m_extraData.size();
}
int MovieMetadata::columnCount(const QModelIndex &) const
{
    return 2;
}
QVariant MovieMetadata::data(const QModelIndex &index, int role) const
{
    if (role != Qt::DisplayRole) return {};

    const auto &row = m_extraData[index.row()];

    switch (index.column())
    {
    case 0:
        return row.first;
    case 1:
        return row.second;
    default:
        return {};
    }
}
QVariant MovieMetadata::headerData(int section, Qt::Orientation orientation, int role) const
{
    using namespace Qt::Literals;

    if (orientation == Qt::Vertical || role != Qt::DisplayRole) return {};
    switch (section)
    {
    case 0:
        //% "Name"
        return qtTrId("dialogs.movie.table-headers.name");
    case 1:
        //% "Value"
        return qtTrId("dialogs.movie.table-headers.value");
    default:
        return {};
    }
}

Qt::ItemFlags MovieMetadata::flags(const QModelIndex &index) const
{
    if (!index.isValid()) return Qt::NoItemFlags;
    return Qt::ItemIsEnabled;
}
QHash<int, QByteArray> MovieMetadata::roleNames() const
{
    static const QHash<int, QByteArray> s_instance{
        // text to display (QString)
        {Qt::DisplayRole, "display"},
    };
    return s_instance;
}

MovieMetadata::ExtraDataList MovieMetadata::extractExtraData(
    const Core::CoreVCRMovieHeader &header, std::span<Core::CoreButtons> inputs)
{
    using namespace Qt::Literals;
    ExtraDataList metadata;
    appendBlock(metadata,
        {
            // basic info
            {
                "ROM",
                u"%1 (%2, %3)"_s.arg((char *)header.rom_name)
                    .arg(countryName(header.rom_country))
                    .arg(header.rom_crc1, 8, 16, '0'),
            },
            {
                "Length",
                u"%1 (%2 input)"_s.arg(header.length_vis).arg(header.length_samples),
            },
            {
                "Duration",
                formatDuration(static_cast<size_t>((double)header.length_samples / (double)header.vis_per_second)),
            },
            {
                "Rerecords",
                QString::number(
                    static_cast<uint64_t>(header.extended_data.rerecord_count) << 32 | header.rerecord_count),
            },
            {
                "Video Plugin",
                QString::fromUtf8(header.video_plugin_name),
            },
            {
                "Input Plugin",
                QString::fromUtf8(header.input_plugin_name),
            },
            {
                "Sound Plugin",
                QString::fromUtf8(header.audio_plugin_name),
            },
            {
                "RSP Plugin",
                QString::fromUtf8(header.rsp_plugin_name),
            },
        });

    // Controller info
    for (int i = 0; i < 4; i++)
    {
        QString desc =
            header.controller_flags & Core::controller_present_mask(i) ? "Present%1%2"_L1 : "Disconnected%1%2"_L1;
        desc = desc.arg(header.controller_flags & Core::controller_mempak_mask(i) ? "with mempak" : "",
            header.controller_flags & Core::controller_mempak_mask(i) ? "with rumble" : "");
        metadata.emplace_back(u"Controller %1"_s.arg(i + 1), std::move(desc));
    }

    // Lag frames, assuming 30 Hz input polling.
    // This is somewhat SM64-specific and generally isn't applicable to other games.
    const auto lagFrames = std::max((int64_t)0, (int64_t)header.length_vis - (2 * (int64_t)header.length_samples));

    QString accuracyMode = u"Unknown"_s;
    if (header.extended_version == 0)
        accuracyMode = u"Legacy"_s;
    else if (header.extended_version < 5)
        accuracyMode = u"Historical"_s;
    else if (header.extended_version == 5)
        accuracyMode = header.extended_flags.modern ? u"Modern"_s : u"Legacy"_s;

    appendBlock(metadata,
        {
            // extended data
            {
                "WiiVC",
                formatExtendedData(header, 1, [&] { return header.extended_flags.wii_vc ? "Enabled" : "Disabled"; }),
            },
            {"Accuracy Mode", accuracyMode},
            {
                "CPU counter factor",
                formatExtendedData(header, 4, [&] { return QString::number(header.extended_data.cpu_cf); }),
            },
            {
                "RCP lag factor",
                formatExtendedData(header, 4, [&] { return QString::number(header.extended_data.rcp_lag_factor); }),
            },
            {
                "Authorship",
                formatExtendedData(
                    header, 1, [&] { return QString::fromLatin1((char *)header.extended_data.authorship_tag, 4); }),
            },
            // button press counts
            {"A Presses", QString::number(countButtonPresses(inputs, 7))},
            {"B Presses", QString::number(countButtonPresses(inputs, 6))},
            {"Z Presses", QString::number(countButtonPresses(inputs, 5))},
            {"S Presses", QString::number(countButtonPresses(inputs, 4))},
            {"R Presses", QString::number(countButtonPresses(inputs, 12))},
            {"C^ Presses", QString::number(countButtonPresses(inputs, 11))},
            {"Cv Presses", QString::number(countButtonPresses(inputs, 10))},
            {"C< Presses", QString::number(countButtonPresses(inputs, 9))},
            {"C> Presses", QString::number(countButtonPresses(inputs, 8))},
            // misc input stats
            {"Lag Frames (approximation)", QString::number(lagFrames)},
            {"Empty Frames", QString::number(countEmptyFrames(inputs))},
            {"Joystick Frames", QString::number(countJoystickFrames(inputs))},
            {"Input Changes", QString::number(countInputChanges(inputs))},
        });

    return metadata;
}

void MovieMetadata::loadMovie(const QString &path)
{
    if (m_loading) return;
    setLoading(true);
    // perform loading on a separate thread
    QThreadPool::globalInstance()->start(
        [self = QPointer<MovieMetadata>(this), path = std::filesystem::path((std::u16string_view)path)] {
            auto scope = qScopeGuard([self] { QMetaObject::invokeMethod(self, &MovieMetadata::setLoading, false); });

            auto *coreCtx = EmuContext::rawContext();
            assert(coreCtx != nullptr);

            Core::CoreVCRMovieHeader header = {};
            if (coreCtx->vcr_parse_header(path, &header) != Core::CoreResult::Res_Ok) return;
            std::vector<Core::CoreButtons> inputs = {};
            if (coreCtx->vcr_read_movie_inputs(path, inputs) != Core::CoreResult::Res_Ok) return;

            auto author = QString::fromUtf8(header.author);
            auto description = QString::fromUtf8(header.description);
            auto startFlags = (int)header.start_flags;
            auto extraData = MovieMetadata::extractExtraData(header, inputs);

            QMetaObject::invokeMethod(self, &MovieMetadata::updateValues, author, description, startFlags, extraData);
        });
}

void MovieMetadata::updateValues(
    QAnyStringView author, QAnyStringView description, int startFlags, const ExtraDataList &extraData)
{
    beginResetModel();
    m_extraData = extraData;
    endResetModel();

    auto authorStr = author.toString();
    auto descriptionStr = description.toString();

    if (authorStr != m_author)
    {
        m_author = std::move(authorStr);
        authorChanged();
    }
    if (descriptionStr != m_description)
    {
        m_description = std::move(descriptionStr);
        descriptionChanged();
    }
    if (startFlags != m_startFlags)
    {
        m_startFlags = startFlags;
        startFlagsChanged();
    }

    valuesUpdated();
}
