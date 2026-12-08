/** @file CalendarParts.h @brief Measures, painting and the hit areas (CalendarHits) of CalendarView's widgets; internal to CalendarView.cpp. */

#pragma once

#include "CalendarView.h"
#include "src/theme/Typography.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/Style.h"
#include "src/prefs/DateTimeFormat.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>
#include <QMouseEvent>
#include <QContextMenuEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>

#include <algorithm>

namespace {
    QString text(const char* key) { return QCoreApplication::translate("CalendarView", key); }

    using synapsys::ui::token;

    /** @brief The board's measures: the gap between days, a pill's height and the space a day's label takes. */
    constexpr int kGap = 4;
    constexpr int kHeader = 26;
    constexpr int kPill = 24;
    constexpr int kDayLabel = 22;

    /** @brief The week: the column of hours, an hour's height, and the all-day row's pills. */
    constexpr int kHourColumn = 52;
    constexpr int kHour = 48;

    /** @brief How many days the agenda lists. */
    constexpr int kAgendaDays = 31;


    /** @return "19:00", written as the settings say times are. */
    QString timeText(qint64 ms) {
        return DateTimeFormat::instance().formatTime(QDateTime::fromMSecsSinceEpoch(ms).time());
    }

    /** @return What a pill says: its time and title, or its title alone when it lasts all day. */
    QString pillText(const CalendarView::Occurrence& o) {
        return o.allDay ? o.title : timeText(o.start) + QLatin1Char(' ') + o.title;
    }

    /** @brief The side of a server's square before an event of its, saved to My calendar. */
    constexpr int kBadge = 12;

    /** @brief Draws the square of the server an event was saved from, if it was, at the start of @p words. */
    int paintBadge(QPainter& p, const QRect& words, const CalendarView::Occurrence& o, int lineTop, int lineHeight) {
        if (o.server.name.isEmpty()) return 0;
        synapsys::ui::servericon::paint(&p, QRectF(words.left(), lineTop + (lineHeight - kBadge) / 2, kBadge, kBadge), o.server, 3);
        return kBadge + 4;
    }

    /** @brief Draws one event as the board's pill: its colour down its left, its words after. */
    void paintPill(QPainter& p, const QRect& r, const CalendarView::Occurrence& o, bool selected, const QFont& font) {
        QPainterPath shape;
        shape.addRoundedRect(QRectF(r), 4, 4);
        QColor fill = selected ? token("accent") : token("hover-surface");
        if (selected) fill.setAlpha(115);
        p.fillPath(shape, fill);

        p.save();
        p.setClipPath(shape);
        p.fillRect(QRect(r.left(), r.top(), 3, r.height()), o.colour);
        p.restore();

        p.setFont(font);
        p.setPen(token("text-bright"));
        const QFontMetrics fm(font);
        QRect words = r.adjusted(9, 0, -6, 0);
        words.setLeft(words.left() + paintBadge(p, words, o, r.top(), r.height()));
        p.setFont(font);
        p.setPen(token("text-bright"));
        p.drawText(words, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(pillText(o), Qt::ElideRight, std::max(0, words.width())));
    }

    /** @return Whether @p o is on @p day. */
    bool onDay(const CalendarView::Occurrence& o, const QDate& day) {
        return o.firstDay <= day && day <= o.lastDay;
    }
}

class CalendarHits : public QWidget {
public:
    explicit CalendarHits(CalendarView* view) : QWidget(view), view_(view) { setMouseTracking(true); }

protected:
    struct Hit {
        QRect rect;
        QString eventId;
        qint64 occurrence = 0;
    };

    static const Hit* hitAt(const QVector<Hit>& hits, const QPoint& at) {
        for (const Hit& h : hits)
            if (h.rect.contains(at)) return &h;
        return nullptr;
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        setCursor(hitAt(hits_, event->position().toPoint()) ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        const Hit* h = event->button() == Qt::LeftButton ? hitAt(hits_, event->position().toPoint()) : nullptr;
        if (h) emit view_->occurrenceActivated(h->eventId, h->occurrence);
    }

    void contextMenuEvent(QContextMenuEvent* event) override { menuOnHit(event); }

    bool menuOnHit(QContextMenuEvent* event) {
        const Hit* h = hitAt(hits_, event->pos());
        if (h) emit view_->occurrenceContextRequested(h->eventId, h->occurrence, event->globalPos());
        return h;
    }

    CalendarView* view_;
    QVector<Hit> hits_;
};
