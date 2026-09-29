/**
 * @file ManageUsersDialog.h
 * @brief Administration dialog: a member directory with each member's actions beside it.
 * @author SashexSRB
 *
 * A searchable, filterable list of members on the left; the selected one's
 * profile and the actions that apply to them on the right, grouped by how
 * much they do. The actions are offered from the same rules the server
 * enforces, and one that does not apply says why rather than just greying out.
 */

#pragma once

#include <QDialog>

#include "src/ui/components/models/AdminUserModel.h"

class QButtonGroup;
class QLabel;
class QLineEdit;
class QListView;
class QPushButton;
class QStackedWidget;
class QToolButton;
class QWidget;
class MemberFilterProxy;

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
     * @param currentUserRole The acting account's role, which gates the actions.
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

private:
    /** @brief The accounts being listed. */
    AdminUserModel* model_;

    /** @brief Search and filter over model_, sorted by rank. */
    MemberFilterProxy* proxy_ = nullptr;

    /** @brief The acting account, which cannot act on itself. */
    qint64 currentUserId_;

    /** @brief The acting account's role. */
    QString currentUserRole_;

    /** @brief True if the acting account is an administrator. */
    bool isAdmin_ = false;

    /** @brief The member selected, kept by id so a roster update does not lose it. */
    qint64 selectedUserId_ = 0;

    /** @brief True while the selection is being put back after a roster update. */
    bool restoringSelection_ = false;

    QLineEdit*      search_       = nullptr;
    QButtonGroup*   chips_        = nullptr;
    QListView*      list_         = nullptr;
    QStackedWidget* detailPages_  = nullptr;

    QLabel*      avatar_        = nullptr;
    QLabel*      name_          = nullptr;
    QLabel*      rolePill_      = nullptr;
    QLabel*      joined_        = nullptr;
    QLabel*      status_        = nullptr;
    QWidget*     accountRow_    = nullptr;
    QLabel*      accountId_     = nullptr;
    QToolButton* copyAccountId_ = nullptr;

    QWidget*     roleSection_   = nullptr;
    QLabel*      roleNote_      = nullptr;
    QWidget*     dangerSection_ = nullptr;

    QPushButton *btnPromote_ = nullptr, *btnDemote_ = nullptr, *btnKick_ = nullptr,
                *btnBan_ = nullptr, *btnUnban_ = nullptr, *btnDelete_ = nullptr;

    /** @brief Builds the search, the chips and the list. */
    QWidget* buildListPane();

    /** @brief Builds the empty state and the profile with its actions. */
    QWidget* buildDetailPane();

    /** @brief Puts the counts on the filter chips. */
    void updateChipCounts();

    /** @brief Shows the selected member, or the empty state, and which actions apply. */
    void refreshDetail();

    /** @brief Selects selectedUserId_ again after the list changed under it. */
    void restoreSelection();

    /**
     * @brief The selected member's row in the source model.
     * @return The entry, or null if nothing is selected.
     */
    const AdminUserEntry* selectedEntry() const;

    /**
     * @brief Enables or disables an action, saying why when it cannot be used.
     * @param button The action.
     * @param allowed Whether it can be used.
     * @param reason Why not, shown on hover.
     */
    static void offer(QPushButton* button, bool allowed, const QString& reason);

    /**
     * @brief Sends an action at the selected member.
     * @param action Which action.
     */
    void act(const QString& action);
};
