#include "MemberItemDelegate.h"
#include "src/theme/DisplayPrefs.h"

#include "src/ui/components/models/AdminUserModel.h"
#include "src/utils/AvatarCache.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/ModerationGlyphs.h"

#include <QApplication>
#include <QDateTime>
#include <QPainter>

#include <algorithm>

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

MemberItemDelegate::Pill MemberItemDelegate::pillFor(const QColor& roleColour, const QPalette& palette) {
    const QColor text = palette.text().color();
    // A coloured role in its own colour, one without in a quiet wash of the text colour.
    const bool plain = !roleColour.isValid();
    const QColor base = plain ? text : roleColour;

    Pill p;
    p.fill = base;
    p.fill.setAlpha(plain ? 26 : 56);
    p.text = plain ? mix(text, palette.base().color(), 0.3f) : mix(text, base, 0.5f);
    return p;
}

QString MemberItemDelegate::roleName(const synapsys::model::RoleDef& role) {
    if (role.isEveryone()) return QCoreApplication::translate("MemberItemDelegate", "label.roleMember");
    return role.name;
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
    return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(kRowHeight));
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
    const QColor roleColour = index.data(AdminUserModel::RoleColorRole).value<QColor>();

    const QColor presence = banned ? QColor(0xe2, 0x4b, 0x4a) : online ? QColor(0x63, 0x99, 0x22) : QColor(0x88, 0x87, 0x80);
    const QString username = index.data(AdminUserModel::UsernameRole).toString();
    const QPixmap avatar = avatarFor(username, index.data(AdminUserModel::AvatarRole).toString(), kAvatar,
                                     presence, pal.base().color());
    const int ax = row.left() + 8;
    painter->drawPixmap(QRect(ax, row.center().y() - kAvatar / 2, kAvatar, kAvatar), avatar);

    const int tx = ax + kAvatar + 10;
    const int room = row.right() - 10 - tx;

    QFont nameFont = option.font;
    nameFont.setBold(true);
    nameFont.setStrikeOut(banned);
    const QFontMetrics nfm(nameFont);

    QFont small = option.font;
    small.setPointSizeF(std::max(7.0, option.font.pointSizeF() - 1.5));
    const QFontMetrics sfm(small);
    const int youWidth = self ? sfm.horizontalAdvance(tr("label.you")) + 6 : 0;

    QFont pillFont = option.font;
    pillFont.setPointSizeF(std::max(7.0, option.font.pointSizeF() - 1.5));
    pillFont.setBold(true);
    const QFontMetrics pfm(pillFont);
    QString pillText = index.data(AdminUserModel::TopRoleNameRole).toString();
    if (pillText == QLatin1String("@everyone")) pillText = QCoreApplication::translate("MemberItemDelegate", "label.roleMember");

    // The name comes first and is cut last: the role pill, right-aligned, takes
    // what the whole name leaves, and shortens down to a letter or two before
    // the name gives up anything.
    // A pixel or two over the advance: text measured to the exact width can still be cut.
    const int gap = 8;
    const int pillFull = pfm.horizontalAdvance(pillText) + 18;
    const int pillLeast = std::min(pillFull, pfm.horizontalAdvance(pillText.left(1) + QChar(0x2026)) + 18);
    const int pillW = std::clamp(room - gap - nfm.horizontalAdvance(name) - youWidth, pillLeast, pillFull);
    const int pillH = pfm.height() + 4;
    const QRect pill(row.right() - 10 - pillW, row.center().y() - pillH / 2, pillW, pillH);
    const Pill colours = pillFor(roleColour, pal);

    painter->setPen(Qt::NoPen);
    painter->setBrush(colours.fill);
    painter->drawRoundedRect(pill, pillH / 2.0, pillH / 2.0);
    painter->setFont(pillFont);
    painter->setPen(colours.text);
    painter->drawText(pill, Qt::AlignCenter, pfm.elidedText(pillText, Qt::ElideRight, pillW - 16));

    // A time-out in force: an amber clock before the pill, and the status says so.
    const bool timedOut = !banned && index.data(AdminUserModel::TimedOutUntilRole).toLongLong() > QDateTime::currentMSecsSinceEpoch();
    const QColor amber = synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-idle"));
    const int clock = 14;
    if (timedOut)
        painter->drawPixmap(pill.left() - gap - clock, row.center().y() - clock / 2,
                            synapsys::ui::clockGlyph(clock, amber, painter->device() ? painter->device()->devicePixelRatioF() : 1.0));
    const int clockRoom = timedOut ? clock + gap : 0;

    QColor nameColour = text;
    if (banned) nameColour.setAlpha(130);
    const QString shownName = nfm.elidedText(name, Qt::ElideRight, std::max(0, pill.left() - gap - tx - youWidth - clockRoom));

    painter->setFont(nameFont);
    painter->setPen(nameColour);
    const int nameY = row.top() + row.height() / 2 - 2;
    painter->drawText(tx, nameY, shownName);

    QColor muted = text;
    muted.setAlpha(140);

    if (self) {
        painter->setFont(small);
        painter->setPen(muted);
        painter->drawText(tx + nfm.horizontalAdvance(shownName) + 6, nameY, tr("label.you"));
    }

    painter->setFont(small);
    painter->setPen(timedOut ? amber : muted);
    const QString status = banned ? tr("label.statusBanned") : timedOut ? tr("label.statusTimedOutShort")
                         : online ? tr("label.statusOnline") : tr("label.statusOffline");
    painter->drawText(tx, nameY + sfm.height() + 2, status);

    painter->restore();
}
