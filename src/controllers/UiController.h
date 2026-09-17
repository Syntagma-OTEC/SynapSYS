/**
 * @file UiController.h
 * @brief Declares the UiController class responsible for managing the application's UI logic.
 * @author SashexSRB
 *
 * UiController acts as an intermediary between the graphical interface and the
 * application logic. It initializes UI components, manages models used by
 * Qt views, controls page switching between authentication and chat views,
 * and emits signals for user-triggered actions.
 */


#pragma once

#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/ui/components/dialogs/ChannelManagerDialog.h"
#include <QMainWindow>
#include <QStackedWidget>
#include <QStandardItemModel>
#include "src/model/User.h"
#include "src/ui/components/dialogs/ManageUsersDialog.h"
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
class MainWindow;

namespace synapsys::controller {
    /**
     * @class UiController
     * @brief Manages UI initialization, state transitions, and UI-related models.
     *
     * The UiController is responsible for configuring widgets created by Qt Designer,
     * managing data models used by views (messages, users, channels), handling
     * UI state transitions, and emitting signals for user interactions such as
     * login requests, disconnections, or channel updates.
     */
    class UiController : public QObject {
        Q_OBJECT
    public:
        /**
        * @brief Constructs the UI manager.
        *
        * Initializes all UI components, models, and internal state required
        * for the graphical interface.
        *
        * @param ui Pointer to the generated Qt UI structure.
        * @param mainWindow Pointer to the application's main window.
        * @param themeManager Owns theme discovery/application.
        * @param translationManager Owns language discovery/application.
        * @param parent Optional parent QObject.
        */
        explicit UiController(Ui::MainWindow* ui, QMainWindow* mainWindow, ThemeManager* themeManager, TranslationManager* translationManager, QObject* parent = nullptr);

        /**
         * @brief Destroys the UI manager and releases allocated models.
         */
        ~UiController();

        /**
         * @brief Returns the main stacked widget controlling application pages.
         *
         * @return Pointer to the stacked widget.
         */
        QStackedWidget* getStackedWidget() const;

        /**
         * @brief Returns the login page widget.
         *
         * @return Pointer to the login page.
         */
        QWidget* getLoginPage() const;

        /**
         * @brief Returns the chat page widget.
         *
         * @return Pointer to the chat page.
         */
        QWidget* getChatPage() const;

        UsersTreeModel* getUsersTreeModel() const { return usersTreeModel; }

        /**
         * @brief Returns the message model used by the message view.
         *
         * @return Pointer to the message model.
         */
        UiMessageModel* getMessageModel() const;

        /**
         * @brief Returns the channel tree model.
         *
         * @return Pointer to the channel model.
         */
        QStandardItemModel* getChannelModel() const;

        AdminUserModel* getAdminUserModel() const { return adminUserModel; }
        void setCurrentUserId(qint64 id) { currentUserId_ = id; }

        void setCurrentUsername(const QString& u) { currentUsername_ = u; }
        void setCurrentRole(const QString& r)     { currentRole_ = r; }

        /**
         * @brief Pointer to the currently active channel manager dialog.
         *
         * This dialog is created when administrators manage channel
         * structures and destroyed when no longer needed.
         */
        ChannelManagerDialog* channelManagerDialog = nullptr;

        /**
         * @brief Updates the administration menu according to user privileges.
         *
         * Enables or disables administrative actions depending on the role
         * of the currently authenticated user.
         *
         * @param user Authenticated user object.
         */
        void updateAdminMenu(const User& user);

    public slots:
        /**
         * @brief Switches the interface to the chat UI.
         *
         * Enables chat-related controls and initializes the emoji picker
         * if it does not already exist.
         */
        void showChatUI();

        /**
         * @brief Switches the interface to the authentication UI.
         *
         * Disables chat controls and hides administrative features.
         */
        void showAuthUI();

        void setBulkSelectModeActive(bool active);
        bool bulkSelectModeActive() const { return bulkModeActive_; }

    signals:
        /**
         * @brief Emitted when the login button is clicked.
         */
        void loginButtonClicked();

        /**
         * @brief Emitted when the register button is clicked.
         */
        void registerButtonClicked();

        /**
         * @brief Emitted when the disconnect action is triggered.
         */
        void disconnectActionTriggered();

        /**
         * @brief Emitted when the profile editing action is triggered.
         */
        void editProfileActionTriggered();

        /**
         * @brief Emitted when an emoji is selected from the emoji picker.
         *
         * @param shortcode Emoji shortcode selected by the user.
         */
        void emojiSelected(const QString &shortcode);

        /**
         * @brief Emitted when a channel update request should be sent to the server.
         *
         * @param payload Serialized channel update payload.
         */
        void requestChannelUpdate(const QByteArray &payload);

        void editMessageRequested(const QModelIndex& index);
        void deleteMessageRequested(const QModelIndex& index);

        void requestUserManagementAction(const QString& action, const QString& userId);

        void requestStartDm(const QString& userId, const QString& username);

        void bulkDeleteMessagesRequested(const QStringList& messageIds);
        void bulkMoveMessagesRequested(const QStringList& messageIds, const QString& targetChannelId);

    protected:
        bool eventFilter(QObject* obj, QEvent* event) override;

    private:
        /**
         * @brief Initializes UI widgets, models, and view configuration.
         */
        void setupUiComponents();

        /** @brief Pointer to the Qt Designer generated UI structure. */
        Ui::MainWindow* ui;

        /** @brief Pointer to the main application window. */
        QMainWindow* mainWindow;

        ThemeManager* themeManager = nullptr;

        TranslationManager* translationManager = nullptr;

        /** @brief Main stacked widget controlling login/chat page switching. */
        QStackedWidget* stackedWidget;

        /** @brief Login page widget. */
        QWidget* pgLogin;

        /** @brief Chat page widget. */
        QWidget* pgChat;

        UsersTreeModel* usersTreeModel = nullptr;

        /** @brief Model storing chat messages displayed in the message view. */
        UiMessageModel* messageModel;

        /** @brief Model representing the channel hierarchy. */
        QStandardItemModel* channelModel = nullptr;

        /** @brief Emoji picker popup widget. */
        EmojiPicker* emojiPicker = nullptr;

        /** @brief Text edit currently receiving inserted emojis. */
        DynQTextEdit* currentEmojiTarget = nullptr;

        QString currentUsername_;
        QString currentRole_;

        AdminUserModel* adminUserModel = nullptr;
        qint64 currentUserId_ = 0;
        ManageUsersDialog* manageUsersDialog = nullptr;

        void setupThemeMenu();

        void setupLanguageMenu();

        bool bulkModeActive_ = false;
        QSet<QString> bulkSelectedIds_;
        QString promptForTargetChannel();
    private slots:
        /**
         * @brief Displays the emoji picker anchored to the input widget.
         *
         * @param anchor Widget used to determine the popup position.
         */
        void handleEmojiButton(QWidget* anchor);

        /**
         * @brief Opens the channel manager dialog.
         *
         * Allows administrators to create, edit, or remove channels.
         */
        void setupChannelManager();

        void onMessageContextMenu(const QPoint& pos);

        void openManageUsersDialog();

        void onActiveThemeChanged(const QString& id);

        void onActiveLanguageChanged(const QString& code);

        void onBulkCheckToggled(const QModelIndex& index);
    };

}