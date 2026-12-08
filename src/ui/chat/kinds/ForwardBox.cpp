#include "src/ui/chat/kinds/ForwardBox.h"

#include "src/prefs/DateTimeFormat.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/Avatars.h"
#include "src/ui/base/Icons.h"
#include "src/ui/chat/UiMessageModel.h"

#include <QPainter>

namespace {
    constexpr int kPadY    = 8;   // over and under what the box holds
    constexpr int kGap     = 6;   // between its line saying where from and the copy, and the copy and its link
    constexpr int kIcon    = 13;  // the arrow on its first line
    constexpr int kBadge   = 16;  // a saved note's box: its server's badge
    constexpr int kAvatar  = 20;  // and the author's picture, on the line under it
    constexpr int kLineGap = 6;   // between those two lines
}

bool ForwardBox::is(const QModelIndex& index) {
    return index.data(UiMessageModel::ForwardRole).isValid() && !index.data(UiMessageModel::DeletedRole).toBool();
}

ForwardBox::Frame ForwardBox::frame(const QModelIndex& index, const QFont& font) {
    if (!is(index)) return {};

    // A line over the copy; under it, for a channel's message, a line with its link.
    const int line = QFontMetrics(UiMessageDelegate::smallFontFor(font)).height();
    const QVariantMap source = index.data(UiMessageModel::ForwardRole).toMap();
    // A saved note's: where from with its link, then who wrote it; nothing under it.
    if (source.value(QStringLiteral("saved")).toBool())
        return Frame{ kPadY + std::max(line, kBadge) + kLineGap + kAvatar + kGap, kPadY };
    const bool dm = source.value(QStringLiteral("dm")).toBool();
    return Frame{ kPadY + line + kGap, dm ? kPadY : kGap + line + kPadY };
}

QRect ForwardBox::box(const UiMessageDelegate& d, const QStyleOptionViewItem& option, const QModelIndex& index, const MessageLayout* layout) {
    const Frame frame = ForwardBox::frame(index, option.font);
    if (frame.head == 0) return {};

    const QPoint origin = d.contentOrigin(option, index);
    const int width = d.availableContentWidth(option.rect, index) + 2 * kPadX;
    const int bottom = d.contentBottom(option, index, layout);
    return QRect(origin.x() - kPadX, origin.y() - frame.head, width, bottom - (origin.y() - frame.head));
}

QRect ForwardBox::linkOnScreen(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index) {
    if (!is(index) || d.bulkModeActive_ || !d.forwardDescriber_) return {};

    const QVariantMap source = index.data(UiMessageModel::ForwardRole).toMap();
    const bool saved = source.value(QStringLiteral("saved")).toBool();
    if ((source.value(QStringLiteral("dm")).toBool() && !saved) || !d.forwardDescriber_(source).opens) return {};

    QStyleOptionViewItem row;
    row.rect = itemRect;
    row.font = d.lastFont_;
    const QStyleOptionViewItem option = d.bodyOption(row, index);
    const MessageLayout* layout = d.layoutAt(index, d.availableContentWidth(itemRect, index));
    const QRect box = ForwardBox::box(d, option, index, layout);
    if (box.isNull()) return {};

    const QFont meta = UiMessageDelegate::smallFontFor(d.lastFont_);
    const QFontMetrics fm(meta);
    // A saved note's Jump ends its first line.
    if (saved) {
        const int width = fm.horizontalAdvance(UiMessageDelegate::tr("link.jump"));
        const int line = std::max(fm.height(), kBadge);
        return QRect(box.right() - kPadX - width, box.top() + kPadY + (line - fm.height()) / 2, width, fm.height())
            .adjusted(-3, -2, 3, 2);
    }
    const int width = fm.horizontalAdvance(UiMessageDelegate::tr("link.goToMessage"));
    const QRect link(box.left() + kPadX, box.bottom() + 1 - kPadY - fm.height(), width, fm.height());
    // A little more than the words, to be easy to hit.
    return link.adjusted(-3, -2, 3, 2);
}

void ForwardBox::paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, const MessageLayout* layout) {
    const QRect box = ForwardBox::box(d, option, index, layout);
    if (box.isNull()) return;

    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QVariantMap source = index.data(UiMessageModel::ForwardRole).toMap();
    const bool dm = source.value(QStringLiteral("dm")).toBool();
    const UiMessageDelegate::ForwardSource from = d.forwardDescriber_ ? d.forwardDescriber_(source) : UiMessageDelegate::ForwardSource{};

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(colors.color(QStringLiteral("border")), 1));
    painter->setBrush(colors.surface(QStringLiteral("bg-elevated")));
    painter->drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
    painter->setRenderHint(QPainter::Antialiasing, false);

    if (source.value(QStringLiteral("saved")).toBool()) {
        savedHead(d, painter, option, index, box, source, from);
        painter->restore();
        return;
    }

    // Its first line: the arrow, then where from, who wrote it, and when; cut to fit.
    const QFont meta = UiMessageDelegate::smallFontFor(option.font);
    const QFontMetrics fm(meta);
    const int lineTop = box.top() + kPadY;
    const QColor muted = colors.color(QStringLiteral("text-muted"));
    const QPixmap arrow = synapsys::ui::iconPixmap(u"fwd", kIcon, muted, painter->device() ? painter->device()->devicePixelRatioF() : 1.0);
    painter->drawPixmap(QRect(box.left() + kPadX, lineTop + (fm.height() - kIcon) / 2, kIcon, kIcon), arrow);

    const QString when = DateTimeFormat::instance().messageTimestamp(
        QDateTime::fromMSecsSinceEpoch(source.value(QStringLiteral("sentMs")).toLongLong()).toLocalTime());
    const QString author = from.author.isEmpty() ? source.value(QStringLiteral("name")).toString() : from.author;
    const QString place = from.place.isEmpty() ? (dm ? UiMessageDelegate::tr("label.forwardFromDm") : UiMessageDelegate::tr("label.forwardFromChannel")) : from.place;
    const QVector<QPair<QString, QColor>> parts{
        { UiMessageDelegate::tr("label.forwardedFrom") + QLatin1Char(' '), muted },
        { place, from.opens ? colors.color(QStringLiteral("link")) : colors.color(QStringLiteral("text-primary")) },
        { QStringLiteral(" · ") + synapsys::text::displayName(author, synapsys::model::forward::kNameMax) + QStringLiteral(" · ") + when, muted } };

    painter->setFont(meta);
    int x = box.left() + kPadX + kIcon + 6;
    const int right = box.right() - kPadX;
    for (const auto& [text, colour] : parts) {
        if (x >= right) break;
        const QString shown = fm.elidedText(text, Qt::ElideRight, right - x);
        painter->setPen(colour);
        painter->drawText(QRect(x, lineTop, right - x, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, shown);
        x += fm.horizontalAdvance(shown);
    }

    // Its last line, for a channel's message: the way to the original, or why there is none.
    if (!dm) {
        const QRect line(box.left() + kPadX, box.bottom() + 1 - kPadY - fm.height(), right - box.left() - kPadX, fm.height());
        if (from.opens) {
            link(d, painter, option, index, line, Qt::AlignLeft, fm.elidedText(UiMessageDelegate::tr("link.goToMessage"), Qt::ElideRight, line.width()));
        } else {
            painter->setPen(colors.color(QStringLiteral("text-faint")));
            painter->drawText(line, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(UiMessageDelegate::tr("label.forwardNotOpen"), Qt::ElideRight, line.width()));
        }
    }
    painter->restore();
}

void ForwardBox::savedHead(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, const QRect& box,
                           const QVariantMap& source, const UiMessageDelegate::ForwardSource& from) {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QFont meta = UiMessageDelegate::smallFontFor(option.font);
    const QFontMetrics fm(meta);
    const QColor muted = colors.color(QStringLiteral("text-muted"));

    // Its first line: the server's badge, where it was saved from, and the way back to it at the end.
    const int lineHeight = std::max(fm.height(), kBadge);
    const int top = box.top() + kPadY;
    const int right = box.right() - kPadX;
    const QString server = source.value(QStringLiteral("server")).toString();
    int x = box.left() + kPadX;
    if (!server.isEmpty() || source.contains(QStringLiteral("serverIcon"))) {
        const QRect badge(x, top + (lineHeight - kBadge) / 2, kBadge, kBadge);
        synapsys::ui::servericon::paint(painter, QRectF(badge), { server, {}, source.value(QStringLiteral("serverIcon")).toString(), {} }, 4);
        x = badge.right() + 1 + 6;
    }

    int linkLeft = right;
    painter->setFont(meta);
    if (from.opens) {
        const QString jump = UiMessageDelegate::tr("link.jump");
        linkLeft = right - fm.horizontalAdvance(jump);
        link(d, painter, option, index, QRect(linkLeft, top, right - linkLeft, lineHeight), Qt::AlignRight, jump);
        painter->setFont(meta);
        linkLeft -= 12;
    }
    const QString place = from.place.isEmpty() ? source.value(QStringLiteral("place")).toString() : from.place;
    const QString where = server.isEmpty() ? UiMessageDelegate::tr("label.savedFrom").arg(place) : UiMessageDelegate::tr("label.savedFromOn").arg(place, server);
    painter->setPen(muted);
    painter->drawText(QRect(x, top, std::max(0, linkLeft - x), lineHeight), Qt::AlignLeft | Qt::AlignVCenter,
                      fm.elidedText(where, Qt::ElideRight, std::max(0, linkLeft - x)));

    // Its second: who wrote it, and when.
    const int second = top + lineHeight + kLineGap;
    const QString author = synapsys::text::displayName(from.author.isEmpty() ? source.value(QStringLiteral("name")).toString() : from.author,
                                                       synapsys::model::forward::kNameMax);
    x = box.left() + kPadX;
    // Their picture as it was when saved, still; or the one made for them.
    const QRect face(x, second, kAvatar, kAvatar);
    const QString avatar = source.value(QStringLiteral("avatar")).toString();
    painter->drawPixmap(face, synapsys::ui::avatar::of(author, avatar, kAvatar, true));
    if (!avatar.isEmpty()) d.noteAvatar(face, avatar);
    x += kAvatar + 8;

    QFont name = meta;
    name.setWeight(QFont::DemiBold);
    const QFontMetrics nm(name);
    const QString shownName = nm.elidedText(author, Qt::ElideRight, std::max(0, right - x));
    painter->setFont(name);
    painter->setPen(colors.color(QStringLiteral("text-bright")));
    painter->drawText(QRect(x, second, right - x, kAvatar), Qt::AlignLeft | Qt::AlignVCenter, shownName);
    x += nm.horizontalAdvance(shownName) + 8;

    const qint64 sent = source.value(QStringLiteral("sentMs")).toLongLong();
    if (sent > 0 && x < right) {
        painter->setFont(meta);
        painter->setPen(colors.color(QStringLiteral("text-faint")));
        const QString when = DateTimeFormat::instance().messageTimestamp(QDateTime::fromMSecsSinceEpoch(sent).toLocalTime());
        painter->drawText(QRect(x, second, right - x, kAvatar), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(when, Qt::ElideRight, right - x));
    }
}

void ForwardBox::link(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, const QRect& at,
                      Qt::Alignment align, const QString& words) {
    QFont font = UiMessageDelegate::smallFontFor(option.font);
    const QRect hit = linkOnScreen(d, option.rect.adjusted(0, -d.bandsAboveHeight(index), 0, 0), index);
    font.setUnderline(index == d.hoveredIndex_ && hit.contains(d.hoveredPos_));
    painter->setFont(font);
    painter->setPen(synapsys::theme::ThemeColors::instance().color(QStringLiteral("link")));
    painter->drawText(at, align | Qt::AlignVCenter, words);
}
