#include "AttachmentTray.h"
#include "src/theme/Typography.h"

#include "src/ui/base/PlainText.h"

#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>

namespace {
    constexpr int kTile   = 64;
    constexpr int kGap    = 10;
    constexpr int kLeft   = 10;
    constexpr int kTop    = 10;
    constexpr int kRemove = 20;

    // The theme's own danger colour is not reachable from here; this is the
    // fallback palette's, which reads on light and dark alike.
    const QColor kDanger(240, 98, 93);
}

AttachmentTray::AttachmentTray(QWidget* parent) : QWidget(parent), left_(kLeft), top_(kTop) {
    setObjectName("attachmentTray");
    setMouseTracking(true);
    setAttribute(Qt::WA_Hover);
    hide();
}

void AttachmentTray::setItems(const QVector<Item>& items) {
    items_ = items;
    update();
}

void AttachmentTray::setStatus(const QString& status) {
    if (status_ == status) return;
    status_ = status;
    update();
}

void AttachmentTray::setInsets(int left, int top) {
    left_ = left;
    top_ = top;
    update();
}

int AttachmentTray::contentHeight() const {
    // The tiles, the names under them, and the remove buttons that stand out above the top row.
    return top_ + kTile + 3 + QFontMetrics(font()).height() + 4;
}

QRect AttachmentTray::tileRect(int i) const {
    return QRect(left_ + i * (kTile + kGap), top_, kTile, kTile);
}

QRect AttachmentTray::removeRect(int i) const {
    const QRect t = tileRect(i);
    return QRect(t.right() - kRemove + 6, t.top() - 6, kRemove, kRemove);
}

int AttachmentTray::tileAt(const QPoint& pos) const {
    for (int i = 0; i < items_.size(); ++i)
        if (tileRect(i).adjusted(0, -6, 6, 16).contains(pos)) return i;
    return -1;
}

void AttachmentTray::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QColor text = palette().text().color();
    QColor faint = text;
    faint.setAlpha(18);

    QColor muted = text;
    muted.setAlpha(150);

    QFont small = font();
    small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
    const QFontMetrics fm(small);

    for (int i = 0; i < items_.size(); ++i) {
        const Item& item = items_[i];
        const QRect tile = tileRect(i);

        QPainterPath clip;
        clip.addRoundedRect(QRectF(tile), 6, 6);

        p.save();
        p.setClipPath(clip);
        p.fillRect(tile, faint);

        if (!item.thumb.isNull()) {
            const QSize fill = item.thumb.deviceIndependentSize().toSize()
                                   .scaled(tile.size(), Qt::KeepAspectRatioByExpanding);
            QRect target(QPoint(0, 0), fill);
            target.moveCenter(tile.center());
            p.drawPixmap(target, item.thumb);
        }

        // Dimmed until it can be sent, with the upload's progress along the bottom.
        if (item.state == State::Preparing || item.state == State::Uploading) {
            p.fillRect(tile, QColor(0, 0, 0, 90));

            const QRect track(tile.left() + 6, tile.bottom() - 9, tile.width() - 12, 4);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 255, 255, 70));
            p.drawRoundedRect(track, 2, 2);

            if (item.state == State::Uploading) {
                p.setBrush(palette().highlight());
                p.drawRoundedRect(QRect(track.left(), track.top(), int(track.width() * item.progress), track.height()), 2, 2);
            }
        }

        if (item.state == State::Failed) p.fillRect(tile, QColor(kDanger.red(), kDanger.green(), kDanger.blue(), 70));
        p.restore();

        p.setPen(QPen(item.state == State::Failed ? kDanger : QColor(text.red(), text.green(), text.blue(), 40), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(tile).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);

        p.setFont(small);
        p.setPen(item.state == State::Failed ? kDanger : muted);
        p.drawText(QRect(tile.left() - 2, tile.bottom() + 3, tile.width() + 4, fm.height()),
                   Qt::AlignHCenter | Qt::AlignTop, fm.elidedText(item.name, Qt::ElideMiddle, tile.width() + 4));

        // The remove button, on the tile's corner, whenever the tile is pointed at.
        if (tileAt(hover_) == i) {
            const QRect r = removeRect(i);
            const bool over = r.contains(hover_);

            p.setPen(Qt::NoPen);
            p.setBrush(over ? kDanger : palette().window().color());
            p.drawEllipse(r);

            p.setPen(QPen(over ? QColor(Qt::white) : text, 1.6, Qt::SolidLine, Qt::RoundCap));
            const QPointF c = QRectF(r).center();
            p.drawLine(c + QPointF(-3.5, -3.5), c + QPointF(3.5, 3.5));
            p.drawLine(c + QPointF(3.5, -3.5), c + QPointF(-3.5, 3.5));
        }
    }

    if (!status_.isEmpty()) {
        const int x = tileRect(static_cast<int>(items_.size())).left();

        p.setFont(small);
        p.setPen(muted);
        p.drawText(QRect(x, top_, width() - x - left_, kTile), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap, status_);
    }
}

void AttachmentTray::mouseMoveEvent(QMouseEvent* e) {
    hover_ = e->position().toPoint();
    const int i = tileAt(hover_);
    setCursor(i >= 0 && removeRect(i).contains(hover_) ? Qt::PointingHandCursor : Qt::ArrowCursor);
    update();
}

void AttachmentTray::mousePressEvent(QMouseEvent* e) {
    const QPoint pos = e->position().toPoint();
    const int i = tileAt(pos);
    if (e->button() == Qt::LeftButton && i >= 0 && removeRect(i).contains(pos)) {
        emit removeRequested(items_[i].key);
        e->accept();
        return;
    }

    QWidget::mousePressEvent(e);
}

void AttachmentTray::leaveEvent(QEvent* e) {
    hover_ = QPoint(-1, -1);
    update();
    QWidget::leaveEvent(e);
}

bool AttachmentTray::event(QEvent* e) {
    if (e->type() == QEvent::ToolTip) {
        auto* help = static_cast<QHelpEvent*>(e);
        const int i = tileAt(help->pos());
        if (i >= 0 && removeRect(i).contains(help->pos())) {
            QToolTip::showText(help->globalPos(), tr("tooltip.removeAttachment"), this);
        } else if (i >= 0) {
            const Item& item = items_[i];
            QToolTip::showText(help->globalPos(), synapsys::ui::plainToolTip(item.error.isEmpty() ? item.name
                                                                                    : item.name + QLatin1Char('\n') + item.error), this);
        } else {
            QToolTip::hideText();
        }
        return true;
    }

    return QWidget::event(e);
}
