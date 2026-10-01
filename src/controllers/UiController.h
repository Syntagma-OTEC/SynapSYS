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
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/ui/components/dialogs/ChannelManagerDialog.h"
#include <QMainWindow>
#include <QStackedWidget>
#include <QStandardItemModel>
#include "src/model/User.h"
#include "src/ui/components/dialogs/ManageUsersDialog.h"
#include "src/ui/components/dialogs/RolesDialog.h"
#include "src/ui/components/dialogs/InviteDialog.h"
#include "src/ui/components/elements/MemberCard/MemberCard.h"
#include "src/ui/components/models/AdminUserModel.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/theme/ThemeManager.h"
#include "src/i18n/TranslationManager.h"

using synapsys::model::User;
using synapsys::theme::ThemeManager;
using synapsys::i18n::TranslationManager;

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

class EmojiPicker;
class SelfPanel;
class SidebarSwitch;
class MainWindow;

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class PageStack; }

namespace synapsys::controller {
    /**
     * @class UiController
     * @brief Manages UI initialization, state transitions, and UI-related models.
     *
     * Configures the widgets Qt Designer created, owns the models the message,
     * user and channel views read, handles page transitions, and emits signals
     * for user interactions such as login, disconnect or channel edits.
     */
    class UiController : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Builds every widget, model and menu the interface needs.
         * @param ui Qt Designer UI pointer for direct widget access.
         * @param mainWindow The application's main window.
         * @param themeManager Owns theme discovery and application.
         * @param translationManager Owns language discovery and application.
         * @param parent Qt parent object.
         */
        explicit UiController(Ui::MainWindow* ui, QMainWindow* mainWindow, ThemeManager* themeManager, TranslationManager* translationManager, QObject* parent = nullptr);

        /** @brief Releases the models this controller allocated. */
        ~UiController();

        /**
         * @brief The stacked widget that switches between pages.
         * @return The widget, owned by the main window.
         */
        QStackedWidget* getStackedWidget() const;

        /**
         * @brief The login page.
         * @return The widget, owned by the stacked widget.
         */
        QWidget* getLoginPage() const;

        /**
         * @brief The chat page.
         * @return The widget, owned by the stacked widget.
         */
        QWidget* getChatPage() const;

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
         * @brief The model backing the manage-users dialog.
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

        /**
         * @brief Pointer to the currently active channel manager dialog.
         *
         * This dialog is created when administrators manage channel
         * structures and destroyed when no longer needed.
         */
        ChannelManagerDialog* channelManagerDialog = nullptr;

        /** @brief Shows and enables the administrative actions the session's permissions allow. */
        void updateAdminMenu();

        /**
         * @brief The server answered a role change; forwarded to the roles dialog if open.
         * @param success Whether it was applied.
         * @param action Which change.
         * @param roleId The role concerned.
         * @param error The translated reason when refused.
         */
        void onRoleManageResult(bool success, const QString& action, const QString& roleId, const QString& error);

        /**
         * @brief The server minted an invite; shown in the invite dialog if open.
         * @param code The code.
         * @param expiresAt When it stops working.
         */
        void onInviteCreated(const QString& code, const QString& expiresAt);

        /**
         * @brief The server refused to mint an invite.
         * @param error The translated reason.
         */
        void onInviteCreateFailed(const QString& error);

        /** @brief Pictures arrived by hash; an open member card re-reads its banner. */
        void onImagesStored();

    public slots:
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
         * @brief Turns the message view's multi-select mode on or off.
         * @param active true to show the selection checkboxes.
         */
        void setBulkSelectModeActive(bool active);

        /**
         * @brief Whether multi-select mode is on.
         * @return true while the selection checkboxes are shown.
         */
        bool bulkSelectModeActive() const { return bulkModeActive_; }

    signals:
        /** @brief The login button was clicked. */
        void loginButtonClicked();

        /** @brief The register button was clicked. */
        void registerButtonClicked();

        /** @brief The disconnect action was triggered. */
        void disconnectActionTriggered();

        /** @brief The profile editing action was triggered. */
        void editProfileActionTriggered();

        /**
         * @brief An emoji was picked.
         * @param shortcode The emoji's shortcode.
         */
        void emojiSelected(const QString &shortcode);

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

        /**
         * @brief The user asked to delete a message.
         * @param index The message to delete.
         */
        void deleteMessageRequested(const QModelIndex& index);

        /**
         * @brief The user asked for a moderation action.
         * @param action Which action: kick, ban, unban, delete, add_role or remove_role.
         * @param userId Who it is aimed at.
         * @param roleId The role, for role actions; empty otherwise.
         */
        void requestUserManagementAction(const QString& action, const QString& userId, const QString& roleId);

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
         * @brief The user asked to start a direct message.
         * @param userId The peer to message.
         * @param username Their display name.
         */
        void requestStartDm(const QString& userId, const QString& username);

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

        /** @brief Pointer to the Qt Designer generated UI structure. */
        Ui::MainWindow* ui;

        /** @brief Pointer to the main application window. */
        QMainWindow* mainWindow;

        /** @brief Owns theme discovery and application. */
        ThemeManager* themeManager = nullptr;

        /** @brief Owns language discovery and application. */
        TranslationManager* translationManager = nullptr;

        /** @brief Main stacked widget controlling login/chat page switching. */
        QStackedWidget* stackedWidget;

        /** @brief Login page widget. */
        QWidget* pgLogin;

        /** @brief Chat page widget. */
        QWidget* pgChat;

        /** @brief The pages open over the login or chat page. */
        ui::PageStack* pages_ = nullptr;

        /** @brief Model backing the users tree. */
        UsersTreeModel* usersTreeModel = nullptr;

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

        /** @brief Opens the role editor. */
        QAction* actionManageRoles_ = nullptr;

        /** @brief Opens the invite dialog. */
        QAction* actionCreateInvite_ = nullptr;

        /** @brief The help menu, added in code and retranslated on a language switch. */
        QMenu* helpMenu_ = nullptr;

        /** @brief The about action, likewise. */
        QAction* aboutAction_ = nullptr;

        /** @brief The roles dialog, created on first use. */
        RolesDialog* rolesDialog_ = nullptr;

        /** @brief The invite dialog, created on first use. */
        InviteDialog* inviteDialog_ = nullptr;

        /** @brief The member card, created on first use. */
        MemberCard* memberCard_ = nullptr;

        /** @brief Chooses between the channels and the conversations in the left column. */
        SidebarSwitch* sidebarSwitch_ = nullptr;

        /** @brief Holds the channel tree and the conversation list, one shown at a time. */
        QStackedWidget* sidebarPages_ = nullptr;

        /** @brief The logged-in account, at the foot of the left column. */
        SelfPanel* selfPanel_ = nullptr;

        /**
         * @brief Puts the switch above the channel tree and the conversation
         *        list, and the profile panel under them.
         *
         * Done in code, like the menu actions added here, so the form stays as
         * Designer left it.
         */
        void setupSidebar();

        /** @return The member card, created and wired on first use. */
        MemberCard* memberCard();

        /**
         * @brief Opens the logged-in account's own card above the profile panel.
         * @param anchor The panel, on screen.
         */
        void showOwnCard(const QRect& anchor);

        /** @brief Model backing the manage-users dialog. */
        AdminUserModel* adminUserModel = nullptr;

        /** @brief User id of the logged-in account. */
        qint64 currentUserId_ = 0;

        /** @brief The manage-users dialog, created on first use. */
        ManageUsersDialog* manageUsersDialog = nullptr;


        /** @brief True while the message view shows selection checkboxes. */
        bool bulkModeActive_ = false;

        /** @brief Messages ticked in multi-select mode. */
        QSet<QString> bulkSelectedIds_;

        /**
         * @brief Asks which channel to move the selected messages to.
         * @return The chosen channel's id, empty if the user cancelled.
         */
        QString promptForTargetChannel();
    private slots:
        /**
         * @brief Shows the emoji picker anchored to a widget.
         * @param anchor The widget the popup is positioned against.
         */
        void handleEmojiButton(QWidget* anchor);

        /** @brief Opens the channel manager dialog. */
        void setupChannelManager();

        /**
         * @brief Opens the message view's context menu.
         * @param pos Where the menu was asked for, in view coordinates.
         */
        void onMessageContextMenu(const QPoint& pos);

        /**
         * @brief Stars a GIF from a message, or unstars it if it already is.
         * @param gif The GIF, whose file has to be here already.
         */
        void toggleGifFavorite(const synapsys::utils::MessageMarkup::Attachment& gif);

        /** @brief Opens the manage-users dialog. */
        void openManageUsersDialog();

        /** @brief Opens the roles dialog. */
        void openRolesDialog();

        /**
         * @brief Shows the card of a clicked member beside the members list.
         * @param index The member's row.
         * @param rowRect Where the row is on screen.
         */
        void onMemberClicked(const QModelIndex& index, const QRect& rowRect);

        /** @brief Opens the invite dialog. */
        void openInviteDialog();

        /**
         * @brief Asks where to save a file from a message, then saves it there.
         * @param index The message.
         * @param fileIndex Which of its files.
         */
        void saveFileAttachment(const QModelIndex& index, int fileIndex);

        /**
         * @brief Opens a video from a message in the player, fetching it first if need be.
         * @param index The message.
         * @param fileIndex Which of its files.
         */
        void playVideoAttachment(const QModelIndex& index, int fileIndex);

        /**
         * @brief Re-reads the strings of the menu items added in code after a language switch.
         * @param code The locale code now in use.
         */
        void onActiveLanguageChanged(const QString& code);

        /**
         * @brief Adds or removes one message from the multi-select set.
         * @param index The message whose checkbox was clicked.
         */
        void onBulkCheckToggled(const QModelIndex& index);
    };

}