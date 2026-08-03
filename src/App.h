#pragma once

#include "src/ui/MainWindow.h"

#include <QApplication>
#include <QFontDatabase>

#include "src/i18n/TranslationManager.h"

using synapsys::i18n::TranslationManager;

class App : public QApplication {
    Q_OBJECT
public:
    App(int &argc, char **argv);

    int run();

    TranslationManager& translationManager() { return translationManager_; }
private:
    TranslationManager translationManager_;
    MainWindow* mainWindow_ = nullptr;

    void initializeUiFont(const QString& fontPath);
    void initializeStyleSheet(const QString& filePath);
};