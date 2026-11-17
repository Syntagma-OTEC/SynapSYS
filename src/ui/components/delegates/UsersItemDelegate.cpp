#include "UsersItemDelegate.h"
#include "src/theme/Typography.h"
#include "src/ui/components/views/UsersTreeView.h"
#include "src/ui/ChosenRow.h"
#include "src/theme/DisplayPrefs.h"
#include "MemberItemDelegate.h"
#include "PresenceAvatar.h"
#include "src/utils/AvatarCache.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/ModerationGlyphs.h"

#include <QApplication>
#include <QDateTime>
#include <QCryptographicHash>
#include <QPainter>
#include <QStyle>

namespace {
    constexpr int kGroupHeight = 28; ///< A group's heading row, its name centred in it.
    /** @brief How far an offline member fades back. */
    constexpr qreal kOfflineOpacity = 0.45;
}

void UsersItemDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    // With reduce motion on, only the row under the pointer moves.
    const synapsys::theme::DisplayPrefs::Play play(option.state & QStyle::State_MouseOver);

    // A group's heading, as "Moderators — 3": small and muted, smaller than the names under it.
    if (!index.parent().isValid()) {
        const QFont font = synapsys::theme::textFont(synapsys::theme::Text::Label, option.font);
        const QColor muted = synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted"));

        painter->save();
        painter->setFont(font);
        painter->setPen(muted.isValid() ? muted : option.palette.text().color());
        const QRect words = option.rect.adjusted(10, 0, -8, 0);
        painter->drawText(words, Qt::AlignLeft | Qt::AlignVCenter,
                          QFontMetrics(font).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, words.width()));
        painter->restore();
        return;
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    const QRect rect = option.rect;

    // Drawn through the style rather than by hand, so the stylesheet's
    // QTreeView::item rules apply here: same rounded corners, same inset and
    // the same hover colour the channel tree gets, in whichever theme is on.
    QStyleOptionViewItem background(option);
    initStyleOption(&background, index);
    background.text.clear();
    background.icon = QIcon();

    // The member whose card is open is the chosen row, the accent down the edge toward the chat.
    const QWidget* host = option.widget;
    const auto* view = qobject_cast<const UsersTreeView*>(host);
    const bool chosen = view && view->chosenUserId() != 0
                     && index.data(UsersTreeModel::UserIdRole).toULongLong() == view->chosenUserId();
    if (chosen) {
        synapsys::ui::paintChosenRow(painter, QRectF(rect).adjusted(2, 1, -2, -1), synapsys::ui::ChosenEdge::Right);
    } else {
        (host ? host->style() : QApplication::style())
            ->drawPrimitive(QStyle::PE_PanelItemViewItem, &background, painter, host);
    }

    // Someone not connected steps back, and comes forward again when pointed at.
    const auto status = static_cast<UsersTreeModel::UserStatus>(index.data(UsersTreeModel::StatusRole).toInt());
    const bool hovered = option.state & QStyle::State_MouseOver;
    MemberLook look;
    look.picture = avatarFor(index, kAvatar, option.palette);
    look.mark = UsersTreeModel::markFor(status);
    look.faded = !UsersTreeModel::isPresent(status) && !hovered && !chosen;
    look.name = index.data(UsersTreeModel::ShownNameRole).toString();
    // The highest coloured role colours the name.
    const QColor roleColour = index.data(UsersTreeModel::RoleColorRole).value<QColor>();
    look.nameColor = option.state & QStyle::State_Selected ? option.palette.highlightedText().color()
                   : roleColour.isValid() ? roleColour : option.palette.text().color();
    look.second = index.data(UsersTreeModel::CustomStatusRole).toString();
    look.timedOut = index.data(UsersTreeModel::TimedOutUntilRole).toLongLong() > QDateTime::currentMSecsSinceEpoch();
    paintMember(painter, rect, look, option.font, option.palette, host ? host->devicePixelRatioF() : qApp->devicePixelRatio());

    painter->restore();
}

void UsersItemDelegate::paintMember(QPainter* painter, const QRect& rect, const MemberLook& look, const QFont& base,
                                    const QPalette& palette, qreal dpr) {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    if (look.faded) painter->setOpacity(kOfflineOpacity);

    const QRect avatarRect(rect.left() + 10, rect.top() + (rect.height() - kAvatar) / 2, kAvatar, kAvatar);
    PresenceAvatar::paint(painter, avatarRect, look.picture, look.mark, dpr);

    // The name, and under it the member's status if they set one; a name on
    // its own sits in the middle of the row.
    const int textX = avatarRect.right() + 11;
    // right(), not width(): the row does not necessarily start at x = 0, and
    // subtracting an absolute x from a width collapses the rectangle when it does not.
    // A time-out in force: an amber clock at the right end, the text kept clear of it.
    const int clock = 14;
    const int textW = std::max(0, rect.right() - 8 - textX - (look.timedOut ? clock + 6 : 0));
    if (look.timedOut) {
        const QColor amber = synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-idle"));
        painter->drawPixmap(rect.right() - 8 - clock, rect.top() + (rect.height() - clock) / 2, synapsys::ui::clockGlyph(clock, amber, dpr));
    }

    QFont nameFont = base;
    nameFont.setWeight(QFont::Medium);
    const QFontMetrics nfm(nameFont);
    const QFont statusFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, base);
    const QFontMetrics sfm(statusFont);

    const int blockH = look.second.isEmpty() ? nfm.height() : nfm.height() + sfm.height();
    const int top = rect.top() + (rect.height() - blockH) / 2;

    painter->setFont(nameFont);
    painter->setPen(look.nameColor.isValid() ? look.nameColor : palette.text().color());
    painter->drawText(QRect(textX, top, textW, nfm.height()), Qt::AlignLeft | Qt::AlignVCenter, nfm.elidedText(look.name, Qt::ElideRight, textW));

    if (!look.second.isEmpty()) {
        QColor muted = palette.text().color();
        muted.setAlphaF(0.62);
        painter->setFont(statusFont);
        painter->setPen(muted);
        painter->drawText(QRect(textX, top + nfm.height(), textW, sfm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                          sfm.elidedText(look.second, Qt::ElideRight, textW));
    }
    painter->restore();
}

QSize UsersItemDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    if (!index.parent().isValid())
        return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(kGroupHeight));
    return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(kRowHeight));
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
        return MemberItemDelegate::avatarFor(index.data(UsersTreeModel::UsernameRole).toString(), QString(), diameter,
                                             QColor(), QColor());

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


