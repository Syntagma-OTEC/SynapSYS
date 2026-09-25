#include "UiMessageDelegate.h"
#include "src/utils/AvatarCache.h"
#include "src/ui/components/models/UiMessageModel.h"
#include <QPainter>
#include <QEvent>
#include <QMouseEvent>
#include <algorithm>
#include "src/ui/components/elements/EmojiPicker/EmojiTextUtils.h"
#include <QTextLayout>
#include "src/model/Role.h"

using namespace synapsys::model;

static const int BTN_SIZE    = 20;
static const int BTN_MARGIN  = 4;
static const int BTN_SPACING = 4;
static const int CB_SIZE     = 20;

// --- Helpers ---

bool UiMessageDelegate::canEdit(const QModelIndex& index) const {
    if (index.data(UiMessageModel::DeletedRole).toBool()) return false;
    return index.data(UiMessageModel::UsernameRole).toString() == currentUsername_;
}

bool UiMessageDelegate::canDelete(const QModelIndex& index) const {
    if (index.data(UiMessageModel::DeletedRole).toBool()) return false;

    const QString authorUsername = index.data(UiMessageModel::UsernameRole).toString();
    if (authorUsername == currentUsername_) return true;

    if (isDmContext_) return false;   // E2E DMs: only the sender can ever remove their own message

    const QString authorRoleStr = index.data(UiMessageModel::AuthorRoleRole).toString();
    return roleCanTarget(roleFromString(currentRole_), roleFromString(authorRoleStr));
}

QRect UiMessageDelegate::editButtonRect(const QRect& r) const {
    int x = r.right() - BTN_MARGIN - BTN_SIZE;
    int y = r.top()   + BTN_MARGIN;
    return QRect(x, y, BTN_SIZE, BTN_SIZE);
}

QRect UiMessageDelegate::deleteButtonRect(const QRect& r) const {
    QRect eb = editButtonRect(r);
    return QRect(eb.left() - BTN_SPACING - BTN_SIZE, eb.top(), BTN_SIZE, BTN_SIZE);
}

QRect UiMessageDelegate::checkboxRect(const QRect& r) const {
    // Centred against the avatar, not the top edge, so it stays level with the
    // row instead of floating above a tall message.
    constexpr int avatarTop  = 8;
    constexpr int avatarSize = 40;
    return QRect(r.left() + 8, r.top() + avatarTop + (avatarSize - CB_SIZE) / 2,
                 CB_SIZE, CB_SIZE);
}

int UiMessageDelegate::availableContentWidth(const QRect& rect) const {
    constexpr int padding       = 8;
    constexpr int avatarSize    = 40;
    constexpr int avatarSpacing = 12;

    int textX = rect.left() + leftOffset() + padding + avatarSize + avatarSpacing;
    return rect.width() - textX - padding
           - (BTN_SIZE * 2 + BTN_SPACING + BTN_MARGIN * 2 + 8);
}

QFont UiMessageDelegate::contentFontFor(const QStyleOptionViewItem& option, bool isDeleted) const {
    QFont f = option.font;
    if (isDeleted) f.setItalic(true);
    return f;
}

UiMessageDelegate::CachedLayout* UiMessageDelegate::ensureContentLayout(const QModelIndex& index, const QString& content,
                                             const QFont& font, int availableWidth) const
{
    const QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
    const QString key = messageId + QLatin1Char('|') + QString::number(availableWidth);

    if (CachedLayout* cached = m_layoutCache.object(key)) {
        if (cached->content == content && cached->font == font)
            return cached;
    }

    auto* entry = new CachedLayout;
    entry->content = content;
    entry->font = font;
    entry->size = EmojiTextUtils::layoutText(
        entry->layout, content, font, availableWidth,
        1.35,
        16.0
    );
    m_layoutCache.insert(key, entry);
    return entry;
}

// --- Paint ---

void UiMessageDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                               const QModelIndex& index) const
{
    painter->save();

    const QString messageId   = index.data(UiMessageModel::MessageIdRole).toString();
    if (messageId.startsWith(QStringLiteral("divider-"))) {
        const QString label = index.data(UiMessageModel::ContentRole).toString();

        QFont dividerFont = option.font;
        dividerFont.setItalic(true);
        dividerFont.setPointSize(dividerFont.pointSize() - 1);
        painter->setFont(dividerFont);
        painter->setPen(QColor(150, 150, 150));

        painter->drawText(option.rect, Qt::AlignCenter, label);
        painter->restore();
        return;
    }

    const QString username    = index.data(UiMessageModel::UsernameRole).toString();
    const QString timestamp   = index.data(UiMessageModel::TimestampRole).toString();
    const bool    isDeleted   = index.data(UiMessageModel::DeletedRole).toBool();
    const bool    isEdited    = index.data(UiMessageModel::EditedRole).toBool();
    const QString profileB64  = index.data(UiMessageModel::ProfilePictureRole).toString();
    QString content = isDeleted
        ? tr("label.messageDeleted")
        : index.data(UiMessageModel::ContentRole).toString();

    const QRect rect = option.rect;

    constexpr int padding              = 8;
    constexpr int avatarSize           = 40;
    constexpr int avatarSpacing        = 12;
    constexpr int usernameTimestampGap = 10;

    QFont boldFont = option.font; boldFont.setBold(true);
    QFontMetrics boldMetrics(boldFont);

    QFont contentFont = contentFontFor(option, isDeleted);
    QFontMetrics contentMetrics(contentFont);

    QFont smallFont = option.font;
    smallFont.setPointSize(10);
    QFontMetrics smallMetrics(smallFont);

    int textX          = rect.left() + leftOffset() + padding + avatarSize + avatarSpacing;
    int availableWidth = availableContentWidth(rect);

    CachedLayout* layout = ensureContentLayout(index, content, contentFont, availableWidth);
    const QSize& contentSize = layout->size;

    int avatarX = rect.left() + leftOffset() + padding;
    int avatarY = rect.top() + padding;

    if (bulkModeActive_) {
        const bool checked = checkedIds_ && checkedIds_->contains(messageId);
        const bool hovered = (index == hoveredIndex_);

        painter->setRenderHint(QPainter::Antialiasing, true);

        // The row carries the selection, so glancing down the list shows what
        // is picked without hunting for tick marks.
        if (checked || hovered) {
            QColor tint = option.palette.highlight().color();
            tint.setAlpha(checked ? 38 : 24);
            painter->setPen(Qt::NoPen);
            painter->setBrush(tint);
            painter->drawRoundedRect(rect.adjusted(4, 1, -4, -1), 6, 6);
        }

        const QRectF box = QRectF(checkboxRect(rect)).adjusted(0.5, 0.5, -0.5, -0.5);

        if (checked) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(option.palette.highlight());
            painter->drawRoundedRect(box, 5, 5);

            QPen tick(option.palette.highlightedText().color(), 2.0);
            tick.setCapStyle(Qt::RoundCap);
            tick.setJoinStyle(Qt::RoundJoin);
            painter->setPen(tick);
            painter->setBrush(Qt::NoBrush);

            const qreal w = box.width();
            QPolygonF check;
            check << box.topLeft() + QPointF(w * 0.26, w * 0.52)
                  << box.topLeft() + QPointF(w * 0.43, w * 0.70)
                  << box.topLeft() + QPointF(w * 0.76, w * 0.32);
            painter->drawPolyline(check);
        } else {
            QColor border = option.palette.text().color();
            border.setAlpha(hovered ? 170 : 90);
            painter->setPen(QPen(border, 1.5));
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(box, 5, 5);
        }

        painter->setRenderHint(QPainter::Antialiasing, false);
    }

    if (!profileB64.isEmpty()) {
        QPixmap avatar = AvatarCache::instance().get(username, profileB64, avatarSize);
        if (!avatar.isNull()) {
            painter->drawPixmap(QRect(avatarX, avatarY, avatarSize, avatarSize), avatar);
        }
    }

    int y = rect.top() + padding;
    int headerBaselineY = y + boldMetrics.capHeight();
    painter->setFont(boldFont);
    painter->setPen(option.palette.text().color());
    painter->drawText(textX, headerBaselineY, username);

    int tsX = textX + boldMetrics.horizontalAdvance(username) + usernameTimestampGap;
    painter->setFont(smallFont);
    painter->setPen(QColor(114, 118, 125));
    painter->drawText(tsX, headerBaselineY, timestamp);

    if (isEdited && !isDeleted) {
        int editedX = tsX + smallMetrics.horizontalAdvance(timestamp) + usernameTimestampGap;
        painter->drawText(editedX, headerBaselineY, tr("label.editedIndicator"));
    }

    y += boldMetrics.height();
    QRect contentDrawRect(textX, y, availableWidth, contentSize.height());
    painter->setPen(isDeleted
        ? QColor(114, 118, 125)
        : option.palette.text().color());

    layout->layout.draw(painter, contentDrawRect.topLeft());

    if (index == hoveredIndex_ && !bulkModeActive_) {
        auto drawBtn = [&](const QRect& r, const QString& icon, bool enabled) {
            if (!enabled) return;
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(70, 70, 70, 180));
            painter->drawRoundedRect(r, 4, 4);
            painter->setPen(Qt::white);
            painter->setFont(option.font);
            painter->drawText(r, Qt::AlignCenter, icon);
        };

        drawBtn(editButtonRect(rect),   "✏", canEdit(index));
        drawBtn(deleteButtonRect(rect), "🗑", canDelete(index));
    }

    painter->restore();
}

// --- Size hint ---

QSize UiMessageDelegate::sizeHint(const QStyleOptionViewItem& option,
                                   const QModelIndex& index) const
{
    const QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
    if (messageId.startsWith(QStringLiteral("divider-"))) {
        return QSize(option.rect.width(), 28);
    }

    const QString content = index.data(UiMessageModel::DeletedRole).toBool()
        ? tr("label.messageDeleted")
        : index.data(UiMessageModel::ContentRole).toString();

    constexpr int padding     = 8;
    constexpr int spacing     = 6;
    constexpr int avatarSize  = 40;

    QFont boldFont = option.font; boldFont.setBold(true);
    QFontMetrics boldMetrics(boldFont);

    const bool isDeleted = index.data(UiMessageModel::DeletedRole).toBool();
    QFont contentFont = contentFontFor(option, isDeleted);

    int available = option.rect.width() > 0
        ? availableContentWidth(option.rect)
        : 300;

    CachedLayout* layout = ensureContentLayout(index, content, contentFont, available);
    const QSize& contentSize = layout->size;

    int textHeight    = boldMetrics.height() + spacing + contentSize.height();
    int messageHeight = std::max(avatarSize, textHeight) + 2 * padding;

    return QSize(option.rect.width(), messageHeight - 4);
}

// --- Mouse events ---

bool UiMessageDelegate::editorEvent(QEvent* event, QAbstractItemModel* /*model*/,
                                     const QStyleOptionViewItem& option,
                                     const QModelIndex& index)
{
    if (event->type() == QEvent::MouseButtonRelease) {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton) {
            // The whole row toggles while selecting: picking twenty messages
            // should not mean hitting a twenty pixel box twenty times.
            if (bulkModeActive_) {
                emit checkToggled(index);
                return true;
            }
            if (canEdit(index) && editButtonRect(option.rect).contains(me->pos())) {
                emit editRequested(index);
                return true;
            }
            if (canDelete(index) && deleteButtonRect(option.rect).contains(me->pos())) {
                emit deleteRequested(index);
                return true;
            }
        }
    }
    return false;
}