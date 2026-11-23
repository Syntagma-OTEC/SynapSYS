/**
 * @file FriendPanel.h
 * @brief The selected friend's side panel (17h, board FriendsList): who they are, the private nickname, the hubs shared,
 *        status sharing for a linked server's friend, and Compare safety words, Remove friend and Block.
 * @author SashexSRB
 */

#pragma once

#include "FriendsWords.h"

#include <QFrame>
#include <QStringList>

class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;
class ToggleSwitch;
namespace synapsys::ui { class PersonPicture; }

/**
 * @class FriendPanel
 * @brief Beside the Friends page, in the members list's place; its parts scroll when the window is low.
 */
class FriendPanel : public QFrame {
    Q_OBJECT
public:
    using Friend = synapsys::ui::friends::Friend;
    using Look = synapsys::ui::friends::Look;

    explicit FriendPanel(QWidget* parent = nullptr);

    /**
     * @brief Shows @p f.
     * @param look Their picture and display name.
     * @param hubs The hubs this account shares with them, by name.
     */
    void setFriend(const Friend& f, const Look& look, const QStringList& hubs);

    /** @return The friend shown ("<fp>/<userId>"); empty for none. */
    QString key() const { return key_; }

    /** @return The words shown, in order, for the UI harness. */
    QStringList texts() const;

    /** @return The nickname field, for the UI harness. */
    QLineEdit* nicknameField() const { return nickname_; }

    /** @return The status sharing switch, for the UI harness. */
    ToggleSwitch* shareSwitch() const { return share_; }

    QSize sizeHint() const override;

signals:
    /** @brief The nickname was changed (on Enter or leaving the field): cleaned, at most 64 characters; empty clears it. */
    void nicknameChanged(const QString& fp, const QString& userId, const QString& nickname);

    /** @brief The status sharing switch was flipped. */
    void shareMyStatusChanged(const QString& fp, const QString& userId, bool share);

    void compareClicked(const QString& fp, const QString& userId);
    void removeClicked(const QString& fp, const QString& userId);
    void blockClicked(const QString& fp, const QString& userId);

protected:
    void changeEvent(QEvent* event) override;

private:
    /** @brief Sets every word again from what is shown. */
    void refresh();

    /** @brief Hands the nickname on when it changed. */
    void commitNickname();

    Friend friend_;
    Look look_;
    QStringList hubs_;
    QString key_;

    synapsys::ui::PersonPicture* picture_ = nullptr;
    QLabel* name_ = nullptr;
    QLabel* address_ = nullptr;
    QLabel* reach_ = nullptr;
    QLabel* nicknameLabel_ = nullptr;
    QLineEdit* nickname_ = nullptr;
    QFrame* hubsCard_ = nullptr;
    QLabel* hubsHead_ = nullptr;
    QVBoxLayout* hubsLines_ = nullptr;
    QFrame* statusCard_ = nullptr;
    QLabel* statusHead_ = nullptr;
    QLabel* statusLine_ = nullptr;
    QLabel* shareLabel_ = nullptr;
    ToggleSwitch* share_ = nullptr;
    QLabel* statusNote_ = nullptr;
    QPushButton* compare_ = nullptr;
    QPushButton* remove_ = nullptr;
    QPushButton* block_ = nullptr;
    QLabel* foot_ = nullptr;
};
