/**
 * @file MessagesList.cpp
 * @brief Implementation of MessagesList.h.
 * @author SashexSRB
 */

#include "MessagesList.h"

#include "src/theme/WallpaperSurface.h"
#include "src/ui/dm/DmConversationsView.h"

#include <QCoreApplication>
#include <QEvent>
#include <QLabel>
#include <QLocale>
#include <QVBoxLayout>

// --- MessagesList ------------------------------------------------------------------------------

MessagesList::MessagesList(DmConversationsView* conversations, QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("messagesList"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    // The board's nav: 8 px in, rows 2 px apart (New message is on the middle header since 17g-3b).
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 8, 8, 8);
    v->setSpacing(2);

    // Friends (17h, board PlexusDMSidebar): over Requests, the friends glyph and how many are online.
    friends_ = new RequestsRow(this);
    friends_->setObjectName(QStringLiteral("messagesFriends"));
    friends_->setGlyph(QStringLiteral("friends"));
    friends_->hide();
    v->addWidget(friends_);

    requests_ = new RequestsRow(this);
    v->addWidget(requests_);

    // DIRECT MESSAGES, 12 px over it and 4 px under, 4 px in.
    heading_ = new QLabel(this);
    heading_->setObjectName(QStringLiteral("messagesHeading"));
    heading_->setContentsMargins(4, 12, 4, 4);
    heading_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    v->addWidget(heading_);

    conversations->setParent(this);
    conversations->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    conversations->setMaximumWidth(QWIDGETSIZE_MAX);
    conversations->show();
    v->addWidget(conversations, 1);

    connect(requests_, &QAbstractButton::clicked, this, &MessagesList::requestsClicked);
    connect(friends_, &QAbstractButton::clicked, this, &MessagesList::friendsClicked);
    retranslate();
}

void MessagesList::setFriendsOnline(int count) {
    friendsOnline_ = count;
    friends_->setVisible(count >= 0);
    // One call: the number as the language writes it.
    friends_->setNote(count >= 0 ? QCoreApplication::translate("MessagesList", "label.friendsOnline").arg(QLocale().toString(count))
                                 : QString());
}

void MessagesList::setFriendsChosen(bool chosen) {
    friends_->setChosen(chosen);
}

void MessagesList::setRequestCount(int count) {
    requests_->setCount(count);
}

void MessagesList::setRequestsChosen(bool chosen) {
    requests_->setChosen(chosen);
}

void MessagesList::retranslate() {
    requests_->setText(QCoreApplication::translate("MessagesList", "label.requests"));
    requests_->setAccessibleName(requests_->text());
    friends_->setText(QCoreApplication::translate("MessagesList", "label.friends"));
    friends_->setAccessibleName(friends_->text());
    if (friendsOnline_ >= 0) setFriendsOnline(friendsOnline_);
    heading_->setText(QCoreApplication::translate("MessagesList", "label.directMessages"));
}

void MessagesList::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QFrame::changeEvent(event);
}
