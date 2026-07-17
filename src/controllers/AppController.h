/**
 * @file AppController.h
 * @brief Handles all user-initiated actions and owns client session state.
 * @author SashexSRB
 *
 * AppController is the single point of responsibility for reacting to user
 * input and translating it into server requests or UI transitions.
 * It owns all session state (current user, current channel) and dialog lifecycle.
 */

#pragma once

#include <QObject>
#include <QMainWindow>
#include <QModelIndex>

#include "../model/User.h"
#include "../model/Message.h"
#include "../controllers/UiController.h"
#include "../controllers/MessageController.h"
#include "../network/SocketManager.h"
#include "../controllers/ConfigController.h"
#include "../ui/components/dialogs/EditProfileDialog.h"

using nerv::model::User;
using nerv::model::Message;
using nerv::controller::UiController;
using nerv::controller::MessageController;
using nerv::controller::ConfigController;
using nerv::network::SocketManager;

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

namespace nerv::controller {

class AppController : public QObject {
    Q_OBJECT
public:
    /**
     * @brief Constructs the AppController.
     *
     * @param ui              Qt Designer UI — for reading input fields.
     * @param uiController    Manages page switching and UI models.
     * @param messageController Owns channel keys and current channel ID.
     * @param socketManager   Network layer.
     * @param configControl   Connection configuration.
     * @param mainWindow      Parent window for dialogs.
     * @param parent          Optional QObject parent.
     */
    explicit AppController(
        Ui::MainWindow*    ui,
        UiController*      uiController,
        MessageController* messageController,
        SocketManager*     socketManager,
        ConfigController&  configControl,
        QMainWindow*       mainWindow,
        QObject*           parent = nullptr
    );

    void connectSignals();

    /**
     * @brief Returns a reference to the current user.
     *        EventHandler needs this to update it on login.
     */
    User& currentUser() { return currentUser_; }

    /**
     * @brief Returns a reference to the current channel ID.
     *        EventHandler needs this for history filtering.
     */
    uint64_t& currentChannelId() { return currentChannelId_; }

public slots:
    void handleLogin();
    void handleRegister(const QString& username, const QString& password);
    void openRegisterDialog();
    void sendMessage();
    void disconnectFromServer();
    void openRecoveryDialog();
    void onChannelSelected(const QModelIndex& current, const QModelIndex& previous);
    void onEditConnectionTriggered();
    void onChangeProfileTriggered();
    void handleChannelsUpdate(const QByteArray& payload);
    void sendMessageEdit(const QString& messageId, const QString& channelId, const QString& newContent);
    void sendMessageDelete(const QString& messageId, const QString& channelId);
    void requestMoreMessages();
    void beginMessageEdit(const QModelIndex& index);
    void cancelMessageEdit();
    void sendUserManagementAction(const QString& action, const QString& userId);

private:
    Ui::MainWindow*    ui;
    UiController*      uiController;
    MessageController* messageController;
    SocketManager*     socketManager;
    ConfigController&  configControl;
    QMainWindow*       mainWindow;

    /** @brief Currently authenticated user. */
    User     currentUser_;

    /** @brief Identifier of the currently selected channel. */
    uint64_t currentChannelId_ = 0;

    /** @brief Profile editor dialog — owned here, not in MainWindow. */
    EditProfileDialog* editProfileDialog = nullptr;

    void loadMessagesForChannel(uint64_t channelId);
    void resetToNoChannelState();
    QString editingMessageId_;
    QString editingChannelId_;
    bool    isEditingMessage_ = false;
};

} // namespace nerv::controller