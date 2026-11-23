#include "EmojiRail.h"
#include "src/ui/base/PlainText.h"
#include "src/theme/ThemeColors.h"

#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSvgRenderer>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>

namespace {
    constexpr int kEntry = 36; ///< One entry's edge.
    constexpr int kGap = 4;    ///< Between entries.
    constexpr int kIcon = 24;  ///< An icon's edge.

    QColor themed(const char* role) {
        return synapsys::theme::ThemeColors::instance().color(QLatin1String(role));
    }
}

EmojiRail::EmojiRail(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("emojiRail"));
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
}

void EmojiRail::setEntries(QVector<Entry> entries) {
    entries_ = std::move(entries);
    current_ = hover_ = -1;
    offset_ = 0;
    update();
}

void EmojiRail::setCurrent(int index) {
    if (index == current_) return;
    current_ = index;

    if (index >= 0 && index < entries_.size()) {
        // Into sight, when they do not all fit.
        const QRect r = entryRect(index).translated(0, offset_);
        if (r.top() - offset_ < 0) offset_ = r.top();
        else if (r.bottom() - offset_ > height()) offset_ = r.bottom() - height() + kGap;
        offset_ = std::clamp(offset_, 0, maxOffset());
    }
    update();
}

QSize EmojiRail::sizeHint() const {
    return QSize(kEntry + 8, kEntry);
}

QRect EmojiRail::entryRect(int index) const {
    return QRect((width() - kEntry) / 2, index * (kEntry + kGap) - offset_, kEntry, kEntry);
}

int EmojiRail::maxOffset() const {
    const int content = static_cast<int>(entries_.size()) * (kEntry + kGap) - kGap;
    return std::max(0, content - height());
}

int EmojiRail::entryAt(const QPoint& pos) const {
    for (int i = 0; i < entries_.size(); ++i)
        if (entryRect(i).contains(pos)) return i;
    return -1;
}

void EmojiRail::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    for (int i = 0; i < entries_.size(); ++i) {
        const QRect r = entryRect(i);
        if (r.bottom() < 0 || r.top() > height()) continue;

        if (i == current_ || i == hover_) {
            QPainterPath path;
            path.addRoundedRect(QRectF(r), 8, 8);
            painter.fillPath(path, themed(i == current_ ? "hover-surface" : "bg-elevated"));
        }

        const bool lit = i == current_ || i == hover_;
        const QRect icon(r.center().x() - kIcon / 2 + 1, r.center().y() - kIcon / 2 + 1, kIcon, kIcon);
        if (!entries_.at(i).svg.isEmpty()) {
            // Muted, but for the one being looked at, or pointed at.
            painter.drawPixmap(icon, tinted(entries_.at(i).svg, kIcon, themed(lit ? "text-bright" : "text-muted")));
        } else {
            // A picture keeps its colours, and is dimmed instead.
            painter.setOpacity(lit ? 1.0 : 0.55);
            painter.drawPixmap(icon, entries_.at(i).icon);
            painter.setOpacity(1.0);
        }
    }
}

QPixmap EmojiRail::tinted(const QString& svg, int edge, const QColor& colour) const {
    const qreal ratio = devicePixelRatioF();
    const QString key = svg + QLatin1Char('|') + colour.name(QColor::HexArgb) + QLatin1Char('|') + QString::number(ratio);
    if (const auto it = tinted_.constFind(key); it != tinted_.constEnd()) return *it;

    QPixmap pm(QSize(edge, edge) * ratio);
    pm.setDevicePixelRatio(ratio);
    pm.fill(Qt::transparent);

    QSvgRenderer renderer(svg);
    if (renderer.isValid()) {
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        renderer.render(&p, QRectF(0, 0, edge, edge));
        // The files ship their own grey; painted over so the icon follows the theme.
        p.setCompositionMode(QPainter::CompositionMode_SourceIn);
        p.fillRect(QRectF(0, 0, edge, edge), colour);
    }

    tinted_.insert(key, pm);
    return pm;
}

void EmojiRail::mouseMoveEvent(QMouseEvent* event) {
    const int at = entryAt(event->position().toPoint());
    if (at == hover_) return;

    hover_ = at;
    setCursor(at >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    update();
}

void EmojiRail::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    const int at = entryAt(event->position().toPoint());
    if (at >= 0) emit chosen(at);
}

void EmojiRail::leaveEvent(QEvent* event) {
    QWidget::leaveEvent(event);
    hover_ = -1;
    update();
}

void EmojiRail::wheelEvent(QWheelEvent* event) {
    const int max = maxOffset();
    if (max == 0) { event->ignore(); return; }

    offset_ = std::clamp(offset_ - event->angleDelta().y() / 3, 0, max);
    hover_ = entryAt(event->position().toPoint());
    update();
}

bool EmojiRail::event(QEvent* event) {
    if (event->type() == QEvent::ToolTip) {
        auto* help = static_cast<QHelpEvent*>(event);
        const int at = entryAt(help->pos());
        // A server's name and its emoji's are anyone's text: never read as markup.
        if (at >= 0) QToolTip::showText(help->globalPos(), synapsys::ui::plainToolTip(entries_.at(at).tip), this, entryRect(at));
        else QToolTip::hideText();
        return true;
    }
    return QWidget::event(event);
}
