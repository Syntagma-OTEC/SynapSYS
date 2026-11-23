#include "MemberCard.h"
#include "src/ui/shell/PopupArea.h"

#include <QGuiApplication>
#include <QScreen>
#include <QVBoxLayout>

#include <algorithm>

MemberCard::MemberCard(synapsys::session::ClientSession* session, QWidget* parent)
    : QWidget(parent), view_(new MemberCardView(session, this))
{
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(view_);

    connect(view_, &MemberCardView::sendMessageRequested, this, [this](const QString& userId, const QString& username) {
        emit sendMessageRequested(userId, username);
        hide();
    });
    connect(view_, &MemberCardView::presenceChosen, this, &MemberCard::presenceChosen);

    // Closed before a block is confirmed: the question goes over the window, not over a popup.
    connect(view_, &MemberCardView::blockRequested, this, [this](quint64 userId, bool block) {
        hide();
        emit blockRequested(userId, block);
    });
    connect(view_, &MemberCardView::blockKeyRequested, this, [this](const QString& key, bool block) {
        hide();
        emit blockKeyRequested(key, block);
    });
    connect(view_, &MemberCardView::roleAddRequested, this, &MemberCard::roleAddRequested);
    connect(view_, &MemberCardView::endTimeoutRequested, this, &MemberCard::endTimeoutRequested);
    connect(view_, &MemberCardView::roleRemoveRequested, this, &MemberCard::roleRemoveRequested);
    connect(view_, &MemberCardView::editProfileRequested, this, [this] {
        emit editProfileRequested();
        hide();
    });
}

void MemberCard::showFor(const Info& info, const QRect& anchor, Placement placement) {
    view_->setInfo(info);
    adjustSize();

    // To the left of a members row, level with it; to the right of a name in
    // a conversation; or above the profile panel. Kept on screen each way.
    QPoint pos;
    switch (placement) {
        case Placement::LeftOf:  pos = QPoint(anchor.left() - width() - 8, anchor.top() - MemberCardView::kBannerHeight / 2); break;
        case Placement::RightOf: pos = QPoint(anchor.right() + 8, anchor.top() - MemberCardView::kBannerHeight / 2); break;
        case Placement::Above:   pos = QPoint(anchor.left(), anchor.top() - height() - 8); break;
    }

    {
        // Inside the window it opens over, and no larger than it.
        const QRect avail = synapsys::ui::popupArea(this, anchor.center());
        synapsys::ui::fitInto(this, avail);
        pos.setX(std::clamp(pos.x(), avail.left(), std::max(avail.left(), avail.right() - width())));
        pos.setY(std::clamp(pos.y(), avail.top(), std::max(avail.top(), avail.bottom() - height())));
    }

    move(pos);
    show();
    raise();
}

void MemberCard::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    emit hidden();
}
