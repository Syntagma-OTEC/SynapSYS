#include "EventController.h"
#include "src/ui/components/dialogs/RemoveDeviceDialog.h"
#include "ui_chatPage.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/LoginPage.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/Sidebar/ServerHeader.h"
#include "src/model/ChannelType.h"
#include "src/ui/pages/login/RecoveryForm.h"
#include "src/ui/pages/login/RegisterForm.h"
#include "src/ui/pages/RecoveryDetailsPage.h"
#include "src/model/ChannelType.h"
#include "src/ui/components/models/UiMessageModel.h"
#include <QSettings>
#include <QSignalBlocker>
#include <QDebug>
#include <QStandardItem>

#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/utils/AttachmentFiles.h"
#include "src/shared/NCCrypt.h"
#include "src/utils/TextSanitize.h"
#include "src/session/ClientSession.h"
#include "src/network/LocalVault.h"
#include "src/ui/prompts/IUserPrompts.h"


using synapsys::controller::EventController;

namespace {
    /** @brief The longest channel or category name the server takes, in characters. */
    constexpr int kMaxChannelName = 100;

    /**
     * @brief What a server says in a message box, as it may be shown there.
     *
     * One line, nothing invisible, and short enough that the box stays a
     * box: the server could otherwise write a page of its own into it.
     */
    QString serverWords(const QString& text) {
        return synapsys::text::leftCodePoints(synapsys::text::withoutControls(text).trimmed(), 300);
    }
}

EventController::EventController(
    Ui::ChatPage* ui,
    UiController* uiController,
    MessageController* messageController,
    SocketManager* socketManager,
    session::ClientSession* session,
    ui::IUserPrompts* prompts,
    QMainWindow* mainWindow,
    QObject* parent
) :
    QObject(parent),
    ui(ui),
    uiController(uiController),
    messageController(messageController),
    socketManager(socketManager),
    session_(session),
    prompts_(prompts),
    mainWindow(mainWindow)
{
    Q_ASSERT(session_);
    Q_ASSERT(prompts_);
}

void EventController::connectSignals() {
    connect(messageController, &MessageController::loginSuccessful,
            this, &EventController::onLoginSuccessful);

    // Remembered on this device, for the next login to open again. Only a
    // channel: leaving one for a conversation keeps it as the last one.
    connect(session_, &session::ClientSession::currentChannelChanged, this, [this](quint64 channelId) {
        const QString key = lastChannelKey();
        if (channelId != 0 && !key.isEmpty()) QSettings().setValue(key, QString::number(channelId));
    });

    connect(messageController, &MessageController::loginFailed,
            this, &EventController::onLoginFailed);
    connect(messageController, &MessageController::registerFailed,
            this, &EventController::onRegisterFailed);
    connect(messageController, &MessageController::updateSuccessful,
            this, &EventController::onUpdateSuccessful);
    connect(messageController, &MessageController::updateFailed,
            this, &EventController::onUpdateFailed);
    connect(messageController, &MessageController::logoutReceived,
            this, &EventController::onLogoutReceived);
    connect(messageController, &MessageController::chatMessageReceived,
            this, &EventController::onChatMessageReceived);
    connect(messageController, &MessageController::channelHistoryReceived,
            this, &EventController::onChannelHistoryReceived);
    // The roster whole once per connection, then only the members that changed.
    connect(messageController, &MessageController::rosterReset, this, [this](const synapsys::model::Roster& roster) {
        uiController->getUsersTreeModel()->setRoster(roster);
        uiController->getAdminUserModel()->setRoster(roster);
        applyOwnRoleFromRoster();
    });
    connect(messageController, &MessageController::rosterChanged, this,
            [this](const QVector<synapsys::model::RosterMember>& changed, const QVector<quint64>& removed) {
        uiController->getUsersTreeModel()->applyChanges(changed, removed);
        uiController->getAdminUserModel()->applyChanges(changed, removed);
        applyOwnRoleFromRoster();
    });
    connect(messageController, &MessageController::rosterPicturesStored, this, [this](const QSet<QString>& hashes) {
        uiController->getUsersTreeModel()->picturesStored(hashes);
        uiController->getAdminUserModel()->picturesStored(hashes);
    });
    connect(messageController, &MessageController::rolesReceived,
            this, &EventController::onRolesReceived);

    connect(messageController, &MessageController::roleManageResult,
            uiController, &UiController::onRoleManageResult);
    connect(messageController, &MessageController::inviteCreated,
            uiController, &UiController::onInviteCreated);
    connect(messageController, &MessageController::inviteCreateFailed,
            uiController, &UiController::onInviteCreateFailed);
    connect(messageController, &MessageController::invitePauseReceived,
            uiController, &UiController::onInvitePauseReceived);
    connect(messageController, &MessageController::invitePauseFailed,
            uiController, &UiController::onInvitePauseFailed);
    connect(messageController, &MessageController::invitesReceived,
            uiController, &UiController::onInvitesReceived);
    connect(messageController, &MessageController::inviteRevokeFailed,
            uiController, &UiController::onInviteRevokeFailed);
    connect(messageController, &MessageController::auditLogReceived,
            uiController, &UiController::onAuditLogReceived);
    connect(messageController, &MessageController::plexusFrame,
            uiController, &UiController::onPlexusFrame);
    connect(messageController, &MessageController::imagesStored,
            uiController, &UiController::onImagesStored);

    uiController->setSession(session_);

    connect(messageController, &MessageController::avatarsNeeded,
            socketManager, &SocketManager::requestAvatars);

    connect(socketManager, &SocketManager::reconnecting,
            this, &EventController::onReconnecting);
    connect(socketManager, &SocketManager::reconnectAbandoned,
            this, &EventController::onReconnectAbandoned);
    connect(socketManager, &SocketManager::reconnectRefused,
            this, &EventController::onReconnectRefused);
    connect(messageController, &MessageController::systemMessageReceived,
            this, &EventController::onSystemMessageReceived);
    connect(messageController, &MessageController::serverBroadcastReceived,
            this, &EventController::onServerBroadcastReceived);
    connect(messageController, &MessageController::motdReceived, uiController, &UiController::setServerMotd);

    // What the server takes is also the most any file it relays can be.
    connect(messageController, &MessageController::attachmentLimitReceived,
            &utils::AttachmentFiles::instance(), &utils::AttachmentFiles::setServerMaxBytes);

    connect(messageController, &MessageController::channelMappingsReceived,
            this, &EventController::onChannelMappingsReceived);
    connect(messageController, &MessageController::channelBatchFailed,
            uiController, &UiController::onChannelBatchFailed);
    connect(messageController, &MessageController::channelsLoaded,
            this, &EventController::onChannelsLoaded);

    connect(messageController, &MessageController::recoverySuccessful,
            this, &EventController::onRecoverySuccessful);
    connect(messageController, &MessageController::recoveryFailed,
            this, &EventController::onRecoveryFailed);
    connect(socketManager, &SocketManager::backupCodesIssued,
            this, &EventController::onBackupCodesRegenerated);
    connect(messageController, &MessageController::backupCodeRegenerationFailed,
            this, &EventController::onBackupCodeRegenerationFailed);
    connect(socketManager, &SocketManager::registrationComplete,
            this, &EventController::onRegisterSuccessful);
    connect(socketManager, &SocketManager::serverUnreachable,
            this, &EventController::onServerUnreachable);

    connect(messageController, &MessageController::messageEdited,
            this, &EventController::onMessageEdited);
    connect(messageController, &MessageController::messageDeleted,
            this, &EventController::onMessageDeleted);
    connect(messageController, &MessageController::olderMessagesReceived,
            this, &EventController::onOlderMessagesReceived);
    connect(messageController, &MessageController::userManagementActionResult,
            this, &EventController::onUserManagementActionResult);
    connect(messageController, &MessageController::forcedDisconnectReceived,
            this, &EventController::onForcedDisconnectReceived);
}

// ---------------------------------------------------------------------------------

void EventController::onLoginSuccessful(const User& user) {
    // Avatars are kept per server: the same username elsewhere is someone else.
    uiController->getMessageModel()->setAvatarScope(
        synapsys::network::LocalVault::serverTag(socketManager->currentServerIdentityKey()));

    session_->setUser(user);
    session_->setCurrentChannelId(0);
    // A fresh login opens the channel last open on this server, once the
    // tree is in; a reconnect has noted its own already.
    if (channelToRestore_ == 0) {
        const QString key = lastChannelKey();
        if (!key.isEmpty()) channelToRestore_ = QSettings().value(key).toString().toULongLong();
    }

    applyIdentityToUi(user);

    uiController->getMessageModel()->clear();
    ui->listMessages->viewport()->update();
    ui->inputMessage->setEnabled(false);
    ui->inputMessage->setPlaceholderText(
        QCoreApplication::translate("EventController", "placeholder.messageInputNoChannel.text")
    );
    uiController->showChatUI();
}

void EventController::applyIdentityToUi(const User& user) {
    // UiController and the message delegate each hold their own copy of who we
    // are, so both are rewritten here: set once at login, they went on describing
    // the person we used to be after a rename or a role change.
    auto* delegate = static_cast<UiMessageDelegate*>(
        ui->listMessages->itemDelegate());
    delegate->setCurrentUsername(user.username());

    uiController->setCurrentUsername(user.username());
    uiController->setCurrentUserId(user.userId());
    uiController->getMessageModel()->setOwnUserId(static_cast<quint64>(user.userId()));
    uiController->getMessageModel()->setOwnRoles(user.roles());

    uiController->updateAdminAccess();

    // The delegate's copies are read while painting and setting them marks
    // nothing dirty, so visible rows need an explicit repaint.
    ui->listMessages->viewport()->update();
}

void EventController::onLoginFailed(const QString& error) {
    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.loginFailed.title"),
        serverWords(error)
    );
}

void EventController::onRegisterSuccessful(
    const User& user,
    const QString& accountId,
    const QStringList& backupCodes,
    const QStringList& mnemonic)
{
    // Step 2, in the login page itself: the recovery details in place of the
    // form, until Next, which goes on to signing in under the new name. It
    // waits for nobody, so the socket goes on being read meanwhile, and a
    // connection that ends does not take it away.
    uiController->showAuthUI();
    uiController->loginPage()->showRecoveryStep(user.username(), accountId, backupCodes, mnemonic);
}

void EventController::onBackupCodesRegenerated(const QStringList& backupCodes) {
    auto* page = new RecoveryDetailsPage(RecoveryDetailsPage::Occasion::NewBackupCodes, QString(), backupCodes, QStringList());

    // A device that made room for this one, or Start over (17d-3); made anew for a device's removal: the
    // removed device knew the old codes' key.
    if (const QString line = leadLine_ ? leadLine_() : QString(); !line.isEmpty())
        page->setLeadLine(line);
    else if (const QString device = removingDevice_ ? removingDevice_() : QString(); !device.isEmpty())
        page->setLeadLine(QCoreApplication::translate("EventController", "label.codesAfterDeviceRemoved").arg(device));
    else if (spentCode_ && spentCode_())
        page->setLeadLine(QCoreApplication::translate("EventController", "label.codesAfterCodeRecovery"));
    uiController->showRecoveryDetails(page);
}

void EventController::onBackupCodeRegenerationFailed(const QString& error) {
    // A removal's own pop-up says it, next to the password it was about; so does any other password step.
    if (removingDevice_ && !removingDevice_().isEmpty()) return;
    if (RemoveDeviceDialog::stepOpen()) return;

    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.backupCodeRegenFailed.title"),
        error
    );
}

void EventController::onRegisterFailed(const QString& error) {
    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.registerFailed.title"),
        error
    );
}

void EventController::onUpdateSuccessful(const User& received) {
    // The server sends back the record it stored; dropping it left the session
    // holding the old username and avatar. Who the account is stays as the
    // login said: an update changes how it looks, never which files are its.
    if (received.userId() != session_->user().userId()) {
        qWarning() << "Ignoring a profile update for an account other than the one logged in";
        return;
    }

    // Said by the page that saved it, beside its button, or by the forced
    // password page closing: no dialog of its own.
    User user = received;
    user.setAccountId(session_->user().accountId());
    session_->setUser(user);
    applyIdentityToUi(user);
}

void EventController::onUpdateFailed(const QString& error) {
    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.userProfileUpdateFailed.title"),
        error
    );
}

void EventController::onLogoutReceived(const QString& message) {
    Q_UNUSED(message)
    uiController->showAuthUI();
}

void EventController::onServerUnreachable(const QString &message) {
    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.serverUnreachable.title"),
        message
    );
}

void EventController::onChatMessageReceived(const Message& msg) {
    messageController->displayChatMessage(msg);
}

void EventController::onChannelHistoryReceived(
    const QString& channelId,
    const QVector<Message>& messages)
{
    // The list is shared with conversations: "0", "" or "007" is not the open channel.
    if (!session_->isOpenChannel(channelId)) return;

    messageController->displayChatHistory(channelId, messages);
}

void EventController::applyOwnRoleFromRoster() {
    // The roster already carries our current roles, so reading them here is
    // what makes a role taken away close the server settings before a
    // reconnect. The channel tree follows on its own: the server re-sends it.
    const qint64 ownUserId = session_->user().userId();
    if (ownUserId == 0) return;

    const auto own = messageController->roster().constFind(static_cast<quint64>(ownUserId));
    if (own == messageController->roster().constEnd()) return;

    // Our own time-out, for what the client offers and the notice in the composer.
    session_->setTimedOutUntil(own->timedOutUntil);

    const QVector<quint64>& held = own->roles;
    const QString& role = own->role;
    if (held == session_->user().roles() && (role.isEmpty() || role == session_->user().role())) return;

    User updated = session_->user();
    updated.setRoles(held);
    if (!role.isEmpty()) updated.setRole(role);
    session_->setUser(updated);
    applyIdentityToUi(updated);

    qDebug() << "Roles changed to" << held << "- server settings access updated.";
}

void EventController::onRolesReceived(const QJsonArray& roles) {
    QVector<model::RoleDef> parsed;
    for (const QJsonValue& v : roles) {
        if (!v.isObject()) continue;
        model::RoleDef r = model::RoleDef::fromJson(v.toObject());
        // Shown in pills, menus and sentences: one line, nothing invisible.
        r.name = text::displayName(r.name, model::kRoleNameMaxLength);
        if (r.id != 0) parsed.append(r);
    }

    session_->setRoles(parsed);
    uiController->getUsersTreeModel()->setRoles(parsed);
    uiController->getAdminUserModel()->setRoles(parsed);
    uiController->getMessageModel()->setRoles(parsed);
}

void EventController::onSystemMessageReceived(const QString& msg) {
    if (msg == "DISCONNECTED") {
        uiController->showAuthUI();
    } else if (msg.startsWith("ERROR ")) {
        prompts_->warn(
            QCoreApplication::translate("EventController", "messageBox.error.title"),
            serverWords(msg.mid(6))
        );
    } else {
        // What the server or its operator says to everyone, or to this
        // account: the shutdown notice, a message from the console.
        prompts_->info(
            QCoreApplication::translate("EventController", "messageBox.serverMessage.title"),
            serverWords(msg)
        );
    }
}

void EventController::onServerBroadcastReceived(const QString& msg) {
    // Where the message of the day is, in its place, as it always took it.
    uiController->chatPage()->serverHeader()->setMessage(msg);
}

void EventController::onChannelMappingsReceived(const QHash<QString, uint64_t>& mappings) {
    qDebug() << "EventController received channelMappings:" << mappings.size();

    uiController->onChannelBatchApplied(mappings);
}

void EventController::onChannelsLoaded(const QJsonArray& channelsArray) {
    // The tree now also arrives whenever an administrator changes it. Rebuilt
    // with the selection's signals held, so the channel being read stays open
    // instead of being closed and reloaded.
    const quint64 open = session_->currentChannelId();
    QSignalBlocker holdSelection(ui->channelTree->selectionModel());

    uiController->getChannelModel()->clear();

    // Names as they may be shown: one line, nothing invisible, no longer
    // than the server lets anyone make them.
    auto nameOf = [](const QJsonObject& o) { return text::displayName(o["name"].toString(), kMaxChannelName); };

    for (const auto& catVal : channelsArray) {
        if (!catVal.isObject()) continue;
        const QJsonObject catObj = catVal.toObject();

        auto* catItem = new QStandardItem(nameOf(catObj));
        catItem->setData(catObj["id"].toString(), PersistentIdRole);

        const QJsonArray chArray = catObj["channels"].toArray();
        for (const auto& chVal : chArray) {
            if (!chVal.isObject()) continue;
            const QJsonObject chObj = chVal.toObject();

            auto* chItem = new QStandardItem(nameOf(chObj));
            chItem->setData(chObj["id"].toString(), PersistentIdRole);
            chItem->setData(static_cast<int>(model::storedChannelType(chObj["type"].toString())), ChannelTypeRole);
            chItem->setData(chObj.contains("slowSeconds"), ChannelSlowModeRole);
            chItem->setData(!chObj["lock"].toObject().isEmpty(), ChannelLockedRole);
            catItem->appendRow(chItem);
        }

        uiController->getChannelModel()->appendRow(catItem);
    }

    ui->channelTree->expandAll();

    QHash<QString, QString> channelNames;
    QHash<quint64, quint64> permissions;
    QHash<quint64, model::ChannelType> types;
    QHash<QString, QVector<model::Overwrite>> overwrites;
    QSet<quint64> ownSets;
    QHash<quint64, quint64> reflexMade;
    QHash<quint64, quint64> categories;
    QHash<quint64, session::ClientSession::ChannelModeration> moderation;

    auto readOverwrites = [](const QJsonArray& arr) {
        QVector<model::Overwrite> out;
        for (const QJsonValue& v : arr) if (v.isObject()) out.append(model::Overwrite::fromJson(v.toObject()));
        return out;
    };

    for (const auto& catVal : channelsArray) {
        const QJsonObject cat = catVal.toObject();
        const quint64 catId = cat["id"].toString().toULongLong();
        if (catId != 0) overwrites.insert(session::ClientSession::overwriteKey(catId, true), readOverwrites(cat["overwrites"].toArray()));
        for (const auto& chVal : cat["channels"].toArray()) {
            const QJsonObject ch = chVal.toObject();
            channelNames.insert(ch["id"].toString(), nameOf(ch));
            const quint64 chId = ch["id"].toString().toULongLong();
            if (chId == 0) continue;
            // What this account may do there, decided by the server with the tree.
            permissions.insert(chId, ch["permissions"].toString().toULongLong());
            types.insert(chId, model::storedChannelType(ch["type"].toString()));
            overwrites.insert(session::ClientSession::overwriteKey(chId, false), readOverwrites(ch["overwrites"].toArray()));
            categories.insert(chId, catId);

            // Only managers are told; a channel not said to hold its own follows its category.
            if (ch.contains("synced") && !ch["synced"].toBool()) ownSets.insert(chId);
            if (const quint64 reflex = ch["reflex"].toString().toULongLong(); reflex != 0) reflexMade.insert(chId, reflex);

            // Slow mode and a lock, told to everyone who sees the channel; the lock only while it holds.
            const QJsonObject lock = ch["lock"].toObject();
            if (ch.contains("slowSeconds") || !lock.isEmpty()) {
                session::ClientSession::ChannelModeration m;
                m.slowSeconds = model::isSlowModeChoice(ch["slowSeconds"].toInt()) ? ch["slowSeconds"].toInt() : 0;
                m.locked = !lock.isEmpty();
                m.lockUntilMs = std::max<qint64>(0, lock["until"].toString().toLongLong());
                m.lockedBy = lock["by"].toString().toULongLong();
                for (const QJsonValue& r : lock["exempt"].toArray())
                    if (const quint64 role = r.toString().toULongLong()) m.exempt.append(role);
                moderation.insert(chId, m);
            }
        }
    }

    uiController->getMessageModel()->setChannelNames(channelNames);
    session_->setChannelTypes(types);
    session_->setModeration(moderation);
    session_->setReflexChannels(reflexMade);
    session_->setChannelPermissions(permissions, overwrites, ownSets, categories);

    // A channel deleted while open is left unselected here; ChannelController
    // notices once the tree is in and moves on to another. One still there
    // may have been renamed.
    if (open != 0 && selectChannelById(open)) {
        const QModelIndex current = ui->channelTree->currentIndex();
        uiController->chatPage()->channelBar()->setChannel(
            static_cast<model::ChannelType>(current.data(ChannelTypeRole).toInt()), current.data().toString());
    }
    holdSelection.unblock();

    // A reconnect re-sends the whole tree, so this is the first moment the
    // channel the user was reading exists again to be selected.
    if (channelToRestore_ != 0) {
        const quint64 wanted = channelToRestore_;
        channelToRestore_ = 0;
        selectChannelById(wanted);
    }
}

QString EventController::lastChannelKey() const {
    const QString server = synapsys::network::LocalVault::serverTag(socketManager->currentServerIdentityKey());
    const qint64 userId = session_->user().userId();
    if (server.isEmpty() || userId == 0) return QString();
    return QStringLiteral("chat/lastChannel/%1/%2").arg(server, QString::number(userId));
}

bool EventController::selectChannelById(quint64 channelId) {
    if (channelId == 0) return false;

    auto* model = uiController->getChannelModel();
    for (int cat = 0; cat < model->rowCount(); ++cat) {
        QStandardItem* category = model->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* channelItem = category->child(row);
            const QVariant idData = channelItem->data(PersistentIdRole);
            if (!idData.isValid()) continue;

            const QString idStr = idData.userType() == QMetaType::QString
                ? idData.toString() : QString::number(idData.toULongLong());
            if (idStr.toULongLong() != channelId) continue;

            ui->channelTree->setCurrentIndex(channelItem->index());
            return true;
        }
    }
    return false;
}

void EventController::onReconnecting(int attempt, int maxAttempts, int seconds) {
    // Only on the first attempt: later ones would read back zero, since the
    // failed re-login already reset it.
    Q_UNUSED(maxAttempts)
    Q_UNUSED(seconds)
    if (attempt == 1 && session_->currentChannelId() != 0)
        channelToRestore_ = session_->currentChannelId();
}

void EventController::onReconnectAbandoned() {
    channelToRestore_ = 0;
    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.disconnected.title"),
        QCoreApplication::translate("EventController", "label.reconnectFailed")
    );
}

void EventController::onReconnectRefused() {
    channelToRestore_ = 0;
    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.disconnected.title"),
        QCoreApplication::translate("EventController", "label.reconnectRefused")
    );
}

void EventController::onRecoverySuccessful() {
    socketManager->disconnectFromServer();
    // Recovered: what was typed is done with, and signing in is next.
    uiController->loginPage()->recoveryForm()->clear();
    uiController->loginPage()->showSignIn();
    prompts_->info(
        QCoreApplication::translate("EventController", "messageBox.recoverySuccess.title"),
        QCoreApplication::translate("EventController", "messageBox.recoverySuccess.body")
    );
}

void EventController::onRecoveryFailed(const QString& error) {
    socketManager->disconnectFromServer();
    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.recoveryFail.title"),
        error
    );
}

void EventController::onOlderMessagesReceived(
    const QString& channelId,
    const QVector<Message>& messages,
    bool hasMore)
{
    Q_UNUSED(hasMore)
    if (!session_->isOpenChannel(channelId)) return;

    QList<Message> decrypted;
    for (const auto& msg: messages) {
        // Only the page's own, each decrypted with its own channel's key.
        if (msg.channelId() != channelId) continue;

        Message m = msg;
        if (!m.deleted()) {
            uint32_t key = messageController->getChannelKey(m.channelId());
            NCCrypt crypt(key);

            // A message that will not decode is shown as such. Letting the
            // exception out of a slot would end the process, on every client,
            // on every login, until someone deleted the message.
            try {
                m.setContent(QString::fromStdString(crypt.msgDecrypt(m.content().toStdString())));
            } catch (const std::exception&) {
                m.setContent(QCoreApplication::translate("MessageController", "label.undecodableMessage"));
            }
        }

        decrypted.append(m);
    }

    uiController->getMessageModel()->prependMessages(decrypted);
}

void EventController::onMessageEdited(
    const QString& messageId,
    const QString& newContent,
    const QString& channelId)
{
    // Only the open channel's rows: a conversation's message ids are known to
    // the server, and its rows are not the server's to rewrite.
    if (!session_->isOpenChannel(channelId)) return;

    // Decrypt content before displaying
    uint32_t key = messageController->getChannelKey(channelId);
    NCCrypt crypt(key);
    QString plain;

    try {
        plain = QString::fromStdString(crypt.msgDecrypt(newContent.toStdString()));
    } catch (const std::exception&) {
        plain = QCoreApplication::translate("MessageController", "label.undecodableMessage");
    }

    uiController->getMessageModel()->editMessage(messageId, plain);
}

void EventController::onMessageDeleted(
    const QString& messageId,
    const QString& channelId,
    bool hard)
{
    Q_UNUSED(hard)   // gone from the view either way; see UiMessageModel::deleteMessage

    // Only the open channel's rows, as for an edit.
    if (!session_->isOpenChannel(channelId)) return;

    uiController->getMessageModel()->deleteMessage(messageId);
}

void EventController::onUserManagementActionResult(bool success, const QString& action, const QString& userId, const QString& error) {
    Q_UNUSED(userId)
    Q_UNUSED(action)
    if (!success) {
        prompts_->warn(
            QCoreApplication::translate("EventController", "messageBox.userManagementFail.title"),
            error
        );
    }
}

void EventController::onForcedDisconnectReceived(const QString& reasonCode) {
    // MAGIC_ERROR is the server's generic error channel, not only its kick
    // channel. Only these actually end the session; anything else is an
    // ordinary refusal and saying "Disconnected" about it is a lie.
    const bool sessionOver = reasonCode == "KICKED_BY_ADMIN"
                          || reasonCode == "BANNED_BY_ADMIN"
                          || reasonCode == "ACCOUNT_DELETED"
                          || reasonCode == "PASSWORD_CHANGED"
                          || reasonCode == "SESSION_REVOKED"
                          || reasonCode == "DEVICE_ELSEWHERE"
                          || reasonCode == "DEVICE_REMOVED";

    // Refusals of the session's state, not of anything the user did: the
    // background requests a login sends while it is ending or not yet whole.
    // Whatever the user asks for on their own is answered on its own channel,
    // or with a code of its own.
    if (reasonCode == "NOT_CONNECTED" || reasonCode == "PASSWORD_CHANGE_REQUIRED") {
        qInfo() << "A background request was refused:" << reasonCode;
        return;
    }

    if (!sessionOver) {
        prompts_->warn(
            QCoreApplication::translate("EventController", "messageBox.requestRefused.title"),
            messageController->getErrorMessage(reasonCode)
        );
        return;
    }

    QString text;
    if (reasonCode == "KICKED_BY_ADMIN")
        text = QCoreApplication::translate("EventController", "messageBox.kickedMessage.text");
    else if (reasonCode == "BANNED_BY_ADMIN")
        text = QCoreApplication::translate("EventController", "messageBox.bannedMessage.text");
    else if (reasonCode == "PASSWORD_CHANGED")
        text = QCoreApplication::translate("EventController", "messageBox.passwordChanged.text");
    else if (reasonCode == "SESSION_REVOKED")
        text = QCoreApplication::translate("EventController", "messageBox.sessionRevoked.text");
    else if (reasonCode == "DEVICE_ELSEWHERE")
        text = QCoreApplication::translate("EventController", "messageBox.deviceElsewhere.text");
    else if (reasonCode == "DEVICE_REMOVED")
        text = QCoreApplication::translate("EventController", "messageBox.deviceRemoved.text");
    else
        text = QCoreApplication::translate("EventController", "messageBox.accountDisabled.text");

    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.disconnected.title"),
        text
    );
}