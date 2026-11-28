/**
 * @file RemoteProfilePanel.h
 * @brief A linked server's person's profile, beside their conversation.
 * @author SashexSRB
 */

#pragma once

#include <QFrame>

namespace synapsys::ui { class PersonPicture; }
class QLabel;
class QPushButton;

/**
 * @brief Their picture with their server's badge, name and name@alias; which server carries them and what it
 *        sees; whether safety words were compared.
 *
 * Display names and pictures from their profile. At its foot: "Copy contact link" once they are
 * verified (else a note saying to compare safety words first), and "Block name@alias" / "Unblock name@alias".
 */
class RemoteProfilePanel : public QFrame {
    Q_OBJECT
public:
    explicit RemoteProfilePanel(QWidget* parent = nullptr);

    /** @brief Whom it shows. @p pictureHash: Their picture's hash; empty for their initial. */
    void setPerson(const QString& name, const QString& address, const QString& alias, const QString& home, bool verified,
                   const QString& pictureHash = QString());

    /** @brief What they share from their profile: @p bio, @p status and the banner under @p bannerHash; empty for none. */
    void setAbout(const QString& bio, const QString& status, const QString& bannerHash);

    /** @brief The actions at its foot. */
    void setActions(bool copyOffered, bool blocked, bool cancelOffered = false);

    /** @brief Whether a call with them has a way: the server note then says who relays it. */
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

    /** @brief "Cancel request" was clicked. */
    void cancelRequestClicked();

public:
    /**
     * @brief Asks for no height of its own: the right column's pages all count towards its height, and that column is
     * held at least as tall as their hints (its policy is MinimumExpanding); the parts scroll instead.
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
    QString bio_;
    QString status_;
    QString bannerHash_;

    class BannerStrip;
    BannerStrip* banner_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QLabel* bioLabel_ = nullptr;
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
