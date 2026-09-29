/**
 * @file MemberCard.h
 * @brief The popover shown when a member is clicked in the members list.
 * @author SashexSRB
 *
 * A MemberCardView in a popup: a click anywhere else closes it. The view
 * itself is what the profile dialog reuses as a preview.
 */

#pragma once

#include "MemberCardView.h"

#include <QWidget>

namespace synapsys::session { class ClientSession; }

/**
 * @class MemberCard
 * @brief One member's card, floating beside the members list.
 */
class MemberCard : public QWidget {
    Q_OBJECT
public:
    /** @brief What the card shows; see MemberCardView::Info. */
    using Info = MemberCardView::Info;

    /**
     * @brief Builds the popup.
     * @param session The login, for the role list and to know who is looking.
     * @param parent Parent widget.
     */
    explicit MemberCard(synapsys::session::ClientSession* session, QWidget* parent = nullptr);

    /**
     * @brief Fills the card and shows it beside an anchor.
     * @param info The member.
     * @param anchor The rectangle it should sit beside, in global coordinates.
     */
    void showFor(const Info& info, const QRect& anchor);

    /** @brief Re-reads the banner from the store; for when a fetch lands. */
    void refreshImages() { view_->refreshImages(); }

signals:
    /**
     * @brief The user asked to message this member.
     * @param userId The member.
     * @param username Their display name.
     */
    void sendMessageRequested(const QString& userId, const QString& username);

private:
    /** @brief The card itself. */
    MemberCardView* view_;
};
