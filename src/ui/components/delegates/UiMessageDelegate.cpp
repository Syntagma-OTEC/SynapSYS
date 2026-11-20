#include "UiMessageDelegate.h"
#include "src/network/PeerRef.h"
#include "src/ui/components/elements/Plexus/PlexusBadge.h"
#include "src/utils/AvatarStore.h"
#include "src/ui/Avatars.h"
#include "src/theme/Typography.h"
#include "src/ui/components/elements/MemberCard/RolePill.h"
#include "src/theme/DisplayPrefs.h"
#include "src/utils/TextSanitize.h"
#include "src/ui/components/elements/Attachments/VideoPlayer.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"
#include "src/model/Expressions.h"
#include "src/utils/ExpressionCatalog.h"
#include "src/ui/components/elements/EmojiPicker/EmojiFont.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/AttachmentFiles.h"
#include "src/utils/AttachmentImages.h"
#include "src/ui/components/elements/Attachments/FileGlyph.h"
#include "src/network/GifFavorites.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/model/Card.h"
#include "src/utils/CardText.h"
#include "src/model/Post.h"
#include "src/ui/Icons.h"
#include <QJsonDocument>
#include <QApplication>
#include <QPainter>
#include <QTextList>
#include <QTextTable>
#include <QTextCursor>
#include <QTextBlock>
#include "src/utils/DateTimeFormat.h"
#include <QtMath>
#include "src/utils/MessageMarkup.h"
#include "src/ui/PlainText.h"
#include <cmath>
#include <QAbstractItemView>
#include <QHelpEvent>
#include <QToolTip>
#include <QPainterPath>
#include <QEvent>
#include <QMouseEvent>
#include <QSvgRenderer>
#include <algorithm>
#include "src/ui/components/elements/EmojiPicker/EmojiTextUtils.h"
#include <QTextLayout>
#include <QRegularExpression>
#include "src/model/Role.h"
#include "src/theme/ThemeColors.h"
#include <QCoreApplication>
#include <QMetaObject>

#include <array>
#include <optional>

using namespace synapsys::model;

static const int BTN_SIZE    = 30;
static const int BTN_MARGIN  = 8;
static const int BTN_SPACING = 2;
static const int BAR_PAD     = 4;
static const int ICON_SIZE   = 18;
static const int REPLY_STRIP = 20;   // the preview line itself
static const int REPLY_SPACE = 28;   // what a reply reserves above its header, gap included
static const int DAY_SEPARATOR = 34;
static const int NEW_MESSAGES_LINE = 20;
static const int IMAGE_GAP     = 6;    // between a message's text and its images
static const int IMAGE_SPACING = 4;    // between images in a grid
static const int IMAGE_MAX_W   = 440;
static const int IMAGE_MAX_H   = 350;
static const int CARD_MAX_W    = 440;  // a link preview card
static const int CARD_PAD      = 10;
static const int CARD_BAR      = 4;    // its accent bar on the left
static const int CARD_THUMB    = 72;
static const int FILE_CARD_W   = 400;  // a file or video card
static const int FILE_CARD_H   = 58;
static const int FILE_GAP      = 6;    // between file cards
static const int FILE_ACTION   = 30;   // its Save As button
static const int VIDEO_MAX_H   = 300;
static const int VIDEO_MIN_W   = 240;
static const int VIDEO_CAPTION = 36;   // the line under a video's poster
static const int SOUND_PLAYING_H = 64; // a sound's card while it plays: the player's bar
static const int CONTINUED_PAD = 3;    // above and below a message that follows on from the one above
static const int TIGHT_BTN     = 24;   // the least a row that follows on from the one above is high, with TIGHT_PAD
static const int TIGHT_PAD     = 1;
static const int STICKER_SIZE  = 160;  // a sticker, the whole of its message
static const int CHIP_H        = 26;   // a reaction under a message
static const int CHIP_GAP      = 4;    // between reactions
static const int CHIP_EMOJI    = 18;   // the emoji in one
static const int REACTIONS_GAP = 6;    // between a message and its reactions
static const int THREAD_CHIP_H   = 34; // the thread a message started, under it
static const int THREAD_CHIP_W   = 360;
static const int THREAD_CHIP_GAP = 6;  // above it
static const int FORUM_TAG_H    = 20;  // a forum post's tags, and SOLVED, over its title
static const int FORUM_REPLIES  = 34;  // the line under its opening post that says how many replies
static const int kBodyTuck      = 1;   // a message's words, up under its name: the name's descent and the words' ascent leave more than a gap
static const int kVoteInset     = 12;  // an answer's vote button, in from its card's edge
static const int kVoteColumn    = 36;  // an answer's votes, between its card's edge and its message: the message's own inset adds the rest
static const int kAnswerGap     = 6;   // above and below an answer, its card within it
static const int kAnswerSide    = 16;  // an answer's card, in from the list's sides: where the post's head ends too
static const int kForumMenu     = 30;  // the menu button in a forum post's head
static const int POST_FOLD      = 280; // a post's body, shown up to here until opened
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
static const int FWD_PAD_X      = 12;  // a forward's box, inside its sides
static const int FWD_PAD_Y      = 8;   // and over and under what it holds
static const int FWD_GAP        = 6;   // between its line saying where from and the copy, and the copy and its link
static const int FWD_MAX_W      = 600; // the box, at most
static const int FWD_ICON       = 13;  // the arrow on its first line
static const int SAVED_BADGE    = 16;  // a saved note's box: its server's badge
static const int SAVED_AVATAR   = 20;  // and the author's picture, on the line under it
static const int SAVED_LINE_GAP = 6;   // between those two lines

using Attachment = synapsys::utils::MessageMarkup::Attachment;
using FileAttachment = synapsys::utils::MessageMarkup::FileAttachment;
using synapsys::utils::AttachmentFiles;
using synapsys::utils::AttachmentImages;

static const QLatin1String kPencilIcon(":/icons/assets/icons/edit.svg");
static const QLatin1String kTrashIcon(":/icons/assets/icons/del.svg");
static const QLatin1String kReplyIcon(":/icons/assets/icons/reply.svg");
static const QLatin1String kForwardIcon(":/icons/assets/icons/fwd.svg");
static const QLatin1String kMoreIcon(":/icons/assets/icons/more.svg");
static const QLatin1String kCalendarIcon(":/icons/assets/icons/calendar.svg");
static const QLatin1String kPinIcon(":/icons/assets/icons/pin.svg");
static const QLatin1String kReactIcon(":/icons/assets/icons/react.svg");
static const QLatin1String kThreadIcon(":/icons/assets/icons/thread.svg");

// The mention yellow: a warm wash that reads in both themes.
static const QColor kMentionWash(250, 168, 26);

enum Action { ReplyAction = 0, ReactAction = 1, ThreadAction = 2, PinAction = 3, EditAction = 4, DeleteAction = 5, ForwardAction = 6,
              MoreAction = 7, CalendarAction = 8 };

// --- Helpers ---

bool UiMessageDelegate::canEdit(const QModelIndex& index) const {
    if (index.data(UiMessageModel::DeletedRole).toBool()) return false;
    if (hubContext_ && index.data(UiMessageModel::MessageIdRole).toString().startsWith(QLatin1String("hubwait-"))) return false;

    // A card's words stay as they were answered on; a post is edited from its menu; a forward stays the copy it is.
    if (index.data(UiMessageModel::CardRole).isValid() || isPost(index) || index.data(UiMessageModel::ForwardRole).isValid())
        return false;
    return index.data(UiMessageModel::UsernameRole).toString() == currentUsername_;
}

bool UiMessageDelegate::canDelete(const QModelIndex& index) const {
    if (index.data(UiMessageModel::DeletedRole).toBool()) return false;

    const QString authorUsername = index.data(UiMessageModel::UsernameRole).toString();
    if (authorUsername == currentUsername_) return true;

    if (isDmContext_) return false;   // E2E DMs: only the sender can ever remove their own message

    // A hub: another's post goes only as its rules say, by the ranks the host keeps (17g-6a).
    if (hubContext_) return hubRules_ && hubRules_(index).remove;

    // The same rule the server applies: other people's messages go only
    // where this account may manage messages; their posts, where it may manage posts.
    return isPost(index) ? canManageItems_ : canManageMessages_;
}

bool UiMessageDelegate::canReply(const QModelIndex& index) const {
    // A note is nobody's to answer; a hub post has no replies yet (17g-6).
    if (isNotesContext_ || hubContext_ || index.data(UiMessageModel::DeletedRole).toBool()) return false;
    // A post is answered in its comments.
    if (isPost(index)) return false;
    return !index.data(UiMessageModel::DividerRole).toBool();
}

bool UiMessageDelegate::canReact(const QModelIndex& index) const {
    // A hub's posts take reactions; one still waiting to send is not there to react to.
    if (hubContext_)
        return !index.data(UiMessageModel::DeletedRole).toBool() && !index.data(UiMessageModel::DividerRole).toBool()
            && !index.data(UiMessageModel::MessageIdRole).toString().startsWith(QLatin1String("hubwait-"));
    return canReply(index);
}

bool UiMessageDelegate::canThread(const QModelIndex& index) const {
    // A hub's main posts, as their rules say (17g-6a).
    if (hubContext_) return hubRules_ && !index.data(UiMessageModel::DeletedRole).toBool() && hubRules_(index).thread;

    // Not in a conversation, nor in a thread: threads do not branch.
    if (!canReply(index) || isDmContext_) return false;
    return canStartThreads_ || !index.data(UiMessageModel::ThreadIdRole).toString().isEmpty();
}

bool UiMessageDelegate::canPin(const QModelIndex& index) const {
    if (isNotesContext_) return !index.data(UiMessageModel::DividerRole).toBool();
    if (hubContext_) return hubRules_ && !index.data(UiMessageModel::DeletedRole).toBool() && hubRules_(index).pin;
    if (!canReply(index)) return false;
    // Both people in a conversation may pin; in a channel, those it allows.
    return isDmContext_ || canPinMessages_;
}

QVector<int> UiMessageDelegate::barActions(const QModelIndex& index) const {
    // Right to left: reply, react, thread, pin, edit, delete; a note's: more, forward, edit. A
    // missing action takes no slot, so the pill never has a gap in it.
    QVector<int> out;
    if (isNotesContext_) {
        if (index.data(UiMessageModel::DividerRole).toBool()) return out;
        out << MoreAction;
        if (canCalendarNotes_) out << CalendarAction;
        if (canForwardNotes_) out << ForwardAction;
        if (canEdit(index)) out << EditAction;
        return out;
    }
    if (canReply(index))  out << ReplyAction;
    if (canReact(index))  out << ReactAction;
    if (canThread(index)) out << ThreadAction;
    if (canPin(index))    out << PinAction;
    if (canEdit(index))   out << EditAction;
    if (canDelete(index)) out << DeleteAction;
    return out;
}

int UiMessageDelegate::slotFor(const QModelIndex& index, int action) const {
    return static_cast<int>(barActions(index).indexOf(action));
}

namespace {
    /**
     * @return Where the hover bar's top lies over a message whose top is @p anchorTop: half the bar
     *         above the message, so it sits on the message's edge and off its words, and never above
     *         the list itself.
     */
    int barTop(int anchorTop) {
        return std::max(anchorTop - UiMessageDelegate::hoverBarReach(), 1);
    }
}

int UiMessageDelegate::hoverBarReach() {
    return (BAR_PAD * 2 + BTN_SIZE) / 2;
}

QRect UiMessageDelegate::actionSlotRect(const QRect& r, int slotFromRight) const {
    const int right = r.right() - BTN_MARGIN - BAR_PAD;
    const int x = right - (slotFromRight + 1) * BTN_SIZE - slotFromRight * BTN_SPACING;
    return QRect(x, barTop(r.top()) + BAR_PAD, BTN_SIZE, BTN_SIZE);
}

QRect UiMessageDelegate::editButtonRect(const QRect& r, const QModelIndex& index) const {
    const int slot = slotFor(index, EditAction);
    return slot < 0 ? QRect() : actionSlotRect(barAnchor(r, index), slot);
}

QRect UiMessageDelegate::deleteButtonRect(const QRect& r, const QModelIndex& index) const {
    const int slot = slotFor(index, DeleteAction);
    return slot < 0 ? QRect() : actionSlotRect(barAnchor(r, index), slot);
}

QRect UiMessageDelegate::replyButtonRect(const QRect& r, const QModelIndex& index) const {
    const int slot = slotFor(index, ReplyAction);
    return slot < 0 ? QRect() : actionSlotRect(barAnchor(r, index), slot);
}

QRect UiMessageDelegate::reactButtonRect(const QRect& r, const QModelIndex& index) const {
    const int slot = slotFor(index, ReactAction);
    return slot < 0 ? QRect() : actionSlotRect(barAnchor(r, index), slot);
}

QRect UiMessageDelegate::threadButtonRect(const QRect& r, const QModelIndex& index) const {
    const int slot = slotFor(index, ThreadAction);
    return slot < 0 ? QRect() : actionSlotRect(barAnchor(r, index), slot);
}

QRect UiMessageDelegate::pinButtonRect(const QRect& r, const QModelIndex& index) const {
    const int slot = slotFor(index, PinAction);
    return slot < 0 ? QRect() : actionSlotRect(barAnchor(r, index), slot);
}

QRect UiMessageDelegate::forwardButtonRect(const QRect& r, const QModelIndex& index) const {
    const int slot = slotFor(index, ForwardAction);
    return slot < 0 ? QRect() : actionSlotRect(barAnchor(r, index), slot);
}

QRect UiMessageDelegate::calendarButtonRect(const QRect& r, const QModelIndex& index) const {
    const int slot = slotFor(index, CalendarAction);
    return slot < 0 ? QRect() : actionSlotRect(barAnchor(r, index), slot);
}

QRect UiMessageDelegate::moreButtonRect(const QRect& r, const QModelIndex& index) const {
    const int slot = slotFor(index, MoreAction);
    return slot < 0 ? QRect() : actionSlotRect(barAnchor(r, index), slot);
}

bool UiMessageDelegate::hasTopStrip(const QModelIndex& index) {
    // A reply's preview of its parent, or who used the command an answer answers.
    return !index.data(UiMessageModel::ReplyRefRole).toString().isEmpty() || index.data(UiMessageModel::InvocationRole).isValid();
}

QRect UiMessageDelegate::replyStripRect(const QRect& r, const QModelIndex& index) const {
    if (!hasTopStrip(index)) return {};

    constexpr int padding = 8;
    return QRect(textColumnX(r), r.top() + (compact_ ? CONTINUED_PAD : padding - 2), availableContentWidth(r, index), REPLY_STRIP);
}

QRect UiMessageDelegate::authorNameRect(const QRect& body, const QModelIndex& index, const QFont& font, QRect* picture) const {
    if (picture) *picture = QRect();

    // Only a message with its own header: not a line across the list, a post's
    // card, one following on from the same author, or one with nobody behind it.
    if (index.data(UiMessageModel::DividerRole).toBool() || isPostCard(index) || continues(index)) return {};
    if (index.data(UiMessageModel::UserIdRole).toString().toULongLong() == 0) return {};

    // A linked server's person has no member card here (17g-2b): their profile is the conversation's panel.
    if (synapsys::network::peer::isRemoteNumber(index.data(UiMessageModel::UserIdRole).toString().toULongLong())) return {};

    // A reflex has no card to open: its name is only a name.
    if (!index.data(UiMessageModel::ReflexRole).toString().isEmpty()) return {};

    // As paintMessage() lays them out.
    constexpr int padding       = 8;
    constexpr int avatarSize    = 40;

    QFont bold = font;
    bold.setBold(true);
    const QFontMetrics boldMetrics(bold);

    const int replyHeight = replyStripRect(body, index).isNull() ? 0 : REPLY_SPACE;
    const int textX = textColumnX(body);
    QStyleOptionViewItem sized;
    sized.rect = body;
    sized.font = font;
    const int baseline = headerBaseline(sized, index);

    if (picture && !compact_) {
        const int head = std::max(avatarSize, boldMetrics.height() + QFontMetrics(font).height());
        const int band = std::min(body.height() - replyHeight, 2 * padding + head);
        *picture = QRect(body.left() + kMessageInset + padding, body.top() + replyHeight + std::max(0, (band - avatarSize) / 2),
                         avatarSize, avatarSize);
    }

    const QString name = index.data(UiMessageModel::ShownNameRole).toString();
    return QRect(textX, baseline - boldMetrics.ascent(), boldMetrics.horizontalAdvance(name), boldMetrics.height());
}

QRect UiMessageDelegate::barAnchor(const QRect& r, const QModelIndex& index) const {
    // A post's, inside its card's top corner; an answer's, on its card's top line, as a message's is on its row; anything else's, on the row's.
    if (isAnswer(index)) return r.adjusted(0, -(kAnswerGap - kAnswerGap / 2), 0, 0);
    if (!isPostCard(index)) return r;
    return postCard(r).adjusted(0, 6, -6, 0);
}

QRect UiMessageDelegate::actionBarRect(const QRect& row, const QModelIndex& index) const {
    // An answer only this user sees is not the server's: nothing to reply to, pin or react to.
    if (index.data(UiMessageModel::PrivateRole).toBool()) return {};
    const QRect r = barAnchor(row, index);
    const int buttons = static_cast<int>(barActions(index).size());
    if (buttons == 0) return {};

    // Full size on every message, a line high or not: it stands half above the message, not in it.
    const int w = BAR_PAD * 2 + buttons * BTN_SIZE + (buttons - 1) * BTN_SPACING;
    const int h = BAR_PAD * 2 + BTN_SIZE;
    return QRect(r.right() - BTN_MARGIN - w, barTop(r.top()), w, h);
}

QRect UiMessageDelegate::hoverBarRect(const QRect& row, const QModelIndex& index) const {
    if (!index.isValid() || index != hoveredIndex_ || bulkModeActive_) return {};

    // Nothing to act on in a blocked message out of sight, or folded under its placeholder.
    const int blocked = blockedState(index);
    if (blocked == static_cast<int>(UiMessageModel::Blocked::Gone) || blocked == static_cast<int>(UiMessageModel::Blocked::Folded))
        return {};

    QStyleOptionViewItem option;
    option.rect = row;
    return actionBarRect(bodyOption(answerOption(option, index), index).rect, index);
}

void UiMessageDelegate::paintHoverBar(QPainter* painter, const QStyleOptionViewItem& row, const QModelIndex& index) const {
    if (hoverBarRect(row.rect, index).isEmpty()) return;
    paintActionBar(painter, bodyOption(answerOption(row, index), index), index);
}

QPixmap UiMessageDelegate::tintedIcon(const QString& path, int size, const QColor& colour) {
    static QHash<QString, QPixmap> cache;
    const QString key = path + QLatin1Char('|') + QString::number(size)
                      + QLatin1Char('|') + colour.name(QColor::HexArgb);
    if (const auto it = cache.constFind(key); it != cache.constEnd()) return *it;

    const qreal dpr = qApp ? qApp->devicePixelRatio() : 1.0;
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);

    QSvgRenderer renderer(path);
    if (renderer.isValid()) {
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        renderer.render(&p, QRectF(0, 0, size, size));
        // The files ship their own grey; repaint it so the icon follows the theme.
        p.setCompositionMode(QPainter::CompositionMode_SourceIn);
        p.fillRect(QRectF(0, 0, size, size), colour);
    } else {
        qWarning() << "Failed to load icon" << path;
    }

    cache.insert(key, pm);
    return pm;
}

int UiMessageDelegate::availableContentWidth(const QRect& rect, const QModelIndex& index) const {
    // A post's text runs across its card, with no picture beside it.
    if (isPostCard(index)) return postTextWidth(rect, index);

    constexpr int padding = 8;

    // The text runs to the row's end at any width, so it wraps with the window; the hover
    // bar floats over its end, on its own surface, while a message is pointed at.
    const int width = rect.left() + rect.width() - textColumnX(rect) - 3 * padding;

    // A forward's copy runs inside its box.
    if (isForwardBox(index)) return std::max(80, std::min(width, FWD_MAX_W) - 2 * FWD_PAD_X);
    return width;
}

QFont UiMessageDelegate::contentFontFor(const QStyleOptionViewItem& option, bool isDeleted) const {
    QFont f = option.font;
    if (isDeleted) f.setItalic(true);
    return f;
}

MessageDocument::Style UiMessageDelegate::documentStyleFor(const QStyleOptionViewItem& option, bool isDeleted) const {
    const QColor text   = option.palette.text().color();
    const QColor accent = option.palette.highlight().color();
    auto mix = [](const QColor& a, const QColor& b, float t) {
        return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t, a.greenF() * (1 - t) + b.greenF() * t,
                                a.blueF() * (1 - t) + b.blueF() * t);
    };

    MessageDocument::Style s;
    s.font = contentFontFor(option, isDeleted);
    s.text = isDeleted ? QColor(114, 118, 125) : text;

    // Mention text is the text colour pulled towards the accent rather than
    // the accent outright: on a red accent, red on red does not read.
    s.mention     = accent;
    s.mentionText = mix(text, accent, 0.35f);

    // The themes define no link colour, and Qt's default blue does not read on
    // a dark background; two blues, picked by the background.
    s.link = option.palette.base().color().lightness() < 128 ? QColor(0, 168, 252) : QColor(0, 103, 224);
    s.dark = option.palette.base().color().lightness() < 128;

    QColor tint = text;
    tint.setAlpha(s.dark ? 14 : 12);
    s.codeBackground = tint;
    QColor border = text;
    border.setAlpha(40);
    s.codeBorder = border;
    QColor rule = text;
    rule.setAlpha(70);
    s.rule    = rule;
    s.spoiler = mix(option.palette.base().color(), text, 0.3f);
    return s;
}

UiMessageDelegate::UiMessageDelegate(QObject* parent) : QStyledItemDelegate(parent) {
    // A sticker is shaped as its picture is, which can arrive after it was laid out.
    // Compact's time column is as wide as the time format writes.
    connect(&DateTimeFormat::instance(), &DateTimeFormat::changed, this, [this] {
        if (compact_) ++settingsGeneration_;
    });
    connect(&synapsys::utils::ExpressionCatalog::instance(), &synapsys::utils::ExpressionCatalog::changed,
            this, [this] { ++picturesArrived_; });
}

UiMessageDelegate::MeasureKey UiMessageDelegate::measureKey(const QModelIndex& index, const QStyleOptionViewItem& option) const {
    MeasureKey k;
    const auto* model = qobject_cast<const UiMessageModel*>(index.model());
    const QString id = index.data(UiMessageModel::MessageIdRole).toString();
    k.row = index.data(UiMessageModel::RevisionRole).toULongLong();

    // A reflex's card names people and roles, and greys what this account may not press.
    const bool reflex = index.data(UiMessageModel::ReflexCardRole).isValid();
    if (model) {
        k.names = reflex ? model->textGeneration() : 0;
        k.account = model->accountGeneration();
    }
    if (reflex && heldRoles_) k.held = heldRoles_();

    k.catalog = synapsys::utils::ExpressionCatalog::instance().generation();
    k.pictures = picturesArrived_;
    k.settings = settingsGeneration_;
    k.rowWidth = option.rect.width();
    k.playing = !inlineMessage_.isEmpty() && id == inlineMessage_ ? inlineFile_ : -1;
    k.unfolded = !unfolded_.isEmpty() && unfolded_.contains(id);
    k.continues = continues(index);
    k.followed = continues(index.sibling(index.row() + 1, 0));
    k.font = option.font;
    return k;
}

UiMessageDelegate::Measure* UiMessageDelegate::measureAt(CachedLayout* layout, int width) {
    if (!layout) return nullptr;
    for (Measure& m : layout->measures)
        if (m.width == width) return &m;
    return nullptr;
}

UiMessageDelegate::CachedLayout* UiMessageDelegate::layoutAt(const QModelIndex& index, int width) const {
    const QString id = index.data(UiMessageModel::MessageIdRole).toString();
    CachedLayout* layout = id.isEmpty() ? uncached_.get() : m_layoutCache.object(id);
    if (!layout || layout->docWidth == width) return layout;

    // Laid out at this width before, and wrapped to another since, as a list measures at both: wrapped back.
    const Measure* m = measureAt(layout, width);
    if (!m) return nullptr;
    layout->built.doc->setTextWidth(std::max(1, width));
    layout->docWidth = width;
    layout->size = QSize(width, static_cast<int>(std::ceil(layout->built.doc->size().height())));
    layout->cardHeight = m->card.height;
    layout->reflexHeight = m->reflex.height;
    return layout;
}

void UiMessageDelegate::askRelayout(const QModelIndex& index) const {
    if (relayoutAsked_) return;
    relayoutAsked_ = true;

    // Later, never from inside the paint or the hit test that found it: the list lays out once for all of them.
    auto* self = const_cast<UiMessageDelegate*>(this);
    QMetaObject::invokeMethod(self, [self, at = QPersistentModelIndex(index)] {
        self->relayoutAsked_ = false;
        if (at.isValid()) emit self->sizeHintChanged(at);
    }, Qt::QueuedConnection);
}

UiMessageDelegate::CachedLayout* UiMessageDelegate::ensureContentLayout(const QModelIndex& index,
                                             const QStyleOptionViewItem& option, int availableWidth) const
{
    const QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
    const quint64 text = index.data(UiMessageModel::TextRevisionRole).toULongLong();
    const auto* model = qobject_cast<const UiMessageModel*>(index.model());

    const bool deleted = index.data(UiMessageModel::DeletedRole).toBool();
    const QString body = deleted ? tr("label.messageDeleted") : index.data(UiMessageModel::BodyRole).toString();
    const bool everyone = index.data(UiMessageModel::MentionEveryoneRole).toBool();

    // Kept by id for as long as the row is the same row with the same words; one with no id, or
    // from a model that keeps no revisions, is laid out afresh each time it is asked for.
    const bool cacheable = !messageId.isEmpty() && text != 0;
    CachedLayout* entry = cacheable ? m_layoutCache.object(messageId) : uncached_.get();

    // The document: rebuilt only when what it shows can have changed.
    const bool fresh = cacheable && documentStands(entry, index, option, body, deleted);

    // What it measured at this width before, to tell whether its height changed; and where its
    // name sat, which stays until the row is measured again, as the row is drawn until then.
    std::optional<std::array<int, 3>> before;
    int shift = 0;
    if (const Measure* was = measureAt(entry, availableWidth)) {
        shift = was->headShift;
        if (was->sized) before = std::array<int, 3>{ was->textHeight, was->card.height, was->reflex.height };
    }

    if (!fresh) {
        if (!entry || !cacheable) {
            entry = new CachedLayout;
            if (cacheable) m_layoutCache.insert(messageId, entry);
            else uncached_.reset(entry);
        }

        const MessageDocument::Style style = documentStyleFor(option, deleted);
        const MessageDocument::NameForId nameFor = [model](quint64 id) {
            return model ? model->nameForUserId(id) : QString();
        };
        const MessageDocument::NameForId channelFor = [model](quint64 id) {
            return model ? model->nameForChannelId(id) : QString();
        };

        MessageDocument::Roles roles;
        roles.name = [model](quint64 id) { return model ? model->nameForRoleId(id) : QString(); };
        roles.colour = [model](quint64 id) { return model ? model->colorForRoleId(id) : QColor(); };
        for (quint64 id : index.data(UiMessageModel::MentionRolesRole).value<QVector<quint64>>()) roles.pinging.insert(id);

        entry->built = deleted ? MessageDocument::buildPlain(body, style, availableWidth)
                               : MessageDocument::build(body, nameFor, everyone, style, availableWidth, channelFor, roles);

        // Compact: a plain first paragraph starts after the name; anything else has the name over it.
        entry->compact = compact_;
        entry->lead = 0;
        if (compact_ && leadsBesideName(entry->built.doc.get(), index)) {
            entry->lead = compactLead(index, option.font);
            QTextCursor first(entry->built.doc->firstBlock());
            QTextBlockFormat format = first.blockFormat();
            format.setTextIndent(entry->lead);
            first.setBlockFormat(format);
        }
        entry->style = style;
        entry->text = text;
        entry->body = body;
        entry->deleted = deleted;
        entry->everyone = everyone;
        entry->font = option.font;
        entry->ink = option.palette.text().color().rgba();
        entry->accent = option.palette.highlight().color().rgba();
        entry->base = option.palette.base().color().rgba();
        entry->namesInWords = !deleted && (body.contains(QLatin1String("<@")) || body.contains(QLatin1String("<#")));
        entry->emojiInWords = !deleted && body.contains(QLatin1String("<emoji:"));
        entry->names = entry->namesInWords && model ? model->textGeneration() : 0;
        entry->catalog = entry->emojiInWords ? synapsys::utils::ExpressionCatalog::instance().generation() : 0;
        entry->settings = deleted ? settingsGeneration_ : 0;
        entry->docWidth = availableWidth;
        entry->size = QSize(availableWidth, static_cast<int>(std::ceil(entry->built.doc->size().height())));
        entry->measures.clear();
    } else if (entry->docWidth != availableWidth) {
        // Another width: the same document, wrapped again.
        entry->built.doc->setTextWidth(std::max(1, availableWidth));
        entry->docWidth = availableWidth;
        entry->size = QSize(availableWidth, static_cast<int>(std::ceil(entry->built.doc->size().height())));
    }

    // Its card or reflex's part, laid out at this width once for the row as it is.
    const MeasureKey key = measureKey(index, option);
    Measure* m = measureAt(entry, availableWidth);
    if (!m || !(m->key == key)) {
        Measure next;
        next.width = availableWidth;
        next.key = key;
        next.headShift = shift;
        next.textHeight = entry->size.height();
        if (!deleted) next.card = cardGeometry(index, option.font, availableWidth);
        if (!deleted) next.reflex = layReflexPost(index, option.font, availableWidth);

        if (m) {
            *m = next;
        } else {
            entry->measures.prepend(next);
            if (entry->measures.size() > 3) entry->measures.removeLast();
            m = &entry->measures.first();
        }
    }

    // Grown or shrunk outside a layout, for a name, a role or a picture that changed: laid out again.
    if (before && !m->sized && !sizing_
        && *before != std::array<int, 3>{ m->textHeight, m->card.height, m->reflex.height })
        askRelayout(index);

    entry->cardHeight = m->card.height;
    entry->reflexHeight = m->reflex.height;
    return entry;
}

QPoint UiMessageDelegate::contentOrigin(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    constexpr int padding = 8;

    QFont boldFont = option.font;
    boldFont.setBold(true);
    const int x = textColumnX(option.rect);

    // No name above it: the text starts at the top.
    // A post's body starts in its card, under its author, title and cover.
    if (isPostCard(index)) return postGeometry(option.rect, index, option.font, nullptr).body;

    // A forward's copy starts inside its box, under the line saying where it came from.
    const ForwardFrame frame = forwardFrame(index, option.font);
    const QPoint inset = frame.head > 0 ? QPoint(FWD_PAD_X, frame.head) : QPoint();
    if (continues(index)) return QPoint(x, option.rect.top() + CONTINUED_PAD) + inset;
    const int replyHeight = replyStripRect(option.rect, index).isNull() ? 0 : REPLY_SPACE;

    // Compact: the first line beside the name, or the content under the name's own line.
    if (compact_) {
        const int top = option.rect.top() + CONTINUED_PAD + replyHeight;
        return QPoint(x, leadsInline(index) ? top : top + QFontMetrics(boldFont).height()) + inset;
    }
    return QPoint(x, option.rect.top() + padding + replyHeight + headShift(option, index) + QFontMetrics(boldFont).height() - kBodyTuck)
         + inset;
}

int UiMessageDelegate::headShift(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    if (compact_ || continues(index) || isPostCard(index) || index.data(UiMessageModel::DividerRole).toBool()) return 0;
    const int width = option.rect.width() > 0 ? availableContentWidth(option.rect, index) : 300;

    // As messageSizeHint() last worked it out with the row's height, at this width.
    const QString id = index.data(UiMessageModel::MessageIdRole).toString();
    const Measure* m = measureAt(id.isEmpty() ? uncached_.get() : m_layoutCache.object(id), width);
    return m ? m->headShift : 0;
}

bool UiMessageDelegate::continues(const QModelIndex& index) const {
    // Compact gives every message its time and name.
    return !compact_ && index.data(UiMessageModel::ContinuationRole).toBool();
}

int UiMessageDelegate::textColumnX(const QRect& rect) const {
    constexpr int padding       = 8;
    constexpr int avatarSize    = 40;
    constexpr int avatarSpacing = 12;
    constexpr int timeGap       = 8;

    if (compact_) return rect.left() + kMessageInset + padding + compactTimeWidth() + timeGap;
    return rect.left() + kMessageInset + padding + avatarSize + avatarSpacing;
}

QFont UiMessageDelegate::smallFontFor(const QFont& font) {
    QFont small = font;
    small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
    return small;
}

int UiMessageDelegate::compactTimeWidth() const {
    // As wide as the widest time this format writes.
    const QFontMetrics small(smallFontFor(lastFont_));
    const auto& format = DateTimeFormat::instance();
    return std::max(small.horizontalAdvance(format.formatTime(QTime(23, 59))),
                    small.horizontalAdvance(format.formatTime(QTime(10, 59))));
}

int UiMessageDelegate::compactLead(const QModelIndex& index, const QFont& font) const {
    // As paintMessage() lays the name's line out: the name, the badge, the marks, each with a gap after it.
    constexpr int gap = 10;
    QFont bold = font;
    bold.setBold(true);
    const QFontMetrics boldMetrics(bold);
    const QFontMetrics smallMetrics(smallFontFor(font));

    const int name = boldMetrics.horizontalAdvance(index.data(UiMessageModel::ShownNameRole).toString());
    int lead = name + gap;
    if (!index.data(UiMessageModel::ReflexRole).toString().isEmpty()) {
        QFont badgeFont = smallFontFor(font);
        badgeFont = synapsys::theme::textFont(synapsys::theme::Text::Badge, badgeFont);
        badgeFont.setBold(true);
        badgeFont.setLetterSpacing(QFont::PercentageSpacing, 104);
        lead = name + 8 + QFontMetrics(badgeFont).horizontalAdvance(tr("label.reflexBadge")) + 10 + gap;
    }

    const bool deleted = index.data(UiMessageModel::DeletedRole).toBool();
    if (index.data(UiMessageModel::EditedRole).toBool() && !deleted)
        lead += smallMetrics.horizontalAdvance(tr("label.editedIndicator")) + gap;
    if (index.data(UiMessageModel::PinnedRole).toBool() && !deleted)
        lead += smallMetrics.horizontalAdvance(tr("label.pinnedIndicator")) + gap;
    if (isForumSolution(index)) {
        QFont mark = smallFontFor(font);
        mark.setBold(true);
        lead += QFontMetrics(mark).horizontalAdvance(forumAnswers_ ? tr("label.acceptedAnswer") : tr("label.markedSolution")) + gap;
    }
    return lead;
}

bool UiMessageDelegate::leadsBesideName(const QTextDocument* doc, const QModelIndex& index) {
    // Not beside an answer's "only you see", nor a card or sticker with no words of its own.
    if (!doc || doc->isEmpty() || index.data(UiMessageModel::PrivateRole).toBool()) return false;
    if (index.data(UiMessageModel::StickerRole).toULongLong() != 0) return false;

    // A plain paragraph: not a list, a table, a quote, an alert, code or a heading.
    const QTextBlock first = doc->firstBlock();
    const QTextBlockFormat format = first.blockFormat();
    if (first.textList() || format.headingLevel() > 0 || format.leftMargin() > 0 || format.textIndent() > 0) return false;
    return !QTextCursor(first).currentTable();
}

bool UiMessageDelegate::leadsInline(const QModelIndex& index) const {
    if (!compact_) return false;
    const QString id = index.data(UiMessageModel::MessageIdRole).toString();
    const CachedLayout* entry = id.isEmpty() ? uncached_.get() : m_layoutCache.object(id);
    return entry && entry->compact && entry->lead > 0;
}

int UiMessageDelegate::headerBaseline(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    constexpr int padding = 8;
    QFont bold = option.font;
    bold.setBold(true);
    const QFontMetrics boldMetrics(bold);
    const int replyHeight = replyStripRect(option.rect, index).isNull() ? 0 : REPLY_SPACE;

    if (!compact_) return option.rect.top() + padding + replyHeight + headShift(option, index) + boldMetrics.capHeight();

    // Level with the first line beside it, or on a line of its own over the content.
    const int top = option.rect.top() + CONTINUED_PAD + replyHeight;
    if (leadsInline(index)) return top + QFontMetrics(option.font).ascent();
    return top + boldMetrics.ascent();
}

int UiMessageDelegate::bandsAboveHeight(const QModelIndex& index) const {
    const int welcome = showsWelcome(index) ? welcomeHeight(lastFont_) : 0;

    // A forum post's title heads its thread, not the day it was posted.
    const bool day = !index.data(UiMessageModel::DaySeparatorRole).toString().isEmpty() && !isForumOpening(index);
    return welcome + (day ? DAY_SEPARATOR : 0)
                   + (index.data(UiMessageModel::NewMessagesRole).toBool() ? NEW_MESSAGES_LINE : 0)
                   + forumHeadHeight(index, lastFont_, lastRowWidth_)
                   + blockedBandHeight(index);
}

// --- Messages from blocked people --------------------------------------------

namespace {
    constexpr int kDeviceLinePad = 10;   ///< Above and below a device line's words.
    constexpr int kBlockedGap = 4;       ///< Above and below the placeholder.
    constexpr int kBlockedButtonGap = 6; ///< Between the button and the placeholder's right edge.
    constexpr int kBlockedGlyph = 15;
}

int UiMessageDelegate::blockedState(const QModelIndex& index) {
    return index.data(UiMessageModel::BlockedRole).toInt();
}

int UiMessageDelegate::blockedBandHeight(const QModelIndex& index) const {
    using Blocked = UiMessageModel::Blocked;
    const int state = blockedState(index);
    if (state != static_cast<int>(Blocked::Folded) && state != static_cast<int>(Blocked::ShownHead)) return 0;

    // A line of the list's text with room around it, and never smaller than the button in it.
    const int line = QFontMetrics(lastFont_).height();
    return std::max(32, line + 14) + 2 * kBlockedGap;
}

QRect UiMessageDelegate::blockedBandRect(const QRect& row, const QModelIndex& index) const {
    const int height = blockedBandHeight(index);
    if (height == 0) return {};

    // Under whatever else heads the row, lined up with the messages' text.
    const int top = row.top() + bandsAboveHeight(index) - height + kBlockedGap;
    const int left = textColumnX(row);
    return QRect(left, top, std::max(0, row.right() - kMessageInset - left), height - 2 * kBlockedGap);
}

QRect UiMessageDelegate::blockedButtonRect(const QRect& band) const {
    const QFontMetrics fm(smallFontFor(lastFont_));
    const int width = std::max(fm.horizontalAdvance(tr("button.blockedShow")), fm.horizontalAdvance(tr("button.blockedHide"))) + 20;
    const int height = std::min(band.height() - 8, fm.height() + 10);
    return QRect(band.right() - kBlockedButtonGap - width, band.center().y() - height / 2, width, height);
}

void UiMessageDelegate::paintBlockedBand(QPainter* painter, const QRect& band, const QModelIndex& index) const {
    if (band.width() <= 0) return;

    const auto& colours = synapsys::theme::ThemeColors::instance();
    const QColor border = colours.color(QStringLiteral("border"));
    const QColor muted = colours.color(QStringLiteral("text-muted"));

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    // A dashed outline on the panel's own colour: something is here, and it is not a message.
    QPen dashed(border, 1, Qt::DashLine);
    painter->setPen(dashed);
    painter->setBrush(colours.surface(QStringLiteral("bg-elevated")));
    painter->drawRoundedRect(QRectF(band).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);

    const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
    const QRect glyph(band.left() + 10, band.center().y() - kBlockedGlyph / 2, kBlockedGlyph, kBlockedGlyph);
    painter->drawPixmap(glyph, synapsys::ui::iconPixmap(u"block", kBlockedGlyph, muted, ratio));

    const QRect button = blockedButtonRect(band);
    const bool open = blockedState(index) == static_cast<int>(UiMessageModel::Blocked::ShownHead);
    const int count = index.data(UiMessageModel::BlockedCountRole).toInt();

    const QFont font = lastFont_;
    painter->setFont(font);
    painter->setPen(muted);
    const QRect text(glyph.right() + 10, band.top(), std::max(0, button.left() - glyph.right() - 20), band.height());
    painter->drawText(text, Qt::AlignVCenter | Qt::AlignLeft,
                      QFontMetrics(font).elidedText(count == 1 ? tr("label.blockedMessageOne")
                                                               : tr("label.blockedMessagesMany").arg(count),
                                                    Qt::ElideRight, text.width()));

    painter->setPen(border);
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(QRectF(button).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    painter->setFont(smallFontFor(font));
    painter->setPen(colours.color(QStringLiteral("text-primary")));
    painter->drawText(button, Qt::AlignCenter, open ? tr("button.blockedHide") : tr("button.blockedShow"));

    painter->restore();
}

bool UiMessageDelegate::showsWelcome(const QModelIndex& index) const {
    return !welcomeChannel_.isEmpty() && index.isValid() && index.row() == 0;
}

void UiMessageDelegate::setWelcome(const QString& channelName, int line, synapsys::model::ChannelType type) {
    welcomeChannel_ = channelName;
    welcomeType_ = type;
    welcomeLine_ = std::clamp(line, 0, kWelcomeLines - 1);
}

namespace {
    /** @brief The welcome's badge, and the space around its parts. */
    constexpr int kWelcomeBadge  = 64;
    constexpr int kWelcomeGlyph  = 30;   ///< A kind's glyph in the badge, for all but text, whose '#' is typed.
    constexpr int kWelcomeMargin = 16;
    constexpr int kWelcomeTop    = 24;

    QFont welcomeHeadingFont(const QFont& font) {
        return synapsys::theme::textFont(synapsys::theme::Text::Display, font);
    }

    QFont welcomeLineFont(const QFont& font) {
        QFont f = font;
        f = synapsys::theme::textFont(synapsys::theme::Text::Body, f);
        return f;
    }
}

int UiMessageDelegate::welcomeHeight(const QFont& font) {
    // One line each: a channel's name is short, and the lines are.
    return kWelcomeTop + kWelcomeBadge + 14 + QFontMetrics(welcomeHeadingFont(font)).height()
         + 6 + QFontMetrics(welcomeLineFont(font)).height() + kWelcomeMargin;
}

void UiMessageDelegate::paintWelcome(QPainter* painter, const QRect& band, const QFont& font) const {
    if (welcomeChannel_.isEmpty()) return;

    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QFont headingFont = welcomeHeadingFont(font);
    const QFont lineFont = welcomeLineFont(font);
    QFont badgeFont = headingFont;
    badgeFont.setPointSizeF(font.pointSizeF() * 2.2);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    // In line with the pictures of the messages below it, where they are when nothing is being selected.
    const int x = band.left() + kMessageInset + 8;
    const int width = std::max(0, band.right() - x - kWelcomeMargin);
    int y = band.top() + kWelcomeTop;

    const QRect badge(x, y, kWelcomeBadge, kWelcomeBadge);
    painter->setPen(Qt::NoPen);
    painter->setBrush(colors.surface(QStringLiteral("hover-surface")));
    painter->drawEllipse(badge);

    // The channel's kind: its '#', or the glyph the channel list gives it.
    painter->setFont(badgeFont);
    painter->setPen(colors.color(QStringLiteral("text-bright")));
    if (welcomeType_ == synapsys::model::ChannelType::Text) {
        painter->drawText(badge, Qt::AlignCenter, QStringLiteral("#"));
    } else {
        const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        const QRect glyph(badge.center().x() - kWelcomeGlyph / 2 + 1, badge.center().y() - kWelcomeGlyph / 2 + 1,
                          kWelcomeGlyph, kWelcomeGlyph);
        painter->drawPixmap(glyph, ChannelItemDelegate::typeGlyph(welcomeType_, kWelcomeGlyph,
                                                                  colors.color(QStringLiteral("text-bright")), ratio));
    }
    y += kWelcomeBadge + 14;

    const QFontMetrics headingMetrics(headingFont);
    painter->setFont(headingFont);
    painter->drawText(QRect(x, y, width, headingMetrics.height()), Qt::AlignLeft | Qt::AlignVCenter,
                      headingMetrics.elidedText(tr("label.welcomeHeading").arg(welcomeChannel_), Qt::ElideRight, width));
    y += headingMetrics.height() + 6;

    const QFontMetrics lineMetrics(lineFont);
    painter->setFont(lineFont);
    painter->setPen(colors.color(QStringLiteral("text-muted")));
    painter->drawText(QRect(x, y, width, lineMetrics.height()), Qt::AlignLeft | Qt::AlignVCenter,
                      lineMetrics.elidedText(welcomeLine(), Qt::ElideRight, width));
    painter->restore();
}

QString UiMessageDelegate::welcomeLine() const {
    switch (welcomeLine_) {
        case 0:  return tr("label.welcomeLine1");
        case 1:  return tr("label.welcomeLine2");
        case 2:  return tr("label.welcomeLine3");
        case 3:  return tr("label.welcomeLine4");
        case 4:  return tr("label.welcomeLine5");
        case 5:  return tr("label.welcomeLine6");
        case 6:  return tr("label.welcomeLine7");
        case 7:  return tr("label.welcomeLine8");
        case 8:  return tr("label.welcomeLine9");
        default: return tr("label.welcomeLine10");
    }
}

QStyleOptionViewItem UiMessageDelegate::bodyOption(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    QStyleOptionViewItem body = option;
    body.rect.setTop(option.rect.top() + bandsAboveHeight(index));
    body.rect.setBottom(option.rect.bottom() - bandsBelowHeight(index));
    return body;
}

void UiMessageDelegate::paintDaySeparator(QPainter* painter, const QStyleOptionViewItem& option, const QString& label) const {
    const QRect band(option.rect.left(), option.rect.top(), option.rect.width(), DAY_SEPARATOR);

    QFont f = option.font;
    f.setBold(true);
    f = synapsys::theme::textFont(synapsys::theme::Text::Meta, f);
    const QFontMetrics fm(f);

    QColor text = option.palette.text().color();
    text.setAlpha(150);
    QColor line = option.palette.text().color();
    line.setAlpha(45);

    // A rule across the list with the day in a gap in the middle.
    const int textW = fm.horizontalAdvance(label);
    const int cx = band.center().x();
    const int y  = band.center().y() + 1;
    constexpr int gap = 10, inset = 14;

    painter->save();
    painter->setPen(QPen(line, 1));
    painter->drawLine(band.left() + inset, y, cx - textW / 2 - gap, y);
    painter->drawLine(cx + textW / 2 + gap, y, band.right() - inset, y);
    painter->setFont(f);
    painter->setPen(text);
    painter->drawText(QRect(cx - textW / 2 - 2, band.top(), textW + 4, band.height()), Qt::AlignCenter, label);
    painter->restore();
}

void UiMessageDelegate::paintNewMessagesLine(QPainter* painter, const QRect& band) const {
    const QColor red = synapsys::theme::ThemeColors::instance().color(QStringLiteral("danger"));
    const QString label = QCoreApplication::translate("UiMessageDelegate", "label.newMessagesLine");

    QFont f = lastFont_;
    f.setBold(true);
    f = synapsys::theme::textFont(synapsys::theme::Text::Meta, f);
    const QFontMetrics fm(f);

    // A red rule across the list, with a tag at its right-hand end.
    constexpr int inset = 14, padX = 6;
    const int y = band.center().y();
    const int tagW = fm.horizontalAdvance(label) + 2 * padX;
    const int tagH = fm.height() + 2;
    const QRect tag(band.right() - inset - tagW, y - tagH / 2, tagW, tagH);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(red, 1));
    painter->drawLine(band.left() + inset, y, tag.left(), y);
    painter->setPen(Qt::NoPen);
    painter->setBrush(red);
    painter->drawRoundedRect(tag, 3, 3);
    painter->setFont(f);
    painter->setPen(Qt::white);
    painter->drawText(tag, Qt::AlignCenter, label);
    painter->restore();
}

bool UiMessageDelegate::isClickableAt(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const {
    if (!index.isValid() || bulkModeActive_) return false;

    QStyleOptionViewItem option;
    option.rect = itemRect;
    option.rect.setTop(itemRect.top() + bandsAboveHeight(index));
    option.font = lastFont_;

    const int width = availableContentWidth(itemRect, index);
    CachedLayout* layout = layoutAt(index, width);
    if (!layout || !layout->built.doc) return false;

    if (imageAt(itemRect, index, pos) >= 0) return true;
    for (const ReactionChip& chip : reactionChipsOnScreen(itemRect, index))
        if (chip.rect.contains(pos)) return true;
    if (threadChipOnScreen(itemRect, index).contains(pos)) return true;
    if (cardHitAt(itemRect, index, pos).kind != CardHit::None) return true;
    if (reflexButtonAt(itemRect, index, pos) >= 0) return true;
    if (!reflexMenuAt(itemRect, index, pos).isNull()) return true;
    if (readAllOnScreen(itemRect, index).contains(pos)) return true;
    if (forwardLinkOnScreen(itemRect, index).contains(pos)) return true;
    if (sendLineRetryRect(itemRect, index).contains(pos)) return true;

    QRect picture;
    if (authorNameRect(option.rect.adjusted(0, 0, 0, -bandsBelowHeight(index)), index, lastFont_, &picture).contains(pos)
        || picture.contains(pos))
        return true;

    for (const FileCard& c : fileCardsOnScreen(itemRect, index))
        if (c.action.contains(pos) || c.poster.contains(pos)) return true;
    if (previewCardRect(itemRect, index).contains(pos)) return true;

    const QPointF local = pos - contentOrigin(option, index);
    if (!MessageDocument::linkAt(layout->built, local).href.isEmpty()) return true;
    if (MessageDocument::spoilerAt(layout->built, local) >= 0) return true;
    return canEdit(index) && MessageDocument::taskAt(layout->built, local) >= 0;
}

quint64 UiMessageDelegate::hoverKey(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const {
    if (!index.isValid() || bulkModeActive_) return 0;

    // Every part of the row drawn otherwise under the pointer, where paint() tests for it.
    QStyleOptionViewItem row;
    row.rect = itemRect;
    row.font = lastFont_;
    const QStyleOptionViewItem body = bodyOption(row, index);
    QVector<QRect> parts{ deleteButtonRect(body.rect, index), editButtonRect(body.rect, index), pinButtonRect(body.rect, index),
                          threadButtonRect(body.rect, index), reactButtonRect(body.rect, index), replyButtonRect(body.rect, index),
                          replyStripRect(body.rect, index), privateDismissRect(body, index), previewCardRect(itemRect, index),
                          threadChipOnScreen(itemRect, index), readAllOnScreen(itemRect, index),
                          forwardLinkOnScreen(itemRect, index) };
    for (const QRect& box : imageBoxes(itemRect, index)) parts << box << gifStarRect(box);
    for (const FileCard& c : fileCardsOnScreen(itemRect, index)) parts << c.card << c.action << c.poster;
    for (const ReactionChip& chip : reactionChipsOnScreen(itemRect, index)) parts << chip.rect;

    QStyleOptionViewItem content = row;
    content.rect.setTop(itemRect.top() + bandsAboveHeight(index));
    const int width = availableContentWidth(itemRect, index);
    if (const Measure* m = measureAt(layoutAt(index, width), width)) {
        const QPoint origin = contentOrigin(content, index);
        for (const QRect& r : m->card.options) parts << r.translated(origin);
        parts << m->card.fill.translated(origin) << m->card.answers.translated(origin);

        const QPoint reflex = origin + QPoint(0, reflexTop(layoutAt(index, width), index));
        parts << m->reflex.menu.translated(reflex);
        for (const QRect& r : m->reflex.buttons) parts << r.translated(reflex);
    }

    // Which of them it is in, as one number.
    quint64 key = 1469598103934665603ull ^ static_cast<quint64>(parts.size());
    for (int i = 0; i < parts.size(); ++i)
        if (!parts[i].isNull() && parts[i].contains(pos)) key = (key ^ static_cast<quint64>(i + 1)) * 1099511628211ull;
    return key;
}

bool UiMessageDelegate::hoverChanged(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const {
    const quint64 key = hoverKey(itemRect, index, pos);
    const bool changed = QPersistentModelIndex(index) != lastHoverIndex_ || key != lastHoverKey_;
    lastHoverIndex_ = index;
    lastHoverKey_ = key;
    return changed;
}

void UiMessageDelegate::noteAvatar(const QRect& rect, const QString& base64) const {
    // Only a GIF plays; anything else is drawn once.
    if (paintingId_.isEmpty() || !base64.startsWith(QLatin1String("R0lGOD"))) return;
    if (movingAvatars_.size() > 1000) movingAvatars_.clear();
    movingAvatars_[paintingId_].append(rect.translated(-paintingOrigin_));
}

void UiMessageDelegate::repaintMoving(QAbstractItemView* view, Motion kind) const {
    if (!view) return;
    const auto* model = qobject_cast<const UiMessageModel*>(view->model());
    if (!model) {
        view->viewport()->update();
        return;
    }

    // Each row where it was last drawn, as far as the row is still in view; one scrolled away
    // is let go, and recorded again when it is drawn.
    const QRect visible = view->viewport()->rect();
    QRegion region;
    const auto rowRect = [&](const QString& id) {
        const int row = model->rowForMessageId(id);
        return row < 0 ? QRect() : view->visualRect(model->index(row));
    };

    if (kind == Motion::Avatars) {
        for (auto it = movingAvatars_.begin(); it != movingAvatars_.end();) {
            const QRect at = rowRect(it.key());
            if (!at.intersects(visible)) { it = movingAvatars_.erase(it); continue; }
            for (const QRect& r : std::as_const(it.value())) region += r.translated(at.topLeft());
            ++it;
        }
    } else {
        for (auto it = movingEmoji_.begin(); it != movingEmoji_.end();) {
            const QRect at = rowRect(*it);
            if (!at.intersects(visible)) { it = movingEmoji_.erase(it); continue; }
            region += at;
            ++it;
        }
    }

    if (!region.isEmpty()) view->viewport()->update(region);
}

QString UiMessageDelegate::reactionKeyAt(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const {
    for (const ReactionChip& chip : reactionChipsOnScreen(itemRect, index))
        if (chip.rect.contains(pos)) return chip.key;
    return {};
}

namespace {
    /**
     * @brief A person as a tooltip names them: the name they chose, and the username nobody else can wear.
     * @param model Where the names are known.
     * @param userId Whom.
     * @return "Name (@username)", "@username" when the two are one, or what the model calls them without a username.
     */
    QString personTip(const UiMessageModel& model, quint64 userId) {
        const QString username = model.usernameForUserId(userId);
        const QString shown = model.nameForUserId(userId);
        if (username.isEmpty()) return shown;
        if (shown.isEmpty() || shown == username) return QLatin1Char('@') + username;
        return QStringLiteral("%1 (@%2)").arg(shown, username);
    }
}

bool UiMessageDelegate::helpEvent(QHelpEvent* event, QAbstractItemView* view,
                                  const QStyleOptionViewItem& row, const QModelIndex& index)
{
    // An answer's vote button says what it does; one's own, that it is.
    if (event->type() == QEvent::ToolTip && isAnswer(index)) {
        const QRect card = answerCardRect(row.rect, index);
        const QRect column(card.left(), card.top(), kVoteInset + 32 + 6, card.height());
        if (column.contains(event->pos())) {
            const bool own = voteButtonRect(row.rect, index).isNull();
            const QString words = own ? tr("tooltip.ownAnswer")
                                : index.data(UiMessageModel::AnswerVotedRole).toBool() ? tr("tooltip.unvoteAnswer") : tr("tooltip.voteAnswer");
            QToolTip::showText(event->globalPos(), words, view);
            return true;
        }
    }
    // Why a message to a linked server's person was not sent, on its line (17g-2b).
    if (event->type() == QEvent::ToolTip && sendLineOf(index).kind == SendLineKind::NotSent) {
        const int band = sendLineHeight(index);
        if (QRect(row.rect.left(), row.rect.bottom() + 1 - band, row.rect.width(), band).contains(event->pos())) {
            const QString why = sendLineOf(index).error;
            QToolTip::showText(event->globalPos(), synapsys::ui::plainToolTip(why.isEmpty() ? tr("tooltip.notSent") : why), view);
            return true;
        }
    }
    if (event->type() == QEvent::ToolTip && forumMenuRect(row.rect, index).contains(event->pos())) {
        QToolTip::showText(event->globalPos(), tr("tooltip.moderatePost"), view);
        return true;
    }
    const QStyleOptionViewItem rowOption = answerOption(row, index);

    const QStyleOptionViewItem option = bodyOption(rowOption, index);
    const int blocked = blockedState(index);
    if (blocked == static_cast<int>(UiMessageModel::Blocked::Gone) || blocked == static_cast<int>(UiMessageModel::Blocked::Folded))
        return false;

    // A picture from a linked server's person (17g-3b): its size and which server pushed it, as a file card says.
    if (event->type() == QEvent::ToolTip && remoteAuthor_) {
        const std::optional<RemoteAuthor> pusher = remoteAuthor_(index.data(UiMessageModel::UserIdRole).toULongLong());
        // A hub's files are its host's, not pushed by the author's server (17g-6b): no such line there.
        const int image = pusher && !pusher->hub && !pusher->server.isEmpty() ? imageAt(rowOption.rect, index, event->pos()) : -1;
        const auto images = index.data(UiMessageModel::AttachmentsRole).value<QVector<Attachment>>();
        if (image >= 0 && image < images.size()) {
            QToolTip::showText(event->globalPos(),
                               synapsys::ui::plainToolTip(tr("label.filePushedBy").arg(FileGlyph::sizeText(images.at(image).bytes), pusher->server)),
                               view);
            return true;
        }
    }

    if (event && index.isValid() && !bulkModeActive_) {
        // The hover bar's buttons are icons alone: each says what it does.
        const QPoint at = event->pos();
        QString action;
        if (replyButtonRect(option.rect, index).contains(at))       action = tr("tooltip.replyMessage");
        else if (pinButtonRect(option.rect, index).contains(at))
            action = index.data(UiMessageModel::PinnedRole).toBool() ? tr("tooltip.unpinMessage") : tr("tooltip.pinMessage");
        else if (editButtonRect(option.rect, index).contains(at))   action = tr("tooltip.editMessage");
        else if (reactButtonRect(option.rect, index).contains(at))  action = tr("tooltip.addReaction");
        else if (threadButtonRect(option.rect, index).contains(at))
            action = hubContext_ ? tr("tooltip.hubReplyInThread")
                   : index.data(UiMessageModel::ThreadIdRole).toString().isEmpty() ? tr("tooltip.startThread") : tr("tooltip.openThread");
        else if (deleteButtonRect(option.rect, index).contains(at))
            action = hubContext_ && index.data(UiMessageModel::UsernameRole).toString() != currentUsername_ ? tr("tooltip.hubRemovePost")
                                                                                                            : tr("tooltip.deleteMessage");
        else if (forwardButtonRect(option.rect, index).contains(at)) action = tr("tooltip.forwardNote");
        else if (moreButtonRect(option.rect, index).contains(at))   action = tr("tooltip.moreActions");
        else if (calendarButtonRect(option.rect, index).contains(at)) action = tr("tooltip.noteToCalendar");

        if (!action.isEmpty()) {
            QToolTip::showText(event->globalPos(), action, view);
            return true;
        }

        // The name it was written under says whose username that is: a display name is anyone's to pick.
        if (authorNameRect(option.rect, index, option.font).contains(at)) {
            const QString username = index.data(UiMessageModel::UsernameRole).toString();
            QToolTip::showText(event->globalPos(), synapsys::ui::plainToolTip(username), view);
            return true;
        }

        // An option of a poll that shows its voters says who chose it.
        if (const CardHit hit = cardHitAt(rowOption.rect, index, at); hit.kind == CardHit::Option) {
            const QJsonObject state = index.data(UiMessageModel::CardRole).toJsonObject()["state"].toObject();
            const QJsonArray voters = state["picks"].toArray().at(hit.option).toArray();
            if (state["showVoters"].toBool() && !voters.isEmpty()) {
                const auto* model = qobject_cast<const UiMessageModel*>(index.model());
                QStringList names;
                for (const QJsonValue& v : voters) {
                    if (names.size() == 10) break;
                    names << (model ? personTip(*model, v.toString().toULongLong()) : v.toString());
                }

                const int count = state["counts"].toArray().at(hit.option).toInt();
                QString tip = names.join(QStringLiteral(", "));
                if (count > names.size()) tip = tr("tooltip.votedMany").arg(tip, QString::number(count - names.size()));
                QToolTip::showText(event->globalPos(), synapsys::ui::plainToolTip(tip), view);
                return true;
            }
        }

        // A reaction says who chose it.
        for (const ReactionChip& chip : reactionChipsOnScreen(rowOption.rect, index)) {
            if (!chip.rect.contains(at)) continue;
            if (chip.key.isEmpty()) {
                QToolTip::showText(event->globalPos(), tr("tooltip.addReaction"), view);
                return true;
            }

            const auto* model = qobject_cast<const UiMessageModel*>(index.model());
            QString with = chip.key;
            if (const quint64 custom = synapsys::model::expressions::customReactionId(chip.key))
                if (const auto e = synapsys::utils::ExpressionCatalog::instance().byId(custom)) with = QLatin1Char(':') + e->name + QLatin1Char(':');
            QStringList names;
            for (const auto& r : index.data(UiMessageModel::ReactionsRole).value<QVector<synapsys::model::Reaction>>()) {
                if (r.key != chip.key) continue;
                // A hub's count says how many, not who (17g-5).
                if (r.count > 0) {
                    QToolTip::showText(event->globalPos(), synapsys::ui::plainToolTip(tr("tooltip.reactedCount").arg(QString::number(r.count), with)),
                                       view);
                    return true;
                }
                for (quint64 id : r.users) names << (model ? personTip(*model, id) : QString::number(id));
            }

            const int shown = std::min<int>(3, names.size());
            const QString who = names.mid(0, shown).join(QStringLiteral(", "));
            const QString tip = names.size() > shown ? tr("tooltip.reactedMany").arg(who, QString::number(names.size() - shown), with)
                                                     : tr("tooltip.reactedFew").arg(who, with);
            QToolTip::showText(event->globalPos(), synapsys::ui::plainToolTip(tip), view);
            return true;
        }

        const int star = gifStarAt(rowOption.rect, index, event->pos());
        if (star >= 0) {
            const auto attachments = index.data(UiMessageModel::AttachmentsRole).value<QVector<Attachment>>();
            QToolTip::showText(event->globalPos(), isGifStarred(attachments[star]) ? tr("tooltip.unfavoriteGif")
                                                                                   : tr("tooltip.favoriteGif"), view);
            return true;
        }

        const auto cards = fileCardsOnScreen(rowOption.rect, index);
        for (int i = 0; i < cards.size(); ++i) {
            if (!cards[i].card.contains(event->pos())) continue;
            const auto files = index.data(UiMessageModel::FilesRole).value<QVector<FileAttachment>>();
            if (i >= files.size()) break;

            QString tip = files[i].name;
            if (cards[i].action.contains(event->pos())) {
                tip = AttachmentFiles::instance().statusFor(files[i], isDmContext_).savedPath.isEmpty()
                    ? tr("tooltip.saveFile") : tr("tooltip.showInFolder");
            } else if (cards[i].poster.contains(event->pos())) {
                tip = files[i].kind == FileAttachment::Kind::Audio ? tr("tooltip.playSound") : tr("tooltip.playVideo");
            }

            QToolTip::showText(event->globalPos(), synapsys::ui::plainToolTip(tip), view);
            return true;
        }

        if (previewCardRect(rowOption.rect, index).contains(event->pos())) {
            QToolTip::showText(event->globalPos(), synapsys::ui::plainToolTip(
                index.data(UiMessageModel::LinkPreviewRole).toMap().value(QStringLiteral("url")).toString()), view);
            return true;
        }

        CachedLayout* layout = ensureContentLayout(index, option, availableContentWidth(option.rect, index));
        const auto link = MessageDocument::linkAt(layout->built, event->pos() - contentOrigin(option, index));
        if (link.href.startsWith(QLatin1String(MessageDocument::kUserLinkScheme))) {
            // A mention shows the name its person chose, which anyone could
            // choose; the username behind it is theirs alone.
            const auto* model = qobject_cast<const UiMessageModel*>(index.model());
            const quint64 id = link.href.mid(int(qstrlen(MessageDocument::kUserLinkScheme))).toULongLong();
            const QString tip = model ? personTip(*model, id) : QString();
            if (!tip.isEmpty()) {
                QToolTip::showText(event->globalPos(), synapsys::ui::plainToolTip(tip), view);
                return true;
            }
        } else if (!link.href.isEmpty()) {
            // A channel link's address means nothing to a person; its name says it all.
            const bool channel = link.href.startsWith(QLatin1String(MessageDocument::kChannelLinkScheme));
            // The address is the author's text: shown as it is, never as markup.
            QToolTip::showText(event->globalPos(), channel ? tr("tooltip.openChannel") : synapsys::ui::plainToolTip(link.href), view);
            return true;
        }
    }
    return QStyledItemDelegate::helpEvent(event, view, option, index);
}

void UiMessageDelegate::paintInvocation(QPainter* painter, const QStyleOptionViewItem& option, const QRect& strip,
                                        const QVariantMap& invocation) const {
    // "Ada used /8ball · question: …", the names as they are now, quieter than the message.
    QFont smallFont = option.font;
    smallFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, smallFont);
    const QFontMetrics fm(smallFont);
    const auto& colors = synapsys::theme::ThemeColors::instance();

    const QString name = invocation.value(QStringLiteral("name")).toString();
    // An action by its label, in quotes; a command as it is typed.
    const bool action = invocation.value(QStringLiteral("kind")).toString() == QLatin1String("action");
    const QString used = action ? tr("label.invocationAction").arg(invocation.value(QStringLiteral("used")).toString())
                                : invocation.value(QStringLiteral("used")).toString();
    const QString args = invocation.value(QStringLiteral("args")).toString();
    const QString verb = action ? tr("label.invocationPicked") : tr("label.invocationUsed");

    painter->save();
    painter->setFont(smallFont);
    const int baseline = strip.center().y() + fm.ascent() / 2 - 1;
    int x = strip.left();

    // Across the row, not only the strip a reply's preview keeps to.
    const int right = option.rect.right() - kMessageInset - 8;
    const auto draw = [&](const QString& text, const QColor& colour) {
        const QString shown = fm.elidedText(text, Qt::ElideRight, std::max(0, right - x));
        painter->setPen(colour);
        painter->drawText(x, baseline, shown);
        x += fm.horizontalAdvance(shown);
    };
    const QColor strong = colors.color(QStringLiteral("text-primary"));
    const QColor quiet = colors.color(QStringLiteral("text-muted"));
    draw(name, strong);
    draw(QLatin1Char(' ') + verb + QLatin1Char(' '), quiet);
    draw(used, strong);
    if (!args.isEmpty()) draw(QStringLiteral(" · ") + args, quiet);
    painter->restore();
}

QRect UiMessageDelegate::privateDismissRect(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    if (!index.data(UiMessageModel::PrivateRole).toBool() || continues(index)) return {};

    // On the name's line, at its far end, as paintMessage() lays the line out.
    constexpr int padding = 8;
    QFont smallFont = option.font;
    smallFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, smallFont);   // 10 pt beside the 12 pt text, at any text size
    const QFontMetrics fm(smallFont);
    QFont boldFont = option.font;
    boldFont.setBold(true);
    const int replyHeight = hasTopStrip(index) ? REPLY_SPACE : 0;
    const int baseline = option.rect.top() + padding + replyHeight + headShift(option, index) + QFontMetrics(boldFont).capHeight();
    const int width = fm.horizontalAdvance(tr("button.dismiss")) + 8;
    return QRect(option.rect.right() - kMessageInset - padding - width, baseline - fm.ascent() - 2, width, fm.height() + 4);
}

void UiMessageDelegate::paintReplyStrip(QPainter* painter, const QStyleOptionViewItem& option, const QRect& strip,
                                        int avatarCentreX, const QVariantMap& preview) const
{
    const QColor text = option.palette.text().color();
    QColor muted = text;
    muted.setAlpha(150);
    QColor line = text;
    line.setAlpha(70);

    const bool hovered = strip.contains(hoveredPos_);
    const int midY = strip.center().y();

    // An elbow: up out of the avatar column, then across to the
    // parent's name, so the eye follows it back to what is being answered.
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    QPainterPath elbow;
    elbow.moveTo(avatarCentreX, strip.top() + REPLY_SPACE + 2);
    elbow.lineTo(avatarCentreX, midY + 6);
    elbow.quadTo(avatarCentreX, midY, avatarCentreX + 6, midY);
    elbow.lineTo(strip.left() - 6, midY);

    painter->setPen(QPen(line, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(elbow);
    painter->restore();

    QFont smallFont = option.font;
    smallFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, smallFont);
    QFont smallBold = smallFont;
    smallBold.setBold(true);
    QFont smallItalic = smallFont;
    smallItalic.setItalic(true);

    const QString state = preview.value(QStringLiteral("state")).toString();
    int x = strip.left();

    if (state != QLatin1String("ready")) {
        painter->setFont(smallItalic);
        painter->setPen(muted);
        const QString label = state == QLatin1String("deleted") ? tr("label.replyParentDeleted")
                            : state == QLatin1String("blocked") ? tr("label.replyParentBlocked")
                                                                : tr("label.replyParentLoading");
        painter->drawText(QRect(x, strip.top(), strip.width(), strip.height()), Qt::AlignVCenter | Qt::AlignLeft, label);
        return;
    }

    constexpr int miniAvatar = 16;
    const QString author = preview.value(QStringLiteral("author")).toString();
    const QString avatarB64 = preview.value(QStringLiteral("avatar")).toString();
    const QString authorName = preview.value(QStringLiteral("username")).toString();
    {
        // Their picture, or the one made for them.
        const QRect mini(x, midY - miniAvatar / 2, miniAvatar, miniAvatar);
        painter->drawPixmap(mini, synapsys::ui::avatar::of(authorName.isEmpty() ? author : authorName, avatarB64, miniAvatar));
        if (!avatarB64.isEmpty()) noteAvatar(mini, avatarB64);
    }

    x += miniAvatar + 6;

    painter->setFont(smallBold);
    painter->setPen(hovered ? text : muted);
    const QFontMetrics boldMetrics(smallBold);
    const QString shownAuthor = boldMetrics.elidedText(author, Qt::ElideRight, strip.width() / 3);
    painter->drawText(QRect(x, strip.top(), strip.right() - x, strip.height()), Qt::AlignVCenter | Qt::AlignLeft, shownAuthor);
    x += boldMetrics.horizontalAdvance(shownAuthor) + 6;

    painter->setFont(smallFont);
    const QFontMetrics metrics(smallFont);

    // A parent that now lives in another channel says which, in the same
    // pill a channel link in a message gets, so it reads as a link to it.
    const QString channel = preview.value(QStringLiteral("channel")).toString();
    if (!channel.isEmpty()) {
        const MessageDocument::Style pillStyle = documentStyleFor(option, false);
        QFont pillFont = smallFont;
        pillFont.setWeight(QFont::DemiBold);
        const QFontMetrics pillMetrics(pillFont);
        const QString label = pillMetrics.elidedText(QStringLiteral("#") + channel, Qt::ElideRight, strip.width() / 4);
        const int chipW = pillMetrics.horizontalAdvance(label) + 10;
        const int chipH = pillMetrics.height() + 2;
        const QRect chip(x, midY - chipH / 2, chipW, chipH);

        QColor pill = pillStyle.mention;
        pill.setAlpha(pillStyle.dark ? 105 : 60);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(pill);
        painter->drawRoundedRect(chip, 4, 4);
        painter->setFont(pillFont);
        painter->setPen(pillStyle.mentionText);
        painter->drawText(chip, Qt::AlignCenter, label);
        painter->restore();
        painter->setFont(smallFont);
        x += chipW + 6;
    }

    painter->setPen(hovered ? text : muted);
    const QString excerpt = metrics.elidedText(preview.value(QStringLiteral("excerpt")).toString(),
                                               Qt::ElideRight, std::max(0, strip.right() - x));
    painter->drawText(QRect(x, strip.top(), strip.right() - x, strip.height()), Qt::AlignVCenter | Qt::AlignLeft, excerpt);
}

// --- Images ---

QVector<UiMessageDelegate::ImageCell> UiMessageDelegate::layoutImages(const QVector<Attachment>& attachments,
                                                                      int available, int* height) {
    QVector<ImageCell> cells;
    *height = 0;
    if (attachments.isEmpty()) return cells;

    const int maxW = std::max(60, std::min(available, IMAGE_MAX_W));

    // One image keeps its shape, shrunk to fit but never blown up.
    if (attachments.size() == 1) {
        const QSize natural(attachments[0].width, attachments[0].height);
        QSize fit = natural;
        if (fit.width() > maxW || fit.height() > IMAGE_MAX_H)
            fit = natural.scaled(maxW, IMAGE_MAX_H, Qt::KeepAspectRatio);
        fit = fit.expandedTo(QSize(1, 1));
        cells.append({ QRect(QPoint(0, 0), fit), fit });
        *height = fit.height();
        return cells;
    }

    // Several share a grid of squares, each cropped to fill its own.
    const int n = static_cast<int>(attachments.size());
    const int cols = (n == 2 || n == 4) ? 2 : 3;
    const int cell = (maxW - IMAGE_SPACING * (cols - 1)) / cols;
    for (int i = 0; i < n; ++i) {
        const QRect r((i % cols) * (cell + IMAGE_SPACING), (i / cols) * (cell + IMAGE_SPACING), cell, cell);
        const QSize draw = QSize(attachments[i].width, attachments[i].height)
                               .scaled(cell, cell, Qt::KeepAspectRatioByExpanding).expandedTo(QSize(cell, cell));
        cells.append({ r, draw });
    }

    const int rows = (n + cols - 1) / cols;
    *height = rows * cell + (rows - 1) * IMAGE_SPACING;
    return cells;
}

int UiMessageDelegate::textHeight(const CachedLayout* layout, const QModelIndex& index) const {
    // A card is all a card's message says.
    if (layout && layout->cardHeight > 0) return layout->cardHeight;

    // A reflex's post: its words, then its card and buttons.
    if (layout && layout->reflexHeight > 0) return reflexTop(layout, index) + layout->reflexHeight;

    // A long post shows its start, and "Read all".
    if (isFolded(index, layout)) return POST_FOLD;

    // A sticker is all a sticker message says, as tall as its picture is at the sticker's size.
    if (const quint64 sticker = index.data(UiMessageModel::StickerRole).toULongLong();
        sticker != 0 && !index.data(UiMessageModel::DeletedRole).toBool()) {
        const QSize visible = synapsys::utils::ExpressionCatalog::instance().visibleSize(sticker);
        return visible.isEmpty() ? STICKER_SIZE : visible.scaled(STICKER_SIZE, STICKER_SIZE, Qt::KeepAspectRatio).height();
    }

    // A message that is only pictures or files has no line of text above them.
    if (index.data(UiMessageModel::BodyRole).toString().trimmed().isEmpty()
        && !index.data(UiMessageModel::DeletedRole).toBool()
        && (!index.data(UiMessageModel::AttachmentsRole).value<QVector<Attachment>>().isEmpty()
            || !index.data(UiMessageModel::FilesRole).value<QVector<FileAttachment>>().isEmpty()))
        return 0;
    return layout ? layout->size.height() : 0;
}

QPoint UiMessageDelegate::imagesOrigin(const QStyleOptionViewItem& option, const QModelIndex& index,
                                       const CachedLayout* layout) const {
    const int th = textHeight(layout, index);
    return contentOrigin(option, index) + QPoint(0, th > 0 ? th + IMAGE_GAP : 2);
}

QVector<QRect> UiMessageDelegate::imageBoxes(const QRect& itemRect, const QModelIndex& index) const {
    if (!index.isValid() || bulkModeActive_ || index.data(UiMessageModel::DeletedRole).toBool()) return {};
    const auto attachments = index.data(UiMessageModel::AttachmentsRole).value<QVector<Attachment>>();
    if (attachments.isEmpty()) return {};

    QStyleOptionViewItem option;
    option.rect = itemRect;
    option.rect.setTop(itemRect.top() + bandsAboveHeight(index));
    option.font = lastFont_;
    const int width = availableContentWidth(itemRect, index);
    const CachedLayout* layout = layoutAt(index, width);
    if (!layout) return {};

    int height = 0;
    QVector<QRect> boxes;
    const QPoint origin = imagesOrigin(option, index, layout);
    for (const ImageCell& cell : layoutImages(attachments, width, &height)) boxes.append(cell.rect.translated(origin));
    return boxes;
}

int UiMessageDelegate::imageAt(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const {
    const auto boxes = imageBoxes(itemRect, index);
    for (int i = 0; i < boxes.size(); ++i)
        if (boxes[i].contains(pos)) return i;
    return -1;
}

QRect UiMessageDelegate::gifStarRect(const QRect& box) {
    return QRect(box.right() - 30, box.top() + 6, 24, 24);
}

bool UiMessageDelegate::offersGifStar(const Attachment& a, const QRect& box) const {
    // Only a GIF, only once it is here to be kept, and only where there is
    // room for the star without covering the picture.
    return a.type == QLatin1String("gif") && box.width() >= 60 && box.height() >= 40
        && synapsys::network::GifFavorites::instance().isOpen()
        && !AttachmentImages::instance().fileFor(a).isEmpty();
}

bool UiMessageDelegate::isGifStarred(const Attachment& a) const {
    auto it = gifHashes_.constFind(a.id);
    if (it == gifHashes_.constEnd()) {
        const QByteArray file = AttachmentImages::instance().fileFor(a);
        if (file.isEmpty()) return false;
        it = gifHashes_.insert(a.id, synapsys::network::GifFavorites::hashOf(file));
    }
    return synapsys::network::GifFavorites::instance().contains(it.value());
}

int UiMessageDelegate::gifStarAt(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const {
    const auto boxes = imageBoxes(itemRect, index);
    if (boxes.isEmpty()) return -1;

    const auto attachments = index.data(UiMessageModel::AttachmentsRole).value<QVector<Attachment>>();
    for (int i = 0; i < boxes.size() && i < attachments.size(); ++i)
        if (gifStarRect(boxes[i]).contains(pos) && offersGifStar(attachments[i], boxes[i])) return i;
    return -1;
}

void UiMessageDelegate::paintImages(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                                    const CachedLayout* layout) const {
    if (index.data(UiMessageModel::DeletedRole).toBool()) return;
    const auto attachments = index.data(UiMessageModel::AttachmentsRole).value<QVector<Attachment>>();
    if (attachments.isEmpty()) return;

    int height = 0;
    const auto cells = layoutImages(attachments, availableContentWidth(option.rect, index), &height);
    const QPoint origin = imagesOrigin(option, index, layout);
    const QColor text = option.palette.text().color();

    for (int i = 0; i < cells.size(); ++i) {
        const QRect box = cells[i].rect.translated(origin);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(box), 6, 6);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter->setClipPath(clip);

        const auto frame = AttachmentImages::instance().frameFor(attachments[i], cells[i].drawSize, isDmContext_);
        if (frame.state == AttachmentImages::State::Ready) {
            QRect target(QPoint(0, 0), cells[i].drawSize);
            target.moveCenter(box.center());
            painter->drawPixmap(target, frame.pixmap);

            // A GIF being pointed at offers its star, as in the picker.
            if (index == hoveredIndex_ && !bulkModeActive_ && box.contains(hoveredPos_)
                && offersGifStar(attachments[i], box)) {
                const QRectF star = gifStarRect(box);
                const bool starred = isGifStarred(attachments[i]);
                const QColor gold(250, 190, 40);

                painter->setPen(Qt::NoPen);
                painter->setBrush(QColor(0, 0, 0, star.contains(hoveredPos_) ? 170 : 120));
                painter->drawEllipse(star);
                painter->setBrush(starred ? gold : QColor(Qt::transparent));
                painter->setPen(QPen(starred ? gold : QColor(Qt::white), 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));

                QPolygonF shape;
                const QRectF inner = star.adjusted(5, 5, -5, -5);
                for (int k = 0; k < 10; ++k) {
                    const qreal a = -M_PI / 2 + k * M_PI / 5;
                    const qreal radius = (k % 2 == 0 ? 0.5 : 0.225) * inner.width();
                    shape << inner.center() + QPointF(std::cos(a) * radius, std::sin(a) * radius);
                }

                painter->drawPolygon(shape);
            }
        } else {
            // Its own size already, so nothing moves when it arrives: a quiet
            // box with a picture sign, struck through if it will not come.
            QColor fill = text;
            fill.setAlpha(18);
            painter->fillRect(box, fill);

            QColor ink = text;
            ink.setAlpha(90);
            painter->setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->setBrush(Qt::NoBrush);
            const QRectF sign(box.center().x() - 13, box.center().y() - 10, 26, 20);
            if (box.width() > 40 && box.height() > 32) {
                painter->drawRoundedRect(sign, 3, 3);
                painter->drawEllipse(QPointF(sign.left() + 8, sign.top() + 6.5), 2.2, 2.2);
                QPainterPath hills;
                hills.moveTo(sign.left() + 3, sign.bottom() - 3);
                hills.lineTo(sign.left() + 11, sign.top() + 10);
                hills.lineTo(sign.left() + 16, sign.bottom() - 7);
                hills.lineTo(sign.left() + 19, sign.bottom() - 10);
                hills.lineTo(sign.right() - 3, sign.bottom() - 3);
                painter->drawPath(hills);
                if (frame.state == AttachmentImages::State::Failed)
                    painter->drawLine(sign.bottomLeft() + QPointF(-3, 3), sign.topRight() + QPointF(3, -3));
            }

            if (frame.state == AttachmentImages::State::Failed && box.height() > 70 && box.width() > 120) {
                QFont small = option.font;
                small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
                painter->setFont(small);
                painter->setPen(ink);
                painter->drawText(QRect(box.left(), box.center().y() + 14, box.width(), 20),
                                  Qt::AlignHCenter | Qt::AlignTop,
                                  !hubContext_ ? tr("label.imageUnavailable")
                                  : AttachmentImages::instance().waitsForHost(attachments[i]) ? tr("label.hubFileWaitingFor").arg(hubHost_)
                                                                                               : tr("label.hubFileUnavailable"));
            }
        }

        painter->restore();
    }
}

// --- File and video cards ---

namespace {
    void drawSaveIcon(QPainter* p, const QRectF& r, const QColor& c) {
        // An arrow down onto a tray.
        const qreal w = r.width();
        QPen pen(c, std::max(1.5, w / 9), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p->setPen(pen);
        p->setBrush(Qt::NoBrush);

        const QPointF top(r.center().x(), r.top() + w * 0.12);
        const QPointF tip(r.center().x(), r.top() + w * 0.62);
        p->drawLine(top, tip);
        p->drawLine(tip, tip + QPointF(-w * 0.24, -w * 0.24));
        p->drawLine(tip, tip + QPointF(w * 0.24, -w * 0.24));

        QPainterPath tray;
        tray.moveTo(r.left() + w * 0.12, r.top() + w * 0.62);
        tray.lineTo(r.left() + w * 0.12, r.bottom() - w * 0.12);
        tray.lineTo(r.right() - w * 0.12, r.bottom() - w * 0.12);
        tray.lineTo(r.right() - w * 0.12, r.top() + w * 0.62);
        p->drawPath(tray);
    }

    void drawFolderIcon(QPainter* p, const QRectF& r, const QColor& c) {
        const qreal w = r.width();
        p->setPen(QPen(c, std::max(1.5, w / 9), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->setBrush(Qt::NoBrush);

        QPainterPath folder;
        folder.moveTo(r.left() + w * 0.1, r.bottom() - w * 0.16);
        folder.lineTo(r.left() + w * 0.1, r.top() + w * 0.2);
        folder.lineTo(r.left() + w * 0.4, r.top() + w * 0.2);
        folder.lineTo(r.left() + w * 0.5, r.top() + w * 0.32);
        folder.lineTo(r.right() - w * 0.1, r.top() + w * 0.32);
        folder.lineTo(r.right() - w * 0.1, r.bottom() - w * 0.16);
        folder.closeSubpath();
        p->drawPath(folder);
    }

    void drawPlayButton(QPainter* p, const QPointF& centre, qreal radius, bool hovered) {
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(0, 0, 0, hovered ? 190 : 140));
        p->drawEllipse(centre, radius, radius);

        QPainterPath triangle;
        const qreal t = radius * 0.42;
        triangle.moveTo(centre + QPointF(-t * 0.7, -t));
        triangle.lineTo(centre + QPointF(t * 1.1, 0));
        triangle.lineTo(centre + QPointF(-t * 0.7, t));
        triangle.closeSubpath();
        p->setBrush(Qt::white);
        p->drawPath(triangle);
    }
}

QVector<UiMessageDelegate::FileCard> UiMessageDelegate::fileCards(const QStyleOptionViewItem& option,
                                                                 const QModelIndex& index, int* height) const {
    QVector<FileCard> cards;
    *height = 0;
    if (index.data(UiMessageModel::DeletedRole).toBool()) return cards;
    const auto files = index.data(UiMessageModel::FilesRole).value<QVector<FileAttachment>>();
    if (files.isEmpty()) return cards;
    const auto posters = index.data(UiMessageModel::PostersRole).value<QVector<Attachment>>();

    const int width = std::min(availableContentWidth(option.rect, index), FILE_CARD_W);
    int y = 0;
    for (int i = 0; i < files.size(); ++i) {
        const FileAttachment& f = files[i];
        FileCard c;
        if (f.kind == FileAttachment::Kind::Video) {
            // As the video is shaped, from what it says or else from its poster,
            // fitted in the column and never enlarged.
            QSize natural(f.width, f.height);
            if (natural.isEmpty() && i < posters.size()) natural = QSize(posters[i].width, posters[i].height);
            if (natural.isEmpty()) natural = QSize(16, 9) * 40;
            QSize shown = natural.scaled(QSize(width, VIDEO_MAX_H), Qt::KeepAspectRatio);
            if (shown.width() > natural.width()) shown = natural;
            shown = shown.expandedTo(QSize(VIDEO_MIN_W, 1)).boundedTo(QSize(width, VIDEO_MAX_H));
            c.poster = QRect(0, y, shown.width(), shown.height());

            // Playing here: its controls under its picture, the caption under them.
            const bool playing = i == inlineFile_ && !inlineMessage_.isEmpty()
                              && index.data(UiMessageModel::MessageIdRole).toString() == inlineMessage_;
            const int controls = playing ? VideoPlayer::kCompactControlsHeight : 0;
            if (playing) c.player = QRect(0, y, shown.width(), shown.height() + controls);
            c.card = QRect(0, y, shown.width(), shown.height() + controls + VIDEO_CAPTION);
            c.action = QRect(c.card.right() - FILE_ACTION - 4, c.poster.bottom() + controls + (VIDEO_CAPTION - FILE_ACTION) / 2 + 1,
                             FILE_ACTION, FILE_ACTION);
        } else if (f.kind == FileAttachment::Kind::Audio
                   && i == inlineFile_ && !inlineMessage_.isEmpty() && index.data(UiMessageModel::MessageIdRole).toString() == inlineMessage_) {
            // Playing here: the card is the player's bar, its own buttons and all.
            c.card = QRect(0, y, width, SOUND_PLAYING_H);
            c.player = c.card;
        } else {
            c.card = QRect(0, y, width, FILE_CARD_H);
            c.action = QRect(c.card.right() - FILE_ACTION - 10, y + (FILE_CARD_H - FILE_ACTION) / 2, FILE_ACTION, FILE_ACTION);
            // A sound: its play button where a file has its glyph.
            if (f.kind == FileAttachment::Kind::Audio) c.poster = QRect(c.card.left() + 10, y + (FILE_CARD_H - 38) / 2, 38, 38);
        }

        cards.append(c);
        y = c.card.bottom() + 1 + FILE_GAP;
    }

    *height = y - FILE_GAP;
    return cards;
}

QPoint UiMessageDelegate::filesOrigin(const QStyleOptionViewItem& option, const QModelIndex& index,
                                      const CachedLayout* layout) const {
    const auto attachments = index.data(UiMessageModel::AttachmentsRole).value<QVector<Attachment>>();
    if (!attachments.isEmpty()) {
        int height = 0;
        layoutImages(attachments, availableContentWidth(option.rect, index), &height);
        return imagesOrigin(option, index, layout) + QPoint(0, height + IMAGE_GAP);
    }

    const int th = textHeight(layout, index);
    return contentOrigin(option, index) + QPoint(0, th > 0 ? th + IMAGE_GAP : 2);
}

QVector<UiMessageDelegate::FileCard> UiMessageDelegate::fileCardsOnScreen(const QRect& itemRect, const QModelIndex& index) const {
    if (!index.isValid() || bulkModeActive_) return {};

    QStyleOptionViewItem option;
    option.rect = itemRect;
    option.rect.setTop(itemRect.top() + bandsAboveHeight(index));
    option.font = lastFont_;

    int height = 0;
    QVector<FileCard> cards = fileCards(option, index, &height);
    if (cards.isEmpty()) return {};

    const CachedLayout* layout = layoutAt(index, availableContentWidth(itemRect, index));
    if (!layout) return {};

    const QPoint origin = filesOrigin(option, index, layout);
    for (FileCard& c : cards) {
        c.card.translate(origin);
        c.poster.translate(origin);
        c.action.translate(origin);
        if (!c.player.isNull()) c.player.translate(origin);
    }

    return cards;
}

QRect UiMessageDelegate::inlineVideoRect(const QRect& itemRect, const QModelIndex& index) const {
    if (inlineMessage_.isEmpty() || index.data(UiMessageModel::MessageIdRole).toString() != inlineMessage_) return {};
    QStyleOptionViewItem row;
    row.rect = itemRect;
    const QVector<FileCard> cards = fileCardsOnScreen(answerOption(row, index).rect, index);
    return inlineFile_ >= 0 && inlineFile_ < cards.size() ? cards[inlineFile_].player : QRect();
}

void UiMessageDelegate::paintFiles(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                                   const CachedLayout* layout) const {
    int height = 0;
    const QVector<FileCard> cards = fileCards(option, index, &height);
    if (cards.isEmpty()) return;

    const auto files = index.data(UiMessageModel::FilesRole).value<QVector<FileAttachment>>();
    const auto posters = index.data(UiMessageModel::PostersRole).value<QVector<Attachment>>();
    const QPoint origin = filesOrigin(option, index, layout);
    const QColor text = option.palette.text().color();
    QColor muted = text;
    muted.setAlpha(150);
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const qreal dpr = option.widget ? option.widget->devicePixelRatioF() : 1.0;

    QFont bold = option.font;
    bold.setBold(true);
    QFont small = option.font;
    small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);

    // From a linked server's person (17g-3b, board PlexusDM): which server pushed it, after its size.
    const std::optional<RemoteAuthor> pusher = remoteAuthor_ ? remoteAuthor_(index.data(UiMessageModel::UserIdRole).toULongLong())
                                                             : std::nullopt;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    for (int i = 0; i < cards.size() && i < files.size(); ++i) {
        const FileAttachment& f = files[i];
        const QRect card = cards[i].card.translated(origin);
        const QRect action = cards[i].action.translated(origin);
        const bool here = index == hoveredIndex_;
        const bool overCard = here && card.contains(hoveredPos_);
        const bool overAction = here && action.contains(hoveredPos_);
        const AttachmentFiles::Status st = AttachmentFiles::instance().statusFor(f, isDmContext_);
        const bool sound = f.kind == FileAttachment::Kind::Audio;

        // A sound playing here: its bar lies over the whole card.
        if (sound && !cards[i].player.isNull()) continue;

        painter->setPen(QPen(colors.color(QStringLiteral("border")), 1));
        painter->setBrush(colors.surface(overCard && (cards[i].poster.isNull() || sound) ? QStringLiteral("hover-surface")
                                                                                         : QStringLiteral("bg-elevated")));
        painter->drawRoundedRect(QRectF(card).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);

        // What the second line says: the size, or how far a download or a save has got.
        QString status = FileGlyph::sizeText(f.bytes);
        if (pusher && !pusher->hub && !pusher->server.isEmpty()) status = tr("label.filePushedBy").arg(status, pusher->server);
        if (st.saving) status = tr("label.fileSaving");
        else if (st.state == AttachmentFiles::State::Loading && st.total > 0)
            status = tr("label.fileDownloading").arg(int(100 * st.received / st.total));
        // In a hub, also a file whose blob failed its post's hash, or one its host cannot give now (17g-6b).
        else if (st.state == AttachmentFiles::State::Failed)
            status = !hubContext_ ? tr("label.fileUnavailable")
                   : AttachmentFiles::instance().waitsForHost(f) ? tr("label.hubFileWaitingFor").arg(hubHost_) : tr("label.hubFileUnavailable");
        else if (!st.savedPath.isEmpty()) status = tr("label.fileSaved").arg(FileGlyph::sizeText(f.bytes));
        if (sound && f.durationMs > 0) status = FileGlyph::durationText(f.durationMs) + QStringLiteral(" · ") + status;

        QRect textArea;
        if (sound) {
            // Its play button where a file has its glyph.
            const QRect button = cards[i].poster.translated(origin);
            const bool overButton = here && button.contains(hoveredPos_);
            painter->setPen(Qt::NoPen);
            painter->setBrush(colors.color(overButton ? QStringLiteral("accent-hover") : QStringLiteral("accent")));
            painter->drawEllipse(QRectF(button));
            const qreal t = button.width() * 0.16;
            const QPointF centre = QRectF(button).center() + QPointF(t * 0.25, 0);
            QPainterPath triangle;
            triangle.moveTo(centre + QPointF(-t * 0.7, -t));
            triangle.lineTo(centre + QPointF(t * 1.1, 0));
            triangle.lineTo(centre + QPointF(-t * 0.7, t));
            triangle.closeSubpath();
            painter->setBrush(Qt::white);
            painter->drawPath(triangle);
            textArea = QRect(button.right() + 12, card.top(), action.left() - button.right() - 20, card.height());
        } else if (!cards[i].poster.isNull()) {
            // The poster, clipped to the card's top corners, with the play button on it.
            const QRect poster = cards[i].poster.translated(origin);
            QPainterPath clip;
            clip.addRoundedRect(QRectF(card), 6, 6);

            painter->save();
            painter->setClipPath(clip);
            painter->fillRect(poster, QColor(0, 0, 0));

            const Attachment picture = i < posters.size() ? posters[i] : Attachment();
            if (!picture.id.isEmpty()) {
                const QSize drawSize = QSize(std::max(1, picture.width), std::max(1, picture.height))
                                           .scaled(poster.size(), Qt::KeepAspectRatioByExpanding);
                const auto frame = AttachmentImages::instance().frameFor(picture, drawSize, isDmContext_);
                if (frame.state == AttachmentImages::State::Ready) {
                    QRect target(QPoint(0, 0), drawSize);
                    target.moveCenter(poster.center());
                    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
                    painter->drawPixmap(target, frame.pixmap);
                }
            }

            const bool overPoster = here && poster.contains(hoveredPos_);
            drawPlayButton(painter, QPointF(poster.center()), 24, overPoster);

            if (f.durationMs > 0) {
                const QString length = FileGlyph::durationText(f.durationMs);
                painter->setFont(small);
                const QFontMetrics sm(small);
                const QRect pill(poster.left() + 8, poster.bottom() - sm.height() - 10,
                                 sm.horizontalAdvance(length) + 12, sm.height() + 4);
                painter->setPen(Qt::NoPen);
                painter->setBrush(QColor(0, 0, 0, 160));
                painter->drawRoundedRect(pill, 4, 4);
                painter->setPen(Qt::white);
                painter->drawText(pill, Qt::AlignCenter, length);
            }

            if (st.state == AttachmentFiles::State::Loading && st.total > 0) {
                const QRect track(poster.left(), poster.bottom() - 3, poster.width(), 4);
                painter->fillRect(track, QColor(255, 255, 255, 60));
                painter->fillRect(QRect(track.left(), track.top(), int(track.width() * st.received / st.total), 4),
                                  option.palette.highlight());
            }

            painter->restore();
            const int captionTop = cards[i].player.isNull() ? poster.bottom() : cards[i].player.translated(origin).bottom();
            textArea = QRect(card.left() + 10, captionTop + 1, action.left() - card.left() - 16, VIDEO_CAPTION);
        } else {
            const QRectF glyph(card.left() + 10, card.top() + 9, 32, card.height() - 18);
            FileGlyph::paint(painter, glyph, f.name, colors.color(QStringLiteral("bg-panel")), text);
            textArea = QRect(int(glyph.right()) + 10, card.top(), action.left() - int(glyph.right()) - 18, card.height());
        }

        // Name above, size or progress below; in a video's caption, on one line.
        const QFontMetrics bm(bold), sm(small);
        const bool oneLine = !cards[i].poster.isNull() && !sound;
        const QString name = f.name.isEmpty() ? tr("label.unnamedFile") : f.name;
        if (oneLine) {
            const QString tail = QStringLiteral("  ") + status;
            const int tailW = sm.horizontalAdvance(tail);
            const QString shownName = bm.elidedText(name, Qt::ElideMiddle, std::max(0, textArea.width() - tailW));
            const int base = textArea.top() + (textArea.height() + bm.ascent() - bm.descent()) / 2;
            painter->setFont(bold);
            painter->setPen(text);
            painter->drawText(textArea.left(), base, shownName);
            painter->setFont(small);
            painter->setPen(st.state == AttachmentFiles::State::Failed && !AttachmentFiles::instance().waitsForHost(f)
                                ? colors.color(QStringLiteral("danger")) : muted);   // waiting for a hub's host is no failure
            painter->drawText(textArea.left() + bm.horizontalAdvance(shownName), base, tail);
        } else {
            const int top = textArea.top() + (textArea.height() - bm.height() - sm.height()) / 2;
            painter->setFont(bold);
            painter->setPen(text);
            painter->drawText(QRect(textArea.left(), top, textArea.width(), bm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                              bm.elidedText(name, Qt::ElideMiddle, textArea.width()));
            painter->setFont(small);
            painter->setPen(st.state == AttachmentFiles::State::Failed && !AttachmentFiles::instance().waitsForHost(f)
                                ? colors.color(QStringLiteral("danger")) : muted);   // waiting for a hub's host is no failure
            painter->drawText(QRect(textArea.left(), top + bm.height(), textArea.width(), sm.height()),
                              Qt::AlignLeft | Qt::AlignVCenter, sm.elidedText(status, Qt::ElideRight, textArea.width()));
        }

        // Save As, or once saved, Show in Folder; nothing for a file that is gone.
        if (!(st.state == AttachmentFiles::State::Failed && st.savedPath.isEmpty())) {
            if (overAction) {
                painter->setPen(Qt::NoPen);
                painter->setBrush(colors.surface(QStringLiteral("hover-surface")));
                painter->drawRoundedRect(action, 6, 6);
            }

            QColor tint = text;
            tint.setAlpha(overAction ? 255 : 170);
            const QRectF icon = QRectF(action).adjusted(8, 8, -8, -8);
            if (st.savedPath.isEmpty()) drawSaveIcon(painter, icon, tint);
            else                        drawFolderIcon(painter, icon, tint);
        }
    }

    Q_UNUSED(dpr)
    painter->restore();
}

// --- Link preview cards ---

namespace {
    // Text wrapped to a width, at most so many lines, the last one elided.
    QStringList wrapLines(const QString& text, const QFont& font, int width, int maxLines) {
        QStringList lines;
        if (text.isEmpty() || width <= 0) return lines;

        QTextLayout layout(text, font);
        layout.beginLayout();
        int consumed = 0;

        while (lines.size() < maxLines) {
            QTextLine line = layout.createLine();
            if (!line.isValid()) break;
            line.setLineWidth(width);

            if (lines.size() == maxLines - 1) {
                lines << QFontMetrics(font).elidedText(text.mid(line.textStart()).simplified(), Qt::ElideRight, width);
                consumed = static_cast<int>(text.size());
                break;
            }

            lines << text.mid(line.textStart(), line.textLength()).trimmed();
            consumed = line.textStart() + line.textLength();
        }

        layout.endLayout();
        Q_UNUSED(consumed)
        return lines;
    }
}

UiMessageDelegate::PreviewCard UiMessageDelegate::previewCard(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    // Wrapped once for the row as it is at this width, not on every paint and pointer move.
    const int available = availableContentWidth(option.rect, index);
    Measure* measured = measureAt(layoutAt(index, available), available);
    if (measured && measured->previewReady) return measured->preview;

    const PreviewCard c = layPreviewCard(option, index);
    if (measured) {
        measured->preview = c;
        measured->previewReady = true;
    }
    return c;
}

UiMessageDelegate::PreviewCard UiMessageDelegate::layPreviewCard(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    PreviewCard c;
    if (index.data(UiMessageModel::DeletedRole).toBool()) return c;
    const QVariantMap p = index.data(UiMessageModel::LinkPreviewRole).toMap();
    if (p.isEmpty()) return c;

    const int width = std::min(availableContentWidth(option.rect, index), CARD_MAX_W);
    const bool thumb = index.data(UiMessageModel::LinkPreviewImageRole).isValid();
    const int textW = width - CARD_BAR - 2 * CARD_PAD - (thumb ? CARD_THUMB + CARD_PAD : 0);
    if (textW < 60) return c;

    QFont small = option.font;
    small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
    QFont bold = option.font;
    bold.setBold(true);

    c.url = p.value(QStringLiteral("url")).toString();
    c.titleText = p.value(QStringLiteral("title")).toString();
    c.site = QFontMetrics(small).elidedText(p.value(QStringLiteral("site")).toString(), Qt::ElideRight, textW);
    c.title = wrapLines(c.titleText, bold, textW, 2);
    c.description = wrapLines(p.value(QStringLiteral("description")).toString(), option.font, textW, 3);

    int h = CARD_PAD + QFontMetrics(small).height();
    if (!c.title.isEmpty()) h += 2 + int(c.title.size()) * QFontMetrics(bold).height();
    if (!c.description.isEmpty()) h += 4 + int(c.description.size()) * QFontMetrics(option.font).height();
    h += CARD_PAD;
    if (thumb) {
        h = std::max(h, CARD_THUMB + 2 * CARD_PAD);
        c.thumb = QRect(width - CARD_PAD - CARD_THUMB, CARD_PAD, CARD_THUMB, CARD_THUMB);
    }

    c.card = QRect(0, 0, width, h);
    return c;
}

QPoint UiMessageDelegate::previewOrigin(const QStyleOptionViewItem& option, const QModelIndex& index,
                                        const CachedLayout* layout) const {
    int filesHeight = 0;
    if (!fileCards(option, index, &filesHeight).isEmpty())
        return filesOrigin(option, index, layout) + QPoint(0, filesHeight + IMAGE_GAP);

    const auto attachments = index.data(UiMessageModel::AttachmentsRole).value<QVector<Attachment>>();
    if (!attachments.isEmpty()) {
        int height = 0;
        layoutImages(attachments, availableContentWidth(option.rect, index), &height);
        return imagesOrigin(option, index, layout) + QPoint(0, height + IMAGE_GAP);
    }

    const int th = textHeight(layout, index);
    return contentOrigin(option, index) + QPoint(0, th > 0 ? th + IMAGE_GAP : 2);
}

QRect UiMessageDelegate::previewCardRect(const QRect& itemRect, const QModelIndex& index) const {
    if (!index.isValid() || bulkModeActive_) return {};

    QStyleOptionViewItem option;
    option.rect = itemRect;
    option.rect.setTop(itemRect.top() + bandsAboveHeight(index));
    option.font = lastFont_;

    const PreviewCard card = previewCard(option, index);
    if (card.card.isNull()) return {};

    const CachedLayout* layout = layoutAt(index, availableContentWidth(itemRect, index));
    if (!layout) return {};
    return card.card.translated(previewOrigin(option, index, layout));
}

void UiMessageDelegate::paintPreviewCard(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                                         const CachedLayout* layout) const {
    const PreviewCard c = previewCard(option, index);
    if (c.card.isNull()) return;
    const QPoint origin = previewOrigin(option, index, layout);
    const QRect card = c.card.translated(origin);
    const QColor text = option.palette.text().color();
    const MessageDocument::Style style = documentStyleFor(option, false);
    const bool hovered = index == hoveredIndex_ && card.contains(hoveredPos_);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    const auto& colors = synapsys::theme::ThemeColors::instance();
    painter->setPen(QPen(colors.color(QStringLiteral("border")), 1));
    painter->setBrush(colors.surface(hovered ? QStringLiteral("hover-surface") : QStringLiteral("bg-elevated")));
    painter->drawRoundedRect(QRectF(card).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);

    // The accent bar, clipped to the card's rounded left edge.
    QPainterPath clip;
    clip.addRoundedRect(QRectF(card), 6, 6);
    painter->setClipPath(clip);
    painter->fillRect(QRect(card.left(), card.top(), CARD_BAR, card.height()), style.link);
    painter->setClipping(false);

    QFont small = option.font;
    small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
    QFont bold = option.font;
    bold.setBold(true);
    QColor muted = text;
    muted.setAlpha(150);

    const int x = card.left() + CARD_BAR + CARD_PAD;
    int y = card.top() + CARD_PAD;

    painter->setFont(small);
    painter->setPen(muted);
    painter->drawText(QPoint(x, y + QFontMetrics(small).ascent()), c.site);
    y += QFontMetrics(small).height();

    if (!c.title.isEmpty()) {
        y += 2;
        painter->setFont(bold);
        painter->setPen(style.link);
        for (const QString& line : c.title) {
            painter->drawText(QPoint(x, y + QFontMetrics(bold).ascent()), line);
            y += QFontMetrics(bold).height();
        }
    }

    if (!c.description.isEmpty()) {
        y += 4;
        painter->setFont(option.font);
        painter->setPen(text);
        for (const QString& line : c.description) {
            painter->drawText(QPoint(x, y + QFontMetrics(option.font).ascent()), line);
            y += QFontMetrics(option.font).height();
        }
    }

    if (!c.thumb.isNull()) {
        const QRect box = c.thumb.translated(origin);
        const Attachment image = index.data(UiMessageModel::LinkPreviewImageRole).value<Attachment>();
        const QSize drawSize = QSize(std::max(1, image.width), std::max(1, image.height))
                                   .scaled(box.size(), Qt::KeepAspectRatioByExpanding).expandedTo(box.size());

        QPainterPath thumbClip;
        thumbClip.addRoundedRect(QRectF(box), 4, 4);
        painter->setClipPath(thumbClip);

        const auto frame = AttachmentImages::instance().frameFor(image, drawSize, isDmContext_);
        if (frame.state == AttachmentImages::State::Ready) {
            QRect target(QPoint(0, 0), drawSize);
            target.moveCenter(box.center());
            painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
            painter->drawPixmap(target, frame.pixmap);
        } else {
            QColor wash = text;
            wash.setAlpha(18);
            painter->fillRect(box, wash);
        }
    }

    painter->restore();
}

// --- Paint ---

void UiMessageDelegate::paint(QPainter* painter, const QStyleOptionViewItem& row,
                               const QModelIndex& index) const
{
    // An answer: its card, and its votes beside where the message goes.
    if (isAnswer(index) && (exposed_.isEmpty() || exposed_.intersects(row.rect))) paintAnswerCard(painter, row.rect, index, row.font);
    const QStyleOptionViewItem option = answerOption(row, index);

    // With reduce motion on, only the message under the pointer moves.
    const synapsys::theme::DisplayPrefs::Play play(index == hoveredIndex_);

    // Top down: the welcome over the first message, the day, the new-messages line, the message.
    lastFont_ = option.font;
    if (option.rect.width() > 0) lastRowWidth_ = option.rect.width();

    // A row the repaint does not reach would only be clipped away.
    if (!exposed_.isEmpty() && !exposed_.intersects(option.rect)) return;

    // What of it moves is recorded afresh as it is drawn.
    paintingId_ = index.data(UiMessageModel::MessageIdRole).toString();
    paintingOrigin_ = option.rect.topLeft();
    movingAvatars_.remove(paintingId_);
    movingEmoji_.remove(paintingId_);

    QStyleOptionViewItem band = option;
    if (showsWelcome(index)) {
        paintWelcome(painter, QRect(option.rect.left(), option.rect.top(), option.rect.width(), welcomeHeight(option.font)),
                     option.font);
        band.rect.setTop(option.rect.top() + welcomeHeight(option.font));
    }

    const QString day = isForumOpening(index) ? QString() : index.data(UiMessageModel::DaySeparatorRole).toString();
    if (!day.isEmpty()) {
        paintDaySeparator(painter, band, day);
        band.rect.setTop(band.rect.top() + DAY_SEPARATOR);
    }

    if (index.data(UiMessageModel::NewMessagesRole).toBool()) {
        paintNewMessagesLine(painter, QRect(band.rect.left(), band.rect.top(), band.rect.width(), NEW_MESSAGES_LINE));
        band.rect.setTop(band.rect.top() + NEW_MESSAGES_LINE);
    }

    // Someone blocked: nothing of the message, the placeholder in its place, or the message faded under it.
    using Blocked = UiMessageModel::Blocked;
    const int blocked = blockedState(index);
    if (blocked == static_cast<int>(Blocked::Gone)) return;
    if (const QRect placeholder = blockedBandRect(option.rect, index); !placeholder.isEmpty())
        paintBlockedBand(painter, placeholder, index);
    if (blocked == static_cast<int>(Blocked::Folded)) return;

    const bool faded = blocked != static_cast<int>(Blocked::None);
    if (faded) {
        painter->save();
        painter->setOpacity(0.6);
    }

    // A forum post's tags and title over it, and how many replies under it.
    if (isForumOpening(index))
        paintForumHead(painter, QRect(band.rect.left(), band.rect.top(), band.rect.width(),
                                      forumHeadHeight(index, option.font, option.rect.width())), index, option.font);

    // Waiting for a linked server that is down (17g-2b): the message drawn fainter, its line under it.
    const int sendBand = sendLineHeight(index);
    const bool waiting = sendBand > 0 && sendLineOf(index).kind == SendLineKind::Waiting;
    if (waiting) {
        painter->save();
        painter->setOpacity(painter->opacity() * 0.72);
    }
    paintMessage(painter, bodyOption(option, index), index);
    if (waiting) painter->restore();

    if (const int below = bandsBelowHeight(index) - sendBand; below > 0)
        paintRepliesBand(painter, QRect(option.rect.left(), option.rect.bottom() + 1 - sendBand - below, option.rect.width(), below), index,
                         option.font);
    if (sendBand > 0)
        paintSendLine(painter, QRect(option.rect.left(), option.rect.bottom() + 1 - sendBand, option.rect.width(), sendBand), index,
                      option.font);

    if (faded) painter->restore();
}

void UiMessageDelegate::paintDeviceLine(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                                        bool removed) const {
    const auto& theme = synapsys::theme::ThemeColors::instance();
    const QColor tone = theme.color(QStringLiteral("text-muted"));
    const QFont font = synapsys::theme::textFont(synapsys::theme::Text::Meta, option.font);
    const QFontMetrics fm(font);
    constexpr int kIcon = 14, kGap = 8, kSide = 12;

    // One call: a name holding "%2" stays a name.
    const QString who = index.data(UiMessageModel::ContentRole).toString();
    const QString when = index.data(UiMessageModel::TimestampRole).toString();
    const QString line = removed ? tr("label.deviceLineRemoved").arg(who, when) : tr("label.deviceLineAdded").arg(who, when);

    // Centred as one piece, the words cut short when the column is narrow.
    const int room = std::max(0, option.rect.width() - 2 * kSide - kIcon - kGap);
    const QString shown = fm.elidedText(line, Qt::ElideRight, room);
    const int width = kIcon + kGap + fm.horizontalAdvance(shown);
    const int left = option.rect.left() + std::max(kSide, (option.rect.width() - width) / 2);

    const int iconTop = option.rect.top() + (option.rect.height() - kIcon) / 2;
    painter->drawPixmap(QPoint(left, iconTop), synapsys::ui::iconPixmap(removed ? u"device-removed" : u"device", kIcon, tone,
                                                                      painter->device()->devicePixelRatioF()));
    painter->setFont(font);
    painter->setPen(tone);
    painter->drawText(QRect(left + kIcon + kGap, option.rect.top(), fm.horizontalAdvance(shown) + 2, option.rect.height()),
                      Qt::AlignVCenter, shown);
}

void UiMessageDelegate::paintMessage(QPainter* painter, const QStyleOptionViewItem& option,
                                     const QModelIndex& index) const
{
    painter->save();

    const QString messageId   = index.data(UiMessageModel::MessageIdRole).toString();

    // A DM call's line: the phone in the avatars' column, how it went where names and messages start, when;
    // a call that happened in green, a missed one in red with Call back.
    if (const QString outcome = index.data(UiMessageModel::CallOutcomeRole).toString(); !outcome.isEmpty()) {
        const auto& theme = synapsys::theme::ThemeColors::instance();
        const bool missed = outcome == QLatin1String("missed");
        const bool happened = outcome.startsWith(QLatin1String("ended:"));
        const QColor tone = missed ? theme.color(QStringLiteral("danger"))
                          : happened ? theme.color(QStringLiteral("status-online")) : theme.color(QStringLiteral("text-muted"));
        QFont font = option.font;
        font = synapsys::theme::textFont(synapsys::theme::Text::Meta, font);
        QFont small = option.font;
        small = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, small);
        const QFontMetrics fm(font);
        constexpr int kPadding = 8, kAvatar = 40, kPhone = 18;
        const int phoneX = compact_ ? option.rect.left() + kMessageInset + kPadding
                                    : option.rect.left() + kMessageInset + kPadding + (kAvatar - kPhone) / 2;
        const int top = option.rect.top() + (option.rect.height() - kPhone) / 2;
        painter->drawPixmap(QPoint(phoneX, top), synapsys::ui::iconPixmap(u"phone", kPhone, tone, painter->device()->devicePixelRatioF()));
        int x = compact_ ? phoneX + kPhone + 8 : textColumnX(option.rect);
        const QString label = fm.elidedText(index.data(UiMessageModel::ContentRole).toString(), Qt::ElideRight,
                                            std::max(0, option.rect.right() - x - 160));
        painter->setFont(font);
        painter->setPen(missed ? tone : theme.color(QStringLiteral("text-primary")));
        painter->drawText(QRect(x, option.rect.top(), fm.horizontalAdvance(label) + 2, option.rect.height()), Qt::AlignVCenter, label);
        x += fm.horizontalAdvance(label) + 8;
        const QString when = index.data(UiMessageModel::ShortTimeRole).toString();
        painter->setFont(small);
        painter->setPen(theme.color(QStringLiteral("text-faint")));
        painter->drawText(QRect(x, option.rect.top(), QFontMetrics(small).horizontalAdvance(when) + 2, option.rect.height()), Qt::AlignVCenter, when);
        x += QFontMetrics(small).horizontalAdvance(when) + 10;
        if (missed) {
            painter->setFont(font);
            painter->setPen(theme.color(QStringLiteral("link")));
            painter->drawText(QRect(x, option.rect.top(), fm.horizontalAdvance(tr("action.callBack")) + 2, option.rect.height()),
                              Qt::AlignVCenter, tr("action.callBack"));
        }
        painter->restore();
        return;
    }

    // A contact's device line: the device, then who, when, and for an added one that the safety words stay.
    if (const QString change = index.data(UiMessageModel::DeviceChangeRole).toString(); !change.isEmpty()) {
        paintDeviceLine(painter, option, index, change == QLatin1String("removed"));
        painter->restore();
        return;
    }

    if (index.data(UiMessageModel::DividerRole).toBool() && isHubQuietRow(index)) {
        paintHubQuietRow(painter, option, index);
        painter->restore();
        return;
    }

    if (index.data(UiMessageModel::DividerRole).toBool()) {
        const QString label = index.data(UiMessageModel::ContentRole).toString();

        // A hub's "Waiting to send · n" reads as the day's line does (17g-5); any other event in italics.
        const bool waitingLine = index.data(UiMessageModel::MessageIdRole).toString() == QLatin1String("divider-hubwaiting");
        QFont dividerFont = option.font;
        dividerFont.setItalic(!waitingLine);
        dividerFont = synapsys::theme::textFont(waitingLine ? synapsys::theme::Text::Label : synapsys::theme::Text::Meta, dividerFont);
        painter->setFont(dividerFont);

        // Lines either side, like a day separator, so an event reads as a
        // break in the conversation rather than a stray line of text.
        const QFontMetrics fm(dividerFont);
        constexpr int kGap = 12, kMargin = 16;
        const QRect r = option.rect.adjusted(kMargin, 0, -kMargin, 0);
        const QString shown = fm.elidedText(label, Qt::ElideRight, std::max(0, r.width() - 2 * (kGap + 24)));
        const int textWidth = fm.horizontalAdvance(shown);
        const int y = r.center().y();
        const int textLeft = r.center().x() - textWidth / 2;

        QColor line(150, 150, 150, 70);
        painter->setPen(line);
        if (textLeft - kGap > r.left()) painter->drawLine(r.left(), y, textLeft - kGap, y);
        if (textLeft + textWidth + kGap < r.right()) painter->drawLine(textLeft + textWidth + kGap, y, r.right(), y);
        painter->setPen(QColor(150, 150, 150));
        painter->drawText(r, Qt::AlignCenter, shown);
        painter->restore();
        return;
    }

    // A post is a card of its own.
    if (isPostCard(index)) {
        paintPost(painter, option, index);
        painter->restore();
        return;
    }

    const QString username    = index.data(UiMessageModel::UsernameRole).toString();
    const QString shownName   = index.data(UiMessageModel::ShownNameRole).toString();
    const QString timestamp   = index.data(UiMessageModel::TimestampRole).toString();
    const bool    isDeleted   = index.data(UiMessageModel::DeletedRole).toBool();
    const bool    isEdited    = index.data(UiMessageModel::EditedRole).toBool();
    const QString profileB64  = index.data(UiMessageModel::ProfilePictureRole).toString();
    const bool    mentionsMe  = !isDeleted && index.data(UiMessageModel::MentionsMeRole).toBool();
    lastFont_ = option.font;

    const QRect rect = option.rect;

    constexpr int padding              = 8;
    constexpr int avatarSize           = 40;
    constexpr int usernameTimestampGap = 10;

    QFont boldFont = option.font; boldFont.setBold(true);
    QFontMetrics boldMetrics(boldFont);

    QFont smallFont = option.font;
    smallFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, smallFont);   // 10 pt beside the 12 pt text, at any text size
    QFontMetrics smallMetrics(smallFont);

    int textX          = textColumnX(rect);
    int availableWidth = availableContentWidth(rect, index);

    CachedLayout* layout = ensureContentLayout(index, option, availableWidth);
    if (layout->emojiInWords || (!isDeleted && index.data(UiMessageModel::StickerRole).toULongLong() != 0))
        movingEmoji_.insert(messageId);

    const QRect replyStrip = replyStripRect(rect, index);
    const int replyHeight  = replyStrip.isNull() ? 0 : REPLY_SPACE;

    // Level with the name and first line beside it, or with the row where that is all the row is
    // (one followed on by the next has less room under it), however tall the font makes them.
    const int head = std::max(avatarSize, boldMetrics.height() + QFontMetrics(option.font).height());
    const int band = std::min(rect.height() - replyHeight, 2 * padding + head);
    int avatarX = rect.left() + kMessageInset + padding;
    int avatarY = rect.top() + replyHeight + std::max(0, (band - avatarSize) / 2);

    // A message that names you is marked the whole way across, in the shape the
    // hover takes, so it can be found again by scrolling past it; its bar down
    // the left edge comes after the hover, which never hides it.
    // An answer only this user sees, in a box of its own, as the boards draw it.
    if (index.data(UiMessageModel::PrivateRole).toBool()) {
        const auto& colors = synapsys::theme::ThemeColors::instance();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(QPen(colors.color(QStringLiteral("border")), 1));
        painter->setBrush(colors.surface(QStringLiteral("bg-elevated")));
        painter->drawRoundedRect(QRectF(rect.adjusted(4, 1, -4, -1)).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
        painter->setRenderHint(QPainter::Antialiasing, false);
    }

    const QRect marked = rect.adjusted(4, 1, -4, -1);
    if (mentionsMe) {
        QColor wash = kMentionWash;
        wash.setAlpha(30);
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(wash);
        painter->drawRoundedRect(marked, 6, 6);
        painter->setRenderHint(QPainter::Antialiasing, false);
    }

    if (!flashedMessageId_.isEmpty() && flashedMessageId_ == messageId) {
        QColor flash = option.palette.highlight().color();
        flash.setAlpha(50);
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(flash);
        painter->drawRoundedRect(rect.adjusted(4, 1, -4, -1), 6, 6);
        painter->setRenderHint(QPainter::Antialiasing, false);
    }

    // The reply that solved a forum post, marked out from the rest; an accepted answer's card says so itself.
    if (isForumSolution(index) && !isAnswer(index)) {
        QColor green = synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-online"));
        QColor fill = green;
        fill.setAlpha(26);
        green.setAlpha(110);
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(QPen(green, 1));
        painter->setBrush(fill);
        painter->drawRoundedRect(QRectF(rect.adjusted(4, 1, -4, -1)).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
        painter->setRenderHint(QPainter::Antialiasing, false);
    }

    // The theme's own hover surface under the row being pointed at, so the
    // hover actions do not float over nothing; as see-through as the panels.
    // An answer's card takes it, edge to edge, itself.
    if (index == hoveredIndex_ && !bulkModeActive_ && !isAnswer(index)) {
        const QColor wash = synapsys::theme::ThemeColors::instance().surface(QStringLiteral("hover-surface"));
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(wash);
        painter->drawRoundedRect(rect.adjusted(4, 1, -4, -1), 6, 6);
        painter->setRenderHint(QPainter::Antialiasing, false);
    }

    // The bar of a message that names you, within the rounded corners, over the hover.
    if (mentionsMe) {
        QPainterPath round;
        round.addRoundedRect(QRectF(marked), 6, 6);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setClipPath(round);
        painter->fillRect(QRect(marked.left(), marked.top(), 3, marked.height()), kMentionWash);
        painter->restore();
    }

    if (bulkModeActive_) paintBulkMark(painter, option, index);

    // A linked server's person (17g-2b): their own name on the picture and the header, whatever the roster says.
    const std::optional<RemoteAuthor> remote = remoteAuthor_ ? remoteAuthor_(index.data(UiMessageModel::UserIdRole).toULongLong())
                                                             : std::nullopt;

    const bool continued = continues(index);
    if (continued) {
        // Where the picture would be: the time while it is pointed at, and
        // otherwise whether it was edited, which the name's line would say.
        const bool pointed = index == hoveredIndex_ && !bulkModeActive_;
        const QString side = pointed ? index.data(UiMessageModel::ShortTimeRole).toString()
                           : (isEdited && !isDeleted ? tr("label.editedIndicator") : QString());

        // Saved: its mark in that column while the time is not shown there.
        if (!pointed && !isDeleted && isSaved_ && isSaved_(messageId)) {
            const int mark = std::max(10, smallMetrics.capHeight() + 4);
            const int lineHeight = QFontMetrics(option.font).height();
            paintSavedMark(painter, QPoint(textX - 6 - mark, rect.top() + CONTINUED_PAD + (lineHeight - mark) / 2), mark);
        } else if (!side.isEmpty()) {
            painter->setFont(smallFont);
            painter->setPen(synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-faint")));
            const ForwardFrame frame = forwardFrame(index, option.font);
            const QPoint origin = contentOrigin(option, index) - (frame.head > 0 ? QPoint(FWD_PAD_X, frame.head) : QPoint());
            const int lineHeight = QFontMetrics(option.font).height();
            const QRect column(rect.left() + kMessageInset, origin.y(),
                               textX - rect.left() - kMessageInset - 6, lineHeight);

            // In large text the column, as wide as the picture, holds the time in a smaller size.
            const int wide = smallMetrics.horizontalAdvance(side);
            if (wide > column.width()) {
                QFont fitted = smallFont;
                fitted.setPointSizeF(std::max(6.0, smallFont.pointSizeF() * column.width() / wide));
                painter->setFont(fitted);
            }
            painter->drawText(column, Qt::AlignRight | Qt::AlignVCenter, side);
        }
    } else if (!compact_ && (!profileB64.isEmpty() || index.data(UiMessageModel::UserIdRole).toULongLong() != 0)) {
        // Their picture, or the one made for them; a reflex's under a key no member's name can be.
        const QString reflex = index.data(UiMessageModel::ReflexRole).toString();
        const QRect picture(avatarX, avatarY, avatarSize, avatarSize);
        // A linked server's person's picture is kept under their address: two servers' people of one name differ.
        const QString remotePicture = remote && !remote->pictureHash.isEmpty()
            ? synapsys::utils::AvatarStore::instance().get(remote->pictureHash) : QString();
        const QString b64 = remote ? remotePicture : profileB64;
        const QString key = !reflex.isEmpty() ? QStringLiteral("reflex:") + reflex
                          : !remotePicture.isEmpty() ? synapsys::ui::plexus::pictureKey(remote->pictureHash) : QString();
        painter->drawPixmap(picture, synapsys::ui::avatar::of(remote ? remote->name : username, b64, avatarSize, false, key));
        if (!b64.isEmpty()) noteAvatar(picture, b64);
    }

    if (!replyStrip.isNull() && index.data(UiMessageModel::InvocationRole).isValid())
        paintInvocation(painter, option, replyStrip, index.data(UiMessageModel::InvocationRole).toMap());
    else if (!replyStrip.isNull())
        paintReplyStrip(painter, option, replyStrip, compact_ ? textX - 12 : avatarX + avatarSize / 2,
                        index.data(UiMessageModel::ReplyPreviewRole).toMap());

    if (!continued) {
        const int headerBaselineY = headerBaseline(option, index);

        // Compact: the time in its column before the name, instead of the date and time after it.
        if (compact_) {
            painter->setFont(smallFont);
            painter->setPen(synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-faint")));
            painter->drawText(rect.left() + kMessageInset + padding, headerBaselineY, index.data(UiMessageModel::ShortTimeRole).toString());
        }
        painter->setFont(boldFont);

        // The author's highest coloured role colours the name. A linked server's person (17g-2b): their name, then
        // their server's badge and name@alias, as the board draws it.
        const QColor roleColour = index.data(UiMessageModel::AuthorColorRole).value<QColor>();
        const QString drawnName = remote ? remote->name : shownName;
        painter->setPen(roleColour.isValid() ? roleColour : option.palette.text().color());
        painter->drawText(textX, headerBaselineY, drawnName);

        int tsX = textX + boldMetrics.horizontalAdvance(drawnName) + usernameTimestampGap;
        if (remote && !(remote->hub && remote->server.isEmpty())) {
            constexpr int kBadge = 16;
            const int x = textX + boldMetrics.horizontalAdvance(drawnName) + 6;
            const int top = headerBaselineY - boldMetrics.ascent() + (boldMetrics.height() - kBadge) / 2;
            if (remote->hub)
                synapsys::ui::plexus::paintHubBadge(painter, QRectF(x, top, kBadge, kBadge), remote->server, remote->serverKey,
                                                    remote->iconHash, 4);
            else
                synapsys::ui::plexus::paintBadge(painter, QRectF(x, top, kBadge, kBadge), remote->server, 4);
            painter->setFont(smallFont);
            painter->setPen(synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-faint")));
            painter->drawText(x + kBadge + 4, headerBaselineY, remote->address);
            tsX = x + kBadge + 4 + smallMetrics.horizontalAdvance(remote->address) + 6;
            painter->setFont(boldFont);
        }

        // A hub's word after the name (17g-5, board HubChannel: "hub admin"), in the informational color.
        if (remote && !remote->tag.isEmpty()) {
            const QFont tagFont = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, smallFont);
            painter->setFont(tagFont);
            painter->setPen(synapsys::theme::ThemeColors::instance().color(QStringLiteral("chip-on-text")));
            painter->drawText(tsX, headerBaselineY, remote->tag);
            tsX += QFontMetrics(tagFont).horizontalAdvance(remote->tag) + 6;
            painter->setFont(boldFont);
        }

        // A reflex's post says so beside its name, drawn here and never taken from its text.
        if (!index.data(UiMessageModel::ReflexRole).toString().isEmpty()) {
            QFont badgeFont = smallFont;
            badgeFont = synapsys::theme::textFont(synapsys::theme::Text::Badge, badgeFont);
            badgeFont.setBold(true);
            badgeFont.setLetterSpacing(QFont::PercentageSpacing, 104);
            const QFontMetrics bm(badgeFont);
            const QString word = tr("label.reflexBadge");
            const QRect badge(textX + boldMetrics.horizontalAdvance(shownName) + 8,
                              headerBaselineY - boldMetrics.capHeight() / 2 - 8, bm.horizontalAdvance(word) + 10, 16);

            const auto& colors = synapsys::theme::ThemeColors::instance();
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setPen(Qt::NoPen);
            painter->setBrush(colors.color(QStringLiteral("accent")));
            painter->drawRoundedRect(badge, 4, 4);
            painter->setFont(badgeFont);
            painter->setPen(colors.color(QStringLiteral("selected-text")));
            painter->drawText(badge, Qt::AlignCenter, word);
            painter->restore();
            tsX = badge.right() + 1 + usernameTimestampGap;
        }
        painter->setFont(smallFont);
        painter->setPen(synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-faint")));
        int afterX = tsX;
        if (!compact_) {
            painter->drawText(tsX, headerBaselineY, timestamp);
            afterX = tsX + smallMetrics.horizontalAdvance(timestamp) + usernameTimestampGap;
        }
        if (isEdited && !isDeleted) {
            painter->drawText(afterX, headerBaselineY, tr("label.editedIndicator"));
            afterX += smallMetrics.horizontalAdvance(tr("label.editedIndicator")) + usernameTimestampGap;
        }

        if (index.data(UiMessageModel::PinnedRole).toBool() && !isDeleted) {
            painter->drawText(afterX, headerBaselineY, tr("label.pinnedIndicator"));
            afterX += smallMetrics.horizontalAdvance(tr("label.pinnedIndicator")) + usernameTimestampGap;
        }

        // Saved by this account, where only it sees the mark.
        if (!isDeleted && isSaved_ && isSaved_(messageId)) {
            const int mark = std::max(10, smallMetrics.capHeight() + 4);
            paintSavedMark(painter, QPoint(afterX, headerBaselineY - smallMetrics.capHeight() / 2 - mark / 2), mark);
            afterX += mark + usernameTimestampGap;
        }

        if (isForumSolution(index)) {
            QFont mark = smallFont;
            mark.setBold(true);
            painter->setFont(mark);
            painter->setPen(synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-online")));
            painter->drawText(afterX, headerBaselineY, forumAnswers_ ? tr("label.acceptedAnswer") : tr("label.markedSolution"));
        }

        // Only this user sees it, and it goes when they say so.
        if (const QRect dismiss = privateDismissRect(option, index); !dismiss.isNull()) {
            const auto& colors = synapsys::theme::ThemeColors::instance();
            const QString only = tr("label.onlyYouSee");
            painter->setFont(smallFont);
            painter->setPen(colors.color(QStringLiteral("text-muted")));
            painter->drawText(dismiss.left() - 8 - smallMetrics.horizontalAdvance(only), headerBaselineY, only);
            QFont link = smallFont;
            link.setUnderline(true);
            painter->setFont(link);
            painter->setPen(dismiss.contains(hoveredPos_) ? colors.color(QStringLiteral("text-bright")) : colors.color(QStringLiteral("text-primary")));
            painter->drawText(dismiss, Qt::AlignCenter, tr("button.dismiss"));
        }
    }

    paintForwardBox(painter, option, index, layout);

    if (layout && layout->cardHeight > 0) {
        paintCard(painter, option, index);
    } else if (layout && layout->reflexHeight > 0) {
        const QPoint origin = contentOrigin(option, index);
        if (reflexTop(layout, index) > 0)
            MessageDocument::paint(painter, layout->built, origin, layout->style, revealedSpoilers_.value(messageId));
        const QPoint hover = index == hoveredIndex_ ? hoveredPos_ : QPoint(-1, -1);
        const bool open = !openMenu_.isEmpty() && messageId == openMenu_;
        if (const Measure* m = measureAt(layout, availableWidth))
            paintReflexPost(painter, m->reflex, option.font, availableWidth, origin + QPoint(0, reflexTop(layout, index)), hover, open);
    } else if (index.data(UiMessageModel::StickerRole).toULongLong() != 0 && !isDeleted)
        paintSticker(painter, option, index);
    else if (textHeight(layout, index) > 0)
        MessageDocument::paint(painter, layout->built, contentOrigin(option, index), layout->style,
                               revealedSpoilers_.value(messageId));

    paintImages(painter, option, index, layout);
    paintFiles(painter, option, index, layout);
    paintPreviewCard(painter, option, index, layout);
    paintReactions(painter, option, index, layout);
    paintThreadChip(painter, option, index, layout);

    // The hover bar is the list's to draw, over the rows around this one; see paintHoverBar().
    painter->restore();
}

void UiMessageDelegate::paintBulkMark(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
    const bool checked = checkedIds_ && checkedIds_->contains(messageId);
    const bool hovered = index == hoveredIndex_;
    if (!checked && !hovered) return;

    // The row is the selection: a picked one lit plainly in the accent, one
    // pointed at only faintly, so a glance down the list shows what is picked.
    QColor tint = synapsys::theme::ThemeColors::instance().color(QStringLiteral("accent"));
    tint.setAlpha(checked ? (hovered ? 96 : 80) : 24);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);
    painter->setBrush(tint);
    painter->drawRoundedRect(option.rect.adjusted(4, 1, -4, -1), 6, 6);
    painter->restore();
}

void UiMessageDelegate::paintActionBar(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const QRect rect = option.rect;
    painter->save();
    const QRect bar = (index == hoveredIndex_ && !bulkModeActive_)
        ? actionBarRect(rect, index)
        : QRect();

    if (!bar.isNull()) {
        painter->setRenderHint(QPainter::Antialiasing, true);

        const QColor textColour = option.palette.text().color();

        // The theme's elevated surface and border, like a popup's: solid over a wallpaper, as it floats over the rows.
        const auto& colors = synapsys::theme::ThemeColors::instance();
        painter->setPen(QPen(colors.color(QStringLiteral("border")), 1));
        painter->setBrush(colors.color(QStringLiteral("bg-elevated")));
        painter->drawRoundedRect(QRectF(bar).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);

        const int iconSize = ICON_SIZE;
        auto drawBtn = [&](const QRect& r, const QString& iconPath, bool danger, bool on = false) {
            if (r.isNull()) return;
            const bool over = r.contains(hoveredPos_);

            if (over) {
                painter->setPen(Qt::NoPen);
                painter->setBrush(danger ? colors.color(QStringLiteral("accent")) : colors.surface(QStringLiteral("hover-surface")));
                painter->drawRoundedRect(r, 6, 6);
            }

            QColor tint = textColour;
            if (over && danger) tint = colors.color(QStringLiteral("selected-text"));
            else if (on)        tint = colors.color(QStringLiteral("accent"));   // a pinned message's pin
            else                tint.setAlpha(over ? 255 : 165);

            const QPoint topLeft = r.center() - QPoint(iconSize / 2 - 1, iconSize / 2 - 1);
            painter->drawPixmap(QRect(topLeft, QSize(iconSize, iconSize)),
                                tintedIcon(iconPath, iconSize, tint));
        };

        drawBtn(deleteButtonRect(rect, index), kTrashIcon,  true);
        drawBtn(editButtonRect(rect, index),   kPencilIcon, false);
        drawBtn(pinButtonRect(rect, index),    kPinIcon,    false,
                index.data(UiMessageModel::PinnedRole).toBool());
        drawBtn(threadButtonRect(rect, index), kThreadIcon, false);
        drawBtn(reactButtonRect(rect, index),  kReactIcon,  false);
        drawBtn(replyButtonRect(rect, index),  kReplyIcon,  false);
        drawBtn(forwardButtonRect(rect, index), kForwardIcon, false);
        drawBtn(moreButtonRect(rect, index),   kMoreIcon,   false);
        drawBtn(calendarButtonRect(rect, index), kCalendarIcon, false);

        painter->setRenderHint(QPainter::Antialiasing, false);
    }
    painter->restore();
}

// --- Reactions and stickers ---

int UiMessageDelegate::contentBottom(const QStyleOptionViewItem& option, const QModelIndex& index,
                                     const CachedLayout* layout) const {
    // A forward's box goes round all of it, its link under it.
    const int foot = forwardFrame(index, option.font).foot;

    const PreviewCard card = previewCard(option, index);
    if (!card.card.isNull()) return previewOrigin(option, index, layout).y() + card.card.height() + foot;

    int filesHeight = 0;
    if (!fileCards(option, index, &filesHeight).isEmpty()) return filesOrigin(option, index, layout).y() + filesHeight + foot;

    const auto attachments = index.data(UiMessageModel::AttachmentsRole).value<QVector<Attachment>>();
    if (!attachments.isEmpty() && !index.data(UiMessageModel::DeletedRole).toBool()) {
        int height = 0;
        layoutImages(attachments, availableContentWidth(option.rect, index), &height);
        return imagesOrigin(option, index, layout).y() + height + foot;
    }

    return contentOrigin(option, index).y() + textHeight(layout, index) + foot;
}

bool UiMessageDelegate::isForwardBox(const QModelIndex& index) {
    return index.data(UiMessageModel::ForwardRole).isValid() && !index.data(UiMessageModel::DeletedRole).toBool();
}

UiMessageDelegate::ForwardFrame UiMessageDelegate::forwardFrame(const QModelIndex& index, const QFont& font) const {
    if (!isForwardBox(index)) return {};

    // A line over the copy; under it, for a channel's message, a line with its link.
    const int line = QFontMetrics(smallFontFor(font)).height();
    const QVariantMap source = index.data(UiMessageModel::ForwardRole).toMap();
    // A saved note's: where from with its link, then who wrote it; nothing under it.
    if (source.value(QStringLiteral("saved")).toBool())
        return ForwardFrame{ FWD_PAD_Y + std::max(line, SAVED_BADGE) + SAVED_LINE_GAP + SAVED_AVATAR + FWD_GAP, FWD_PAD_Y };
    const bool dm = source.value(QStringLiteral("dm")).toBool();
    return ForwardFrame{ FWD_PAD_Y + line + FWD_GAP, dm ? FWD_PAD_Y : FWD_GAP + line + FWD_PAD_Y };
}

QRect UiMessageDelegate::forwardBox(const QStyleOptionViewItem& option, const QModelIndex& index, const CachedLayout* layout) const {
    const ForwardFrame frame = forwardFrame(index, option.font);
    if (frame.head == 0) return {};

    const QPoint origin = contentOrigin(option, index);
    const int width = availableContentWidth(option.rect, index) + 2 * FWD_PAD_X;
    const int bottom = contentBottom(option, index, layout);
    return QRect(origin.x() - FWD_PAD_X, origin.y() - frame.head, width, bottom - (origin.y() - frame.head));
}

QRect UiMessageDelegate::forwardLinkOnScreen(const QRect& itemRect, const QModelIndex& index) const {
    if (!isForwardBox(index) || bulkModeActive_ || !forwardDescriber_) return {};

    const QVariantMap source = index.data(UiMessageModel::ForwardRole).toMap();
    const bool saved = source.value(QStringLiteral("saved")).toBool();
    if ((source.value(QStringLiteral("dm")).toBool() && !saved) || !forwardDescriber_(source).opens) return {};

    QStyleOptionViewItem row;
    row.rect = itemRect;
    row.font = lastFont_;
    const QStyleOptionViewItem option = bodyOption(row, index);
    const CachedLayout* layout = layoutAt(index, availableContentWidth(itemRect, index));
    const QRect box = forwardBox(option, index, layout);
    if (box.isNull()) return {};

    const QFont small = smallFontFor(lastFont_);
    const QFontMetrics fm(small);
    // A saved note's Jump ends its first line.
    if (saved) {
        const int width = fm.horizontalAdvance(tr("link.jump"));
        const int line = std::max(fm.height(), SAVED_BADGE);
        return QRect(box.right() - FWD_PAD_X - width, box.top() + FWD_PAD_Y + (line - fm.height()) / 2, width, fm.height())
            .adjusted(-3, -2, 3, 2);
    }
    const int width = fm.horizontalAdvance(tr("link.goToMessage"));
    const QRect link(box.left() + FWD_PAD_X, box.bottom() + 1 - FWD_PAD_Y - fm.height(), width, fm.height());
    // A little more than the words, to be easy to hit.
    return link.adjusted(-3, -2, 3, 2);
}

void UiMessageDelegate::paintForwardBox(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                                        const CachedLayout* layout) const {
    const QRect box = forwardBox(option, index, layout);
    if (box.isNull()) return;

    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QVariantMap source = index.data(UiMessageModel::ForwardRole).toMap();
    const bool dm = source.value(QStringLiteral("dm")).toBool();
    const ForwardSource from = forwardDescriber_ ? forwardDescriber_(source) : ForwardSource{};

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(colors.color(QStringLiteral("border")), 1));
    painter->setBrush(colors.surface(QStringLiteral("bg-elevated")));
    painter->drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
    painter->setRenderHint(QPainter::Antialiasing, false);

    if (source.value(QStringLiteral("saved")).toBool()) {
        paintSavedHead(painter, option, index, box, source, from);
        painter->restore();
        return;
    }

    // Its first line: the arrow, then where from, who wrote it, and when; cut to fit.
    const QFont small = smallFontFor(option.font);
    const QFontMetrics fm(small);
    const int lineTop = box.top() + FWD_PAD_Y;
    const QColor muted = colors.color(QStringLiteral("text-muted"));
    const QPixmap arrow = synapsys::ui::iconPixmap(u"fwd", FWD_ICON, muted, painter->device() ? painter->device()->devicePixelRatioF() : 1.0);
    painter->drawPixmap(QRect(box.left() + FWD_PAD_X, lineTop + (fm.height() - FWD_ICON) / 2, FWD_ICON, FWD_ICON), arrow);

    const QString when = DateTimeFormat::instance().messageTimestamp(
        QDateTime::fromMSecsSinceEpoch(source.value(QStringLiteral("sentMs")).toLongLong()).toLocalTime());
    const QString author = from.author.isEmpty() ? source.value(QStringLiteral("name")).toString() : from.author;
    const QString place = from.place.isEmpty() ? (dm ? tr("label.forwardFromDm") : tr("label.forwardFromChannel")) : from.place;
    const QVector<QPair<QString, QColor>> parts{
        { tr("label.forwardedFrom") + QLatin1Char(' '), muted },
        { place, from.opens ? colors.color(QStringLiteral("link")) : colors.color(QStringLiteral("text-primary")) },
        { QStringLiteral(" · ") + synapsys::text::displayName(author, synapsys::model::forward::kNameMax) + QStringLiteral(" · ") + when, muted } };

    painter->setFont(small);
    int x = box.left() + FWD_PAD_X + FWD_ICON + 6;
    const int right = box.right() - FWD_PAD_X;
    for (const auto& [text, colour] : parts) {
        if (x >= right) break;
        const QString shown = fm.elidedText(text, Qt::ElideRight, right - x);
        painter->setPen(colour);
        painter->drawText(QRect(x, lineTop, right - x, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, shown);
        x += fm.horizontalAdvance(shown);
    }

    // Its last line, for a channel's message: the way to the original, or why there is none.
    if (!dm) {
        const QRect line(box.left() + FWD_PAD_X, box.bottom() + 1 - FWD_PAD_Y - fm.height(), right - box.left() - FWD_PAD_X, fm.height());
        if (from.opens) {
            QFont link = small;
            const QRect hit = forwardLinkOnScreen(option.rect.adjusted(0, -bandsAboveHeight(index), 0, 0), index);
            link.setUnderline(index == hoveredIndex_ && hit.contains(hoveredPos_));
            painter->setFont(link);
            painter->setPen(colors.color(QStringLiteral("link")));
            painter->drawText(line, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(tr("link.goToMessage"), Qt::ElideRight, line.width()));
        } else {
            painter->setPen(colors.color(QStringLiteral("text-faint")));
            painter->drawText(line, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(tr("label.forwardNotOpen"), Qt::ElideRight, line.width()));
        }
    }
    painter->restore();
}

void UiMessageDelegate::paintSavedHead(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, const QRect& box,
                                       const QVariantMap& source, const ForwardSource& from) const {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QFont small = smallFontFor(option.font);
    const QFontMetrics fm(small);
    const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
    const QColor muted = colors.color(QStringLiteral("text-muted"));

    // Its first line: the server's badge, where it was saved from, and the way back to it at the end.
    const int lineHeight = std::max(fm.height(), SAVED_BADGE);
    const int top = box.top() + FWD_PAD_Y;
    const int right = box.right() - FWD_PAD_X;
    const QString server = source.value(QStringLiteral("server")).toString();
    int x = box.left() + FWD_PAD_X;
    const QString serverIcon = source.value(QStringLiteral("serverIcon")).toString();
    if (!serverIcon.isEmpty()) {
        // Its own icon, kept small with the note.
        static QCache<QString, QPixmap> icons(64);
        const QString key = QString::number(qHash(serverIcon)) + QLatin1Char('@') + QString::number(ratio);
        QPixmap* icon = icons.object(key);
        if (!icon) {
            QPixmap decoded;
            decoded.loadFromData(QByteArray::fromBase64(serverIcon.toLatin1()), "PNG");
            if (!decoded.isNull()) {
                icon = new QPixmap(decoded.scaled(QSize(SAVED_BADGE, SAVED_BADGE) * ratio, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
                icon->setDevicePixelRatio(ratio);
                icons.insert(key, icon);
            }
        }
        if (icon) {
            const QRect badge(x, top + (lineHeight - SAVED_BADGE) / 2, SAVED_BADGE, SAVED_BADGE);
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            QPainterPath clip;
            clip.addRoundedRect(QRectF(badge), 4, 4);
            painter->setClipPath(clip);
            painter->drawPixmap(badge, *icon);
            painter->restore();
            x = badge.right() + 1 + 6;
        }
    }
    if (!server.isEmpty() && x == box.left() + FWD_PAD_X) {
        const QRect badge(x, top + (lineHeight - SAVED_BADGE) / 2, SAVED_BADGE, SAVED_BADGE);
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(synapsys::ui::avatar::colorFor(server));
        painter->drawRoundedRect(badge, 4, 4);
        // A glyph sized to its badge, as an avatar's initial is to its circle.
        QFont letter = small;
        letter.setPixelSize(SAVED_BADGE * 9 / 16);
        letter.setWeight(QFont::Bold);
        painter->setFont(letter);
        painter->setPen(QColor(255, 255, 255));
        painter->drawText(badge, Qt::AlignCenter, synapsys::ui::avatar::initialOf(server));
        painter->setRenderHint(QPainter::Antialiasing, false);
        x = badge.right() + 1 + 6;
    }

    int linkLeft = right;
    painter->setFont(small);
    if (from.opens) {
        const QString jump = tr("link.jump");
        linkLeft = right - fm.horizontalAdvance(jump);
        QFont link = small;
        const QRect hit = forwardLinkOnScreen(option.rect.adjusted(0, -bandsAboveHeight(index), 0, 0), index);
        link.setUnderline(index == hoveredIndex_ && hit.contains(hoveredPos_));
        painter->setFont(link);
        painter->setPen(colors.color(QStringLiteral("link")));
        painter->drawText(QRect(linkLeft, top, right - linkLeft, lineHeight), Qt::AlignRight | Qt::AlignVCenter, jump);
        painter->setFont(small);
        linkLeft -= 12;
    }
    const QString place = from.place.isEmpty() ? source.value(QStringLiteral("place")).toString() : from.place;
    const QString where = server.isEmpty() ? tr("label.savedFrom").arg(place) : tr("label.savedFromOn").arg(place, server);
    painter->setPen(muted);
    painter->drawText(QRect(x, top, std::max(0, linkLeft - x), lineHeight), Qt::AlignLeft | Qt::AlignVCenter,
                      fm.elidedText(where, Qt::ElideRight, std::max(0, linkLeft - x)));

    // Its second: who wrote it, and when.
    const int second = top + lineHeight + SAVED_LINE_GAP;
    const QString author = synapsys::text::displayName(from.author.isEmpty() ? source.value(QStringLiteral("name")).toString() : from.author,
                                                       synapsys::model::forward::kNameMax);
    x = box.left() + FWD_PAD_X;
    // Their picture as it was when saved, still; or the one made for them.
    const QRect face(x, second, SAVED_AVATAR, SAVED_AVATAR);
    const QString avatar = source.value(QStringLiteral("avatar")).toString();
    painter->drawPixmap(face, synapsys::ui::avatar::of(author, avatar, SAVED_AVATAR, true));
    if (!avatar.isEmpty()) noteAvatar(face, avatar);
    x += SAVED_AVATAR + 8;

    QFont name = small;
    name.setWeight(QFont::DemiBold);
    const QFontMetrics nm(name);
    const QString shownName = nm.elidedText(author, Qt::ElideRight, std::max(0, right - x));
    painter->setFont(name);
    painter->setPen(colors.color(QStringLiteral("text-bright")));
    painter->drawText(QRect(x, second, right - x, SAVED_AVATAR), Qt::AlignLeft | Qt::AlignVCenter, shownName);
    x += nm.horizontalAdvance(shownName) + 8;

    const qint64 sent = source.value(QStringLiteral("sentMs")).toLongLong();
    if (sent > 0 && x < right) {
        painter->setFont(small);
        painter->setPen(colors.color(QStringLiteral("text-faint")));
        const QString when = DateTimeFormat::instance().messageTimestamp(QDateTime::fromMSecsSinceEpoch(sent).toLocalTime());
        painter->drawText(QRect(x, second, right - x, SAVED_AVATAR), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(when, Qt::ElideRight, right - x));
    }
}

void UiMessageDelegate::paintSavedMark(QPainter* painter, const QPoint& at, int size) const {
    const QPixmap mark = synapsys::ui::iconPixmap(u"save", size, synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-idle")),
                                                  painter->device() ? painter->device()->devicePixelRatioF() : 1.0);
    painter->drawPixmap(QRect(at, QSize(size, size)), mark);
}

QVector<UiMessageDelegate::ReactionChip> UiMessageDelegate::reactionChips(const QStyleOptionViewItem& option,
                                                                          const QModelIndex& index,
                                                                          const CachedLayout* layout, int* height) const {
    if (height) *height = 0;
    if (!layout || index.data(UiMessageModel::DeletedRole).toBool()) return {};

    // A post's along its card's foot, beside its links; any other's under what it says.
    int left = 0, top = 0, right = 0;
    if (isPostCard(index)) {
        const PostGeometry g = postGeometry(option.rect, index, option.font, layout);
        left = g.footer.left();
        top = g.footer.top();
        right = g.reactionsRight;
    } else {
        left = contentOrigin(option, index).x();
        top = contentBottom(option, index, layout) + REACTIONS_GAP;
        right = left + availableContentWidth(option.rect, index);
    }

    int bottom = top;
    const QVector<ReactionChip> chips = placeReactionChips(index, option.font, left, top, right, &bottom);
    if (height && !chips.isEmpty()) *height = bottom - top + REACTIONS_GAP;
    return chips;
}

QVector<UiMessageDelegate::ReactionChip> UiMessageDelegate::placeReactionChips(const QModelIndex& index, const QFont& font,
                                                                               int left, int top, int right, int* bottom) const {
    QVector<ReactionChip> chips;
    if (bottom) *bottom = top;
    const auto reactions = index.data(UiMessageModel::ReactionsRole).value<QVector<synapsys::model::Reaction>>();

    // A post always offers one, first along its foot; anything else once it has some.
    const bool post = isPostCard(index);
    if (reactions.isEmpty() && !post) return chips;

    const auto* model = qobject_cast<const UiMessageModel*>(index.model());
    const quint64 me = model ? model->ownUserId() : 0;
    QFont countFont = font;
    countFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, countFont);
    countFont.setBold(true);
    const QFontMetrics fm(countFont);

    int x = left, y = top;
    auto place = [&](int width) {
        if (x > left && x + width > right) { x = left; y += CHIP_H + CHIP_GAP; }
        const QRect r(x, y, width, CHIP_H);
        x += width + CHIP_GAP;
        return r;
    };

    if (post) {
        ReactionChip add;
        add.rect = place(CHIP_H + 10);
        chips.append(add);
    }

    for (const auto& r : reactions) {
        // One whose server emoji is gone is not shown; the server takes it off too.
        const quint64 custom = synapsys::model::expressions::customReactionId(r.key);
        if (custom != 0 && !synapsys::utils::ExpressionCatalog::instance().byId(custom)) continue;

        const int count = r.total();
        ReactionChip chip;
        chip.key = r.key;
        chip.count = count;
        chip.mine = me != 0 && r.users.contains(me);
        chip.rect = place(8 + CHIP_EMOJI + 5 + fm.horizontalAdvance(QString::number(count)) + 9);
        chips.append(chip);
    }

    if (chips.isEmpty()) return chips;

    // Room for the chip that adds one, shown while the row is pointed at.
    if (!post) {
        ReactionChip add;
        add.rect = place(CHIP_H + 10);
        chips.append(add);
    }

    if (bottom) *bottom = y + CHIP_H;
    return chips;
}

QVector<UiMessageDelegate::ReactionChip> UiMessageDelegate::reactionChipsOnScreen(const QRect& itemRect,
                                                                                  const QModelIndex& index) const {
    if (!index.isValid() || bulkModeActive_) return {};

    QStyleOptionViewItem option;
    option.rect = itemRect;
    option.rect.setTop(itemRect.top() + bandsAboveHeight(index));
    option.font = lastFont_;

    const CachedLayout* layout = layoutAt(index, availableContentWidth(itemRect, index));
    return reactionChips(option, index, layout, nullptr);
}

namespace {
    /**
     * @brief A written emoji drawn as a picture of what is visible of it, at most @p edge across.
     *
     * The emoji font leaves room above and below its glyphs that differs from
     * one to the next; without it the emoji centres in a box as a picture does.
     */
    QPixmap writtenEmojiPicture(const QString& glyph, int edge, qreal ratio) {
        static QHash<QString, QPixmap> cache;
        const QString key = glyph + QLatin1Char('|') + QString::number(edge) + QLatin1Char('|') + QString::number(ratio);
        if (const auto it = cache.constFind(key); it != cache.constEnd()) return *it;
        if (cache.size() > 512) cache.clear();

        // Drawn large on a canvas with room around it, then cut to what shows.
        const int canvas = qCeil(edge * ratio * 2);
        QImage image(canvas, canvas, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        {
            QPainter p(&image);
            QFont f = EmojiFont::font();
            f.setPixelSize(qRound(edge * ratio));
            p.setFont(f);
            p.drawText(image.rect(), Qt::AlignCenter, glyph);
        }

        int left = canvas, top = canvas, right = -1, bottom = -1;
        for (int y = 0; y < canvas; ++y) {
            const auto* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
            for (int x = 0; x < canvas; ++x)
                if (qAlpha(line[x]) > 8) {
                    left = std::min(left, x); right = std::max(right, x);
                    top = std::min(top, y); bottom = std::max(bottom, y);
                }
        }

        QPixmap out;
        if (right >= 0) {
            const QImage visible = image.copy(QRect(QPoint(left, top), QPoint(right, bottom)))
                                       .scaled(QSize(edge, edge) * ratio, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            out = QPixmap::fromImage(visible);
            out.setDevicePixelRatio(ratio);
        }

        cache.insert(key, out);
        return out;
    }
}

void UiMessageDelegate::paintReactionEmoji(QPainter* painter, const QRect& box, const QString& key, qreal ratio) {
    const quint64 custom = synapsys::model::expressions::customReactionId(key);
    const QPixmap pm = custom ? synapsys::utils::ExpressionCatalog::instance().picture(custom, box.width(), ratio, true)
                              : writtenEmojiPicture(key, box.width(), ratio);
    if (pm.isNull()) return;

    // Either way centred on what shows of it, so it sits level with the count.
    const QSizeF shown = QSizeF(pm.size() / pm.devicePixelRatio()).scaled(QSizeF(box.size()), Qt::KeepAspectRatio);
    const QPointF centre = QRectF(box).center();
    painter->drawPixmap(QRectF(centre - QPointF(shown.width() / 2, shown.height() / 2), shown), pm, QRectF(pm.rect()));
}

void UiMessageDelegate::paintReactions(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                                       const CachedLayout* layout) const {
    const QVector<ReactionChip> chips = reactionChips(option, index, layout, nullptr);
    if (chips.isEmpty()) return;

    const auto& colors = synapsys::theme::ThemeColors::instance();
    const bool rowHovered = index == hoveredIndex_ && !bulkModeActive_;
    const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
    QFont countFont = option.font;
    countFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, countFont);
    countFont.setBold(true);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    for (const ReactionChip& chip : chips) {
        const bool over = rowHovered && chip.rect.contains(hoveredPos_);

        if (chip.key.isEmpty()) {
            // The chip that adds one: on a post always, elsewhere only while the row is pointed at.
            if (!rowHovered && !isPostCard(index)) continue;
            painter->setPen(QPen(colors.color(over ? QStringLiteral("border-hover") : QStringLiteral("border")), 1));
            painter->setBrush(colors.surface(QStringLiteral("bg-elevated")));
            painter->drawRoundedRect(QRectF(chip.rect).adjusted(0.5, 0.5, -0.5, -0.5), CHIP_H / 2.0, CHIP_H / 2.0);
            QColor tint = colors.color(QStringLiteral("text-primary"));
            tint.setAlpha(over ? 255 : 165);
            const int icon = CHIP_EMOJI - 2;
            painter->drawPixmap(QRect(chip.rect.center() - QPoint(icon / 2 - 1, icon / 2 - 1), QSize(icon, icon)),
                                tintedIcon(kReactIcon, icon, tint));
            continue;
        }

        QColor fill = chip.mine ? colors.color(QStringLiteral("accent")) : colors.surface(QStringLiteral("bg-elevated"));
        if (chip.mine) fill.setAlpha(55);
        QColor edge = chip.mine ? colors.color(QStringLiteral("accent"))
                                : colors.color(over ? QStringLiteral("border-hover") : QStringLiteral("border"));
        painter->setPen(QPen(edge, 1));
        painter->setBrush(fill);
        painter->drawRoundedRect(QRectF(chip.rect).adjusted(0.5, 0.5, -0.5, -0.5), CHIP_H / 2.0, CHIP_H / 2.0);

        const qreal middle = QRectF(chip.rect).center().y();
        paintReactionEmoji(painter, QRect(chip.rect.left() + 8, qRound(middle - CHIP_EMOJI / 2.0), CHIP_EMOJI, CHIP_EMOJI),
                           chip.key, ratio);
        if (synapsys::model::expressions::customReactionId(chip.key) != 0) movingEmoji_.insert(paintingId_);

        painter->setFont(countFont);
        painter->setPen(colors.color(chip.mine ? QStringLiteral("text-bright") : QStringLiteral("text-primary")));
        // Its digits centred, rather than its line with the room below for descenders.
        painter->drawText(QPointF(chip.rect.left() + 8 + CHIP_EMOJI + 5, middle + QFontMetricsF(countFont).capHeight() / 2),
                          QString::number(chip.count));
    }
    painter->restore();
}

QRect UiMessageDelegate::threadChipRect(const QStyleOptionViewItem& option, const QModelIndex& index,
                                        const CachedLayout* layout) const {
    // A post's is the link at its foot, there before the first comment too.
    if (isPostCard(index))
        return layout ? postGeometry(option.rect, index, option.font, layout).comments.adjusted(-4, -3, 4, 3) : QRect();

    // A forum post's thread is what is open: no chip leads to it.
    if (isForumOpening(index)) return {};
    if (!layout || index.data(UiMessageModel::DeletedRole).toBool()
        || index.data(UiMessageModel::ThreadIdRole).toString().isEmpty())
        return {};

    int reactionsHeight = 0;
    reactionChips(option, index, layout, &reactionsHeight);
    const int top = contentBottom(option, index, layout) + reactionsHeight + THREAD_CHIP_GAP;
    const int width = std::min(availableContentWidth(option.rect, index), THREAD_CHIP_W);
    return QRect(contentOrigin(option, index).x(), top, width, THREAD_CHIP_H);
}

QRect UiMessageDelegate::threadChipOnScreen(const QRect& itemRect, const QModelIndex& index) const {
    if (!index.isValid() || bulkModeActive_) return {};

    QStyleOptionViewItem option;
    option.rect = itemRect;
    option.rect.setTop(itemRect.top() + bandsAboveHeight(index));
    option.font = lastFont_;

    const CachedLayout* layout = layoutAt(index, availableContentWidth(itemRect, index));
    return threadChipRect(option, index, layout);
}

void UiMessageDelegate::paintThreadChip(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                                        const CachedLayout* layout) const {
    const QRect chip = threadChipRect(option, index, layout);
    if (chip.isNull()) return;

    const ThreadInfo info = threadInfo_ ? threadInfo_(index.data(UiMessageModel::ThreadIdRole).toString()) : ThreadInfo{};
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const bool over = index == hoveredIndex_ && !bulkModeActive_ && chip.contains(hoveredPos_);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(colors.color(over ? QStringLiteral("border-hover") : QStringLiteral("border")), 1));
    painter->setBrush(colors.surface(QStringLiteral("bg-elevated")));
    painter->drawRoundedRect(QRectF(chip).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);

    const int icon = 16;
    QColor tint = colors.color(QStringLiteral("text-primary"));
    tint.setAlpha(over ? 255 : 180);
    painter->drawPixmap(QRect(chip.left() + 10, chip.center().y() - icon / 2 + 1, icon, icon), tintedIcon(kThreadIcon, icon, tint));

    int x = chip.left() + 10 + icon + 8;
    const int right = chip.right() - 12;
    QFont nameFont = option.font;
    nameFont.setBold(true);
    QFont small = option.font;
    small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
    const QFontMetrics nfm(nameFont), sfm(small);

    // What it is called, then how much has been said in it, as much of each as fits. A private
    // thread this account is not in says only that it is one.
    const QString count = info.name.isEmpty() ? QString()
        : !info.note.isEmpty() ? info.note : tr("label.threadChipMessages").arg(info.messages);
    const int countWidth = count.isEmpty() ? 0 : sfm.horizontalAdvance(count) + 10;
    const QString name = info.hidden ? tr("label.threadChipPrivate")
                       : info.name.isEmpty() ? tr("label.threadChipUnknown") : info.name;
    const QString shown = nfm.elidedText(name, Qt::ElideRight, std::max(0, right - x - countWidth));

    painter->setFont(nameFont);
    painter->setPen(colors.color(info.name.isEmpty() ? QStringLiteral("text-muted") : QStringLiteral("text-bright")));
    painter->drawText(QRect(x, chip.top(), std::max(0, right - x), chip.height()), Qt::AlignLeft | Qt::AlignVCenter, shown);
    x += nfm.horizontalAdvance(shown) + 10;

    if (!count.isEmpty() && x < right) {
        painter->setFont(small);
        painter->setPen(colors.color(QStringLiteral("text-muted")));
        painter->drawText(QRect(x, chip.top(), right - x, chip.height()), Qt::AlignLeft | Qt::AlignVCenter,
                          sfm.elidedText(count, Qt::ElideRight, right - x));
    }

    painter->restore();
}

// --- Announcement posts ---

bool UiMessageDelegate::isPost(const QModelIndex& index) {
    return index.data(UiMessageModel::PostTitleRole).isValid();
}

bool UiMessageDelegate::isPostCard(const QModelIndex& index) const {
    // A deleted post is a tombstone like any other message's; a forum thread's opening post is a message under a title.
    return index.isValid() && isPost(index) && !index.data(UiMessageModel::DeletedRole).toBool() && !isForumOpening(index);
}

// --- Forum threads ---

namespace {
    QFont forumTitleFont(const QFont& font) {
        QFont f = font;
        f.setBold(true);
        f = synapsys::theme::textFont(synapsys::theme::Text::Display, f);
        return f;
    }

    QFont forumTagFont(const QFont& font) {
        QFont f = font;
        f = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, f);
        return f;
    }

    /** @brief A forum's side of the content, as message rows are inset. */
    constexpr int kForumInset = 16;

    QFont answerOrderFont(const QFont& font) {
        QFont f = font;
        f = synapsys::theme::textFont(synapsys::theme::Text::Meta, f);
        return f;
    }

    /** @return Where the line under a question says how its answers are ordered, and the arrow after it. */
    QRect answerOrderBox(const QRect& band, const QFont& small, const QString& words) {
        const QFontMetrics fm(small);
        constexpr int kChevron = 12;
        const QRect r = band.adjusted(kForumInset, 0, -kForumInset, 0);
        const int width = fm.horizontalAdvance(words) + kChevron + 4;
        return QRect(r.right() - width + 1, r.center().y() - fm.height() / 2, width, fm.height());
    }
}

bool UiMessageDelegate::isForumOpening(const QModelIndex& index) const {
    // A blocked person's post shows no title or tags either, only the placeholder.
    return forumMode_ && index.isValid() && index.data(UiMessageModel::ForumStateRole).isValid()
        && blockedState(index) == static_cast<int>(UiMessageModel::Blocked::None);
}

bool UiMessageDelegate::isForumSolution(const QModelIndex& index) const {
    return forumMode_ && !forumSolutionId_.isEmpty() && index.isValid() && !index.data(UiMessageModel::DeletedRole).toBool()
        && index.data(UiMessageModel::MessageIdRole).toString() == forumSolutionId_;
}

int UiMessageDelegate::forumHeadHeight(const QModelIndex& index, const QFont& font, int width) const {
    if (!isForumOpening(index)) return 0;

    const QJsonObject state = index.data(UiMessageModel::ForumStateRole).toJsonObject();
    const bool chips = !state["tags"].toArray().isEmpty() || state.contains(QStringLiteral("solutionId")) || state["locked"].toBool()
                    || state.contains(QStringLiteral("duplicateOf")) || forumMenu_;
    const int across = std::max(80, width - 2 * kForumInset);
    const QString title = index.data(UiMessageModel::PostTitleRole).toString();
    const int titleHeight = title.isEmpty() ? 0
        : QFontMetrics(forumTitleFont(font)).boundingRect(QRect(0, 0, across, 100000), Qt::TextWordWrap, title).height();
    return 14 + (chips ? FORUM_TAG_H + 8 : 0) + titleHeight + 4;
}

void UiMessageDelegate::paintForumHead(QPainter* painter, const QRect& band, const QModelIndex& index, const QFont& font) const {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QJsonObject state = index.data(UiMessageModel::ForumStateRole).toJsonObject();
    const int left = band.left() + kForumInset;
    const int across = std::max(80, band.width() - 2 * kForumInset);
    int y = band.top() + 14;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    // Its tags, then whether it is solved.
    const QFont tagFont = forumTagFont(font);
    const QFontMetrics tm(tagFont);
    const QJsonArray tags = state["tags"].toArray();
    const bool solved = state.contains(QStringLiteral("solutionId"));
    const bool duplicate = state.contains(QStringLiteral("duplicateOf"));
    const bool locked = state["locked"].toBool() && !duplicate;
    if (!tags.isEmpty() || solved || locked || duplicate || forumMenu_) {
        int x = left;
        painter->setFont(tagFont);
        for (const QJsonValue& v : tags) {
            const QString name = forumTagName_ ? forumTagName_(v.toString()) : QString();
            if (name.isEmpty()) continue;

            const QRect chip(x, y, tm.horizontalAdvance(name) + 16, FORUM_TAG_H);
            painter->setPen(QPen(colors.color(QStringLiteral("border")), 1));
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(QRectF(chip).adjusted(0.5, 0.5, -0.5, -0.5), FORUM_TAG_H / 2.0, FORUM_TAG_H / 2.0);
            painter->setPen(colors.color(QStringLiteral("text-muted")));
            painter->drawText(chip, Qt::AlignCenter, name);
            x = chip.right() + 7;
        }

        // How it stands: solved or answered, locked, a duplicate.
        QFont badgeFont = tagFont;
        badgeFont.setBold(true);
        auto badge = [&](const QString& words, const QColor& tone) {
            const QRect box(x, y, QFontMetrics(badgeFont).horizontalAdvance(words) + 14, FORUM_TAG_H);
            QColor fill = tone;
            fill.setAlpha(40);
            painter->setPen(Qt::NoPen);
            painter->setBrush(fill);
            painter->drawRoundedRect(box, 4, 4);
            painter->setFont(badgeFont);
            painter->setPen(tone);
            painter->drawText(box, Qt::AlignCenter, words);
            x = box.right() + 7;
        };
        if (solved) badge(forumAnswers_ ? tr("label.forumAnswered") : tr("label.forumSolved"), colors.color(QStringLiteral("status-online")));
        if (locked) badge(tr("label.forumLocked"), colors.color(QStringLiteral("text-muted")));
        if (duplicate) badge(tr("label.forumDuplicate"), colors.color(QStringLiteral("status-idle")));

        // What may be done to it, behind a button at the end of the row.
        if (forumMenu_) {
            const QRect button(band.right() - kForumInset - kForumMenu + 1, y + FORUM_TAG_H / 2 - kForumMenu / 2, kForumMenu, kForumMenu);
            painter->setPen(Qt::NoPen);
            painter->setBrush(colors.surface(QStringLiteral("bg-elevated")));
            painter->drawRoundedRect(button, 8, 8);
            const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
            painter->drawPixmap(button.center() - QPoint(8, 8) + QPoint(1, 1),
                                synapsys::ui::iconPixmap(u"more", 16, colors.color(QStringLiteral("text-primary")), ratio));
        }

        y += FORUM_TAG_H + 8;
    }

    // Its title, as large as a page's.
    const QString title = index.data(UiMessageModel::PostTitleRole).toString();
    if (!title.isEmpty()) {
        const QFont titleFont = forumTitleFont(font);
        const QRect box = QFontMetrics(titleFont).boundingRect(QRect(left, y, across, 100000), Qt::TextWordWrap, title);
        painter->setFont(titleFont);
        painter->setPen(colors.color(QStringLiteral("text-bright")));
        painter->drawText(QRect(left, y, across, box.height()), Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop, title);
    }
    painter->restore();
}

int UiMessageDelegate::bandsBelowHeight(const QModelIndex& index) const {
    return (isForumOpening(index) ? FORUM_REPLIES : 0) + sendLineHeight(index);
}

// --- A hub post's quiet row (17g-5) ---

bool UiMessageDelegate::isHubQuietRow(const QModelIndex& index) {
    return index.data(UiMessageModel::MessageIdRole).toString().startsWith(QLatin1String("divider-hubquiet-"));
}

int UiMessageDelegate::hubQuietRowHeight(const QFont& font) {
    // The board's box: 4 px over and under it, 6 px inside, one fine line, at least the shield's 14 px.
    const QFontMetrics fm(synapsys::theme::textFont(synapsys::theme::Text::FinePrint, font));
    return 4 + 6 + std::max(fm.height(), 14) + 6 + 4;
}

QRect UiMessageDelegate::hubQuietBox(const QRect& row) {
    // 4 px 12 px 4 px 64 px out, under the text column like the board.
    return row.adjusted(64, 4, -12, -4);
}

QRect UiMessageDelegate::hubQuietWhyRect(const QRect& row, const QFont& font) const {
    const QFont fine = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, font);
    const QFontMetrics fm(fine);
    const QRect box = hubQuietBox(row);
    const int w = fm.horizontalAdvance(tr("action.quietWhy"));
    return QRect(box.right() - 10 - w - 2, box.top(), w + 4, box.height());
}

void UiMessageDelegate::paintHubQuietRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QRect box = hubQuietBox(option.rect);
    const QFont fine = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, option.font);
    const QFontMetrics fm(fine);
    const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;

    // A dashed frame, 6 px corners, nothing filled: a post not shown is quiet.
    painter->setRenderHint(QPainter::Antialiasing, true);
    QPen dash(colors.color(QStringLiteral("border-hover")), 1, Qt::DashLine);
    painter->setPen(dash);
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);

    // The shield, the words, and Why? at the right end.
    const QColor muted = colors.color(QStringLiteral("text-muted"));
    int x = box.left() + 10;
    painter->drawPixmap(QPoint(x, box.center().y() - 7), synapsys::ui::iconPixmap(u"shield-alert", 14, muted, ratio));
    x += 14 + 8;
    const QRect why = hubQuietWhyRect(option.rect, option.font);
    painter->setFont(fine);
    painter->setPen(muted);
    const QString words = fm.elidedText(index.data(UiMessageModel::ContentRole).toString(), Qt::ElideRight, std::max(0, why.left() - 8 - x));
    painter->drawText(QRect(x, box.top(), fm.horizontalAdvance(words) + 1, box.height()), Qt::AlignLeft | Qt::AlignVCenter, words);
    painter->setPen(why.contains(hoveredPos_) ? colors.color(QStringLiteral("text-bright")) : colors.color(QStringLiteral("link")));
    painter->drawText(why, Qt::AlignCenter, tr("action.quietWhy"));
}

// --- A send's state line (17g-2b) ---

UiMessageDelegate::SendLineView UiMessageDelegate::sendLineOf(const QModelIndex& index) const {
    if (!sendLine_ || index.data(UiMessageModel::SendStateRole).toInt() == 0) return {};
    return sendLine_(index);
}

int UiMessageDelegate::sendLineHeight(const QModelIndex& index) const {
    if (sendLineOf(index).kind == SendLineKind::None) return 0;
    return QFontMetrics(synapsys::theme::textFont(synapsys::theme::Text::FinePrint, lastFont_)).height() + kSendLinePad;
}

QRect UiMessageDelegate::sendLineRetryRect(const QRect& row, const QModelIndex& index) const {
    const SendLineView line = sendLineOf(index);
    if (line.kind != SendLineKind::NotSent || !line.retry) return {};

    // As paintSendLine() lays it out: the icon, "Not sent", 8 px, "Retry".
    const QFont fine = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, lastFont_);
    const QFontMetrics fm(fine);
    const int band = sendLineHeight(index);
    const int x = textColumnX(row) + kSendLineIcon + 4 + fm.horizontalAdvance(line.text.isEmpty() ? tr("label.notSent") : line.text) + 8;
    return QRect(x - 2, row.bottom() + 1 - band, fm.horizontalAdvance(tr("action.retry")) + 4, band);
}

void UiMessageDelegate::paintSendLine(QPainter* painter, const QRect& band, const QModelIndex& index, const QFont& font) const {
    const SendLineView line = sendLineOf(index);
    if (line.kind == SendLineKind::None) return;

    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QFont fine = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, font);
    const QFontMetrics fm(fine);
    const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
    const int textTop = band.top();
    const int lineH = fm.height();
    int x = textColumnX(band);

    painter->save();
    painter->setFont(fine);
    if (line.kind == SendLineKind::Waiting) {
        // The clock and the words in the warning color (board PlexusDM).
        const QColor warn = colors.color(QStringLiteral("warning-icon"));
        painter->drawPixmap(QPoint(x, textTop + (lineH - kSendLineIcon) / 2), synapsys::ui::iconPixmap(u"timeout", kSendLineIcon, warn, ratio));
        x += kSendLineIcon + 4;
        // One call: an alias holding "%2" stays an alias.
        const QString words = fm.elidedText(line.text.isEmpty() ? tr("label.waitingFor").arg(line.alias) : line.text, Qt::ElideRight,
                                            std::max(0, band.right() - 12 - x));
        painter->setPen(warn);
        painter->drawText(QRect(x, textTop, fm.horizontalAdvance(words) + 1, lineH), Qt::AlignLeft | Qt::AlignVCenter, words);
    } else {
        // "Not sent" in the danger color, then Retry; why, on hover.
        const QColor danger = colors.color(QStringLiteral("danger"));
        painter->drawPixmap(QPoint(x, textTop + (lineH - kSendLineIcon) / 2), synapsys::ui::iconPixmap(u"alert-circle", kSendLineIcon, danger, ratio));
        x += kSendLineIcon + 4;
        const QString notSent = line.text.isEmpty() ? tr("label.notSent") : line.text;
        painter->setPen(danger);
        painter->drawText(QRect(x, textTop, fm.horizontalAdvance(notSent) + 1, lineH), Qt::AlignLeft | Qt::AlignVCenter, notSent);
        x += fm.horizontalAdvance(notSent) + 8;
        if (!line.retry) {
            painter->restore();
            return;
        }
        QFont link = fine;
        link.setUnderline(true);
        painter->setFont(link);
        const QRect retry = sendLineRetryRect(band, index);
        painter->setPen(retry.contains(hoveredPos_) ? colors.color(QStringLiteral("text-bright")) : colors.color(QStringLiteral("link")));
        painter->drawText(QRect(x, textTop, fm.horizontalAdvance(tr("action.retry")) + 1, lineH), Qt::AlignLeft | Qt::AlignVCenter,
                          tr("action.retry"));
    }
    painter->restore();
}

void UiMessageDelegate::paintRepliesBand(QPainter* painter, const QRect& band, const QModelIndex& index, const QFont& font) const {
    const int replies = index.data(UiMessageModel::ForumStateRole).toJsonObject()["replies"].toInt();

    // A question's answers: how many on the left, in what order on the right.
    if (forumAnswers_) {
        const auto& colors = synapsys::theme::ThemeColors::instance();
        QFont head = font;
        head.setBold(true);
        head = synapsys::theme::textFont(synapsys::theme::Text::Meta, head);
        head.setCapitalization(QFont::AllUppercase);
        head.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
        const QString count = replies == 0 ? tr("label.forumNoAnswers")
                            : replies == 1 ? tr("label.forumOneAnswer") : tr("label.forumAnswers").arg(replies);
        const QRect r = band.adjusted(kForumInset, 0, -kForumInset, 0);

        painter->save();
        painter->setFont(head);
        painter->setPen(colors.color(QStringLiteral("text-muted")));
        painter->drawText(r, Qt::AlignLeft | Qt::AlignVCenter, count);

        const QFont small = answerOrderFont(font);
        const QRect at = answerOrderBox(band, small, answerOrder_);
        const int chevron = 12;
        const int words = at.width() - chevron - 4;
        painter->setFont(small);
        painter->setPen(colors.color(QStringLiteral("text-muted")));
        painter->drawText(QRect(at.left(), at.top(), words, at.height()), Qt::AlignLeft | Qt::AlignVCenter, answerOrder_);
        const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        painter->drawPixmap(QPoint(at.right() - chevron + 1, at.center().y() - chevron / 2),
                            synapsys::ui::iconPixmap(u"chevron-down", chevron, colors.color(QStringLiteral("text-muted")), ratio));
        painter->restore();
        return;
    }

    const QString words = replies == 0 ? tr("label.forumNoReplies")
                        : replies == 1 ? tr("label.forumOneReply") : tr("label.forumReplies").arg(replies);

    QFont f = font;
    f = synapsys::theme::textFont(synapsys::theme::Text::Meta, f);
    const QFontMetrics fm(f);
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QRect r = band.adjusted(kForumInset, 0, -kForumInset, 0);
    const int y = r.center().y();
    const int textWidth = fm.horizontalAdvance(words);
    const int textLeft = r.center().x() - textWidth / 2;

    painter->save();
    painter->setPen(colors.color(QStringLiteral("border")));
    if (textLeft - 12 > r.left()) painter->drawLine(r.left(), y, textLeft - 12, y);
    if (textLeft + textWidth + 12 < r.right()) painter->drawLine(textLeft + textWidth + 12, y, r.right(), y);
    painter->setFont(f);
    painter->setPen(colors.color(QStringLiteral("text-muted")));
    painter->drawText(r, Qt::AlignCenter, words);
    painter->restore();
}

// --- Answers of a question and answer post ---

bool UiMessageDelegate::isAnswer(const QModelIndex& index) const {
    return forumMode_ && forumAnswers_ && index.isValid() && index.data(UiMessageModel::AnswerVotesRole).toInt() >= 0
        && !index.data(UiMessageModel::DividerRole).toBool() && blockedState(index) == static_cast<int>(UiMessageModel::Blocked::None);
}

QStyleOptionViewItem UiMessageDelegate::answerOption(const QStyleOptionViewItem& row, const QModelIndex& index) const {
    if (!isAnswer(index)) return row;

    // Beside its votes, inside its card, its actions with it.
    QStyleOptionViewItem inside = row;
    inside.rect = QRect(row.rect.left() + kAnswerSide + kVoteColumn, row.rect.top() + kAnswerGap,
                        std::max(0, row.rect.width() - 2 * kAnswerSide - kVoteColumn - 4), std::max(0, row.rect.height() - 2 * kAnswerGap));
    return inside;
}

QRect UiMessageDelegate::answerCardRect(const QRect& row, const QModelIndex& index) const {
    if (!isAnswer(index)) return {};
    const int top = row.top() + bandsAboveHeight(index) + kAnswerGap / 2;
    const int bottom = row.bottom() - bandsBelowHeight(index) - kAnswerGap / 2;
    return QRect(row.left() + kAnswerSide, top, std::max(0, row.width() - 2 * kAnswerSide), std::max(0, bottom - top + 1));
}

QRect UiMessageDelegate::voteButtonRect(const QRect& row, const QModelIndex& index) const {
    const QRect card = answerCardRect(row, index);
    if (card.isNull()) return {};

    // Not on one's own.
    const auto* model = qobject_cast<const UiMessageModel*>(index.model());
    if (model && index.data(UiMessageModel::UserIdRole).toULongLong() == model->ownUserId()) return {};
    return QRect(card.left() + kVoteInset, card.top() + 10, 32, 28);
}

void UiMessageDelegate::paintAnswerCard(QPainter* painter, const QRect& row, const QModelIndex& index, const QFont& font) const {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QRect card = answerCardRect(row, index);
    if (card.isNull()) return;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    // The card; the accepted answer's green, and lined in it.
    const bool accepted = isForumSolution(index);
    const QColor green = colors.color(QStringLiteral("status-online"));
    QColor fill = accepted ? green : colors.surface(QStringLiteral("bg-elevated"));
    if (accepted) fill.setAlpha(26);
    painter->setPen(QPen(accepted ? green : colors.color(QStringLiteral("border")), accepted ? 2 : 1));
    painter->setBrush(fill);
    const qreal half = accepted ? 1.0 : 0.5;
    const QRectF edge = QRectF(card).adjusted(half, half, -half, -half);
    painter->drawRoundedRect(edge, 10, 10);

    // Pointed at: the theme's hover surface, inside the line.
    if (index == hoveredIndex_ && !bulkModeActive_) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(colors.surface(QStringLiteral("hover-surface")));
        painter->drawRoundedRect(edge.adjusted(half, half, -half, -half), 10 - half, 10 - half);
    }

    // Its votes: the button, lit when this account's is among them, and how many there are.
    const int votes = index.data(UiMessageModel::AnswerVotesRole).toInt();
    const bool voted = index.data(UiMessageModel::AnswerVotedRole).toBool();
    QRect button = voteButtonRect(row, index);
    const bool own = button.isNull();
    if (own) button = QRect(card.left() + kVoteInset, card.top() + 10, 32, 28);

    QColor ring = voted ? colors.color(QStringLiteral("accent")) : colors.color(QStringLiteral("border"));
    QColor wash = colors.color(QStringLiteral("accent"));
    wash.setAlpha(voted ? 50 : 0);
    if (own) ring.setAlpha(90);
    painter->setPen(QPen(ring, 1));
    painter->setBrush(wash);
    painter->drawRoundedRect(QRectF(button).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);

    const QColor glyph = own ? colors.color(QStringLiteral("text-faint"))
                       : voted ? colors.color(QStringLiteral("text-bright")) : colors.color(QStringLiteral("text-muted"));
    const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
    painter->drawPixmap(button.center() - QPoint(8, 8) + QPoint(1, 1), synapsys::ui::iconPixmap(u"vote-up", 16, glyph, ratio));

    QFont count = font;
    count.setBold(true);
    count = synapsys::theme::textFont(synapsys::theme::Text::Meta, count);
    painter->setFont(count);
    painter->setPen(colors.color(QStringLiteral("text-bright")));
    // Under the button, on its middle.
    painter->drawText(QRectF(button.left(), button.bottom() + 4, button.width(), QFontMetrics(count).height()),
                      Qt::AlignHCenter | Qt::AlignTop, QString::number(votes));
    painter->restore();
}

QRect UiMessageDelegate::forumMenuRect(const QRect& row, const QModelIndex& index) const {
    if (!forumMenu_ || !isForumOpening(index)) return {};
    const int head = forumHeadHeight(index, lastFont_, row.width());
    const int top = row.top() + bandsAboveHeight(index) - head + 14;
    return QRect(row.right() - kForumInset - kForumMenu + 1, top + FORUM_TAG_H / 2 - kForumMenu / 2, kForumMenu, kForumMenu);
}

QRect UiMessageDelegate::answerOrderRect(const QRect& row, const QModelIndex& index) const {
    if (!forumAnswers_ || !isForumOpening(index) || answerOrder_.isEmpty()) return {};
    const QRect band(row.left(), row.bottom() + 1 - FORUM_REPLIES, row.width(), FORUM_REPLIES);
    return answerOrderBox(band, answerOrderFont(lastFont_), answerOrder_).adjusted(-4, -4, 4, 4);
}

namespace {
    QFont postTitleFont(const QFont& font) {
        QFont f = font;
        f.setBold(true);
        f = synapsys::theme::textFont(synapsys::theme::Text::Display, f);
        return f;
    }

    QFont postSmallFont(const QFont& font) {
        QFont f = font;
        f = synapsys::theme::textFont(synapsys::theme::Text::Meta, f);
        return f;
    }

    /**
     * @return How large a post's cover is drawn, @p width at most: its own shape, so nothing shows
     * around it. Up to half as large again as it is, and no taller than a banner: one a little
     * taller is cut to fill it, one far taller drawn whole and narrower.
     */
    QSize coverSize(const Attachment& cover, int width) {
        if (width <= 0) return {};
        if (cover.width <= 0 || cover.height <= 0) return QSize(width, std::min(POST_COVER_DEF, width));

        const int w = static_cast<int>(std::min<qint64>(width, qint64(cover.width) * 3 / 2));
        const qint64 tall = qint64(w) * cover.height / cover.width;
        if (tall <= POST_COVER_MAX) return QSize(w, static_cast<int>(std::max<qint64>(1, tall)));
        if (tall * 3 <= POST_COVER_MAX * 4) return QSize(w, POST_COVER_MAX);
        return QSize(cover.width, cover.height).scaled(QSize(w, POST_COVER_MAX), Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    }
}

QRect UiMessageDelegate::postCard(const QRect& row) const {
    return QRect(row.left() + POST_MARGIN_X, row.top() + POST_GAP,
                 std::max(2 * POST_PAD_X + 40, row.width() - 2 * POST_MARGIN_X),
                 std::max(0, row.height() - 2 * POST_GAP));
}

namespace {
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

int UiMessageDelegate::postTextWidth(const QRect& row, const QModelIndex& index) const {
    const int inner = postCard(row).width() - 2 * POST_PAD_X;
    return coverBeside(index, inner) ? inner - sideCoverWidth(inner) - POST_SIDE_GAP : inner;
}

QString UiMessageDelegate::postCommentsText(const QModelIndex& index) const {
    const QString thread = index.data(UiMessageModel::ThreadIdRole).toString();
    const ThreadInfo info = threadInfo_ && !thread.isEmpty() ? threadInfo_(thread) : ThreadInfo{};

    // "Comment" until there is one, and again once the last is deleted.
    if (thread.isEmpty() || info.name.isEmpty() || info.messages <= 0) return tr("label.postComment");
    return info.messages == 1 ? tr("label.postOneComment") : tr("label.postComments").arg(info.messages);
}

UiMessageDelegate::PostGeometry UiMessageDelegate::postGeometry(const QRect& row, const QModelIndex& index,
                                                                const QFont& font, const CachedLayout* layout) const {
    PostGeometry g;
    const QRect card = postCard(row);
    const int inner = card.width() - 2 * POST_PAD_X;
    const int x = card.left() + POST_PAD_X;
    int y = card.top() + POST_PAD_Y;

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
        g.bodyHeight = textHeight(layout, index);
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
        g.bodyHeight = textHeight(layout, index);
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
        const bool own = model && index.data(UiMessageModel::UserIdRole).toULongLong() == model->ownUserId();
        const QString label = acks.value("mine").toBool() ? tr("button.gotItDone") : tr("button.gotIt");
        if (!own) g.gotIt = QRect(x, y, fm.horizontalAdvance(label) + 2 * 14, POST_ACK_H);
        const QString counted = acks.isEmpty() ? QStringLiteral("…")
                                               : tr("label.gotItCount").arg(acks.value("count").toInt()).arg(acks.value("total").toInt());
        const int textWidth = sm.horizontalAdvance(counted) + 2;
        g.ackText = QRect(x + inner - textWidth, y, textWidth, POST_ACK_H);
        const int barLeft = own ? x : g.gotIt.right() + 1 + 12;
        g.ackBar = QRect(barLeft, y + (POST_ACK_H - 4) / 2, std::max(0, g.ackText.left() - 12 - barLeft), 4);
        y += POST_ACK_H + POST_SECTION;

        if (acks.contains("missing")) {
            const int h = sm.height();
            const QString notYet = tr("label.notYet").arg(acks.value("missing").toArray().size());
            g.notYet = QRect(x, y, sm.horizontalAdvance(notYet) + 2, h);
            g.seeWho = QRect(g.notYet.right() + 1 + POST_LINK_GAP, y, sm.horizontalAdvance(tr("button.seeWho")) + 2, h);
            g.remind = QRect(g.seeWho.right() + 1 + POST_LINK_GAP, y, sm.horizontalAdvance(remindText(index)) + 2, h);
            if (acks.value("missing").toArray().isEmpty()) g.seeWho = g.remind = QRect();
            y += h + POST_SECTION;
        }
    }

    // Its foot: the reactions from the left; how many have commented, and "Read all", on the right.
    const QFontMetrics fm(font);
    const int linkHeight = fm.height();
    int right = x + inner;
    if (isFolded(index, layout)) {
        const int w = fm.horizontalAdvance(tr("button.readAll"));
        g.readAll = QRect(right - w, y, w, linkHeight);
        right -= w + POST_LINK_GAP;
    }

    const int commentsWidth = fm.horizontalAdvance(postCommentsText(index));
    g.comments = QRect(right - commentsWidth, y, commentsWidth, linkHeight);
    right -= commentsWidth + POST_LINK_GAP;
    g.reactionsRight = std::max(x + 3 * CHIP_H, right);

    int bottom = y;
    const bool reacted = !placeReactionChips(index, font, x, y, g.reactionsRight, &bottom).isEmpty();

    // The links level with the first row of reactions.
    const int firstRow = reacted ? CHIP_H : linkHeight;
    g.comments.moveTop(y + (firstRow - linkHeight) / 2);
    if (!g.readAll.isNull()) g.readAll.moveTop(g.comments.top());
    g.footer = QRect(x, y, inner, std::max(bottom - y, firstRow));
    y += g.footer.height() + POST_PAD_Y;

    g.card = QRect(card.left(), card.top(), card.width(), y - card.top());
    g.bottom = g.card.bottom() + 1 + POST_GAP;
    return g;
}

QString UiMessageDelegate::remindText(const QModelIndex& index) const {
    // Once every 12 hours: until then, when it was.
    const qint64 at = static_cast<qint64>(index.data(UiMessageModel::PostAcksRole).toJsonObject().value("remindedAt").toDouble());
    const qint64 since = QDateTime::currentMSecsSinceEpoch() - at;
    if (at <= 0 || since >= synapsys::model::posts::kRemindEveryMs) return tr("button.remindThem");
    const qint64 hours = since / (3600 * 1000);
    return hours < 1 ? tr("label.remindedJustNow") : tr("label.remindedHoursAgo").arg(hours);
}

UiMessageDelegate::PostGeometry UiMessageDelegate::postAckOnScreen(const QRect& itemRect, const QModelIndex& index) const {
    if (!isPostCard(index) || !index.data(UiMessageModel::PostConfirmRole).toBool()) return {};

    QRect body = itemRect;
    body.setTop(itemRect.top() + bandsAboveHeight(index));
    const CachedLayout* layout = layoutAt(index, availableContentWidth(itemRect, index));
    if (!layout) return {};
    return postGeometry(body, index, lastFont_, layout);
}

bool UiMessageDelegate::isFolded(const QModelIndex& index, const CachedLayout* layout) const {
    return layout && isPost(index) && layout->size.height() > POST_FOLD + POST_FOLD_SLACK
        && !unfolded_.contains(index.data(UiMessageModel::MessageIdRole).toString());
}

QRect UiMessageDelegate::readAllOnScreen(const QRect& itemRect, const QModelIndex& index) const {
    if (!isPostCard(index)) return {};

    QRect body = itemRect;
    body.setTop(itemRect.top() + bandsAboveHeight(index));

    const CachedLayout* layout = layoutAt(index, availableContentWidth(itemRect, index));
    if (!layout) return {};

    const QRect link = postGeometry(body, index, lastFont_, layout).readAll;
    // A little more than the word, to be easy to hit.
    return link.isNull() ? QRect() : link.adjusted(-4, -3, 4, 3);
}

void UiMessageDelegate::paintPost(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
    CachedLayout* layout = ensureContentLayout(index, option, availableContentWidth(option.rect, index));
    const PostGeometry g = postGeometry(option.rect, index, option.font, layout);
    const bool pointed = index == hoveredIndex_ && !bulkModeActive_;
    if (layout->emojiInWords) movingEmoji_.insert(messageId);

    // The card: raised off the list, its edge lit while it is pointed at.
    if (bulkModeActive_) paintBulkMark(painter, option, index);
    painter->setRenderHint(QPainter::Antialiasing, true);
    QPainterPath card;
    card.addRoundedRect(QRectF(g.card).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
    painter->fillPath(card, colors.surface(QStringLiteral("bg-elevated")));

    if (index.data(UiMessageModel::MentionsMeRole).toBool()) {
        QColor wash = kMentionWash;
        wash.setAlpha(30);
        painter->fillPath(card, wash);
    }

    if (!flashedMessageId_.isEmpty() && flashedMessageId_ == messageId) {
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
    if (!picture.isEmpty()) noteAvatar(g.avatar, picture);

    QFont bold = option.font;
    bold.setBold(true);
    const QFont small = postSmallFont(option.font);
    const QColor roleColour = index.data(UiMessageModel::AuthorColorRole).value<QColor>();

    painter->setFont(bold);
    painter->setPen(roleColour.isValid() ? roleColour : option.palette.text().color());
    painter->drawText(g.name, shownName);

    // Their role as a member card shows it, smaller than the name and a step away from it, centred on
    // the name's line and clear of the time under it.
    const QString role = index.data(UiMessageModel::AuthorRoleRole).toString();
    if (!role.isEmpty()) {
        QFont chipFont = small;
        chipFont.setWeight(QFont::Medium);
        const QFontMetrics bm(bold);
        const QSize chip(RolePill::chipSize(role, chipFont).width(), QFontMetrics(chipFont).height() + 4);
        const qreal middle = g.name.y() - bm.ascent() + bm.height() / 2.0;
        const QRectF tag(g.name.x() + bm.horizontalAdvance(shownName) + 12, middle - chip.height() / 2.0, chip.width(), chip.height());
        RolePill::paintChip(painter, tag, role, roleColour, chipFont, option.palette.text().color());
    }

    QStringList when{ index.data(UiMessageModel::TimestampRole).toString() };
    if (index.data(UiMessageModel::EditedRole).toBool()) when << tr("label.editedIndicator");
    if (index.data(UiMessageModel::PinnedRole).toBool()) when << tr("label.pinnedIndicator");

    painter->setFont(small);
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
        const auto frame = AttachmentImages::instance().frameFor(cover, shown, isDmContext_);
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
        const auto revealed = revealedSpoilers_.value(messageId);
        if (!isFolded(index, layout)) {
            MessageDocument::paint(painter, layout->built, g.body, layout->style, revealed);
        } else {
            constexpr int kFade = 36;
            const int width = layout->size.width();
            painter->save();
            painter->setClipRect(QRect(g.body, QSize(width, POST_FOLD - kFade)), Qt::IntersectClip);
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
                MessageDocument::paint(&layer, layout->built, QPoint(0, -(POST_FOLD - kFade)), layout->style, revealed);
                QLinearGradient fade(0, 0, 0, kFade);
                fade.setColorAt(0, QColor(0, 0, 0, 255));
                fade.setColorAt(1, QColor(0, 0, 0, 0));
                layer.setCompositionMode(QPainter::CompositionMode_DestinationIn);
                layer.fillRect(QRect(0, 0, width, kFade), fade);
            }

            painter->drawImage(QPoint(g.body.x(), g.body.y() + POST_FOLD - kFade), strip);
        }
    }

    // Its foot: reactions, then the links.
    paintReactions(painter, option, index, layout);

    auto link = [&](const QRect& r, const QString& words) {
        if (r.isNull()) return;
        QFont f = option.font;
        f.setUnderline(pointed && r.adjusted(-4, -3, 4, 3).contains(hoveredPos_));
        painter->setFont(f);
        painter->setPen(colors.color(QStringLiteral("link")));
        painter->drawText(r, Qt::AlignLeft | Qt::AlignVCenter, words);
    };

    link(g.comments, postCommentsText(index));
    link(g.readAll, tr("button.readAll"));

    // Got it: the accent's button until pressed, then a quiet one; the bar in green; who has not, for those it is for.
    if (!g.ackBar.isNull()) {
        const QJsonObject acks = index.data(UiMessageModel::PostAcksRole).toJsonObject();
        const bool mine = acks.value("mine").toBool();
        painter->setRenderHint(QPainter::Antialiasing, true);
        if (!g.gotIt.isNull()) {
            const bool over = pointed && g.gotIt.contains(hoveredPos_);
            painter->setPen(mine ? QPen(colors.color(QStringLiteral("border")), 1) : Qt::NoPen);
            painter->setBrush(mine ? QColor(Qt::transparent) : colors.color(over ? QStringLiteral("accent-hover") : QStringLiteral("accent")));
            painter->drawRoundedRect(QRectF(g.gotIt).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
            painter->setFont(option.font);
            painter->setPen(colors.color(mine ? QStringLiteral("text-muted") : QStringLiteral("selected-text")));
            painter->drawText(g.gotIt, Qt::AlignCenter, mine ? tr("button.gotItDone") : tr("button.gotIt"));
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

        const QFont small = postSmallFont(option.font);
        painter->setFont(small);
        painter->setPen(colors.color(QStringLiteral("text-muted")));
        painter->drawText(g.ackText, Qt::AlignRight | Qt::AlignVCenter,
                          acks.isEmpty() ? QStringLiteral("…") : tr("label.gotItCount").arg(acks.value("count").toInt()).arg(total));

        if (!g.notYet.isNull()) {
            painter->drawText(g.notYet, Qt::AlignLeft | Qt::AlignVCenter, tr("label.notYet").arg(acks.value("missing").toArray().size()));
            const auto smallLink = [&](const QRect& r, const QString& words, bool live) {
                if (r.isNull()) return;
                QFont f = small;
                f.setUnderline(live && pointed && r.adjusted(-4, -3, 4, 3).contains(hoveredPos_));
                painter->setFont(f);
                painter->setPen(colors.color(live ? QStringLiteral("link") : QStringLiteral("text-faint")));
                painter->drawText(r, Qt::AlignLeft | Qt::AlignVCenter, words);
            };
            smallLink(g.seeWho, tr("button.seeWho"), true);
            smallLink(g.remind, remindText(index), remindText(index) == tr("button.remindThem"));
        }
    }
}

// --- Polls and forms ---

namespace {
    namespace cards = synapsys::model::cards;

    constexpr int ASK_W        = 440;  // a poll or a form, at most
    constexpr int ASK_PAD      = 12;
    constexpr int ASK_OPTION_H = 34;   // one of a poll's options
    constexpr int ASK_OPTION_GAP = 6;
    constexpr int ASK_BUTTON_H = 30;   // a form's buttons

    /** @return @p text broken to @p width, at most @p maxLines, the last cut short with an ellipsis if it goes on. */
    QStringList wrapped(const QString& text, const QFont& font, int width, int maxLines) {
        QStringList lines;
        if (text.isEmpty() || width <= 0) return lines;

        QString flat = text;
        flat.replace(QLatin1Char('\r'), QLatin1Char(' '));
        QTextLayout layout(flat, font);
        layout.beginLayout();
        for (;;) {
            QTextLine line = layout.createLine();
            if (!line.isValid()) break;
            line.setLineWidth(width);

            if (lines.size() == maxLines) {
                const QFontMetrics fm(font);
                lines.last() = fm.elidedText(lines.last() + QStringLiteral(" …"), Qt::ElideRight, width);
                break;
            }

            lines << flat.mid(line.textStart(), line.textLength()).trimmed();
        }

        layout.endLayout();
        return lines;
    }

    /** @return How long until @p at, as a card says it: minutes, hours or days. */
    QString closesIn(const QDateTime& at, const QDateTime& now) {
        const qint64 secs = std::max<qint64>(60, now.secsTo(at));
        if (secs < 60 * 60) return QCoreApplication::translate("UiMessageDelegate", "label.inMinutes").arg((secs + 59) / 60);
        if (secs < 48 * 60 * 60) return QCoreApplication::translate("UiMessageDelegate", "label.inHours").arg((secs + 3599) / 3600);
        return QCoreApplication::translate("UiMessageDelegate", "label.inDays").arg((secs + 86399) / 86400);
    }

    QFont cardTitleFont(const QFont& font) {
        QFont f = font;
        f.setBold(true);
        return f;
    }

    QFont cardSmallFont(const QFont& font) {
        QFont f = font;
        f = synapsys::theme::textFont(synapsys::theme::Text::Meta, f);
        return f;
    }
}

bool UiMessageDelegate::mayReadAnswers(const QModelIndex& index) const {
    const auto* model = qobject_cast<const UiMessageModel*>(index.model());
    const quint64 me = model ? model->ownUserId() : 0;
    return canManageMessages_ || (me != 0 && index.data(UiMessageModel::UserIdRole).toULongLong() == me);
}

UiMessageDelegate::CardGeometry UiMessageDelegate::cardGeometry(const QModelIndex& index, const QFont& font, int width) const {
    CardGeometry g;
    const QJsonObject card = index.data(UiMessageModel::CardRole).toJsonObject();
    if (card.isEmpty() || width <= 2 * ASK_PAD + 40) return g;

    const QString kind = card["kind"].toString();
    const QJsonObject words = card["words"].toObject();
    const QJsonObject state = card["state"].toObject();
    g.width = std::min(width, ASK_W);
    const int inner = g.width - 2 * ASK_PAD;
    const QFont title = cardTitleFont(font);
    const QFontMetrics tfm(title), fm(font), sfm(cardSmallFont(font));
    int y = ASK_PAD;

    if (kind == cards::kPoll) {
        const cards::PollText t = synapsys::utils::cards::pollTextOf(words);
        g.title = wrapped(t.question.isEmpty() ? tr("label.pollUntitled") : t.question, title, inner, 4);
        g.titleTop = y;
        y += static_cast<int>(g.title.size()) * tfm.lineSpacing() + 10;

        const int options = std::clamp(state["options"].toInt(), 0, cards::kMaxPollOptions);
        for (int i = 0; i < options; ++i) {
            g.options.append(QRect(ASK_PAD, y, inner, ASK_OPTION_H));
            y += ASK_OPTION_H + ASK_OPTION_GAP;
        }

        y += 4;
        g.footer = QRect(ASK_PAD, y, inner, sfm.height());
        y += sfm.height() + ASK_PAD;
    } else {
        const cards::FormText t = synapsys::utils::cards::formTextOf(words);
        g.title = wrapped(t.title.isEmpty() ? tr("label.formUntitled") : t.title, title, inner, 3);
        g.titleTop = y;
        y += static_cast<int>(g.title.size()) * tfm.lineSpacing();
        g.description = wrapped(t.description, font, inner, 4);
        if (!g.description.isEmpty()) {
            y += 4;
            g.descriptionTop = y;
            y += static_cast<int>(g.description.size()) * fm.lineSpacing();
        }

        y += 8;
        g.footer = QRect(ASK_PAD, y, inner, sfm.height());
        y += sfm.height() + 10;

        const QString fill = state["answered"].toBool() ? tr("button.changeAnswers") : tr("button.fillIn");
        g.fill = QRect(ASK_PAD, y, fm.horizontalAdvance(fill) + 28, ASK_BUTTON_H);
        if (mayReadAnswers(index)) {
            const QString read = tr("button.formAnswers").arg(state["responses"].toInt());
            g.answers = QRect(g.fill.right() + 9, y, fm.horizontalAdvance(read) + 28, ASK_BUTTON_H);
        }

        y += ASK_BUTTON_H + ASK_PAD;
    }

    g.height = y;
    return g;
}

namespace {
    constexpr int REFLEX_GAP = 6;       // between a reflex post's words and its card
    constexpr int REFLEX_CARD_W = 520;  // a reflex's card, at most
    constexpr int REFLEX_STRIP = 4;     // its colour down the left
    constexpr int REFLEX_BUTTON_H = 30;
    constexpr int REFLEX_MENU_W = 300;  // a reflex's dropdown of roles, at most

    /** @return A card's tone as a colour: the theme's where it has one. */
    QColor reflexTone(const QString& tone) {
        const auto& colors = synapsys::theme::ThemeColors::instance();
        if (tone == QLatin1String("red")) return colors.color(QStringLiteral("danger"));
        if (tone == QLatin1String("amber")) return colors.color(QStringLiteral("status-idle"));
        if (tone == QLatin1String("green")) return colors.color(QStringLiteral("status-online"));
        if (tone == QLatin1String("grey")) return colors.color(QStringLiteral("text-faint"));
        if (tone == QLatin1String("teal")) return QColor(0x2a, 0x9d, 0x8f);
        if (tone == QLatin1String("blue")) return QColor(0x3b, 0x82, 0xf6);
        if (tone == QLatin1String("purple")) return QColor(0x8b, 0x5c, 0xf6);
        return colors.color(QStringLiteral("accent"));
    }
}

int UiMessageDelegate::reflexTop(const CachedLayout* layout, const QModelIndex& index) const {
    // Nothing above the card when the post says everything in it.
    if (!layout || index.data(UiMessageModel::BodyRole).toString().trimmed().isEmpty()) return 0;
    return layout->size.height() + REFLEX_GAP;
}

UiMessageDelegate::ReflexGeometry UiMessageDelegate::layReflexPost(const QModelIndex& index, const QFont& font, int width) const {
    ReflexGeometry g;
    const QJsonObject card = index.data(UiMessageModel::ReflexCardRole).toJsonObject();
    if (card.isEmpty() || width <= 0) return g;
    const auto* model = qobject_cast<const UiMessageModel*>(index.model());

    // A value's words as plain text: mentions and links by name, the escapes taken off.
    const auto plain = [model](QString text) {
        static const QRegularExpression person(QStringLiteral("<@([0-9]{1,20})>"));
        static const QRegularExpression role(QStringLiteral("<@&([0-9]{1,20})>"));
        static const QRegularExpression channel(QStringLiteral("<#([0-9]{1,20})>"));
        static const QRegularExpression escaped(QStringLiteral("\\\\([\\\\`*_{}\\[\\]()#+\\-.!|~>])"));
        const auto swap = [&](const QRegularExpression& re, QChar mark, auto nameOf) {
            QString out;
            int last = 0;
            for (auto it = re.globalMatch(text); it.hasNext();) {
                const auto m = it.next();
                out += text.mid(last, m.capturedStart() - last) + mark + nameOf(m.captured(1).toULongLong());
                last = m.capturedEnd();
            }
            text = out + text.mid(last);
        };
        swap(role, QLatin1Char('@'), [model](quint64 id) { return model ? model->nameForRoleId(id) : QString(); });
        swap(person, QLatin1Char('@'), [model](quint64 id) { return model ? model->nameForUserId(id) : QString(); });
        swap(channel, QLatin1Char('#'), [model](quint64 id) { return model ? model->nameForChannelId(id) : QString(); });
        text.replace(escaped, QStringLiteral("\\1"));
        // Each drawn on one line: a break would garble it, a direction mark reorder it.
        return synapsys::text::withoutControls(text);
    };

    const QFont title = cardTitleFont(font);
    const QFont small = cardSmallFont(font);
    const QFontMetrics fm(font), tfm(title), sfm(small);
    int y = 0;

    // The card: a strip of its colour, a title, fields two across where they fit, a footer, a bar.
    if (card.value("style").toString() == QLatin1String("card")) {
        const int boxW = std::min(width, REFLEX_CARD_W);
        const int innerX = REFLEX_STRIP + ASK_PAD;
        const int innerW = boxW - innerX - ASK_PAD;
        int cy = ASK_PAD;
        using Line = ReflexGeometry::Line;

        const QStringList titleLines = wrapped(plain(card.value("title").toString()), title, innerW, 3);
        for (int i = 0; i < titleLines.size(); ++i)
            g.lines.append(Line{ QPoint(innerX, cy + i * tfm.lineSpacing()), titleLines[i], 1, QStringLiteral("text-bright") });
        cy += static_cast<int>(titleLines.size()) * tfm.lineSpacing() + (titleLines.isEmpty() ? 0 : 6);

        const QJsonArray fields = card.value("fields").toArray();
        const int columns = innerW >= 320 ? 2 : 1;
        const int columnW = (innerW - (columns - 1) * ASK_PAD) / columns;
        for (int i = 0; i < fields.size(); i += columns) {
            int rowHeight = 0;
            for (int c = 0; c < columns && i + c < fields.size(); ++c) {
                const QJsonObject f = fields[i + c].toObject();
                const int x = innerX + c * (columnW + ASK_PAD);
                const QString name = sfm.elidedText(plain(f.value("name").toString()).toUpper(), Qt::ElideRight, columnW);
                g.lines.append(Line{ QPoint(x, cy), name, 2, QStringLiteral("text-muted") });
                const QStringList value = wrapped(plain(f.value("value").toString()), font, columnW, 4);
                for (int v = 0; v < value.size(); ++v)
                    g.lines.append(Line{ QPoint(x, cy + sfm.lineSpacing() + v * fm.lineSpacing()), value[v], 0,
                                         QStringLiteral("text-primary") });
                rowHeight = std::max(rowHeight, sfm.lineSpacing() + static_cast<int>(value.size()) * fm.lineSpacing());
            }
            cy += rowHeight + 8;
        }

        // A bar for a number out of another.
        const QJsonObject progress = card.value("progress").toObject();
        if (progress.value("max").toDouble() > 0) {
            g.share = std::clamp(progress.value("value").toDouble() / progress.value("max").toDouble(), 0.0, 1.0);
            g.bar = QRect(innerX, cy + 2, innerW, 6);
            const QString count = QStringLiteral("%1 / %2").arg(progress.value("value").toInteger()).arg(progress.value("max").toInteger());
            g.lines.append(Line{ QPoint(innerX, cy + 12), count, 2, QStringLiteral("text-muted") });
            cy += 12 + sfm.lineSpacing() + 4;
        }

        const QStringList footer = wrapped(plain(card.value("footer").toString()), small, innerW, 2);
        for (int i = 0; i < footer.size(); ++i)
            g.lines.append(Line{ QPoint(innerX, cy + i * sfm.lineSpacing()), footer[i], 2, QStringLiteral("text-muted") });
        cy += static_cast<int>(footer.size()) * sfm.lineSpacing();

        g.boxWidth = boxW;
        g.boxHeight = cy + ASK_PAD - (fields.isEmpty() && footer.isEmpty() && g.bar.isNull() ? 6 : 0);
        g.tone = card.value("color").toString();
        y += g.boxHeight;
    }

    // A dropdown of roles: what this account holds of them, or what it says before anything is picked; greyed
    // for those it isn't for, and said so under it.
    const QJsonObject menu = card.value("menu").toObject();
    if (!menu.isEmpty()) {
        if (y > 0) y += REFLEX_GAP;
        QVector<quint64> who;
        for (const QJsonValue& r : menu.value("who").toArray()) who.append(r.toString().toULongLong());
        const bool may = who.isEmpty() || who.contains(1) || !mayPress_ || mayPress_(who);
        const QVector<quint64> held = heldRoles_ ? heldRoles_() : QVector<quint64>();
        QStringList picked;
        for (const QJsonValue& r : menu.value("roles").toArray())
            if (held.contains(r.toString().toULongLong()) && model) picked << model->nameForRoleId(r.toString().toULongLong());
        const bool multiple = menu.value("multiple").toBool();
        QString shown;
        if (!picked.isEmpty())
            shown = picked.size() <= 2 ? picked.join(QStringLiteral(", "))
                                       : tr("label.menuPickedMore").arg(picked.mid(0, 2).join(QStringLiteral(", ")), QString::number(picked.size() - 2));
        else if (!menu.value("placeholder").toString().isEmpty()) shown = synapsys::text::withoutControls(menu.value("placeholder").toString());
        else shown = multiple ? tr("label.menuPickRoles") : tr("label.menuPickRole");

        g.menu = QRect(0, y, std::min(width, REFLEX_MENU_W), REFLEX_BUTTON_H + 4);
        g.menuEnabled = may;
        g.menuPicked = !picked.isEmpty();
        g.menuText = fm.elidedText(shown, Qt::ElideRight, g.menu.width() - 42);
        QString only;
        if (!may) {
            QStringList names;
            for (quint64 r : who)
                if (const QString name = model ? model->nameForRoleId(r) : QString(); !name.isEmpty()) names << name;
            if (!names.isEmpty()) only = tr("label.onlyRoles").arg(names.join(QStringLiteral(", ")));
        }
        if (!only.isEmpty()) g.menuOnly = sfm.elidedText(only, Qt::ElideRight, width);

        y = g.menu.bottom() + 1;
        if (!only.isEmpty()) y += 4 + sfm.lineSpacing();
    }

    const QJsonArray buttons = card.value("buttons").toArray();
    const QJsonObject decided = card.value("decided").toObject();

    // Decided: who, with which button, and what the reflex noted, where the buttons were.
    if (!decided.isEmpty()) {
        if (y > 0) y += REFLEX_GAP;
        QStringList said;
        const int button = decided.value("button").toInt(-1);
        if (button >= 0 && button < buttons.size()) said << plain(buttons[button].toObject().value("label").toString());
        const QString by = model ? model->nameForUserId(decided.value("by").toString().toULongLong()) : QString();
        if (!by.isEmpty()) said << by;
        const QString note = decided.value("note").toString().simplified();
        g.decided = wrapped(QStringLiteral("✓ ") + (note.isEmpty() ? said.join(QStringLiteral(" · ")) : plain(note)), small, width, 2);
        g.decidedTop = y;
        y += static_cast<int>(g.decided.size()) * sfm.lineSpacing();
        g.height = y;
        return g;
    }

    // Buttons in a row, wrapping; greyed for roles this account doesn't hold, and said so under them.
    if (!buttons.isEmpty()) {
        if (y > 0) y += REFLEX_GAP;
        int x = 0;
        int rowTop = y;
        QStringList onlyFor;
        for (const QJsonValue& v : buttons) {
            const QJsonObject b = v.toObject();
            const QString label = plain(b.value("label").toString());
            const int w = std::min(width, std::max(64, fm.horizontalAdvance(label) + 28));
            if (x > 0 && x + w > width) {
                x = 0;
                rowTop += REFLEX_BUTTON_H + 6;
            }
            QVector<quint64> roles;
            for (const QJsonValue& r : b.value("roles").toArray()) roles.append(r.toString().toULongLong());
            const bool may = roles.isEmpty() || !mayPress_ || mayPress_(roles);
            if (!may)
                for (quint64 r : roles)
                    if (const QString name = model ? model->nameForRoleId(r) : QString(); !name.isEmpty() && !onlyFor.contains(name)) onlyFor << name;
            g.buttons.append(QRect(x, rowTop, w, REFLEX_BUTTON_H));
            g.enabled.append(may);
            g.labels.append(fm.elidedText(label, Qt::ElideRight, w - 20));
            g.styles.append(b.value("style").toString());
            x += w + 8;
        }
        y = rowTop + REFLEX_BUTTON_H;
        g.buttonsBottom = y;
        const QString only = onlyFor.isEmpty() ? QString() : tr("label.onlyRoles").arg(onlyFor.join(QStringLiteral(", ")));
        if (!only.isEmpty()) {
            g.buttonsOnly = sfm.elidedText(only, Qt::ElideRight, width);
            y += 4 + sfm.lineSpacing();
        }
    }
    g.height = y;
    return g;
}

void UiMessageDelegate::paintReflexPost(QPainter* painter, const ReflexGeometry& g, const QFont& font, int width, const QPoint& at,
                                        const QPoint& hover, bool open) const {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QFont title = cardTitleFont(font);
    const QFont small = cardSmallFont(font);
    const QFontMetrics sfm(small);

    // The card, its lines where layReflexPost() put them.
    if (g.boxWidth > 0) {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QRectF box(at.x() + 0.5, at.y() + 0.5, g.boxWidth - 1, g.boxHeight - 1);
        painter->setPen(QPen(colors.color(QStringLiteral("border")), 1));
        painter->setBrush(colors.surface(QStringLiteral("bg-elevated")));
        painter->drawRoundedRect(box, 8, 8);
        QPainterPath strip;
        strip.addRoundedRect(QRectF(at.x(), at.y(), REFLEX_STRIP + 8, g.boxHeight), 8, 8);
        QPainterPath clip;
        clip.addRect(QRectF(at.x(), at.y(), REFLEX_STRIP, g.boxHeight));
        painter->fillPath(strip.intersected(clip), reflexTone(g.tone));
        for (const ReflexGeometry::Line& line : g.lines) {
            const QFont& lineFont = line.font == 1 ? title : line.font == 2 ? small : font;
            painter->setFont(lineFont);
            painter->setPen(colors.color(line.colour));
            const QFontMetrics lm(lineFont);
            painter->drawText(QRect(at.x() + line.at.x(), at.y() + line.at.y(), g.boxWidth - line.at.x() - ASK_PAD, lm.lineSpacing()),
                              Qt::AlignLeft | Qt::AlignVCenter, line.text);
        }
        if (!g.bar.isNull()) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(colors.surface(QStringLiteral("hover-surface")));
            painter->drawRoundedRect(QRectF(g.bar.translated(at)), 3, 3);
            painter->setBrush(reflexTone(g.tone));
            painter->drawRoundedRect(QRectF(g.bar.translated(at)).adjusted(0, 0, -(1.0 - g.share) * g.bar.width(), 0), 3, 3);
        }
        painter->restore();
    }

    // The dropdown: lit under the pointer, in the accent while it is open.
    if (!g.menu.isNull()) {
        const bool may = g.menuEnabled;
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QRect r = g.menu.translated(at);
        const bool over = may && r.contains(hover);
        painter->setPen(QPen(colors.color(open ? QStringLiteral("accent") : over ? QStringLiteral("border-hover") : QStringLiteral("border")), 1));
        painter->setBrush(colors.color(may ? QStringLiteral("bg-elevated") : QStringLiteral("hover-surface")));
        painter->drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
        painter->setFont(font);
        painter->setPen(colors.color(!may ? QStringLiteral("text-disabled")
                                          : !g.menuPicked ? QStringLiteral("text-muted") : QStringLiteral("text-primary")));
        painter->drawText(r.adjusted(12, 0, -30, 0), Qt::AlignLeft | Qt::AlignVCenter, g.menuText);

        // The chevron, drawn: a font's arrow sits at its own height.
        const QPointF c(r.right() - 16, r.center().y() + 0.5);
        painter->setPen(QPen(colors.color(may ? QStringLiteral("text-muted") : QStringLiteral("text-disabled")), 1.6,
                             Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        if (open) painter->drawPolyline(QPolygonF{ c + QPointF(-4, 2), c + QPointF(0, -2), c + QPointF(4, 2) });
        else painter->drawPolyline(QPolygonF{ c + QPointF(-4, -2), c + QPointF(0, 2), c + QPointF(4, -2) });
        if (!g.menuOnly.isEmpty()) {
            painter->setFont(small);
            painter->setPen(colors.color(QStringLiteral("text-muted")));
            painter->drawText(QRect(at.x(), r.bottom() + 5, width, sfm.lineSpacing()), Qt::AlignLeft | Qt::AlignVCenter, g.menuOnly);
        }
        painter->restore();
    }

    // Decided: who and how, where the buttons were.
    if (!g.decided.isEmpty()) {
        painter->save();
        painter->setFont(small);
        painter->setPen(colors.color(QStringLiteral("text-muted")));
        for (int i = 0; i < g.decided.size(); ++i)
            painter->drawText(QRect(at.x(), at.y() + g.decidedTop + i * sfm.lineSpacing(), width, sfm.lineSpacing()),
                              Qt::AlignLeft | Qt::AlignVCenter, g.decided[i]);
        painter->restore();
    }

    if (g.buttons.isEmpty()) return;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setFont(font);
    for (int i = 0; i < g.buttons.size(); ++i) {
        const QRect r = g.buttons[i].translated(at);
        const QString& style = g.styles[i];
        const bool over = g.enabled[i] && r.contains(hover);
        QColor fill, pen = Qt::transparent, text;
        if (!g.enabled[i]) {
            fill = colors.surface(QStringLiteral("hover-surface"));
            text = colors.color(QStringLiteral("text-disabled"));
        } else if (style == QLatin1String("primary") || style == QLatin1String("danger")) {
            const QString tone = style == QLatin1String("danger") ? QStringLiteral("danger") : QStringLiteral("accent");
            fill = over ? colors.color(QStringLiteral("accent-hover")) : colors.color(tone);
            text = colors.color(QStringLiteral("selected-text"));
        } else {
            fill = colors.surface(QStringLiteral("bg-panel"));
            pen = colors.color(over ? QStringLiteral("border-hover") : QStringLiteral("border"));
            text = colors.color(QStringLiteral("text-primary"));
        }
        painter->setPen(pen == Qt::transparent ? QPen(Qt::NoPen) : QPen(pen, 1));
        painter->setBrush(fill);
        painter->drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
        painter->setPen(text);
        painter->drawText(r.adjusted(10, 0, -10, 0), Qt::AlignCenter, g.labels[i]);
    }
    if (!g.buttonsOnly.isEmpty()) {
        painter->setFont(small);
        painter->setPen(colors.color(QStringLiteral("text-muted")));
        painter->drawText(QRect(at.x(), at.y() + g.buttonsBottom + 4, width, sfm.lineSpacing()), Qt::AlignLeft | Qt::AlignVCenter,
                          g.buttonsOnly);
    }
    painter->restore();
}

const UiMessageDelegate::ReflexGeometry* UiMessageDelegate::reflexAt(const QRect& itemRect, const QModelIndex& index) const {
    const int width = availableContentWidth(itemRect, index);
    CachedLayout* layout = layoutAt(index, width);
    if (!layout || layout->reflexHeight == 0) return nullptr;
    const Measure* m = measureAt(layout, width);
    return m ? &m->reflex : nullptr;
}

int UiMessageDelegate::reflexButtonAt(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const {
    if (!index.isValid() || bulkModeActive_ || !index.data(UiMessageModel::ReflexCardRole).isValid()) return -1;

    QStyleOptionViewItem option;
    option.rect = itemRect;
    option.rect.setTop(itemRect.top() + bandsAboveHeight(index));
    option.font = lastFont_;
    const ReflexGeometry* g = reflexAt(itemRect, index);
    if (!g) return -1;

    // Where it was painted: hit against what is on screen.
    const CachedLayout* layout = layoutAt(index, availableContentWidth(itemRect, index));
    const QPoint at = pos - contentOrigin(option, index) - QPoint(0, reflexTop(layout, index));
    for (int i = 0; i < g->buttons.size(); ++i)
        if (g->buttons[i].contains(at)) return g->enabled[i] ? i : -1;
    return -1;
}

QRect UiMessageDelegate::reflexMenuAt(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const {
    if (!index.isValid() || bulkModeActive_ || !index.data(UiMessageModel::ReflexCardRole).isValid()) return {};

    QStyleOptionViewItem option;
    option.rect = itemRect;
    option.rect.setTop(itemRect.top() + bandsAboveHeight(index));
    option.font = lastFont_;
    const ReflexGeometry* g = reflexAt(itemRect, index);
    if (!g) return {};

    const CachedLayout* layout = layoutAt(index, availableContentWidth(itemRect, index));
    const QPoint origin = contentOrigin(option, index) + QPoint(0, reflexTop(layout, index));
    if (g->menu.isNull() || !g->menuEnabled || !g->menu.contains(pos - origin)) return {};
    return g->menu.translated(origin);
}

UiMessageDelegate::CardHit UiMessageDelegate::cardHitAt(const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const {
    CardHit hit;
    if (!index.isValid() || bulkModeActive_ || !index.data(UiMessageModel::CardRole).isValid()) return hit;

    QStyleOptionViewItem option;
    option.rect = itemRect;
    option.rect.setTop(itemRect.top() + bandsAboveHeight(index));
    option.font = lastFont_;

    const QPoint origin = contentOrigin(option, index);
    const int width = availableContentWidth(itemRect, index);
    const Measure* measured = measureAt(layoutAt(index, width), width);
    const CardGeometry g = measured ? measured->card : cardGeometry(index, lastFont_, width);
    if (g.height == 0) return hit;

    const QPoint at = pos - origin;
    const QJsonObject state = index.data(UiMessageModel::CardRole).toJsonObject()["state"].toObject();
    const bool closed = cards::isClosed(state, QDateTime::currentDateTimeUtc());

    for (int i = 0; i < g.options.size(); ++i)
        if (g.options[i].contains(at)) {
            if (!closed) { hit.kind = CardHit::Option; hit.option = i; }
            // Closed, an option still says who chose it.
            else if (state["showVoters"].toBool()) { hit.kind = CardHit::Option; hit.option = i; }
            return hit;
        }

    if (!closed && g.fill.contains(at)) hit.kind = CardHit::Fill;
    else if (!g.answers.isNull() && g.answers.contains(at)) hit.kind = CardHit::Answers;
    return hit;
}

void UiMessageDelegate::paintCard(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const QJsonObject card = index.data(UiMessageModel::CardRole).toJsonObject();
    const int width = availableContentWidth(option.rect, index);
    const Measure* measured = measureAt(layoutAt(index, width), width);
    const CardGeometry g = measured ? measured->card : cardGeometry(index, option.font, width);
    if (g.height == 0) return;
    const QJsonObject state = card["state"].toObject();
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const bool closed = cards::isClosed(state, now);
    const QPoint origin = contentOrigin(option, index);
    const bool rowHovered = index == hoveredIndex_ && !bulkModeActive_;
    const QPoint hover = hoveredPos_ - origin;
    const QFont title = cardTitleFont(option.font), small = cardSmallFont(option.font);
    const QFontMetrics tfm(title), fm(option.font), sfm(small);

    painter->save();
    painter->translate(origin);
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(colors.color(QStringLiteral("border")), 1));
    painter->setBrush(colors.surface(QStringLiteral("bg-elevated")));
    painter->drawRoundedRect(QRectF(0.5, 0.5, g.width - 1, g.height - 1), 10, 10);

    painter->setFont(title);
    painter->setPen(colors.color(QStringLiteral("text-bright")));
    for (int i = 0; i < g.title.size(); ++i)
        painter->drawText(QRect(ASK_PAD, g.titleTop + i * tfm.lineSpacing(), g.width - 2 * ASK_PAD, tfm.lineSpacing()),
                          Qt::AlignLeft | Qt::AlignVCenter, g.title[i]);

    QStringList footer;
    if (card["kind"].toString() == cards::kPoll) {
        const cards::PollText words = synapsys::utils::cards::pollTextOf(card["words"].toObject());
        const QJsonArray counts = state["counts"].toArray();
        const int voters = std::max(0, state["voters"].toInt());

        int most = 0;
        for (const QJsonValue& v : counts) most = std::max(most, v.toInt());
        QSet<int> mine;
        for (const QJsonValue& v : state["mine"].toArray()) mine.insert(v.toInt(-1));
        const bool multiple = state["multiple"].toBool();

        for (int i = 0; i < g.options.size(); ++i) {
            const QRect r = g.options[i];
            const int count = std::max(0, counts.at(i).toInt());
            const bool own = mine.contains(i);
            const bool over = rowHovered && !closed && r.contains(hover);

            // The row, filled as far as its share of the voters.
            painter->setPen(QPen(colors.color(own ? QStringLiteral("accent") : over ? QStringLiteral("border-hover")
                                                                                   : QStringLiteral("border")), 1));
            painter->setBrush(colors.surface(QStringLiteral("bg-panel")));
            painter->drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);

            if (voters > 0 && count > 0) {
                QColor fill = colors.color(QStringLiteral("accent"));
                fill.setAlpha(own ? 110 : (count == most ? 70 : 45));
                const qreal share = std::clamp(static_cast<qreal>(count) / voters, 0.0, 1.0);
                painter->setPen(Qt::NoPen);
                painter->setBrush(fill);
                QPainterPath clip;
                clip.addRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 6, 6);
                painter->save();
                painter->setClipPath(clip);
                painter->drawRect(QRectF(r.left() + 1, r.top() + 1, (r.width() - 2) * share, r.height() - 2));
                painter->restore();
            }

            // A round mark for one pick, a square for several; filled when it is this account's.
            const QRectF mark(r.left() + 10, r.center().y() - 7 + 0.5, 14, 14);
            painter->setPen(QPen(colors.color(own ? QStringLiteral("accent") : QStringLiteral("text-muted")), 1.5));
            painter->setBrush(own ? colors.color(QStringLiteral("accent")) : QColor(Qt::transparent));
            if (multiple) painter->drawRoundedRect(mark, 3, 3);
            else          painter->drawEllipse(mark);

            if (own) {
                painter->setPen(QPen(colors.color(QStringLiteral("selected-text")), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter->drawPolyline(QPolygonF{ mark.center() + QPointF(-3.5, 0), mark.center() + QPointF(-1, 2.6),
                                                 mark.center() + QPointF(3.8, -2.8) });
            }

            const QString figures = voters > 0 ? tr("label.pollShare").arg(count).arg(qRound(100.0 * count / voters))
                                               : QString::number(count);
            painter->setFont(small);
            painter->setPen(colors.color(QStringLiteral("text-muted")));
            const int figuresWidth = sfm.horizontalAdvance(figures);
            painter->drawText(QRect(r.right() - 10 - figuresWidth, r.top(), figuresWidth, r.height()),
                              Qt::AlignRight | Qt::AlignVCenter, figures);

            painter->setFont(option.font);
            painter->setPen(colors.color(QStringLiteral("text-primary")));
            const QString label = i < words.options.size() && !words.options[i].isEmpty() ? words.options[i]
                                                                                            : tr("label.pollOptionNumber").arg(i + 1);
            const int left = static_cast<int>(mark.right()) + 9;
            const int room = std::max(0, r.right() - 18 - figuresWidth - left);
            painter->drawText(QRect(left, r.top(), room, r.height()), Qt::AlignLeft | Qt::AlignVCenter,
                              fm.elidedText(label, Qt::ElideRight, room));
        }

        footer << tr("label.pollVoters").arg(voters);
        if (!mine.isEmpty()) {
            QStringList picked;
            for (int i : std::as_const(mine)) if (i >= 0 && i < words.options.size()) picked << words.options[i];
            if (!picked.isEmpty()) footer << tr("label.pollYouVoted").arg(picked.join(QStringLiteral(", ")));
        }

        footer << (state["showVoters"].toBool() ? tr("label.pollVisible") : tr("label.pollAnonymous"));
    } else {
        painter->setFont(option.font);
        painter->setPen(colors.color(QStringLiteral("text-muted")));
        for (int i = 0; i < g.description.size(); ++i)
            painter->drawText(QRect(ASK_PAD, g.descriptionTop + i * fm.lineSpacing(), g.width - 2 * ASK_PAD, fm.lineSpacing()),
                              Qt::AlignLeft | Qt::AlignVCenter, g.description[i]);

        footer << tr("label.formQuestions").arg(state["questions"].toArray().size())
               << tr("label.formResponses").arg(std::max(0, state["responses"].toInt()));
        if (state["answered"].toBool()) footer << tr("label.formAnswered");

        // Fill in: the accent while it takes answers.
        const bool overFill = rowHovered && !closed && g.fill.contains(hover);
        painter->setPen(Qt::NoPen);
        QColor fill = colors.color(closed ? QStringLiteral("hover-surface") : overFill ? QStringLiteral("accent-hover")
                                                                                       : QStringLiteral("accent"));
        painter->setBrush(fill);
        painter->drawRoundedRect(QRectF(g.fill), 7, 7);
        painter->setPen(colors.color(closed ? QStringLiteral("text-disabled") : QStringLiteral("selected-text")));
        painter->drawText(g.fill, Qt::AlignCenter, state["answered"].toBool() ? tr("button.changeAnswers") : tr("button.fillIn"));

        if (!g.answers.isNull()) {
            const bool overAnswers = rowHovered && g.answers.contains(hover);
            painter->setPen(QPen(colors.color(overAnswers ? QStringLiteral("border-hover") : QStringLiteral("border")), 1));
            painter->setBrush(colors.surface(QStringLiteral("bg-panel")));
            painter->drawRoundedRect(QRectF(g.answers).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
            painter->setPen(colors.color(QStringLiteral("text-primary")));
            painter->drawText(g.answers, Qt::AlignCenter, tr("button.formAnswers").arg(std::max(0, state["responses"].toInt())));
        }
    }

    // When it stops taking answers.
    const QDateTime closesAt = QDateTime::fromString(state["closesAt"].toString(), Qt::ISODateWithMs);
    if (closed) footer << (card["kind"].toString() == cards::kPoll ? tr("label.pollClosed") : tr("label.formClosed"));
    else if (closesAt.isValid()) footer << tr("label.closesIn").arg(closesIn(closesAt, now));

    painter->setFont(small);
    painter->setPen(colors.color(QStringLiteral("text-faint")));
    painter->drawText(g.footer, Qt::AlignLeft | Qt::AlignVCenter,
                      sfm.elidedText(footer.join(QStringLiteral(" · ")), Qt::ElideRight, g.footer.width()));
    painter->restore();
}

void UiMessageDelegate::paintSticker(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const quint64 id = index.data(UiMessageModel::StickerRole).toULongLong();
    const QRect box(contentOrigin(option, index), QSize(STICKER_SIZE, STICKER_SIZE));
    const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
    auto& catalog = synapsys::utils::ExpressionCatalog::instance();

    // Without the transparent border it may have, so it sits where the message starts.
    const QPixmap pm = catalog.picture(id, STICKER_SIZE, ratio, true);
    if (!pm.isNull()) {
        const QSize shown = (pm.size() / pm.devicePixelRatio()).scaled(box.size(), Qt::KeepAspectRatio);
        painter->drawPixmap(QRect(box.topLeft(), shown), pm);
        return;
    }

    // Not here yet, or gone from the server: its name in its place.
    const auto& colors = synapsys::theme::ThemeColors::instance();
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(colors.color(QStringLiteral("border")), 1, Qt::DashLine));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);

    const auto m = synapsys::model::expressions::stickerTokenPattern().match(index.data(UiMessageModel::ContentRole).toString());
    const QString name = m.hasMatch() ? m.captured(2) : QString();
    painter->setPen(colors.color(QStringLiteral("text-muted")));
    painter->setFont(option.font);
    painter->drawText(box.adjusted(10, 10, -10, -10), Qt::AlignCenter | Qt::TextWordWrap,
                      catalog.byId(id) ? tr("label.stickerLoading") : tr("label.stickerGone").arg(name));
    painter->restore();
}

// --- Size hint ---

QSize UiMessageDelegate::sizeHint(const QStyleOptionViewItem& row,
                                   const QModelIndex& index) const
{
    // The bands above it are measured in the list's font, at its width.
    lastFont_ = row.font;
    if (row.rect.width() > 0) lastRowWidth_ = row.rect.width();

    // An answer is laid out beside its votes, in a card with room around it.
    const QStyleOptionViewItem option = answerOption(row, index);
    const int around = isAnswer(index) ? 2 * kAnswerGap : 0;

    // Room for every row the list holds, so a pass over all of them never pushes out the ones it needs;
    // given back once the list holds far fewer, as after a channel switch. Capped, as each entry is a
    // laid-out document: well above what a list kept to MessageController::kMaxLoadedRows needs, since
    // a cache smaller than the list is passed over in full by every layout, and misses every time.
    if (const QAbstractItemModel* model = index.model()) {
        constexpr int kMostLayouts = 4000;
        const int wanted = std::clamp(model->rowCount() + model->rowCount() / 4 + 64, 300, kMostLayouts);
        if (m_layoutCache.maxCost() < wanted || m_layoutCache.maxCost() > 3 * wanted) m_layoutCache.setMaxCost(wanted);
    }

    // A blocked message hidden, or folded under its placeholder, is only what heads its row.
    using Blocked = UiMessageModel::Blocked;
    const int blocked = blockedState(index);
    if (blocked == static_cast<int>(Blocked::Gone) || blocked == static_cast<int>(Blocked::Folded))
        return QSize(option.rect.width(), bandsAboveHeight(index));

    sizing_ = true;
    const QSize body = messageSizeHint(option, index);
    sizing_ = false;
    return QSize(row.rect.width(), body.height() + bandsAboveHeight(index) + bandsBelowHeight(index) + around);
}

QSize UiMessageDelegate::messageSizeHint(const QStyleOptionViewItem& option,
                                         const QModelIndex& index) const
{
    if (!index.data(UiMessageModel::DeviceChangeRole).toString().isEmpty()) {
        const QFontMetrics fm(synapsys::theme::textFont(synapsys::theme::Text::Meta, option.font));
        return QSize(option.rect.width(), fm.height() + 2 * kDeviceLinePad);
    }

    if (index.data(UiMessageModel::DividerRole).toBool()) {
        if (isHubQuietRow(index)) return QSize(option.rect.width(), hubQuietRowHeight(option.font));
        return QSize(option.rect.width(), 28);
    }

    // Worked out before for the row as it is, at this width: nothing to do again.
    const bool post = isPostCard(index);
    QStyleOptionViewItem measured = option;
    if (post && measured.rect.width() <= 0) measured.rect.setWidth(400);
    const int available = post ? availableContentWidth(measured.rect, index)
                               : option.rect.width() > 0 ? availableContentWidth(option.rect, index) : 300;
    if (const QSize known = knownSize(index, measured, available); known.isValid()) return QSize(option.rect.width(), known.height());

    if (post) {
        CachedLayout* layout = ensureContentLayout(index, measured, available);
        const QSize size(option.rect.width(), postGeometry(measured.rect, index, option.font, layout).bottom - measured.rect.top());
        if (Measure* m = measureAt(layout, available)) {
            m->size = size;
            m->headShift = 0;
            m->sized = true;
        }
        return size;
    }

    constexpr int padding     = 8;
    constexpr int avatarSize  = 40;

    QFont boldFont = option.font; boldFont.setBold(true);
    QFontMetrics boldMetrics(boldFont);

    CachedLayout* layout = ensureContentLayout(index, option, available);

    const int replyHeight = hasTopStrip(index) ? REPLY_SPACE : 0;
    const int bodyHeight  = textHeight(layout, index);

    int imagesHeight = 0;
    if (!index.data(UiMessageModel::DeletedRole).toBool()) {
        const auto attachments = index.data(UiMessageModel::AttachmentsRole).value<QVector<Attachment>>();
        if (!attachments.isEmpty()) {
            layoutImages(attachments, available, &imagesHeight);
            imagesHeight += bodyHeight > 0 ? IMAGE_GAP : 2;
        }
    }

    int filesHeight = 0;
    QStyleOptionViewItem sized = option;
    if (sized.rect.width() <= 0) sized.rect.setWidth(available);
    if (!fileCards(sized, index, &filesHeight).isEmpty())
        filesHeight += bodyHeight > 0 || imagesHeight > 0 ? IMAGE_GAP : 2;

    int previewHeight = 0;
    const PreviewCard card = previewCard(option, index);
    if (!card.card.isNull())
        previewHeight = card.card.height() + (bodyHeight > 0 || imagesHeight > 0 || filesHeight > 0 ? IMAGE_GAP : 2);

    int reactionsHeight = 0;
    reactionChips(sized, index, layout, &reactionsHeight);
    previewHeight += reactionsHeight;

    // A forward's box, over and under its copy.
    const ForwardFrame frame = forwardFrame(index, option.font);
    previewHeight += frame.head + frame.foot;

    // The chip of the thread it started, under all of that.
    if (!threadChipRect(sized, index, layout).isNull()) previewHeight += THREAD_CHIP_GAP + THREAD_CHIP_H;

    // One that follows on from the one above is only its content, and at
    // least as high as the action bar it shows when pointed at.
    Measure* measure = measureAt(layout, available);
    if (continues(index)) {
        const int content = bodyHeight + imagesHeight + filesHeight + previewHeight;
        const QSize size(option.rect.width(), std::max(content + 2 * CONTINUED_PAD, TIGHT_PAD * 2 + TIGHT_BTN));
        if (measure) {
            measure->size = size;
            measure->headShift = 0;
            measure->sized = true;
        }
        return size;
    }

    // Compact: the name beside the first line, or on its own line over the content; no picture to make room for.
    if (compact_) {
        const int head = leadsInline(index) ? 0 : boldMetrics.height();
        const int line = std::max(boldMetrics.height(), QFontMetrics(option.font).height());
        const int content = std::max(head + bodyHeight + imagesHeight + filesHeight + previewHeight, line);
        const QSize size(option.rect.width(), std::max(replyHeight + content + 2 * CONTINUED_PAD, TIGHT_PAD * 2 + TIGHT_BTN));
        if (measure) {
            measure->size = size;
            measure->headShift = 0;
            measure->sized = true;
        }
        return size;
    }

    // As much room under it as over it: the content starts right under the name, as contentOrigin() puts it.
    int contentHeight = replyHeight + boldMetrics.height() - kBodyTuck + bodyHeight + imagesHeight + filesHeight + previewHeight;
    int messageHeight = std::max(avatarSize + replyHeight, contentHeight) + 2 * padding;

    // Followed on by the next one: no more room under it than between the
    // ones that follow, as long as the picture still fits.
    if (continues(index.sibling(index.row() + 1, 0))) {
        // Where the content ends: below the name, as contentOrigin() puts it.
        const int bodyEnd = padding + replyHeight + boldMetrics.height() - kBodyTuck
                          + bodyHeight + imagesHeight + filesHeight + previewHeight;
        messageHeight = std::max(bodyEnd + CONTINUED_PAD, padding + replyHeight + avatarSize + CONTINUED_PAD);
    }

    // As much room over the name's capitals as under the last line's baseline: what the row has
    // to spare beyond its content, and the text's descent, split between above and below.
    const bool followed = continues(index.sibling(index.row() + 1, 0));
    // Counted untucked, so tucking the words up moves them, not the name over them.
    const int spare = messageHeight - padding - (followed ? CONTINUED_PAD : padding) - (contentHeight + kBodyTuck);
    const int shift = std::max(0, (spare + QFontMetrics(option.font).descent()) / 2);
    const QSize size(option.rect.width(), messageHeight);
    if (measure) {
        measure->size = size;
        measure->headShift = shift;
        measure->sized = true;
    }
    return size;
}

QSize UiMessageDelegate::knownSize(const QModelIndex& index, const QStyleOptionViewItem& option, int width) const {
    const QString id = index.data(UiMessageModel::MessageIdRole).toString();
    if (id.isEmpty()) return {};
    CachedLayout* layout = m_layoutCache.object(id);
    const Measure* m = measureAt(layout, width);
    if (!m || !m->sized) return {};

    // Its document as it was built still stands, and so does everything else it was measured from.
    const bool deleted = index.data(UiMessageModel::DeletedRole).toBool();
    const QString body = deleted ? tr("label.messageDeleted") : index.data(UiMessageModel::BodyRole).toString();
    if (!documentStands(layout, index, option, body, deleted) || !(m->key == measureKey(index, option))) return {};
    return m->size;
}

bool UiMessageDelegate::documentStands(const CachedLayout* layout, const QModelIndex& index, const QStyleOptionViewItem& option,
                                       const QString& body, bool deleted) const {
    if (!layout || layout->deleted != deleted || layout->text != index.data(UiMessageModel::TextRevisionRole).toULongLong()) return false;

    // The very words it was built from, compared by their string first, which is the model's own.
    if (layout->body.constData() != body.constData() && layout->body != body) return false;
    if (layout->everyone != index.data(UiMessageModel::MentionEveryoneRole).toBool()) return false;

    // Built in this font and these colours.
    if (layout->font != option.font || layout->ink != option.palette.text().color().rgba()
        || layout->accent != option.palette.highlight().color().rgba() || layout->base != option.palette.base().color().rgba())
        return false;

    // The names it shows by id count only for words that name anyone, the server's emoji only
    // for words that hold some, and the language only for a deleted message's label.
    if (layout->namesInWords) {
        const auto* model = qobject_cast<const UiMessageModel*>(index.model());
        if (layout->names != (model ? model->textGeneration() : 0)) return false;
    }
    if (layout->emojiInWords && layout->catalog != synapsys::utils::ExpressionCatalog::instance().generation()) return false;

    // Laid out for this density, its first line as far after the name as the name now needs.
    if (layout->compact != compact_) return false;
    if (layout->lead > 0 && layout->lead != compactLead(index, option.font)) return false;
    return !deleted || layout->settings == settingsGeneration_;
}

// --- Mouse events ---

bool UiMessageDelegate::editorEvent(QEvent* event, QAbstractItemModel* /*model*/,
                                     const QStyleOptionViewItem& row,
                                     const QModelIndex& index)
{
    // A forum post's menu and its answers' order, in its head and under it; an answer's vote, beside it.
    if (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseButtonPress) {
        const auto* me = static_cast<QMouseEvent*>(event);
        auto* view = qobject_cast<const QAbstractItemView*>(row.widget);
        auto onScreen = [view](const QRect& r) { return view ? QRect(view->viewport()->mapToGlobal(r.topLeft()), r.size()) : r; };
        const bool release = event->type() == QEvent::MouseButtonRelease;
        if (me->button() == Qt::LeftButton && !bulkModeActive_) {
            if (const QRect menu = forumMenuRect(row.rect, index); menu.contains(me->pos())) {
                if (release) emit forumMenuRequested(onScreen(menu));
                return true;
            }
            if (const QRect order = answerOrderRect(row.rect, index); order.contains(me->pos())) {
                if (release) emit answerOrderRequested(onScreen(order));
                return true;
            }
            if (voteButtonRect(row.rect, index).contains(me->pos())) {
                if (release) emit answerVoteClicked(index);
                return true;
            }
        }
    }
    const QStyleOptionViewItem rowOption = answerOption(row, index);

    // Everything below the day separator, which itself does nothing on a click.
    const QStyleOptionViewItem option = bodyOption(rowOption, index);

    // A blocked message out of sight answers nothing; its placeholder answers Show or Hide.
    using Blocked = UiMessageModel::Blocked;
    const int blocked = blockedState(index);
    if (blocked == static_cast<int>(Blocked::Gone)) return false;
    if (const QRect placeholder = blockedBandRect(rowOption.rect, index); !placeholder.isEmpty()
        && (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseButtonPress)) {
        const auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton && blockedButtonRect(placeholder).contains(me->pos())) {
            if (event->type() == QEvent::MouseButtonRelease) emit blockedRunToggled(index);
            return true;
        }
    }
    if (blocked == static_cast<int>(Blocked::Folded)) return false;

    if (event->type() == QEvent::MouseButtonRelease) {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton) {
            // The whole row toggles while selecting.
            if (bulkModeActive_) {
                emit checkToggled(index);
                return true;
            }

            // Why? on a hub post's quiet row (17g-5).
            if (isHubQuietRow(index) && hubQuietWhyRect(option.rect, option.font).contains(me->pos())) {
                emit quietWhyRequested(index.data(UiMessageModel::MessageIdRole).toString());
                return true;
            }

            // Retry under a message to a linked server's person that was not sent (17g-2b).
            if (sendLineRetryRect(rowOption.rect, index).contains(me->pos())) {
                emit retryRequested(index.data(UiMessageModel::MessageIdRole).toString());
                return true;
            }

            // A missed call's line calls back.
            if (index.data(UiMessageModel::CallOutcomeRole).toString() == QLatin1String("missed")) {
                emit callBackRequested();
                return true;
            }

            // A notice of a pin goes to what was pinned.
            const QString target = index.data(UiMessageModel::NoticeTargetRole).toString();
            if (!target.isEmpty()) {
                emit noticeClicked(target);
                return true;
            }

            if (replyButtonRect(option.rect, index).contains(me->pos())) {
                emit replyRequested(index);
                return true;
            }

            if (pinButtonRect(option.rect, index).contains(me->pos())) {
                emit pinRequested(index);
                return true;
            }

            if (threadButtonRect(option.rect, index).contains(me->pos())) {
                emit threadRequested(index);
                return true;
            }

            auto* view = qobject_cast<const QAbstractItemView*>(option.widget);
            auto globalRect = [view](const QRect& r) {
                return view ? QRect(view->viewport()->mapToGlobal(r.topLeft()), r.size()) : r;
            };

            if (const QRect react = reactButtonRect(option.rect, index); react.contains(me->pos())) {
                emit reactionPickerRequested(index, globalRect(react));
                return true;
            }

            if (forwardButtonRect(option.rect, index).contains(me->pos())) {
                emit forwardRequested(index);
                return true;
            }

            if (calendarButtonRect(option.rect, index).contains(me->pos())) {
                emit calendarRequested(index);
                return true;
            }

            if (const QRect more = moreButtonRect(option.rect, index); more.contains(me->pos())) {
                emit moreRequested(index, globalRect(more).bottomLeft());
                return true;
            }

            if (const int button = reflexButtonAt(rowOption.rect, index, me->pos()); button >= 0) {
                emit reflexButtonClicked(index.data(UiMessageModel::MessageIdRole).toString(), button);
                return true;
            }

            if (const QRect menu = reflexMenuAt(rowOption.rect, index, me->pos()); !menu.isNull()) {
                emit reflexMenuClicked(index.data(UiMessageModel::MessageIdRole).toString(),
                                       index.data(UiMessageModel::ReflexCardRole).toJsonObject().value("menu").toObject(), globalRect(menu));
                return true;
            }

            switch (const CardHit hit = cardHitAt(rowOption.rect, index, me->pos()); hit.kind) {
                case CardHit::Option:  emit pollOptionClicked(index, hit.option); return true;
                case CardHit::Fill:    emit formFillClicked(index);               return true;
                case CardHit::Answers: emit formAnswersClicked(index);            return true;
                case CardHit::None:    break;
            }

            for (const ReactionChip& chip : reactionChipsOnScreen(rowOption.rect, index)) {
                if (!chip.rect.contains(me->pos())) continue;
                if (chip.key.isEmpty()) emit reactionPickerRequested(index, globalRect(chip.rect));
                else emit reactionToggled(index, chip.key);
                return true;
            }

            if (const PostGeometry acks = postAckOnScreen(rowOption.rect, index); !acks.ackBar.isNull()) {
                if (!acks.gotIt.isNull() && acks.gotIt.contains(me->pos())) {
                    if (!index.data(UiMessageModel::PostAcksRole).toJsonObject().value("mine").toBool()) emit postAckClicked(index);
                    return true;
                }
                if (!acks.seeWho.isNull() && acks.seeWho.adjusted(-4, -3, 4, 3).contains(me->pos())) {
                    emit postSeeWhoClicked(index);
                    return true;
                }
                if (!acks.remind.isNull() && acks.remind.adjusted(-4, -3, 4, 3).contains(me->pos())) {
                    if (remindText(index) == tr("button.remindThem")) emit postRemindClicked(index);
                    return true;
                }
            }

            if (threadChipOnScreen(rowOption.rect, index).contains(me->pos())) {
                const QString thread = index.data(UiMessageModel::ThreadIdRole).toString();
                if (thread.isEmpty()) emit postCommentClicked(index);
                else emit threadChipClicked(thread);
                return true;
            }

            if (forwardLinkOnScreen(rowOption.rect, index).contains(me->pos())) {
                emit forwardSourceClicked(index.data(UiMessageModel::ForwardRole).toMap());
                return true;
            }

            if (readAllOnScreen(rowOption.rect, index).contains(me->pos())) {
                unfolded_.insert(index.data(UiMessageModel::MessageIdRole).toString());
                emit sizeHintChanged(index);
                return true;
            }

            if (!index.data(UiMessageModel::ReplyRefRole).toString().isEmpty() && replyStripRect(option.rect, index).contains(me->pos())) {
                emit replyPreviewClicked(index);
                return true;
            }

            if (privateDismissRect(option, index).contains(me->pos())) {
                emit privateAnswerDismissed(index.data(UiMessageModel::MessageIdRole).toString());
                return true;
            }

            // Who wrote it: their card, beside what was clicked.
            QRect picture;
            const QRect name = authorNameRect(option.rect, index, option.font, &picture);
            if (name.contains(me->pos()) || picture.contains(me->pos())) {
                emit authorClicked(index, globalRect(name.contains(me->pos()) ? name : picture));
                return true;
            }

            if (editButtonRect(option.rect, index).contains(me->pos())) {
                emit editRequested(index);
                return true;
            }

            if (deleteButtonRect(option.rect, index).contains(me->pos())) {
                emit deleteRequested(index, !me->modifiers().testFlag(Qt::ShiftModifier));
                return true;
            }

            const int star = gifStarAt(rowOption.rect, index, me->pos());
            if (star >= 0) {
                emit gifStarToggled(index, star);
                if (auto* view = qobject_cast<const QAbstractItemView*>(option.widget))
                    view->viewport()->update(option.rect);
                return true;
            }

            const int image = imageAt(rowOption.rect, index, me->pos());
            if (image >= 0) {
                emit imageActivated(index, image);
                return true;
            }

            // A file's button saves it, or shows where it was saved; a video's poster plays it.
            const auto cards = fileCardsOnScreen(rowOption.rect, index);
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i].action.contains(me->pos())) {
                    const auto files = index.data(UiMessageModel::FilesRole).value<QVector<FileAttachment>>();
                    if (i >= files.size()) break;
                    const auto st = AttachmentFiles::instance().statusFor(files[i], isDmContext_);
                    if (!st.savedPath.isEmpty()) emit fileShowRequested(index, i);
                    else if (st.state != AttachmentFiles::State::Failed) emit fileSaveRequested(index, i);
                    return true;
                }

                if (cards[i].poster.contains(me->pos())) {
                    emit playRequested(index, i);
                    return true;
                }

                if (cards[i].card.contains(me->pos())) return true;
            }

            // A preview card opens its link, through the same question as any
            // link whose text is not its address: the title is the sender's word.
            if (previewCardRect(rowOption.rect, index).contains(me->pos())) {
                const QVariantMap p = index.data(UiMessageModel::LinkPreviewRole).toMap();
                emit linkActivated(p.value(QStringLiteral("url")).toString(), p.value(QStringLiteral("title")).toString());
                return true;
            }

            // Inside the content: a checkbox of your own, a spoiler, a link.
            CachedLayout* layout = ensureContentLayout(index, option, availableContentWidth(option.rect, index));
            const QPointF local = me->pos() - contentOrigin(option, index);

            if (canEdit(index)) {
                // Only when the text and the rendering agree on how many tasks
                // there are, so a click can never flip the wrong line.
                const int task = MessageDocument::taskAt(layout->built, local);
                const QString raw = index.data(UiMessageModel::ContentRole).toString();
                if (task >= 0 && layout->built.tasks == synapsys::utils::MessageMarkup::taskCount(raw)) {
                    emit taskToggleRequested(index, task);
                    return true;
                }
            }

            const int spoiler = MessageDocument::spoilerAt(layout->built, local);
            if (spoiler >= 0) {
                QSet<int>& shown = revealedSpoilers_[index.data(UiMessageModel::MessageIdRole).toString()];
                if (shown.contains(spoiler)) shown.remove(spoiler);
                else                         shown.insert(spoiler);
                if (auto* view = qobject_cast<const QAbstractItemView*>(option.widget))
                    view->viewport()->update(option.rect);
                return true;
            }

            const auto link = MessageDocument::linkAt(layout->built, local);
            if (link.href.startsWith(QLatin1String(MessageDocument::kUserLinkScheme))) {
                // A mention opens its person's card beside the pointer, as their name over a message does.
                const quint64 id = link.href.mid(int(qstrlen(MessageDocument::kUserLinkScheme))).toULongLong();
                if (id != 0) emit userMentionClicked(id, globalRect(QRect(me->pos(), QSize(1, 1))));
                return true;
            }
            if (!link.href.isEmpty()) {
                emit linkActivated(link.href, link.text);
                return true;
            }
        }
    }
    return false;
}