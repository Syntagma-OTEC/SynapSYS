
#include "MainWindow.h"

#include <QInputDialog>

#include "ui_mainwindow.h"
#include "src/i18n/TranslationManager.h"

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
    // The widgets outlive the form's pointers to them, and the message view
    // still gets events while it goes; the filter reading them through the
    // form has to go first.
    ui->listMessages->viewport()->removeEventFilter(uiController);
    delete ui;
}