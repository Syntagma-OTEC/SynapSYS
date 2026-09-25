#include "UiMessageDelegate.h"
#include "src/utils/AvatarCache.h"
#include "src/ui/components/models/UiMessageModel.h"
#include <QApplication>
#include <QPainter>
#include <QEvent>
#include <QMouseEvent>
#include <QSvgRenderer>
#include <algorithm>
#include "src/ui/components/elements/EmojiPicker/EmojiTextUtils.h"
#include <QTextLayout>
#include "src/model/Role.h"

using namespace synapsys::model;

static const int BTN_SIZE    = 24;
static const int BTN_MARGIN  = 6;
static const int BTN_SPACING = 2;
static const int BAR_PAD     = 3;
static const int ICON_SIZE   = 14;
static const int CB_SIZE     = 20;

static const QLatin1String kPencilIcon(":/icons/assets/pencil.svg");
static const QLatin1String kTrashIcon(":/icons/assets/trashbin.svg");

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

QRect UiMessageDelegate::actionSlotRect(const QRect& r, int slotFromRight) const {
    const int right = r.right() - BTN_MARGIN - BAR_PAD;
    const int x = right - (slotFromRight + 1) * BTN_SIZE - slotFromRight * BTN_SPACING;
    return QRect(x, r.top() + BAR_PAD, BTN_SIZE, BTN_SIZE);
}

QRect UiMessageDelegate::editButtonRect(const QRect& r, const QModelIndex& index) const {
    if (!canEdit(index)) return {};
    return actionSlotRect(r, 0);
}

QRect UiMessageDelegate::deleteButtonRect(const QRect& r, const QModelIndex& index) const {
    if (!canDelete(index)) return {};
    // Takes the outer slot only when there is no edit button to sit beside, so
    // a row offering one action does not leave a gap where the other would be.
    return actionSlotRect(r, canEdit(index) ? 1 : 0);
}

QRect UiMessageDelegate::actionBarRect(const QRect& r, const QModelIndex& index) const {
    const int buttons = (canEdit(index) ? 1 : 0) + (canDelete(index) ? 1 : 0);
    if (buttons == 0) return {};

    const int w = BAR_PAD * 2 + buttons * BTN_SIZE + (buttons - 1) * BTN_SPACING;
    const int h = BAR_PAD * 2 + BTN_SIZE;
    // Flush with the row's top edge rather than inset, so it reads as perched on
    // the message the way Discord's does, without painting outside the row.
    return QRect(r.right() - BTN_MARGIN - w, r.top(), w, h);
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
           - (BAR_PAD * 2 + BTN_SIZE * 2 + BTN_SPACING + BTN_MARGIN + 8);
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

    // A faint wash under the row being pointed at, so the hover actions do not
    // float over nothing.
    if (index == hoveredIndex_ && !bulkModeActive_) {
        QColor wash = option.palette.text().color();
        wash.setAlpha(12);
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(wash);
        painter->drawRoundedRect(rect.adjusted(4, 1, -4, -1), 6, 6);
        painter->setRenderHint(QPainter::Antialiasing, false);
    }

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

    const QRect bar = (index == hoveredIndex_ && !bulkModeActive_)
        ? actionBarRect(rect, index)
        : QRect();

    if (!bar.isNull()) {
        painter->setRenderHint(QPainter::Antialiasing, true);

        const QColor textColour = option.palette.text().color();
        auto shade = [&textColour](int alpha) {
            QColor c = textColour;
            c.setAlpha(alpha);
            return c;
        };

        painter->setPen(QPen(shade(45), 1));
        painter->setBrush(shade(20));
        painter->drawRoundedRect(QRectF(bar).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);

        auto drawBtn = [&](const QRect& r, const QString& iconPath, bool danger) {
            if (r.isNull()) return;
            const bool over = r.contains(hoveredPos_);

            if (over) {
                painter->setPen(Qt::NoPen);
                painter->setBrush(danger ? option.palette.highlight().color() : shade(45));
                painter->drawRoundedRect(r, 6, 6);
            }

            QColor tint = textColour;
            if (over && danger) tint = option.palette.highlightedText().color();
            else                tint.setAlpha(over ? 255 : 165);

            const QPoint topLeft = r.center() - QPoint(ICON_SIZE / 2 - 1, ICON_SIZE / 2 - 1);
            painter->drawPixmap(QRect(topLeft, QSize(ICON_SIZE, ICON_SIZE)),
                                tintedIcon(iconPath, ICON_SIZE, tint));
        };

        drawBtn(deleteButtonRect(rect, index), kTrashIcon,  true);
        drawBtn(editButtonRect(rect, index),   kPencilIcon, false);

        painter->setRenderHint(QPainter::Antialiasing, false);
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
            if (editButtonRect(option.rect, index).contains(me->pos())) {
                emit editRequested(index);
                return true;
            }
            if (deleteButtonRect(option.rect, index).contains(me->pos())) {
                emit deleteRequested(index);
                return true;
            }
        }
    }
    return false;
}