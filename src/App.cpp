#include "App.h"

App::App(int &argc, char **argv) : QApplication(argc, argv), translationManager_(this) {}

int App::run() {
    QFile file(":/style/assets/themes/SynapSYS-Dark.qss");
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QString style = file.readAll();
        setStyleSheet(style);
    }

    setWindowIcon(QIcon(":/style/assets/icon.png"));

    int fontId = QFontDatabase::addApplicationFont(":/style/assets/fonts/IBMPlexSans-Regular.ttf");
    if (fontId == -1) {
        qWarning() << "Failed to load custom font";
    } else {
        QStringList families = QFontDatabase::applicationFontFamilies(fontId);
        if (!families.isEmpty()) {
            QFont appFont(families.at(0));
            appFont.setPointSize(12); // pick whatever base size you want
            setFont(appFont);
        }
    }

    translationManager_.initialize();

    MainWindow w(&translationManager_);
    mainWindow_ = &w;
    w.show();

    return exec();
}