/**
 * @file MemberCardView.h
 * @brief The body of a member card: banner, avatar, status, name, bio, roles.
 * @author SashexSRB
 */

#pragma once

#include <QDateTime>
#include <QFrame>
#include <QPixmap>
#include <QVector>

#include <functional>
#include <optional>

#include "src/model/Presence.h"
#include "src/ui/base/rows/PresenceAvatar.h"

namespace synapsys::session { class ClientSession; }

class QLabel;
class QHBoxLayout;
class QMenu;
class QPushButton;
class QToolButton;
class QWidget;
class RolePicker;

/** @brief Paints one member's card from the roster's data, or from overrides. */
class PictureMovie;

class MemberCardView : public QFrame {
    Q_OBJECT
public:
    /** @brief More for the card's context menu, after what the card offers itself. */
    void setMenuExtension(std::function<void(QMenu&, quint64)> extend) { extendMenu_ = std::move(extend); }

    /** @brief Everything the card shows, as the roster carried it. */
    /** @brief Someone this server's roster does not hold: a Plexus Hub member of another server, or one of this server's who left it. */
    struct Remote {
        QString blockKey;      ///< BlockedUsers key: a user id here, "r<tag>-<id>" for another server's person.
        QString fp;            ///< Their server's fingerprint; empty for this server.
        QString userId;        ///< Their account's id there.
        QString username;      ///< Their username there.
        QString alias;         ///< Their server's alias here; empty for this server.
        bool message = false;  ///< Whether Message shows (their server is linked here).
        QString peer;          ///< Their conversation key while Message shows.
    };

    struct Info {
        quint64          userId = 0;   ///< The member.
        QString          username;     ///< Their username.
        QString          displayName;  ///< The name they chose to be shown by; empty for none.
        QString          avatarBase64; ///< Their avatar, or empty.
        QString          bannerHash;   ///< The hash naming their banner, or empty.
        QString          bio;          ///< Their bio, or empty.
        QString          customStatus; ///< Their custom status, or empty.
        QVector<quint64> roles;        ///< The roles they hold.
        QDateTime        createdAt;    ///< When they joined.
        PresenceAvatar::Mark mark = PresenceAvatar::Mark::None; ///< Their presence, as the corner of their picture shows it.
        bool             banned = false; ///< Whether they are banned.
        qint64           timedOutUntil = 0; ///< Until when they are timed out, in ms since the epoch; 0 when they are not.
        std::optional<Remote> remote;  ///< Someone the roster does not hold; userId is then only the card's own number.
    };

    /** @brief Width of a card, in logical pixels. */
    static constexpr int kWidth = 300;

    /** @brief Height of the banner across the top, in logical pixels. */
    static constexpr int kBannerHeight = 100;

    /** @brief Builds the view. */
    explicit MemberCardView(synapsys::session::ClientSession* session, QWidget* parent = nullptr);

    /** @brief Fills the card. */
    void setInfo(const Info& info);

    /** @return What is shown. */
    const Info& info() const { return info_; }

    /** @brief Shows a banner picture instead of the one named by the hash. */
    void setBannerOverride(const QPixmap& banner, const QByteArray& gif = {});

    /** @brief Shows an avatar picture instead of the one in the info. */
    void setAvatarOverride(const QPixmap& avatar, const QByteArray& gif = {});

    /** @brief Changes the roles shown, when the member's change while the card is open. */
    void setRoles(const QVector<quint64>& roles);

    /** @brief Changes the time-out shown, while the card is open: given, changed or ended. */
    void setTimedOutUntil(qint64 untilMs);

    /** @brief Changes the username shown, for a preview of a rename. */
    void setUsername(const QString& username);

    /** @brief Changes the display name shown, for a preview while it is typed. */
    void setDisplayName(const QString& displayName);

    /** @brief Changes the bio shown, for a preview while it is typed. */
    void setBio(const QString& bio);

    /** @brief Changes the custom status shown, for a preview while it is typed. @p status: The text; empty for no bubble. */
    void setCustomStatus(const QString& status);

    /** @brief Whether the card offers its buttons at all. */
    void setActionsEnabled(bool enabled);

    /** @brief Re-reads the banner from the store; for when a fetch lands. */
    void refreshImages();

signals:
    /** @brief The user asked to message this member. */
    void sendMessageRequested(const QString& userId, const QString& username);

    /** @brief The user asked, from their own card, to edit their profile. */
    void editProfileRequested();

    /** @brief The user chose a presence, from their own card. */
    void presenceChosen(synapsys::model::Presence presence);

    /** @brief The user asked to give the member a role. */
    void roleAddRequested(quint64 userId, quint64 roleId);

    /** @brief The user asked to take a role from the member. */
    void roleRemoveRequested(quint64 userId, quint64 roleId);

    /** @brief The user asked to end the member's time-out early. */
    void endTimeoutRequested(quint64 userId);

    /** @brief Block or Unblock was clicked. */
    void blockRequested(quint64 userId, bool block);
    void blockKeyRequested(const QString& key, bool block);

protected:
    /** @brief Paints the banner, the avatar over it and the status bubble. */
    void paintEvent(QPaintEvent* event) override;

    /** @brief With reduce motion on, the card's moving pictures play only while the pointer is over it. */
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

    /** @brief Plays the card's animations while it is on screen, and only then. */
    void showEvent(QShowEvent* event) override;

    /** @brief On one's own card, the presence dot is a button: its menu on a click, its cursor and its tip. */
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    bool event(QEvent* event) override;

    /** @brief Pauses them, and folds the roles for the next time. */
    void hideEvent(QHideEvent* event) override;

private:
    /** @return Whether the card's pictures move now: always, or with reduce motion on, under the pointer. */
    bool moving() const;


    /** @return The key their block goes by: Remote::blockKey, else the user id. */
    QString blockKey() const;

    /** @brief A moderator's menu: copy the member's id. */
    void contextMenuEvent(QContextMenuEvent* event) override;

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

    /** @brief The animations given with the overrides, kept to play again after a refresh. */
    QByteArray bannerOverrideGif_;

    /** @brief The banner and the override avatar playing, while the card shows; null when still. */
    PictureMovie* bannerMovie_ = nullptr;
    PictureMovie* avatarMovie_ = nullptr;

    /** @brief Replaces a movie with one of @p gif, if it plays; null otherwise. */
    void replaceMovie(PictureMovie*& movie, const QByteArray& gif);

    /** @brief Whether the buttons may show; see setActionsEnabled(). */
    bool actionsEnabled_ = true;

    /** @brief Where the status bubble is drawn; empty for none. */
    QRect bubble_;

    QLabel*      status_    = nullptr;
    QLabel*      name_      = nullptr;

    /** @brief The username, under a display name; hidden without one. */
    QLabel*      handle_    = nullptr;

    /** @brief Shows the display name, or the username in its place, and the username under a display name. */
    void showNames();
    QWidget*     pills_     = nullptr;
    QLabel*      since_     = nullptr;
    QLabel*      bio_       = nullptr;
    QPushButton* message_   = nullptr;

    /** @brief Beside Message: blocks the member, or unblocks one blocked. */
    QPushButton* block_     = nullptr;

    /** @brief A private note about the member, sealed on this device; see network::MemberNotes. */
    QLabel*         noteHeading_ = nullptr;
    class QPlainTextEdit* note_  = nullptr;
    class QTimer*   noteSave_    = nullptr; ///< Saves a moment after the last keystroke.
    quint64         noteFor_     = 0;       ///< Whose note the field holds, so a card refilled saves to the right one.

    /** @brief Writes the note being typed, if one is waiting. */
    void saveNote();

    /** @brief Says Block or Unblock, as the member stands now. */
    void refreshBlock();
    QFrame* timeout_ = nullptr;         ///< "Timed out · 47 min left", while they are.
    QLabel* timeoutIcon_ = nullptr;
    QLabel* timeoutText_ = nullptr;
    QPushButton* endTimeout_ = nullptr; ///< For whoever may end it.
    class QTimer* timeoutTick_ = nullptr; ///< Keeps the minutes left current while shown.

    /** @brief Shows or hides the time-out badge, and its button, for what is known now. */
    void refreshTimeout();
    QPushButton* edit_      = nullptr;

    /** @return Where the presence dot is drawn, with its ring; and whether a click on it chooses a presence: one's own card. */
    QRectF presenceDot() const;
    bool presenceClickable() const;

    /** @brief The rows of the name and of the username, so the copy button can follow the username. */
    QHBoxLayout* nameRow_   = nullptr;
    QHBoxLayout* handleRow_ = nullptr;

    /** @brief For moderators, after the username: copies the member's id. */
    QToolButton* copyId_    = nullptr;

    /** @return Whether the member's id is offered: to moderators, on any card that shows a member. */
    /** @brief See setMenuExtension(). */
    std::function<void(QMenu&, quint64)> extendMenu_;

    bool mayCopyId() const;

    /** @brief Brings one's own card's mark and presence button up to date with the session. */
    void refreshOwnPresence();

    /** @brief Whether every group of roles shows, or only the first. */
    bool expanded_ = false;

    /** @brief The list the "+" opens; made the first time. */
    RolePicker* picker_ = nullptr;

    /** @brief Rebuilds the role chips for info_, grouped under their dividers. */
    void rebuildPills();

    /** @brief Opens the list of roles that may be given, under the "+". */
    void openPicker(QWidget* anchor);

    /** @brief Sizes the card, and the popup it sits in, to what it shows now, smaller as well as larger. */
    void fitToContents();

    /** @brief Shows the button the info and the flag call for, if any. */
    void updateButtons();

    /** @brief Sizes and places the status bubble, and starts the text below whatever is lower. */
    void layoutStatus();

    /** @brief The colour the banner band takes from the roles. */
    QColor roleColour() const;
};
