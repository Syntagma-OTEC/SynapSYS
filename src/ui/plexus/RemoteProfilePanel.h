/**
 * @file RemoteProfilePanel.h
 * @brief A linked server's person's profile, beside their conversation (17g-2b, board PlexusDM's right panel).
 * @author SashexSRB
 */

#pragma once

#include <QFrame>

namespace synapsys::ui { class PersonPicture; }
class QLabel;
class QPushButton;

/**
 * @class RemoteProfilePanel
 * @brief Their picture with their server's badge, name and name@alias; which server carries them and what it
 *        sees; whether safety words were compared.
 *
 * Display names and pictures from their profile (17g-3a). At its foot (17g-3b): "Copy contact link" once they are
 * verified (else a note saying to compare safety words first), and "Block name@alias" / "Unblock name@alias".
 */
class RemoteProfilePanel : public QFrame {
    Q_OBJECT
public:
    explicit RemoteProfilePanel(QWidget* parent = nullptr);

    /**
     * @brief Whom it shows.
     * @param name Their display name, else their username ("#<userId>" while not known).
     * @param address name@alias.
     * @param alias Their server's alias here.
     * @param home This server, as its saved entry names it.
     * @param verified Whether safety words were compared.
     * @param pictureHash Their picture's hash (17g-3); empty for their initial.
     */
    void setPerson(const QString& name, const QString& address, const QString& alias, const QString& home, bool verified,
                   const QString& pictureHash = QString());

    /**
     * @brief The actions at its foot (17g-3b).
     * @param copyOffered Whether "Copy contact link" shows (plexusui::copyLinkOffered()); else the note in its place.
     * @param blocked Whether this account blocked them: "Unblock name@alias" then, else "Block name@alias".
     * @param cancelOffered Whether a request this account sent them is still out: "Cancel request" (17g-3b).
     */
    void setActions(bool copyOffered, bool blocked, bool cancelOffered = false);

    /**
     * @brief Whether a call with them has a way (17g-4b: one server hosts, the other relays, as the call button has it):
     *        the server note then says who relays it.
     */
    void setCallsRelayed(bool relayed);

    /** @brief "Copied" on the button for a moment. */
    void showCopied();

    /** @return Its words, top to bottom, for the UI harness. */
    QStringList texts() const;

    /** @return "Copy contact link", for the UI harness. */
    QPushButton* copyButton() const { return copy_; }

    /** @return "Block name@alias" / "Unblock name@alias", for the UI harness. */
    QPushButton* blockButton() const { return block_; }

    /** @return "Cancel request", for the UI harness. */
    QPushButton* cancelButton() const { return cancel_; }

signals:
    /** @brief "Copy contact link" was clicked. */
    void copyLinkClicked();

    /** @brief "Block …" (@p block true) or "Unblock …" (false) was clicked. */
    void blockClicked(bool block);

    /** @brief "Cancel request" was clicked (17g-3b). */
    void cancelRequestClicked();

public:
    /**
     * @brief Asks for no height of its own: the right column's pages all count towards its height, and that column is
     *        held at least as tall as their hints (its policy is MinimumExpanding); the parts scroll instead (17g-3b).
     */
    QSize sizeHint() const override;

protected:
    void changeEvent(QEvent* event) override;

private:
    /** @brief Sets every word from what setPerson() was given. */
    void refresh();

    QString name_;
    QString address_;
    QString alias_;
    QString home_;
    bool verified_ = false;
    QString pictureHash_;

    synapsys::ui::PersonPicture* picture_ = nullptr;
    QLabel* nameLabel_ = nullptr;
    QLabel* addressLabel_ = nullptr;
    QLabel* serverHead_ = nullptr;
    QLabel* serverLine_ = nullptr;
    QLabel* serverNote_ = nullptr;
    QLabel* wordsHead_ = nullptr;
    QLabel* wordsState_ = nullptr;
    QLabel* foot_ = nullptr;
    bool copyOffered_ = false;
    bool blocked_ = false;
    bool copied_ = false;
    bool cancelOffered_ = false;
    bool callsRelayed_ = false;
    QPushButton* cancel_ = nullptr;
    QLabel* copyNote_ = nullptr;
    QPushButton* copy_ = nullptr;
    QPushButton* block_ = nullptr;
};
