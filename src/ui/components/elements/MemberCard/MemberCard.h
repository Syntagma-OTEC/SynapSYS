/**
 * @file MemberCard.h
 * @brief The popover shown when a member is clicked in the members list.
 * @author SashexSRB
 *
 * Banner, avatar, name in the role's colour, role pills, when they joined,
 * their bio, and a button to message them, the way Discord's member card
 * reads. It is a popup: a click anywhere else closes it.
 */

#pragma once

#include <QDateTime>
#include <QFrame>
#include <QVector>

namespace synapsys::session { class ClientSession; }

class QLabel;
class QPushButton;
class QWidget;

/**
 * @class MemberCard
 * @brief One member's profile, floating beside the members list.
 */
class MemberCard : public QFrame {
    Q_OBJECT
public:
    /**
     * @struct Info
     * @brief Everything the card shows, as the roster carried it.
     */
    struct Info {
        quint64          userId = 0;   ///< The member.
        QString          username;     ///< Their display name.
        QString          avatarBase64; ///< Their avatar, or empty.
        QString          bannerHash;   ///< The hash naming their banner, or empty.
        QString          bio;          ///< Their bio, or empty.
        QVector<quint64> roles;        ///< The roles they hold.
        QDateTime        createdAt;    ///< When they joined.
        bool             online = false; ///< Whether they are connected.
        bool             banned = false; ///< Whether they are banned.
    };

    /**
     * @brief Builds the card.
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

    /** @brief Re-reads the banner and avatar from the stores; for when a fetch lands. */
    void refreshImages();

signals:
    /**
     * @brief The user asked to message this member.
     * @param userId The member.
     * @param username Their display name.
     */
    void sendMessageRequested(const QString& userId, const QString& username);

protected:
    /** @brief Paints the banner and the avatar over it. */
    void paintEvent(QPaintEvent* event) override;

private:
    /** @brief The login. */
    synapsys::session::ClientSession* session_;

    /** @brief What is shown. */
    Info info_;

    /** @brief The banner, decoded; null for a colour band. */
    QPixmap banner_;

    QLabel*      name_      = nullptr;
    QWidget*     pills_     = nullptr;
    QLabel*      since_     = nullptr;
    QLabel*      bio_       = nullptr;
    QPushButton* message_   = nullptr;

    /** @brief Rebuilds the role pills for info_. */
    void rebuildPills();

    /** @brief The colour the banner band and the name take from the roles. */
    QColor roleColour() const;
};
