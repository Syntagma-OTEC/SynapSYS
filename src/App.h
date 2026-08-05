#pragma once

#include "src/ui/MainWindow.h"

#include <QApplication>
#include <QFontDatabase>

#include "src/i18n/TranslationManager.h"
#include "src/theme/ThemeManager.h"

using synapsys::i18n::TranslationManager;
using synapsys::theme::ThemeManager;

class App : public QApplication {
    Q_OBJECT
public:
    App(int &argc, char **argv);

    int run();

    TranslationManager& translationManager() { return translationManager_; }
    ThemeManager& themeManager() { return themeManager_; }
private:
    TranslationManager translationManager_;
    ThemeManager themeManager_;
    MainWindow* mainWindow_ = nullptr;

    void initializeUiFont(const QString& fontPath);
};