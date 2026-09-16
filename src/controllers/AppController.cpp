#include "AppController.h"

#include "src/session/ClientSession.h"
#include "src/ui/prompts/IUserPrompts.h"

#include <memory>

#include "ui_mainwindow.h"
#include "src/utils/AuthUtils.h"
#include "src/ui/components/dialogs/RegisterDialog.h"
#include "src/ui/components/dialogs/RecoveryDialog.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/dialogs/ChannelManagerDialog.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QDebug>
#include <QFileDialog>
#include <QInputDialog>
#include <QScrollBar>
#include <QTextCursor>

#include "src/ui/components/delegates/ServerCardDelegate.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/utils/NCCrypt.h"


using synapsys::controller::AppController;

AppController::AppController(
    Ui::MainWindow*    ui,
    UiController*      uiController,
    i18n::TranslationManager* translationManager,
    MessageController* messageController,
    SocketManager*     socketManager,
    session::ClientSession* session,
    ui::IUserPrompts*  prompts,
    QMainWindow*       mainWindow,
    QObject*           parent
)
    : QObject(parent),
      ui(ui),
      uiController(uiController),
      translationManager(translationManager),
      messageController(messageController),
      socketManager(socketManager),
      session_(session),
      prompts_(prompts),
      mainWindow(mainWindow)
{
    Q_ASSERT(session_);
    Q_ASSERT(prompts_);

    serverListModel = new ServerListModel(serverManager, this);

    dmIdentityController_ = new DmIdentityController(session_, messageController, socketManager, this);
    dmSessionController_  = new DmSessionController(session_, messageController, uiController, socketManager,
                                                      dmIdentityController_, prompts_, ui, this);
    dmMessageController_  = new DmMessageController(session_, messageController, uiController, socketManager, prompts_, this);
    dmConversationController_ = new DmConversationController(session_, messageController, uiController, ui, this);
}

// -----------------------------------------------------------------------------
// Signals
// -----------------------------------------------------------------------------
void AppController::connectSignals() {
    // --- Authentication & session lifecycle ---------------------------------
    connect(uiController, &UiController::loginButtonClicked,
            this, &AppController::handleLogin);
    connect(uiController, &UiController::registerButtonClicked,
            this, &AppController::openRegisterDialog);
    connect(uiController, &UiController::disconnectActionTriggered,
            this, &AppController::disconnectFromServer);
    connect(uiController, &UiController::editProfileActionTriggered,
            this, &AppController::onChangeProfileTriggered);

    connect(messageController, &MessageController::loginSuccessful,
        this, [this](const User& user) {
            confirmRememberedLogin();
            dmIdentityController_->ensureDmIdentity(user.accountId(), pendingPlaintextPassword_, false);
            pendingPlaintextPassword_.fill(QChar(u'0'));
            pendingPlaintextPassword_.clear();
        });
    connect(messageController, &MessageController::registerSuccessful,
        this, [this](const User& user, const QString& accountId) {
            Q_UNUSED(user);
            dmIdentityController_->ensureDmIdentity(accountId, pendingPlaintextPassword_, true);
            pendingPlaintextPassword_.fill(QChar(u'0'));
            pendingPlaintextPassword_.clear();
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

    // --- Channels & messaging -------------------------------------------------
    connect(uiController, &UiController::requestChannelUpdate,
            this, &AppController::handleChannelsUpdate);
    connect(uiController, &UiController::emojiSelected,
            this, [this](const QString& glyph) {
                ui->inputMessage->insertEmoji(glyph);
            });
    connect(uiController, &UiController::requestUserManagementAction,
            this, &AppController::sendUserManagementAction);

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
    connect(ui->inputMessage, &QTextEdit::textChanged, this, &AppController::onInputTextChanged);

    connect(ui->channelTree->selectionModel(),
            &QItemSelectionModel::currentChanged,
            this, &AppController::onChannelSelected);

    connect(ui->listMessages->verticalScrollBar(), &QScrollBar::valueChanged,
        this, [this](int value) {
            if (value == ui->listMessages->verticalScrollBar()->minimum()) {
                this->requestMoreMessages();
            }
        });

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

    // --- Bulk message select / delete / move ------------------------------------
    connect(uiController, &UiController::bulkDeleteMessagesRequested,
        this, &AppController::handleBulkDeleteMessages);
    connect(uiController, &UiController::bulkMoveMessagesRequested,
        this, &AppController::handleBulkMoveMessages);
    connect(messageController, &MessageController::bulkMessagesChanged,
    this, [this](const QString& channelId) {
        if (!channelId.isEmpty() && channelId.toULongLong() == session_->currentChannelId()) {
            uiController->getMessageModel()->clear();
            loadMessagesForChannel(session_->currentChannelId());
        }
    });

    // --- Server list & connectivity --------------------------------------------
    ui->serverListView->setModel(serverListModel);
    ui->serverListView->setItemDelegate(new ServerCardDelegate(ui->serverListView));

    connect(ui->serverListView->selectionModel(), &QItemSelectionModel::currentChanged,
        this, &AppController::onServerSelectionChanged);
    connect(ui->serverListView, &QListView::customContextMenuRequested,
        this, &AppController::onServerContextMenuRequested);

    connect(ui->btnRecover, &QPushButton::clicked,
            this, &AppController::openRecoveryDialog);

    connect(ui->btnAddServer, &QPushButton::clicked, this, [this]() {
        ui::AddServerDialog dialog(mainWindow);
        if (dialog.exec() != QDialog::Accepted) return;
        if (dialog.host().isEmpty()) return;

        for (const auto& s : serverManager.servers()) {
            if (s.host == dialog.host() && s.port == dialog.port()) {
                prompts_->info(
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
            const bool trusted = prompts_->confirmNewServerIdentity(serverName, fingerprint);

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
            prompts_->error(
                QCoreApplication::translate("AppController", "messageBox.serverIdentityChanged.title"),
                QCoreApplication::translate("AppController", "messageBox.serverIdentityChanged.body")
                    .arg(serverId).arg(oldFp).arg(newFp)
            );
        });

    connect(socketManager, &SocketManager::serverIconUpdated, this, [this](const QString& serverId, const QString& iconBase64) {
        serverManager.setIcon(serverId, iconBase64);
        populateServerList();
    });

    // --- Direct Messages: cross-controller wiring -------------------------------
    connect(uiController, &UiController::requestStartDm,
        dmSessionController_, &DmSessionController::requestStartDm);

    connect(dmSessionController_, &DmSessionController::conversationUpsertRequested,
        dmConversationController_, &DmConversationController::onConversationUpsertRequested);
    connect(dmSessionController_, &DmSessionController::conversationSessionStateChanged,
        dmConversationController_, &DmConversationController::onConversationSessionStateChanged);
    connect(dmSessionController_, &DmSessionController::conversationRemoved,
        dmConversationController_, &DmConversationController::onConversationRemoved);
    connect(dmSessionController_, &DmSessionController::conversationDismissed,
        dmConversationController_, &DmConversationController::onConversationDismissed);
    connect(dmSessionController_, &DmSessionController::conversationOpenRequested,
        this, &AppController::switchToDmConversation);
    connect(dmSessionController_, &DmSessionController::dmSessionEstablished,
        dmConversationController_, &DmConversationController::onDmSessionEstablished);

    connect(dmMessageController_, &DmMessageController::lastMessagePreviewChanged,
        dmConversationController_, &DmConversationController::onLastMessagePreviewChanged);
    connect(dmMessageController_, &DmMessageController::composerRefreshNeeded,
        dmConversationController_, &DmConversationController::onComposerRefreshNeeded);

    connect(dmConversationController_, &DmConversationController::needsChannelFallback,
        this, &AppController::switchToFirstAvailableChannel);

    connect(ui->dmConversationsView, &DmConversationsView::conversationSelected,
        this, &AppController::switchToDmConversation);

    dmIdentityController_->connectSignals();
    dmSessionController_->connectSignals();
    dmMessageController_->connectSignals();
    dmConversationController_->connectSignals();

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
        prompts_->warn(
            QCoreApplication::translate("AppController", "messageBox.missingLoginFields.title"),
            QCoreApplication::translate("AppController", "messageBox.missingLoginFields.body")
        );
        return;
    }

    const QString serverId = selectedServerId();
    model::SavedServer server;
    if (serverId.isEmpty() || !serverManager.find(serverId, server)) {
        prompts_->warn(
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
        prompts_->warn(
            QCoreApplication::translate("AppController", "messageBox.missingRegisterFields.title"),
            QCoreApplication::translate("AppController", "messageBox.missingRegisterFields.body")
        );
        return;
    }

    const QString serverId = selectedServerId();
    model::SavedServer server;
    if (serverId.isEmpty() || !serverManager.find(serverId, server)) {
        prompts_->warn(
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
        prompts_->warn(
                QCoreApplication::translate("AppController", "messageBox.messageSendErrorNotConnected.title"),
                QCoreApplication::translate("AppController", "messageBox.messageSendErrorNotConnected.body")
            );
        return;
    }

    const QString content = ui->inputMessage->toPlainText().trimmed();
    if (content.isEmpty()) return;

    if (isEditingMessage_) {
        if (!session_->currentDmPeerId().isEmpty()) {
            dmMessageController_->sendDmMessageEdit(session_->currentDmPeerId(), editingMessageId_, content);
        } else {
            sendMessageEdit(editingMessageId_, editingChannelId_, content);
        }
        cancelMessageEdit();
        return;
    }

    if (!session_->currentDmPeerId().isEmpty()) {
        dmMessageController_->sendDmMessage(session_->currentDmPeerId(), content);
        ui->inputMessage->clear();
        return;
    }

    if (session_->currentChannelId() == 0) {
        prompts_->info(
            "No channel",
            "Please select a channel first."
        );
        return;
    }

    socketManager->sendMessage(
        Message(session_->user().username(), content, QString::number(session_->currentChannelId()))
    );

    if (amTyping_) {
        amTyping_ = false;
        socketManager->sendTypingStatus(QString::number(session_->currentChannelId()), false);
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

    dmIdentityController_->clearLocalPrekeys();
    dmSessionController_->clearPendingRequests();
    dmConversationController_->model()->removeRows(0, dmConversationController_->model()->rowCount());

    socketManager->disconnectFromServer();
    uiController->getMessageModel()->clear();

    // Drops user, channel, DM peer, ephemeral caches/dividers, pending DM
    // modes, and scrubs the DM identity + storage password.
    session_->clear();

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

    session_->setCurrentDmPeerId(QString());
    ui->dmConversationsView->clearSelection();

    dynamic_cast<UiMessageDelegate*>(ui->listMessages->itemDelegate())->setDmContext(false);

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
    if (newId == 0 || newId == session_->currentChannelId()) return;

    session_->setCurrentChannelId(newId);
    clearTypingIndicators();
    ui->inputMessage->setEnabled(true);
    ui->inputMessage->setPlaceholderText(
        QCoreApplication::translate("AppController", "placeholder.messageInput.text")
    );
    messageController->setCurrentChannelId(QString::number(session_->currentChannelId()));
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
        editProfileDialog = new EditProfileDialog(session_->user(), *socketManager, mainWindow);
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
    if (!socketManager->isConnected() || session_->currentChannelId() == 0) return;

    QString oldest = uiController->getMessageModel()->oldestMessageId();
    if (oldest.isEmpty()) return;

    QJsonObject req;
    req["channelId"] = QString::number(session_->currentChannelId());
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
    session_->setCurrentChannelId(0);
    uiController->getMessageModel()->clear();
    ui->listMessages->viewport()->update();
    ui->inputMessage->setEnabled(false);
    dynamic_cast<UiMessageDelegate*>(ui->listMessages->itemDelegate())->setDmContext(false);
    ui->inputMessage->setPlaceholderText(
        QCoreApplication::translate("AppController", "placeholder.messageInputNoChannel.text")
    );
}

void AppController::beginMessageEdit(const QModelIndex& index) {
    if (!index.isValid()) return;
    if (index.data(UiMessageModel::DeletedRole).toBool()) return;

    editingMessageId_ = index.data(UiMessageModel::MessageIdRole).toString();
    editingChannelId_ = QString::number(session_->currentChannelId());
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
        const bool confirmed = prompts_->confirm(
            QCoreApplication::translate("AppController", "messageBox.removeServer.title"),
            QCoreApplication::translate("AppController", "messageBox.removeServer.body")
                .arg(serverName)
        );
        if (confirmed) {
            serverManager.remove(serverId);
            socketManager->forgetServerIdentity(serverId);
            populateServerList();
        }
    } else if (chosen == retrustAction) {
        const bool confirmed = prompts_->confirm(
            QCoreApplication::translate("AppController", "messageBox.retrustServer.title"),
            QCoreApplication::translate("AppController", "messageBox.retrustServer.body")
                .arg(serverName)
        );
        if (confirmed) {
            socketManager->forgetServerIdentity(serverId);
            prompts_->info(
                QCoreApplication::translate("AppController", "messageBox.trustCleared.title"),
                QCoreApplication::translate("AppController", "messageBox.trustCleared.body")
                    .arg(serverName)
            );
        }
    }
}

void AppController::onInputTextChanged() {
    if (session_->currentChannelId() == 0) return;
    const QString channelIdStr = QString::number(session_->currentChannelId());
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
            if (amTyping_ && session_->currentChannelId() != 0) {
                amTyping_ = false;
                socketManager->sendTypingStatus(QString::number(session_->currentChannelId()), false);
            }
        });
    }
    typingIdleTimer_->start(3000); // stop broadcasting "typing" after 3s of no keystrokes
}

void AppController::onTypingStatusChanged(const QString& channelId, const QString& username, bool isTyping) {
    if (channelId.toULongLong() != session_->currentChannelId()) return; // only care about the active channel
    if (username == session_->user().username()) return; // ignore self, defensive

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
    if (!prompts_->confirm(
            QCoreApplication::translate("AppController", "messageBox.deleteMessage.title"),
            QCoreApplication::translate("AppController", "messageBox.deleteMessage.body"))) {
        return;
    }

    if (!session_->currentDmPeerId().isEmpty())
        dmMessageController_->sendDmMessageDelete(session_->currentDmPeerId(), messageId);
    else
        sendMessageDelete(messageId, QString::number(session_->currentChannelId()));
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

void AppController::switchToDmConversation(const QString& peerUserId) {
    cancelMessageEdit();
    clearTypingIndicators();
    dmConversationController_->switchToDmConversation(peerUserId);
}

void AppController::switchToFirstAvailableChannel() {
    auto* model = uiController->getChannelModel();
    for (int cat = 0; cat < model->rowCount(); ++cat) {
        QStandardItem* category = model->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* channelItem = category->child(row);
            QVariant idData = channelItem->data(PersistentIdRole);
            if (!idData.isValid()) continue;

            QString idStr = idData.userType() == QMetaType::QString
                ? idData.toString() : QString::number(idData.toULongLong());
            if (idStr.isEmpty() || idStr.startsWith("temp-") || idStr == "0") continue;

            QModelIndex idx = channelItem->index();
            ui->channelTree->setCurrentIndex(idx);
            onChannelSelected(idx, QModelIndex());
            return;
        }
    }
    // No channels at all — DM view just stays cleared, nothing to switch to.
}

void AppController::handleBulkDeleteMessages(const QStringList& messageIds) {
    if (messageIds.isEmpty() || session_->currentChannelId() == 0) return;
    QJsonObject obj;
    obj["channelId"] = QString::number(session_->currentChannelId());
    QJsonArray idsArray;
    for (const auto& id : messageIds) idsArray.append(id);
    obj["messageIds"] = idsArray;
    socketManager->sendSecureRequest(MAGIC_MSG_BULK_DELETE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void AppController::handleBulkMoveMessages(const QStringList& messageIds, const QString& targetChannelId) {
    if (messageIds.isEmpty() || targetChannelId.isEmpty() || session_->currentChannelId() == 0) return;

    uint32_t targetKey = messageController->getChannelKey(targetChannelId);
    NCCrypt crypt(targetKey);

    auto* model = uiController->getMessageModel();
    QJsonArray itemsArray;

    for (const auto& id : messageIds) {
        for (int row = 0; row < model->rowCount(); ++row) {
            QModelIndex idx = model->index(row);
            if (idx.data(UiMessageModel::MessageIdRole).toString() != id) continue;
            if (idx.data(UiMessageModel::DeletedRole).toBool()) break; // nothing to re-encrypt, skip

            QString plaintext = idx.data(UiMessageModel::ContentRole).toString();
            QString reEncrypted = QString::fromStdString(crypt.msgEncrypt(plaintext.toStdString()));

            QJsonObject item;
            item["messageId"] = id;
            item["content"]   = reEncrypted;
            itemsArray.append(item);
            break;
        }
    }

    if (itemsArray.isEmpty()) return;

    QJsonObject obj;
    obj["targetChannelId"] = targetChannelId;
    obj["items"] = itemsArray;
    socketManager->sendSecureRequest(MAGIC_MSG_BULK_MOVE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}