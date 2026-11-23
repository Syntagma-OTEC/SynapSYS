/**
 * @file AppController.h
 * @brief Composition root: constructs and wires every controller.
 * @author SashexSRB
 *
 * Construction, cross-controller signal wiring, the full session reset, and
 * the user settings page, which opens from here because it needs a
 * SocketManager and no other controller has one.
 */

#pragma once

#include <optional>

#include <QObject>
#include <QMainWindow>
#include <QString>

#include "UiController.h"
#include "src/controllers/chat/MessageController.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/controllers/dm/DmIdentityController.h"
#include "src/controllers/dm/DmSessionController.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/controllers/dm/DmConversationController.h"
#include "src/controllers/devices/CodeRecoveryController.h"
#include "src/controllers/devices/DevicesController.h"
#include "src/controllers/devices/LinkController.h"
#include "src/sync/SyncLogController.h"
#include "src/controllers/session/AuthController.h"
#include "src/controllers/session/AppLockController.h"
#include "src/controllers/servers/ServerListController.h"
#include "src/controllers/chat/ChannelController.h"
#include "src/controllers/chat/TypingController.h"
#include "LoadingController.h"
#include "src/controllers/chat/ComposerController.h"
#include "src/controllers/chat/ChannelUnreadController.h"
#include "src/controllers/personal/ReadingController.h"
#include "src/controllers/personal/NotifyController.h"
#include "src/controllers/chat/BlockController.h"
#include "src/controllers/personal/NotificationController.h"
#include "src/controllers/chat/PresenceController.h"
#include "src/controllers/chat/MemberListController.h"
#include "src/controllers/chat/PinController.h"
#include "src/controllers/chat/SearchController.h"
#include "src/controllers/personal/InboxController.h"
#include "src/controllers/chat/ForwardController.h"
#include "src/controllers/personal/SavedController.h"
#include "src/controllers/chat/ReactionController.h"
#include "src/controllers/chat/ThreadController.h"
#include "src/controllers/chat/ChannelViewersController.h"
#include "src/controllers/channels/CardController.h"
#include "src/controllers/channels/AnnouncementController.h"
#include "src/controllers/channels/DocsController.h"
#include "src/controllers/channels/ForumController.h"
#include "src/controllers/channels/ListController.h"
#include "src/controllers/channels/CalendarController.h"
#include "src/controllers/channels/MediaController.h"
#include "src/controllers/voice/VoiceController.h"
#include "src/controllers/voice/StreamViewController.h"
#include "src/controllers/voice/WatchController.h"
#include "src/controllers/voice/DmCallController.h"
#include "src/controllers/dm/FirstContactController.h"
#include "src/controllers/dm/KeyLogController.h"
#include "src/controllers/plexus/PlexusPeopleController.h"
#include "src/controllers/plexus/PlexusUiController.h"
#include "src/controllers/friends/FriendsController.h"
#include "src/controllers/voice/VoiceViewController.h"
#include "src/controllers/channels/SchedulingController.h"
#include "src/controllers/servers/TemplateImportController.h"
#include "src/controllers/reflex/ReflexController.h"
#include "src/controllers/reflex/ReflexChatController.h"
#include "src/controllers/channels/RulesController.h"
#include "src/controllers/channels/RolesChannelController.h"
#include "src/network/AttachmentTransfer.h"
#include "src/network/GifService.h"

using synapsys::controller::UiController;
using synapsys::controller::MessageController;
using synapsys::network::SocketManager;

QT_BEGIN_NAMESPACE
namespace Ui { class ChatPage; }
QT_END_NAMESPACE

namespace synapsys::controller {

class NotesController;
class MyCalendarController;
class HubController;
class HubUiController;
class ServerSwitchController;
class DmFriendsController;

/**
 * @class AppController
 * @brief Builds every controller and wires the signals that cross them.
 */
class AppController : public QObject {
    Q_OBJECT
public:
    /**
     * @brief Constructs every controller the application needs.
     * @param uiController Manages page switching and the UI models, and holds the pages.
     * @param messageController Parses server frames and emits application events.
     * @param socketManager The connection to the server.
     * @param session The per-login session state.
     * @param prompts How the user is asked questions.
     * @param mainWindow Parent window for dialogs.
     * @param parent Qt parent object.
     */
    explicit AppController(
        UiController*      uiController,
        MessageController* messageController,
        SocketManager*     socketManager,
        session::ClientSession* session,
        ui::IUserPrompts*  prompts,
        QMainWindow*       mainWindow,
        QObject*           parent = nullptr
    );

    /** @brief Wires every cross-controller connection. Call once. */
    void connectSignals();

    /** @return The account's devices, for the Devices card (linked devices, 17d). */
    synapsys::controller::DevicesController* devicesController() const { return devicesController_; }

    /** @return Linking a device, for the LinkNewDevice page and the LinkTypeWords pop-up. */
    synapsys::controller::LinkController* linkController() const { return linkController_; }

    /** @brief The account's sync log on this device. */
    synapsys::controller::SyncLogController* syncLogController() const { return syncLogController_; }

    /** @return Friends: the list, requests and status sharing; the UI's only way in. Null before connectSignals(). */
    synapsys::controller::FriendsController* friendsController() const;

    /** @brief Recovery on any device with a backup code. */
    synapsys::controller::CodeRecoveryController* codeRecoveryController() const { return codeRecoveryController_; }

    /** @return The name of the device a removal under way is taking off the account; empty while none is. */
    QString removingDeviceName() const;

    /**
     * @return The lead line of a codes page that is neither a plain removal's nor a plain recovery's:
     *         a device taken off to make room (with the spent code, after B), or Start over; empty otherwise.
     *         Asking clears what it says.
     */
    QString codesLeadLine();

    /** @return Where this device stands with the server (first, linked, unlinked), and Start over. */
    DmIdentityController* dmIdentityController() const { return dmIdentityController_; }

public slots:
    /** @brief Tears down the session across every controller and returns to the auth UI. */
    void disconnectFromServer();

    /** @brief The saved servers' menu on the server header, at @p at. */
    void openServerMenu(const QPoint& at);

    /** @brief The saved servers in order, to drag, clear the trust of, or remove. */
    void openManageServers();

    /**
     * @brief Signs out because the user asked to.
     *
     * Unless the login is remembered, the server is told first, so the
     * session's resume tokens end with it; then disconnectFromServer().
     */
    void signOut();

    /** @brief Opens the user settings page, or brings it forward if it is open. */
    void onChangeProfileTriggered();

    /**
     * @brief Switches the view to a DM conversation.
     *
     * Lives here because it has to reset the composer and the typing
     * indicators first, which is three controllers.
     *
     * @param peerUserId The conversation to open.
     */
    void switchToDmConversation(const QString& peerUserId);

    /** @brief Ctrl+K: opens the quick switcher over the chat, listing channels and conversations. */
    void openQuickSwitcher();

    /**
     * @brief Opens a synapsys:// contact link: pasted in the switcher, or handed to the app by the system.
     *
     * Before the sign-in has finished, it waits for it.
     */
    void openContactLink(const QString& link);

    /**
     * @brief Opens a channel by id, from a conversation as well as from another channel.
     * @param channelId The channel.
     */
    void openChannel(const QString& channelId);

private:
    /**
     * @brief Ends the session across every controller.
     * @param toSignIn true for the sign-in page; false for a switch to another saved server, which keeps the chat page and the drafts.
     */
    void leaveServer(bool toSignIn);

    /** @return Where this device is in voice, a call or live, as the switch asks about it; empty when it is not. */
    QString callPlace() const;

    /** @brief The server column's badges: the saved servers in order, the current one marked. */
    void refreshServerColumn();

    /** @brief True from asking the server to delete the account until it answers. */
    bool accountDeletionAsked_ = false;

    /** @brief The server's animated picture: the hash it said at login or since, and the one last fetched, by server. */
    QString serverAnimatedHash_;
    QString serverGifFor_;
    QString serverGifHash_;
    QString serverGifBase64_;

    /** @brief The server said the hash of its animated picture: shown from what is kept, or asked for. */
    void onServerPictureAnnounced(const QString& hash);

    /** @brief The server's animated picture arrived: kept and shown if it is the one asked for, whole and playable. */
    void onServerPictureReceived(const QString& hash, const QByteArray& gif);

    /**
     * @brief True from an owner's forced password change until its recovery details are shown.
     *
     * Those details close into the owner's first steps; see showOwnerWelcome().
     */
    bool ownerWelcomeDue_ = false;

    /**
     * @brief True from issuing new recovery details after a recovery until they are shown.
     *
     * The old ones stopped working with the recovery, which the page says.
     */
    bool recoveryReplacementDue_ = false;

    /** @brief Tells an open user settings page whether its Recovery card says the codes work only on linked devices. */
    void refreshCodeWrapsLine();

    /** @brief True from a console-made account's first password until its recovery details are shown, after which its code is. */
    bool apoptosisStepDue_ = false;

    /** @brief Shows the Apoptosis Code step to an account that has no code yet. */
    void showApoptosisCodeStep();

    /**
     * @brief Erases what this device keeps for an account; see SocketManager::accountErasureDue().
     * @param accountId The account.
     * @param userId Its user id on this server.
     * @param serverTag The server, as LocalVault names it.
     * @param username The name the login was made with, for the remembered sign-in.
     */
    void eraseAccountHere(const QString& accountId, quint64 userId, const QString& serverTag, const QString& username);

    /** @brief Shows a new server's owner what there is to set up, and the way to each. */
    void showOwnerWelcome();

    /** @brief The page a device new to an account with devices links itself on, with new words. */
    void showLinkNewDevice();

    /**
     * @brief Opens About this server for the chosen one.
     * @param signedIn From the server header: what the session knows. Otherwise from the register screen,
     *        with what was saved of the server at its last handshake.
     */
    void showAboutServer(bool signedIn);

    /** @brief The chat page's Designer form, for its widgets. */
    Ui::ChatPage*      ui;

    /** @brief Manages page switching and the UI models. */
    UiController*      uiController;

    /** @brief Parses server frames into application events. */
    MessageController* messageController;

    /** @brief The connection to the server. */
    SocketManager*     socketManager;

    /** @brief The per-login session state. */
    session::ClientSession* session_ = nullptr;

    /** @brief Parent window for dialogs. */
    QMainWindow*       mainWindow;

    /** @brief How the user is asked questions and warned. */
    ui::IUserPrompts*  prompts_;

    /**
     * @brief Opens the password change the server insists on before anything else.
     * @param user The account that just logged in.
     */
    void showForcedPasswordChange(const User& user);

    /**
     * @brief Shows a freshly issued seed phrase and backup codes, and wraps the vault with the codes.
     * @param backupCodes The plaintext codes.
     * @param mnemonic The seed phrase.
     */
    void onRecoveryProvisioned(const QStringList& backupCodes, const QStringList& mnemonic);

    /**
     * @brief Ends the session of an account the server has just deleted.
     *
     * Logs out, then removes what this device kept for the account: its DM
     * vault, keys, history and images, its read positions, and the remembered
     * login if it was this one. None of it opens anything any more.
     */
    void onAccountDeleted();

    /** @brief Provisions the account's DM identity and prekeys. */
    DmIdentityController*     dmIdentityController_     = nullptr;

    /** @brief Drives the DM handshake and session lifecycle. */
    DmSessionController*      dmSessionController_      = nullptr;

    /** @brief Sends, receives, edits and deletes DM content. */
    DmMessageController*      dmMessageController_      = nullptr;

    /** @brief Owns the DM conversation list and view state. */
    DmConversationController* dmConversationController_ = nullptr;

    /** @brief The account's own devices: list, rename, remove. */
    synapsys::controller::DevicesController* devicesController_ = nullptr;

    /** @brief Linking a device, as the new one or as one already linked. */
    synapsys::controller::LinkController* linkController_ = nullptr;

    /** @brief The sync log: settings and kept conversations between one's devices, gaps, catch-up. */
    synapsys::controller::SyncLogController* syncLogController_ = nullptr;

    /** @brief Recovery on any device with a backup code: the code key, the keyring, the list, the history. */
    synapsys::controller::CodeRecoveryController* codeRecoveryController_ = nullptr;

    /** @brief Whether the account's codes wrap its code key, as the server last said; unknown until it does. */
    std::optional<bool> codeWraps_;

    /** @brief This sign-in issued a new recovery phrase and codes after a recovery. */
    bool provisionedAfterRecovery_ = false;

    /** @brief Start over is under way, and new codes are made once it is through. */
    bool startOverCodesDue_ = false;
    /** @brief The sign-in's password credential for those codes, when it left one; wiped once used. */
    QString startOverCredential_;
    /** @brief The next codes page says Start over ended the old codes. */
    bool startOverCodesLine_ = false;

    /** @brief Start over here: the sync log's state, the identity, the list (the codes once it is through). */
    void startOverHere();

    /** @brief Start over is through: new codes, with the sign-in's password or one asked for. */
    void makeCodesAfterStartOver();

    /** @brief The password step that finishes a removal a recovery began to make room. */
    void showFinishRoom(const QString& deviceId);

    /** @return A device of the account as this device calls it; empty when it knows no name or platform for it. */
    QString knownDeviceLabel(const QString& deviceId) const;

    /** @brief Shows or hides the gap banner for the conversation open. */
    void refreshSyncGapBanner();

    /** @brief Wires the sync log to the stores and the conversations. */
    void wireSyncLog();

    /** @brief Wires recovery with a backup code, the codes' wraps and the keys a sibling lacks. */
    void wireCodeRecovery();

    /** @brief The notebooks kept on this device: the Personal tab and a notebook in the message list. */
    NotesController* notesController_ = nullptr;
    MyCalendarController* myCalendarController_ = nullptr;

    /** @brief Drives login, registration and recovery. */
    AuthController*       authController_       = nullptr;

    /** @brief Goes over to another saved server in place. */
    ServerSwitchController* serverSwitch_ = nullptr;
    AppLockController*    appLock_              = nullptr;

    /** @brief Owns the saved-server list and trust decisions. */
    ServerListController* serverListController_ = nullptr;

    /** @brief Owns channel selection, history and channel-scoped messages. */
    ChannelSources*       channelSources_       = nullptr;
    ChannelController*    channelController_    = nullptr;

    /** @brief Broadcasts and displays typing state. */
    TypingController*     typingController_     = nullptr;

    /** @brief Covers the chat while what it shows is on its way. */
    LoadingController*    loadingController_    = nullptr;

    /** @brief Keeps the channel list's unread and mention badges. */
    ChannelUnreadController* channelUnreadController_ = nullptr;

    /** @brief Marking read and unread by hand, favourites, moving between channels by keyboard. */
    ReadingController* readingController_ = nullptr;
    NotifyController* notifyController_ = nullptr;
    BlockController* blockController_ = nullptr;

    /** @brief Desktop notifications for mentions, replies and direct messages. */
    NotificationController* notificationController_ = nullptr;

    /** @brief What the account shows of itself, and whether this device is away. */
    PresenceController* presenceController_ = nullptr;

    /** @brief Pinned messages: the pin actions, the list, the jump. */
    PinController* pinController_ = nullptr;

    /** @brief What the chat page's feature controllers are wired to. */
    ControllerContext feature_;

    /** @brief The members column: the open place's members. */
    MemberListController* memberListController_ = nullptr;
    SearchController* searchController_ = nullptr;
    InboxController* inboxController_ = nullptr;
    SavedController* savedController_ = nullptr;
    ForwardController* forwardController_ = nullptr;
    ReactionController* reactionController_ = nullptr;

    /** @brief Owns the composer and routes what it produces. */
    ComposerController*   composerController_   = nullptr;

    /** @brief Threads: the open one, the tree's, the list; and the composer writing in the open one. */
    ThreadController*     threadController_     = nullptr;
    ComposerController*   threadComposer_       = nullptr;

    /** @brief The members list, kept to who can see the open channel or thread. */
    ChannelViewersController* channelViewersController_ = nullptr;

    /** @brief Polls and forms, in the channel's list and the open thread's. */
    CardController*       cardController_       = nullptr;

    /** @brief Announcements channels and the rules. */
    AnnouncementController* announcementController_ = nullptr;
    ForumController*        forumController_        = nullptr;
    DocsController*         docsController_         = nullptr;
    ListController*         listController_         = nullptr;
    MediaController*        mediaController_        = nullptr;
    synapsys::controller::VoiceController*     voiceController_     = nullptr;
    synapsys::controller::VoiceViewController* voiceViewController_ = nullptr;
    synapsys::controller::StreamViewController* streamViewController_ = nullptr;
    synapsys::controller::WatchController* watchController_ = nullptr;
    synapsys::controller::DmCallController* dmCallController_ = nullptr;
    synapsys::controller::FirstContactController* firstContactController_ = nullptr;
    synapsys::controller::KeyLogController* keyLogController_ = nullptr;
    synapsys::controller::PlexusUiController* plexusUiController_ = nullptr;
    synapsys::controller::DmFriendsController* friendsController_ = nullptr;   ///< Friends.
    synapsys::controller::PlexusPeopleController* plexusPeopleController_ = nullptr;
    synapsys::controller::HubController* hubController_ = nullptr;       ///< Plexus Hub state and frames.
    synapsys::controller::HubUiController* hubUiController_ = nullptr;   ///< Plexus Hub screens.

    /** @brief Requests from other servers, as the login profile or the last accepted change said: "linked" or "off". */
    QString plexusRequests_ = QStringLiteral("linked");

    /** @brief Asks for the linked servers (PLEXUS_PEERS_FETCH): after the device is named, and when they change. */
    void fetchPlexusPeers();

    /** @brief Says how a lookup on a linked server went, unless it opened the conversation. */
    void showRemoteLookup(const QString& address, int status);
    CalendarController*     calendarController_     = nullptr;
    SchedulingController*   schedulingController_   = nullptr;
    RulesController*        rulesController_        = nullptr;
    RolesChannelController* rolesChannelController_ = nullptr;

    /** @brief Server templates, imported from Server Settings by the owner. */
    TemplateImportController* templateImportController_ = nullptr;
    ReflexController* reflexController_ = nullptr;
    ReflexChatController* reflexChatController_ = nullptr;

    /** @brief Moves attachment blobs; shared by the composer and the message images. */
    network::AttachmentTransfer* attachmentTransfer_ = nullptr;

    /** @brief GIF search and files, through the server. */
    network::GifService* gifService_ = nullptr;
};

} // namespace synapsys::controller