/**
 * @file MainWindow.cpp
 * @brief Constructs and wires all application components.
 *        Contains no business logic — only construction and signal connections.
 * @author SashexSRB
 */

#include "MainWindow.h"

#include <QInputDialog>

#include "ui_mainwindow.h"
#include "src/i18n/TranslationManager.h"

#include "src/ui/components/delegates/UiMessageDelegate.h"

MainWindow::MainWindow(synapsys::i18n::TranslationManager* translationManager, synapsys::theme::ThemeManager* themeManager, QWidget* parent)
    : QMainWindow(parent), translationManager(translationManager), themeManager(themeManager)
    , ui(new Ui::MainWindow)
    , session(new synapsys::session::ClientSession(this))
    , prompts(std::make_unique<synapsys::ui::QtUserPrompts>(this))
    , uiController(new UiController(ui, this, themeManager, translationManager, this))
    , messageController(new MessageController(
          uiController->getMessageModel(),
          ui->listMessages,
          this))
    , socketManager(new SocketManager(messageController, this))
    , appController(new AppController(
          ui,
          uiController,
          translationManager,
          messageController,
          socketManager,
          session,
          prompts.get(),
          this,
          this))
    , eventController(new EventController(
          ui,
          uiController,
          messageController,
          socketManager,
          session,
          prompts.get(),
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