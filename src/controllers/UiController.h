/**
 * @file UiController.h
 * @brief Owns the widgets, the view models, and page switching.
 * @author SashexSRB
 *
 * Sits between the interface and the rest of the application: configures the
 * widgets Qt Designer produced, owns the models the views read, switches
 * between the authentication and chat pages, and turns user actions into
 * signals the controllers act on.
 */


#pragma once

#include "src/utils/MessageMarkup.h"

#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/ui/pages/ServerSettingsPage.h"
#include <QJsonArray>
#include <QJsonObject>
#include <functional>
#include <QMainWindow>
#include <QPointer>
#include <QStackedWidget>
#include <QStandardItemModel>
#include "src/model/Presence.h"
#include "src/model/User.h"
#include "src/ui/components/elements/MemberCard/MemberCard.h"
#include "src/ui/components/models/AdminUserModel.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/theme/ThemeManager.h"
#include "src/i18n/TranslationManager.h"
#include "src/controllers/sources/MessageMenuRules.h"
#include <memory>

using synapsys::model::User;
using synapsys::theme::ThemeManager;
using synapsys::i18n::TranslationManager;

QT_BEGIN_NAMESPACE
namespace Ui {
class ChatPage;
class LoginPage;
}
QT_END_NAMESPACE

class ChatPage;
class LoginPage;

class DynQTextEdit;
class EmojiPicker;
class SelfPanel;
class UiMessageModel;
class UiMessageDelegate;
class UiMessageView;
namespace synapsys::ui { class Menu; }
class ServerHeader;
class ServerSettingsPage;
class SidebarSwitch;
class MainWindow;

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class Page; class PageStack; }

namespace synapsys::controller {

    class InlineVideo;
    class TemplateImportController;
    class ReflexController;

    /**
     * @class UiController
     * @brief Manages UI initialization, state transitions, and UI-related models.
     *
     * Configures the widgets Qt Designer created, owns the models the message,
     * user and channel views read, handles page transitions, and emits signals
     * for user interactions such as login, disconnect or channel edits.
     */
    class HomeMenuRules;
    class HomeMemberSource;
    class MemberSource;

    class UiController : public QObject {
        Q_OBJECT
        friend class HomeMenuRules;
        friend class HomeMemberSource;
    public:
        /**
         * @brief Sets up the models and views of both pages and switches between them.
         * @param loginPage The page before a login.
         * @param chatPage The page for a login.
         * @param mainWindow The application's main window.
         * @param themeManager Owns theme discovery and application.
         * @param translationManager Owns language discovery and application.
         * @param parent Qt parent object.
         */
        explicit UiController(LoginPage* loginPage, ChatPage* chatPage, QMainWindow* mainWindow, ThemeManager* themeManager, TranslationManager* translationManager, QObject* parent = nullptr);

        /** @brief Releases the models this controller allocated. */
        ~UiController();

        /**
         * @brief The stacked widget that switches between pages.
         * @return The widget, owned by the main window.
         */
        QStackedWidget* getStackedWidget() const;

        /**
         * @brief The login page.
         * @return The page, owned by the stacked widget.
         */
        LoginPage* loginPage() const { return loginPage_; }

        /**
         * @brief The chat page.
         * @return The page, owned by the stacked widget.
         */
        ChatPage* chatPage() const { return chatPage_; }

        /** @brief Asks for someone to be blocked or unblocked; see blockChangeRequested(). */
        void requestBlockChange(quint64 userId, bool block) { if (userId != 0) emit blockChangeRequested(userId, block); }

        /** @brief The same by store key, for a linked server's person too (17g-3); see blockKeyChangeRequested(). */
        void requestBlockChangeKey(const QString& peerKey, bool block) { if (!peerKey.isEmpty()) emit blockKeyChangeRequested(peerKey, block); }

        /**
         * @brief The pages open over the login or chat page.
         * @return The stack, owned by the stacked widget.
         */
        ui::PageStack* pages() const { return pages_; }

        /**
         * @brief The model backing the users tree.
         * @return The model, owned here.
         */
        UsersTreeModel* getUsersTreeModel() const { return usersTreeModel; }

        /** @return This server's roster as the members column lists it (MemberListController). */
        MemberSource* homeMembers() const { return homeMembers_; }

        /**
         * @brief The model backing the message view.
         * @return The model, owned here.
         */
        UiMessageModel* getMessageModel() const;

        /**
         * @brief The model backing the channel tree.
         * @return The model, owned here.
         */
        QStandardItemModel* getChannelModel() const;

        /**
         * @brief The model backing the server settings' Members section.
         * @return The model, owned here.
         */
        AdminUserModel* getAdminUserModel() const { return adminUserModel; }

        /** @return Owns theme discovery and application. */
        ThemeManager* getThemeManager() const { return themeManager; }

        /** @return Owns language discovery and application. */
        TranslationManager* getTranslationManager() const { return translationManager; }

        /**
         * @brief Records who is logged in, so the views can tell self from others.
         * @param id The logged-in account's user id.
         */
        void setCurrentUserId(qint64 id) { currentUserId_ = id; }

        /**
         * @brief Records the logged-in account's display name.
         * @param u The username.
         */
        void setCurrentUsername(const QString& u) { currentUsername_ = u; }

        /**
         * @brief Hands over the session whose permissions gate every administrative control.
         * @param session The session, outliving this controller.
         */
        void setSession(session::ClientSession* session);

        /** @brief Offers the server settings as far as the session's permissions allow. */
        void updateAdminAccess();

        /**
         * @brief Shows which server is connected, at the top of the left column.
         * @param name Its name.
         * @param iconBase64 Its icon as base64; empty for none.
         */
        void setServerIdentity(const QString& name, const QString& iconBase64);

        /** @return The server's still picture as it is shown now; empty for none. */
        QString serverStill() const { return serverStill_; }

        /** @brief The connected server's message of the day: under its name, and for its owner to change. */
        void setServerMotd(const QString& motd);

        /**
         * @brief The connected server's animated picture, shown instead of its still one where the header plays it.
         * @param gifBase64 The GIF; empty for none.
         */
        void setServerAnimatedPicture(const QString& gifBase64);

        /** @brief Whether the connected server's Apoptosis Codes are armed, for Server Settings › Security. */
        void setCodesArmed(bool armed);

        /** @brief Heads @p picker's server emoji with the connected server, now and whenever it changes. */
        void followServerIdentity(EmojiPicker* picker);

        /**
         * @brief Makes a list of messages behave as the channel's does: drawn, hovered, clicked and right-clicked the same way.
         * @param view The list.
         * @param model What it shows.
         * @param composer Where its replies are written; whether it is enabled says whether one may reply.
         * @param channel The channel whose permissions hold in it, as it is now.
         * @param main Whether it is the channel's own list, which alone pins and selects several messages.
         */
        void bindMessageList(UiMessageView* view, UiMessageModel* model, DynQTextEdit* composer,
                             std::function<quint64()> channel, bool main = false);

        /**
         * @brief Another model for a bound list (a hub channel's posts on the channel's list), or the model of a list not
         *        bound yet (a hub thread's replies): drawn, hovered and its files handled as the channel's list; its cards,
         *        links, threads, pins and menu are its place's own.
         * @param rules What its rows' right-click menu offers and does.
         * @return Its delegate, for the place's own wiring.
         */
        UiMessageDelegate* addListModel(UiMessageView* view, UiMessageModel* model, std::shared_ptr<MessageMenuRules> rules);

        /** @brief Shows @p model (bindMessageList()'s or addListModel()'s) in @p view, with its delegate; nullptr for its own. */
        void showListModel(UiMessageView* view, UiMessageModel* model);

        /**
         * @brief Lets something else add to a bound list's message menu.
         * @param extend Given the menu and the message it is for, before the actions for moderators.
         */
        void setMessageMenuExtension(UiMessageView* view, std::function<void(QMenu&, const QModelIndex&)> extend);

        /**
         * @brief More for a member's context menu: on their card, and in the members list.
         * @param extend Adds to the menu for a member, by id.
         */
        void setMemberMenuExtension(std::function<void(QMenu&, quint64)> extend);

        /**
         * @brief The first entries of a channel's or a category's menu in the channel list.
         *
         * For entries anyone may use, such as marking as read; the editing ones for
         * those who manage channels follow them.
         *
         * @param lead Adds to the menu for the row, a category or a channel.
         */
        void setChannelMenuLead(std::function<void(synapsys::ui::Menu&, const QModelIndex&)> lead);

        /** @return The composer the emoji picker was last opened from, where what it picks goes. */
        DynQTextEdit* emojiTarget() const { return currentEmojiTarget; }

        /**
         * @brief The server applied a channel batch; the open settings page takes its new ids.
         * @param mappings Temporary ids to the ones the server gave them.
         */
        void onChannelBatchApplied(const QHash<QString, uint64_t>& mappings);

        /** @brief The server refused a channel batch; the settings page lets it be fixed. */
        void onChannelBatchFailed();

        /**
         * @brief Shows recovery details the one time they can be seen, over whatever is open.
         *
         * A newer set replaces one still shown, since it is what works now.
         *
         * @param page The page, which the page stack takes ownership of.
         */
        void showRecoveryDetails(synapsys::ui::Page* page);

        /**
         * @brief Opens the server settings at one section, or brings them forward there.
         * @param section Which one; the first this account may see if not that.
         */
        void openServerSettingsAt(ServerSettingsPage::Section section);

        /**
         * @brief Gives the server settings' Template section the controller that imports.
         * @param importer Lives as long as this.
         */
        void setTemplateImporter(TemplateImportController* importer) { templateImporter_ = importer; }

        /** @brief The reflexes' controller, which the Reflexes section talks to. */
        void setReflexController(ReflexController* reflexes) { reflexController_ = reflexes; }

        /**
         * @brief The server answered a role change; forwarded to the server settings if open.
         * @param success Whether it was applied.
         * @param action Which change.
         * @param roleId The role concerned.
         * @param error The translated reason when refused.
         */
        void onRoleManageResult(bool success, const QString& action, const QString& roleId, const QString& error);

        /**
         * @brief The server minted an invite; shown in the server settings if open.
         * @param code The code.
         * @param expiresAt When it stops working.
         */
        void onInviteCreated(const QString& code, const QString& expiresAt);

        /**
         * @brief The server refused to mint an invite.
         * @param error The translated reason.
         */
        void onInviteCreateFailed(const QString& error);

        /** @brief Whether invites are paused, for the Invites page. */
        void onInvitePauseReceived(const QJsonObject& state);

        /** @brief A pause or resume was refused, for the Invites page. */
        void onInvitePauseFailed(const QString& error);

        /** @brief The invite codes still waiting, for the Invites page. */
        void onInvitesReceived(const QJsonArray& invites);

        /** @brief Withdrawing an invite was refused, for the Invites page. */
        void onInviteRevokeFailed(const QString& error);

        /**
         * @brief A page of the audit log arrived; shown in the server settings if open.
         * @param response As the server sent it.
         */
        void onAuditLogReceived(const QJsonObject& response);

        /**
         * @brief A Plexus frame arrived; passed to Server Settings › Plexus if the page is open.
         * @param magic Which; see MessageController::plexusFrame().
         * @param obj As the server sent it.
         */
        void onPlexusFrame(quint32 magic, const QJsonObject& obj);

        /**
         * @brief The server's settings arrived; shown in the server settings if open.
         * @param settings Name to {value, min, max, default}.
         */
        void onServerSettings(const QJsonObject& settings);

        /**
         * @brief A change to a server setting was refused.
         * @param error The translated reason.
         */
        void onServerSettingRefused(const QString& error);

        /** @brief Saving the server's profile went through. */
        void onServerProfileSaved();

        /** @brief Saving the server's profile was refused; @p error is the translated reason. */
        void onServerProfileRefused(const QString& error);

        /** @brief The server answered a change to its emoji and stickers. */
        void onExpressionAnswered(const QString& op, const QJsonObject& answer);

        /** @brief Pictures arrived by hash; an open member card re-reads its banner. */
        void onImagesStored();

    public slots:
        /**
         * @brief Opens a member's card beside what was clicked elsewhere, as a call's person menu.
         * @param userId The member.
         * @param anchor What was clicked, on screen.
         */
        void showMemberCard(quint64 userId, const QRect& anchor) { showCardFor(userId, anchor); }

        /**
         * @brief A member's card from elsewhere (a Plexus Hub's lists, 17h-fix), beside @p anchor or to its left.
         * @return false when the roster does not hold them (nothing shown).
         */
        bool showMemberCardAt(quint64 userId, const QRect& anchor, bool leftOf);

        /** @brief Opens the composer's emoji picker over another composer (a Plexus Hub's, 17h-fix); see emojiTarget(). */
        void openEmojiPicker(DynQTextEdit* composer);

        /**
         * @brief Opens a link from a message, asking first when it is not what it says.
         * @param href Where it goes.
         * @param text What the message showed.
         */
        void openMessageLink(const QString& href, const QString& text);

        /** @brief Switches to the chat page and enables its controls. */
        void showChatUI();

        /** @brief Switches to the authentication page and hides chat controls. */
        void showAuthUI();

        /**
         * @brief Ends what the session showed, for a switch to another saved server: the chat page stays.
         *
         * As showAuthUI() leaves things, but on the chat page, with the channel
         * and member lists emptied for the other server's.
         */
        void showSwitchingUI();

        /**
         * @brief Turns the message view's multi-select mode on or off.
         * @param active true to start choosing messages.
         */
        void setBulkSelectModeActive(bool active);

        /**
         * @brief Whether multi-select mode is on.
         * @return true while messages are being chosen.
         */
        bool bulkSelectModeActive() const { return bulkModeActive_; }

    signals:
        /** @brief Server Settings was opened afresh: whoever feeds a part of it connects to @p page now. */
        void serverSettingsOpened(ServerSettingsPage* page);

        /** @brief Pictures by hash that a list shows and has not got: reflexes' pictures. */
        void picturesNeeded(const QStringList& hashes);

        /** @brief The connected server's name or icon changed. */
        void serverIdentityChanged(const QString& name, const QString& iconBase64);

        /** @brief The login button was clicked. */
        void loginButtonClicked();

        /** @brief The register button was clicked. */
        void registerButtonClicked();

        /** @brief Disconnecting was asked for, from the sidebar. */
        void disconnectActionTriggered();

        /** @brief The user settings were asked for, from the sidebar or the account's own card. */
        void editProfileActionTriggered();

        /**
         * @brief An emoji was picked.
         * @param shortcode The emoji's shortcode.
         */
        void emojiSelected(const QString &shortcode);

        /** @brief One of the server's emoji was chosen in the composer's picker. */
        void customEmojiSelected(quint64 id);

        /** @brief One of the server's stickers was chosen, to be sent at once. */
        void stickerSelected(quint64 id);

        /**
         * @brief A channel structure change should be sent to the server.
         * @param payload The serialised channel update.
         */
        void requestChannelUpdate(const QByteArray &payload);

        /**
         * @brief The user asked to edit a message.
         * @param index The message to edit.
         */
        void editMessageRequested(const QModelIndex& index);

        /**
         * @brief The user asked to reply to a message.
         * @param index The message to reply to.
         */
        void replyMessageRequested(const QModelIndex& index);

        /** @brief A thread is to start from a channel's message. */
        void threadCreateRequested(const QModelIndex& index);

        /** @brief A thread is to be opened, by its id. */
        void threadOpenRequested(const QString& threadId);

        /** @brief "Close poll" or "Close form" was chosen on a card. */
        void cardCloseRequested(const QModelIndex& index);

        /** @brief "View answers" was chosen on a form. */
        void cardAnswersRequested(const QModelIndex& index);

        /** @brief "Edit post" was chosen on a post of this account's. */
        void postEditRequested(const QModelIndex& index);

        /**
         * @brief The user asked to delete a message.
         * @param index The message to delete.
         */
        void deleteMessageRequested(const QModelIndex& index);

        /**
         * @brief The user asked to pin or unpin a message.
         * @param messageId The message.
         * @param pin true to pin, false to unpin.
         */
        void pinMessageRequested(const QString& messageId, bool pin);

        /** @brief "Save message" or "Remove from saved" was picked on a message. */
        void saveMessageRequested(const QModelIndex& index);

        /** @brief A message is to be copied into a personal notebook; an empty @p notebookId is a new one, named first. */
        void saveToNotesRequested(const QModelIndex& index, const QString& notebookId);

        /** @brief A note is to be made into an event of My calendar. */
        void noteToCalendarRequested(const QString& notebookId, const QString& noteId);

        /** @brief A note is to be moved to another notebook. */
        void moveNoteRequested(const QString& noteId, const QString& notebookId);

        /** @brief "Forward" was picked on a message. */
        void forwardMessageRequested(const QModelIndex& index);

        /**
         * @brief A channel message is to become an item of the list @p listId: its words, and where it is, to go back to.
         */
        void addToListRequested(quint64 listId, const QString& channelId, const QString& messageId, const QString& words);

        /**
         * @brief Something to react to a message with is to be chosen, from its context menu.
         * @param index The message.
         * @param anchor Where the menu was opened, in global coordinates.
         */
        void reactionPickerRequested(const QModelIndex& index, const QRect& anchor);

        /**
         * @brief A reaction is to be taken off a message for everyone, from its chip's context menu.
         * @param messageId The message.
         * @param key The reaction.
         */
        void reactionClearRequested(const QString& messageId, const QString& key);

        /**
         * @brief A channel is to be unread again from a message on, from its context menu.
         * @param channelId The channel.
         * @param messageId The first message to call unread.
         */
        void markUnreadRequested(const QString& channelId, const QString& messageId);

        /** @brief The keyboard shortcuts sheet is to open, from the self panel's menu. */
        void shortcutsRequested();

        /** @brief "Share my contact" from the self panel's menu (17b). */
        void shareContactRequested();

        /**
         * @brief The user asked for a moderation action.
         * @param action Which action: kick, ban, unban, delete, add_role or remove_role.
         * @param userId Who it is aimed at.
         * @param roleId The role, for role actions; empty otherwise.
         */
        void requestUserManagementAction(const QString& action, const QString& userId, const QString& roleId);

        /** @brief The user asked to time a member out; see MembersSection::requestTimeout(). */
        void requestTimeout(const QString& userId, int seconds, const QString& reason);

        /** @brief The user asked to pause invites, 0 minutes for until resumed. */
        void requestInvitePause(int minutes);

        /** @brief The user asked to resume invites. */
        void requestInviteResume();

        /** @brief The Invites page asks whether invites are paused. */
        void requestInvitePauseState();

        /** @brief The Invites page asks for the codes still waiting. */
        void requestInviteList();

        /** @brief The user asked to withdraw an invite code. */
        void requestInviteRevoke(const QString& code);

        /**
         * @brief The user asked for a role change.
         * @param body The request as the server reads it.
         */
        void requestRoleManage(const QJsonObject& body);

        /**
         * @brief The user asked for an invite code.
         * @param hours How long it should be redeemable for.
         */
        void requestInviteCreate(int hours);

        /**
         * @brief The user asked for a page of the audit log.
         * @param query See SocketManager::sendAuditLogRequest().
         */
        void requestAuditLog(const QJsonObject& query);

        /**
         * @brief Server Settings › Plexus sends a request about links.
         * @param magic One of the MAGIC_PLEXUS_* client frames.
         * @param body Its payload.
         */
        void requestPlexus(quint32 magic, const QJsonObject& body);

        /** @brief Settings › Plexus › Hubs sends a request (17g-5): SocketManager::sendHubRequest. */
        void requestHub(quint32 magic, const QJsonObject& body);

        /** @brief The server settings page wants the server's settings. */
        void requestServerSettings();

        /**
         * @brief The user saved a server setting.
         * @param name The setting.
         * @param value Its new value.
         */
        void requestServerSettingUpdate(const QString& name, int value);

        /** @brief The owner saved the server's profile: {name?, motd?, picture?, still?}. */
        void requestServerProfileSave(const QJsonObject& changes);

        /** @brief Adds one of the server's emoji or stickers. */
        void requestExpressionAdd(const QString& kind, const QString& name, const QString& imageBase64);
        /** @brief Renames one. */
        void requestExpressionRename(quint64 id, const QString& name);
        /** @brief Removes one. */
        void requestExpressionDelete(quint64 id);

        /**
         * @brief The user asked to start a direct message.
         * @param userId The peer to message.
         * @param username Their display name.
         */
        void requestStartDm(const QString& userId, const QString& username);

        /**
         * @brief The user asked to block or unblock someone, from a menu, a card or a notice.
         *
         * A block is confirmed first by whoever takes it; an unblock is not.
         * @param userId Who.
         * @param block Whether to block them.
         */
        void blockChangeRequested(quint64 userId, bool block);

        /**
         * @brief As blockChangeRequested(), naming the person by their store key: a userId here, or a linked server's
         *        person's key (17g-3).
         */
        void blockKeyChangeRequested(const QString& peerKey, bool block);

        /**
         * @brief The user chose a presence, from the account panel or their own card.
         * @param presence The choice.
         */
        void presenceChosen(synapsys::model::Presence presence);

        /**
         * @brief The user asked to delete several messages at once.
         * @param messageIds The messages selected.
         */
        void bulkDeleteMessagesRequested(const QStringList& messageIds);

        /**
         * @brief The user asked to move several messages at once.
         * @param messageIds The messages selected.
         * @param targetChannelId The channel to move them to.
         */
        void bulkMoveMessagesRequested(const QStringList& messageIds, const QString& targetChannelId);

    protected:
        /**
         * @brief Watches the composer and the message view for key events.
         * @param obj The object the event was sent to.
         * @param event The event itself.
         * @return true if the event was handled here.
         */
        bool eventFilter(QObject* obj, QEvent* event) override;

    private:
        /** @brief Builds the widgets, models and view configuration. */
        void setupUiComponents();

        /**
         * @brief Opens a message list's context menu.
         * @param view The list.
         * @param pos Where the menu was asked for, in view coordinates.
         */
        /**
         * @brief A message's menu.
         * @param pos Where in the list's viewport it was asked for.
         * @param row The message, when known already; else the one at @p pos.
         * @param shownAt Where on screen it opens; null for at @p pos.
         */
        void onMessageContextMenu(UiMessageView* view, const QPoint& pos, const QModelIndex& row = {}, const QPoint& shownAt = {});

        /**
         * @brief Opens the channel tree's context menu, for those who may manage channels.
         * @param pos Where the menu was asked for, in view coordinates.
         */
        void onChannelTreeContextMenu(const QPoint& pos);

        /**
         * @brief Asks for a channel in a category, from its "+" or its menu, and makes it in one batch.
         *
         * Private from the start when asked: the channel and who may see it go
         * together, so it is never public for a moment. The server checks it all.
         *
         * @param category The category's row in the channel tree.
         */
        void createChannelIn(const QModelIndex& category);

        /**
         * @brief For each channel batch on its way, in order, whether the "+" sent it rather than Channels settings.
         *
         * The server answers them in the order sent, and an answer goes only to the one that asked.
         */
        QVector<bool> channelBatchesFromSidebar_;

        /** @brief The chat page's Designer form, for its widgets. */
        Ui::ChatPage* ui;

        /** @brief The login page's Designer form, for its widgets. */
        Ui::LoginPage* loginUi_;

        /** @brief Pointer to the main application window. */
        QMainWindow* mainWindow;

        /** @brief Owns theme discovery and application. */
        ThemeManager* themeManager = nullptr;

        /** @brief Owns language discovery and application. */
        TranslationManager* translationManager = nullptr;

        /** @brief Main stacked widget controlling login/chat page switching. */
        QStackedWidget* stackedWidget;

        /** @brief The page before a login. */
        LoginPage* loginPage_;

        /** @brief The page for a login. */
        ChatPage* chatPage_;

        /** @brief The pages open over the login or chat page. */
        ui::PageStack* pages_ = nullptr;

        /** @brief Model backing the users tree. */
        UsersTreeModel* usersTreeModel = nullptr;

        /** @brief What showAuthUI() and showSwitchingUI() both end: pages, pop-ups and pickers of the session. */
        void endSessionUi();

        /** @brief Model storing chat messages displayed in the message view. */
        UiMessageModel* messageModel;

        /** @brief Model representing the channel hierarchy. */
        QStandardItemModel* channelModel = nullptr;

        /** @brief Emoji picker popup widget. */
        EmojiPicker* emojiPicker = nullptr;

        /** @brief Text edit currently receiving inserted emojis. */
        DynQTextEdit* currentEmojiTarget = nullptr;

        /** @brief Display name of the logged-in account. */
        QString currentUsername_;

        /** @brief The session, for permissions; null until setSession(). */
        session::ClientSession* session_ = nullptr;

        /** @brief The server's name and settings, at the top of the left column. */
        ServerHeader* serverHeader_ = nullptr;

        /** @brief The server settings page while it is open. */
        QPointer<ServerSettingsPage> serverSettings_;

        /** @brief What the connected server said about its Apoptosis Codes, for a settings page opened later. */
        bool codesArmed_ = false;

        /** @brief The connected server's profile: its name, still and animated pictures, and message of the day. */
        QString serverName_;
        QString serverStill_;
        QString serverGif_;
        QString serverMotd_;

        /** @brief Shows the profile wherever it is shown: the header, and the server settings when open. */
        void showServerProfile();

        /** @brief Imports server templates for the Template section; null until set. */
        TemplateImportController* templateImporter_ = nullptr;
        ReflexController* reflexController_ = nullptr;

        /** @brief See setMemberMenuExtension(). */
        std::function<void(QMenu&, quint64)> memberMenu_;

        /** @brief See setChannelMenuLead(). */
        std::function<void(synapsys::ui::Menu&, const QModelIndex&)> channelMenuLead_;

        /** @brief The member card, created on first use. */
        MemberCard* memberCard_ = nullptr;
        MemberSource* homeMembers_ = nullptr;   ///< See homeMembers().

        /** @brief Chooses between the channels and the conversations in the left column. */
        SidebarSwitch* sidebarSwitch_ = nullptr;

        /** @brief The logged-in account, at the foot of the left column. */
        SelfPanel* selfPanel_ = nullptr;

        /** @return The member card, created and wired on first use. */
        MemberCard* memberCard();

        /**
         * @brief Opens the logged-in account's own card above the profile panel.
         * @param anchor The panel, on screen.
         */
        void showOwnCard(const QRect& anchor);

        /**
         * @brief Takes a role from a member, as their card asked; asks first when it is one's own way to manage roles.
         * @param userId The member.
         * @param roleId The role.
         */
        void removeRoleFromCard(quint64 userId, quint64 roleId);

        /** @brief Model backing the server settings' Members section. */
        AdminUserModel* adminUserModel = nullptr;

        /** @brief User id of the logged-in account. */
        qint64 currentUserId_ = 0;


        /** @brief True while messages are being chosen in the message view. */
        bool bulkModeActive_ = false;

        /** @brief A list of messages as bindMessageList() was given it. */
    public:
        /** @brief Which messages may be forwarded, as ForwardController decides; none until it says. */
        void setForwardTest(std::function<bool(const QModelIndex&)> mayForward) { mayForward_ = std::move(mayForward); }

    private:
        std::function<bool(const QModelIndex&)> mayForward_;

        struct MessageList {
            UiMessageView*           view = nullptr;
            UiMessageModel*          model = nullptr;
            DynQTextEdit*            composer = nullptr;
            std::function<quint64()> channel;
            bool                     main = false;
            /** @brief What else its menu offers for a message, as a forum post's replies offer "Mark as solution". */
            std::function<void(QMenu&, const QModelIndex&)> extendMenu;
            UiMessageDelegate*       delegate = nullptr;
            /** @brief What its rows' menu offers: this server's (HomeMenuRules), or another place's (addListModel()). */
            std::shared_ptr<MessageMenuRules> rules;
        };

        /** @return A delegate for @p model's rows in @p view, wired as every list's; @p homeActions adds this server's cards, threads, pins and links. */
        UiMessageDelegate* wireRows(UiMessageView* view, UiMessageModel* model, bool homeActions, bool main);

        /** @brief What every bound list does whatever model it shows: hover, menu, repaints. Once per list. */
        void bindView(UiMessageView* view);

        /** @return The list whose view or model @p viewOrModel is; null for none. */
        const MessageList* listFor(const QObject* viewOrModel) const;

        /** @brief Every list of messages bound, the channel's first. */
        QVector<MessageList> lists_;

        /** @brief A video playing in its message's card, in whichever list. */
        InlineVideo* inlineVideo_ = nullptr;

        /** @brief Messages picked while choosing messages. */
        QSet<QString> bulkSelectedIds_;

        /**
         * @brief Asks which channel to move the selected messages to.
         * @param onChosen Given the chosen channel's id; not called if the user cancels.
         */
        void askForTargetChannel(std::function<void(const QString&)> onChosen);
    private slots:
        /**
         * @brief Shows the emoji picker anchored to a widget.
         * @param anchor The widget the popup is positioned against.
         */
        void handleEmojiButton(QWidget* anchor);

        /**
         * @brief Stars a GIF from a message, or unstars it if it already is.
         * @param gif The GIF, whose file has to be here already.
         */
        void toggleGifFavorite(const synapsys::utils::MessageMarkup::Attachment& gif);

        /** @brief Opens the server settings page, or brings it forward if it is open. */
        void openServerSettings();

        /**
         * @brief Shows the card of a clicked member beside the members list.
         * @param index The member's row.
         * @param rowRect Where the row is on screen.
         */
        void onMemberClicked(const QModelIndex& index, const QRect& rowRect);

        /** @brief The members list's context menu for the member in @p index, at @p globalPos. */
        void onMemberContextMenu(const QModelIndex& index, const QPoint& globalPos);

        /**
         * @brief Opens a member's card beside what was clicked in a conversation.
         * @param userId The member.
         * @param anchor What was clicked, on screen.
         */
        void showCardFor(quint64 userId, const QRect& anchor);

        /**
         * @brief What a member's card shows, from their row in the roster.
         * @param index The row.
         * @return The card's contents.
         */
        MemberCard::Info cardInfoFor(const QModelIndex& index) const;

        /**
         * @brief Asks where to save a file from a message, then saves it there.
         * @param index The message.
         * @param fileIndex Which of its files.
         */
        void saveFileAttachment(const QModelIndex& index, int fileIndex);

        /**
         * @brief Plays a video or a sound from a message in its card, fetching it first if need be.
         * @param index The message.
         * @param fileIndex Which of its files.
         */
        void playFileAttachment(const QModelIndex& index, int fileIndex);

        /**
         * @brief Adds or removes one message from the multi-select set.
         * @param index The message whose row was clicked.
         */
        void onBulkCheckToggled(const QModelIndex& index);
    };

}