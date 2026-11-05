#include "ValueEntryDelegate.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"

#include "ReflexUi.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/MemberItemDelegate.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmapCache>
#include <QSvgRenderer>
#include <QToolTip>

namespace synapsys::ui::reflexes {

namespace {
    // The wireframe's glyphs: a pencil, and an arrow coming round.
    constexpr const char* kPencilPath = "M4 20h4L19 9l-4-4L4 16Z M13.5 6.5l4 4";
    constexpr const char* kResetPath = "M4 12a8 8 0 1 0 2.3-5.6 M4 4v4h4";

    constexpr int kButton = 28;
    constexpr int kButtonGap = 4;
    constexpr int kIcon = 14;
    constexpr int kInitial = 28;
    constexpr int kMostInitials = 4096;

    QColor colour(const char* token) { return synapsys::theme::ThemeColors::instance().color(QLatin1String(token)); }

    /** @brief A stroked 24-unit glyph, rendered once per colour and size, then drawn from the cache. */
    QPixmap glyphPixmap(const char* path, const QColor& stroke, int size, qreal dpr) {
        const QString key = QStringLiteral("reflexValueGlyph|%1|%2|%3|%4")
            .arg(QString::number(reinterpret_cast<quintptr>(path)), QString::number(stroke.rgba()),
                 QString::number(size), QString::number(dpr));
        QPixmap pixmap;
        if (QPixmapCache::find(key, &pixmap)) return pixmap;

        const QByteArray svg = QByteArrayLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"")
            + stroke.name().toLatin1() + QByteArrayLiteral("\" stroke-width=\"2\" stroke-linecap=\"round\" stroke-linejoin=\"round\"><path d=\"")
            + QByteArray(path) + QByteArrayLiteral("\"/></svg>");
        QSvgRenderer renderer(svg);
        pixmap = QPixmap(QSize(size, size) * dpr);
        pixmap.fill(Qt::transparent);
        QPainter p(&pixmap);
        p.setRenderHint(QPainter::Antialiasing, true);
        if (renderer.isValid()) renderer.render(&p, QRectF(QPointF(0, 0), QSizeF(pixmap.size())));
        p.end();
        pixmap.setDevicePixelRatio(dpr);
        QPixmapCache::insert(key, pixmap);
        return pixmap;
    }
}

ValueEntryDelegate::ValueEntryDelegate(std::function<void(const QModelIndex&)> change, std::function<void(const QModelIndex&)> reset,
                                       QObject* parent)
    : QStyledItemDelegate(parent), change_(std::move(change)), reset_(std::move(reset)) {}

QSize ValueEntryDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const {
    return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(kRowHeight));
}

QRect ValueEntryDelegate::buttonRect(const QRect& row, Button button) const {
    // Right-aligned in the last column: the reset last, the pencil before it, for numbers only.
    const int right = row.right() - kPadding;
    const int top = row.top() + (row.height() - kButton) / 2;
    if (button == Reset) return QRect(right - kButton + 1, top, kButton, kButton);
    if (button == Change && numbers_) return QRect(right - 2 * kButton - kButtonGap + 1, top, kButton, kButton);
    return {};
}

ValueEntryDelegate::Button ValueEntryDelegate::buttonAt(const QRect& row, const QPoint& at) const {
    if (buttonRect(row, Reset).contains(at)) return Reset;
    if (buttonRect(row, Change).contains(at)) return Change;
    return None;
}

QPixmap ValueEntryDelegate::initialFor(const QString& name) const {
    const auto it = initials_.constFind(name);
    if (it != initials_.constEnd()) return *it;
    if (initials_.size() >= kMostInitials) initials_.clear();
    return *initials_.insert(name, MemberItemDelegate::avatarFor(name, QString(), kInitial, QColor(), QColor()));
}

void ValueEntryDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    const QRect row = option.rect;

    // As the old rows: a line under each, the hover colour under the pointer; the
    // row picked for the keyboard keeps it, with the accent at its edge.
    const bool picked = option.state & QStyle::State_Selected;
    if (picked || (option.state & QStyle::State_MouseOver)) painter->fillRect(row, colour("hover-surface"));
    if (picked) painter->fillRect(QRect(row.left(), row.top(), 2, row.height()), colour("accent"));
    painter->fillRect(QRect(row.left(), row.bottom(), row.width(), 1), colour("border-subtle"));

    // The columns, as the heading above lays them out.
    const QRect inner = row.adjusted(kPadding, 0, -kPadding, 0);
    const QRect actions(inner.right() - kActionsWidth + 1, inner.top(), kActionsWidth, inner.height());
    const QRect changed(actions.left() - kGap - kChangedWidth, inner.top(), kChangedWidth, inner.height());
    const QRect value(changed.left() - kGap - kValueWidth, inner.top(), kValueWidth, inner.height());
    QRect name(inner.left(), inner.top(), value.left() - kGap - inner.left(), inner.height());

    QFont font = option.font;
    if (index.data(MemberRole).toBool()) {
        const QPixmap initial = initialFor(index.data(NameRole).toString());
        painter->drawPixmap(QRect(name.left(), name.top() + (name.height() - kInitial) / 2, kInitial, kInitial), initial);
        name.setLeft(name.left() + kInitial + 10);
    }
    font = synapsys::theme::textFont(synapsys::theme::Text::Meta, font);
    font.setWeight(QFont::Normal);
    painter->setFont(font);
    painter->setPen(colour("text-bright"));
    painter->drawText(name, Qt::AlignLeft | Qt::AlignVCenter,
                      QFontMetrics(font).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, std::max(0, name.width())));

    font = synapsys::theme::textFont(synapsys::theme::Text::Meta, font);
    font.setWeight(QFont::DemiBold);
    painter->setFont(font);
    painter->drawText(value, Qt::AlignLeft | Qt::AlignVCenter,
                      QFontMetrics(font).elidedText(index.data(ValueTextRole).toString(), Qt::ElideRight, value.width()));

    font = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, font);
    font.setWeight(QFont::Normal);
    painter->setFont(font);
    painter->setPen(colour("text-muted"));
    painter->drawText(changed, Qt::AlignLeft | Qt::AlignVCenter,
                      QFontMetrics(font).elidedText(index.data(ChangedTextRole).toString(), Qt::ElideRight, changed.width()));

    // The buttons: plain glyphs, lit on a rounded square under the pointer.
    const qreal dpr = option.widget ? option.widget->devicePixelRatioF() : qApp->devicePixelRatio();
    for (Button button : { Change, Reset }) {
        const QRect at = buttonRect(row, button);
        if (at.isEmpty()) continue;

        const bool lit = hoveredButton_ == button && hoveredRow_ == index;
        if (lit) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(colour("border"));
            painter->drawRoundedRect(QRectF(at), 6, 6);
        }
        const QPixmap glyph = glyphPixmap(button == Change ? kPencilPath : kResetPath, colour(lit ? "text-primary" : "text-muted"), kIcon, dpr);
        painter->drawPixmap(QRect(at.center().x() - kIcon / 2 + 1, at.center().y() - kIcon / 2 + 1, kIcon, kIcon), glyph);
    }

    painter->restore();
}

void ValueEntryDelegate::clearHover(QWidget* viewport) {
    if (hoveredButton_ == None) return;
    hoveredButton_ = None;
    hoveredRow_ = QPersistentModelIndex();
    if (viewport) viewport->update();
}

bool ValueEntryDelegate::editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                                     const QModelIndex& index) {
    if (event->type() == QEvent::MouseMove) {
        const Button over = buttonAt(option.rect, static_cast<QMouseEvent*>(event)->position().toPoint());
        if (over != hoveredButton_ || hoveredRow_ != index) {
            hoveredButton_ = over;
            hoveredRow_ = over == None ? QPersistentModelIndex() : QPersistentModelIndex(index);
            if (auto* view = qobject_cast<QAbstractItemView*>(parent())) view->viewport()->update();
        }
    }

    // A click on a button is its own; anywhere else picks the row, as in any list.
    if (event->type() == QEvent::MouseButtonRelease) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const Button on = mouse->button() == Qt::LeftButton ? buttonAt(option.rect, mouse->position().toPoint()) : None;
        if (on == Change && change_) { change_(index); return true; }
        if (on == Reset && reset_) { reset_(index); return true; }
    }
    return QStyledItemDelegate::editorEvent(event, model, option, index);
}

bool ValueEntryDelegate::helpEvent(QHelpEvent* event, QAbstractItemView* view, const QStyleOptionViewItem& option,
                                   const QModelIndex& index) {
    const Button over = buttonAt(option.rect, event->pos());
    if (over == None) {
        QToolTip::hideText();
        return true;
    }

    // Who it is about, as plain text: a member's name is theirs to choose.
    const QString name = index.data(NameRole).toString();
    const QString tip = over == Change ? text("tooltip.changeEntry").arg(name) : text("tooltip.resetEntry").arg(name);
    QToolTip::showText(event->globalPos(), synapsys::ui::plainToolTip(tip), view->viewport(), buttonRect(option.rect, over));
    return true;
}

}
