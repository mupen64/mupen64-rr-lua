/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Logging.hpp"
#include "QtIconImageProvider.hpp"
#include <Common/VersionNameHelpers.hpp>

#include <QApplication>
#include <QDirIterator>
#include <QQmlApplicationEngine>
#include <QSettings>
#include <QTranslator>
#include <QtQml/QQmlExtensionPlugin>

#include <QQuickStyle>
#include <qbytearrayview.h>
#include <qcoreapplication.h>
#include <qguiapplication.h>
#include <qhashfunctions.h>
#include <qlatin1stringview.h>
#include <qnamespace.h>
#include <qobject.h>
#include <qurl.h>
#include <stdexcept>

// Q_IMPORT_QML_PLUGIN(Mupen64ActionsPlugin)
// Q_IMPORT_QML_PLUGIN(Mupen64ComponentsPlugin)
// Q_IMPORT_QML_PLUGIN(Mupen64ConfigPlugin)
// Q_IMPORT_QML_PLUGIN(Mupen64CorePlugin)
// Q_IMPORT_QML_PLUGIN(Mupen64LuaPlugin)
// Q_IMPORT_QML_PLUGIN(Mupen64UtilsPlugin)
// Q_IMPORT_QML_PLUGIN(Mupen64ViewsPlugin)

namespace
{
using namespace Qt::Literals;
constexpr QLatin1StringView ORG_DOMAIN = "mupen64.com"_L1;
constexpr QLatin1StringView ORG_NAME = "Mupen64"_L1;
constexpr QLatin1StringView DESKTOP_FILE_NAME = "mupen64-rr-lua"_L1;
constexpr QLatin1StringView DISPLAY_NAME = "Mupen64"_L1;

} // namespace

int main(int argc, char *argv[])
{
    using namespace Qt::Literals;

    QApplication::setOrganizationDomain(ORG_DOMAIN);
    QApplication::setOrganizationName(ORG_NAME);
    QApplication::setApplicationName(DESKTOP_FILE_NAME);
    QApplication::setApplicationVersion(CURRENT_VERSION);
    QApplication::setApplicationDisplayName(DISPLAY_NAME);

    // Needs the names above for the log path; goes before QApplication to catch its messages.
    Logging::init();

    // Force QtQuick.Controls MenuBar to use the native menu bar.
    QApplication::setAttribute(Qt::AA_DontUseNativeMenuBar);

    // NOTE: QApplication is used here specifically to ensure KDE's desktop styles are loaded.
    // When a QGuiApplication is used, KDE switches to its fallback Breeze theme, which
    // is slightly bugged.
    // TODO: provide and package .desktop file for Linux.
    QApplication app(argc, argv);

    // Load fallback translations first
    auto *fallbackTranslator = new QTranslator(&app);
    if (!fallbackTranslator->load("mupen64-rr_en.qm", ":/i18n"))
        throw std::runtime_error("failed to load fallback translations");
    QApplication::installTranslator(fallbackTranslator);

    // Load potential localized translations after
    auto *translator = new QTranslator(&app);
    if (translator->load(QLocale(), "mupen64-rr", "_", ":/i18n"))
        QApplication::installTranslator(translator);
    else
        delete translator;

    // Force QSettings to use .ini on all platforms
    QSettings::setDefaultFormat(QSettings::IniFormat);

    // Setup engine
    QQmlApplicationEngine engine;

    // Close if object creation fails
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app,
        [](const QUrl &url) {
            qCCritical(Logging::lcView) << "Failed to create QML object:" << url;
            QCoreApplication::exit(-1);
        },
        Qt::QueuedConnection);

    // Use the Fusion style. It might be possible to support Qt theming later, but
    // it seems to be a bit of a... pain in the backside, to say the least.
    QQuickStyle::setStyle("Fusion");

    // provider for system icons
    engine.addImageProvider(u"icons"_s, new QtIconImageProvider);

    // load and run Views/MainWindow.qml
    engine.loadFromModule("Mupen64.Views", "MainWindow");

    return QGuiApplication::exec();
}
