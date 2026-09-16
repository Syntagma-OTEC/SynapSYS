/**
* @file MainWindow.h
 * @brief Main application window — widget ownership and signal wiring only.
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

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(synapsys::i18n::TranslationManager*, synapsys::theme::ThemeManager*, QWidget* parent = nullptr);
    ~MainWindow();

    bool eventFilter(QObject* obj, QEvent* event) override;

private:
    synapsys::i18n::TranslationManager* translationManager = nullptr;
    synapsys::theme::ThemeManager* themeManager = nullptr;
    Ui::MainWindow*    ui;

    // Declared before the controllers: members are initialised in declaration
    // order and every controller below takes these in its constructor.
    synapsys::session::ClientSession*             session;
    std::unique_ptr<synapsys::ui::QtUserPrompts>  prompts;

    UiController*      uiController;
    MessageController* messageController;
    SocketManager*     socketManager;
    AppController*     appController;
    EventController*   eventController;
};