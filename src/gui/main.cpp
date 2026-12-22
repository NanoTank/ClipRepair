// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "main_window.hpp"

#include <cliprepair/version.hpp>

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("NanoTank"));
    app.setApplicationName(QStringLiteral("ClipRepair"));
    app.setApplicationVersion(desktop::text(cliprepair::version()));
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("org.nanotank.ClipRepair"),
                                      QIcon(QStringLiteral(":/cliprepair/icon.png"))));
    QSettings settings;
    const auto language = settings.value("preferences/language", QStringLiteral("system")).toString();
    const bool german = language == QStringLiteral("de") ||
        (language == QStringLiteral("system") && QLocale::system().language() == QLocale::German);
    QTranslator program_translation, qt_translation;
    if (german) {
        QLocale::setDefault(QLocale(QLocale::German));
        if (qt_translation.load(QStringLiteral("qtbase_de"), QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
            app.installTranslator(&qt_translation);
        if (program_translation.load(QStringLiteral("cliprepair_de"),
                                     app.applicationDirPath() + QStringLiteral("/translations")))
            app.installTranslator(&program_translation);
    } else if (language == QStringLiteral("en")) {
        QLocale::setDefault(QLocale(QLocale::English));
    }

    QCommandLineParser parser;
    parser.setApplicationDescription(QCoreApplication::translate("Application", "Local video analysis and guarded repair."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("video"),
        QCoreApplication::translate("Application", "Optional local video to open."));
    parser.process(app);
    desktop::MainWindow window;
    window.show();
    if (parser.positionalArguments().size() == 1)
        window.openSource(parser.positionalArguments().constFirst());
    return app.exec();
}
