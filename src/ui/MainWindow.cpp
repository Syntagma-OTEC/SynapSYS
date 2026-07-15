/**
 * @file MainWindow.cpp
 * @brief Constructs and wires all application components.
 *        Contains no business logic — only construction and signal connections.
 * @author SashexSRB
 */

#include "MainWindow.h"

#include <QInputDialog>

#include "ui_mainwindow.h"
#include "../ui/components/DynQTextEdit.h"
#include <QPushButton>

#include "UiMessageDelegate.h"
#include <QScrollBar>

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , uiController(new UiController(ui, this, this))
    , messageController(new MessageController(
          uiController->getMessageModel(),
          ui->listMessages,
          uiController->getActiveUsersItem(),
          uiController->getOfflineUsersItem(),
          this))
    , socketManager(new SocketManager(configControl, messageController, this))
    , appController(new AppController(
          ui,
          uiController,
          messageController,
          socketManager,
          configControl,
          this,
          this))
    , eventController(new EventController(
          ui,
          uiController,
          messageController,
          socketManager,
          appController,
          this,
          this))
{
    configControl.initializeConfigFile(this);
    eventController->connectSignals();
    appController->connectSignals();
}

MainWindow::~MainWindow() {
    delete ui;
}

bool MainWindow::eventFilter(QObject* obj, QEvent* event) {
    if (obj == ui->listMessages->viewport() &&
        event->type() == QEvent::Leave) {
        static_cast<UiMessageDelegate*>(
            ui->listMessages->itemDelegate())->setHoveredIndex(QModelIndex());
        ui->listMessages->viewport()->update();
        }
    return QMainWindow::eventFilter(obj, event);
}