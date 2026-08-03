#include "App.h"

App::App(int &argc, char **argv) : QApplication(argc, argv), translationManager_(this) {}

int App::run() {
    initializeStyleSheet(":/style/assets/themes/SynapSYS-Dark.qss");
    setWindowIcon(QIcon(":/style/assets/icon.png"));
    initializeUiFont(":/style/assets/fonts/IBMPlexSans-Regular.ttf");

    translationManager_.initialize();

    MainWindow w(&translationManager_);
    mainWindow_ = &w;
    w.show();

    return exec();
}

void App::initializeUiFont(const QString& fontPath) {
    int fontId = QFontDatabase::addApplicationFont(fontPath);
    if (fontId == -1) {
        qWarning() << "Failed to load custom font";
    } else {
        QStringList families = QFontDatabase::applicationFontFamilies(fontId);
        if (!families.isEmpty()) {
            QFont appFont(families.at(0));
            appFont.setPointSize(12);
            setFont(appFont);
        }
    }
}

void App::initializeStyleSheet(const QString &filePath) {
    QFile file(filePath);
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QString style = file.readAll();
        setStyleSheet(style);
    }
}
