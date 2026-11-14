/**
 * @file RemoteProfilePanel.h
 * @brief A linked server's person's profile, beside their conversation (17g-2b, board PlexusDM's right panel).
 * @author SashexSRB
 */

#pragma once

#include <QFrame>

class PersonPicture;
class QLabel;

/**
 * @class RemoteProfilePanel
 * @brief Their picture with their server's badge, name and name@alias; which server carries them and what it
 *        sees; whether safety words were compared.
 *
 * Copy contact link and Block come with 17g-3b; display names and pictures from their profile (17g-3a).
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

    /** @return Its words, top to bottom, for the UI harness. */
    QStringList texts() const;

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

    PersonPicture* picture_ = nullptr;
    QLabel* nameLabel_ = nullptr;
    QLabel* addressLabel_ = nullptr;
    QLabel* serverHead_ = nullptr;
    QLabel* serverLine_ = nullptr;
    QLabel* serverNote_ = nullptr;
    QLabel* wordsHead_ = nullptr;
    QLabel* wordsState_ = nullptr;
    QLabel* foot_ = nullptr;
};
