#include "DmConversationsDelegate.h"
#include "src/store/FirstContactStore.h"
#include "src/model/PeerRef.h"
#include "src/ui/base/rows/PersonPicture.h"
#include "DmConversationsModel.h"
#include "src/ui/people/UsersTreeModel.h"
#include "src/ui/sidebar/UnreadBadge.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/Icons.h"

#include <QApplication>
#include <QPainter>
#include <QStyle>

namespace {
    constexpr int kTick      = 14;
    constexpr int kBell      = 13;
    constexpr int kPhone     = 16;  ///< The phone of a call with them, at the row's end.
    constexpr int kBadge     = 14;  ///< A linked server's badge on its person's picture (board PlexusDMSidebar).

    /** @brief How strong a muted conversation's row is drawn. */
    constexpr qreal kMutedOpacity = 0.5;
}

void DmConversationsDelegate::paintRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const QRect rect = option.rect;
    const bool muted = mutedTest_ && mutedTest_(index.data(DmConversationsModel::PeerUserIdRole).toString());
    const QWidget* host = option.widget;

    // Muted: everything on the row at half strength but its count.
    if (muted) painter->setOpacity(kMutedOpacity);

    const QString name = index.data(DmConversationsModel::PeerUsernameRole).toString();
    // A call with them says so instead of their status, in green, with the phone at the end (board DMCallIncoming).
    const QString call = index.data(DmConversationsModel::CallStateRole).toString();
    // A request held until verified (17b) says so in place of a status.
    const bool held = index.data(DmConversationsModel::SessionStateRole).toInt()
                      == static_cast<int>(DmConversationsModel::SessionState::Held);
    // One from a linked server (17g-2) shows its first message, opened for the preview, or says where it is from.
    const QString peer = index.data(DmConversationsModel::PeerUserIdRole).toString();
    QString remoteHeld;
    const auto& firstContact = synapsys::network::FirstContactStore::instance();
    if (held && firstContact.acceptFailed(peer)) {
        remoteHeld = QCoreApplication::translate("DmConversationsDelegate", "label.acceptFailed");
    } else if (held && synapsys::network::peer::isRemote(peer)) {
        const auto request = firstContact.heldFrom(peer);
        remoteHeld = request && request->firstTooLarge ? QCoreApplication::translate("DmConversationsDelegate", "label.firstTooLarge")
                   : request && !request->preview.isEmpty() ? request->preview.simplified()
                   : QCoreApplication::translate("DmConversationsDelegate", "label.requestFromOtherServer");
    }
    // A linked server's person (17g-2b): "Waiting for kestrel · 1" while sends to them wait, "Request sent" once a
    // request went; else the usual line.
    const bool remote = synapsys::network::peer::isRemote(peer);
    const RowLine line = remote && !held && call.isEmpty() && rowLine_ ? rowLine_(peer) : RowLine{};
    const QString custom = !remoteHeld.isEmpty() ? remoteHeld
                         : held ? QCoreApplication::translate("DmConversationsDelegate", "label.verifyToAccept")
                         : !line.text.isEmpty() ? line.text
                         : call.isEmpty() ? index.data(DmConversationsModel::PeerCustomStatusRole).toString() : call;
    const int unread = index.data(DmConversationsModel::UnreadCountRole).toInt();
    const bool verified = index.data(DmConversationsModel::VerifiedRole).toBool();
    const auto presence = static_cast<UsersTreeModel::UserStatus>(index.data(DmConversationsModel::PeerPresenceRole).toInt());

    const QRect avatarRect = pictureRect(rect);
    // No presence across servers: a linked person shows their server where the presence would be.
    synapsys::ui::PersonFace face = remote ? synapsys::ui::personpicture::linked(name, serverOf_ ? serverOf_(peer) : QString(), pictureOf_ ? pictureOf_(peer) : QString())
                                           : synapsys::ui::PersonFace{ name, index.data(DmConversationsModel::PeerAvatarRole).toString(), {}, {} };
    if (!remote) face.presence = UsersTreeModel::markFor(presence);
    synapsys::ui::personpicture::paint(painter, avatarRect, face, kBadge, synapsys::theme::ThemeColors::instance().color(QStringLiteral("bg-panel")));

    QFont nameFont = option.font;
    nameFont.setWeight(unread > 0 ? QFont::Bold : QFont::Medium);
    const QFontMetrics nfm(nameFont);

    // Room for the count at the end of the row, and for the tick after the name.
    const QString badge = unread > 99 ? QStringLiteral("99+") : QString::number(unread);
    const int badgeW = (unread > 0 ? QFontMetrics(option.font).horizontalAdvance(badge) + 26 : 0) + (muted ? kBell + 6 : 0);
    const int textX = avatarRect.right() + 11;
    const int phoneW = call.isEmpty() ? 0 : kPhone + 8;
    const int textW = std::max(0, rect.right() - 8 - badgeW - phoneW - textX);
    const int nameW = std::max(0, textW - (verified ? kTick + 4 : 0));

    // The open conversation's name bright, as the open channel's is.
    const QColor text = option.state & QStyle::State_Selected ? synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-bright"))
                                                              : option.palette.text().color();
    QColor second = text;
    second.setAlphaF(0.62);
    if (!call.isEmpty()) second = synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-online"));
    else if (line.warning) second = synapsys::theme::ThemeColors::instance().color(QStringLiteral("warning-icon"));
    const int top = paintLines(painter, rect, textX, nameW, name, nameFont, text, custom, second, textW);
    const QString shown = nfm.elidedText(name, Qt::ElideRight, nameW);

    if (verified) {
        const QIcon tick = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
        const QRect tickRect(textX + nfm.horizontalAdvance(shown) + 4, top + (nfm.height() - kTick) / 2, kTick, kTick);
        tick.paint(painter, tickRect);
    }

    if (!call.isEmpty()) {
        const QColor green = synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-online"));
        const qreal ratio = host ? host->devicePixelRatioF() : qApp->devicePixelRatio();
        painter->drawPixmap(QPoint(rect.right() - 8 - badgeW - kPhone, rect.top() + (rect.height() - kPhone) / 2),
                            synapsys::ui::iconPixmap(u"phone", kPhone, green, ratio));
    }

    // The crossed bell before the count.
    if (muted) {
        QColor ink = text;
        ink.setAlpha(150);
        const int right = rect.right() - 8 - UnreadBadge::width(rect, unread, option.font);
        painter->drawPixmap(right - kBell, rect.center().y() - kBell / 2,
                            synapsys::ui::iconPixmap(u"mute", kBell, ink, host ? host->devicePixelRatioF() : qApp->devicePixelRatio()));
    }

    // The count at full strength, a muted row's too.
    painter->setOpacity(1.0);
    UnreadBadge::paint(painter, rect, unread, option.font);
}
