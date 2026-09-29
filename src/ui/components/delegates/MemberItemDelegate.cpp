#include "MemberItemDelegate.h"

#include "src/ui/components/models/AdminUserModel.h"
#include "src/utils/AvatarCache.h"

#include <QApplication>
#include <QPainter>

using synapsys::model::Role;

namespace {
    constexpr int kRowHeight = 52;
    constexpr int kAvatar    = 32;

    QColor mix(const QColor& a, const QColor& b, float t) {
        return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t, a.greenF() * (1 - t) + b.greenF() * t,
                                a.blueF() * (1 - t) + b.blueF() * t);
    }
}

MemberItemDelegate::MemberItemDelegate(qint64 currentUserId, QObject* parent)
    : QStyledItemDelegate(parent), currentUserId_(currentUserId) {}

MemberItemDelegate::Pill MemberItemDelegate::pillFor(Role role, const QPalette& palette) {
    const QColor text = palette.text().color();
    // Administrators in the theme's accent, moderators in green, members quiet.
    QColor base = text;
    if (role == Role::Administrator) base = palette.highlight().color();
    else if (role == Role::Moderator) base = QColor(59, 165, 93);

    Pill p;
    p.fill = base;
    p.fill.setAlpha(role == Role::Member ? 26 : 56);
    p.text = role == Role::Member ? mix(text, palette.base().color(), 0.3f) : mix(text, base, 0.5f);
    return p;
}

QString MemberItemDelegate::roleName(Role role) {
    switch (role) {
        case Role::Administrator: return QCoreApplication::translate("MemberItemDelegate", "label.roleAdministrator");
        case Role::Moderator:     return QCoreApplication::translate("MemberItemDelegate", "label.roleModerator");
        default:                  return QCoreApplication::translate("MemberItemDelegate", "label.roleMember");
    }
}

QPixmap MemberItemDelegate::avatarFor(const QString& username, const QString& avatarBase64, int size,
                                      const QColor& presence, const QColor& ringColour)
{
    const qreal dpr = qApp ? qApp->devicePixelRatio() : 1.0;
    QPixmap out(QSize(size, size) * dpr);
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::transparent);

    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QPixmap picture = avatarBase64.isEmpty() ? QPixmap() : AvatarCache::instance().get(username, avatarBase64, size);
    if (!picture.isNull()) {
        p.drawPixmap(QRect(0, 0, size, size), picture);
    } else {
        // Their initial on a colour picked from their name, the same every time.
        static const QColor hues[] = { QColor(0x7f, 0x77, 0xdd), QColor(0x1d, 0x9e, 0x75), QColor(0xd8, 0x5a, 0x30),
                                       QColor(0xd4, 0x53, 0x7e), QColor(0x37, 0x8a, 0xdd), QColor(0xba, 0x75, 0x17) };
        const QColor hue = hues[qHash(username) % (sizeof(hues) / sizeof(hues[0]))];
        p.setPen(Qt::NoPen);
        p.setBrush(hue);
        p.drawEllipse(QRectF(0, 0, size, size));
        QFont f = QApplication::font();
        f.setBold(true);
        f.setPixelSize(size * 2 / 5);
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(QRect(0, 0, size, size), Qt::AlignCenter, username.left(1).toUpper());
    }

    if (presence.isValid()) {
        const qreal dot = std::max(8.0, size * 0.3);
        const QRectF r(size - dot, size - dot, dot, dot);
        p.setPen(QPen(ringColour, std::max(2.0, size / 20.0)));
        p.setBrush(presence);
        p.drawEllipse(r.adjusted(1, 1, -1, -1));
    }
    return out;
}

QSize MemberItemDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const {
    return QSize(option.rect.width(), kRowHeight);
}

void MemberItemDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const QRect row = option.rect.adjusted(4, 2, -4, -2);
    const QPalette& pal = option.palette;
    const QColor text = pal.text().color();

    if (option.state & QStyle::State_Selected) {
        QColor wash = pal.highlight().color();
        wash.setAlpha(70);
        painter->setPen(Qt::NoPen);
        painter->setBrush(wash);
        painter->drawRoundedRect(row, 8, 8);
    } else if (option.state & QStyle::State_MouseOver) {
        QColor wash = text;
        wash.setAlpha(14);
        painter->setPen(Qt::NoPen);
        painter->setBrush(wash);
        painter->drawRoundedRect(row, 8, 8);
    }

    const QString name  = index.data(Qt::DisplayRole).toString();
    const bool online   = index.data(AdminUserModel::OnlineRole).toBool();
    const bool banned   = index.data(AdminUserModel::BannedRole).toBool();
    const bool self     = index.data(AdminUserModel::UserIdRole).toLongLong() == currentUserId_;
    const Role role     = static_cast<Role>(index.data(AdminUserModel::RankRole).toInt());

    const QColor presence = banned ? QColor(0xe2, 0x4b, 0x4a) : online ? QColor(0x63, 0x99, 0x22) : QColor(0x88, 0x87, 0x80);
    const QPixmap avatar = avatarFor(name, index.data(AdminUserModel::AvatarRole).toString(), kAvatar,
                                     presence, pal.base().color());
    const int ax = row.left() + 8;
    painter->drawPixmap(QRect(ax, row.center().y() - kAvatar / 2, kAvatar, kAvatar), avatar);

    // The role pill, right-aligned; the name gets what is left.
    QFont pillFont = option.font;
    pillFont.setPointSizeF(std::max(7.0, option.font.pointSizeF() - 1.5));
    pillFont.setBold(true);
    const QFontMetrics pfm(pillFont);
    const QString pillText = roleName(role);
    const int pillW = pfm.horizontalAdvance(pillText) + 16;
    const int pillH = pfm.height() + 4;
    const QRect pill(row.right() - 10 - pillW, row.center().y() - pillH / 2, pillW, pillH);
    const Pill colours = pillFor(role, pal);
    painter->setPen(Qt::NoPen);
    painter->setBrush(colours.fill);
    painter->drawRoundedRect(pill, pillH / 2.0, pillH / 2.0);
    painter->setFont(pillFont);
    painter->setPen(colours.text);
    painter->drawText(pill, Qt::AlignCenter, pillText);

    const int tx = ax + kAvatar + 10;
    const int textW = pill.left() - 8 - tx;

    QFont nameFont = option.font;
    nameFont.setBold(true);
    nameFont.setStrikeOut(banned);
    const QFontMetrics nfm(nameFont);
    QColor nameColour = text;
    if (banned) nameColour.setAlpha(130);
    const QString shownName = nfm.elidedText(name, Qt::ElideRight, std::max(0, textW - (self ? 40 : 0)));
    painter->setFont(nameFont);
    painter->setPen(nameColour);
    const int nameY = row.top() + row.height() / 2 - 2;
    painter->drawText(tx, nameY, shownName);

    QFont small = option.font;
    small.setPointSizeF(std::max(7.0, option.font.pointSizeF() - 1.5));
    const QFontMetrics sfm(small);
    QColor muted = text;
    muted.setAlpha(140);

    if (self) {
        painter->setFont(small);
        painter->setPen(muted);
        painter->drawText(tx + nfm.horizontalAdvance(shownName) + 6, nameY, tr("label.you"));
    }

    painter->setFont(small);
    painter->setPen(muted);
    const QString status = banned ? tr("label.statusBanned") : online ? tr("label.statusOnline") : tr("label.statusOffline");
    painter->drawText(tx, nameY + sfm.height() + 2, status);

    painter->restore();
}
