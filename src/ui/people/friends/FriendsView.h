/**
 * @file FriendsView.h
 * @brief The Friends page (17h, board FriendsList): the search field and the friends, grouped, or the pending requests.
 * @author SashexSRB
 *
 * Its header (the tabs and Add friend) is the middle header's (ChannelBar::setFriends()); the selected friend's panel is
 * a side panel (FriendPanel). The rows are painted, not widgets: an account keeps up to 1,000 friends and 300 requests,
 * and the list is made again on every change of presence.
 */

#pragma once

#include "FriendsList.h"

#include <QFrame>
#include <QVector>

#include <functional>

class QLineEdit;

/**
 * @class FriendsView
 * @brief The middle page behind the Messages list's Friends row: the search field over the list, on one panel.
 */
class FriendsView : public QFrame {
    Q_OBJECT
public:
    using Friend = synapsys::ui::friends::Friend;
    using Pending = synapsys::ui::friends::Pending;
    using Look = synapsys::ui::friends::Look;

    /** @brief The header's tabs. */
    enum class Tab { Online = 0, All = 1, Pending = 2 };

    explicit FriendsView(QWidget* parent = nullptr);

    /** @brief This server's name, for the "ON <SERVER> · n" heading. */
    void setHome(const QString& home);

    /** @brief How someone looks (picture, display name); asked while painting (and sorting, without a name source). */
    void setLookSource(std::function<Look(const QString& fp, const QString& userId)> lookOf);

    /** @brief Someone's display name alone (no picture read), asked while sorting and searching. */
    void setNameSource(std::function<QString(const QString& fp, const QString& userId)> nameOf);

    /** @brief The friends and pending requests to show; the list is made again for the tab and the search. */
    void setPeople(const QVector<Friend>& friends, const QVector<Pending>& pending);

    /** @brief Shows one tab's rows. */
    void setTab(Tab tab);
    Tab tab() const { return tab_; }

    /** @return The search field. */
    QLineEdit* searchField() const { return search_; }

    /** @return The list. */
    FriendsList* list() const { return list_; }

    /** @return How many friends show online or away; how many friends; how many requests wait (the tabs' counts). */
    int onlineCount() const;
    int friendCount() const { return int(friends_.size()); }
    int pendingCount() const { return int(pending_.size()); }

    /** @brief Sets the words again after a change of language. */
    void retranslate();

protected:
    void changeEvent(QEvent* event) override;

private:
    /** @brief Lays the rows out again for the tab and what is searched. */
    void rebuild();

    QLineEdit* search_ = nullptr;
    QFrame* searchBox_ = nullptr;
    class QLabel* searchIcon_ = nullptr;
    FriendsList* list_ = nullptr;
    QVector<Friend> friends_;
    QVector<Pending> pending_;
    QString home_;
    Tab tab_ = Tab::All;
    std::function<Look(const QString&, const QString&)> lookOf_;
    std::function<QString(const QString&, const QString&)> nameOf_;
};
