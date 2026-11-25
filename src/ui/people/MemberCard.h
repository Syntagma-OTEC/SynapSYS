/**
 * @file MemberCard.h
 * @brief The popover shown when a member is clicked.
 * @author SashexSRB
 *
 * A MemberCardView in a popup: a click anywhere else closes it. The view
 * itself is what the user settings reuse as a preview.
 */

#pragma once

#include "MemberCardView.h"

#include "src/ui/base/popups/FloatingPopup.h"

namespace synapsys::session { class ClientSession; }

/**
 * @class MemberCard
 * @brief One member's card, floating beside whatever was clicked.
 */
class MemberCard : public synapsys::ui::FloatingPopup {
    Q_OBJECT
public:
    /** @brief What the card shows; see MemberCardView::Info. */
    using Info = MemberCardView::Info;

    /** @brief Where the card opens relative to what was clicked. */
    enum class Placement {
        LeftOf,  ///< To its left, level with it: a row of the members list.
        RightOf, ///< To its right, level with it: an author's name or picture in a conversation.
        Above    ///< Above it, left edges aligned: the profile panel under the channels.
    };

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
     * @param placement Which side of the anchor.
     */
    void showFor(const Info& info, const QRect& anchor, Placement placement = Placement::LeftOf);

    /** @brief Re-reads the banner from the store; for when a fetch lands. */
    void refreshImages() { view_->refreshImages(); }

    /** @return The member shown, 0 for none. */
    quint64 userId() const { return view_->info().userId; }

    /**
     * @brief Changes the roles shown, when the member's change while the card is open.
     * @param roles The roles they hold now.
     */
    void setRoles(const QVector<quint64>& roles) { view_->setRoles(roles); }

    /** @brief See MemberCardView::setTimedOutUntil(). */
    void setTimedOutUntil(qint64 untilMs) { view_->setTimedOutUntil(untilMs); }

    /** @brief See MemberCardView::setMenuExtension(). */
    void setMenuExtension(std::function<void(QMenu&, quint64)> extend) { view_->setMenuExtension(std::move(extend)); }

signals:
    /**
     * @brief The user asked to message this member.
     * @param userId The member.
     * @param username Their display name.
     */
    void sendMessageRequested(const QString& userId, const QString& username);

    /** @brief The user asked, from their own card, to edit their profile. */
    void editProfileRequested();

    /**
     * @brief The user asked to block or unblock this member; the card closes first.
     * @param userId The member.
     * @param block Whether to block them.
     */
    void blockRequested(quint64 userId, bool block);
    void blockKeyRequested(const QString& key, bool block);

    /**
     * @brief The user chose a presence, from their own card.
     * @param presence The choice.
     */
    void presenceChosen(synapsys::model::Presence presence);

    /** @brief See MemberCardView::roleAddRequested(). */
    void roleAddRequested(quint64 userId, quint64 roleId);

    /** @brief See MemberCardView::endTimeoutRequested(). */
    void endTimeoutRequested(quint64 userId);

    /** @brief See MemberCardView::roleRemoveRequested(). */
    void roleRemoveRequested(quint64 userId, quint64 roleId);

    /** @brief The card closed, however it was. */
    void hidden();

protected:
    /** @brief Says so: what marked the row it opened from lets go of it. */
    void hideEvent(QHideEvent* event) override;

private:
    /** @brief The card itself. */
    MemberCardView* view_;
};
