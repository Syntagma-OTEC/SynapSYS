#include "AppController.h"
#include "src/ui/pages/NotificationsSection.h"
#include "src/ui/pages/PrivacySection.h"
#include <QPointer>
#include "src/theme/DisplayPrefs.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/Threads/ThreadPanel.h"
#include "src/utils/ExpressionCatalog.h"

#include "src/session/ClientSession.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/ForcePasswordPage.h"
#include "src/ui/pages/LoginPage.h"
#include "src/ui/pages/OwnerWelcomePage.h"
#include "src/ui/pages/PageStack.h"
#include "src/ui/pages/RecoveryDetailsPage.h"
#include "src/ui/pages/OwnerSetupPage.h"
#include "src/ui/pages/LinkNewDevicePage.h"
#include "src/ui/pages/DevicesCard.h"
#include "src/ui/components/dialogs/LinkDeviceDialog.h"
#include "src/ui/components/dialogs/RemoveDeviceDialog.h"
#include "src/network/DeviceNames.h"
#include "src/ui/DeviceLabels.h"
#include "src/ui/pages/ApoptosisCodePage.h"
#include "src/ui/components/dialogs/AboutServerDialog.h"
#include "src/ui/components/elements/Sidebar/ServerHeader.h"
#include "src/network/ServerAddress.h"
#include "src/ui/components/elements/NoticeBar/NoticeBar.h"
#include "src/ui/pages/ServerSettingsPage.h"
#include "src/ui/pages/server/ChannelsSection.h"
#include "src/ui/pages/server/VoiceChannelEditor.h"
#include "src/ui/pages/UserSettingsPage.h"
#include "src/ui/pages/VoiceSection.h"
#include "src/controllers/VoiceCues.h"
#include "src/controllers/NotesController.h"
#include "src/controllers/MyCalendarController.h"
#include "src/network/PersonalNotes.h"
#include "src/controllers/ServerSwitchController.h"
#include "src/ui/components/elements/ServerSwitch/ServerColumn.h"
#include "src/ui/components/elements/ServerSwitch/ServerMenu.h"
#include "src/ui/components/dialogs/ManageServersDialog.h"
#include "src/theme/DisplayPrefs.h"
#include "src/ui/Icons.h"
#include "src/ui/Menu.h"
#include "src/utils/AnimatedPicture.h"
#include "src/utils/PictureMovie.h"
#include "src/utils/TextSanitize.h"
#include <sodium.h>
#include "src/ui/components/elements/Hub/HubSidePanel.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/utils/AttachmentFiles.h"
#include "src/utils/AttachmentImages.h"
#include "src/utils/AppPaths.h"
#include "src/utils/AvatarStore.h"
#include "src/network/DmHistoryStore.h"
#include "src/network/SyncAdapters.h"
#include "src/controllers/friends/DmFriendsController.h"
// FriendsUi.h keeps QPointers to these: complete types where it is included.
#include "src/ui/components/elements/Friends/FriendAddDialog.h"
#include "src/ui/components/elements/Friends/FriendPanel.h"
#include "src/ui/components/elements/Friends/FriendsUi.h"
#include "src/controllers/dm/DmConversations.h"
#include "src/network/GifFavorites.h"
#include "src/network/PeerRef.h"
#include "src/network/PlexusPeersStore.h"
#include "src/network/FavouriteChannels.h"
#include "src/network/NotifySettings.h"
#include "src/network/BlockedUsers.h"
#include "src/network/MemberNotes.h"
#include "src/network/ContactLink.h"
#include "src/network/DmPeerIdentityStore.h"
#include "src/network/FirstContactStore.h"
#include "src/network/KeyLogStore.h"
#include "src/network/ServerTrustStore.h"
#include "src/network/SavedMessages.h"
#include "src/network/KnownAccounts.h"
#include "src/network/LocalVault.h"
#include "src/network/VaultRotation.h"
#include "src/utils/AppLockSettings.h"
#include "src/network/ReadStateStore.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/controllers/dm/PlexusPeople.h"
#include "src/controllers/dm/PlexusUiController.h"
#include "src/controllers/hub/HubCallUi.h"
#include "src/controllers/hub/HubController.h"
#include "src/controllers/hub/HubUiController.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/pages/server/HubSection.h"
#include "src/ui/pages/ServerSettingsPage.h"
#include "src/ui/components/dialogs/VideoPlayerDialog.h"
#include "src/ui/components/elements/Media/SoundQueue.h"
#include "src/ui/components/elements/QuickSwitcher/QuickSwitcher.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/models/DmConversationsModel.h"
#include "src/ui/components/views/UnreadBadge.h"
#include "src/ui/pages/Overlay.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSettings>
#include "src/shared/SecureProtocol.h"
#include <QJsonObject>
#include <QJsonDocument>
#include <QShortcut>
#include "ui_chatPage.h"
#include "src/ui/components/elements/Sidebar/SidebarSwitch.h"

#include <memory>

using synapsys::controller::AppController;

namespace {
    /**
     * @brief A string of this controller's, translated.
     *
     * Under the context its strings are filed under: tr() would look them up
     * under the class's name with its namespace, and find none of them.
     */
    QString text(const char* key) { return QCoreApplication::translate("AppController", key); }
}

// Found from the member functions before synapsys::text, the sanitizers' namespace, which Message.h brings in.
namespace synapsys::controller { using ::text; }

AppController::AppController(
    UiController*      uiController,
    MessageController* messageController,
    SocketManager*     socketManager,
    session::ClientSession* session,
    ui::IUserPrompts*  prompts,
    QMainWindow*       mainWindow,
    QObject*           parent
)
    : QObject(parent),
      ui(uiController->chatPage()->form()),
      uiController(uiController),
      messageController(messageController),
      socketManager(socketManager),
      session_(session),
      mainWindow(mainWindow),
      prompts_(prompts)
{
    Q_ASSERT(session);
    Q_ASSERT(prompts);

    serverListController_ = new ServerListController(uiController->loginPage()->form(), socketManager, prompts, mainWindow, this);
    authController_       = new AuthController(uiController->loginPage(), messageController, socketManager, session_,
                                                serverListController_, prompts, mainWindow, this);
    appLock_              = new AppLockController(uiController, authController_, socketManager, serverListController_,
                                                  session_, this);
    // The source of the channel the channel views show: what they may do there (can()), and later what they show.
    hubController_        = new synapsys::controller::HubController(this);
    channelSources_       = new ChannelSources(session_, hubController_, this);
    channelController_    = new ChannelController(ui, uiController, messageController, socketManager, session_, channelSources_, this);
    channelSources_->setHome(socketManager, channelController_);
    typingController_     = new TypingController(ui, messageController, socketManager, session_, this);
    loadingController_    = new LoadingController(uiController, messageController, socketManager, session_, this);
    channelUnreadController_ = new ChannelUnreadController(ui, uiController, messageController, socketManager, session_, this);
    readingController_ = new ReadingController(uiController->chatPage(), uiController, channelUnreadController_, session_,
                                               [this](const QString& id) { openChannel(id); }, this);
    notificationController_ = new NotificationController(mainWindow, uiController, messageController, session_, this);
    notifyController_       = new NotifyController(uiController->chatPage(), ui->dmConversationsView, uiController,
                                                   readingController_, session_, this);
    presenceController_     = new PresenceController(messageController, socketManager, session_, this);

    dmIdentityController_ = new DmIdentityController(session_, messageController, socketManager, this);
    dmSessionController_  = new DmSessionController(session_, messageController, uiController, socketManager,
                                                      dmIdentityController_, prompts, ui, this);
    dmMessageController_  = new DmMessageController(session_, messageController, uiController, socketManager, prompts, this);
    dmConversationController_ = new DmConversationController(session_, messageController, uiController, ui, this);
    devicesController_ = new synapsys::controller::DevicesController(session_, messageController, socketManager, this);
    linkController_ = new synapsys::controller::LinkController(session_, messageController, socketManager, this);
    syncLogController_ = new synapsys::controller::SyncLogController(session_, messageController, socketManager, this);
    codeRecoveryController_ = new synapsys::controller::CodeRecoveryController(session_, messageController, socketManager,
                                                                               dmIdentityController_, this);
    notesController_ = new NotesController(session_, messageController, uiController, ui, this);

    attachmentTransfer_ = new network::AttachmentTransfer(socketManager, this);
    // A linked server's person's files go to their server by its fingerprint (17g-3).
    attachmentTransfer_->setFingerprintOf([socketManager](const QString& peer) { return socketManager->fingerprintOfPeer(peer); });
    synapsys::utils::AttachmentImages::instance().setTransfer(attachmentTransfer_);
    synapsys::utils::AttachmentFiles::instance().setTransfer(attachmentTransfer_);
    gifService_ = new network::GifService(socketManager, this);

    // Last: needs ChannelController and DmMessageController to dispatch to.
    ComposerController::Target channelComposer;
    channelComposer.input = ui->inputMessage;
    channelComposer.view = ui->listMessages;
    channelComposer.model = uiController->getMessageModel();
    channelComposer.channel = [this] { return session_->currentChannelId(); };
    channelComposer.main = true;
    channelComposer.sources = channelSources_;
    composerController_ = new ComposerController(channelComposer, uiController, socketManager, session_, prompts,
                                                   channelController_, dmMessageController_,
                                                   attachmentTransfer_, gifService_, this);
    composerController_->setNotes(notesController_);

    // The open thread, beside its channel, with a composer of its own.
    threadController_ = new ThreadController(uiController->chatPage(), uiController, messageController, socketManager,
                                             session_, channelSources_, channelController_, prompts, this);

    ComposerController::Target threadComposer;
    threadComposer.input = uiController->chatPage()->threadPanel()->input();
    threadComposer.view = uiController->chatPage()->threadPanel()->view();
    threadComposer.model = threadController_->model();
    threadComposer.channel = [this] { return threadController_->openThreadId(); };
    threadComposer.main = false;
    threadComposer.sources = channelSources_;
    threadComposer_ = new ComposerController(threadComposer, uiController, socketManager, session_, prompts,
                                             channelController_, dmMessageController_,
                                             attachmentTransfer_, gifService_, this);

    threadController_->setComposer(threadComposer_);
    composerController_->setThreadStarter([this] { threadController_->startNew(); });

    // What is left written is kept per server, for coming back after a switch.
    for (ComposerController* composer : { composerController_, threadComposer_ })
        composer->setServerKey([this] { return this->socketManager->connectedServerId(); });
}

// --- Wiring ---
void AppController::connectSignals() {
    // --- Authentication & session lifecycle ---------------------------------
    connect(uiController, &UiController::loginButtonClicked,
            authController_, &AuthController::handleLogin);
    connect(uiController, &UiController::registerButtonClicked,
            authController_, &AuthController::openRegistration);
    connect(uiController, &UiController::disconnectActionTriggered,
            this, &AppController::signOut);
    connect(uiController, &UiController::editProfileActionTriggered,
            this, &AppController::onChangeProfileTriggered);

    // A direct connection, so the reset finishes before handleLogin() reads any
    // field.
    connect(authController_, &AuthController::aboutToLogin,
            this, &AppController::disconnectFromServer, Qt::DirectConnection);
    // Signed in with a password weaker than today's rules: said once, with the way to change it.
    connect(authController_, &AuthController::weakPasswordInUse, this, [this] {
        NoticeBar* bar = uiController->chatPage()->noticeBar();
        bar->showNotice(text("label.weakPasswordTitle"), text("label.weakPasswordBody"),
                        text("button.changePassword"), text("button.later"));
    });
    connect(uiController->chatPage()->noticeBar(), &NoticeBar::acted, this, [this] {
        // A new app scale: closed and started again with it.
        if (uiController->chatPage()->noticeBar()->key() == QLatin1String("appScale")) {
            synapsys::theme::DisplayPrefs::instance().requestRestart();
            return;
        }

        // A reflex that paused itself: its list, which says why.
        if (uiController->chatPage()->noticeBar()->key() == QLatin1String("reflex")) {
            uiController->openServerSettingsAt(ServerSettingsPage::Section::Reflexes);
            return;
        }
        onChangeProfileTriggered();
        if (auto* page = qobject_cast<UserSettingsPage*>(uiController->pages()->find(UserSettingsPage::pageKey())))
            page->showSecurity();
    });

    connect(authController_, &AuthController::dmIdentityProvisioningNeeded,
            dmIdentityController_, &DmIdentityController::ensureDmIdentity);

    // A bootstrapped account (the owner, on the server's first run) can do
    // nothing until it has chosen a password. Queued, so identity provisioning
    // from the same signal has already run by the time the page opens.
    connect(messageController, &MessageController::loginSuccessful, this, [this](const User& user) {
        if (user.mustChangePassword())
            QMetaObject::invokeMethod(this, [this, user] { showForcedPasswordChange(user); }, Qt::QueuedConnection);

        // An account with no Apoptosis Code yet gets one now, once; one that
        // must choose a password first, once it has.
        else if (socketManager->apoptosisState().value("state").toString() == QLatin1String("none"))
            QMetaObject::invokeMethod(this, [this] { showApoptosisCodeStep(); }, Qt::QueuedConnection);
    });

    // A new account's code, from the last step of making it, for its first sign-in.
    connect(uiController->loginPage(), &LoginPage::apoptosisStepFinished,
            socketManager, &SocketManager::holdFirstLoginCode);

    // The login came with the account's Apoptosis Code, or the account was
    // erased from another device: this device's copy goes before any of it opens.
    connect(socketManager, &SocketManager::accountErasureDue, this, &AppController::eraseAccountHere);

    // Which server this is, at the top of the left column: its name and icon
    // as the server list keeps them, the icon again whenever the server sends one.
    connect(messageController, &MessageController::loginSuccessful, this, [this](const User&) {
        model::SavedServer server;
        if (serverListController_->serverManager().find(socketManager->connectedServerId(), server))
            uiController->setServerIdentity(server.name.isEmpty() ? server.host : server.name, server.iconBase64);

        // Said by the server at connect, before anyone signs in.
        uiController->setCodesArmed(socketManager->apoptosisArmed());
    });
    connect(socketManager, &SocketManager::serverIconUpdated, this, [this](const QString& serverId, const QString& iconBase64) {
        model::SavedServer server;
        if (serverId == socketManager->connectedServerId() && serverListController_->serverManager().find(serverId, server))
            uiController->setServerIdentity(server.name.isEmpty() ? server.host : server.name, iconBase64);
    });

    // The server's profile, as its owner saves it: told to everyone online; its animated picture asked for by hash.
    connect(uiController, &UiController::requestServerProfileSave, this, [this](const QJsonObject& changes) {
        socketManager->sendSecureRequest(MAGIC_SERVER_PROFILE_UPDATE, QJsonDocument(changes).toJson(QJsonDocument::Compact));
    });
    connect(messageController, &MessageController::serverProfileSaved, uiController, &UiController::onServerProfileSaved);
    connect(messageController, &MessageController::serverProfileRefused, uiController, &UiController::onServerProfileRefused);
    connect(messageController, &MessageController::serverPictureAnnounced, this, &AppController::onServerPictureAnnounced);
    connect(messageController, &MessageController::serverPictureReceived, this, &AppController::onServerPictureReceived);
    connect(messageController, &MessageController::serverProfileChanged, this,
            [this](const QString& name, const QString& motd, bool iconSent, const QString& sentIcon, const QString& animatedHash) {
        // Shown cleaned, as the handshake's name is; kept for the server list too. The picture comes only when it
        // changed: otherwise it is the one kept.
        const QString shown = synapsys::text::serverName(name);
        const QString serverId = socketManager->connectedServerId();
        auto& servers = serverListController_->serverManager();
        synapsys::model::SavedServer saved;
        const QString iconBase64 = iconSent ? sentIcon : servers.find(serverId, saved) ? saved.iconBase64 : uiController->serverStill();
        const bool renamed = servers.setName(serverId, shown);
        const bool repictured = iconSent && servers.setIcon(serverId, iconBase64);
        if (renamed || repictured) serverListController_->populateServerList();

        uiController->setServerIdentity(shown.isEmpty() ? QStringLiteral("?") : shown, iconBase64);
        uiController->setServerMotd(motd);
        onServerPictureAnnounced(animatedHash);
    });

    connect(socketManager, &SocketManager::recoveryProvisioned,
            this, &AppController::onRecoveryProvisioned);
    connect(messageController, &MessageController::recoveryProvisionFailed, this, [this](const QString& error) {
        prompts_->warn(text("messageBox.recoveryProvisionFailed.title"), error);
    });
    connect(messageController, &MessageController::accountDeleted,
            this, &AppController::onAccountDeleted);
    connect(messageController, &MessageController::accountDeletionFailed, this, [this](const QString& error) {
        accountDeletionAsked_ = false;
        prompts_->warn(text("messageBox.accountDeletionFailed.title"), error);
    });

    connect(authController_, &AuthController::backupCodeRecoverySubmitted,
            dmIdentityController_, &DmIdentityController::onBackupCodeRecoverySubmitted);
    connect(authController_, &AuthController::backupCodeRecoverySubmitted, codeRecoveryController_,
            [this](const QString& accountId, const QString& code, const QString&) {
                codeRecoveryController_->noteRecoverySubmitted(accountId, code);
            });
    connect(authController_, &AuthController::seedPhraseRecoverySubmitted,
            dmIdentityController_, &DmIdentityController::onSeedPhraseRecoverySubmitted);

    // Registration is the only moment the client holds the plaintext codes, so it
    // is the only chance to wrap the master key with them.
    connect(socketManager, &SocketManager::registrationComplete, dmIdentityController_,
            [this](const User& user, const QString& accountId,
                   const QStringList& backupCodes, const QStringList& mnemonic) {
                Q_UNUSED(user);
                Q_UNUSED(mnemonic);
                dmIdentityController_->onBackupCodesAvailable(accountId, backupCodes);
            });

    // --- Attachments --------------------------------------------------------
    connect(messageController, &MessageController::attachmentFrameReceived,
            attachmentTransfer_, &network::AttachmentTransfer::handleFrame);

    // A dropped connection loses every transfer in flight; once it is back,
    // what failed for that reason goes again.
    connect(messageController, &MessageController::gifFrameReceived,
            gifService_, &network::GifService::handleFrame);
    connect(messageController, &MessageController::attachmentLimitReceived,
            composerController_, &ComposerController::setMaxFileBytes);
    connect(messageController, &MessageController::attachmentLimitReceived,
            threadComposer_, &ComposerController::setMaxFileBytes);
    connect(messageController, &MessageController::gifSearchAvailable,
            gifService_, &network::GifService::setAvailable);

    connect(socketManager, &SocketManager::reconnecting, attachmentTransfer_,
            [this](int, int, int) {
                attachmentTransfer_->reset();
                gifService_->reset();
            });
    connect(socketManager, &SocketManager::reconnected, this, [this] {
        synapsys::utils::AttachmentImages::instance().retryTransient();
        synapsys::utils::AttachmentFiles::instance().retryTransient();
        composerController_->retryAttachments();
        threadComposer_->retryAttachments();
    });

    // A new master key: the remembered login's wrap is made again for it.
    connect(dmIdentityController_, &DmIdentityController::masterKeyReplaced, this, [this](const QString& accountId) {
        authController_->rewrapRememberedLogin(accountId, session_->dmMasterKey());
    });

    // DM images and files live on disk per account, which is known once its identity is.
    connect(dmIdentityController_, &DmIdentityController::identityReady, this, [this] {
        synapsys::utils::AttachmentImages::instance().setDmAccount(session_->dmAccountId());
        synapsys::utils::AttachmentFiles::instance().setDmAccount(session_->dmAccountId());

        // Favourite GIFs are sealed under the same key as DM history.
        network::GifFavorites::instance().open(session_->dmAccountId(), session_->dmMasterKey());
        network::FavouriteChannels::instance().open(session_->dmAccountId(), session_->dmMasterKey());
        network::NotifySettings::instance().open(session_->dmAccountId(), session_->dmMasterKey());
        network::MemberNotes::instance().open(session_->dmAccountId(), session_->dmMasterKey());
        network::SavedMessages::instance().open(session_->dmAccountId(), session_->dmMasterKey());
        network::FirstContactStore::instance().open(session_->dmAccountId(), session_->dmMasterKey());
        // Blocks of addresses nobody was found at: this device's alone, kept sealed with the rest (17g-7).
        network::BlockedUsers::instance().openLocal(session_->dmAccountId(), session_->dmMasterKey());
        network::KeyLogStore::instance().open(session_->dmAccountId(), session_->dmMasterKey());
        network::PlexusPeersStore::instance().open(session_->dmAccountId(), session_->dmMasterKey());
        if (dmMessageController_) dmMessageController_->loadSendStates();
        if (keyLogController_) keyLogController_->storeOpened();
        if (hubController_) hubController_->identityReady();
        if (friendsController_) friendsController_->open();

        // A contact link handed over before the sign-in finished opens now.
        if (firstContactController_) firstContactController_->openQueued();
    });

    // --- User management: straight passthrough, no branching to do ----------
    connect(uiController, &UiController::requestUserManagementAction,
            socketManager, &SocketManager::sendUserManagementAction);
    connect(uiController, &UiController::requestRoleManage,
            socketManager, &SocketManager::sendRoleManage);
    connect(uiController, &UiController::requestInviteCreate,
            socketManager, &SocketManager::sendInviteCreate);
    connect(uiController, &UiController::requestTimeout,
            socketManager, &SocketManager::sendTimeout);
    connect(uiController, &UiController::requestInvitePause, socketManager, [this](int minutes) {
        socketManager->sendInvitePause(QJsonObject{ {"action", QStringLiteral("pause")}, {"minutes", minutes} });
    });
    connect(uiController, &UiController::requestInviteResume, socketManager, [this] {
        socketManager->sendInvitePause(QJsonObject{ {"action", QStringLiteral("resume")} });
    });
    connect(uiController, &UiController::requestInvitePauseState,
            socketManager, &SocketManager::sendInvitePauseGet);
    connect(uiController, &UiController::requestInviteList,
            socketManager, &SocketManager::sendInviteList);
    connect(uiController, &UiController::requestInviteRevoke,
            socketManager, &SocketManager::sendInviteRevoke);
    connect(uiController, &UiController::requestAuditLog,
            socketManager, &SocketManager::sendAuditLogRequest);
    connect(uiController, &UiController::requestPlexus,
            socketManager, &SocketManager::sendPlexusRequest);
    connect(uiController, &UiController::requestHub,
            socketManager, &SocketManager::sendHubRequest);

    connect(uiController, &UiController::requestServerSettings, this, [this] {
        socketManager->sendSecureRequest(MAGIC_SETTINGS_REQUEST, QByteArrayLiteral("{}"));
    });
    connect(uiController, &UiController::requestServerSettingUpdate, this, [this](const QString& name, int value) {
        socketManager->sendSecureRequest(MAGIC_SETTINGS_UPDATE,
            QJsonDocument(QJsonObject{ {"name", name}, {"value", value} }).toJson(QJsonDocument::Compact));
    });
    connect(uiController, &UiController::requestExpressionAdd, this, [this](const QString& kind, const QString& name, const QString& image) {
        socketManager->sendSecureRequest(MAGIC_EXPRESSION_ADD,
            QJsonDocument(QJsonObject{ {"kind", kind}, {"name", name}, {"image", image} }).toJson(QJsonDocument::Compact));
    });
    connect(uiController, &UiController::requestExpressionRename, this, [this](quint64 id, const QString& name) {
        socketManager->sendSecureRequest(MAGIC_EXPRESSION_RENAME,
            QJsonDocument(QJsonObject{ {"id", QString::number(id)}, {"name", name} }).toJson(QJsonDocument::Compact));
    });
    connect(uiController, &UiController::requestExpressionDelete, this, [this](quint64 id) {
        socketManager->sendSecureRequest(MAGIC_EXPRESSION_DELETE,
            QJsonDocument(QJsonObject{ {"id", QString::number(id)} }).toJson(QJsonDocument::Compact));
    });

    connect(messageController, &MessageController::expressionAnswered, uiController, &UiController::onExpressionAnswered);
    connect(messageController, &MessageController::serverSettingsReceived, uiController, &UiController::onServerSettings);
    connect(messageController, &MessageController::serverSettingRefused, uiController, &UiController::onServerSettingRefused);

    // --- Channel controller wiring ------------------------------------------
    connect(channelController_, &ChannelController::typingResetRequested,
            typingController_, &TypingController::clearTypingIndicators);

    // --- Direct Messages: cross-controller wiring ---------------------------
    connect(uiController, &UiController::requestStartDm,
            dmSessionController_, &DmSessionController::requestStartDm);

    connect(dmSessionController_, &DmSessionController::conversationUpsertRequested,
            dmConversationController_, &DmConversationController::onConversationUpsertRequested);
    connect(dmSessionController_, &DmSessionController::conversationVerifiedChanged,
            dmConversationController_, &DmConversationController::onConversationVerifiedChanged);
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
    connect(dmIdentityController_, &DmIdentityController::identityFailed, this, [this](const QString& why) {
        if (why != QLatin1String("VAULT_OF_ANOTHER_SERVER")) return;
        prompts_->warn(text("messageBox.vaultOfAnotherServer.title"), text("messageBox.vaultOfAnotherServer.body"));
    });

    // The remembered login's key no longer opens this account's vault, and
    // without the password nothing could be started in its place: signed
    // out, and asked for the password, which remembers the login afresh.
    // Queued, so the login it came from has run its course first.
    connect(dmIdentityController_, &DmIdentityController::identityFailed, this, [this](const QString& why) {
        if (why != QLatin1String("DEVICE_KEY_REJECTED")) return;

        authController_->forgetRememberedLogin();
        signOut();
        prompts_->warn(text("messageBox.rememberedLoginRejected.title"), text("messageBox.rememberedLoginRejected.body"));
    }, Qt::QueuedConnection);

    // The vault took too long to open while the server's frames waited:
    // signed out cleanly, and said why, rather than left half logged in.
    connect(dmIdentityController_, &DmIdentityController::identityFailed, this, [this](const QString& why) {
        if (why != QLatin1String("VAULT_TIMEOUT")) return;

        signOut();
        prompts_->warn(text("messageBox.vaultTimeout.title"), text("messageBox.vaultTimeout.body"));
    }, Qt::QueuedConnection);

    // Not only in the log: what this device had for the account is set
    // aside, and everyone it wrote to will see a new safety number. Not when
    // a backup code brings the account back: the identity comes with it.
    connect(dmIdentityController_, &DmIdentityController::identityReplaced, this, [this](int) {
        if (codeRecoveryController_->holdsRecovery() || codeRecoveryController_->busy()) return;
        prompts_->warn(text("messageBox.dmIdentityReplaced.title"), text("messageBox.dmIdentityReplaced.body"));
    }, Qt::QueuedConnection);

    // After a recovery the server holds no recovery key for the account, and
    // the old phrase and codes work no more. A login with the password issues
    // new ones once the vault is open and this device has named itself (17d-3:
    // the server notes which device wrote the codes, so removing that device
    // later drops them), or once the vault failed to open.
    auto provisionRecovery = [this] {
        if (socketManager->provisionRecoveryIfDue()) {
            recoveryReplacementDue_ = true;
            provisionedAfterRecovery_ = true;
        }
    };
    connect(dmIdentityController_, &DmIdentityController::deviceStateChanged, this, [provisionRecovery](DmIdentityController::DeviceState state) {
        if (state != DmIdentityController::DeviceState::Unknown) provisionRecovery();
    });
    connect(dmIdentityController_, &DmIdentityController::identityFailed, this, provisionRecovery);

    // What is said about a conversation's end is said inside it.
    connect(dmMessageController_, &DmMessageController::sessionEndedByPeer,
            dmSessionController_, &DmSessionController::onDmSessionEndedByPeer);
    connect(dmMessageController_, &DmMessageController::sessionEndedByOwnDevice,
            dmSessionController_, &DmSessionController::onDmSessionEndedByOwnDevice);
    dmSessionController_->setEndMarkerSender([this](const QString& peer) { return dmMessageController_->sendEndMarker(peer); });

    // --- Linked devices (17d) ------------------------------------------------
    // Messages wait for the sessions with every device, which the session controller sets up.
    dmMessageController_->setSessionHooks(
        [this](const QString& user) { return dmSessionController_->sessionsReady(user); },
        [this](const QString& user) { dmSessionController_->prepareSessions(user); },
        [this](const QString& user) { dmSessionController_->invalidateSessions(user); });

    // Nothing is sent from a device that is not linked; a session that keeps failing is set up again.
    dmMessageController_->setDeviceHooks(
        [this] { return dmIdentityController_->deviceState() == DmIdentityController::DeviceState::Linked; },
        [this](const QString& user, const QString& device) { dmSessionController_->resetDeviceSession(user, device); });
    connect(dmSessionController_, &DmSessionController::deviceSessionsStarted,
            dmMessageController_, &DmMessageController::onSessionsStarted);
    connect(dmSessionController_, &DmSessionController::outgoingRequestAccepted,
            dmMessageController_, &DmMessageController::onOutgoingRequestAccepted);
    connect(dmSessionController_, &DmSessionController::deviceSessionsReady,
            dmMessageController_, &DmMessageController::onSessionsReady);
    connect(dmSessionController_, &DmSessionController::deviceSessionsFailed,
            dmMessageController_, &DmMessageController::onSessionsFailed);
    connect(dmSessionController_, &DmSessionController::peerDevicesChanged,
            dmMessageController_, &DmMessageController::recordDeviceChange);

    // A request the server could not deliver to a device no longer listed: that device's session goes.
    connect(messageController, &MessageController::deviceRefusal, this, [this](const QString& code, const QJsonObject& obj) {
        if (code == QLatin1String("DEVICES_CHANGED") && obj.contains("toDeviceId"))
            dmSessionController_->onDeviceGone(obj.value("toUserId").toString(), obj.value("toDeviceId").toString());
    });

    // Markers between one's own devices: sent through the message controller, read by whoever they are for.
    const auto ownControl = [this](const QString& marker) { return dmMessageController_->sendOwnControl(marker); };
    dmSessionController_->setOwnControlSender(ownControl);
    devicesController_->setOwnControlSender(ownControl);
    linkController_->setOwnControlSender(ownControl);
    connect(dmMessageController_, &DmMessageController::requestAnsweredElsewhere,
            dmSessionController_, &DmSessionController::onRequestAnsweredElsewhere);
    connect(dmMessageController_, &DmMessageController::ownDeviceNamed,
            devicesController_, &synapsys::controller::DevicesController::onOwnDeviceNamed);

    devicesController_->connectSignals();
    linkController_->connectSignals();
    wireSyncLog();
    wireCodeRecovery();
    linkController_->setReloadHook([this] { return dmIdentityController_->reloadAfterLink(); });
    linkController_->setIdentityCheck([this] { return dmIdentityController_->transferredIdentityValid(); });
    linkController_->setGateHooks([this] { return syncLogController_ ? syncLogController_->gateSeed() : QJsonObject(); },
                                  [this](const QJsonObject& seed) { return !syncLogController_ || syncLogController_->takeSeed(seed); });
    connect(dmIdentityController_, &DmIdentityController::deviceStateChanged, this, [this](DmIdentityController::DeviceState state) {
        devicesController_->setMaxDevices(dmIdentityController_->maxDevices());
        if (state == DmIdentityController::DeviceState::Linked) {
            linkController_->onDeviceLinked();
            dmMessageController_->onDeviceLinked();
            syncLogController_->onLinked();
        }

        // Linked, or the account's only device after Start over: the link page has done its part,
        // unless a backup code's restore still shows on it (it closes once the history is here).
        if (state == DmIdentityController::DeviceState::Linked || state == DmIdentityController::DeviceState::First) {
            if (!codeRecoveryController_->busy()) {
                socketManager->forgetLoginCredential();
                if (synapsys::ui::Page* page = uiController->pages()->find(LinkNewDevicePage::pageKey()))
                    uiController->pages()->close(page, true);
            }
        }
    });
    // The new device's transfer is in: the read positions it brought are the ones to keep, not
    // what this device held of its own before.
    connect(linkController_, &synapsys::controller::LinkController::stateChanged, this,
            [this](synapsys::controller::LinkController::State state) {
                if (state == synapsys::controller::LinkController::State::Finishing
                    && linkController_->role() == synapsys::controller::LinkController::Role::NewDevice)
                    channelUnreadController_->reloadFromDisk();
            });
    connect(linkController_, &synapsys::controller::LinkController::linked, this,
            [this](const QString& deviceId, const QString& name, const QString& platform) {
                if (linkController_->role() != synapsys::controller::LinkController::Role::OldDevice) return;
                devicesController_->noteLinkedDevice(deviceId, name, platform);

                // Sent in the background, the pop-up closed: said once it is through.
                if (!LinkDeviceDialog::anyOpen())
                    prompts_->info(text("messageBox.deviceLinked.title"),
                                   text("messageBox.deviceLinked.body").arg(synapsys::ui::deviceLabel(name, platform)));
            });
    connect(linkController_, &synapsys::controller::LinkController::failed, this, [this](const QString& error, int) {
        if (linkController_->role() != synapsys::controller::LinkController::Role::OldDevice) return;
        // A connection that ends says so itself (and ends with the app, its windows half gone).
        if (error == QLatin1String("DENIED") || error == QLatin1String("DISCONNECTED") || LinkDeviceDialog::anyOpen()) return;
        prompts_->warn(text("messageBox.deviceLinkFailed.title"), text("messageBox.deviceLinkFailed.body"));
    });

    // A device new to an account that has devices, or one removed by another of its devices (what
    // it held is erased or moved aside already): the link page, with words to type on one of them.
    // Queued, so the frame it came with has run its course.
    connect(dmIdentityController_, &DmIdentityController::deviceUnlinked, this, [this](bool removed) {
        showLinkNewDevice();
        if (removed) prompts_->warn(text("messageBox.deviceRemoved.title"), text("messageBox.deviceRemoved.body"));

        // A recovery begun on the login page with a backup code goes on here (17d-3).
        codeRecoveryController_->onDeviceUnlinked();
    }, Qt::QueuedConnection);

    // The server no longer knows the account's devices: nothing is published; asked twice before starting over.
    connect(dmIdentityController_, &DmIdentityController::deviceListLost, this, [this] {
        const auto page = [](const char* key) { return QCoreApplication::translate("LinkNewDevicePage", key); };
        if (!prompts_->confirmChoice(text("messageBox.deviceListLost.title"), text("messageBox.deviceListLost.body"),
                                     text("button.startOverNow"), text("button.notNow")))
            return;
        if (!prompts_->confirmChoice(page("label.startOverTitle2"), page("label.startOverBody2"),
                                     text("button.startOverNow"), text("button.notNow")))
            return;
        startOverHere();
    }, Qt::QueuedConnection);
    connect(dmIdentityController_, &DmIdentityController::startedOver, this, &AppController::makeCodesAfterStartOver);

    connect(dmMessageController_, &DmMessageController::lastMessagePreviewChanged,
            dmConversationController_, &DmConversationController::onLastMessagePreviewChanged);
    connect(dmMessageController_, &DmMessageController::composerRefreshNeeded,
            dmConversationController_, &DmConversationController::onComposerRefreshNeeded);
    connect(dmMessageController_, &DmMessageController::historyModeChanged,
            dmConversationController_, &DmConversationController::onHistoryModeChanged);
    connect(ui->dmConversationsView, &DmConversationsView::historyModeRequested,
            dmMessageController_, &DmMessageController::requestHistoryMode);

    // Saved, then said: the other person hears of it from the conversation
    // itself, and a file they cannot be told of is removed again.
    dmConversationController_->setExportNoticeSender([this](const QString& peer) {
        return dmMessageController_->sendExportNotice(peer);
    });

    connect(dmIdentityController_, &DmIdentityController::identityReady,
            dmSessionController_, &DmSessionController::restoreConversations);

    connect(dmConversationController_, &DmConversationController::needsChannelFallback,
            channelController_, &ChannelController::switchToFirstAvailableChannel);

    connect(ui->dmConversationsView, &DmConversationsView::conversationSelected,
            this, &AppController::switchToDmConversation);

    // --- Desktop notifications: a click brings the window back where it points
    connect(dmMessageController_, &DmMessageController::directMessageArrived,
            notificationController_, &NotificationController::onDirectMessageArrived);

    auto bringBack = [this] {
        if (mainWindow->isMinimized()) mainWindow->showNormal();
        mainWindow->raise();
        mainWindow->activateWindow();
    };
    connect(notificationController_, &NotificationController::openChannelRequested, this, [this, bringBack](const QString& channelId) {
        bringBack();
        uiController->openMessageLink(QLatin1String(MessageDocument::kChannelLinkScheme) + channelId, QString());
    });
    connect(notificationController_, &NotificationController::openDirectMessageRequested, this, [this, bringBack](const QString& peerUserId) {
        bringBack();
        switchToDmConversation(peerUserId);
    });

    // Anywhere in the chat, Ctrl+K goes somewhere else by name.
    // Ctrl + = and Ctrl + − set the app scale in steps, Ctrl + 0 back to 100 %; it applies after a restart,
    // which the notice offers.
    using synapsys::theme::DisplayPrefs;
    const auto scaleBy = [this](int step) {
        auto& prefs = DisplayPrefs::instance();
        const int next = step == 0 ? 100 : (prefs.appScale() / DisplayPrefs::kAppScaleStep + step) * DisplayPrefs::kAppScaleStep;
        prefs.setAppScale(next);
        uiController->chatPage()->noticeBar()->showNotice(text("label.appScaleNotice").arg(prefs.appScale()),
                                                          text("label.appScaleRestart"), text("button.restartNow"),
                                                          text("button.later"), QStringLiteral("appScale"));
    };
    for (const auto& [keys, step] : { std::pair{ QKeySequence(Qt::CTRL | Qt::Key_Equal), 1 }, std::pair{ QKeySequence(QKeySequence::ZoomIn), 1 },
                                      std::pair{ QKeySequence(Qt::CTRL | Qt::Key_Minus), -1 }, std::pair{ QKeySequence(Qt::CTRL | Qt::Key_0), 0 } }) {
        auto* shortcut = new QShortcut(keys, uiController->chatPage());
        shortcut->setContext(Qt::WindowShortcut);
        connect(shortcut, &QShortcut::activated, this, [scaleBy, step = step] { scaleBy(step); });
    }

    auto* switcher = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_K), uiController->chatPage());
    switcher->setContext(Qt::WidgetWithChildrenShortcut);
    connect(switcher, &QShortcut::activated, this, &AppController::openQuickSwitcher);

    // Ctrl+1–9 the saved servers in their order, Ctrl+Tab the one switched from last.
    for (int n = 1; n <= 9; ++n) {
        auto* nth = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key(Qt::Key_0 + n)), uiController->chatPage());
        nth->setContext(Qt::WidgetWithChildrenShortcut);
        connect(nth, &QShortcut::activated, this, [this, n] { serverSwitch_->switchToNth(n); });
    }
    auto* back = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Tab), uiController->chatPage());
    back->setContext(Qt::WidgetWithChildrenShortcut);
    connect(back, &QShortcut::activated, this, [this] { serverSwitch_->switchBack(); });

    // And Ctrl+F looks for something said.
    auto* find = new QShortcut(QKeySequence::Find, uiController->chatPage());
    find->setContext(Qt::WidgetWithChildrenShortcut);
    connect(find, &QShortcut::activated, this, [this] { searchController_->open(); });

    connect(loadingController_, &LoadingController::disconnectRequested,
            this, &AppController::disconnectFromServer);

    authController_->connectSignals();
    serverListController_->connectSignals();

    // The app lock: its idle time counts from each sign-in, and its "Sign out instead" signs out.
    appLock_->connectSignals();
    connect(messageController, &MessageController::loginSuccessful, appLock_, [this](const User& user) { appLock_->startSession(user.accountId()); });
    connect(appLock_, &AppLockController::signOutRequested, this, &AppController::signOut);

    // The login card names the server it signs in to.
    connect(serverListController_, &ServerListController::serverSelected,
            uiController->loginPage(), &LoginPage::setServerName);
    connect(serverListController_, &ServerListController::codesStateChanged,
            uiController->loginPage(), &LoginPage::setCodesState);
    connect(uiController->loginPage(), &LoginPage::aboutServerRequested, this, [this] { showAboutServer(false); });

    channelController_->connectSignals();
    typingController_->connectSignals();
    channelUnreadController_->connectSignals();
    connect(channelUnreadController_, &ChannelUnreadController::anyUnreadChanged,
            uiController->chatPage(), &ChatPage::setChannelsUnread);
    notificationController_->connectSignals();
    presenceController_->connectSignals();

    pinController_ = new PinController(uiController->chatPage(), uiController, messageController, socketManager, session_,
                                       channelSources_, channelController_, dmMessageController_, dmConversationController_, prompts_, this);
    pinController_->connectSignals();

    searchController_ = new SearchController(uiController->chatPage(), uiController, messageController, socketManager,
                                             session_, channelController_, this);
    searchController_->connectSignals();
    inboxController_ = new InboxController(uiController->chatPage(), uiController, messageController, socketManager, session_,
                                           channelController_, notificationController_, this);
    inboxController_->connectSignals();

    reactionController_ = new ReactionController(mainWindow, uiController, messageController, socketManager, session_,
                                                 dmMessageController_, prompts_, this);
    reactionController_->connectSignals();

    blockController_ = new BlockController(uiController, messageController, socketManager, prompts_, this);
    threadController_->connectSignals();

    savedController_ = new SavedController(uiController->chatPage(), uiController, channelController_, threadController_,
                                           dmConversationController_, notificationController_, session_, prompts_, this);
    savedController_->connectSignals();

    // My calendar, beside the notes in the Personal tab.
    myCalendarController_ = new MyCalendarController(session_, messageController, uiController, notificationController_, ui, this);
    myCalendarController_->connectSignals();

    // A message saved to a notebook keeps the server it was on, by its place in the server list and its name.
    notesController_->setSources(savedController_, [this]() -> NotesController::Server {
        model::SavedServer server;
        if (!socketManager->isConnected() || !serverListController_->serverManager().find(socketManager->connectedServerId(), server))
            return {};
        return { server.id, server.name.isEmpty() ? server.host : server.name, server.iconBase64 };
    });

    forwardController_ = new ForwardController(uiController->chatPage(), uiController, channelController_, threadController_,
                                               dmMessageController_, dmConversationController_, socketManager,
                                               attachmentTransfer_, session_, prompts_, this);
    forwardController_->connectSignals();

    channelViewersController_ = new ChannelViewersController(ui, messageController, socketManager, session_,
                                                             threadController_, this);
    channelViewersController_->connectSignals();

    cardController_ = new CardController(mainWindow, uiController, messageController, socketManager, session_, prompts_, this);
    cardController_->addList(uiController->getMessageModel(), static_cast<UiMessageDelegate*>(ui->listMessages->itemDelegate()));
    cardController_->addList(threadController_->model(),
                             static_cast<UiMessageDelegate*>(uiController->chatPage()->threadPanel()->view()->itemDelegate()));
    cardController_->connectSignals();

    // Polls and forms from either composer, where it writes.
    auto startCard = [this](const QString& kind, quint64 channelId) { cardController_->start(kind, channelId); };
    composerController_->setCardStarter(startCard);
    threadComposer_->setCardStarter(startCard);

    announcementController_ = new AnnouncementController(uiController->chatPage(), uiController, messageController, socketManager,
                                                         session_, channelSources_, channelController_, threadController_, composerController_,
                                                         attachmentTransfer_, prompts_, this);
    announcementController_->connectSignals();
    connect(announcementController_, &AnnouncementController::postReminded, notificationController_, &NotificationController::onPostReminder);
    connect(announcementController_, &AnnouncementController::postReminded, inboxController_, &InboxController::onPostReminded);

    forumController_ = new ForumController(uiController->chatPage(), uiController, messageController, socketManager,
                                           session_, threadController_, composerController_, attachmentTransfer_, prompts_, this);
    forumController_->connectSignals();
    connect(channelController_, &ChannelController::forumPostRequested, forumController_, &ForumController::openPost);

    // Replies to the forum posts this account follows are told of.
    notificationController_->setFollowedForumThreads([this](quint64 threadId) {
        const synapsys::model::Thread t = threadController_->knownThread(threadId);
        return t.followers.contains(static_cast<quint64>(session_->user().userId())) ? t.name : QString();
    });

    docsController_ = new DocsController(uiController->chatPage(), uiController, messageController, socketManager, session_,
                                         attachmentTransfer_, prompts_, this);
    docsController_->connectSignals();
    connect(messageController, &MessageController::attachmentLimitReceived, docsController_, &DocsController::setMaxFileBytes);

    listController_ = new ListController(uiController->chatPage(), uiController, messageController, socketManager, session_,
                                         threadController_, notificationController_, prompts_, this);
    listController_->connectSignals();
    // A channel message into a list, and back from the item to the message.
    connect(uiController, &UiController::addToListRequested, listController_, &ListController::addFromMessage);
    connect(listController_, &ListController::messageRequested, channelController_, &ChannelController::openMessage);

    mediaController_ = new MediaController(uiController->chatPage(), uiController, messageController, socketManager, session_,
                                           attachmentTransfer_, threadController_, reactionController_, prompts_, this);
    mediaController_->connectSignals();
    connect(mediaController_, &MediaController::openChannelRequested, this, &AppController::openChannel);
    connect(messageController, &MessageController::attachmentLimitReceived, mediaController_, &MediaController::setMaxFileBytes);

    // Calls in voice channels, and how they are shown.
    voiceController_ = new synapsys::controller::VoiceController(messageController, socketManager, session_, prompts_, this);
    voiceController_->connectSignals();
    voiceViewController_ = new synapsys::controller::VoiceViewController(voiceController_, uiController->chatPage(), ui->channelTree,
                                                                         uiController->getChannelModel(),
                                                                         uiController->getUsersTreeModel(), session_, channelSources_, this);
    voiceViewController_->connectSignals();

    // To another saved server in place: the header's menu, Ctrl+K, Ctrl+1–9 and Ctrl+Tab.
    serverSwitch_ = new ServerSwitchController(authController_, serverListController_, socketManager, messageController, session_,
                                               uiController, prompts_, mainWindow, this);
    ServerSwitchController::Hooks hooks;
    hooks.leave = [this] {
        // Friends this account shares its status with hear offline while the login still holds (17h), then, as
        // Disconnect does, a login not remembered ends its chain of tokens on the server.
        if (friendsController_) friendsController_->close();
        if (!authController_->isRememberedSession()) socketManager->sendLogout();
        leaveServer(false);
    };
    hooks.toSignInPage = [this] { disconnectFromServer(); };
    hooks.callPlace = [this] { return callPlace(); };
    hooks.leaveCall = [this] { voiceController_->leave(); };
    serverSwitch_->setHooks(std::move(hooks));
    serverSwitch_->connectSignals();
    connect(uiController->chatPage()->serverHeader(), &ServerHeader::serversRequested, this, &AppController::openServerMenu);

    // Or the column, as the user set it: the same switch, order and Add, Personal at its foot.
    using synapsys::theme::DisplayPrefs;
    ServerColumn* column = uiController->chatPage()->serverColumn();
    auto placeSwitcher = [this](DisplayPrefs::ServerSwitcher where) {
        uiController->chatPage()->setServerColumnShown(where == DisplayPrefs::ServerSwitcher::Column);
    };
    placeSwitcher(DisplayPrefs::instance().serverSwitcher());
    connect(&DisplayPrefs::instance(), &DisplayPrefs::serverSwitcherChanged, this, placeSwitcher);
    connect(column, &ServerColumn::serverPicked, serverSwitch_, &ServerSwitchController::switchTo);
    connect(column, &ServerColumn::addRequested, serverListController_, &ServerListController::addWhileSignedIn);
    connect(column, &ServerColumn::orderChanged, this, [this](const QStringList& ids) {
        if (serverListController_->serverManager().setOrder(ids)) serverListController_->populateServerList();
    });
    connect(column, &ServerColumn::menuRequested, this, [this](const QString& id, const QPoint& at) {
        if (serverSwitch_->isSwitching()) return;
        synapsys::ui::Menu menu(mainWindow);
        QAction* manage = menu.addAction(synapsys::ui::menuIcon(u"list"), text("action.manageServers"));
        QAction* remove = nullptr;
        if (id != serverSwitch_->currentServerId()) {
            menu.addSeparator();
            remove = synapsys::ui::Menu::markDanger(menu.addAction(text("action.removeServer")), u"del");
        }
        QAction* chosen = menu.exec(at);
        if (chosen == manage) openManageServers();
        else if (chosen && chosen == remove && !serverSwitch_->isSwitching()) serverListController_->removeServer(id);
    });
    connect(serverListController_, &ServerListController::serversChanged, this, &AppController::refreshServerColumn);
    connect(serverSwitch_, &ServerSwitchController::switchingChanged, this, &AppController::refreshServerColumn);
    connect(messageController, &MessageController::loginSuccessful, this, &AppController::refreshServerColumn, Qt::QueuedConnection);
    connect(voiceViewController_, &synapsys::controller::VoiceViewController::profileRequested, uiController, &UiController::showMemberCard);
    connect(voiceViewController_, &synapsys::controller::VoiceViewController::messageRequested, uiController, &UiController::requestStartDm);
    connect(voiceViewController_, &synapsys::controller::VoiceViewController::openChannelRequested, this, &AppController::openChannel);
    streamViewController_ = new synapsys::controller::StreamViewController(voiceController_, uiController->chatPage(),
                                                                           uiController->getUsersTreeModel(), session_, channelSources_, this);
    streamViewController_->connectSignals();

    // Watch together, in a streaming channel's call.
    watchController_ = new synapsys::controller::WatchController(uiController->chatPage(), uiController, messageController, socketManager,
                                                                 session_, voiceController_, streamViewController_, prompts_, this);
    watchController_->connectSignals();
    auto openVoiceSettings = [this] {
        onChangeProfileTriggered();
        if (auto* page = qobject_cast<UserSettingsPage*>(uiController->pages()->find(UserSettingsPage::pageKey())))
            page->showVoice();
    };
    connect(streamViewController_, &synapsys::controller::StreamViewController::voiceSettingsRequested, this, openVoiceSettings);

    // Calls in direct messages: their signals sealed in the conversation, their room through the voice controller.
    dmCallController_ = new synapsys::controller::DmCallController(voiceController_, dmMessageController_, dmConversationController_,
                                                                   uiController->chatPage(), uiController->getUsersTreeModel(),
                                                                   session_, prompts_, this);
    dmCallController_->setChannelNames([this](quint64 id) { return voiceViewController_->channelName(id); });
    dmCallController_->connectSignals();
    connect(dmCallController_, &synapsys::controller::DmCallController::voiceSettingsRequested, this, openVoiceSettings);

    // Calls with linked servers' people (17g-4): what this server offers for them, from the login.
    connect(messageController, &MessageController::ownCallFlagsReceived, dmCallController_, [this](bool host, bool relay) {
        dmCallController_->setOwnCallFlags({ host, relay });
    });
    connect(messageController, &MessageController::imagesStored, dmCallController_,
            &synapsys::controller::DmCallController::picturesChanged);

    // First contact (17b): contact links, the unverified banner, held requests; the words compared in a call.
    firstContactController_ = new synapsys::controller::FirstContactController(
        session_, dmSessionController_, dmMessageController_, dmConversationController_, socketManager,
        uiController->getUsersTreeModel(), uiController->chatPage(), prompts_, this);
    firstContactController_->setServerSource([this]() -> std::optional<synapsys::controller::FirstContactController::Server> {
        // The saved entry signed in to, as the user connects to it, and the key pinned for it.
        const QString id = socketManager->connectedServerId();
        if (id.isEmpty() || !session_->isAuthenticated()) return std::nullopt;
        for (const auto& saved : serverSwitch_->servers()) {
            if (saved.id != id) continue;
            QByteArray pinned = network::ServerTrustStore().pinnedKey(id);
            if (pinned.isEmpty()) pinned = socketManager->currentServerIdentityKey();
            return synapsys::controller::FirstContactController::Server{ saved.host, saved.port, pinned };
        }
        return std::nullopt;
    });
    firstContactController_->connectSignals();
    connect(uiController, &UiController::shareContactRequested, firstContactController_,
            &synapsys::controller::FirstContactController::openShare);
    // The key log (17b-2): heads followed and checked for consistency, swapped in verified conversations, the alarm.
    keyLogController_ = new synapsys::controller::KeyLogController(session_, socketManager, messageController, dmMessageController_,
                                                                   dmConversationController_, uiController->getUsersTreeModel(),
                                                                   uiController->chatPage(), this);
    keyLogController_->connectSignals();

    // --- Plexus DMs (17g-2) ---------------------------------------------------
    // Frames about people on linked servers: held for the servers' keys, their proofs checked by the key log.
    messageController->setPlexusHooks(
        [this] { return socketManager->holdMailboxFrame(); },
        [this](quint64 token) { socketManager->releaseMailboxFrame(token); },
        [this] { fetchPlexusPeers(); },
        [this](const QByteArray& serverKey, const QJsonObject& answer) { return keyLogController_->takeRemote(serverKey, answer); },
        [this](quint64 token, const std::function<void()>& read) { return socketManager->replayMailboxFrame(token, read); });
    connect(messageController, &MessageController::plexusPeersChanged, this, &AppController::fetchPlexusPeers);
    connect(messageController, &MessageController::deviceFrame, this, [this](quint32 magic, const QJsonObject& obj) {
        if (magic != MAGIC_DEVICE_HELLO_RESPONSE || obj.value("status").toString() != QLatin1String("success")) return;
        fetchPlexusPeers();

        // Held requests' previews not opened on an earlier connection are asked again (once per row per connection).
        dmSessionController_->retryPreviews();
    });
    connect(socketManager, &SocketManager::connectionEnded, messageController, &MessageController::clearPlexusParked);

    // Lookups, the first message riding in the request, and a held request's first message once accepted.
    connect(messageController, &MessageController::plexusLookupAnswered,
            dmSessionController_, &DmSessionController::onPlexusLookupAnswered);
    connect(dmSessionController_, &DmSessionController::remoteLookupDone, this,
            [this](const QString& address, synapsys::controller::dmwire::Lookup::Status status) { showRemoteLookup(address, int(status)); });
    connect(dmSessionController_, &DmSessionController::firstMessageAccepted,
            dmMessageController_, &DmMessageController::takeFirstMessage);
    dmMessageController_->setRemoteFirstHooks(
        [this](const QString& peer) { return dmSessionController_->awaitingFirst(peer); },
        [this](const QString& peer, const QJsonObject& first) { return dmSessionController_->sendRemoteFirst(peer, first); });
    connect(ui->dmConversationsView, &DmConversationsView::heldRequestAccepted,
            dmSessionController_, &DmSessionController::acceptRemoteHeld);

    // A request this account sent, canceled here or on another own device (17g-3b): its sends are no longer followed.
    connect(dmSessionController_, &DmSessionController::requestCanceled, dmMessageController_, &DmMessageController::forgetSendsTo);
    connect(dmMessageController_, &DmMessageController::requestCanceledElsewhere, dmSessionController_,
            &DmSessionController::takeCanceledElsewhere);

    // Where each remote send stands: queued at home, then delivered, expired or refused.
    connect(messageController, &MessageController::dmSendQueued, dmMessageController_, &DmMessageController::onSendQueued);
    connect(messageController, &MessageController::plexusDmStatus, dmMessageController_, &DmMessageController::onPlexusStatus);
    connect(messageController, &MessageController::dmSendRefused, dmMessageController_, &DmMessageController::onSendRefused);
    connect(messageController, &MessageController::plexusRefused, dmMessageController_, &DmMessageController::onPlexusRefused);

    // A linked server took a new key: each old conversation with its people says so, once (17g-2).
    connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::serverKeyChanged, this,
            [this](const QString& oldTag, const QString& alias) {
        const QString own = QString::number(session_->user().userId());
        for (const QString& peer : synapsys::controller::dmconv::peers(session_->dmAccountId(), own))
            if (network::peer::tagOf(peer) == oldTag) {
                dmMessageController_->recordServerKeyChanged(peer, alias);

                // Verified by a contact link for the old key (17g-3b): said so, as the link vouched for that key only.
                const auto identity = network::DmPeerIdentityStore::load(session_->dmAccountId(), peer, session_->dmMasterKey());
                if (identity.verified && identity.verifiedBy == QLatin1String("link") && !identity.linkServerFp.isEmpty())
                    dmMessageController_->recordLinkKeyOld(peer);
            }
    });

    // The boards' screens for it (17g-2b): New message, Requests, a linked server's person's header, panel and lines.
    plexusUiController_ = new synapsys::controller::PlexusUiController(session_, dmSessionController_, dmMessageController_,
                                                                       dmConversationController_, firstContactController_, uiController,
                                                                       uiController->getUsersTreeModel(), this);
    // This server's name as its saved entry has it (the server profile's name, kept current): the boards' "<home>",
    // and the label of one's own contact link (17g-3b).
    const auto homeName = [this] {
        model::SavedServer server;
        if (!serverListController_->serverManager().find(socketManager->connectedServerId(), server)) return QString();
        return synapsys::text::serverName(server.name.isEmpty() ? server.host : server.name);
    };
    plexusUiController_->setHomeName(homeName);
    firstContactController_->setHomeName(homeName);
    blockController_->setHomeName(homeName);
    plexusUiController_->setLeavePlace([this] { messageController->setCurrentChannelId(QString()); });

    // The profile panel's note says who relays a call when one can be made (17g-4b), as the call button has it.
    plexusUiController_->setCallWay([calls = QPointer<synapsys::controller::DmCallController>(dmCallController_)](const QString& peer) {
        return calls && calls->hostFor(peer) != synapsys::voice::callpeers::Host::None;
    });
    connect(messageController, &MessageController::ownCallFlagsReceived, plexusUiController_,
            &synapsys::controller::PlexusUiController::callWayChanged);
    plexusUiController_->connectSignals();
    connect(messageController, &MessageController::imagesStored, plexusUiController_,
            &synapsys::controller::PlexusUiController::picturesStored);

    // --- Plexus Hub (17g-5): the hubs, their channels and posts, and Settings › Plexus › Hubs ---------------
    hubController_->setSender([this](quint32 magic, const QJsonObject& body) { return socketManager->sendHubRequest(magic, body); });
    synapsys::controller::HubController::Identity hubIdentity;
    hubIdentity.serverKey = [this] { return socketManager->currentServerIdentityKey(); };
    hubIdentity.userId = [this] { return session_->user().userId() > 0 ? QString::number(session_->user().userId()) : QString(); };
    hubIdentity.username = [this] { return session_->user().username(); };
    // The account's identity signing key, the one the device list is signed with (DeviceList::sign).
    hubIdentity.signPrivateKey = [this] { return session_->dmIdentity().signPrivateKey; };
    hubIdentity.signPublicKey = [this] { return session_->dmIdentity().signPublicKey; };
    hubIdentity.accountId = [this] { return session_->dmAccountId(); };
    hubIdentity.masterKey = [this] { return session_->dmMasterKey(); };
    hubIdentity.homeName = homeName;
    // This server's own icon in its hubs, as its header shows it (17h-fix): its still picture, kept by its hash; hashed
    // again only when the picture changes.
    hubIdentity.homeIcon = [ui = QPointer<UiController>(uiController), last = std::make_shared<QPair<QString, QString>>()] {
        const QString still = ui ? ui->serverStill() : QString();
        if (still.isEmpty()) return QString();
        if (still != last->first) {
            const QString hash = synapsys::model::User::avatarHashOf(still);
            *last = qMakePair(still, synapsys::utils::AvatarStore::instance().put(hash, still) ? hash : QString());
        }
        return last->second;
    };
    // This server's member as the roster has them: a card of one's own server in a hub hosted elsewhere must match it.
    hubIdentity.localMember = [members = QPointer<UsersTreeModel>(uiController->getUsersTreeModel())](const QString& userId)
        -> std::optional<QPair<QString, QString>> {
        if (!members) return std::nullopt;
        const quint64 id = userId.toULongLong();
        const QString username = members->usernameOf(id);
        if (username.isEmpty()) return std::nullopt;
        const QString shown = members->shownNameOf(id);
        return qMakePair(username, shown == username ? QString() : shown);
    };
    hubController_->setIdentity(hubIdentity);
    connect(messageController, &MessageController::hubFrame, hubController_, &synapsys::controller::HubController::onFrame);
    connect(messageController, &MessageController::loginSuccessful, hubController_, [this] { hubController_->onConnected(); });
    connect(socketManager, &SocketManager::connectionEnded, hubController_, &synapsys::controller::HubController::onDisconnected);
    connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::serversChanged, hubController_,
            &synapsys::controller::HubController::peersChanged);
    // This server's members in a hub's members panel as the home members list shows them (17h-fix): presence, their own
    // status line, the name's role color, from the roster.
    HubSidePanel::setLocalLooks([members = QPointer<UsersTreeModel>(uiController->getUsersTreeModel())](const QString& userId)
        -> std::optional<HubSidePanel::LocalLook> {
        if (!members) return std::nullopt;
        const QModelIndex at = members->indexOfUser(userId.toULongLong());
        if (!at.isValid()) return std::nullopt;
        HubSidePanel::LocalLook look;
        look.status = at.data(UsersTreeModel::StatusRole).toInt();
        look.customStatus = at.data(UsersTreeModel::CustomStatusRole).toString();
        look.nameColor = at.data(UsersTreeModel::RoleColorRole).value<QColor>();
        return look;
    });
    connect(uiController->getUsersTreeModel(), &UsersTreeModel::membersChanged, this, [] { HubSidePanel::localLooksChanged(); });
    connect(uiController->getUsersTreeModel(), &UsersTreeModel::treeRebuilt, this, [] { HubSidePanel::localLooksChanged(); });
    // This server's icon came or changed: its hubs show it again (the list's badges, the chip, the members' group).
    connect(uiController, &UiController::serverIdentityChanged, hubController_, [this] { emit hubController_->hubsChanged(); });

    // Settings › Plexus › Hubs reads the operator's frames, while it is open.
    connect(messageController, &MessageController::hubFrame, this, [this](quint32 magic, const QJsonObject& obj) {
        auto* page = qobject_cast<ServerSettingsPage*>(uiController->pages()->find(ServerSettingsPage::pageKey()));
        if (!page) return;
        page->hubs()->setOwnKey(socketManager->currentServerIdentityKey());
        page->hubs()->onFrame(magic, obj);
    });

    hubUiController_ = new synapsys::controller::HubUiController(hubController_, uiController->chatPage(), session_, prompts_, this);
    hubUiController_->setChannelSources(channelSources_);
    hubUiController_->setHomeName(homeName);
    // The host's operator of a hub hosted here keeps its channels unsigned, as Settings does (17g-6a, C6).
    hubUiController_->setOperatorTest([this] { return session_->can(model::Administrator) || session_->isOwner(); });
    // An operator's block of a hub member of a server not linked here goes as Settings' does (17g-6a E2E).
    hubUiController_->setPlexusSender([this](quint32 magic, const QJsonObject& body) {
        socketManager->sendPlexusRequest(magic, body);
        return socketManager->isConnected();
    });
    connect(messageController, &MessageController::plexusFrame, hubUiController_, [this](quint32 magic, const QJsonObject& obj) {
        if (magic == MAGIC_PLEXUS_USER_BLOCK_RESPONSE) hubUiController_->onUserBlockAnswered(obj);
    });
    hubUiController_->setLeavePlace([this] { messageController->setCurrentChannelId(QString()); });
    hubUiController_->setReactionPicker([this](const QRect& anchor, std::function<void(const QString&)> chosen) {
        reactionController_->pick(anchor, std::move(chosen));
    });
    // Hub files (17g-6b): the composer's uploads and the posts' files go through the same transfer, within this
    // server's limit as it says it at login.
    hubUiController_->setTransfer(attachmentTransfer_);

    // 17h-fix: the composers' emoji picker and GIFs as the channel's, people's cards, conversations and blocks, links.
    hubUiController_->setGifService(gifService_);
    hubUiController_->setEmojiPicker([this](DynQTextEdit* composer) { uiController->openEmojiPicker(composer); });
    connect(uiController, &UiController::emojiSelected, hubUiController_, [this](const QString& glyph) {
        hubUiController_->emojiPicked(uiController->emojiTarget(), glyph);
    });
    connect(uiController, &UiController::customEmojiSelected, hubUiController_, [this](quint64 id) {
        hubUiController_->customEmojiPicked(uiController->emojiTarget(), id);
    });
    synapsys::controller::HubUiController::PeopleActions hubPeople;
    hubPeople.localCard = [this](quint64 userId, const QRect& anchor, bool leftOf) { return uiController->showMemberCardAt(userId, anchor, leftOf); };
    hubPeople.startDm = [this](const QString& peer, const QString& name) { dmSessionController_->requestStartDm(peer, name); };
    hubPeople.block = [this](const QString& peer, bool block) { blockController_->requestChangeKey(peer, block); };
    hubPeople.openLink = [this](const QString& href, const QString& words) { uiController->openMessageLink(href, words); };
    hubUiController_->setPeopleActions(hubPeople);

    // Hub calls (17g-6c): the call is VoiceController's; who is who and the sealed key come from the hub side.
    synapsys::controller::HubCallSide hubCalls;
    hubCalls.number = [this](const QString& hubKey, const QString& fp, const QString& userId) {
        namespace hw = synapsys::controller::hubwire;
        return hw::callNumber(fp, userId, hubController_->ownFingerprint(), hubController_->serverKeyOf(hubKey, fp));
    };
    hubCalls.openKey = [this](const QByteArray& sealed) {
        return synapsys::controller::hubwire::openCallKey(sealed, session_->dmIdentity().signPublicKey, session_->dmIdentity().signPrivateKey);
    };
    hubCalls.hostTag = [this](const QString& hostFp) {
        const auto server = network::PlexusPeersStore::instance().byFingerprint(hostFp);
        return server && server->key.size() == 32 ? network::peer::tagOfServerKey(server->key) : QString();
    };
    hubCalls.ownTag = [this] {
        const QByteArray own = socketManager->currentServerIdentityKey();
        return own.size() == 32 ? network::peer::tagOfServerKey(own) : QString();
    };
    hubCalls.ownFp = [this] { return hubController_->ownFingerprint(); };
    hubCalls.hostKey = [this](const QString& hostFp) {
        if (hostFp.isEmpty()) return socketManager->currentServerIdentityKey();
        const auto server = network::PlexusPeersStore::instance().byFingerprint(hostFp);
        return server && server->key.size() == 32 ? server->key : QByteArray();
    };
    hubCalls.isCallChannel = [this](const QString& hubKey, const QString& channel) {
        const auto* h = hubController_->hub(hubKey);
        const auto* c = hubController_->channel(hubKey, channel);
        return h && h->joined && c && c->isCall();
    };
    voiceController_->setHubSide(hubCalls);
    hubUiController_->setVoice(voiceController_);
    // A hub streaming call's windows, theatre and Start streaming are the channel page's controller's (17h-fix).
    if (auto* calls = hubUiController_->callUi()) calls->setStreamView(streamViewController_);
    connect(messageController, &MessageController::attachmentLimitReceived, hubUiController_,
            &synapsys::controller::HubUiController::setHomeMaxBytes);
    hubUiController_->connectSignals();
    if (auto* calls = hubUiController_->callUi()) {
        connect(messageController, &MessageController::ownCallFlagsReceived, calls, [calls](bool host, bool relay) {
            calls->setOwnFlags({ host, relay });
        });
        connect(messageController, &MessageController::loginSuccessful, calls, &synapsys::controller::HubCallUi::onConnected);
        connect(calls, &synapsys::controller::HubCallUi::voiceSettingsRequested, this, openVoiceSettings);
        calls->setErrorText([this](const QString& error) { return messageController->getErrorMessage(error); });
    }

    // --- Files, profiles, blocks and endings with linked servers' people (17g-3a) -----
    // Profiles: asked for after every PEERS answer and for each new remote conversation, once per connection.
    plexusPeopleController_ = new synapsys::controller::PlexusPeopleController(socketManager, messageController,
                                                                               dmConversationController_->model(), this);
    plexusPeopleController_->connectSignals();

    // A login's blocks of linked servers' people name their servers by fingerprint: taken once those are known.
    network::BlockedUsers::instance().setServerResolver([](const QString& fingerprint) {
        const auto server = network::PlexusPeersStore::instance().byFingerprint(fingerprint);
        return server ? server->tag : QString();
    });
    connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::serversChanged,
            &network::BlockedUsers::instance(), &network::BlockedUsers::resolvePending);

    // A card or menu that knows a linked server's person only by the model's number: the open conversation's.
    blockController_->setRemoteKeyOf([this](quint64 id) {
        const QString peer = session_->currentDmPeerId();
        return network::peer::isRemote(peer) && network::peer::numericId(peer) == id ? peer : QString();
    });

    // Files to a linked server's person: while their server takes them, the conversation open both ways, the
    // smaller of both limits (plexuspeople::fileCapBytes()).
    composerController_->setRemoteFileCap([this](const QString& peer, qint64 homeBytes) -> qint64 {
        const auto server = network::PlexusPeersStore::instance().byTag(network::peer::tagOf(peer));
        const bool accepted = !network::peer::isUnanswered(peer)
            && synapsys::controller::dmconv::exists(session_->dmAccountId(), peer, QString::number(session_->user().userId()))
            && !dmSessionController_->awaitingFirst(peer) && !dmSessionController_->requestOutstanding(peer);
        return synapsys::controller::plexuspeople::fileCapBytes(homeBytes, true, server && server->linked ? server->maxFileMb : 0,
                                                                accepted);
    });
    dmConversationController_->setAttachmentsAllowed([this](const QString& peer) { return composerController_->fileCapFor(peer) > 0; });
    dmConversationController_->setFileCap([this](const QString& peer) { return composerController_->fileCapFor(peer); });

    forwardController_->setDmTargetCheck([this](const QString& peer, const QVector<qint64>& sizes) {
        return synapsys::controller::plexuspeople::mayForwardTo(dmConversationController_->isClosed(peer), network::peer::isRemote(peer),
                                                                composerController_->fileCapFor(peer), sizes);
    });
    connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::serversChanged, this, [this] {
        if (network::peer::isRemote(session_->currentDmPeerId())) dmConversationController_->refreshDmComposerState();
    });

    // The home server closed a conversation (the person's account is gone there, or this server's operator blocked
    // them): its line first, while the conversation still says how it keeps history, then the conversation goes.
    connect(messageController, &MessageController::dmClosedByServer, this, [this](const QString& peer, bool forgotten) {
        const bool existed = synapsys::controller::dmconv::exists(session_->dmAccountId(), peer,
                                                                  QString::number(session_->user().userId()));
        if (existed) dmMessageController_->recordClosedByServer(peer, forgotten);
        dmSessionController_->closeByServer(peer);
        network::PlexusPeersStore::instance().forgetProfile(peer);
        if (existed) dmConversationController_->markClosed(peer);
    });
    connect(dmSessionController_, &DmSessionController::remotePendingChanged, this, [this](const QString& peer, bool pending) {
        dmMessageController_->sendOwnControl(synapsys::utils::DmControl::encodePeerPending(peer, pending));
    });
    connect(dmMessageController_, &DmMessageController::remotePendingElsewhere,
            dmSessionController_, &DmSessionController::takeRemotePendingElsewhere);
    connect(dmSessionController_, &DmSessionController::remoteNameLearned, this, [this](const QString& peer, const QString& name) {
        dmMessageController_->sendOwnControl(synapsys::utils::DmControl::encodePeerName(peer, name));
    });
    dmMessageController_->setFirstMessageHooks(
        [this](const QString& peer) { return dmSessionController_->keepFirstHere(peer); },
        [this](const QString& peer) { return dmSessionController_->reopenFirst(peer); });
    connect(plexusUiController_, &synapsys::controller::PlexusUiController::contactLinkOpened, this, &AppController::openContactLink);
    connect(plexusUiController_, &synapsys::controller::PlexusUiController::localNameUnknown, this, [this](const QString& name) {
        // One call: a name holding "%2" stays a name.
        prompts_->warn(tr("messageBox.noSuchMember.title"), tr("messageBox.noSuchMember.body").arg(name));
    });
    connect(plexusUiController_, &synapsys::controller::PlexusUiController::requestSettingsWanted, this, [this] {
        onChangeProfileTriggered();
        if (auto* page = qobject_cast<UserSettingsPage*>(uiController->pages()->find(UserSettingsPage::pageKey())))
            page->showPrivacy();
    });

    // Requests from other servers: the login profile's word, until a change is taken.
    connect(messageController, &MessageController::plexusRequestsReceived, this, [this](const QString& mode) { plexusRequests_ = mode; });

    // --- Friends (17h) --------------------------------------------------------
    // The list sealed on the devices (sync log friends:list); requests and answers as sealed DM markers; friends skip
    // the gate, "Only friends" drops the rest from linked servers; presence for friends on other servers who share it.
    friendsController_ = new synapsys::controller::DmFriendsController(session_, dmSessionController_, dmMessageController_,
                                                                       uiController->getUsersTreeModel(), this);
    friendsController_->setBlocker([this](const QString& peer) { blockController_->requestChangeKey(peer, true); });
    friendsController_->setHomeKeySource([this] {
        const QString id = socketManager->connectedServerId();
        QByteArray pinned = id.isEmpty() ? QByteArray() : network::ServerTrustStore().pinnedKey(id);
        return pinned.isEmpty() ? socketManager->currentServerIdentityKey() : pinned;
    });
    friendsController_->setHubSource([this](const QString& fp, const QString& userId) {
        QStringList out;
        if (!hubController_) return out;
        const QString member = synapsys::controller::hubwire::memberKey(fp, userId);
        for (const auto& hub : hubController_->hubs()) {
            if (hub.joined && hubController_->members(hub.key()).cards.contains(member)) out.append(hub.name);
        }
        return out;
    });
    friendsController_->connectSignals();

    // The page, its panel, Add friend, the Messages list's row and "Add friend" in people's menus (F2).
    synapsys::ui::FriendsUi::attach(friendsController_, uiController, session_,
                                    [this] { messageController->setCurrentChannelId(QString()); }, homeName, this);

    // The DM policy gates. Closed by the home server: nothing more goes there (a message, edit, reaction, pin, Retry or
    // forward), and a linked server's person's device sessions wait for the accept.
    DmGates gates;
    gates.closed = [this](const QString& peer) { return dmConversationController_->isClosed(peer); };
    gates.isFriend = [this](const QString& peer) { return friendsController_->isFriendPeer(peer); };
    gates.onlyFriends = [this] { return friendsController_->onlyFriends(); };
    gates.isFriendRequest = [this](const QString& peer) { return friendsController_->isIncomingPeer(peer); };
    dmMessageController_->setGates(gates);
    dmSessionController_->setGates(gates);
    connect(messageController, &MessageController::dmClosedByServer, friendsController_, [this](const QString& peer, bool forgotten) {
        if (forgotten) friendsController_->noteGone(peer);
    });
    connect(friendsController_, &synapsys::controller::DmFriendsController::recordChanged, this, [this] {
        if (syncLogController_) syncLogController_->noteItemsChanged(QStringLiteral("friends:"));
    });
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, friendsController_,
            &synapsys::controller::DmFriendsController::sendOffline);
    dmCallController_->setSafetyWords([this](const QString& peer) {
        return network::contact::safetyWords(dmSessionController_->safetyNumberFor(peer));
    });
    dmCallController_->setVerifier([this](const QString& peer) {
        return dmSessionController_->markVerified(peer, true, QStringLiteral("call"));
    });
    dmCallController_->setPinnedKeys([this](const QString& peer) {
        const auto pinned = network::DmPeerIdentityStore::load(session_->dmAccountId(), peer, session_->dmMasterKey());
        return pinned.isValid() ? pinned.dhPublicKey + pinned.signPublicKey : QByteArray();
    });

    // The short sounds of calls: who comes and goes, mute and deafen, streams.
    auto* voiceCues = new synapsys::controller::VoiceCues(voiceController_, session_, this);
    voiceCues->connectSignals();
    connect(dmCallController_, &synapsys::controller::DmCallController::peerAnswered, voiceCues, &synapsys::controller::VoiceCues::peerAnswered);
    connect(dmCallController_, &synapsys::controller::DmCallController::peerEnded, voiceCues, &synapsys::controller::VoiceCues::peerEnded);
    connect(static_cast<UiMessageDelegate*>(uiController->chatPage()->form()->listMessages->itemDelegate()),
            &UiMessageDelegate::callBackRequested, this, [this] {
                if (session_->isInDmConversation()) dmCallController_->call(session_->currentDmPeerId(), false);
            });

    // A voice channel's Voice tab in Channels settings: its settings come from the call side, and go back there.
    connect(uiController, &UiController::serverSettingsOpened, this, [this](ServerSettingsPage* page) {
        using synapsys::controller::VoiceChannelSetup;
        VoiceChannelEditor* editor = page->channels()->voiceEditor();

        // Saves and requests on their way when the connection ends get no answer: the sections are let go again.
        connect(socketManager, &synapsys::network::SocketManager::connectionEnded, page, &ServerSettingsPage::onConnectionEnded);
        auto fill = [this, editor](quint64 channelId) {
            const VoiceChannelSetup setup = voiceController_->setup(channelId);
            if (!setup.known) {
                // Not heard yet, or never: nothing of the channel shown before stays under this one's name.
                if (editor->channel() != channelId) editor->clear(channelId);
                return;
            }
            editor->setValues(channelId, { setup.bitrate, setup.tempRooms, setup.maxRooms, setup.defaultLimit, setup.videoCap,
                                           setup.maxStreams });
        };
        connect(page->channels(), &ChannelsSection::takeOverRequested, reflexController_, &synapsys::controller::ReflexController::takeOverChannel);
        connect(page->channels(), &ChannelsSection::voiceTabShown, editor, [this, fill](quint64 channelId) {
            voiceController_->requestRooms(channelId);
            fill(channelId);
        });
        connect(voiceController_, &synapsys::controller::VoiceController::roomsChanged, editor, [editor, fill](quint64 channelId) {
            if (channelId == editor->channel()) fill(channelId);
        });
        connect(editor, &VoiceChannelEditor::saveRequested, voiceController_, [this](quint64 channelId, const VoiceChannelEditor::Values& v) {
            VoiceChannelSetup setup = voiceController_->setup(channelId);
            setup.bitrate = v.bitrate;
            setup.tempRooms = v.tempRooms;
            setup.maxRooms = v.maxRooms;
            setup.defaultLimit = v.defaultLimit;
            setup.videoCap = v.videoCap;
            setup.maxStreams = v.maxStreams;
            voiceController_->saveVoiceSettings(channelId, setup);
        });
    });

    calendarController_ = new CalendarController(uiController->chatPage(), uiController, messageController, socketManager, session_,
                                                 notificationController_, prompts_, this);
    calendarController_->connectSignals();
    calendarController_->setVoice(voiceController_);
    calendarController_->setThreads(threadController_);

    // Which server this is, for copies of its events in My calendar: its icon made small once, not per look.
    auto icons = std::make_shared<QPair<QString, QString>>();
    calendarController_->setServerInfo([this, icons]() -> QJsonObject {
        model::SavedServer server;
        if (!socketManager->isConnected() || !serverListController_->serverManager().find(socketManager->connectedServerId(), server))
            return {};
        if (icons->first != server.iconBase64) *icons = { server.iconBase64, NotesController::thumbnail(server.iconBase64) };
        return QJsonObject{ { "serverId", server.id }, { "server", server.name.isEmpty() ? server.host : server.name },
                            { "serverIcon", icons->second } };
    });

    // From My calendar back to where a copy came from: that server's calendar channel, or the note.
    myCalendarController_->setWaysBack(
        [this](const QString& serverId, const QString& channelId) {
            const quint64 channel = channelId.toULongLong();
            return socketManager->isConnected() && socketManager->connectedServerId() == serverId && channel != 0
                && session_->channelIds().contains(channel) && session_->canIn(channel, model::ViewChannel);
        },
        [this](const QString& channelId, const QString& eventId, qint64 occurrence) {
            uiController->chatPage()->sidebarSwitch()->setPage(SidebarSwitch::Page::Channels);
            calendarController_->openEvent(channelId, eventId, occurrence);
            openChannel(channelId);
        },
        [this](const QString& notebookId, const QString& noteId) { notesController_->openAt(notebookId, noteId); });
    connect(uiController, &UiController::noteToCalendarRequested, myCalendarController_, &MyCalendarController::newFromNote);

    schedulingController_ = new SchedulingController(uiController->chatPage(), uiController, messageController, socketManager, session_,
                                                     calendarController_, notificationController_, prompts_, this);
    schedulingController_->connectSignals();

    rulesController_ = new RulesController(uiController->chatPage(), uiController, messageController, socketManager, session_,
                                           prompts_, this);
    rulesController_->connectSignals();

    rolesChannelController_ = new RolesChannelController(uiController->chatPage(), messageController, socketManager, session_,
                                                         prompts_, this);
    rolesChannelController_->connectSignals();

    templateImportController_ = new TemplateImportController(messageController, socketManager, session_, this);
    uiController->setTemplateImporter(templateImportController_);

    // The reflexes: their section's requests, and word when one pauses itself, wherever the user is.
    reflexController_ = new ReflexController(messageController, socketManager, session_, this);
    reflexController_->setMediaUploads(attachmentTransfer_, prompts_);
    connect(messageController, &MessageController::attachmentLimitReceived, reflexController_, &ReflexController::setMaxFileBytes);
    uiController->setReflexController(reflexController_);
    templateImportController_->setReflexController(reflexController_);
    connect(reflexController_, &ReflexController::pausedItself, this,
            [this](const QString&, const QString& name, const QString&, const QJsonObject&) {
        uiController->chatPage()->noticeBar()->showNotice(
            text("label.reflexPausedTitle").arg(name.isEmpty() ? text("label.aReflex") : name),
            text("label.reflexPausedBody"), text("button.openReflexes"), text("button.later"), QStringLiteral("reflex"));
    });
    reflexChatController_ = new ReflexChatController(uiController, messageController, reflexController_, session_, prompts_, this);
    reflexChatController_->addList(threadController_->model(),
                                   static_cast<UiMessageDelegate*>(uiController->chatPage()->threadPanel()->view()->itemDelegate()));
    connect(uiController, &UiController::picturesNeeded, messageController, &MessageController::requestPictures);

    connect(searchController_, &SearchController::threadMessageRequested, threadController_, &ThreadController::openAt);
    connect(inboxController_, &InboxController::threadMessageRequested, threadController_, &ThreadController::openAt);
    connect(threadController_, &ThreadController::messageWanted, channelController_, &ChannelController::openMessage);

    // Reactions in the thread go the same way as in its channel.
    auto* threadDelegate = static_cast<UiMessageDelegate*>(uiController->chatPage()->threadPanel()->view()->itemDelegate());
    connect(threadDelegate, &UiMessageDelegate::reactionToggled, reactionController_, &ReactionController::toggle);
    connect(threadDelegate, &UiMessageDelegate::reactionPickerRequested, reactionController_, &ReactionController::openPicker);

    // The server's emoji and stickers: the list from the server, the pictures
    // fetched by hash like avatars and kept the same way.
    auto& expressions = synapsys::utils::ExpressionCatalog::instance();
    MessageDocument::setCustomEmoji({
        [](quint64 id) { return synapsys::utils::ExpressionCatalog::instance().byId(id) != nullptr; },
        [](quint64 id, int edge, qreal ratio) { return synapsys::utils::ExpressionCatalog::instance().picture(id, edge, ratio); },
    });
    connect(messageController, &MessageController::expressionsReceived, &expressions, &synapsys::utils::ExpressionCatalog::setAll);
    connect(&expressions, &synapsys::utils::ExpressionCatalog::picturesNeeded, messageController, &MessageController::requestPictures);
    connect(messageController, &MessageController::imagesStored, &expressions, &synapsys::utils::ExpressionCatalog::picturesStored);

    connect(uiController, &UiController::presenceChosen, presenceController_, &PresenceController::choose);

    composerController_->connectSignals();
    notesController_->connectSignals();
    readingController_->connectSignals(composerController_);
    connect(readingController_, &ReadingController::aboutServerRequested, this, [this] { showAboutServer(true); });
    notifyController_->connectSignals();
    connect(uiController, &UiController::shortcutsRequested, readingController_, &ReadingController::openShortcuts);
    threadComposer_->connectSignals();

    dmIdentityController_->connectSignals();
    dmSessionController_->connectSignals();
    dmMessageController_->connectSignals();
    dmConversationController_->connectSignals();

    serverListController_->populateServerList();
    authController_->tryAutoLogin();
}

// --- Sync log (17d-2) ---

void AppController::wireSyncLog() {
    using synapsys::controller::SyncLogController;
    using synapsys::network::FunctionAdapter;
    SyncLogController* sync = syncLogController_;

    // The stores: each behind its adapter; those the controllers hold, through two functions each.
    synapsys::network::SyncAdapters adapters;
    adapters.push_back(std::make_unique<synapsys::network::NotesAdapter>());
    adapters.push_back(std::make_unique<synapsys::network::FavouritesAdapter>());
    adapters.push_back(std::make_unique<synapsys::network::NotifyAdapter>());
    adapters.push_back(std::make_unique<synapsys::network::SavedAdapter>());
    adapters.push_back(std::make_unique<synapsys::network::DeviceNamesAdapter>([this](const QString& device, const QString& name) {
        devicesController_->onOwnDeviceNamed(device, name);
    }));
    adapters.push_back(std::make_unique<synapsys::network::VerifiedAdapter>([this](const QString& peer, bool verified) {
        dmConversationController_->onConversationVerifiedChanged(peer, verified);
    }));
    adapters.push_back(std::make_unique<synapsys::network::HintAdapter>());
    adapters.push_back(std::make_unique<synapsys::network::PrefAdapter>());
    adapters.push_back(std::make_unique<synapsys::network::AgreementAdapter>([this](const QString& peer, bool ephemeral) {
        dmConversationController_->onHistoryModeChanged(peer, ephemeral);
    }));
    adapters.push_back(std::make_unique<FunctionAdapter>(QStringLiteral("read:channel:"), [this](const QString& within) {
        QMap<QString, QJsonValue> out;
        const QHash<QString, QString> positions = channelUnreadController_->readPositions();
        for (auto it = positions.constBegin(); it != positions.constEnd(); ++it) {
            const QString key = synapsys::network::SyncKeys::read(QStringLiteral("channel"), it.key());
            if (!key.isEmpty() && key.startsWith(within)) out.insert(key, it.value());
        }
        return out;
    }, [this](const QString& key, const QJsonValue& value) {
        return value.isString() && channelUnreadController_->applySyncedRead(key.mid(13), value.toString());
    }));
    adapters.push_back(std::make_unique<FunctionAdapter>(QStringLiteral("read:dm:"), [this](const QString& within) {
        // The last message read: {ts, id}, its sender's time and its id.
        QMap<QString, QJsonValue> out;
        const auto positions = dmConversationController_->readPositions();
        for (auto it = positions.constBegin(); it != positions.constEnd(); ++it) {
            const QString key = synapsys::network::SyncKeys::read(QStringLiteral("dm"), it.key());
            if (!key.isEmpty() && key.startsWith(within))
                out.insert(key, QJsonObject{ { "ts", static_cast<double>(it->ts) }, { "id", it->id } });
        }
        return out;
    }, [this](const QString& key, const QJsonValue& value) {
        // Read there up to it: what was sent no later is read here. An older device's count is not a position.
        const QJsonObject v = value.toObject();
        const qint64 ts = static_cast<qint64>(v.value("ts").toDouble());
        const QString id = v.value("id").toString();
        if (!value.isObject() || ts <= 0 || id.isEmpty() || id.size() > 64) return false;
        return dmConversationController_->applySyncedReadPosition(key.mid(8), { ts, id });
    }));
    adapters.push_back(std::make_unique<FunctionAdapter>(QStringLiteral("pin:"), [this](const QString& within) {
        // Per conversation only ("pin:<peer>:"), when it says its pins changed.
        QMap<QString, QJsonValue> out;
        const QString peer = within.mid(4).section(QLatin1Char(':'), 0, 0);
        if (peer.isEmpty() || session_->dmAccountId().isEmpty()) return out;
        try {
            for (const auto& r : network::DmHistoryStore::load(session_->dmAccountId(), peer, session_->dmMasterKey())) {
                if (!r.event.isEmpty() || r.id.isEmpty() || r.pinnedAtMs == 0) continue;
                const QString key = synapsys::network::SyncKeys::pin(peer, r.id);
                if (!key.isEmpty() && key.startsWith(within))
                    out.insert(key, QJsonObject{ { "at", static_cast<double>(r.pinnedAtMs) }, { "by", r.pinnedBy } });
            }
        } catch (const std::exception&) {
        }
        return out;
    }, [this](const QString& key, const QJsonValue& value) {
        const QString rest = key.mid(4);
        const qsizetype colon = rest.indexOf(QLatin1Char(':'));
        if (colon <= 0) return false;
        const QJsonObject v = value.toObject();
        return dmMessageController_->adoptSyncedPin(rest.left(colon), rest.mid(colon + 1),
                                                    value.isNull() ? 0 : static_cast<qint64>(v.value("at").toDouble()),
                                                    v.value("by").toString());
    }, false));
    // The friends record (17h): one item, merged per person; the controller exists by the time the log runs.
    adapters.push_back(std::make_unique<FunctionAdapter>(QStringLiteral("friends:"), [this](const QString& within) {
        QMap<QString, QJsonValue> out;
        const QString key = synapsys::network::SyncKeys::friends();
        if (!friendsController_ || !key.startsWith(within)) return out;
        const QJsonObject record = friendsController_->record();
        if (!record.isEmpty() && (!record.value("e").toArray().isEmpty() || record.contains("of"))) out.insert(key, record);
        return out;
    }, [this](const QString& key, const QJsonValue& value) {
        return key == synapsys::network::SyncKeys::friends() && friendsController_ && friendsController_->applyRecord(value);
    }));
    sync->setAdapters(std::move(adapters));

    // The conversations, without the controller knowing theirs.
    const auto keptBoth = [this](const QString& peer) {
        bool readable = true;
        const auto state = dmconv::state(session_->dmAccountId(), peer, session_->dmMasterKey(), &readable);
        return readable && state.keepOutgoing && state.keepIncoming
            && dmconv::exists(session_->dmAccountId(), peer, QString::number(session_->user().userId()));
    };
    SyncLogController::MessageHooks hooks;
    hooks.adopt = [this](const QString& peer, const QList<SyncLogController::Message>& messages) {
        QList<DmMessageController::SyncedMessage> list;
        list.reserve(messages.size());
        for (const auto& m : messages) list.append({ m.id, m.own, m.body, m.timestampMs });
        return dmMessageController_->adoptSyncedMessages(peer, list);
    };
    hooks.edit = [this](const QString& peer, const QString& id, const QString& body) {
        return dmMessageController_->adoptSyncedEdit(peer, id, body);
    };
    hooks.removal = [this](const QString& peer, const QString& id) { return dmMessageController_->adoptSyncedRemoval(peer, id); };
    hooks.keptBoth = keptBoth;
    hooks.keptPeers = [this, keptBoth] {
        QStringList out;
        for (const QString& peer : dmconv::peers(session_->dmAccountId(), QString::number(session_->user().userId())))
            if (keptBoth(peer)) out << peer;
        return out;
    };
    sync->setMessageHooks(hooks);
    sync->setOwnControlSender([this](const QString& marker) { return dmMessageController_->sendOwnControl(marker); });
    sync->setSiblingSource([this] {
        QList<SyncLogController::Sibling> out;
        for (const auto& d : devicesController_->devices())
            if (!d.thisDevice) out.append({ d.deviceId, d.lastActiveMs });
        return out;
    });
    sync->setDeviceListSource([this] { return devicesController_->deviceIds(); }, [this] { devicesController_->refresh(); });
    sync->connectSignals();

    // What changes, told: messages kept, the stores' own signals; the rest is found by the scan.
    connect(dmMessageController_, &DmMessageController::messageKept, sync, &SyncLogController::onMessageKept);
    connect(dmMessageController_, &DmMessageController::messageEditKept, sync, &SyncLogController::onMessageEditKept);
    connect(dmMessageController_, &DmMessageController::messageRemovalKept, sync, &SyncLogController::onMessageRemovalKept);
    connect(dmMessageController_, &DmMessageController::syncHeadReceived, sync, &SyncLogController::onSyncHead);
    connect(dmMessageController_, &DmMessageController::historyMerged,
            dmConversationController_, &DmConversationController::reloadShownHistory);
    connect(dmMessageController_, &DmMessageController::pinsChanged, sync,
            [sync](const QString& peer) { sync->noteItemsChanged(QStringLiteral("pin:%1:").arg(peer)); });
    connect(dmMessageController_, &DmMessageController::historyModeChanged, sync, [sync] { sync->noteItemsChanged(QStringLiteral("agree:")); });
    connect(dmSessionController_, &DmSessionController::conversationVerifiedChanged, sync,
            [sync] { sync->noteItemsChanged(QStringLiteral("verified:")); });
    connect(&network::MemberNotes::instance(), &network::MemberNotes::changed, sync, [sync] { sync->noteItemsChanged(QStringLiteral("note:")); });
    connect(&network::FirstContactStore::instance(), &network::FirstContactStore::hintsChanged, sync,
            [sync] { sync->noteItemsChanged(QStringLiteral("hint:")); });
    connect(&network::FirstContactStore::instance(), &network::FirstContactStore::verifiedOnlyChanged, sync,
            [sync] { sync->noteItemsChanged(QStringLiteral("pref:")); });
    connect(&network::FavouriteChannels::instance(), &network::FavouriteChannels::changed, sync,
            [sync] { sync->noteItemsChanged(QStringLiteral("fav:")); });
    connect(&network::NotifySettings::instance(), &network::NotifySettings::changed, sync,
            [sync] { sync->noteItemsChanged(QStringLiteral("notify:")); });
    connect(&network::SavedMessages::instance(), &network::SavedMessages::changed, sync,
            [sync] { sync->noteItemsChanged(QStringLiteral("saved:")); });
    connect(devicesController_, &synapsys::controller::DevicesController::renamed, sync,
            [sync] { sync->noteItemsChanged(QStringLiteral("devname:")); });
    connect(devicesController_, &synapsys::controller::DevicesController::devicesChanged, sync,
            [this, sync] { sync->onDeviceList(devicesController_->deviceIds()); });
    connect(devicesController_, &synapsys::controller::DevicesController::removed, sync, [sync](const QString& device) {
        sync->onDeviceRemoved(device);
        sync->noteItemsChanged(QStringLiteral("devname:"));
    });
    connect(dmMessageController_, &DmMessageController::messageArrived, dmConversationController_,
            &DmConversationController::onMessageArrived);
    connect(dmConversationController_, &DmConversationController::readPositionChanged, sync,
            [sync] { sync->noteItemsChanged(QStringLiteral("read:dm:")); });
    connect(channelUnreadController_, &ChannelUnreadController::anyUnreadChanged, sync,
            [sync] { sync->noteItemsChanged(QStringLiteral("read:")); });

    // Runs while the account is open and this device linked; a dropped connection holds what is out.
    connect(dmIdentityController_, &DmIdentityController::identityReady, sync, &SyncLogController::start);
    connect(dmIdentityController_, &DmIdentityController::masterKeyReplaced, sync, &SyncLogController::onMasterKeyReplaced);
    connect(socketManager, &SocketManager::reconnecting, sync, [sync](int, int, int) { sync->onConnectionLost(); });

    // The banner over a kept conversation while a gap is open.
    connect(sync, &SyncLogController::gapsChanged, this, &AppController::refreshSyncGapBanner);
    connect(session_, &synapsys::session::ClientSession::currentDmPeerChanged, this, &AppController::refreshSyncGapBanner);
    connect(dmMessageController_, &DmMessageController::historyModeChanged, this, &AppController::refreshSyncGapBanner);
}

void AppController::refreshSyncGapBanner() {
    const QString peer = session_->currentDmPeerId();
    bool shown = false;
    if (syncLogController_->gapsVisible() && !peer.isEmpty()) {
        bool readable = true;
        const auto state = dmconv::state(session_->dmAccountId(), peer, session_->dmMasterKey(), &readable);
        shown = readable && state.keepOutgoing && state.keepIncoming;
    }
    uiController->chatPage()->setSyncGapShown(shown);
}

// --- Session teardown, the one operation that has to reach every controller ---

void AppController::disconnectFromServer() {
    leaveServer(true);
}

void AppController::leaveServer(bool toSignIn) {
    // Friends this account shares its status with hear it went offline, while the connection is up (17h).
    if (friendsController_) friendsController_->close();

    // Written out while the key that seals it is still held.
    syncLogController_->stop();
    appLock_->endSession();
    composerController_->resetComposerMode();
    threadComposer_->resetComposerMode();

    // A deletion asked for on this connection is not answered on the next.
    accountDeletionAsked_ = false;
    ownerWelcomeDue_ = false;
    recoveryReplacementDue_ = false;
    provisionedAfterRecovery_ = false;
    codeWraps_.reset();
    startOverCodesDue_ = startOverCodesLine_ = false;
    if (!startOverCredential_.isEmpty()) {
        startOverCredential_.detach();
        sodium_memzero(startOverCredential_.data(), static_cast<size_t>(startOverCredential_.size()) * sizeof(QChar));
    }
    startOverCredential_.clear();

    typingController_->resetAll();
    channelUnreadController_->reset();
    uiController->getMessageModel()->setOwnUserId(0);
    synapsys::utils::ExpressionCatalog::instance().clear();

    dmIdentityController_->clearLocalPrekeys();
    dmIdentityController_->resetPending(!session_->isAuthenticated());
    dmSessionController_->clearPendingRequests();
    dmMessageController_->clearPending();
    devicesController_->resetPending();
    linkController_->resetPending();
    // Not signed in yet: this is the reset a sign-in starts with, and a recovery made on the login
    // page (17d-3, flow A) goes on with that sign-in.
    codeRecoveryController_->resetPending(!session_->isAuthenticated());
    authController_->forgetPendingLogin();

    // Before the rows go: the counts are saved from them.
    dmConversationController_->resetUnreadState();
    dmConversationController_->model()->removeRows(0, dmConversationController_->model()->rowCount());

    socketManager->disconnectFromServer();

    // Before the files they read from are cleared: they belong to this login.
    VideoPlayerDialog::closeAll();
    SoundQueue::stopAll();
    attachmentTransfer_->reset();
    attachmentTransfer_->clearHubFiles();
    gifService_->reset();
    gifService_->setAvailable(false);
    synapsys::utils::AttachmentImages::instance().clear();
    synapsys::utils::AttachmentFiles::instance().clear();
    network::GifFavorites::instance().close();
    network::FavouriteChannels::instance().close();
    network::NotifySettings::instance().close();
    network::MemberNotes::instance().close();
    network::SavedMessages::instance().close();
    network::FirstContactStore::instance().close();
    network::PlexusPeersStore::instance().close();
    if (dmMessageController_) dmMessageController_->forgetSendStates();
    messageController->clearPlexusParked();
    if (hubController_) hubController_->onSignedOut();
    if (firstContactController_) firstContactController_->reset();
    if (keyLogController_) keyLogController_->reset();
    network::KeyLogStore::instance().close();
    network::BlockedUsers::instance().clear();
    network::BlockedUsers::instance().closeLocal();
    uiController->getMessageModel()->clear();

    // Written out and dropped from memory before the key that seals them goes;
    // a rotation still sealing again stops first, and goes on at the next sign-in.
    network::VaultRotation::stop();
    network::DmHistoryStore::closeAll();
    network::LocalVault::forgetKeys();

    // Drops user, channel, DM peer, ephemeral caches/dividers, pending DM
    // modes, and scrubs the DM identity + storage password. A switch keeps
    // what was left written, under its server; a sign-out nothing.
    for (ComposerController* composer : { composerController_, threadComposer_ }) composer->setKeepDrafts(!toSignIn);
    session_->clear();
    for (ComposerController* composer : { composerController_, threadComposer_ }) composer->setKeepDrafts(false);

    if (toSignIn) uiController->showAuthUI();
    else uiController->showSwitchingUI();
}

QString AppController::callPlace() const {
    using synapsys::controller::VoiceController;
    if (voiceController_->phase() == VoiceController::Phase::Out) return {};
    if (voiceController_->dmPeer() != 0) return text("label.switchCallPlaceDm");

    // A hub call (17g-6c): "Workbench · Open Workshop".
    if (voiceController_->inHubCall() && hubUiController_ && hubUiController_->callUi()) {
        const QString where = hubUiController_->callUi()->callWhere();
        if (!where.isEmpty()) return where;
    }

    // "Lounge", or "Lounge › Raid team" in a room.
    const quint64 channel = voiceController_->channel();
    QString place = voiceViewController_->channelName(channel);
    const quint64 me = quint64(session_->user().userId());
    for (const auto& member : voiceController_->members(channel))
        if (member.userId == me && member.roomId != 0)
            place += QStringLiteral(" \u203A ") + voiceViewController_->roomName(channel, member.roomId);
    return place.isEmpty() ? text("label.switchCallPlaceDm") : place;
}

void AppController::openServerMenu(const QPoint& at) {
    if (!session_->isAuthenticated()) return;

    // Each saved server, a tick on this one, a lock where it asks for the password; then Add, and Disconnect last.
    using synapsys::ui::ServerMenuEntry;
    QVector<ServerMenuEntry> rows;
    const QString here = serverSwitch_->currentServerId();
    const QVector<synapsys::model::SavedServer> servers = serverSwitch_->servers();
    for (int i = 0; i < servers.size(); ++i) {
        const synapsys::model::SavedServer& server = servers.at(i);
        ServerMenuEntry row;
        row.id = server.id;
        row.name = synapsys::text::serverName(server.name.isEmpty() ? server.host : server.name);
        row.address = network::ServerAddress{ server.host, server.port }.text();
        row.iconBase64 = server.iconBase64;
        row.keys = i < 9 ? text("label.serverKeys").arg(i + 1) : QString();
        row.current = server.id == here;
        row.asksPassword = AuthController::savedSignIn(server.id).asksPassword;
        if (row.current && row.asksPassword) row.note = text("label.needsPasswordBack");
        rows.append(row);
    }

    synapsys::ui::Menu menu(mainWindow);
    menu.setObjectName(QStringLiteral("serverMenu"));
    QString picked;
    synapsys::ui::addServerRows(menu, rows, [&picked](const QString& id) { picked = id; });
    menu.addSeparator();
    QAction* add = menu.addAction(synapsys::ui::menuIcon(u"plus"), text("action.addServer"));
    QAction* manage = menu.addAction(synapsys::ui::menuIcon(u"list"), text("action.manageServers"));
    menu.addSeparator();
    QAction* leave = synapsys::ui::Menu::markDanger(menu.addAction(text("action.disconnect")), u"logout");

    // Acted on once the menu is gone: a switch may ask something first.
    QAction* chosen = menu.exec(at);
    if (chosen == add) serverListController_->addWhileSignedIn();
    else if (chosen == manage) openManageServers();
    else if (chosen == leave) signOut();
    else if (!picked.isEmpty()) serverSwitch_->switchTo(picked);
}

void AppController::openManageServers() {
    // Not while switching: the servers left and gone to stay saved until it is over.
    if (serverSwitch_->isSwitching()) return;

    // The list as the dialog shows it, after whatever it just asked for.
    auto entries = [this] {
        QVector<ManageServersDialog::Entry> out;
        const QString here = serverSwitch_->currentServerId();
        for (const synapsys::model::SavedServer& server : serverSwitch_->servers()) {
            ManageServersDialog::Entry e;
            e.id = server.id;
            e.name = synapsys::text::serverName(server.name.isEmpty() ? server.host : server.name);
            e.address = network::ServerAddress{ server.host, server.port }.text();
            e.iconBase64 = server.iconBase64;
            e.current = server.id == here;
            out.append(e);
        }
        return out;
    };

    ManageServersDialog::Actions actions;
    actions.reorder = [this, entries](const QStringList& ids) {
        if (serverListController_->serverManager().setOrder(ids)) serverListController_->populateServerList();
        return entries();
    };
    actions.remove = [this, entries](const QString& id) {
        if (id != serverSwitch_->currentServerId() && !serverSwitch_->isSwitching()) serverListController_->removeServer(id);
        return entries();
    };
    actions.clearTrust = [this](const QString& id) { serverListController_->clearTrust(id); };

    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(new ManageServersDialog(entries(), std::move(actions)), mainWindow, options);
}

void AppController::refreshServerColumn() {
    QVector<ServerColumn::Entry> badges;
    const QString here = serverSwitch_->currentServerId();
    for (const synapsys::model::SavedServer& server : serverSwitch_->servers()) {
        ServerColumn::Entry e;
        e.id = server.id;
        e.name = synapsys::text::serverName(server.name.isEmpty() ? server.host : server.name);
        e.iconBase64 = server.iconBase64;
        e.address = network::ServerAddress{ server.host, server.port }.text();
        e.current = server.id == here;
        e.asksPassword = AuthController::savedSignIn(server.id).asksPassword;
        badges.append(e);
    }
    uiController->chatPage()->serverColumn()->setServers(badges);
}

synapsys::controller::FriendsController* AppController::friendsController() const {
    return friendsController_;
}

void AppController::signOut() {
    // Offline to friends first, while the login holds (17h); a remembered session's token is the one the next start
    // logs in with.
    if (friendsController_) friendsController_->close();
    if (!authController_->isRememberedSession()) socketManager->sendLogout();
    disconnectFromServer();
}

// --- Profile ---

void AppController::onChangeProfileTriggered() {
    ui::PageStack* pages = uiController->pages();
    if (pages->raise(UserSettingsPage::pageKey())) return;

    // Built on every open, and gone on close: one kept from an earlier open
    // would show the profile as it was then.
    auto* page = new UserSettingsPage(session_->user(), *socketManager, session_,
                                      uiController->getThemeManager(), uiController->getTranslationManager());
    page->voice()->attach(voiceController_->engine(), [this] { voiceController_->reloadSettings(); });
    page->devices()->attach(devicesController_, linkController_, socketManager, session_->user().shownName());
    page->devices()->attachSync(syncLogController_);
    page->setCodeWrapsMissing(codeWraps_.has_value() && !*codeWraps_);

    connect(page, &UserSettingsPage::passwordChangeSubmitted,
            dmIdentityController_, &DmIdentityController::onPasswordChangeSubmitted);
    connect(page, &UserSettingsPage::localKeysReplaceRequested,
            dmIdentityController_, &DmIdentityController::replaceLocalKeys);
    connect(dmIdentityController_, &DmIdentityController::localKeysReplaced,
            page, &UserSettingsPage::onLocalKeysReplaced);
    connect(page, &UserSettingsPage::backupCodeRegenerationRequested, socketManager,
            [this](const QString& currentHash) { socketManager->sendBackupCodeRegenerate(currentHash); });
    connect(page, &UserSettingsPage::recoveryProvisionRequested,
            socketManager, &SocketManager::sendRecoveryProvision);

    // Remembered, so that an answer to a deletion this client never asked
    // for, which would wipe every local trace of the account, is ignored.
    connect(page, &UserSettingsPage::accountDeletionRequested, this,
            [this](const QString& currentHash, bool removeMessages, bool removeMetadata) {
                accountDeletionAsked_ = true;
                socketManager->sendAccountDelete(currentHash, removeMessages, removeMetadata);
            });

    connect(page, &UserSettingsPage::disconnectRequested,
            this, &AppController::signOut);

    // First contact (17b): one's contact link, and whether requests from people not verified wait.
    page->setVerifiedOnly(network::FirstContactStore::instance().verifiedOnly());
    connect(page, &UserSettingsPage::shareContactRequested, firstContactController_,
            &synapsys::controller::FirstContactController::openShare);
    connect(page, &UserSettingsPage::verifiedOnlyChanged, this, [](bool on) { network::FirstContactStore::instance().setVerifiedOnly(on); });
    connect(&network::FirstContactStore::instance(), &network::FirstContactStore::verifiedOnlyChanged, page, &UserSettingsPage::setVerifiedOnly);

    // Requests from other servers (17g-2): sent as chosen; shown as the server took it, or back as it was.
    // "Only friends" (17h) is the client's: the server keeps "linked" (friend requests still arrive) and this client
    // drops the rest; the page shows "friends" while it holds.
    const auto shownRequests = [this] {
        return friendsController_ && friendsController_->onlyFriends() && plexusRequests_ == QLatin1String("linked")
            ? QStringLiteral("friends") : plexusRequests_;
    };
    page->setPlexusRequests(shownRequests());
    connect(page, &UserSettingsPage::plexusRequestsChanged, this,
            [this, shownRequests, page = QPointer<UserSettingsPage>(page)](const QString& mode) {
        const bool friendsOnly = mode == QLatin1String("friends");
        const QString serverMode = friendsOnly ? QStringLiteral("linked") : mode;
        if (friendsController_) friendsController_->setOnlyFriends(friendsOnly);
        if (serverMode == plexusRequests_) {
            if (page) page->setPlexusRequests(shownRequests());
            return;
        }
        if (!socketManager->sendPlexusDmFrame(MAGIC_PLEXUS_REQUESTS_SET, QJsonObject{ { "mode", serverMode } }) && page)
            page->setPlexusRequests(shownRequests());
    });
    connect(messageController, &MessageController::plexusRequestsSetAnswered, page,
            [this, shownRequests, page = QPointer<UserSettingsPage>(page)](bool ok, const QString& mode, const QString&) {
        if (ok && (mode == QLatin1String("linked") || mode == QLatin1String("off"))) plexusRequests_ = mode;
        if (page) page->setPlexusRequests(shownRequests());
    });
    if (friendsController_)
        connect(friendsController_, &synapsys::controller::FriendsController::onlyFriendsChanged, page,
                [shownRequests, page = QPointer<UserSettingsPage>(page)](bool) {
            if (page) page->setPlexusRequests(shownRequests());
        });

    // The app lock is this device's, for this account.
    page->privacy()->setAppLock(appLock_->enabled(), appLock_->idleMinutes());
    connect(page->privacy(), &ui::PrivacySection::appLockChanged, appLock_, &AppLockController::apply);

    // The blocked list by the names the member list knows; Unblock goes where every other unblock goes.
    page->privacy()->setLookup([members = QPointer<UsersTreeModel>(uiController->getUsersTreeModel())](quint64 userId) {
        ui::PrivacySection::Person person;
        if (!members) return person;
        const QModelIndex at = members->indexOfUser(userId);
        if (!at.isValid()) return person;
        person.shownName = at.data(UsersTreeModel::ShownNameRole).toString();
        person.username = at.data(UsersTreeModel::UsernameRole).toString();
        person.avatarBase64 = at.data(UsersTreeModel::AvatarBase64Role).toString();
        return person;
    });
    // The muted list by the names the chat knows: a channel's, a category's, a person's.
    page->notifications()->setNames([this](network::NotifySettings::Kind kind, const QString& id) -> QString {
        const quint64 number = id.toULongLong();
        if (kind == network::NotifySettings::Kind::Dm && network::peer::isRemote(id))
            return network::PlexusPeersStore::instance().shownName(id);
        if (kind == network::NotifySettings::Kind::Dm) {
            const UsersTreeModel* members = uiController->getUsersTreeModel();
            return members ? members->shownNameOf(number) : QString();
        }
        if (kind == network::NotifySettings::Kind::Category) {
            const QStandardItemModel* channels = uiController->getChannelModel();
            for (int row = 0; channels && row < channels->rowCount(); ++row)
                if (channels->item(row)->data(PersistentIdRole).toString() == id) return channels->item(row)->text();
            return QString();
        }
        return QStringLiteral("#") + uiController->getMessageModel()->nameForChannelId(number);
    });
    connect(page->privacy(), &ui::PrivacySection::unblockRequested, uiController, [this](quint64 userId) {
        uiController->requestBlockChange(userId, false);
    });
    connect(page, &UserSettingsPage::plexusUnblockRequested, uiController, [this](const QString& peerKey) {
        if (network::peer::isRemote(peerKey)) uiController->requestBlockChangeKey(peerKey, false);
    });
    connect(messageController, &MessageController::updateSuccessful,
            page, [page](const User&) { page->onUpdateSucceeded(); });
    connect(messageController, &MessageController::updateFailed,
            page, [page](const QString&) { page->onUpdateFailed(); });

    pages->open(page);
}

void AppController::onAccountDeleted() {
    // Only an answer to a request from here: the server deciding by itself
    // that the account is gone does not get to wipe this device.
    if (!accountDeletionAsked_) {
        qWarning() << "Ignoring an account deletion this client did not ask for";
        return;
    }

    accountDeletionAsked_ = false;
    const User account = session_->user();
    const QString serverId = socketManager->connectedServerId();
    // Taken before logging out, which forgets the session's server.
    const QString serverTag = synapsys::network::LocalVault::serverTag(socketManager->currentServerIdentityKey());

    // Logged out first, which closes the settings page with the login: the
    // stores save themselves on the way out, and what they write has to be
    // gone afterwards, not come back.
    disconnectFromServer();

    // Only what this device keeps for this server's account: a vault under
    // the same id for another server's is not this deletion's to remove.
    const QString accountId = account.accountId();
    const QString bound = synapsys::network::LocalVault::boundServer(accountId);
    if (!accountId.isEmpty() && (!synapsys::network::LocalVault::exists(accountId) || bound == serverTag)) {
        synapsys::network::LocalVault::purge(accountId);
        QFile::remove(synapsys::network::ReadStateStore::pathFor(accountId));
    }

    // Gone, so its name may be somebody's new account.
    synapsys::network::KnownAccounts::forgetAccount(serverTag, accountId);
    synapsys::utils::appLock::forget(accountId);

    // And what the settings file kept for it on this server: the channel it
    // had open and its event reminders.
    if (!serverTag.isEmpty() && account.userId() != 0) {
        const QString who = serverTag + QLatin1Char('/') + QString::number(account.userId());
        QSettings settings;
        settings.remove(QStringLiteral("chat/lastChannel/") + who);
        settings.remove(QStringLiteral("calendar/reminders/") + who);
    }

    authController_->forgetRememberedLoginFor(serverId, account.username());

    prompts_->info(text("messageBox.accountDeleted.title"), text("messageBox.accountDeleted.text"));
}

void AppController::showApoptosisCodeStep() {
    // Once per sign-in, and only while the account still has none.
    if (!socketManager->isConnected() || uiController->pages()->find(ApoptosisCodePage::pageKey())) return;
    if (socketManager->apoptosisState().value("state").toString() != QLatin1String("none")) return;

    uiController->pages()->open(new ApoptosisCodePage(*socketManager, session_->user().username()));
}

void AppController::eraseAccountHere(const QString& accountId, quint64 userId, const QString& serverTag,
                                     const QString& username) {
    // Everything this device keeps for the account, as if it had never been
    // here: the vault and every store, the DM images and GIF favourites, its
    // read positions, what the settings file holds for it, and the
    // remembered sign-in. Files saved elsewhere are the user's and stay.
    // The login goes on from here as a first one on a new device.
    // Nothing still waiting to be written may bring a file of it back.
    synapsys::network::VaultRotation::stop();
    synapsys::network::DmHistoryStore::closeAll();
    synapsys::network::LocalVault::eraseAccount(accountId);
    synapsys::network::LocalVault::forgetKeys();

    // The personal notebooks, their pictures and files, and My calendar too: this device's, under every account,
    // so whoever made the code sign in sees none of them. A fresh, empty set opens with the sign-in that goes on.
    synapsys::network::PersonalNotes::instance().deleteAll();

    // And what every account here shares, which held this one's too: the
    // channel files and pictures seen, files on their way out, members'
    // pictures, and this server's cached names and pictures. All of it is
    // fetched again as it is wanted.
    synapsys::utils::AttachmentImages::instance().clear();
    synapsys::utils::AttachmentFiles::instance().clear();
    const QString data = synapsys::utils::appDataDir();
    for (const QString& sub : { QStringLiteral("/attachments/cache"), QStringLiteral("/attachments/files"),
                                QStringLiteral("/attachments/outgoing"), QStringLiteral("/attachments/ephemeral") })
        QDir(data + sub).removeRecursively();
    synapsys::utils::AvatarStore::instance().eraseAll();
    QFile::remove(UiMessageModel::profilePictureCachePath(serverTag));

    QSettings settings;
    if (!serverTag.isEmpty() && userId != 0) {
        const QString who = serverTag + QLatin1Char('/') + QString::number(userId);
        settings.remove(QStringLiteral("chat/lastChannel/") + who);
        settings.remove(QStringLiteral("calendar/reminders/") + who);
    }
    settings.remove(QStringLiteral("inbox/seen/") + accountId);
    synapsys::utils::appLock::forget(accountId);

    authController_->forgetRememberedLoginFor(socketManager->connectedServerId(), username);
}

void AppController::showForcedPasswordChange(const User& user) {
    auto* page = new ForcePasswordPage(QString::number(user.userId()), *socketManager);
    page->setUsername(user.username());

    // No codes asked for with it: the recovery provision below issues them.
    connect(page, &ForcePasswordPage::passwordChangeSubmitted,
            dmIdentityController_, &DmIdentityController::onPasswordChangeSubmitted);
    // The server made this account without a seed phrase or backup codes,
    // since only the client can hold either. Issued now, under the password
    // just chosen, and shown once like after a registration.
    connect(page, &ForcePasswordPage::passwordSet,
            socketManager, &SocketManager::sendRecoveryProvision);

    // A bootstrapped owner has a server to set up; any other account a
    // console made to change its password has not.
    connect(page, &ForcePasswordPage::passwordSet, this, [this] { ownerWelcomeDue_ = session_->isOwner(); });

    // Its Apoptosis Code is set under the password just chosen: in the
    // owner's setup, or after the recovery details for anyone else.
    connect(page, &ForcePasswordPage::passwordSet, this, [this](const QString& newHash) {
        if (socketManager->apoptosisState().value("state").toString() != QLatin1String("none")) return;
        socketManager->holdApoptosisCredential(newHash);
        apoptosisStepDue_ = !session_->isOwner();
    });

    connect(messageController, &MessageController::updateSuccessful,
            page, [page](const User&) { page->onUpdateSucceeded(); });
    connect(messageController, &MessageController::updateFailed,
            page, &ForcePasswordPage::onUpdateFailed);

    // Walking away from it is walking away from the session: the server will
    // refuse everything else anyway.
    connect(page, &ForcePasswordPage::abandoned,
            this, &AppController::disconnectFromServer);

    uiController->pages()->open(page);
}

void AppController::onRecoveryProvisioned(const QStringList& backupCodes, const QStringList& mnemonic) {
    const QString accountId = session_->dmAccountId();

    // Their wraps of the code key went with them, or follow once this device holds it (17d-3).
    if (socketManager->lastCodesCarriedWraps()) {
        codeWraps_ = true;
        refreshCodeWrapsLine();
    } else {
        dmIdentityController_->onBackupCodesAvailable(accountId, backupCodes);
    }

    // Issued because a recovery left none: the page says the old ones are spent.
    const auto occasion = recoveryReplacementDue_ ? RecoveryDetailsPage::Occasion::ReplacedAfterRecovery
                                                  : RecoveryDetailsPage::Occasion::NewRecovery;
    const bool afterCode = recoveryReplacementDue_ && codeRecoveryController_->viaRecovery();
    recoveryReplacementDue_ = false;

    // The owner's first sign-in goes on as a setup: the details as its next step, on the login page's glow.
    synapsys::ui::Page* details = ownerWelcomeDue_
        ? static_cast<synapsys::ui::Page*>(new OwnerSetupPage(*socketManager, session_->user().username(),
                                                              accountId, backupCodes, mnemonic))
        : new RecoveryDetailsPage(occasion, accountId, backupCodes, mnemonic);

    // After a recovery with a backup code (17d-3): the code used is spent, and these are the new ones.
    if (afterCode && !ownerWelcomeDue_)
        static_cast<RecoveryDetailsPage*>(details)->setLeadLine(QCoreApplication::translate("EventController",
                                                                                            "label.codesAfterCodeRecovery"));

    // A console-made account's code comes after its details.
    if (apoptosisStepDue_ && !ownerWelcomeDue_) {
        apoptosisStepDue_ = false;
        const qint64 account = session_->user().userId();
        connect(details, &QObject::destroyed, this, [this, account] {
            if (account != 0 && session_->user().userId() == account) showApoptosisCodeStep();
        });
    }
    if (ownerWelcomeDue_) {
        ownerWelcomeDue_ = false;
        // Once they are saved, and only if the session they were for is
        // still the one open: the details outlast a logout, the steps do not.
        const qint64 owner = session_->user().userId();
        connect(details, &QObject::destroyed, this, [this, owner] {
            if (owner != 0 && session_->user().userId() == owner) showOwnerWelcome();
        });
    }

    uiController->showRecoveryDetails(details);
}

void AppController::showAboutServer(bool signedIn) {
    AboutServerDialog::Info info;
    model::SavedServer saved;
    if (serverListController_->serverManager().find(serverListController_->selectedServerId(), saved)) {
        info.name = saved.name;
        info.iconBase64 = saved.iconBase64;
        info.address = network::ServerAddress{ saved.host, saved.port }.text();
        info.codes = saved.apoptosis;
    }

    // Signed in, what this session was told outranks what was saved before it.
    if (signedIn) {
        ServerHeader* header = uiController->chatPage()->serverHeader();
        info.name = header->name();
        info.iconBase64 = header->iconBase64();
        info.motd = header->message();
        info.members = uiController->getAdminUserModel()->rowCount();
        info.codes = socketManager->apoptosisArmed() ? 1 : 0;
    }

    ui::OverlayOptions options;
    options.scope = signedIn ? ui::Scope::Session : ui::Scope::App;
    ui::Overlay::open(new AboutServerDialog(info), mainWindow, options);
}

void AppController::wireCodeRecovery() {
    using synapsys::controller::CodeRecoveryController;
    CodeRecoveryController* recovery = codeRecoveryController_;
    recovery->connectSignals();
    recovery->setSyncLog(syncLogController_);
    recovery->setDevices(devicesController_);

    // The device that made room is off the list, and the rest of its removal wants the password: asked here.
    connect(recovery, &CodeRecoveryController::roomPasswordWanted, this, &AppController::showFinishRoom);
    recovery->setProvisioningDue([this] { return provisionedAfterRecovery_; });

    // What a fresh set of codes wraps: the code key and the keyring with the identity and the log's writers;
    // a removal's new pair.
    dmIdentityController_->setGateSource([this] { return syncLogController_ ? syncLogController_->gateSeed() : QJsonObject(); });
    socketManager->setCodeMaterialSource([this] { return dmIdentityController_->codeMaterial(); });
    devicesController_->setCodeMaterialSource([this](const synapsys::network::AccountKeys::Keys& keys) {
        return dmIdentityController_->codeMaterial(&keys);
    });

    // Whether the codes wrap it, as the server says: the Recovery card's line while they do not.
    connect(dmIdentityController_, &DmIdentityController::codeWrapsReported, this, [this](bool present) {
        codeWraps_ = present;
        refreshCodeWrapsLine();
    });
    connect(messageController, &MessageController::codeWrapsAnswered, this, [this](quint32 magic, const QJsonObject& answer) {
        if (magic != MAGIC_CODE_WRAPS_SET_RESPONSE) return;
        if (answer.value("status").toString() == QLatin1String("success")) {
            codeWraps_ = true;
            refreshCodeWrapsLine();
        } else {
            qWarning() << "The backup codes' wraps were not stored:" << answer.value("error").toString();
        }
    });

    // A sibling lacks an SK: this one sends the pair with it. Keys that came: rows that did not open are read again.
    connect(dmMessageController_, &DmMessageController::keysNeeded, devicesController_,
            &synapsys::controller::DevicesController::answerKeysNeed);
    connect(dmMessageController_, &DmMessageController::keysAbsent, syncLogController_,
            [this](const QString&, quint32 version) { syncLogController_->onKeysAbsent(version); });
    connect(dmMessageController_, &DmMessageController::accountKeysReceived, syncLogController_, [this](bool, bool ringGrew) {
        if (ringGrew) syncLogController_->onKeysChanged();
    });

    // The account and its history are here: the link page has done its part.
    connect(recovery, &CodeRecoveryController::restored, this, [this] {
        socketManager->forgetLoginCredential();
        if (synapsys::ui::Page* page = uiController->pages()->find(LinkNewDevicePage::pageKey()))
            uiController->pages()->close(page, true);
    });
}

void AppController::startOverHere() {
    syncLogController_->forgetLog();

    // The server drops the codes with the old keys: new ones once this device is the account's only one,
    // with the sign-in's password when it left one (it is forgotten once the device is linked).
    startOverCredential_ = socketManager->takeLoginCredential();
    startOverCodesDue_ = true;
    if (dmIdentityController_->startOver()) return;

    startOverCodesDue_ = false;
    socketManager->forgetLoginCredential();
    sodium_memzero(startOverCredential_.data(), static_cast<size_t>(startOverCredential_.size()) * sizeof(QChar));
    startOverCredential_.clear();
    prompts_->warn(text("messageBox.startOverFailed.title"), text("messageBox.startOverFailed.body"));
}

void AppController::makeCodesAfterStartOver() {
    if (!std::exchange(startOverCodesDue_, false)) return;
    QString credential = std::exchange(startOverCredential_, QString());

    // The sign-in's password: the codes page follows at once.
    if (!credential.isEmpty()) {
        startOverCodesLine_ = true;
        socketManager->sendBackupCodeRegenerate(credential);
        sodium_memzero(credential.data(), static_cast<size_t>(credential.size()) * sizeof(QChar));
        return;
    }

    // A remembered sign-in: the password, asked for. Not given, the Recovery card's line stays.
    const auto words = [](const char* key) { return QCoreApplication::translate("RemoveDeviceDialog", key); };
    RemoveDeviceDialog::PasswordStep step;
    step.title = words("label.startOverCodesTitle");
    step.text = words("label.startOverCodesText");
    step.button = words("button.makeCodes");
    step.busyButton = words("button.makingCodes");
    step.submit = [this](const QString& credential) {
        startOverCodesLine_ = true;
        socketManager->sendBackupCodeRegenerate(credential);
    };
    auto* dialog = new RemoveDeviceDialog(socketManager, std::move(step));
    connect(messageController, &MessageController::backupCodeRegenerationAccepted, dialog, &RemoveDeviceDialog::done);
    connect(messageController, &MessageController::backupCodeRegenerationRefused, dialog,
            [this, dialog](const QString& code, const QString& error) {
                startOverCodesLine_ = false;
                dialog->refused(code == QLatin1String("WRONG_PASSWORD") ? code : error);
            });
    ui::OverlayOptions options;
    options.scope = ui::Scope::Session;
    options.heading = false;   // its own title, as the device pop-ups have
    ui::Overlay::open(dialog, mainWindow, options);
}

void AppController::showFinishRoom(const QString& deviceId) {
    const QString label = knownDeviceLabel(deviceId);
    const auto words = [](const char* key) { return QCoreApplication::translate("RemoveDeviceDialog", key); };

    RemoveDeviceDialog::PasswordStep step;
    step.title = words("label.finishRoomTitle");
    step.text = label.isEmpty() ? words("label.finishRoomTextUnnamed") : words("label.finishRoomText").arg(label);
    step.button = words("button.finishRoom");
    step.busyButton = words("button.finishingRoom");
    QPointer<synapsys::controller::DevicesController> devices = devicesController_;
    step.submit = [devices, deviceId](const QString& credential) {
        if (devices) devices->completeRemoval(deviceId, credential);
    };

    // Through: the codes page follows (it says the device made room); refused: said under the field.
    auto* dialog = new RemoveDeviceDialog(socketManager, std::move(step));
    connect(devicesController_, &synapsys::controller::DevicesController::removed, dialog, [dialog, deviceId](const QString& id) {
        if (id == deviceId) dialog->done();
    });
    connect(devicesController_, &synapsys::controller::DevicesController::failed, dialog,
            [dialog](const QString& action, const QString& error) {
                if (action == QLatin1String("remove")) dialog->refused(error);
            });
    ui::OverlayOptions options;
    options.scope = ui::Scope::Session;
    options.heading = false;   // its own title, as the device pop-ups have
    ui::Overlay::open(dialog, mainWindow, options);
}

QString AppController::knownDeviceLabel(const QString& deviceId) const {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || deviceId.isEmpty()) return {};
    const auto names = synapsys::network::DeviceNames::load(account, session_->dmMasterKey());
    const auto it = names.constFind(deviceId);
    if (it == names.constEnd() || (it->name.isEmpty() && it->platform.isEmpty())) return {};
    return synapsys::ui::deviceLabel(it->name, it->platform);
}

QString AppController::codesLeadLine() {
    const auto words = [](const char* key) { return QCoreApplication::translate("EventController", key); };

    // A device taken off to make room for this one; after B, the code used is spent too.
    if (devicesController_->removingToMakeRoom()) {
        const QString label = knownDeviceLabel(devicesController_->removingDeviceId());
        const QString room = label.isEmpty() ? words("label.codesAfterRoomMadeUnnamed")
                                             : words("label.codesAfterRoomMade").arg(label);
        if (codeRecoveryController_->takeSpentCodeLine()) return words("label.codesAfterCodeRecovery") + QLatin1Char(' ') + room;
        return room;
    }
    if (std::exchange(startOverCodesLine_, false)) return words("label.codesAfterStartOver");
    return {};
}

void AppController::refreshCodeWrapsLine() {
    if (auto* page = qobject_cast<UserSettingsPage*>(uiController->pages()->find(UserSettingsPage::pageKey())))
        page->setCodeWrapsMissing(codeWraps_.has_value() && !*codeWraps_);
}

void AppController::showLinkNewDevice() {
    ui::PageStack* pages = uiController->pages();
    if (!pages->raise(LinkNewDevicePage::pageKey())) {
        // The server by the name its header shows, or the one it was saved under.
        QString server = uiController->chatPage()->serverHeader()->name();
        model::SavedServer saved;
        if (server.isEmpty() && serverListController_->serverManager().find(serverListController_->selectedServerId(), saved))
            server = saved.name;

        auto* page = new LinkNewDevicePage(linkController_, codeRecoveryController_, server, session_->user().username());
        connect(page, &LinkNewDevicePage::signOutRequested, this, &AppController::signOut);
        connect(page, &LinkNewDevicePage::startOverRequested, this, [this] {
            // The link waiting for words goes first; the server then answers as for a first device.
            linkController_->cancel();
            startOverHere();
        });
        pages->open(page);
    }

    // Words to show, unless a link is under way already (a connection back while the account comes in).
    using synapsys::controller::LinkController;
    const LinkController::State state = linkController_->state();
    if (linkController_->role() != LinkController::Role::NewDevice || state == LinkController::State::Idle
        || state == LinkController::State::Failed || state == LinkController::State::Done)
        linkController_->startNewDevice();
}

QString AppController::removingDeviceName() const {
    const QString id = devicesController_->removingDeviceId();
    if (id.isEmpty()) return {};

    for (const auto& device : devicesController_->devices())
        if (device.deviceId == id) return synapsys::ui::deviceLabel(device.name, device.platform);
    return synapsys::ui::deviceLabel(QString(), QString());
}

void AppController::showOwnerWelcome() {
    ui::PageStack* pages = uiController->pages();
    if (pages->raise(OwnerWelcomePage::pageKey())) return;

    auto* page = new OwnerWelcomePage;
    connect(page, &OwnerWelcomePage::stepRequested, this, [this](OwnerWelcomePage::Step step) {
        switch (step) {
            case OwnerWelcomePage::Step::Template: uiController->openServerSettingsAt(ServerSettingsPage::Section::Template); break;
            case OwnerWelcomePage::Step::Invites:  uiController->openServerSettingsAt(ServerSettingsPage::Section::Invites);  break;
            case OwnerWelcomePage::Step::Channels: uiController->openServerSettingsAt(ServerSettingsPage::Section::Channels); break;
            case OwnerWelcomePage::Step::Roles:    uiController->openServerSettingsAt(ServerSettingsPage::Section::Roles);    break;
            case OwnerWelcomePage::Step::Profile:  onChangeProfileTriggered(); break;
        }
    });

    pages->open(page);
}

// --- DM conversation switch (cross-cutting: resets composer + typing first) ---

void AppController::onServerPictureAnnounced(const QString& hash) {
    serverAnimatedHash_ = hash;
    if (hash.isEmpty()) {
        uiController->setServerAnimatedPicture(QString());
        return;
    }

    // Kept from before, for this server and this picture: shown at once, not fetched again.
    if (serverGifFor_ == socketManager->connectedServerId() && serverGifHash_ == hash) {
        uiController->setServerAnimatedPicture(serverGifBase64_);
        return;
    }
    uiController->setServerAnimatedPicture(QString());
    socketManager->sendSecureRequest(MAGIC_SERVER_PICTURE_REQUEST,
                                     QJsonDocument(QJsonObject{ {"hash", hash} }).toJson(QJsonDocument::Compact));
}

void AppController::onServerPictureReceived(const QString& hash, const QByteArray& gif) {
    // Only the one asked for last, within a picture's bounds, and the bytes it names: hashed as the server hashes them.
    if (hash.isEmpty() || hash != serverAnimatedHash_ || gif.isEmpty()
        || gif.size() > synapsys::utils::AnimatedPicture::kMaxAvatarBytes) return;
    QByteArray digest(crypto_generichash_BYTES, 0);
    crypto_generichash(reinterpret_cast<unsigned char*>(digest.data()), digest.size(),
                       reinterpret_cast<const unsigned char*>(gif.constData()), gif.size(), nullptr, 0);
    if (QString::fromLatin1(digest.toHex()) != hash || !PictureMovie::playable(gif)) return;

    serverGifFor_ = socketManager->connectedServerId();
    serverGifHash_ = hash;
    serverGifBase64_ = QString::fromLatin1(gif.toBase64());
    uiController->setServerAnimatedPicture(serverGifBase64_);
}

void AppController::openQuickSwitcher() {
    if (!session_->isAuthenticated() || !uiController->chatPage()->isVisible()) return;

    using Target = QuickSwitcher::Target;
    QVector<Target> targets;

    // The other saved servers, on top, with the keys that reach them too; a name two of them share, with the address.
    const QString here = serverSwitch_->currentServerId();
    const QVector<synapsys::model::SavedServer> servers = serverSwitch_->servers();
    QHash<QString, int> named;
    for (const auto& server : servers) ++named[synapsys::text::serverName(server.name.isEmpty() ? server.host : server.name)];
    for (int i = 0; i < servers.size(); ++i) {
        const synapsys::model::SavedServer& server = servers.at(i);
        if (server.id == here) continue;
        Target t;
        t.kind = Target::Kind::Server;
        t.id = server.id;
        t.name = synapsys::text::serverName(server.name.isEmpty() ? server.host : server.name);
        if (named.value(t.name) > 1) t.name += QStringLiteral(" · ") + network::ServerAddress{ server.host, server.port }.text();
        t.detail = i < 9 ? text("label.serverKeys").arg(i + 1) : QString();
        t.iconBase64 = server.iconBase64;
        targets.append(t);
    }
    const QString openChannelId = session_->currentDmPeerId().isEmpty() && session_->currentChannelId() != 0
        ? QString::number(session_->currentChannelId()) : QString();

    QStandardItemModel* channels = uiController->getChannelModel();
    for (int cat = 0; cat < channels->rowCount(); ++cat) {
        QStandardItem* category = channels->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* item = category->child(row);
            const QVariant idData = item->data(PersistentIdRole);
            const QString id = idData.userType() == QMetaType::QString ? idData.toString() : QString::number(idData.toULongLong());
            if (id.isEmpty() || id == QLatin1String("0") || id.startsWith(QLatin1String("temp-"))) continue;

            Target t;
            t.kind = Target::Kind::Channel;
            t.id = id;
            t.name = item->text();
            t.detail = category->text();
            t.unread = item->data(UnreadBadge::ChannelUnreadRole).toBool();
            t.mentions = item->data(UnreadBadge::ChannelMentionCountRole).toInt();
            t.current = id == openChannelId;
            targets.append(t);
        }
    }

    DmConversationsModel* conversations = dmConversationController_->model();
    for (int row = 0; row < conversations->rowCount(); ++row) {
        QStandardItem* item = conversations->item(row);
        Target t;
        t.kind = Target::Kind::Conversation;
        t.id = item->data(DmConversationsModel::PeerUserIdRole).toString();
        t.name = item->data(DmConversationsModel::PeerUsernameRole).toString();
        if (t.id.isEmpty() || t.name.isEmpty()) continue;
        // A request held until verified is not a conversation to go to (17b).
        if (item->data(DmConversationsModel::SessionStateRole).toInt() == static_cast<int>(DmConversationsModel::SessionState::Held)) continue;
        t.mentions = item->data(DmConversationsModel::UnreadCountRole).toInt();
        t.unread = t.mentions > 0;
        t.current = t.id == session_->currentDmPeerId();
        targets.append(t);
    }

    auto* content = new QuickSwitcher(targets);
    connect(content, &QuickSwitcher::chosen, this, [this](const QuickSwitcher::Target& t) {
        if (t.kind == QuickSwitcher::Target::Kind::Channel)     openChannel(t.id);
        else if (t.kind == QuickSwitcher::Target::Kind::Server) serverSwitch_->switchTo(t.id);
        else if (t.kind == QuickSwitcher::Target::Kind::ContactLink) openContactLink(t.id);
        else if (t.kind == QuickSwitcher::Target::Kind::RemoteAddress) {
            if (const auto address = network::peer::parseAddress(t.id)) dmSessionController_->lookupRemote(address->name, address->alias);
        }
        else                                                    switchToDmConversation(t.id);
    });

    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(content, mainWindow, options);
}

void AppController::openContactLink(const QString& link) {
    if (firstContactController_) firstContactController_->openLink(link);
}

void AppController::openChannel(const QString& channelId) {
    QStandardItemModel* channels = uiController->getChannelModel();
    for (int cat = 0; cat < channels->rowCount(); ++cat) {
        QStandardItem* category = channels->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* item = category->child(row);
            const QVariant idData = item->data(PersistentIdRole);
            const QString id = idData.userType() == QMetaType::QString ? idData.toString() : QString::number(idData.toULongLong());
            if (id != channelId) continue;

            const QModelIndex index = item->index();
            ui->channelTree->expand(index.parent());
            ui->channelTree->setCurrentIndex(index);

            // Still the current row from before a conversation was opened: no
            // change of row, so it is opened here.
            if (!session_->currentDmPeerId().isEmpty() || QString::number(session_->currentChannelId()) != channelId)
                channelController_->onChannelSelected(index, QModelIndex());
            return;
        }
    }
}

void AppController::switchToDmConversation(const QString& peerUserId) {
    composerController_->resetComposerMode();
    typingController_->clearTypingIndicators();
    dmConversationController_->switchToDmConversation(peerUserId);
}

void AppController::fetchPlexusPeers() {
    // The linked servers' keys and aliases: every remote person's checks are made under them (17g-2).
    socketManager->sendPlexusDmFrame(MAGIC_PLEXUS_PEERS_FETCH, QJsonObject());
}

void AppController::showRemoteLookup(const QString& address, int status) {
    using Status = synapsys::controller::dmwire::Lookup::Status;
    const auto tr = [](const char* key) { return QCoreApplication::translate("AppController", key); };
    const int at = address.lastIndexOf(QLatin1Char('@'));
    const QString alias = at >= 0 ? address.mid(at + 1) : address;

    // This server as its saved entry calls it: the first half of "isn't linked with".
    model::SavedServer server;
    QString here = tr("label.thisServer");
    if (serverListController_->serverManager().find(socketManager->connectedServerId(), server))
        here = synapsys::text::serverName(server.name.isEmpty() ? server.host : server.name);

    switch (static_cast<Status>(status)) {
        case Status::Found:
            return;

        // Never said apart from one found: the same pending conversation opened (17g-2a decision 12, 17g-2b).
        case Status::NotFound:
            return;

        case Status::NotLinked:
            prompts_->warn(tr("messageBox.plexusNotLinked.title"), tr("messageBox.plexusNotLinked.body").arg(here, alias));
            return;
        case Status::Unreachable:
            prompts_->warn(tr("messageBox.plexusLookupFailed.title"), tr("messageBox.plexusUnreachable.body").arg(alias));
            return;
        case Status::NotSupported:
            prompts_->warn(tr("messageBox.plexusLookupFailed.title"), tr("messageBox.plexusNotSupported.body").arg(alias));
            return;
        case Status::RateLimited:
            prompts_->warn(tr("messageBox.plexusLookupFailed.title"), tr("messageBox.plexusRateLimited.body"));
            return;
        case Status::LogForked:
            prompts_->warn(tr("messageBox.plexusLookupFailed.title"), tr("messageBox.plexusLogForked.body").arg(alias));
            return;
        case Status::Other:
            prompts_->warn(tr("messageBox.plexusLookupFailed.title"), tr("messageBox.plexusLookupFailed.body").arg(address));
            return;
    }
}
