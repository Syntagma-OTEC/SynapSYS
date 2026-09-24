/**
 * @file ManageUsersDialog.h
 * @brief Administration dialog: promote, demote, kick, ban, unban and delete.
 * @author SashexSRB
 *
 * The buttons are enabled from the same rules the server enforces, so an action
 * the server would refuse cannot be clicked in the first place.
 */

#pragma once

#include <QDialog>
#include <QTableView>
#include <QPushButton>
#include "src/ui/components/models/AdminUserModel.h"

/**
 * @class ManageUsersDialog
 * @brief Lists every account and offers the actions the actor's role allows.
 */
class ManageUsersDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @brief Builds the dialog around the roster model.
     * @param model The accounts to list.
     * @param currentUserId The acting account, which cannot act on itself.
     * @param currentUserRole The acting account's role, which gates the buttons.
     * @param parent Parent widget.
     */
    explicit ManageUsersDialog(AdminUserModel* model, qint64 currentUserId, const QString& currentUserRole, QWidget* parent = nullptr);

    signals:
        /**
         * @brief The user confirmed a moderation action.
         * @param action Which action: promote, demote, kick, ban, unban or delete.
         * @param userId Who it is aimed at.
         */
        void requestUserAction(const QString& action, const QString& userId);

private slots:
    /** @brief Enables only the actions the selected row allows. */
    void updateButtonStates();

    /** @brief Confirms, then requests a promotion. */
    void onPromote();

    /** @brief Confirms, then requests a demotion. */
    void onDemote();

    /** @brief Confirms, then requests a kick. */
    void onKick();

    /** @brief Confirms, then requests a ban. */
    void onBan();

    /** @brief Confirms, then requests an unban. */
    void onUnban();

    /** @brief Confirms, then requests an account deletion. */
    void onDelete();

private:
    /** @brief The accounts being listed. */
    AdminUserModel* model_;

    /** @brief The acting account, which cannot act on itself. */
    qint64 currentUserId_;

    /** @brief The acting account's role. */
    QString currentUserRole_;

    /** @brief The table showing the accounts. */
    QTableView* table_;

    /** @brief The action buttons, enabled per selection. */
    QPushButton *btnPromote_, *btnDemote_, *btnKick_, *btnBan_, *btnUnban_, *btnDelete_;

    /** @brief True if the acting account is an administrator. */
    bool isAdmin_ = false;

    /**
     * @brief The account selected in the table.
     * @return Its user id, empty if nothing is selected.
     */
    QString selectedUserId() const;

    /**
     * @brief Whether the selected row is the acting account.
     * @return true if they are the same account.
     */
    bool selectedIsSelf() const;

    /**
     * @brief Whether the selected account is already banned.
     * @return true if it is, which is what separates ban from unban.
     */
    bool selectedIsBanned() const;

    /**
     * @brief Whether the selected account outranks the actor.
     * @return true if the actor may not act on them.
     */
    bool selectedOutranksActor() const;
};
