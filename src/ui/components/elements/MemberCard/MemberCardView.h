/**
 * @file MemberCardView.h
 * @brief The body of a member card: banner, avatar, name, roles, bio.
 * @author SashexSRB
 *
 * A plain widget, so it can float beside the members list as a popup or
 * sit inside the profile dialog as a live preview of one's own card.
 */

#pragma once

#include <QDateTime>
#include <QFrame>
#include <QPixmap>
#include <QVector>

namespace synapsys::session { class ClientSession; }

class QLabel;
class QPushButton;
class QWidget;

/**
 * @class MemberCardView
 * @brief Paints one member's card from the roster's data, or from overrides.
 */
class MemberCardView : public QFrame {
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

    /** @brief Width of a card, in logical pixels. */
    static constexpr int kWidth = 300;

    /**
     * @brief Builds the view.
     * @param session The login, for the role list and to know who is looking.
     * @param parent Parent widget.
     */
    explicit MemberCardView(synapsys::session::ClientSession* session, QWidget* parent = nullptr);

    /**
     * @brief Fills the card.
     * @param info The member.
     */
    void setInfo(const Info& info);

    /** @return What is shown. */
    const Info& info() const { return info_; }

    /**
     * @brief Shows a banner picture instead of the one named by the hash.
     * @param banner The picture; null to go back to the hash, or to none.
     */
    void setBannerOverride(const QPixmap& banner);

    /**
     * @brief Shows an avatar picture instead of the one in the info.
     * @param avatar The picture; null to go back to the info's.
     */
    void setAvatarOverride(const QPixmap& avatar);

    /**
     * @brief Changes the name shown, for a preview of a rename.
     * @param username The name.
     */
    void setUsername(const QString& username);

    /**
     * @brief Changes the bio shown, for a preview while it is typed.
     * @param bio The text.
     */
    void setBio(const QString& bio);

    /**
     * @brief Whether the message button is offered at all.
     * @param enabled false for a preview of one's own card.
     */
    void setMessageButtonEnabled(bool enabled);

    /** @brief Re-reads the banner from the store; for when a fetch lands. */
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

    /** @brief A banner shown in place of the hash's; see setBannerOverride(). */
    QPixmap bannerOverride_;

    /** @brief An avatar shown in place of the info's; see setAvatarOverride(). */
    QPixmap avatarOverride_;

    /** @brief Whether the message button may show; see setMessageButtonEnabled(). */
    bool messageButtonEnabled_ = true;

    QLabel*      name_      = nullptr;
    QWidget*     pills_     = nullptr;
    QLabel*      since_     = nullptr;
    QLabel*      bio_       = nullptr;
    QPushButton* message_   = nullptr;

    /** @brief Rebuilds the role pills for info_. */
    void rebuildPills();

    /** @brief Shows or hides the message button as the info and the flag say. */
    void updateMessageButton();

    /** @brief The colour the banner band and the name take from the roles. */
    QColor roleColour() const;
};
