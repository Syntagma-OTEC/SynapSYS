#include "ReflexMenuPopup.h"
#include "src/theme/Typography.h"

#include "src/ui/shell/PopupArea.h"
#include "src/theme/ThemeColors.h"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QWheelEvent>

#include <algorithm>

using namespace synapsys::model;

namespace {
    constexpr int kShadow = 12;      // room around the panel for its shadow
    constexpr int kPad = 6;          // inside the panel, around the rows
    constexpr int kRow = 30;
    constexpr int kGap = 2;          // between rows
    constexpr int kMostRows = 8;     // in sight at once; the rest scroll
    constexpr int kMark = 14;
    constexpr int kDot = 8;
    constexpr int kFooter = 36;      // Cancel and Apply, with the space above them
    constexpr int kButtonH = 28;
    constexpr int kRadius = 8;

    QColor colour(const char* token) { return synapsys::theme::ThemeColors::instance().color(QString::fromLatin1(token)); }

    /** @return The accent lightened toward white, for the dot in a round mark that is on. */
    QColor softAccent() {
        const QColor a = colour("accent"), w = colour("selected-text");
        return QColor::fromRgbF(a.redF() * 0.4 + w.redF() * 0.6, a.greenF() * 0.4 + w.greenF() * 0.6, a.blueF() * 0.4 + w.blueF() * 0.6);
    }
}

ReflexMenuPopup::ReflexMenuPopup(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("reflexMenuPopup"));
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
}

void ReflexMenuPopup::popUp(const QVector<RoleDef>& everyRole, const QVector<quint64>& offered, const QVector<quint64>& held,
                            bool several, const QRect& anchor) {
    rows_.clear();
    ticked_.clear();
    for (quint64 id : offered)
        for (const RoleDef& r : everyRole)
            if (r.id == id) {
                rows_.append({ r.id, r.name, r.color });
                if (held.contains(id)) ticked_.insert(id);
            }
    several_ = several;
    scroll_ = 0;
    pointer_ = { -1, -1 };
    current_ = rows_.isEmpty() ? -1 : 0;
    for (int i = 0; i < rows_.size(); ++i)
        if (ticked_.contains(rows_[i].id)) { current_ = i; break; }
    shown_ = std::min<int>(kMostRows, int(rows_.size()));
    if (rows_.isEmpty()) {
        emit closed();   // nothing left to offer: the dropdown is drawn shut again
        return;
    }

    // As wide as the dropdown, right under it; above it when there is no room below.
    const int panelH = kPad * 2 + shown_ * kRow + (shown_ - 1) * kGap + (several_ ? kFooter : 0);
    setFixedSize(anchor.width() + 2 * kShadow, panelH + 2 * kShadow);
    QPoint pos(anchor.left() - kShadow, anchor.bottom() + 6 - kShadow);
    {
        // Inside the window it opens over, and no larger than it.
        const QRect avail = synapsys::ui::popupArea(this, anchor.center());
        synapsys::ui::fitInto(this, avail);
        if (pos.y() + height() - kShadow > avail.bottom()) pos.setY(anchor.top() - 6 - panelH - kShadow);
        pos.setX(std::clamp(pos.x(), avail.left() - kShadow, std::max(avail.left(), avail.right() - width() + kShadow)));
    }
    reveal(current_);
    move(pos);
    show();
    raise();
    setFocus();
}

QRect ReflexMenuPopup::panel() const {
    return rect().adjusted(kShadow, kShadow, -kShadow, -kShadow);
}

QRect ReflexMenuPopup::rowsArea() const {
    const QRect p = panel().adjusted(kPad, kPad, -kPad, -kPad);
    return QRect(p.left(), p.top(), p.width(), shown_ * kRow + std::max(0, shown_ - 1) * kGap);
}

QRect ReflexMenuPopup::rowRect(int i) const {
    const QRect area = rowsArea();
    const QRect r(area.left(), area.top() + i * (kRow + kGap) - scroll_, area.width(), kRow);
    return r.intersects(area) ? r : QRect();
}

QRect ReflexMenuPopup::applyRect() const {
    const QRect p = panel().adjusted(kPad, kPad, -kPad, -kPad);
    const int w = std::max(72, fontMetrics().horizontalAdvance(tr("button.apply")) + 32);
    return QRect(p.right() - 4 - w + 1, p.bottom() - 2 - kButtonH + 1, w, kButtonH);
}

QRect ReflexMenuPopup::cancelRect() const {
    const QRect apply = applyRect();
    const int w = std::max(72, fontMetrics().horizontalAdvance(tr("button.cancel")) + 28);
    return QRect(apply.left() - 6 - w, apply.top(), w, kButtonH);
}

int ReflexMenuPopup::rowAt(const QPoint& pos) const {
    if (!rowsArea().contains(pos)) return -1;
    for (int i = 0; i < rows_.size(); ++i)
        if (rowRect(i).contains(pos)) return i;
    return -1;
}

void ReflexMenuPopup::reveal(int i) {
    if (i < 0) return;
    const int top = i * (kRow + kGap);
    const int viewH = rowsArea().height();
    if (top < scroll_) scroll_ = top;
    else if (top + kRow > scroll_ + viewH) scroll_ = top + kRow - viewH;
}

void ReflexMenuPopup::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRect box = panel();

    // A soft shadow under it, in rings that fade out.
    for (int i = kShadow; i > 0; i -= 2) {
        QColor shade(0, 0, 0, int(70.0 * (1.0 - double(i) / kShadow) * (1.0 - double(i) / kShadow)) + 4);
        p.setPen(Qt::NoPen);
        p.setBrush(shade);
        p.drawRoundedRect(QRectF(box).adjusted(-i, -i + 4, i, i + 4), kRadius + i, kRadius + i);
    }
    p.setPen(QPen(colour("border-hover"), 1));
    p.setBrush(colour("bg-elevated"));
    p.drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), kRadius, kRadius);

    // The rows: the one under the pointer or the keys lit, each a mark, the role's colour and its name.
    p.save();
    p.setClipRect(rowsArea());

    // Names in the chat's own size, as the dropdown above shows them.
    const QFont name = font();
    p.setFont(name);
    const QFontMetrics fm(name);
    for (int i = 0; i < rows_.size(); ++i) {
        const QRect r = rowRect(i);
        if (r.isNull()) continue;
        const bool on = ticked_.contains(rows_[i].id);
        if (i == current_) {
            p.setPen(Qt::NoPen);
            p.setBrush(colour("hover-surface"));
            p.drawRoundedRect(QRectF(r), 6, 6);
        }

        const QRectF mark(r.left() + 10 + 1, r.center().y() - kMark / 2.0 + 1, kMark - 2, kMark - 2);
        if (!several_) {
            p.setPen(QPen(on ? colour("accent") : colour("text-disabled"), 2));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(mark);
            if (on) {
                p.setPen(Qt::NoPen);
                p.setBrush(softAccent());
                p.drawEllipse(QRectF(mark.center().x() - 3, mark.center().y() - 3, 6, 6));
            }
        } else {
            p.setPen(QPen(on ? colour("accent") : colour("text-disabled"), 2));
            p.setBrush(on ? colour("accent") : QColor(Qt::transparent));
            p.drawRoundedRect(mark, 3, 3);
            if (on) {
                QPainterPath tick;
                tick.moveTo(mark.left() + 2.5, mark.center().y() + 0.2);
                tick.lineTo(mark.left() + 5, mark.bottom() - 2.8);
                tick.lineTo(mark.right() - 2.2, mark.top() + 2.8);
                p.setPen(QPen(colour("selected-text"), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p.setBrush(Qt::NoBrush);
                p.drawPath(tick);
            }
        }

        // A role without a colour of its own shows the one names have.
        const int dotLeft = r.left() + 10 + kMark + 10;
        p.setPen(Qt::NoPen);
        p.setBrush(rows_[i].color ? QColor::fromRgb(rows_[i].color) : colour("text-muted"));
        p.drawEllipse(QRectF(dotLeft, r.center().y() - kDot / 2.0 + 0.5, kDot, kDot));

        const QRect text(dotLeft + kDot + 10, r.top(), r.right() - dotLeft - kDot - 20, r.height());
        p.setPen(colour("text-bright"));
        p.drawText(text, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(rows_[i].name, Qt::ElideRight, text.width()));
    }
    p.restore();

    // Several at a time: Cancel, then Apply, on the right under the rows.
    if (several_) {
        QFont small = font();
        small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
        const QRect cancel = cancelRect(), apply = applyRect();
        const bool overCancel = cancel.contains(pointer_), overApply = apply.contains(pointer_);
        p.setPen(QPen(colour(overCancel ? "border-hover" : "border"), 1));
        p.setBrush(overCancel ? colour("hover-surface") : QColor(Qt::transparent));
        p.drawRoundedRect(QRectF(cancel).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
        p.setFont(small);
        p.setPen(colour("text-primary"));
        p.drawText(cancel, Qt::AlignCenter, tr("button.cancel"));

        p.setPen(Qt::NoPen);
        p.setBrush(colour(overApply ? "accent-hover" : "accent"));
        p.drawRoundedRect(QRectF(apply), 7, 7);
        small.setWeight(QFont::DemiBold);
        p.setFont(small);
        p.setPen(colour("selected-text"));
        p.drawText(apply, Qt::AlignCenter, tr("button.apply"));
    }
}

void ReflexMenuPopup::mouseMoveEvent(QMouseEvent* event) {
    pointer_ = event->position().toPoint();
    if (const int row = rowAt(pointer_); row >= 0) current_ = row;
    update();
}

void ReflexMenuPopup::leaveEvent(QEvent*) {
    pointer_ = { -1, -1 };
    update();
}

void ReflexMenuPopup::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    const QPoint at = event->position().toPoint();

    // A click beside it closes it, as any popup.
    if (!panel().contains(at)) {
        hide();
        return;
    }
    if (const int row = rowAt(at); row >= 0) {
        choose(row);
        return;
    }
    if (several_ && applyRect().contains(at)) apply();
    else if (several_ && cancelRect().contains(at)) hide();
}

void ReflexMenuPopup::wheelEvent(QWheelEvent* event) {
    const int most = std::max(0, int(rows_.size()) * (kRow + kGap) - kGap - rowsArea().height());
    scroll_ = std::clamp(scroll_ - event->angleDelta().y() / 4, 0, most);
    update();
}

void ReflexMenuPopup::keyPressEvent(QKeyEvent* event) {
    switch (event->key()) {
        case Qt::Key_Up:
        case Qt::Key_Down:
            if (!rows_.isEmpty()) {
                current_ = std::clamp(current_ + (event->key() == Qt::Key_Down ? 1 : -1), 0, int(rows_.size()) - 1);
                reveal(current_);
                update();
            }
            return;
        case Qt::Key_Space:
            choose(current_);
            return;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (several_) apply();
            else choose(current_);
            return;
        case Qt::Key_Escape:
            hide();
            return;
        default:
            QFrame::keyPressEvent(event);
    }
}

void ReflexMenuPopup::hideEvent(QHideEvent* event) {
    QFrame::hideEvent(event);
    emit closed();
}

void ReflexMenuPopup::choose(int row) {
    if (row < 0 || row >= rows_.size()) return;
    const quint64 id = rows_[row].id;

    // One at a time: that one, at once; the one held already changes nothing.
    if (!several_) {
        const bool same = ticked_.contains(id);
        hide();
        if (!same) emit picked({ id });
        return;
    }
    if (!ticked_.remove(id)) ticked_.insert(id);
    update();
}

void ReflexMenuPopup::apply() {
    QVector<quint64> roles;
    for (const Row& r : std::as_const(rows_))
        if (ticked_.contains(r.id)) roles.append(r.id);
    hide();
    emit picked(roles);
}
