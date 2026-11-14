#include "DmConversationsDelegate.h"
#include "src/network/FirstContactStore.h"
#include "src/network/PeerRef.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"
#include "MemberItemDelegate.h"
#include "PresenceAvatar.h"
#include "src/ui/components/models/DmConversationsModel.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/components/views/UnreadBadge.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/Icons.h"
#include "src/ui/components/elements/Plexus/PlexusBadge.h"

#include <QApplication>
#include <QPainter>
#include <QStyle>

namespace {
    constexpr int kRowHeight = 44;
    constexpr int kAvatar    = 32;
    constexpr int kTick      = 14;
    constexpr int kBell      = 13;
    constexpr int kPhone     = 16;  ///< The phone of a call with them, at the row's end.
    constexpr int kBadge     = 14;  ///< A linked server's badge on its person's picture (board PlexusDMSidebar).

    /** @brief How strong a muted conversation's row is drawn. */
    constexpr qreal kMutedOpacity = 0.5;
}

QSize DmConversationsDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const {
    return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(kRowHeight));
}

void DmConversationsDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    // With reduce motion on, only the row under the pointer moves.
    const synapsys::theme::DisplayPrefs::Play play(option.state & QStyle::State_MouseOver);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    const QRect rect = option.rect;
    const bool muted = mutedTest_ && mutedTest_(index.data(DmConversationsModel::PeerUserIdRole).toString());

    // The row's background through the style, so hover and selection look
    // like every other list in the sidebar.
    QStyleOptionViewItem background(option);
    initStyleOption(&background, index);
    background.text.clear();
    background.icon = QIcon();
    const QWidget* host = option.widget;
    (host ? host->style() : QApplication::style())
        ->drawPrimitive(QStyle::PE_PanelItemViewItem, &background, painter, host);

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

    const QRect avatarRect(rect.left() + 10, rect.top() + (rect.height() - kAvatar) / 2, kAvatar, kAvatar);
    if (remote) {
        // No presence across servers (17h): their server's badge where the presence would be, ringed in the panel's color.
        const QString server = serverOf_ ? serverOf_(peer) : QString();
        synapsys::ui::plexus::paintPersonWithBadge(painter, avatarRect, name, server, kBadge,
                                                   synapsys::theme::ThemeColors::instance().color(QStringLiteral("bg-panel")),
                                                   pictureOf_ ? pictureOf_(peer) : QString());
    } else {
        PresenceAvatar::paint(painter, avatarRect,
                              MemberItemDelegate::avatarFor(name, index.data(DmConversationsModel::PeerAvatarRole).toString(),
                                                            kAvatar, QColor(), QColor()),
                              UsersTreeModel::markFor(presence), host ? host->devicePixelRatioF() : qApp->devicePixelRatio());
    }

    QFont nameFont = option.font;
    nameFont.setWeight(unread > 0 ? QFont::Bold : QFont::Medium);
    const QFontMetrics nfm(nameFont);
    QFont statusFont = option.font;
    statusFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, statusFont);
    const QFontMetrics sfm(statusFont);

    // Room for the count at the end of the row, and for the tick after the name.
    const QString badge = unread > 99 ? QStringLiteral("99+") : QString::number(unread);
    const int badgeW = (unread > 0 ? QFontMetrics(option.font).horizontalAdvance(badge) + 26 : 0) + (muted ? kBell + 6 : 0);
    const int textX = avatarRect.right() + 11;
    const int phoneW = call.isEmpty() ? 0 : kPhone + 8;
    const int textW = std::max(0, rect.right() - 8 - badgeW - phoneW - textX);
    const int nameW = std::max(0, textW - (verified ? kTick + 4 : 0));

    const int blockH = custom.isEmpty() ? nfm.height() : nfm.height() + sfm.height();
    const int top = rect.top() + (rect.height() - blockH) / 2;

    const bool selected = option.state & QStyle::State_Selected;
    const QColor text = selected ? option.palette.highlightedText().color() : option.palette.text().color();
    const QString shown = nfm.elidedText(name, Qt::ElideRight, nameW);
    painter->setFont(nameFont);
    painter->setPen(text);
    painter->drawText(QRect(textX, top, nameW, nfm.height()), Qt::AlignLeft | Qt::AlignVCenter, shown);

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

    if (!custom.isEmpty()) {
        QColor muted = text;
        muted.setAlphaF(0.62);
        if (!call.isEmpty()) muted = synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-online"));
        else if (line.warning) muted = synapsys::theme::ThemeColors::instance().color(QStringLiteral("warning-icon"));
        painter->setFont(statusFont);
        painter->setPen(muted);
        painter->drawText(QRect(textX, top + nfm.height(), textW, sfm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                          sfm.elidedText(custom, Qt::ElideRight, textW));
    }

    // The crossed bell before the count.
    if (muted) {
        QColor ink = text;
        ink.setAlpha(150);
        const int right = rect.right() - 8 - UnreadBadge::width(rect, unread, option.font);
        painter->drawPixmap(right - kBell, rect.center().y() - kBell / 2,
                            synapsys::ui::iconPixmap(u"mute", kBell, ink, host ? host->devicePixelRatioF() : qApp->devicePixelRatio()));
    }

    painter->restore();
    UnreadBadge::paint(painter, rect, unread, option.font);
}
