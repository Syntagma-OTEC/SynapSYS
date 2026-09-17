/**
 * @file AppController.h
 * @brief Composition root: constructs and wires the DM cluster, auth, server
 *        list, channel, and typing controllers. Retains only what still
 *        needs to branch between them (composer dispatch, profile editing,
 *        user management) or coordinate a full session reset.
 * @author SashexSRB
 */

#pragma once

#include <QObject>
#include <QMainWindow>
#include <QModelIndex>

#include "src/model/User.h"
#include "src/model/Message.h"
#include "UiController.h"
#include "MessageController.h"
#include "src/network/SocketManager.h"
#include "src/ui/components/dialogs/EditProfileDialog.h"
#include "src/i18n/TranslationManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/controllers/dm/DmIdentityController.h"
#include "src/controllers/dm/DmSessionController.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/controllers/dm/DmConversationController.h"
#include "src/controllers/AuthController.h"
#include "src/controllers/ServerListController.h"
#include "src/controllers/ChannelController.h"
#include "src/controllers/TypingController.h"

using synapsys::model::User;
using synapsys::model::Message;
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
        i18n::TranslationManager* translationManager,
        MessageController* messageController,
        SocketManager*     socketManager,
        session::ClientSession* session,
        ui::IUserPrompts*  prompts,
        QMainWindow*       mainWindow,
        QObject*           parent = nullptr
    );

    void connectSignals();

public slots:
    void sendMessage();
    void disconnectFromServer();
    void onChangeProfileTriggered();
    void beginMessageEdit(const QModelIndex& index);
    void cancelMessageEdit();
    void sendUserManagementAction(const QString& action, const QString& userId);
    void confirmAndDeleteMessage(const QModelIndex& index);
    void switchToDmConversation(const QString& peerUserId);

private:
    Ui::MainWindow*    ui;
    UiController*      uiController;
    i18n::TranslationManager* translationManager = nullptr;
    MessageController* messageController;
    SocketManager*     socketManager;
    session::ClientSession* session_ = nullptr;
    ui::IUserPrompts*  prompts_ = nullptr;
    QMainWindow*       mainWindow;

    /** @brief Profile editor dialog — owned here, not in MainWindow. */
    EditProfileDialog* editProfileDialog = nullptr;

    QString editingMessageId_;
    QString editingChannelId_;
    bool    isEditingMessage_ = false;

    // --- DM cluster: constructed and wired here, own their state via ClientSession ---
    DmIdentityController*     dmIdentityController_     = nullptr;
    DmSessionController*      dmSessionController_       = nullptr;
    DmMessageController*      dmMessageController_       = nullptr;
    DmConversationController* dmConversationController_  = nullptr;

    // --- Stage 4: auth / server list / channel / typing clusters ---
    AuthController*       authController_       = nullptr;
    ServerListController* serverListController_ = nullptr;
    ChannelController*    channelController_    = nullptr;
    TypingController*     typingController_     = nullptr;
};

} // namespace synapsys::controller