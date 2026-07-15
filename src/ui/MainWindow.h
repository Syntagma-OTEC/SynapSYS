/**
* @file MainWindow.h
 * @brief Main application window — widget ownership and signal wiring only.
 * @author SashexSRB
 */

#pragma once

#include "../controllers/AppController.h"
#include "../controllers/EventController.h"
#include "../controllers/ConfigController.h"
#include "../controllers/UiController.h"
#include "../controllers/MessageController.h"
#include "../network/SocketManager.h"
#include "../model/User.h"
#include <QMainWindow>

using nerv::model::User;
using nerv::controller::AppController;
using nerv::controller::EventController;
using nerv::controller::ConfigController;
using nerv::controller::MessageController;
using nerv::controller::UiController;
using nerv::network::SocketManager;

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow();

    bool eventFilter(QObject* obj, QEvent* event) override;

private:
    Ui::MainWindow*    ui;
    ConfigController   configControl;
    UiController*      uiController;
    MessageController* messageController;
    SocketManager*     socketManager;
    AppController*     appController;
    EventController*   eventController;
};