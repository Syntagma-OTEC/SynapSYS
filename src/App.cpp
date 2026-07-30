#include "App.h"
#include <QMessageBox>

App::App(int &argc, char **argv) : QApplication(argc, argv) {}

int App::run() {
    QFile file(":/style/assets/dark.qss");
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QString style = file.readAll();
        setStyleSheet(style);
    }

    setWindowIcon(QIcon(":/style/assets/icon.png"));

    QStringList translationDirs;
    translationDirs << QCoreApplication::applicationDirPath();
#ifdef APP_TRANSLATIONS_DIR
    // Baked in by CMake for installed Linux builds, where the .qm files
    // live under the FHS share dir rather than next to the binary in
    // /usr/bin. Harmless no-op on Windows/dev builds, where this expands
    // to the same directory as applicationDirPath().
    translationDirs << QStringLiteral(APP_TRANSLATIONS_DIR);
#endif

    const QStringList uiLangs = QLocale::system().uiLanguages();
    bool translatorLoaded = false;
    for (const QString &dir : std::as_const(translationDirs)) {
        for (const QString &locale : uiLangs) {
            const QString qmFile = dir + "/client_" + QLocale(locale).name() + ".qm";
            if (translator.load(qmFile)) {
                qApp->installTranslator(&translator);
                translatorLoaded = true;
                break;
            }
        }
        if (translatorLoaded) {
            break;
        }
    }

    MainWindow w;
    w.show();

    return exec();
}