/**
 * @file MainWindow.cpp
 * @brief Constructs and wires all application components.
 *        Contains no business logic — only construction and signal connections.
 * @author SashexSRB
 */

#include "src/ui/MainWindow.h"

#include <QInputDialog>

#include "ui_mainwindow.h"
#include "src/ui/components/DynQTextEdit.h"
#include <QPushButton>
#include "src/i18n/TranslationManager.h"

#include "src/ui/components/delegates/UiMessageDelegate.h"
#include <QScrollBar>

MainWindow::MainWindow(synapsys::i18n::TranslationManager* translationManager, QWidget* parent)
    : QMainWindow(parent), translationManager(translationManager)
    , ui(new Ui::MainWindow)
    , uiController(new UiController(ui, this, this))
    , messageController(new MessageController(
          uiController->getMessageModel(),
          ui->listMessages,
          nullptr,
          nullptr,
          this))
    , socketManager(new SocketManager(messageController, this))
    , appController(new AppController(
          ui,
          uiController,
          translationManager,
          messageController,
          socketManager,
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
    eventController->connectSignals();
    appController->connectSignals();

    connect(translationManager, &synapsys::i18n::TranslationManager::languageChanged,
            this, [this](const QString&) {
                ui->retranslateUi(this);
    });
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