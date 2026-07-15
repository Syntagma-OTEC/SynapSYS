#pragma once

#include "ui/MainWindow.h"

#include <QApplication>
#include <QLocale>
#include <QTranslator>
#include <QFile>
#include <QFontDatabase>
#include <QIcon>

class App : public QApplication {
public:
    App(int &argc, char **argv);

    int run();
private:
    QTranslator translator;
};