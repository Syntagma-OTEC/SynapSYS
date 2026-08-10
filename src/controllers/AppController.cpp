#include "AppController.h"

#include <memory>

#include "ui_mainwindow.h"
#include "src/utils/AuthUtils.h"
#include "src/ui/components/dialogs/RegisterDialog.h"
#include "src/ui/components/dialogs/RecoveryDialog.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/dialogs/ChannelManagerDialog.h"
#include <QMessageBox>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDebug>
#include <QInputDialog>
#include <QScrollBar>
#include <QTextCursor>

#include "src/network/DmIdentityService.h"
#include "src/network/PrekeyService.h"
#include "src/network/DmHandshakeService.h"
#include "src/network/DmSessionStore.h"
#include "src/network/DmHistoryStore.h"

#include "src/ui/components/delegates/ServerCardDelegate.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/utils/NCCrypt.h"
#include "src/utils/DmMessageCrypto.h"


using synapsys::controller::AppController;
using synapsys::network::DmIdentityService;
using synapsys::network::PrekeyService;
using synapsys::network::DmHandshakeService;
using synapsys::network::DmSessionStore;
using synapsys::network::DmHistoryStore;
using synapsys::crypto::DmMessageCrypto;

AppController::AppController(
    Ui::MainWindow*    ui,
    UiController*      uiController,
    i18n::TranslationManager* translationManager,
    MessageController* messageController,
    SocketManager*     socketManager,
    QMainWindow*       mainWindow,
    QObject*           parent
)
    : QObject(parent),
      ui(ui),
      uiController(uiController),
      translationManager(translationManager),
      messageController(messageController),
      socketManager(socketManager),
      mainWindow(mainWindow)
{
    serverListModel = new ServerListModel(serverManager, this);
    dmConversationsModel = new DmConversationsModel(this);
}

// -----------------------------------------------------------------------------
// Signals
// -----------------------------------------------------------------------------
void AppController::connectSignals() {
    connect(uiController, &UiController::loginButtonClicked,
            this, &AppController::handleLogin);
    connect(uiController, &UiController::registerButtonClicked,
            this, &AppController::openRegisterDialog);
    connect(uiController, &UiController::disconnectActionTriggered,
            this, &AppController::disconnectFromServer);
    connect(uiController, &UiController::editProfileActionTriggered,
            this, &AppController::onChangeProfileTriggered);
    connect(uiController, &UiController::requestChannelUpdate,
            this, &AppController::handleChannelsUpdate);
    connect(uiController, &UiController::emojiSelected,
            this, [this](const QString& glyph) {
            ui->inputMessage->insertEmoji(glyph);
    });
    connect(uiController, &UiController::requestUserManagementAction,
            this, &AppController::sendUserManagementAction);

    connect(ui->btnRecover, &QPushButton::clicked,
            this, &AppController::openRecoveryDialog);
    connect(ui->inputMessage, &DynQTextEdit::enterPressed,
            this, &AppController::sendMessage);
    connect(ui->inputMessage, &DynQTextEdit::geometryAdjusted,
            ui->listMessages, [=] {
                ui->listMessages->doItemsLayout();
                ui->listMessages->scrollToBottom();
            });
    if (auto* dyn = qobject_cast<DynQTextEdit*>(ui->inputMessage)) {
        connect(dyn, &DynQTextEdit::escapePressed,
                this, &AppController::cancelMessageEdit);
    }

    connect(ui->channelTree->selectionModel(),
            &QItemSelectionModel::currentChanged,
            this, &AppController::onChannelSelected);

    connect(ui->listMessages->verticalScrollBar(), &QScrollBar::valueChanged,
    this, [this](int value) {
        if (value == ui->listMessages->verticalScrollBar()->minimum()) {
            this->requestMoreMessages();
        }
    });

    ui->serverListView->setModel(serverListModel);
    ui->serverListView->setItemDelegate(new ServerCardDelegate(ui->serverListView));

    ui->dmConversationsView->setConversationsModel(dmConversationsModel);

    connect(ui->dmConversationsView, &DmConversationsView::conversationSelected,
        this, &AppController::switchToDmConversation);

    connect(ui->serverListView->selectionModel(), &QItemSelectionModel::currentChanged,
        this, &AppController::onServerSelectionChanged);

    connect(ui->serverListView, &QListView::customContextMenuRequested,
        this, &AppController::onServerContextMenuRequested);

    connect(ui->inputMessage, &QTextEdit::textChanged, this, &AppController::onInputTextChanged);
    connect(messageController, &MessageController::typingStatusChanged, this, &AppController::onTypingStatusChanged);

    auto* delegate = static_cast<UiMessageDelegate*>(ui->listMessages->itemDelegate());

    connect(delegate, &UiMessageDelegate::editRequested,
        this, &AppController::beginMessageEdit);

    connect(delegate, &UiMessageDelegate::deleteRequested,
        this, &AppController::confirmAndDeleteMessage);

    connect(uiController, &UiController::editMessageRequested,
        this, &AppController::beginMessageEdit);

    connect(uiController, &UiController::deleteMessageRequested,
    this, &AppController::confirmAndDeleteMessage);

    connect(ui->btnAddServer, &QPushButton::clicked, this, [this]() {
        ui::AddServerDialog dialog(mainWindow);
        if (dialog.exec() != QDialog::Accepted) return;
        if (dialog.host().isEmpty()) return;

        for (const auto& s : serverManager.servers()) {
            if (s.host == dialog.host() && s.port == dialog.port()) {
                QMessageBox::information(
                    mainWindow,
                    QCoreApplication::translate("AppController", "messageBox.serverAlreadyAdded.title"),
                    QCoreApplication::translate("AppController", "messageBox.serverAlreadyAdded.body")
                        .arg(s.name).arg(s.host).arg(s.port)
                );
                return;
            }
        }

        pendingAddServerId_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
        pendingAddHost_     = dialog.host();
        pendingAddPort_     = dialog.port();


        // Probe-only connection: handshake and trust check, no login/register.
        socketManager->connectAndAuthenticate(
            pendingAddServerId_, pendingAddHost_, pendingAddPort_,
            network::PostHandshakeAction::None
        );
    });

    connect(socketManager, &SocketManager::newServerIdentityDiscovered,
    this, [this](const QString& serverId, const QString& serverName, const QString& fingerprint) {
        auto reply = QMessageBox::question(
            mainWindow,
            QCoreApplication::translate("AppController", "messageBox.newServerIdentity.title"),
            QCoreApplication::translate("AppController", "messageBox.newServerIdentity.body")
                .arg(serverName).arg(fingerprint)
        );

        bool trusted = (reply == QMessageBox::Yes);

        if (trusted && serverId == pendingAddServerId_ && !pendingAddHost_.isEmpty()) {
            serverManager.addWithId(serverId, serverName, pendingAddHost_, pendingAddPort_);
        }

        socketManager->confirmNewServerIdentity(trusted);

        if (trusted && serverId == pendingAddServerId_ && !pendingAddHost_.isEmpty()) {
            populateServerList();
            int row = serverListModel->rowForId(serverId);
            if (row >= 0) ui->serverListView->setCurrentIndex(serverListModel->index(row));
            socketManager->disconnectFromServer();
        }

        pendingAddServerId_.clear();
        pendingAddHost_.clear();
        pendingAddPort_ = 0;
    });

    connect(socketManager, &SocketManager::serverIdentityChanged,
        this, [this](const QString& serverId, const QString& oldFp, const QString& newFp) {
            QMessageBox::critical(
                mainWindow,
                QCoreApplication::translate("AppController", "messageBox.serverIdentityChanged.title"),
                QCoreApplication::translate("AppController", "messageBox.serverIdentityChanged.body")
                    .arg(serverId).arg(oldFp).arg(newFp)
            );
        });

    connect(socketManager, &SocketManager::serverIconUpdated, this, [this](const QString& serverId, const QString& iconBase64) {
        serverManager.setIcon(serverId, iconBase64);
        populateServerList(); // refresh so the UI picks up the new/updated icon
    });

    connect(messageController, &MessageController::loginSuccessful,
        this, [this](const User& user) {
            confirmRememberedLogin();
            ensureDmIdentity(user.accountId(), false);
        });

    connect(messageController, &MessageController::registerSuccessful,
        this, [this](const User& user, const QString& accountId) {
            Q_UNUSED(user);
            ensureDmIdentity(accountId);
        });

    connect(messageController, &MessageController::loginFailed,
        this, [this](const QString&) {
            if (pendingRememberFlag_) {
                clearRememberedCredentials();
            }
            pendingRememberFlag_ = false;
            pendingRememberUsername_.clear();
            pendingRememberPasswordHash_.clear();
            pendingRememberServerId_.clear();
            pendingPlaintextPassword_.fill(QChar(u'0'));
            pendingPlaintextPassword_.clear();
        });

    connect(messageController, &MessageController::prekeyBundleReceived,
    this, &AppController::onPrekeyBundleReceived);
    connect(messageController, &MessageController::prekeyBundleFailed,
        this, [](const QString& accountId, const QString& error) {
            qWarning() << "Prekey bundle fetch failed for" << accountId << ":" << error;
        });

    connect(messageController, &MessageController::dmIdentityReceived,
        this, &AppController::onDmIdentityReceived);
    connect(messageController, &MessageController::dmIdentityFailed,
        this, [](const QString& accountId, const QString& error) {
            qWarning() << "DM identity fetch failed for" << accountId << ":" << error;
        });

    connect(messageController, &MessageController::handshakeInitReceived,
        this, &AppController::onHandshakeInitReceived);

    connect(messageController, &MessageController::prekeyCountReceived,
        this, &AppController::onPrekeyCountReceived);

    connect(uiController, &UiController::requestStartDm,
    this, [this](const QString& userId, const QString& /*username*/) {
        startDmHandshake(userId);
    });

    connect(messageController, &MessageController::dmMessageReceived,
    this, &AppController::onDmMessageReceived);
    connect(messageController, &MessageController::dmMessageRejected,
        this, [](const QString& toUserId, const QString& reason) {
            qWarning() << "DM to" << toUserId << "rejected:" << reason;
        });

    connect(this, &AppController::dmHistoryPreferenceSuggested,
        this, [this](const QString& peerUserId, bool theirPreference) {
            QString peerName = usernameForUserId(peerUserId);
            QString theirModeText = theirPreference
                ? QCoreApplication::translate("AppController", "dmHistory.mode.keep")
                : QCoreApplication::translate("AppController", "dmHistory.mode.ephemeral");

            auto reply = QMessageBox::question(
                mainWindow,
                QCoreApplication::translate("AppController", "dmHistory.suggestion.title"),
                QCoreApplication::translate("AppController", "dmHistory.suggestion.body")
                    .arg(peerName, theirModeText),
                QMessageBox::Yes | QMessageBox::No
            );

            if (reply == QMessageBox::Yes) {
                try {
                    DmHistoryStore::setHistoryEnabled(dmAccountId_, peerUserId, dmStoragePassword_, theirPreference);
                } catch (const std::exception& e) {
                    qWarning() << "Failed to update history preference for" << peerUserId << ":" << e.what();
                }
            }
        });

    populateServerList();
    tryAutoLogin();
}

// -----------------------------------------------------------------------------
// Authentication
// -----------------------------------------------------------------------------

void AppController::handleLogin() {
    disconnectFromServer();

    const QString username = ui->inputUname->text().trimmed();
    const QString password = ui->inputPass->text();

    if (username.isEmpty() || password.isEmpty()) {
        QMessageBox::warning(
            mainWindow,
            QCoreApplication::translate("AppController", "messageBox.missingLoginFields.title"),
            QCoreApplication::translate("AppController", "messageBox.missingLoginFields.body")
        );
        return;
    }

    const QString serverId = selectedServerId();
    model::SavedServer server;
    if (serverId.isEmpty() || !serverManager.find(serverId, server)) {
        QMessageBox::warning(
            mainWindow,
            QCoreApplication::translate("AppController", "messageBox.noServerSelected.title"),
            QCoreApplication::translate("AppController", "messageBox.noServerSelected.body")
        );
        return;
    }

    const QString passwordHash = QString::fromStdString(hashPassword(password.toStdString()));

    // stash intent, written to qsettings once login is confirmed
    // successful via confirmRememberedLogin(), so a wrong password is never persisted,
    pendingRememberFlag_         = ui->chkAutoLogin->isChecked();
    pendingRememberUsername_     = username;
    pendingRememberPasswordHash_ = passwordHash;
    pendingRememberServerId_     = serverId;

    pendingPlaintextPassword_ = password;

    socketManager->connectAndAuthenticate(
        server.id, server.host, server.port,
        network::PostHandshakeAction::Login,
        username,
        passwordHash
    );
}

void AppController::handleRegister(const QString& username, const QString& password, const QString& inviteCode) {
    if (username.isEmpty() || password.isEmpty() || inviteCode.isEmpty()) {
        QMessageBox::warning(
            mainWindow,
            QCoreApplication::translate("AppController", "messageBox.missingRegisterFields.title"),
            QCoreApplication::translate("AppController", "messageBox.missingRegisterFields.body")
        );
        return;
    }

    const QString serverId = selectedServerId();
    model::SavedServer server;
    if (serverId.isEmpty() || !serverManager.find(serverId, server)) {
        QMessageBox::warning(mainWindow,
            QCoreApplication::translate("AppController", "messageBox.noServerSelected.title"),
            QCoreApplication::translate("AppController", "messageBox.noServerSelected.body")
        );
        return;
    }

    pendingPlaintextPassword_ = password;

    socketManager->connectAndAuthenticate(
        server.id, server.host, server.port,
        network::PostHandshakeAction::Register,
        username, password, inviteCode
    );
}

void AppController::openRegisterDialog() {
    RegisterDialog dialog(mainWindow);
    if (dialog.exec() == QDialog::Accepted)
        handleRegister(dialog.getUsername(), dialog.getPassword(), dialog.getInviteCode());
}

// -----------------------------------------------------------------------------
// Messaging
// -----------------------------------------------------------------------------

void AppController::sendMessage() {
    if (!socketManager->isConnected()) {
        QMessageBox::warning(
            mainWindow,
                QCoreApplication::translate("AppController", "messageBox.messageSendErrorNotConnected.title"),
                QCoreApplication::translate("AppController", "messageBox.messageSendErrorNotConnected.body")
            );
        return;
    }

    const QString content = ui->inputMessage->toPlainText().trimmed();
    if (content.isEmpty()) return;

    if (isEditingMessage_) {
        sendMessageEdit(editingMessageId_, editingChannelId_, content);
        cancelMessageEdit();
        return;
    }

    if (!currentDmPeerId_.isEmpty()) {
        sendDmMessage(currentDmPeerId_, content);
        ui->inputMessage->clear();
        return;
    }

    if (currentChannelId_ == 0) {
        QMessageBox::information(
            mainWindow,
            "No channel",
            "Please select a channel first."
        );
        return;
    }

    socketManager->sendMessage(
        Message(currentUser_.username(), content, QString::number(currentChannelId_))
    );

    if (amTyping_) {
        amTyping_ = false;
        socketManager->sendTypingStatus(QString::number(currentChannelId_), false);
        if (typingIdleTimer_) typingIdleTimer_->stop();
    }

    ui->inputMessage->clear();
}

// -----------------------------------------------------------------------------
// Connection
// -----------------------------------------------------------------------------

void AppController::disconnectFromServer() {
    cancelMessageEdit();
    clearTypingIndicators();
    amTyping_ = false;
    if (typingIdleTimer_) typingIdleTimer_->stop();

    if (!dmDhPrivateKey_.isEmpty())   sodium_memzero(dmDhPrivateKey_.data(), dmDhPrivateKey_.size());
    if (!dmSignPrivateKey_.isEmpty()) sodium_memzero(dmSignPrivateKey_.data(), dmSignPrivateKey_.size());
    if (!dmStoragePassword_.isEmpty()) dmStoragePassword_.fill(QChar(u'0'));

    for (auto& opk : dmPrekeyBundle_.oneTimePrekeys)
        if (!opk.privateKey.isEmpty()) sodium_memzero(opk.privateKey.data(), opk.privateKey.size());
    if (!dmPrekeyBundle_.currentSpk.privateKey.isEmpty())
        sodium_memzero(dmPrekeyBundle_.currentSpk.privateKey.data(), dmPrekeyBundle_.currentSpk.privateKey.size());
    if (!dmPrekeyBundle_.previousSpk.privateKey.isEmpty())
        sodium_memzero(dmPrekeyBundle_.previousSpk.privateKey.data(), dmPrekeyBundle_.previousSpk.privateKey.size());

    dmDhPrivateKey_.clear();
    dmDhPublicKey_.clear();
    dmSignPrivateKey_.clear();
    dmSignPublicKey_.clear();
    dmStoragePassword_.clear();
    dmAccountId_.clear();
    dmPrekeyBundle_ = PrekeyService::PrekeyBundle();
    pendingIncomingHandshakes_.clear();

    socketManager->disconnectFromServer();
    uiController->getMessageModel()->clear();
    currentUser_      = User();
    currentChannelId_ = 0;
    uiController->showAuthUI();
}

// -----------------------------------------------------------------------------
// Recovery
// -----------------------------------------------------------------------------

void AppController::openRecoveryDialog() {
    RecoveryDialog dialog(mainWindow);

    connect(&dialog, &RecoveryDialog::backupCodeRecoveryRequested,
        this, [this](const QString& accountId,
                     const QString& code,
                     const QString& newHash) {
            socketManager->sendBackupCodeRecovery(accountId, code, newHash);
        });

    connect(&dialog, &RecoveryDialog::seedPhraseRecoveryRequested,
        this, [this](const QString& accountId,
                     const QString& username,
                     const QStringList& phrase,
                     const QString& newHash) {
            socketManager->sendSeedPhraseRecoveryRequest(
                accountId, username, phrase, newHash);
        });

    dialog.exec();
}

// -----------------------------------------------------------------------------
// Channel selection
// -----------------------------------------------------------------------------

void AppController::onChannelSelected(
    const QModelIndex& current,
    const QModelIndex& previous)
{
    Q_UNUSED(previous)

    currentDmPeerId_.clear();
    ui->dmConversationsView->clearSelection();

    if (!current.isValid() || !current.parent().isValid()) {
        cancelMessageEdit();
        resetToNoChannelState();
        return;
    }

    auto* item = uiController->getChannelModel()->itemFromIndex(current);
    if (!item) { resetToNoChannelState(); return; }

    const QVariant idData = item->data(PersistentIdRole);
    if (!idData.isValid()) { resetToNoChannelState(); return; }

    QString idStr;
    if (idData.userType() == QMetaType::QString)
        idStr = idData.toString();
    else if (idData.canConvert<qlonglong>())
        idStr = QString::number(idData.toULongLong());

    if (idStr.isEmpty() || idStr.startsWith("temp-")) {
        resetToNoChannelState();
        return;
    }

    const uint64_t newId = idStr.toULongLong();
    if (newId == 0 || newId == currentChannelId_) return;

    currentChannelId_ = newId;
    clearTypingIndicators();
    ui->inputMessage->setEnabled(true);
    ui->inputMessage->setPlaceholderText(
        QCoreApplication::translate("AppController", "placeholder.messageInput.text")
    );
    messageController->setCurrentChannelId(QString::number(currentChannelId_));
    uiController->getMessageModel()->clear();
    cancelMessageEdit();
    loadMessagesForChannel(newId);
}

// -----------------------------------------------------------------------------
// Channel updates
// -----------------------------------------------------------------------------

void AppController::handleChannelsUpdate(const QByteArray& payload) {
    if (payload.isEmpty()) {
        qDebug() << "[Channel] Empty payload — skipping send";
        return;
    }
    socketManager->sendSecureRequest(MAGIC_CHANNEL_UPDATE, payload, LAYER_AEAD);
}

// -----------------------------------------------------------------------------
// Profile
// -----------------------------------------------------------------------------

void AppController::onChangeProfileTriggered() {
    if (!editProfileDialog) {
        editProfileDialog = new EditProfileDialog(currentUser_, *socketManager, mainWindow);
        connect(editProfileDialog, &QDialog::destroyed, this, [this]() {
            editProfileDialog = nullptr;
        });
    }
    editProfileDialog->show();
    editProfileDialog->raise();
    editProfileDialog->activateWindow();
}

void AppController::sendMessageEdit(
    const QString& messageId,
    const QString& channelId,
    const QString& newContent)
{
    if (!socketManager->isConnected()) return;

    // Re-encrypt with NCCrypt before sending
    uint32_t key = messageController->getChannelKey(channelId);
    NCCrypt crypt(key);
    QString encrypted = QString::fromStdString(crypt.msgEncrypt(newContent.toStdString()));

    QJsonObject obj;
    obj["messageId"] = messageId;
    obj["channelId"] = channelId;
    obj["content"]   = encrypted;

    socketManager->sendSecureRequest(
        MAGIC_MSG_EDIT,
        QJsonDocument(obj).toJson(QJsonDocument::Compact)
    );
}

void AppController::sendMessageDelete(
    const QString& messageId,
    const QString& channelId)
{
    if (!socketManager->isConnected()) return;

    QJsonObject obj;
    obj["messageId"] = messageId;
    obj["channelId"] = channelId;

    socketManager->sendSecureRequest(
        MAGIC_MSG_DELETE,
        QJsonDocument(obj).toJson(QJsonDocument::Compact)
    );
}

void AppController::requestMoreMessages() {
    if (!socketManager->isConnected() || currentChannelId_ == 0) return;

    QString oldest = uiController->getMessageModel()->oldestMessageId();
    if (oldest.isEmpty()) return;

    QJsonObject req;
    req["channelId"] = QString::number(currentChannelId_);
    req["before"]    = oldest;
    req["limit"]     = 50;

    socketManager->sendSecureRequest(
        MAGIC_CHANNEL_HISTORY,
        QJsonDocument(req).toJson(QJsonDocument::Compact)
    );
}

// -----------------------------------------------------------------------------
// Private helpers
// -----------------------------------------------------------------------------

void AppController::loadMessagesForChannel(uint64_t channelId) {
    if (!socketManager->isConnected()) return;

    QJsonObject req;
    req["channelId"] = QString::number(channelId);
    socketManager->sendSecureRequest(
        MAGIC_CHANNEL_HISTORY,
        QJsonDocument(req).toJson(QJsonDocument::Compact),
        LAYER_AEAD
    );
}

void AppController::resetToNoChannelState() {
    cancelMessageEdit();
    clearTypingIndicators();
    currentChannelId_ = 0;
    uiController->getMessageModel()->clear();
    ui->listMessages->viewport()->update();
    ui->inputMessage->setEnabled(false);
    ui->inputMessage->setPlaceholderText(
        QCoreApplication::translate("AppController", "placeholder.messageInputNoChannel.text")
    );
}

void AppController::beginMessageEdit(const QModelIndex& index) {
    if (!index.isValid()) return;
    if (index.data(UiMessageModel::DeletedRole).toBool()) return;

    editingMessageId_ = index.data(UiMessageModel::MessageIdRole).toString();
    editingChannelId_ = QString::number(currentChannelId_);
    isEditingMessage_ = true;

    auto* dyn = qobject_cast<DynQTextEdit*>(ui->inputMessage);
    if (dyn)
        dyn->setEditingIndicatorVisible(true);   // moved up: banner state set before content loads

    ui->inputMessage->setPlainText(index.data(UiMessageModel::ContentRole).toString());

    QTextCursor cursor = ui->inputMessage->textCursor();
    cursor.movePosition(QTextCursor::End);
    ui->inputMessage->setTextCursor(cursor);
    ui->inputMessage->setFocus();
}

void AppController::cancelMessageEdit() {
    if (!isEditingMessage_) return;
    isEditingMessage_ = false;
    editingMessageId_.clear();
    editingChannelId_.clear();
    ui->inputMessage->clear();

    if (auto* dyn = qobject_cast<DynQTextEdit*>(ui->inputMessage))
        dyn->setEditingIndicatorVisible(false);
}

void AppController::sendUserManagementAction(const QString &action, const QString &userId) {
    socketManager->sendUserManagementAction(action, userId);
}

void AppController::populateServerList() {
    serverListModel->refresh();
    restoreServerSelection();
}

QString AppController::selectedServerId() const {
    QModelIndex idx = ui->serverListView->currentIndex();
    return idx.isValid() ? idx.data(ServerListModel::IdRole).toString() : QString();
}

void AppController::onServerContextMenuRequested(const QPoint& pos) {
    QModelIndex idx = ui->serverListView->indexAt(pos);
    if (!idx.isValid()) return;

    const QString serverId   = idx.data(ServerListModel::IdRole).toString();
    const QString serverName = idx.data(ServerListModel::NameRole).toString();

    QMenu menu(mainWindow);
    QAction* retrustAction = menu.addAction(
        QCoreApplication::translate("AppController", "contextAction.clearTrust.text")
    );
    QAction* removeAction  = menu.addAction(
        QCoreApplication::translate("AppController", "contextAction.removeServer.text")
    );

    QAction* chosen = menu.exec(ui->serverListView->viewport()->mapToGlobal(pos));

    if (chosen == removeAction) {
        auto reply = QMessageBox::question(
            mainWindow,
            QCoreApplication::translate("AppController", "messageBox.removeServer.title"),
            QCoreApplication::translate("AppController", "messageBox.removeServer.body")
                .arg(serverName)
        );
        if (reply == QMessageBox::Yes) {
            serverManager.remove(serverId);
            socketManager->forgetServerIdentity(serverId);
            populateServerList();
        }
    } else if (chosen == retrustAction) {
        auto reply = QMessageBox::question(
            mainWindow,
            QCoreApplication::translate("AppController", "messageBox.retrustServer.title"),
            QCoreApplication::translate("AppController", "messageBox.retrustServer.body")
                    .arg(serverName)
        );
        if (reply == QMessageBox::Yes) {
            socketManager->forgetServerIdentity(serverId);
            QMessageBox::information(
                mainWindow,
                QCoreApplication::translate("AppController", "messageBox.trustCleared.title"),
                QCoreApplication::translate("AppController", "messageBox.trustCleared.body")
                    .arg(serverName)
            );
        }
    }
}

void AppController::onInputTextChanged() {
    if (currentChannelId_ == 0) return;
    const QString channelIdStr = QString::number(currentChannelId_);
    const bool empty = ui->inputMessage->toPlainText().trimmed().isEmpty();

    if (empty) {
        if (amTyping_) {
            amTyping_ = false;
            socketManager->sendTypingStatus(channelIdStr, false);
        }
        if (typingIdleTimer_) typingIdleTimer_->stop();
        return;
    }

    if (!amTyping_) {
        amTyping_ =  true;
        socketManager->sendTypingStatus(channelIdStr, true);
    }

    if (!typingIdleTimer_) {
        typingIdleTimer_ = new QTimer(this);
        typingIdleTimer_->setSingleShot(true);
        connect(typingIdleTimer_, &QTimer::timeout, this, [this]() {
            if (amTyping_ && currentChannelId_ != 0) {
                amTyping_ = false;
                socketManager->sendTypingStatus(QString::number(currentChannelId_), false);
            }
        });
    }
    typingIdleTimer_->start(3000); // stop broadcasting "typing" after 3s of no keystrokes
}

void AppController::onTypingStatusChanged(const QString& channelId, const QString& username, bool isTyping) {
    if (channelId.toULongLong() != currentChannelId_) return; // only care about the active channel
    if (username == currentUser_.username()) return; // ignore self, defensive

    if (isTyping) {
        if (!remoteTypingTimers_.contains(username)) {
            auto* t = new QTimer(this);
            t->setSingleShot(true);
            connect(t, &QTimer::timeout, this, [this, username]() {
                if (auto* timer = remoteTypingTimers_.take(username))
                    timer->deleteLater();
                updateTypingIndicatorLabel();
            });
            remoteTypingTimers_.insert(username, t);
        }
        // Auto-expires if STOP is never received (e.g. the other client crashed).
        remoteTypingTimers_[username]->start(6000);
    } else {
        if (auto* timer = remoteTypingTimers_.take(username)) {
            timer->stop();
            timer->deleteLater();
        }
    }
    updateTypingIndicatorLabel();
}

void AppController::updateTypingIndicatorLabel() {
    QStringList names = remoteTypingTimers_.keys();
    names.sort();

    QString text;
    if (names.isEmpty()) {
        // leave empty
    } else if (names.size() == 1) {
        text = QString("%1 is typing...").arg(names[0]);
    } else if (names.size() == 2) {
        text = QString("%1 and %2 are typing...").arg(names[0], names[1]);
    } else {
        text = QString("Several people are typing...");
    }

    ui->lblTypingIndicator->setText(text);
    ui->lblTypingIndicator->setVisible(!text.isEmpty());
}

void AppController::clearTypingIndicators() {
    for (auto* timer : std::as_const(remoteTypingTimers_)) {
        timer->stop();
        timer->deleteLater();
    }
    remoteTypingTimers_.clear();
    updateTypingIndicatorLabel();
}

void AppController::confirmAndDeleteMessage(const QModelIndex& index) {
    QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
    QString channelId = QString::number(currentChannelId());
    auto reply = QMessageBox::question(
        mainWindow,
        QCoreApplication::translate("AppController", "messageBox.deleteMessage.title"),
        QCoreApplication::translate("AppController", "messageBox.deleteMessage.body")
    );
    if (reply == QMessageBox::Yes)
            sendMessageDelete(messageId, channelId);
}

void AppController::onServerSelectionChanged(const QModelIndex& current, const QModelIndex& previous) {
    Q_UNUSED(previous)

    if (!current.isValid()) {
        // Something invalidated the selection (model refresh, failed login, etc).
        // Put it back instead of leaving the user with nothing selected.
        if (!lastSelectedServerId_.isEmpty()) {
            restoreServerSelection();
        }
        return;
    }

    lastSelectedServerId_ = current.data(ServerListModel::IdRole).toString();

    QSettings settings;
    settings.setValue(kLastServerSettingsKey, lastSelectedServerId_);
}

void AppController::restoreServerSelection() {
    QString idToRestore = lastSelectedServerId_;

    if (idToRestore.isEmpty()) {
        QSettings settings;
        idToRestore = settings.value(kLastServerSettingsKey).toString();
    }

    if (idToRestore.isEmpty()) return;

    int row = serverListModel->rowForId(idToRestore);
    if (row >= 0) {
        ui->serverListView->setCurrentIndex(serverListModel->index(row));
        lastSelectedServerId_ = idToRestore;
    }
}

void AppController::confirmRememberedLogin() {
    if (pendingRememberFlag_) {
        persistRememberedCredentials(
            pendingRememberServerId_, pendingRememberUsername_, pendingRememberPasswordHash_
        );
    } else {
        clearRememberedCredentials();
    }
    pendingRememberUsername_.clear();
    pendingRememberPasswordHash_.clear();
    pendingRememberServerId_.clear();
}

void AppController::persistRememberedCredentials(
    const QString& serverId, const QString& username, const QString& passwordHash)
{
    QSettings settings;
    settings.setValue("auth/autoLoginEnabled", true);
    settings.setValue("auth/rememberedServerId", serverId);
    settings.setValue("auth/rememberedUsername", username);
    settings.setValue("auth/rememberedPasswordHash", passwordHash);
}

void AppController::clearRememberedCredentials() {
    QSettings settings;
    settings.remove("auth/autoLoginEnabled");
    settings.remove("auth/rememberedServerId");
    settings.remove("auth/rememberedUsername");
    settings.remove("auth/rememberedPasswordHash");
}

void AppController::tryAutoLogin() {
    if (autoLoginAttempted_) return;
    autoLoginAttempted_ = true;

    QSettings settings;
    if (!settings.value("auth/autoLoginEnabled", false).toBool()) return;

    const QString serverId     = settings.value("auth/rememberedServerId").toString();
    const QString username     = settings.value("auth/rememberedUsername").toString();
    const QString passwordHash = settings.value("auth/rememberedPasswordHash").toString();

    if (serverId.isEmpty() || username.isEmpty() || passwordHash.isEmpty()) return;

    model::SavedServer server;
    if (!serverManager.find(serverId, server)) return; // server was removed since, can't auto-login

    ui->chkAutoLogin->setChecked(true);
    ui->inputUname->setText(username); // cosmetic, so the field isn't blank if this silently fails

    pendingRememberFlag_         = true;
    pendingRememberUsername_     = username;
    pendingRememberPasswordHash_ = passwordHash;
    pendingRememberServerId_     = serverId;

    socketManager->connectAndAuthenticate(
        server.id, server.host, server.port,
        network::PostHandshakeAction::Login,
        username,
        passwordHash
    );
}

void AppController::ensureDmIdentity(const QString& accountId, bool isNewAccount) {
    QString password = pendingPlaintextPassword_;
    pendingPlaintextPassword_.fill(QChar(u'0'));
    pendingPlaintextPassword_.clear();

    if (accountId.isEmpty() || password.isEmpty()) return;

    if (!isNewAccount) {
        std::string passwordHash = hashPassword(password.toStdString());
        password = QString::fromStdString(passwordHash);
    }

    try {
        bool isFirstTimeIdentity = !DmIdentityService::exists(accountId);

        DmIdentityService::Identity identity = isFirstTimeIdentity
            ? DmIdentityService::generateAndStore(accountId, password)
            : DmIdentityService::load(accountId, password);

        dmDhPublicKey_    = identity.dhPublicKey;
        dmDhPrivateKey_   = identity.dhPrivateKey;
        dmSignPublicKey_  = identity.signPublicKey;
        dmSignPrivateKey_ = identity.signPrivateKey;
        dmAccountId_        = accountId;
        dmStoragePassword_  = password;

        socketManager->uploadDmIdentityKeys(
            QString::fromLatin1(dmDhPublicKey_.toHex()), dmSignPublicKey_
        );

        ensurePrekeys(accountId, password, isFirstTimeIdentity);
    } catch (const std::exception& e) {
        qWarning() << "DM identity setup failed:" << e.what();
    }
}

void AppController::ensurePrekeys(const QString& accountId, const QString& password, bool isFirstTimeIdentity) {
    try {
        if (isFirstTimeIdentity || !PrekeyService::exists(accountId)) {
            dmPrekeyBundle_.currentSpk     = PrekeyService::generateSignedPrekey(dmSignPrivateKey_);
            dmPrekeyBundle_.oneTimePrekeys = PrekeyService::generateOneTimePrekeys();
        } else {
            dmPrekeyBundle_ = PrekeyService::load(accountId, password);
            if (PrekeyService::needsRotation(dmPrekeyBundle_.currentSpk)) {
                dmPrekeyBundle_.previousSpk = dmPrekeyBundle_.currentSpk;
                dmPrekeyBundle_.currentSpk  = PrekeyService::generateSignedPrekey(dmSignPrivateKey_);
            }
        }

        PrekeyService::store(accountId, password, dmPrekeyBundle_);
        socketManager->uploadPrekeys(dmPrekeyBundle_.currentSpk, dmPrekeyBundle_.oneTimePrekeys);
    } catch (const std::exception& e) {
        qWarning() << "Prekey setup failed:" << e.what();
    }
}

void AppController::startDmHandshake(const QString& targetUserId) {   // was targetAccountId
    if (targetUserId.isEmpty() || targetUserId == QString::number(currentUser_.userId())) return;

    QString displayName = usernameForUserId(targetUserId);
    dmConversationsModel->upsertConversation(targetUserId, displayName);
    switchToDmConversation(targetUserId);

    socketManager->requestPrekeyBundle(targetUserId);
}

void AppController::onPrekeyBundleReceived(
    const QString& userId, const QByteArray& dhPublicKey,
    const QByteArray& signPublicKey, const QByteArray& spkPublicKey,
    const QByteArray& spkSignature, qint64 spkKeyId,
    bool hasOpk, const QByteArray& opkPublicKey, qint64 opkKeyId,
    qint64 timestampMs, const QByteArray& serverSignature)
{
    QByteArray serverKey = socketManager->currentServerIdentityKey();
    if (serverKey.isEmpty()) {
        qWarning() << "No pinned server key, refusing prekey bundle for" << userId;
        return;
    }

    try {
        DmHandshakeService::verifyBundle(
            serverKey, userId.toUtf8(),
            dhPublicKey, signPublicKey, spkPublicKey, spkSignature, spkKeyId,
            hasOpk, opkPublicKey, opkKeyId, timestampMs, serverSignature
        );

        DmHandshakeService::HandshakeResult result = DmHandshakeService::initiateHandshake(
            dmDhPrivateKey_, dhPublicKey, spkPublicKey, hasOpk, opkPublicKey
        );

        DmSessionStore::store(dmAccountId_, userId, dmStoragePassword_, result.sessionKey);

        bool ownHistoryPref = DmHistoryStore::historyEnabled(dmAccountId_, userId);
        socketManager->sendHandshakeInit(userId, result.ephemeralPublicKey, spkKeyId, hasOpk, opkKeyId, ownHistoryPref);

        QString displayName = usernameForUserId(userId);
        dmConversationsModel->upsertConversation(userId, displayName);

        qInfo() << "DM session established (initiator) with" << userId;
    } catch (const std::exception& e) {
        qWarning() << "Handshake with" << userId << "failed:" << e.what();
    }
}

void AppController::onHandshakeInitReceived(
    const QString& fromUserId, const QByteArray& ephemeralPublicKey,
    qint64 spkKeyId, bool hasOpk, qint64 opkKeyId, bool historyHint)
{
    pendingIncomingHandshakes_[fromUserId] = { ephemeralPublicKey, spkKeyId, hasOpk, opkKeyId, historyHint };
    socketManager->requestDmIdentity(fromUserId);
}

void AppController::onDmIdentityReceived(
    const QString& userId, const QByteArray& dhPublicKey,
    const QByteArray& signPublicKey, qint64 timestampMs, const QByteArray& serverSignature)
{
    if (!pendingIncomingHandshakes_.contains(userId)) return;

    QByteArray serverKey = socketManager->currentServerIdentityKey();
    if (serverKey.isEmpty()) {
        qWarning() << "No pinned server key, refusing identity response for" << userId;
        pendingIncomingHandshakes_.remove(userId);
        return;
    }

    QByteArray payload = userId.toUtf8() + dhPublicKey + signPublicKey + QByteArray::number(timestampMs);
    if (crypto_sign_verify_detached(
            reinterpret_cast<const unsigned char*>(serverSignature.constData()),
            reinterpret_cast<const unsigned char*>(payload.constData()), payload.size(),
            reinterpret_cast<const unsigned char*>(serverKey.constData())
        ) != 0) {
        qWarning() << "Server signature invalid on identity response for" << userId;
        pendingIncomingHandshakes_.remove(userId);
        return;
    }

    PendingHandshake p = pendingIncomingHandshakes_.take(userId);

    QByteArray spkPriv;
    if (dmPrekeyBundle_.currentSpk.keyId == p.spkKeyId) {
        spkPriv = dmPrekeyBundle_.currentSpk.privateKey;
    } else if (dmPrekeyBundle_.previousSpk.keyId == p.spkKeyId) {
        spkPriv = dmPrekeyBundle_.previousSpk.privateKey;
    } else {
        qWarning() << "Handshake from" << userId << "references unknown SPK id" << p.spkKeyId;
        return;
    }

    QByteArray opkPriv;
    if (p.hasOpk) {
        for (const auto& opk : dmPrekeyBundle_.oneTimePrekeys) {
            if (opk.keyId == p.opkKeyId) { opkPriv = opk.privateKey; break; }
        }
        if (opkPriv.isEmpty()) {
            qWarning() << "Handshake from" << userId << "references unknown/consumed OPK id" << p.opkKeyId;
            return;
        }
    }

    try {
        QByteArray sessionKey = DmHandshakeService::completeAsResponder(
            dmDhPrivateKey_, spkPriv, opkPriv, dhPublicKey, p.ephemeralPublicKey
        );

        DmSessionStore::store(dmAccountId_, userId, dmStoragePassword_, sessionKey);

        if (p.hasOpk) {
            PrekeyService::consumeOneTimePrekey(dmPrekeyBundle_, p.opkKeyId);
            PrekeyService::store(dmAccountId_, dmStoragePassword_, dmPrekeyBundle_);
        }

        bool ownHistoryPref = DmHistoryStore::historyEnabled(dmAccountId_, userId);
        if (ownHistoryPref != p.historyHint) {
            emit dmHistoryPreferenceSuggested(userId, p.historyHint);
        }

        QString displayName = usernameForUserId(userId);
        dmConversationsModel->upsertConversation(userId, displayName);

        qInfo() << "DM session established (responder) with" << userId;
    } catch (const std::exception& e) {
        qWarning() << "Failed to complete handshake from" << userId << ":" << e.what();
    }
}

void AppController::onPrekeyCountReceived(int count) {
    static constexpr int kReplenishThreshold = 20;
    if (count >= kReplenishThreshold || dmAccountId_.isEmpty() || dmStoragePassword_.isEmpty()) return;

    auto fresh = PrekeyService::generateOneTimePrekeys(PrekeyService::kOpkBatchSize - count);
    dmPrekeyBundle_.oneTimePrekeys += fresh;
    PrekeyService::store(dmAccountId_, dmStoragePassword_, dmPrekeyBundle_);
    socketManager->uploadPrekeys(dmPrekeyBundle_.currentSpk, fresh);
}

void AppController::sendDmMessage(const QString& toUserId, const QString& plaintext) {
    if (toUserId.isEmpty() || plaintext.isEmpty() || dmAccountId_.isEmpty()) return;

    QString ownUserId = QString::number(currentUser_.userId());

    try {
        QByteArray sessionKey = DmSessionStore::load(dmAccountId_, toUserId, dmStoragePassword_);
        qint64 timestampMs = QDateTime::currentMSecsSinceEpoch();

        DmMessageCrypto::Encrypted enc = DmMessageCrypto::encrypt(
            sessionKey, plaintext, ownUserId, toUserId, timestampMs
        );
        sodium_memzero(sessionKey.data(), sessionKey.size());

        socketManager->sendDmMessage(toUserId, enc.ciphertext, enc.nonce, timestampMs);

        DmHistoryStore::appendMessage(dmAccountId_, toUserId, dmStoragePassword_,
            { ownUserId, toUserId, plaintext, timestampMs });

        dmConversationsModel->setLastMessagePreview(toUserId, plaintext.left(60), false);

        if (toUserId == currentDmPeerId_) {
            Message msg(currentUser_.username(), plaintext, QDateTime::fromMSecsSinceEpoch(timestampMs));
            msg.setId(QString::number(timestampMs));
            msg.setUserId(currentUser_.userId());
            uiController->getMessageModel()->addMessage(msg);
        }
    } catch (const std::exception& e) {
        qWarning() << "Failed to send DM to" << toUserId << ":" << e.what();
    }
}

void AppController::onDmMessageReceived(
    const QString& fromUserId, const QByteArray& ciphertext,
    const QByteArray& nonce, qint64 timestampMs)
{
    if (dmAccountId_.isEmpty()) return;

    try {
        QByteArray sessionKey = DmSessionStore::load(dmAccountId_, fromUserId, dmStoragePassword_);
        QString plaintext = DmMessageCrypto::decrypt(
            sessionKey, ciphertext, nonce,
            fromUserId, QString::number(currentUser_.userId()), timestampMs
        );
        sodium_memzero(sessionKey.data(), sessionKey.size());

        DmHistoryStore::appendMessage(dmAccountId_, fromUserId, dmStoragePassword_,
            { fromUserId, QString::number(currentUser_.userId()), plaintext, timestampMs });

        QString displayName = usernameForUserId(fromUserId);
        dmConversationsModel->upsertConversation(fromUserId, displayName);

        bool isActive = (fromUserId == currentDmPeerId_);
        dmConversationsModel->setLastMessagePreview(fromUserId, plaintext.left(60), !isActive);

        if (isActive) {
            Message msg(displayName, plaintext, QDateTime::fromMSecsSinceEpoch(timestampMs));
            msg.setId(QString::number(timestampMs));
            msg.setUserId(fromUserId.toULongLong());
            uiController->getMessageModel()->addMessage(msg);
        }
    } catch (const std::exception& e) {
        qWarning() << "Failed to decrypt DM from" << fromUserId << ":" << e.what();
    }
}

void AppController::switchToDmConversation(const QString& peerUserId) {
    if (peerUserId.isEmpty() || peerUserId == currentDmPeerId_) return;

    cancelMessageEdit();
    clearTypingIndicators();
    ui->channelTree->clearSelection();

    currentChannelId_ = 0;
    currentDmPeerId_  = peerUserId;
    messageController->setCurrentChannelId(QString());

    ui->inputMessage->setEnabled(true);
    ui->inputMessage->setPlaceholderText(
        QCoreApplication::translate("AppController", "placeholder.messageInput.text")
    );

    dmConversationsModel->clearUnread(peerUserId);
    uiController->getMessageModel()->clear();

    try {
        auto history = DmHistoryStore::load(dmAccountId_, peerUserId, dmStoragePassword_);
        QString ownUserId = QString::number(currentUser_.userId());

        QList<Message> messages;
        for (const auto& m : history) {
            bool outgoing = (m.fromUserId == ownUserId);
            QString displayName = outgoing ? currentUser_.username() : usernameForUserId(peerUserId);

            Message msg(displayName, m.plaintext, QDateTime::fromMSecsSinceEpoch(m.timestampMs));
            msg.setId(QString::number(m.timestampMs));
            msg.setUserId(outgoing ? currentUser_.userId() : peerUserId.toULongLong());
            messages.push_back(msg);
        }
        uiController->getMessageModel()->setMessages(messages);
    } catch (const std::exception& e) {
        qWarning() << "Failed to load DM history with" << peerUserId << ":" << e.what();
    }
}

QString AppController::usernameForUserId(const QString& userId) {
    auto* model = uiController->getUsersTreeModel();
    for (int cat = 0; cat < model->rowCount(); ++cat) {
        QStandardItem* category = model->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* userItem = category->child(row);
            if (userItem->data(UsersTreeModel::UserIdRole).toString() == userId)
                return userItem->data(UsersTreeModel::UsernameRole).toString();
        }
    }
    return userId;
}