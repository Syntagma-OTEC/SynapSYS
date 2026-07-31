#pragma once

#include "src/ui/MainWindow.h"

#include <QApplication>
#include <QLocale>
#include <QTranslator>
#include <QFile>
#include <QFontDatabase>
#include <QIcon>

#include "src/i18n/TranslationManager.h"

class App : public QApplication {
    Q_OBJECT
public:
    App(int &argc, char **argv);

    int run();

    synapsys::i18n::TranslationManager& translationManager() { return translationManager_; }
private:
    synapsys::i18n::TranslationManager translationManager_;
    MainWindow* mainWindow_ = nullptr;
};