#include "WallpaperSurface.h"

#include "ThemeColors.h"
#include "Wallpaper.h"

#include <QAbstractScrollArea>
#include <QEvent>
#include <QLineEdit>
#include <QApplication>
#include <QPainter>
#include <QTimer>

#include <utility>
#include <QWidget>

namespace synapsys::theme {

namespace {
    // Where a widget's own stylesheet is kept while an override sits on it.
    constexpr auto kOriginalSheet = "synapsysOwnStyleSheet";

    QString rgba(const QColor& c, int alpha) {
        return QStringLiteral("rgba(%1, %2, %3, %4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(alpha);
    }
}

WallpaperSurface::WallpaperSurface(QWidget* page, QObject* parent)
    : QObject(parent), page_(page), pending_(new QTimer(this))
{
    pending_->setSingleShot(true);
    pending_->setInterval(30);
    connect(pending_, &QTimer::timeout, this, &WallpaperSurface::restyle);
    page_->installEventFilter(this);

    // Widgets made after the overrides, as a channel's view opened later, are fitted as they are first polished.
    qApp->installEventFilter(this);

    // A new theme, or a wallpaper set, removed or seen through more or less:
    // the overrides are redone. A new blur only draws the page again.
    connect(&Wallpaper::instance(), &Wallpaper::changed, this, [this] {
        const auto& wallpaper = Wallpaper::instance();
        const int shown = wallpaper.enabled() ? wallpaper.opacity() : -1;
        if (shown != styledFor_) pending_->start();
        else if (page_) page_->update();
    });
    connect(&ThemeColors::instance(), &ThemeColors::changed, pending_, [this] {
        styledFor_ = kNotStyled;
        pending_->start();
    });
    pending_->start();
}

WallpaperSurface::~WallpaperSurface() {
    if (qApp) qApp->removeEventFilter(this);
}

bool WallpaperSurface::eventFilter(QObject* watched, QEvent* event) {
    if (!page_) return false;

    if (event->type() == QEvent::Polish && styledFor_ >= 0) {
        // Fitted on the next pass of the event loop, once its own sheet and properties have settled.
        auto* widget = qobject_cast<QWidget*>(watched);
        if (widget && widget != page_ && page_->isAncestorOf(widget)) {
            newcomers_.append(widget);
            if (newcomers_.size() == 1) QTimer::singleShot(0, this, &WallpaperSurface::fitNewcomers);
        }
        return false;
    }

    if (watched == page_ && event->type() == QEvent::Paint && Wallpaper::instance().enabled()) {
        QPainter p(page_);
        const QPixmap cover = Wallpaper::instance().coverFor(page_->size(), page_->devicePixelRatioF());
        if (!cover.isNull()) p.drawPixmap(0, 0, cover);
    }

    return QObject::eventFilter(watched, event);
}

void WallpaperSurface::fitNewcomers() {
    const QList<QPointer<QWidget>> fresh = std::exchange(newcomers_, {});
    if (styledFor_ < 0 || !page_) return;

    const QColor pageColour = ThemeColors::instance().color(QStringLiteral("bg-base"));
    const int alpha = qRound(255 * Wallpaper::instance().opacity() / 100.0);
    for (const QPointer<QWidget>& w : fresh) {
        if (w && !w->property(kOriginalSheet).isValid()) applyOverride(w, pageColour, alpha);
    }
}

void WallpaperSurface::restyle() {
    if (!page_) return;
    clearOverrides();
    if (Wallpaper::instance().enabled()) applyOverrides();
    styledFor_ = Wallpaper::instance().enabled() ? Wallpaper::instance().opacity() : -1;
    page_->update();
}

void WallpaperSurface::clearOverrides() {
    for (const QPointer<QWidget>& w : std::as_const(touched_)) {
        if (!w) continue;
        w->setStyleSheet(w->property(kOriginalSheet).toString());
        w->setProperty(kOriginalSheet, QVariant());
    }

    touched_.clear();
}

void WallpaperSurface::applyOverrides() {
    const QColor pageColour = ThemeColors::instance().color(QStringLiteral("bg-base"));
    const int alpha = qRound(255 * Wallpaper::instance().opacity() / 100.0);

    QList<QWidget*> widgets = page_->findChildren<QWidget*>();
    widgets.prepend(page_);
    for (QWidget* w : widgets) applyOverride(w, pageColour, alpha);
}

void WallpaperSurface::applyOverride(QWidget* w, const QColor& pageColour, int alpha) {
    // Popups are windows of their own, and they and what is in them stay
    // opaque; Qt's internal parts (viewports, scroll bar holders) follow
    // the widget they belong to.
    if (w != page_ && (w->isWindow() || w->window() != page_->window())) return;

    const QString name = w->objectName();
    if (name.isEmpty() || name.startsWith(QLatin1String("qt_"))) return;

    // Nothing of its own behind it, as a sheet's "transparent" leaves it: nothing to see through.
    // (Such a brush still says black when asked its colour.)
    w->ensurePolished();
    const QBrush brush = w->palette().brush(w->backgroundRole());
    if (brush.style() == Qt::NoBrush) return;
    const QColor bg = brush.color();
    const bool panel = qobject_cast<QAbstractScrollArea*>(w) || qobject_cast<QLineEdit*>(w) || w->property(WallpaperSurface::kPanelProperty).toBool();

    QString value;
    if (panel && bg.alpha() == 255) value = rgba(bg, alpha);
    else if (w == page_ || (bg.alpha() == 255 && bg.rgb() == pageColour.rgb())) value = QStringLiteral("transparent");
    else return;

    // Every state, so hovering or focusing a panel does not bring the solid colour back.
    const QString sel = QLatin1Char('#') + name;
    const QString rule = QStringLiteral("%1, %1:hover, %1:focus { background-color: %2; }").arg(sel, value);
    const QString own = w->styleSheet();
    w->setProperty(kOriginalSheet, own);

    // A sheet of bare declarations, as Designer writes them, cannot have a
    // rule after it; it becomes a rule of its own for the widget first.
    const QString base = own.trimmed().isEmpty() || own.contains(QLatin1Char('{'))
                       ? own : sel + QStringLiteral(" { ") + own + QStringLiteral(" }");
    w->setStyleSheet(base + QLatin1Char('\n') + rule);
    touched_.append(w);
}

}
