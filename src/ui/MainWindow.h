/**
 * @file MainWindow.h
 * @brief Main application window: widget ownership and signal wiring only.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/AppController.h"
#include "src/controllers/EventController.h"
#include "src/controllers/UiController.h"
#include "src/controllers/MessageController.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/prompts/QtUserPrompts.h"
#include "src/model/User.h"
#include "src/i18n/TranslationManager.h"
#include <QMainWindow>
#include <memory>

using synapsys::model::User;
using synapsys::controller::AppController;
using synapsys::controller::EventController;
using synapsys::controller::MessageController;
using synapsys::controller::UiController;
using synapsys::network::SocketManager;

namespace synapsys::i18n { class TranslationManager;}

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

/**
 * @class MainWindow
 * @brief Owns the widgets and the controllers, and connects the two.
 */
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    /**
     * @brief Builds the window and every controller behind it.
     * @param translationManager Owns language discovery and application.
     * @param themeManager Owns theme discovery and application.
     * @param parent Parent widget.
     */
    explicit MainWindow(synapsys::i18n::TranslationManager* translationManager,
                        synapsys::theme::ThemeManager* themeManager,
                        QWidget* parent = nullptr);

    /** @brief Tears the window and its controllers down. */
    ~MainWindow();

private:
    /** @brief Owns language discovery and application. */
    synapsys::i18n::TranslationManager* translationManager = nullptr;

    /** @brief Owns theme discovery and application. */
    synapsys::theme::ThemeManager* themeManager = nullptr;

    /** @brief Qt Designer UI pointer. */
    Ui::MainWindow*    ui;

    // Declared before the controllers: members are initialised in declaration
    // order and every controller below takes these in its constructor.

    /** @brief The per-login session state. */
    synapsys::session::ClientSession*             session;

    /** @brief How the user is asked questions. */
    std::unique_ptr<synapsys::ui::QtUserPrompts>  prompts;

    /** @brief Manages page switching and the UI models. */
    UiController*      uiController;

    /** @brief Parses server frames and emits application events. */
    MessageController* messageController;

    /** @brief The connection to the server. */
    SocketManager*     socketManager;

    /** @brief Builds every other controller and wires them together. */
    AppController*     appController;

    /** @brief Reacts to server-pushed events. */
    EventController*   eventController;
};