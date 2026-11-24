#include "UsersItemDelegate.h"
#include "src/theme/Typography.h"
#include "UsersTreeView.h"
#include "src/ui/base/Avatars.h"
#include "src/ui/base/rows/ChosenRow.h"
#include "src/theme/DisplayPrefs.h"
#include "src/ui/base/rows/PresenceAvatar.h"
#include "src/media/AvatarCache.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/rows/ServerIcon.h"
#include "src/ui/sidebar/ModerationGlyphs.h"

#include <QApplication>
#include <QDateTime>
#include <QCryptographicHash>
#include <QPainter>
#include <QStyle>

namespace {
    constexpr int kGroupHeight = 28; ///< A group's heading row, its name centred in it.
    /** @brief How far an offline member fades back. */
    constexpr qreal kOfflineOpacity = 0.45;

    /** @brief A server's group heading: small capitals with a little air between them. */
    QFont serverHeadFont(const QFont& base) {
        QFont f = synapsys::theme::textFont(synapsys::theme::Text::Badge, base);
        f.setLetterSpacing(QFont::PercentageSpacing, 105);
        return f;
    }

    /** @brief A server's group heading row: 10 px over the words, 4 px under. */
    int serverHeadHeight(const QFont& base) {
        return 10 + QFontMetrics(synapsys::theme::textFont(synapsys::theme::Text::Badge, base)).height() + 4;
    }
}

void UsersItemDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    if (index.parent().isValid()) {
        PersonRowDelegate::paint(painter, option, index);
        return;
    }

    // As "Moderators — 3": small and muted, smaller than the names under it.
    // A server's group (a hub's members): its badge, 14 px, then "SERVER · HOST · 12".
    const QString server = index.data(UsersTreeModel::ServerNameRole).toString();
    if (!server.isEmpty()) {
        const QFont font = serverHeadFont(option.font);
        const QRect r = option.rect;
        const int words = r.height() - 14;
        const QRect badge(r.left() + 8, r.top() + 10 + (words - 14) / 2, 14, 14);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        synapsys::ui::servericon::paint(painter, QRectF(badge), { server, index.data(UsersTreeModel::ServerKeyRole).toByteArray(), {},
                                                       index.data(UsersTreeModel::ServerIconRole).toString() }, 3);
        painter->setFont(font);
        painter->setPen(synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")));
        const QRect text(badge.right() + 7, r.top() + 10, std::max(0, r.right() - badge.right() - 14), words);
        painter->drawText(text, Qt::AlignLeft | Qt::AlignVCenter,
                          QFontMetrics(font).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, text.width()));
        painter->restore();
        return;
    }

    const QFont font = synapsys::theme::textFont(synapsys::theme::Text::Label, option.font);
    const QColor muted = synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted"));

    painter->save();
    painter->setFont(font);
    painter->setPen(muted.isValid() ? muted : option.palette.text().color());
    const QRect words = option.rect.adjusted(10, 0, -8, 0);
    painter->drawText(words, Qt::AlignLeft | Qt::AlignVCenter,
                      QFontMetrics(font).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, words.width()));
    painter->restore();
}

bool UsersItemDelegate::chosenAt(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const auto* view = qobject_cast<const UsersTreeView*>(option.widget);
    return view && view->chosenUserId() != 0 && index.data(UsersTreeModel::UserIdRole).toULongLong() == view->chosenUserId();
}

void UsersItemDelegate::paintRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const QRect rect = option.rect;
    const qreal dpr = option.widget ? option.widget->devicePixelRatioF() : qApp->devicePixelRatio();

    // Someone not connected steps back, and comes forward again when pointed at. Whose presence is not known (another
    // server's member in a hub) has no mark and never fades.
    const QVariant statusData = index.data(UsersTreeModel::StatusRole);
    const auto status = static_cast<UsersTreeModel::UserStatus>(statusData.toInt());
    if (statusData.isValid() && !UsersTreeModel::isPresent(status) && !(option.state & QStyle::State_MouseOver) && !chosenAt(option, index))
        painter->setOpacity(kOfflineOpacity);
    const QRect avatarRect = pictureRect(rect);
    PresenceAvatar::paint(painter, avatarRect, avatarFor(index, kAvatar, option.palette),
                          statusData.isValid() ? UsersTreeModel::markFor(status) : PresenceAvatar::Mark::None, dpr);

    // A time-out in force: an amber clock at the right end, the text kept clear of it.
    const bool timedOut = index.data(UsersTreeModel::TimedOutUntilRole).toLongLong() > QDateTime::currentMSecsSinceEpoch();
    const int clock = 14;
    const int textX = avatarRect.right() + 11;
    const int textW = std::max(0, rect.right() - 8 - textX - (timedOut ? clock + 6 : 0));
    if (timedOut) {
        const QColor amber = synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-idle"));
        painter->drawPixmap(rect.right() - 8 - clock, rect.top() + (rect.height() - clock) / 2, synapsys::ui::clockGlyph(clock, amber, dpr));
    }

    // The name in the highest coloured role's colour; under it their own status line, else what the place says of them.
    const QColor roleColour = index.data(UsersTreeModel::RoleColorRole).value<QColor>();
    QString second = index.data(UsersTreeModel::CustomStatusRole).toString();
    if (second.isEmpty()) second = index.data(UsersTreeModel::DetailRole).toString();
    QFont nameFont = option.font;
    nameFont.setWeight(QFont::Medium);
    QColor muted = option.palette.text().color();
    muted.setAlphaF(0.62);
    paintLines(painter, rect, textX, textW, index.data(UsersTreeModel::ShownNameRole).toString(), nameFont,
               roleColour.isValid() ? roleColour : option.palette.text().color(), second, muted);
}

QSize UsersItemDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    if (!index.parent().isValid()) {
        if (!index.data(UsersTreeModel::ServerNameRole).toString().isEmpty())
            return QSize(option.rect.width(), serverHeadHeight(option.font));
        return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(kGroupHeight));
    }
    return PersonRowDelegate::sizeHint(option, index);
}

QPixmap UsersItemDelegate::avatarFor(const QModelIndex& index, int diameter,
                                     const QPalette& palette) const {
    // Keyed on the roster's content hash: cheaper than hashing the base64 per
    // paint, and tied to the picture rather than the person, so a rename strands
    // nothing. A still one drawn before is drawn again without asking the
    // model for the image at all.
    QString key = index.data(UsersTreeModel::AvatarHashRole).toString();
    if (!key.isEmpty()) {
        const auto drawn = avatarCache_.constFind(key + QLatin1Char('|') + QString::number(diameter));
        if (drawn != avatarCache_.constEnd()) return *drawn;
    }

    // Falls back to hashing locally for a row that predates the hash.
    const QString base64 = index.data(UsersTreeModel::AvatarBase64Role).toString();
    if (key.isEmpty() && !base64.isEmpty())
        key = QString::fromLatin1(
            QCryptographicHash::hash(base64.toLatin1(), QCryptographicHash::Sha1).toHex());

    // An animated one is played by AvatarCache, which hands out its frames.
    // "R0lGOD" is how every GIF starts in base64.
    const bool animated = base64.startsWith(QLatin1String("R0lGOD"));
    if (!key.isEmpty() && animated) {
        const QPixmap frame = AvatarCache::instance().get(key, base64, diameter);
        if (!frame.isNull()) return frame;
    }

    const QString cacheKey = key + QLatin1Char('|') + QString::number(diameter);
    if (!key.isEmpty() && avatarCache_.contains(cacheKey))
        return avatarCache_.value(cacheKey);

    QPixmap pix;
    if (!base64.isEmpty()) {
        // Through the one strict decoder, never straight into the codecs.
        const QImage decoded = AvatarCache::decodeUntrusted(QByteArray::fromBase64(base64.toLatin1()));
        if (!decoded.isNull()) pix = QPixmap::fromImage(decoded);
    }

    // Someone with no picture at all gets their initial, as on their card.
    if (pix.isNull() && key.isEmpty())
        return synapsys::ui::avatar::of(index.data(UsersTreeModel::UsernameRole).toString(), QString(), diameter);

    if (pix.isNull()) {
        // Not cached: a placeholder stored under the real picture's hash would keep
        // the picture from ever appearing once it arrived.
        pix = QPixmap(diameter, diameter);
        pix.fill(Qt::transparent);
        QPainter p(&pix);
        p.setRenderHint(QPainter::Antialiasing);

        QColor placeholder = palette.text().color();
        placeholder.setAlpha(45);
        p.setBrush(placeholder);
        p.setPen(Qt::NoPen);
        p.drawEllipse(0, 0, diameter, diameter);
        return pix;
    }

    pix = pix.scaled(diameter, diameter, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    // Not one that plays: kept here, its frames would never be asked for again.
    if (!animated) avatarCache_.insert(cacheKey, pix);
    return pix;
}


