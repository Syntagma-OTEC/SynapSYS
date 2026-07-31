/**
* @file MainWindow.h
 * @brief Main application window — widget ownership and signal wiring only.
 * @author SashexSRB
 */

#pragma once

#include "../controllers/AppController.h"
#include "../controllers/EventController.h"
#include "../controllers/UiController.h"
#include "../controllers/MessageController.h"
#include "../network/SocketManager.h"
#include "../model/User.h"
#include "../controllers/TranslationManager.h"
#include <QMainWindow>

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
    explicit MainWindow(synapsys::i18n::TranslationManager*, QWidget* parent = nullptr);
    ~MainWindow();

    bool eventFilter(QObject* obj, QEvent* event) override;

private:
    synapsys::i18n::TranslationManager* translationManager = nullptr;
    Ui::MainWindow*    ui;
    UiController*      uiController;
    MessageController* messageController;
    SocketManager*     socketManager;
    AppController*     appController;
    EventController*   eventController;
};