#include "App.h"
#include <QMessageBox>

App::App(int &argc, char **argv) : QApplication(argc, argv) {}

int App::run() {
    QFile file(":/style/assets/nervdark.qss");
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QString style = file.readAll();
        setStyleSheet(style);
    }

    setWindowIcon(QIcon(":/style/assets/icon.png"));

    const QStringList uiLangs = QLocale::system().uiLanguages();
    for (const QString &locale : uiLangs) {
        const QString qmFile = QCoreApplication::applicationDirPath() + "/client_" + QLocale(locale).name() + ".qm";
        if (translator.load(qmFile)) {
            qApp->installTranslator(&translator);
            break;
        }
    }

    MainWindow w;
    w.show();

    return exec();
}