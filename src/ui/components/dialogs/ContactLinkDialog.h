/**
 * @file ContactLinkDialog.h
 * @brief Opening a contact link: "Message robin?", or why not (board OpenContactLink, Phase 17b-1).
 * @author SashexSRB
 *
 * Opens at once, while the person's keys are fetched and checked, and shows
 * the outcome in place: the keys match the link (send a request, verified
 * from the first message), they do not (a red pop-up; nothing is sent), the
 * server's key is not the link's, the person is on another server, there is
 * nobody by that name. The names come from the link and the server: shown as
 * text only.
 */

#pragma once

#include <QDialog>
#include <QString>

class QFrame;
class QLabel;
class QPushButton;
class QVBoxLayout;

/**
 * @class ContactLinkDialog
 * @brief The pop-up a contact link opens.
 */
class ContactLinkDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief What the check found, or that it is still under way. */
    enum class State {
        Checking,       ///< The keys are being fetched.
        Match,          ///< The server shows the key the link holds: "Send a message request".
        KeyMismatch,    ///< Another key than the link's: "This is not the robin in the link".
        SavedKeyDiffers,///< The link and the server agree, but another key is saved for the person: compare words.
        ServerMismatch, ///< This address answers with another server key than the link's.
        OtherServer,    ///< The link is for a server one is not on.
        NoSuchUser,     ///< Nobody by that name on this server.
        OwnLink,        ///< One's own link.
        Failed,         ///< The keys could not be fetched.
        NotLinked,      ///< The link's server part names no server this one is on or links with (17g-3b).
        NoKeys          ///< The linked server handed no keys for the name: nothing pinned, nothing sent (17g-3b).
    };

    /**
     * @param username The name in the link: untrusted, shown as text.
     * @param host The server the link names, as text.
     * @param parent Parent widget.
     */
    ContactLinkDialog(const QString& username, const QString& host, QWidget* parent = nullptr);

    /** @brief This server's name, for NotLinked ("<home> isn't linked with a server called <label>."). */
    void setHome(const QString& home) { home_ = home; }

    /** @brief Shows a state; @p avatarBase64 is the person's picture, when known. */
    void setState(State state, const QString& avatarBase64 = QString());

    /** @return The state shown. */
    State state() const { return state_; }

signals:
    /** @brief "Send a message request" was clicked: the keys matched. */
    void sendRequested();

protected:
    void showEvent(QShowEvent* event) override;

private:
    void markDanger();

    QString username_;
    QString host_;
    QString home_;
    State state_ = State::Checking;
    QLabel* titleIcon_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* name_ = nullptr;
    QLabel* where_ = nullptr;
    QFrame* person_ = nullptr;
    QLabel* avatar_ = nullptr;
    QLabel* badge_ = nullptr;
    QLabel* badgeIcon_ = nullptr;
    QLabel* text_ = nullptr;
    QFrame* notes_ = nullptr;
    QVBoxLayout* layout_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QPushButton* send_ = nullptr;
};
