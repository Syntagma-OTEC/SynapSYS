#include "src/App.h"
#include <QMessageBox>

App::App(int &argc, char **argv) : QApplication(argc, argv), translationManager_(this) {}

int App::run() {
    QFile file(":/style/assets/dark.qss");
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QString style = file.readAll();
        setStyleSheet(style);
    }

    setWindowIcon(QIcon(":/style/assets/icon.png"));

    translationManager_.initialize();

    MainWindow w(&translationManager_);
    mainWindow_ = &w;
    w.show();

    return exec();
}