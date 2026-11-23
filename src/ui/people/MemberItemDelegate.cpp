#include "MemberItemDelegate.h"
#include "src/theme/Typography.h"
#include "RolePill.h"
#include "src/theme/DisplayPrefs.h"

#include "src/ui/base/rows/PersonPicture.h"
#include "src/ui/pages/settings/server/AdminUserModel.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/sidebar/ModerationGlyphs.h"

#include <QApplication>
#include <QDateTime>
#include <QPainter>

#include <algorithm>

namespace {
    constexpr int kRowHeight = 52;
    constexpr int kAvatar    = 32;
}

MemberItemDelegate::MemberItemDelegate(qint64 currentUserId, QObject* parent)
    : QStyledItemDelegate(parent), currentUserId_(currentUserId) {}

QString MemberItemDelegate::roleName(const synapsys::model::RoleDef& role) {
    if (role.isEveryone()) return QCoreApplication::translate("MemberItemDelegate", "label.roleMember");
    return role.name;
}

PresenceAvatar::Mark MemberItemDelegate::markOf(bool banned, bool online) {
    return banned ? PresenceAvatar::Mark::Banned : online ? PresenceAvatar::Mark::Online : PresenceAvatar::Mark::Invisible;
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

    const QString username = index.data(AdminUserModel::UsernameRole).toString();
    const int ax = row.left() + 8;
    synapsys::ui::personpicture::paint(painter, QRect(ax, row.center().y() - kAvatar / 2, kAvatar, kAvatar),
                                       { username, index.data(AdminUserModel::AvatarRole).toString(), {}, {}, markOf(banned, online) }, 0, QColor());

    const int tx = ax + kAvatar + 10;
    const int room = row.right() - 10 - tx;

    QFont nameFont = option.font;
    nameFont.setBold(true);
    nameFont.setStrikeOut(banned);
    const QFontMetrics nfm(nameFont);

    QFont small = option.font;
    small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
    const QFontMetrics sfm(small);
    const int youWidth = self ? sfm.horizontalAdvance(tr("label.you")) + 6 : 0;

    // The role as a member card shows it: a dot of its colour and its name on a quiet chip.
    QFont pillFont = option.font;
    pillFont.setBold(false);
    pillFont = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, pillFont);
    pillFont.setWeight(QFont::Medium);
    QString pillText = index.data(AdminUserModel::TopRoleNameRole).toString();
    if (pillText == QLatin1String("@everyone")) pillText = QCoreApplication::translate("MemberItemDelegate", "label.roleMember");

    // The name comes first and is cut last: the role pill, right-aligned, takes
    // what the whole name leaves, and shortens down to a letter or two before
    // the name gives up anything.
    // A pixel or two over the advance: text measured to the exact width can still be cut.
    const int gap = 8;
    const QSize chip = RolePill::chipSize(pillText, pillFont);
    const int pillFull = chip.width();
    const int pillLeast = std::min(pillFull, RolePill::chipSize(pillText.left(1) + QChar(0x2026), pillFont).width());
    const int pillW = std::clamp(room - gap - nfm.horizontalAdvance(name) - youWidth, pillLeast, pillFull);
    const int pillH = chip.height();
    const QRect pill(row.right() - 10 - pillW, row.center().y() - pillH / 2, pillW, pillH);
    RolePill::paintChip(painter, pill, pillText, roleColour, pillFont, text);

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
