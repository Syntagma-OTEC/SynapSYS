#include "MainWindow.h"

#include "src/i18n/TranslationManager.h"
#include "src/ui/pages/chat/ChatPage.h"
#include "src/ui/pages/login/LoginPage.h"
#include "ui_chatPage.h"

MainWindow::MainWindow(synapsys::i18n::TranslationManager* translationManager, synapsys::theme::ThemeManager* themeManager, QWidget* parent)
    : QMainWindow(parent), translationManager(translationManager), themeManager(themeManager)
    , loginPage(new LoginPage(this))
    , chatPage(new ChatPage(this))
    , session(new synapsys::session::ClientSession(this))
    , prompts(std::make_unique<synapsys::ui::QtUserPrompts>(this))
    , uiController(new UiController(loginPage, chatPage, this, themeManager, translationManager, this))
    , messageController(new MessageController(
          uiController->getMessageModel(),
          chatPage->form()->listMessages,
          this))
    , socketManager(new SocketManager(messageController, this))
    , appController(new AppController(
          uiController,
          messageController,
          socketManager,
          session,
          prompts.get(),
          this,
          this))
    , eventController(new EventController(
          chatPage->form(),
          uiController,
          messageController,
          socketManager,
          session,
          prompts.get(),
          this,
          this))
{
    // The product's name, in every language.
    setWindowTitle(QStringLiteral("SynapSYS"));

    eventController->connectSignals();
    appController->connectSignals();

    // New backup codes after a device's removal say why the old ones stopped working.
    eventController->setDeviceRemovalSource([app = QPointer<AppController>(appController)] {
        return app ? app->removingDeviceName() : QString();
    });

    // A device that made room for this one, or Start over, says so on the codes page (17d-3).
    eventController->setLeadLineSource([app = QPointer<AppController>(appController)] {
        return app ? app->codesLeadLine() : QString();
    });

    // New backup codes after a recovery with one say the code used is spent.
    eventController->setSpentCodeSource([app = QPointer<AppController>(appController)] {
        return app && app->codeRecoveryController() && app->codeRecoveryController()->takeSpentCodeLine();
    });
}

MainWindow::~MainWindow() {
    // The message view still gets events while the window goes, and the
    // filter reading them through the chat page's form has to go first.
    chatPage->form()->listMessages->viewport()->removeEventFilter(uiController);
}

void MainWindow::openContactLink(const QString& link) {
    // Brought up from wherever it was: someone just asked for it.
    if (isMinimized()) showNormal();
    raise();
    activateWindow();
    appController->openContactLink(link);
}
