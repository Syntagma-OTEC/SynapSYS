/**
 * @file App.h
 * @brief The QApplication subclass that starts the client.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/shell/MainWindow.h"

#include <QApplication>
#include <QFontDatabase>

#include "src/i18n/TranslationManager.h"
#include "src/theme/ThemeManager.h"

using synapsys::i18n::TranslationManager;
using synapsys::theme::ThemeManager;

/** @brief The application object: sets up fonts, theme, language and main window. */
class App : public QApplication {
    Q_OBJECT
public:
    /** @brief Builds the application from the command line. */
    App(int &argc, char **argv);

    /** @brief Shows the main window and enters the event loop. @return The application's exit code. */
    int run();

    /** @brief The translation manager. @return A reference to it, valid for the application's lifetime. */
    TranslationManager& translationManager() { return translationManager_; }

    /** @brief The theme manager. @return A reference to it, valid for the application's lifetime. */
    ThemeManager& themeManager() { return themeManager_; }

    /** @brief Closes the window and starts the app again once this one has let go of its files. */
    static void restart();
private:
    /** @brief Set by restart(): a new process follows this one. */
    bool restartWanted_ = false;

    /** @brief Discovers and applies the interface language. */
    TranslationManager translationManager_;

    /** @brief Discovers and applies the interface theme. */
    ThemeManager themeManager_;

    /** @brief The main window, created in run(). */
    MainWindow* mainWindow_ = nullptr;

    /** @brief Loads the bundled interface font and makes it the default. */
    void initializeUiFont(const QString& fontPath);

    /** @brief The app font's size at 100 % text, in points. */
    static constexpr int kBaseFontPoints = 12;
};
