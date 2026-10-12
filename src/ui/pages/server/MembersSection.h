/**
 * @file MembersSection.h
 * @brief The server settings section for members: a directory with each member's actions beside it.
 * @author SashexSRB
 *
 * A searchable, filterable list of members on the left; the selected one's
 * profile and the actions that apply to them on the right, grouped by how
 * much they do. The actions are offered from the same rules the server
 * enforces, and one that does not apply says why rather than just greying out.
 */

#pragma once

#include <QSet>

#include <QWidget>

#include <functional>

#include "src/ui/components/models/AdminUserModel.h"

namespace synapsys::session { class ClientSession; }

class QButtonGroup;
class QLabel;
class QLineEdit;
class QListView;
class QPushButton;
class QStackedWidget;
class QWidget;
class MemberFilterProxy;
class RolePicker;

/**
 * @class MembersSection
 * @brief Lists every account and offers the actions the actor's role allows.
 */
class MembersSection : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Builds the section around the roster model.
     * @param model The accounts to list.
     * @param session The login, whose permissions and rank gate every action.
     * @param parent Parent widget.
     */
    explicit MembersSection(AdminUserModel* model, synapsys::session::ClientSession* session, QWidget* parent = nullptr);

    signals:
        /**
         * @brief The user confirmed a moderation action.
         * @param action Which action: kick, ban, unban, delete, add_role or remove_role.
         * @param userId Who it is aimed at.
         * @param roleId The role, for add_role and remove_role; empty otherwise.
         */
        void requestUserAction(const QString& action, const QString& userId, const QString& roleId);

        /**
         * @brief The user chose to time a member out.
         * @param userId Who.
         * @param seconds For how long.
         * @param reason Why, for the audit log; empty for none.
         */
        void requestTimeout(const QString& userId, int seconds, const QString& reason);

private:
    /** @return How long is left, as the status line says it: minutes, hours or days, rounded up. */
    static QString leftText(qint64 ms);

    /** @brief The accounts being listed. */
    AdminUserModel* model_;

    /** @brief Search and filter over model_, sorted by rank. */
    MemberFilterProxy* proxy_ = nullptr;

    /** @brief The login: permissions, rank and the role list. */
    synapsys::session::ClientSession* session_;

    /** @brief The acting account, which cannot act on itself. */
    qint64 currentUserId_;

    /** @brief The member selected, kept by id so a roster update does not lose it. */
    qint64 selectedUserId_ = 0;

    /** @brief True while the selection is being put back after a roster update. */
    bool restoringSelection_ = false;

    /** @brief What the role chips were last built from; the same again builds nothing. */
    QString rolesShown_;

    /** @brief The style the role pill was last given; the same again is not set again. */
    QString rolePillStyle_;

    QLineEdit*      search_       = nullptr;
    QButtonGroup*   chips_        = nullptr;
    QListView*      list_         = nullptr;
    QStackedWidget* detailPages_  = nullptr;

    QLabel*      avatar_        = nullptr;
    QLabel*      name_          = nullptr;
    QLabel*      handle_        = nullptr;
    QLabel*      rolePill_      = nullptr;
    QLabel*      joined_        = nullptr;
    QLabel*      status_        = nullptr;
    QLabel*      userId_        = nullptr;
    QWidget*     accountRow_    = nullptr;
    QLabel*      accountId_     = nullptr;

    QWidget*     roleSection_   = nullptr;

    /** @brief The member's roles as chips, grouped under their dividers, and the "+" after them. */
    QWidget*     roleChips_     = nullptr;

    /** @brief The list the "+" opens; made the first time. */
    RolePicker*  picker_        = nullptr;

    /** @brief Who the roles picked go to: the member selected when the "+" was clicked. */
    qint64       pickerFor_     = 0;

    QWidget*     modSection_    = nullptr;
    QWidget*     dangerSection_ = nullptr;

    QPushButton *btnKick_ = nullptr, *btnBan_ = nullptr, *btnUnban_ = nullptr, *btnDelete_ = nullptr;
    QPushButton *btnTimeout_ = nullptr, *btnEndTimeout_ = nullptr;

    /** @brief Rebuilds the member's role chips and the "+" after them. */
    void refreshRoles(const AdminUserEntry& e);

    /** @brief Opens the list of roles that may be given to the selected member, under the "+". */
    void openPicker(QWidget* anchor);

    /**
     * @brief One id as the details show it: a heading over the id and a button that copies it.
     * @param heading The heading.
     * @param copyTip What the button's tooltip says.
     * @param value Set to the label the id goes in.
     * @param copy Called for the text to copy.
     * @param parent Parent widget.
     * @return The block.
     */
    QWidget* idBlock(const QString& heading, const QString& copyTip, QLabel** value,
                     std::function<QString()> copy, QWidget* parent);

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

    /** @brief Draws the selected member's picture again, and nothing else. */
    void refreshAvatar();

    /**
     * @brief Draws again the rows in view showing these pictures.
     * @param keys Avatar keys: the usernames the list's pictures are cached by.
     */
    void updateRowsShowing(const QSet<QString>& keys);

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
     * @param roleId The role, for role actions.
     */
    void act(const QString& action, const QString& roleId = {});
};
