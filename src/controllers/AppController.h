/**
 * @file AppController.h
 * @brief Composition root: constructs and wires every controller, and owns
 *        the one operation that has to touch all of them at once
 *        (disconnectFromServer).
 * @author SashexSRB
 *
 * Stage 5 moved composer dispatch and its edit state out to
 * ComposerController. What's left is construction, cross-controller signal
 * wiring, the full session reset, and the profile dialog — which stays here
 * because EditProfileDialog needs a SocketManager, and handing UiController
 * one to relocate twelve lines is a worse trade than leaving it.
 */

#pragma once

#include <QObject>
#include <QMainWindow>
#include <QString>

#include "UiController.h"
#include "MessageController.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/ui/components/dialogs/EditProfileDialog.h"
#include "src/controllers/dm/DmIdentityController.h"
#include "src/controllers/dm/DmSessionController.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/controllers/dm/DmConversationController.h"
#include "src/controllers/AuthController.h"
#include "src/controllers/ServerListController.h"
#include "src/controllers/ChannelController.h"
#include "src/controllers/TypingController.h"
#include "src/controllers/ComposerController.h"

using synapsys::controller::UiController;
using synapsys::controller::MessageController;
using synapsys::network::SocketManager;

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

namespace synapsys::controller {

class AppController : public QObject {
    Q_OBJECT
public:
    explicit AppController(
        Ui::MainWindow*    ui,
        UiController*      uiController,
        MessageController* messageController,
        SocketManager*     socketManager,
        session::ClientSession* session,
        ui::IUserPrompts*  prompts,
        QMainWindow*       mainWindow,
        QObject*           parent = nullptr
    );

    void connectSignals();

public slots:
    /** @brief Tears down the session across every controller and returns to the auth UI. */
    void disconnectFromServer();

    void onChangeProfileTriggered();

    /**
     * @brief Switches the view to a DM conversation.
     *
     * Lives here rather than in DmConversationController because it has to
     * reset the composer and the typing indicators first — three controllers,
     * so it's composition-root work.
     */
    void switchToDmConversation(const QString& peerUserId);

private:
    Ui::MainWindow*    ui;
    UiController*      uiController;
    SocketManager*     socketManager;
    session::ClientSession* session_ = nullptr;
    QMainWindow*       mainWindow;

    /** @brief Profile editor dialog — owned here, not in MainWindow. */
    EditProfileDialog* editProfileDialog = nullptr;

    // --- DM cluster: constructed and wired here, own their state via ClientSession ---
    DmIdentityController*     dmIdentityController_     = nullptr;
    DmSessionController*      dmSessionController_      = nullptr;
    DmMessageController*      dmMessageController_      = nullptr;
    DmConversationController* dmConversationController_ = nullptr;

    // --- auth / server list / channel / typing clusters / composer ---
    AuthController*       authController_       = nullptr;
    ServerListController* serverListController_ = nullptr;
    ChannelController*    channelController_    = nullptr;
    TypingController*     typingController_     = nullptr;
    ComposerController*   composerController_   = nullptr;
};

} // namespace synapsys::controller