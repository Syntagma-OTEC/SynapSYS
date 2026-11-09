/**
 * @file PrivateAccessBox.h
 * @brief The private switch, and who may still see a private channel or category.
 * @author SashexSRB
 *
 * One box for the Permissions tab of Channels settings and for the Create
 * channel pop-up. It only shows and asks: whoever holds it decides what a
 * flip, an add or a removal changes, and shows the box again.
 */

#pragma once

#include "SubjectPicker.h"
#include "src/model/Role.h"

#include <QColor>
#include <QFrame>
#include <QString>
#include <QVector>

class AdminUserModel;

namespace synapsys::session { class ClientSession; }

/**
 * @class PrivateAccessBox
 * @brief The switch with what it means and, when on, the roles and members allowed to see it.
 */
class PrivateAccessBox : public QFrame {
    Q_OBJECT
public:
    /** @brief A role or member allowed to see it. */
    struct Entry {
        synapsys::model::Overwrite who; ///< The role or member; allow and deny unused.
        QString name;                   ///< As shown.
        QColor colour;                  ///< Its dot; invalid for the muted one.
        bool removable = false;         ///< Its X may be used.
    };

    /** @brief What the box shows. */
    struct Look {
        bool category = false;   ///< About a category; a channel otherwise.
        bool isPrivate = false;  ///< The switch is on.
        bool canToggle = false;  ///< The switch may be flipped.
        bool canAdd = false;     ///< "Add members or roles" may be used.
        QString note;            ///< Shown under the switch's words instead of what they say; empty for none.
        QVector<Entry> access;   ///< Who may see it, @everyone aside.
    };

    explicit PrivateAccessBox(const Look& look, QWidget* parent = nullptr);

signals:
    /**
     * @brief The switch was flipped.
     * @param on true to make it private.
     * @param anchor The switch, in global coordinates, to open the picker under.
     */
    void toggled(bool on, const QRect& anchor);

    /** @brief "Add members or roles" was clicked; @p anchor is the button, in global coordinates. */
    void addRequested(const QRect& anchor);

    /** @brief Someone should no longer be allowed to see it. */
    void removed(const synapsys::model::Overwrite& who);
};

namespace synapsys::ui {

    /**
     * @brief The entries that make a channel private with only @p access let in, administrators aside.
     *
     * Each starts from what @p set already says about its role or member, so
     * nothing else it says is lost: @everyone loses View Channel, everyone in
     * @p access gains it.
     *
     * @param set What applies to the channel now, as its category's when it follows it.
     * @param access Who may still see it.
     * @return The entries to set, those that give first and @everyone's last.
     */
    QVector<synapsys::model::Overwrite> privateEntries(const QVector<synapsys::model::Overwrite>& set,
                                                       const QVector<synapsys::model::Overwrite>& access);

    /**
     * @brief The roles and members this account may let into a channel, those in @p present left out.
     *
     * Roles below the account's own, no divider and never the owner's; members
     * it outranks, never itself, nobody banned, by name.
     */
    void accessCandidates(const synapsys::session::ClientSession& session, const AdminUserModel* members,
                          const QVector<synapsys::model::Overwrite>& present,
                          QVector<SubjectPicker::Candidate>& roles, QVector<SubjectPicker::Candidate>& people);
}
