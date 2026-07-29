#include "UiMessageDelegate.h"
#include "../../model/qt/UiMessageModel.h"
#include <QPainter>
#include <QPainterPath>
#include <QTextOption>
#include <QEvent>
#include <QMouseEvent>
#include <algorithm>
#include "floatingElements/EmojiPicker/EmojiTextUtils.h"
#include <QTextLayout>
#include "../../model/Role.h"

using namespace synapsys::model;

static const int BTN_SIZE    = 20;
static const int BTN_MARGIN  = 4;
static const int BTN_SPACING = 4;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

bool UiMessageDelegate::canEdit(const QModelIndex& index) const {
    if (index.data(UiMessageModel::DeletedRole).toBool()) return false;
    return index.data(UiMessageModel::UsernameRole).toString() == currentUsername_;
}

bool UiMessageDelegate::canDelete(const QModelIndex& index) const {
    if (index.data(UiMessageModel::DeletedRole).toBool()) return false;

    const QString authorUsername = index.data(UiMessageModel::UsernameRole).toString();
    if (authorUsername == currentUsername_) return true;

    const QString authorRoleStr = index.data(UiMessageModel::AuthorRoleRole).toString();
    return roleCanTarget(roleFromString(currentRole_), roleFromString(authorRoleStr));
}

QRect UiMessageDelegate::editButtonRect(const QRect& r) const {
    // Edit button: top-right, then delete to its left
    int x = r.right() - BTN_MARGIN - BTN_SIZE;
    int y = r.top()   + BTN_MARGIN;
    return QRect(x, y, BTN_SIZE, BTN_SIZE);
}

QRect UiMessageDelegate::deleteButtonRect(const QRect& r) const {
    QRect eb = editButtonRect(r);
    return QRect(eb.left() - BTN_SPACING - BTN_SIZE, eb.top(), BTN_SIZE, BTN_SIZE);
}

// ---------------------------------------------------------------------------
// Paint
// ---------------------------------------------------------------------------

void UiMessageDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                               const QModelIndex& index) const
{
    painter->save();

    const QString username    = index.data(UiMessageModel::UsernameRole).toString();
    const QString timestamp   = index.data(UiMessageModel::TimestampRole).toString();
    const bool    isDeleted   = index.data(UiMessageModel::DeletedRole).toBool();
    const bool    isEdited    = index.data(UiMessageModel::EditedRole).toBool();
    const QString profileB64  = index.data(UiMessageModel::ProfilePictureRole).toString();
    QString content = isDeleted
        ? tr("label.messageDeleted")
        : index.data(UiMessageModel::ContentRole).toString();

    const QRect rect = option.rect;

    // Layout constants
    constexpr int padding              = 8;
    constexpr int spacing              = 6;
    constexpr int avatarSize           = 40;
    constexpr int avatarSpacing        = 12;
    constexpr int usernameTimestampGap = 10;

    QFont boldFont = option.font; boldFont.setBold(true);
    QFontMetrics boldMetrics(boldFont);

    QFont contentFont = option.font;
    if (isDeleted) { contentFont.setItalic(true); }
    QFontMetrics contentMetrics(contentFont);

    QFont smallFont = option.font;
    smallFont.setPointSize(11);
    QFontMetrics smallMetrics(smallFont);

    int textX          = rect.left() + padding + avatarSize + avatarSpacing;
    int availableWidth = rect.width() - textX - padding
                         - (BTN_SIZE * 2 + BTN_SPACING + BTN_MARGIN * 2 + 8);

    QTextLayout contentLayout;
    QSize contentSize = EmojiTextUtils::layoutText(contentLayout, content, contentFont, availableWidth);

    int textHeight    = boldMetrics.height() + spacing + contentSize.height();
    int messageHeight = std::max(avatarSize, textHeight) + 2 * padding;

    int avatarX = rect.left() + padding;
    int avatarY = rect.top() + (messageHeight - avatarSize) / 2;

    // Avatar
    if (!profileB64.isEmpty()) {
        QPixmap avatar;
        avatar.loadFromData(QByteArray::fromBase64(profileB64.toUtf8()));
        if (!avatar.isNull()) {
            avatar = avatar.scaled(avatarSize, avatarSize,
                Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
            QRect ar(avatarX, avatarY, avatarSize, avatarSize);
            QPainterPath path; path.addEllipse(ar);
            painter->setClipPath(path);
            painter->drawPixmap(ar, avatar);
            painter->setClipping(false);
        }
    }

    // Username
    int y = rect.top() + padding;
    painter->setFont(boldFont);
    painter->setPen(option.palette.text().color());
    painter->drawText(textX, y + boldMetrics.ascent(), username);

    // Timestamp
    int tsX = textX + boldMetrics.horizontalAdvance(username) + usernameTimestampGap;
    painter->setFont(smallFont);
    painter->setPen(QColor(114, 118, 125));
    painter->drawText(tsX, y + boldMetrics.ascent(), timestamp);

    // Edited indicator
    if (isEdited && !isDeleted) {
        int editedX = tsX + smallMetrics.horizontalAdvance(timestamp) + usernameTimestampGap;
        painter->drawText(editedX, y + boldMetrics.ascent(), tr("label.editedIndicator"));
    }

    // Content
    y += boldMetrics.height() + spacing;
    QRect contentDrawRect(textX, y, availableWidth, contentSize.height());
    painter->setPen(isDeleted
        ? QColor(114, 118, 125)
        : option.palette.text().color());

    contentLayout.draw(painter, contentDrawRect.topLeft());

    // Hover buttons — show only when this index is hovered
    if (index == hoveredIndex_) {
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

// ---------------------------------------------------------------------------
// Size hint
// ---------------------------------------------------------------------------

QSize UiMessageDelegate::sizeHint(const QStyleOptionViewItem& option,
                                   const QModelIndex& index) const
{
    const QString content = index.data(UiMessageModel::DeletedRole).toBool()
        ? tr("label.messageDeleted")
        : index.data(UiMessageModel::ContentRole).toString();

    constexpr int padding     = 8;
    constexpr int spacing     = 6;
    constexpr int avatarSize  = 40;
    constexpr int avatarSpacing = 12;

    QFont boldFont = option.font; boldFont.setBold(true);
    QFontMetrics boldMetrics(boldFont);

    QFont contentFont = option.font;

    int available = option.rect.width() > 0
        ? option.rect.width() - (padding + avatarSize + avatarSpacing) - padding - 56
        : 300;

    QTextLayout contentLayout;
    QSize contentSize = EmojiTextUtils::layoutText(contentLayout, content, contentFont, available);

    int textHeight    = boldMetrics.height() + spacing + contentSize.height();
    int messageHeight = std::max(avatarSize, textHeight) + 2 * padding;

    return QSize(option.rect.width(), messageHeight - 4);
}

// ---------------------------------------------------------------------------
// Mouse events — detect hover button clicks
// ---------------------------------------------------------------------------

bool UiMessageDelegate::editorEvent(QEvent* event, QAbstractItemModel* /*model*/,
                                     const QStyleOptionViewItem& option,
                                     const QModelIndex& index)
{
    if (event->type() == QEvent::MouseButtonRelease) {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton) {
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