#include "src/ui/chat/kinds/PostRow.h"

#include "src/model/Post.h"
#include "src/store/AttachmentImages.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/ui/base/Avatars.h"
#include "src/ui/chat/UiMessageModel.h"
#include "src/ui/chat/markdown/MessageDocument.h"
#include "src/ui/people/RolePill.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

using Attachment = synapsys::utils::MessageMarkup::Attachment;
using synapsys::utils::AttachmentImages;

static const int POST_FOLD_SLACK = 48; // folded only when that much more would be hidden
static const int POST_MARGIN_X  = 16;  // a post's card, in from the list's sides
static const int POST_GAP       = 6;   // above and below a card, so twice that between two
static const int POST_PAD_X     = 20;  // inside a card
static const int POST_PAD_Y     = 16;
static const int POST_AVATAR    = 32;  // its author's picture
static const int POST_SECTION   = 10;  // between the parts of a card
static const int POST_COVER_MAX = 320; // a cover's height, at most
static const int POST_COVER_DEF = 180; // a cover's height while its size is not known
static const int POST_LINK_GAP  = 16;  // between the links at a card's foot
static const int POST_ACK_H     = 32;  // a post's Got it row: as tall as a button
static const int POST_SIDE_GAP  = 20;  // between a cover beside the words and the words
static const int POST_SIDE_MIN  = 460; // the narrowest card that has a cover beside its words; narrower, above them

namespace {
    QFont postTitleFont(QFont font) {
        font.setBold(true);
        return synapsys::theme::textFont(synapsys::theme::Text::Display, font);
    }

    QFont postSmallFont(const QFont& font) {
        return synapsys::theme::textFont(synapsys::theme::Text::Meta, font);
    }

    /** @return How large a post's cover is drawn, @p width at most: its own shape, up to half as large again and no taller than a banner; a little taller is cut to fill it, far taller drawn whole and narrower. */
    QSize coverSize(const Attachment& cover, int width) {
        if (width <= 0) return {};
        if (cover.width <= 0 || cover.height <= 0) return QSize(width, std::min(POST_COVER_DEF, width));

        const int w = static_cast<int>(std::min<qint64>(width, qint64(cover.width) * 3 / 2));
        const qint64 tall = qint64(w) * cover.height / cover.width;
        if (tall <= POST_COVER_MAX) return QSize(w, static_cast<int>(std::max<qint64>(1, tall)));
        if (tall * 3 <= POST_COVER_MAX * 4) return QSize(w, POST_COVER_MAX);
        return QSize(cover.width, cover.height).scaled(QSize(w, POST_COVER_MAX), Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    }

    using PostLayout = synapsys::model::posts::Layout;

    PostLayout postLayout(const QModelIndex& index) {
        const QVariant v = index.data(UiMessageModel::PostLayoutRole);
        return v.isValid() ? static_cast<PostLayout>(v.toInt()) : PostLayout::Banner;
    }

    /** @return How wide a cover beside a post's words is, in a card @p inner wide. */
    int sideCoverWidth(int inner) {
        return std::clamp(inner * 2 / 5, 160, 340);
    }

    /** @return Whether a post's cover goes beside its words: as its author chose, where there is room. */
    bool coverBeside(const QModelIndex& index, int inner) {
        const PostLayout layout = postLayout(index);
        return (layout == PostLayout::ImageRight || layout == PostLayout::ImageLeft)
            && index.data(UiMessageModel::PostCoverRole).isValid() && inner >= POST_SIDE_MIN;
    }
}

QRect PostRow::card(const QRect& row) {
    return QRect(row.left() + POST_MARGIN_X, row.top() + POST_GAP,
                 std::max(2 * POST_PAD_X + 40, row.width() - 2 * POST_MARGIN_X),
                 std::max(0, row.height() - 2 * POST_GAP));
}

int PostRow::textWidth(const QRect& row, const QModelIndex& index) {
    const int inner = card(row).width() - 2 * POST_PAD_X;
    return coverBeside(index, inner) ? inner - sideCoverWidth(inner) - POST_SIDE_GAP : inner;
}

QString PostRow::commentsText(const UiMessageDelegate& d, const QModelIndex& index) {
    const QString thread = index.data(UiMessageModel::ThreadIdRole).toString();
    const UiMessageDelegate::ThreadInfo info = d.threadInfo_ && !thread.isEmpty() ? d.threadInfo_(thread) : UiMessageDelegate::ThreadInfo{};

    // "Comment" until there is one, and again once the last is deleted.
    if (thread.isEmpty() || info.name.isEmpty() || info.messages <= 0) return UiMessageDelegate::tr("label.postComment");
    return info.messages == 1 ? UiMessageDelegate::tr("label.postOneComment") : UiMessageDelegate::tr("label.postComments").arg(info.messages);
}

PostRow::Geometry PostRow::geometry(const UiMessageDelegate& d, const QRect& row, const QModelIndex& index, const QFont& font,
                                   const UiMessageDelegate::CachedLayout* layout) {
    Geometry g;
    const QRect box = card(row);
    const int inner = box.width() - 2 * POST_PAD_X;
    const int x = box.left() + POST_PAD_X;
    int y = box.top() + POST_PAD_Y;

    // Who wrote it and when, beside their picture.
    QFont bold = font;
    bold.setBold(true);
    const QFontMetrics bm(bold), sm(postSmallFont(font));
    const int lines = bm.height() + 2 + sm.height();
    const int header = std::max(POST_AVATAR, lines);
    g.avatar = QRect(x, y + (header - POST_AVATAR) / 2, POST_AVATAR, POST_AVATAR);
    const int textTop = y + (header - lines) / 2;
    g.name = QPoint(x + POST_AVATAR + 10, textTop + bm.ascent());
    g.date = QPoint(g.name.x(), textTop + bm.height() + 2 + sm.ascent());
    y += header + POST_SECTION;

    // Then its title, body and cover, as its author laid them out.
    const QString title = index.data(UiMessageModel::PostTitleRole).toString();
    const QVariant cover = index.data(UiMessageModel::PostCoverRole);
    const PostLayout arrangement = postLayout(index);
    const QFontMetrics tm(postTitleFont(font));
    if (coverBeside(index, inner)) {
        // The cover in a column of its own, the words beside it.
        const int coverWidth = sideCoverWidth(inner);
        const int textWidth = inner - coverWidth - POST_SIDE_GAP;
        const bool right = arrangement == PostLayout::ImageRight;
        const int textX = right ? x : x + coverWidth + POST_SIDE_GAP;

        // Against the card's edge, whatever its width.
        const QSize size = coverSize(cover.value<Attachment>(), coverWidth);
        g.cover = QRect(right ? x + inner - size.width() : x, y, size.width(), size.height());

        int words = y;
        if (!title.isEmpty()) {
            const int h = tm.boundingRect(QRect(0, 0, textWidth, 100000), Qt::TextWordWrap, title).height();
            g.title = QRect(textX, words, textWidth, h);
            words += h + POST_SECTION;
        }

        g.body = QPoint(textX, words);
        if (!layout) return g;
        g.bodyHeight = d.textHeight(layout, index);
        if (g.bodyHeight > 0) words += g.bodyHeight + POST_SECTION;
        y = std::max(words, g.cover.bottom() + 1 + POST_SECTION);
    } else {
        // Across the card: the title, then the cover above the body, or under it.
        const bool last = arrangement == PostLayout::ImageLast;
        if (!title.isEmpty()) {
            const int h = tm.boundingRect(QRect(0, 0, inner, 100000), Qt::TextWordWrap, title).height();
            g.title = QRect(x, y, inner, h);
            y += h + POST_SECTION;
        }

        if (cover.isValid() && !last) {
            g.cover = QRect(QPoint(x, y), coverSize(cover.value<Attachment>(), inner));
            y += g.cover.height() + POST_SECTION;
        }

        g.body = QPoint(x, y);
        // Where the body starts is all there is to know before it is laid out.
        if (!layout) return g;
        g.bodyHeight = d.textHeight(layout, index);
        if (g.bodyHeight > 0) y += g.bodyHeight + POST_SECTION;

        if (cover.isValid() && last) {
            g.cover = QRect(QPoint(x, y), coverSize(cover.value<Attachment>(), inner));
            y += g.cover.height() + POST_SECTION;
        }
    }

    // A post that asks: Got it, but not for its author; how many did as a bar and in words; who has not, for those it is for.
    if (index.data(UiMessageModel::PostConfirmRole).toBool()) {
        const QJsonObject acks = index.data(UiMessageModel::PostAcksRole).toJsonObject();
        const QFontMetrics fm(font), sm(postSmallFont(font));
        const auto* model = qobject_cast<const UiMessageModel*>(index.model());
        const bool own = model && index.data(UiMessageModel::UserIdRole).toULongLong() == model->context()->ownUserId();
        const QString label = acks.value("mine").toBool() ? UiMessageDelegate::tr("button.gotItDone") : UiMessageDelegate::tr("button.gotIt");
        if (!own) g.gotIt = QRect(x, y, fm.horizontalAdvance(label) + 2 * 14, POST_ACK_H);
        const QString counted = acks.isEmpty() ? QStringLiteral("…")
                                               : UiMessageDelegate::tr("label.gotItCount").arg(acks.value("count").toInt()).arg(acks.value("total").toInt());
        const int textWidth = sm.horizontalAdvance(counted) + 2;
        g.ackText = QRect(x + inner - textWidth, y, textWidth, POST_ACK_H);
        const int barLeft = own ? x : g.gotIt.right() + 1 + 12;
        g.ackBar = QRect(barLeft, y + (POST_ACK_H - 4) / 2, std::max(0, g.ackText.left() - 12 - barLeft), 4);
        y += POST_ACK_H + POST_SECTION;

        if (acks.contains("missing")) {
            const int h = sm.height();
            const QString notYet = UiMessageDelegate::tr("label.notYet").arg(acks.value("missing").toArray().size());
            g.notYet = QRect(x, y, sm.horizontalAdvance(notYet) + 2, h);
            g.seeWho = QRect(g.notYet.right() + 1 + POST_LINK_GAP, y, sm.horizontalAdvance(UiMessageDelegate::tr("button.seeWho")) + 2, h);
            g.remind = QRect(g.seeWho.right() + 1 + POST_LINK_GAP, y, sm.horizontalAdvance(remindText(index)) + 2, h);
            if (acks.value("missing").toArray().isEmpty()) g.seeWho = g.remind = QRect();
            y += h + POST_SECTION;
        }
    }

    // Its foot: the reactions from the left; how many have commented, and "Read all", on the right.
    const QFontMetrics fm(font);
    const int linkHeight = fm.height();
    int right = x + inner;
    if (folded(d, index, layout)) {
        const int w = fm.horizontalAdvance(UiMessageDelegate::tr("button.readAll"));
        g.readAll = QRect(right - w, y, w, linkHeight);
        right -= w + POST_LINK_GAP;
    }

    const int commentsWidth = fm.horizontalAdvance(commentsText(d, index));
    g.comments = QRect(right - commentsWidth, y, commentsWidth, linkHeight);
    right -= commentsWidth + POST_LINK_GAP;
    g.reactionsRight = std::max(x + 3 * UiMessageDelegate::CHIP_H, right);

    int bottom = y;
    const bool reacted = !d.placeReactionChips(index, font, x, y, g.reactionsRight, &bottom).isEmpty();

    // The links level with the first row of reactions.
    const int firstRow = reacted ? UiMessageDelegate::CHIP_H : linkHeight;
    g.comments.moveTop(y + (firstRow - linkHeight) / 2);
    if (!g.readAll.isNull()) g.readAll.moveTop(g.comments.top());
    g.footer = QRect(x, y, inner, std::max(bottom - y, firstRow));
    y += g.footer.height() + POST_PAD_Y;

    g.card = QRect(box.left(), box.top(), box.width(), y - box.top());
    g.bottom = g.card.bottom() + 1 + POST_GAP;
    return g;
}

QString PostRow::remindText(const QModelIndex& index) {
    // Once every 12 hours: until then, when it was.
    const qint64 at = static_cast<qint64>(index.data(UiMessageModel::PostAcksRole).toJsonObject().value("remindedAt").toDouble());
    const qint64 since = QDateTime::currentMSecsSinceEpoch() - at;
    if (at <= 0 || since >= synapsys::model::posts::kRemindEveryMs) return UiMessageDelegate::tr("button.remindThem");
    const qint64 hours = since / (3600 * 1000);
    return hours < 1 ? UiMessageDelegate::tr("label.remindedJustNow") : UiMessageDelegate::tr("label.remindedHoursAgo").arg(hours);
}

bool PostRow::is(const UiMessageDelegate& d, const QModelIndex& index) {
    // A deleted post is a tombstone like any other message's; a forum thread's opening post is a message under a title.
    return index.isValid() && UiMessageDelegate::isPost(index) && !index.data(UiMessageModel::DeletedRole).toBool() && !d.isForumOpening(index);
}

PostRow::Geometry PostRow::onScreen(const UiMessageDelegate& d, const QRect& body, const QModelIndex& index) {
    const UiMessageDelegate::CachedLayout* layout = d.layoutAt(index, d.availableContentWidth(body, index));
    return layout ? geometry(d, body, index, d.lastFont_, layout) : Geometry{};
}

bool PostRow::folded(const UiMessageDelegate& d, const QModelIndex& index, const UiMessageDelegate::CachedLayout* layout) {
    return layout && UiMessageDelegate::isPost(index) && layout->size.height() > kFold + POST_FOLD_SLACK
        && !d.unfolded_.contains(index.data(UiMessageModel::MessageIdRole).toString());
}

QRect PostRow::readAll(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index) {
    if (!is(d, index)) return {};

    const QRect link = onScreen(d, itemRect.adjusted(0, d.bandsAboveHeight(index), 0, 0), index).readAll;
    // A little more than the word, to be easy to hit.
    return link.isNull() ? QRect() : link.adjusted(-4, -3, 4, 3);
}

int PostRow::height(const UiMessageDelegate& d, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    QStyleOptionViewItem measured = option;
    if (measured.rect.width() <= 0) measured.rect.setWidth(400);  // before the list has a width
    const int available = d.availableContentWidth(measured.rect, index);
    if (const QSize known = d.knownSize(index, measured, available); known.isValid()) return known.height();

    UiMessageDelegate::CachedLayout* layout = d.ensureContentLayout(index, measured, available);
    const int height = geometry(d, measured.rect, index, option.font, layout).bottom - measured.rect.top();
    if (UiMessageDelegate::Measure* m = UiMessageDelegate::measureAt(layout, available)) {
        m->size = QSize(option.rect.width(), height);
        m->headShift = 0;
        m->sized = true;
    }
    return height;
}

bool PostRow::click(UiMessageDelegate& d, const QStyleOptionViewItem& option, const QModelIndex& index, const QPoint& pos) const {
    const Geometry g = onScreen(d, option.rect, index);
    if (!g.gotIt.isNull() && g.gotIt.contains(pos)) {
        if (!index.data(UiMessageModel::PostAcksRole).toJsonObject().value("mine").toBool()) emit d.postAckClicked(index);
        return true;
    }
    if (!g.seeWho.isNull() && g.seeWho.adjusted(-4, -3, 4, 3).contains(pos)) {
        emit d.postSeeWhoClicked(index);
        return true;
    }
    if (!g.remind.isNull() && g.remind.adjusted(-4, -3, 4, 3).contains(pos)) {
        if (remindText(index) == UiMessageDelegate::tr("button.remindThem")) emit d.postRemindClicked(index);
        return true;
    }
    if (g.readAll.isNull() || !g.readAll.adjusted(-4, -3, 4, 3).contains(pos)) return false;

    d.unfolded_.insert(index.data(UiMessageModel::MessageIdRole).toString());
    emit d.sizeHintChanged(index);
    return true;
}

void PostRow::paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
    UiMessageDelegate::CachedLayout* layout = d.ensureContentLayout(index, option, d.availableContentWidth(option.rect, index));
    const Geometry g = geometry(d, option.rect, index, option.font, layout);
    const bool pointed = index == d.hoveredIndex_ && !d.bulkModeActive_;
    if (layout->emojiInWords) d.movingEmoji_.insert(messageId);

    // The card: raised off the list, its edge lit while it is pointed at.
    if (d.bulkModeActive_) d.paintBulkMark(painter, option, index);
    painter->setRenderHint(QPainter::Antialiasing, true);
    QPainterPath card;
    card.addRoundedRect(QRectF(g.card).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
    painter->fillPath(card, colors.surface(QStringLiteral("bg-elevated")));

    if (index.data(UiMessageModel::MentionsMeRole).toBool()) {
        QColor wash = UiMessageDelegate::kMentionWash;
        wash.setAlpha(30);
        painter->fillPath(card, wash);
    }

    if (!d.flashedMessageId_.isEmpty() && d.flashedMessageId_ == messageId) {
        QColor flash = option.palette.highlight().color();
        flash.setAlpha(50);
        painter->fillPath(card, flash);
    }

    painter->setPen(QPen(colors.color(pointed ? QStringLiteral("border-hover") : QStringLiteral("border")), 1));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(card);

    // Who wrote it, their role, and when.
    const QString username = index.data(UiMessageModel::UsernameRole).toString();
    const QString shownName = index.data(UiMessageModel::ShownNameRole).toString();
    const QString picture = index.data(UiMessageModel::ProfilePictureRole).toString();
    // Their picture, or the one made for them.
    painter->drawPixmap(g.avatar, synapsys::ui::avatar::of(username, picture, POST_AVATAR));
    if (!picture.isEmpty()) d.noteAvatar(g.avatar, picture);

    QFont bold = option.font;
    bold.setBold(true);
    const QFont meta = postSmallFont(option.font);
    const QColor roleColour = index.data(UiMessageModel::AuthorColorRole).value<QColor>();

    painter->setFont(bold);
    painter->setPen(roleColour.isValid() ? roleColour : option.palette.text().color());
    painter->drawText(g.name, shownName);

    // Their role as a member card shows it, smaller than the name and a step away from it, centred on
    // the name's line and clear of the time under it.
    const QString role = index.data(UiMessageModel::AuthorRoleRole).toString();
    if (!role.isEmpty()) {
        QFont chipFont = meta;
        chipFont.setWeight(QFont::Medium);
        const QFontMetrics bm(bold);
        const QSize chip(RolePill::chipSize(role, chipFont).width(), QFontMetrics(chipFont).height() + 4);
        const qreal middle = g.name.y() - bm.ascent() + bm.height() / 2.0;
        const QRectF tag(g.name.x() + bm.horizontalAdvance(shownName) + 12, middle - chip.height() / 2.0, chip.width(), chip.height());
        RolePill::paintChip(painter, tag, role, roleColour, chipFont, option.palette.text().color());
    }

    QStringList when{ index.data(UiMessageModel::TimestampRole).toString() };
    if (index.data(UiMessageModel::EditedRole).toBool()) when << UiMessageDelegate::tr("label.editedIndicator");
    if (index.data(UiMessageModel::PinnedRole).toBool()) when << UiMessageDelegate::tr("label.pinnedIndicator");

    painter->setFont(meta);
    painter->setPen(colors.color(QStringLiteral("text-faint")));
    painter->drawText(g.date, when.join(QStringLiteral(" · ")));

    // Its title, across the card.
    if (!g.title.isNull()) {
        painter->setFont(postTitleFont(option.font));
        painter->setPen(colors.color(QStringLiteral("text-bright")));
        painter->drawText(g.title, Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop,
                          index.data(UiMessageModel::PostTitleRole).toString());
    }

    // Its cover, its own shape, so nothing shows around it; cut to fit only when a little too tall.
    if (!g.cover.isNull()) {
        const auto cover = index.data(UiMessageModel::PostCoverRole).value<Attachment>();
        QPainterPath round;
        round.addRoundedRect(QRectF(g.cover), 8, 8);
        painter->save();
        painter->setClipPath(round);
        const QSize shown = cover.width > 0 && cover.height > 0
                          ? QSize(cover.width, cover.height).scaled(g.cover.size(), Qt::KeepAspectRatioByExpanding)
                          : g.cover.size();
        const QRect box(g.cover.center() - QPoint(shown.width() / 2, shown.height() / 2), shown);
        const auto frame = AttachmentImages::instance().frameFor(cover, shown, d.isDmContext_);
        if (frame.state == AttachmentImages::State::Ready) {
            painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
            painter->drawPixmap(box, frame.pixmap);
        } else {
            // Until it is here: its place, faintly.
            painter->fillPath(round, colors.surface(QStringLiteral("hover-surface")));
        }
        painter->restore();
    }

    // Its body; a long one up to its fold, fading out there.
    if (layout && g.bodyHeight > 0) {
        const auto revealed = d.revealedSpoilers_.value(messageId);
        if (!folded(d, index, layout)) {
            MessageDocument::paint(painter, layout->built, g.body, layout->style, revealed);
        } else {
            constexpr int kFade = 36;
            const int width = layout->size.width();
            painter->save();
            painter->setClipRect(QRect(g.body, QSize(width, kFold - kFade)), Qt::IntersectClip);
            MessageDocument::paint(painter, layout->built, g.body, layout->style, revealed);
            painter->restore();

            // The text itself fades, over whatever is under it: the card, a mention's wash.
            const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
            QImage strip(QSize(width, kFade) * ratio, QImage::Format_ARGB32_Premultiplied);
            strip.setDevicePixelRatio(ratio);
            strip.fill(Qt::transparent);
            {
                QPainter layer(&strip);
                layer.setRenderHints(painter->renderHints());
                MessageDocument::paint(&layer, layout->built, QPoint(0, -(kFold - kFade)), layout->style, revealed);
                QLinearGradient fade(0, 0, 0, kFade);
                fade.setColorAt(0, QColor(0, 0, 0, 255));
                fade.setColorAt(1, QColor(0, 0, 0, 0));
                layer.setCompositionMode(QPainter::CompositionMode_DestinationIn);
                layer.fillRect(QRect(0, 0, width, kFade), fade);
            }

            painter->drawImage(QPoint(g.body.x(), g.body.y() + kFold - kFade), strip);
        }
    }

    // Its foot: reactions, then the links.
    d.paintReactions(painter, option, index, layout);

    auto link = [&](const QRect& r, const QString& words) {
        if (r.isNull()) return;
        QFont f = option.font;
        f.setUnderline(pointed && r.adjusted(-4, -3, 4, 3).contains(d.hoveredPos_));
        painter->setFont(f);
        painter->setPen(colors.color(QStringLiteral("link")));
        painter->drawText(r, Qt::AlignLeft | Qt::AlignVCenter, words);
    };

    link(g.comments, commentsText(d, index));
    link(g.readAll, UiMessageDelegate::tr("button.readAll"));

    // Got it: the accent's button until pressed, then a quiet one; the bar in green; who has not, for those it is for.
    if (!g.ackBar.isNull()) {
        const QJsonObject acks = index.data(UiMessageModel::PostAcksRole).toJsonObject();
        const bool mine = acks.value("mine").toBool();
        painter->setRenderHint(QPainter::Antialiasing, true);
        if (!g.gotIt.isNull()) {
            const bool over = pointed && g.gotIt.contains(d.hoveredPos_);
            painter->setPen(mine ? QPen(colors.color(QStringLiteral("border")), 1) : Qt::NoPen);
            painter->setBrush(mine ? QColor(Qt::transparent) : colors.color(over ? QStringLiteral("accent-hover") : QStringLiteral("accent")));
            painter->drawRoundedRect(QRectF(g.gotIt).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
            painter->setFont(option.font);
            painter->setPen(colors.color(mine ? QStringLiteral("text-muted") : QStringLiteral("selected-text")));
            painter->drawText(g.gotIt, Qt::AlignCenter, mine ? UiMessageDelegate::tr("button.gotItDone") : UiMessageDelegate::tr("button.gotIt"));
        }

        const int total = acks.value("total").toInt();
        painter->setPen(Qt::NoPen);
        painter->setBrush(colors.color(QStringLiteral("border")));
        painter->drawRoundedRect(QRectF(g.ackBar), 2, 2);
        if (total > 0 && g.ackBar.width() > 0) {
            QRectF done(g.ackBar);
            done.setWidth(done.width() * std::clamp(acks.value("count").toInt(), 0, total) / total);
            painter->setBrush(colors.color(QStringLiteral("status-online")));
            painter->drawRoundedRect(done, 2, 2);
        }

        painter->setFont(meta);
        painter->setPen(colors.color(QStringLiteral("text-muted")));
        painter->drawText(g.ackText, Qt::AlignRight | Qt::AlignVCenter,
                          acks.isEmpty() ? QStringLiteral("…") : UiMessageDelegate::tr("label.gotItCount").arg(acks.value("count").toInt()).arg(total));

        if (!g.notYet.isNull()) {
            painter->drawText(g.notYet, Qt::AlignLeft | Qt::AlignVCenter, UiMessageDelegate::tr("label.notYet").arg(acks.value("missing").toArray().size()));
            const auto metaLink = [&](const QRect& r, const QString& words, bool live) {
                if (r.isNull()) return;
                QFont f = meta;
                f.setUnderline(live && pointed && r.adjusted(-4, -3, 4, 3).contains(d.hoveredPos_));
                painter->setFont(f);
                painter->setPen(colors.color(live ? QStringLiteral("link") : QStringLiteral("text-faint")));
                painter->drawText(r, Qt::AlignLeft | Qt::AlignVCenter, words);
            };
            metaLink(g.seeWho, UiMessageDelegate::tr("button.seeWho"), true);
            metaLink(g.remind, remindText(index), remindText(index) == UiMessageDelegate::tr("button.remindThem"));
        }
    }
}
