#include "PermissionParts.h"

#include "src/ui/base/PlainText.h"

#include <cmath>
#include <QFrame>
#include <QLabel>
#include <QPainter>
#include <QPixmapCache>
#include <QSvgRenderer>

namespace synapsys::ui::permissions {

void paintsItself(QWidget* w) { w->setProperty("paintsItself", true); }

void paintGlyph(QPainter* p, const QRectF& where, const char* path, const QColor& stroke, qreal width) {
    const qreal dpr = p->device() ? p->device()->devicePixelRatioF() : 1.0;
    const QSize pixels = (where.size() * dpr).toSize();
    if (pixels.isEmpty()) return;

    const QString key = QStringLiteral("permissionGlyph|%1|%2|%3|%4x%5")
        .arg(QString::number(reinterpret_cast<quintptr>(path)), QString::number(stroke.rgba()), QString::number(width),
             QString::number(pixels.width()), QString::number(pixels.height()));
    QPixmap pixmap;
    if (!QPixmapCache::find(key, &pixmap)) {
        const QByteArray svg = QByteArrayLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"")
            + stroke.name().toLatin1() + QByteArrayLiteral("\" stroke-width=\"") + QByteArray::number(width)
            + QByteArrayLiteral("\" stroke-linecap=\"round\" stroke-linejoin=\"round\"><path d=\"") + QByteArray(path)
            + QByteArrayLiteral("\"/></svg>");
        QSvgRenderer renderer(svg);
        if (!renderer.isValid()) return;

        pixmap = QPixmap(pixels);
        pixmap.fill(Qt::transparent);
        QPainter g(&pixmap);
        g.setRenderHint(QPainter::Antialiasing, true);
        renderer.render(&g, QRectF(QPointF(0, 0), QSizeF(pixels)));
        g.end();
        QPixmapCache::insert(key, pixmap);
    }
    p->drawPixmap(where, pixmap, QRectF(pixmap.rect()));
}

QFrame* box(QWidget* parent, bool warning) {
    auto* frame = new QFrame(parent);
    frame->setObjectName(QStringLiteral("permissionBox"));
    frame->setProperty("warning", warning);
    frame->setAttribute(Qt::WA_StyledBackground, true);
    return frame;
}

QLabel* label(const QString& text, const char* name, QWidget* parent, bool wrap) {
    auto* l = synapsys::ui::plainLabel(new QLabel(text, parent));
    l->setObjectName(QLatin1String(name));
    l->setWordWrap(wrap);
    return l;
}

QRect globalRect(const QWidget* w) { return QRect(w->mapToGlobal(QPoint(0, 0)), w->size()); }

Dot::Dot(const QColor& colour, bool square, QWidget* parent) : QWidget(parent), colour_(colour), square_(square) {
    setFixedSize(10, 10);
    paintsItself(this);
}

void Dot::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(colour_);
    const qreal radius = square_ ? 2 : width() / 2.0;
    p.drawRoundedRect(QRectF(rect()), radius, radius);
}

Glyph::Glyph(const char* path, const char* role, int size, QWidget* parent) : QWidget(parent), path_(path), role_(role) {
    setFixedSize(size, size);
    paintsItself(this);
}

void Glyph::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    paintGlyph(&p, rect(), path_, token(role_));
}

RoundButton::RoundButton(const char* path, int size, bool outlined, QWidget* parent)
    : QAbstractButton(parent), path_(path), outlined_(outlined) {
    setFixedSize(size, size);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    paintsItself(this);
}

void RoundButton::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (!isEnabled()) p.setOpacity(0.4);

    const QRectF disc = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const bool lit = underMouse() || hasFocus();
    p.setPen(outlined_ ? QPen(token(lit ? "accent" : "border-hover"), 1) : Qt::NoPen);
    p.setBrush(lit ? token("hover-surface") : QColor(Qt::transparent));
    p.drawEllipse(disc);

    // A plain one is a small cross in whole-pixel lines, muted until pointed at; an outlined one carries its glyph.
    if (!outlined_) {
        const QPointF c = disc.center();
        const qreal r = std::round(width() * 0.18);
        p.setPen(QPen(token(lit ? "text-primary" : "text-muted"), 1.5, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(c + QPointF(-r, -r), c + QPointF(r, r));
        p.drawLine(c + QPointF(r, -r), c + QPointF(-r, r));
        return;
    }
    const qreal inset = width() * 0.27;
    paintGlyph(&p, disc.adjusted(inset, inset, -inset, -inset), path_, token("text-primary"), 3.0);
}

}
