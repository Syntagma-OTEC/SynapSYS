#include "MemberCard.h"

#include <QGuiApplication>
#include <QScreen>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    constexpr int kBannerHeight = 100;
}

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
}

void MemberCard::showFor(const Info& info, const QRect& anchor) {
    view_->setInfo(info);
    adjustSize();

    // To the left of the members list, level with the row; kept on screen.
    QPoint pos(anchor.left() - width() - 8, anchor.top() - kBannerHeight / 2);
    if (QScreen* screen = QGuiApplication::screenAt(anchor.center())) {
        const QRect avail = screen->availableGeometry();
        pos.setX(std::max(avail.left(), pos.x()));
        pos.setY(std::clamp(pos.y(), avail.top(), std::max(avail.top(), avail.bottom() - height())));
    }
    move(pos);
    show();
    raise();
}
