/** @file CalendarWeek.h @brief The week's header and hours inside CalendarView; included by CalendarView.cpp alone. */

#pragma once

#include "CalendarParts.h"

/** @brief Over the week's hours: each day's name, and what lasts all of it. */
class CalendarWeekHeader : public CalendarHits {
public:
    explicit CalendarWeekHeader(CalendarView* view) : CalendarHits(view) {
        setObjectName(QStringLiteral("calendarWeekHeader"));
    }

    /** @brief How far in from the right its columns end, to line up with the hours under a scroll bar. */
    void setRightInset(int px) {
        if (px == inset_) return;
        inset_ = px;
        update();
    }

    void refresh() {
        // As tall as the most all-day events on one day need.
        const QDate first = CalendarView::weekStart(view_->anchor_);
        int rows = 0;
        for (int d = 0; d < 7; ++d) {
            int n = 0;
            for (const CalendarView::Occurrence& o : std::as_const(view_->items_))
                if (o.allDay && onDay(o, first.addDays(d))) ++n;
            rows = std::max(rows, n);
        }

        setFixedHeight(kHeader + 4 + std::min(rows, 3) * (kPill + 2) + (rows > 0 ? 4 : 0));
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        hits_.clear();

        const QDate first = CalendarView::weekStart(view_->anchor_);
        const int colW = (width() - kHourColumn - inset_) / 7;
        const QDate today = QDate::currentDate();
        const QLocale locale;
        const QFont pill = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());

        for (int d = 0; d < 7; ++d) {
            const QDate day = first.addDays(d);
            const int x = kHourColumn + d * colW;
            p.setFont(synapsys::theme::textFont(synapsys::theme::Text::Label, font()));
            p.setPen(day == today ? token("accent") : token("text-muted"));
            p.drawText(QRect(x, 0, colW, kHeader), Qt::AlignCenter,
                       locale.dayName(day.dayOfWeek(), QLocale::ShortFormat) + QLatin1Char(' ') + QString::number(day.day()));

            int y = kHeader + 4;
            int shown = 0;
            for (const CalendarView::Occurrence& o : std::as_const(view_->items_)) {
                if (!o.allDay || !onDay(o, day) || shown >= 3) continue;

                const QRect r(x + 2, y, colW - 4, kPill);
                paintPill(p, r, o, o.eventId == view_->selectedId_ && o.start == view_->selectedAt_, pill);
                hits_.append({ r, o.eventId, o.start });
                y += kPill + 2;
                ++shown;
            }
        }

        p.fillRect(QRect(0, height() - 1, width() - inset_, 1), token("border"));
    }

    void contextMenuEvent(QContextMenuEvent* event) override {
        if (menuOnHit(event)) return;

        // The empty part of a day's column.
        const int colW = (width() - kHourColumn - inset_) / 7;
        const int x = event->pos().x() - kHourColumn;
        if (x >= 0 && colW > 0 && x < 7 * colW)
            emit view_->dayContextRequested(CalendarView::weekStart(view_->anchor_).addDays(std::min(6, x / colW)), QTime(), event->globalPos());
    }

private:
    int inset_ = 0;
};

/** @brief The week's hours: a column a day, each event where its hours are, side by side where they meet. */
class CalendarWeek : public CalendarHits {
public:
    explicit CalendarWeek(CalendarView* view) : CalendarHits(view) {
        setObjectName(QStringLiteral("calendarWeek"));
        setMinimumHeight(24 * kHour + 8);

        // The line at the time now moves with it.
        auto* minute = new QTimer(this);
        minute->setInterval(60 * 1000);
        connect(minute, &QTimer::timeout, this, qOverload<>(&QWidget::update));
        minute->start();
    }

    void refresh() { update(); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        hits_.clear();

        const QDate first = CalendarView::weekStart(view_->anchor_);
        const int colW = (width() - kHourColumn) / 7;
        const QDate today = QDate::currentDate();
        const QLocale locale;
        const QFont meta = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());

        // The hours, a line each, and today a shade lighter.
        p.setFont(meta);
        for (int d = 0; d < 7; ++d)
            if (first.addDays(d) == today) {
                QColor shade = token("hover-surface");
                shade.setAlpha(110);
                p.fillRect(QRect(kHourColumn + d * colW, 0, colW, height()), shade);
            }

        for (int h = 0; h < 24; ++h) {
            const int y = 4 + h * kHour;
            p.setPen(token("text-muted"));
            if (h > 0) p.drawText(QRect(0, y - 8, kHourColumn - 8, 16), Qt::AlignRight | Qt::AlignVCenter,
                                  DateTimeFormat::instance().formatTime(QTime(h, 0)));
            p.fillRect(QRect(kHourColumn, y, colW * 7, 1), token("border-subtle"));
        }

        for (int d = 0; d <= 7; ++d) p.fillRect(QRect(kHourColumn + d * colW, 4, 1, 24 * kHour), token("border-subtle"));

        for (int d = 0; d < 7; ++d) {
            const QDate day = first.addDays(d);
            const qint64 dayStart = QDateTime(day, QTime(0, 0)).toMSecsSinceEpoch();
            const qint64 dayEnd = QDateTime(day.addDays(1), QTime(0, 0)).toMSecsSinceEpoch();

            // That day's timed events, in lanes where they meet.
            QVector<const CalendarView::Occurrence*> on;
            for (const CalendarView::Occurrence& o : std::as_const(view_->items_))
                if (!o.allDay && o.start < dayEnd && std::max(o.end, o.start + 1) > dayStart) on.append(&o);
            std::sort(on.begin(), on.end(), [](auto* a, auto* b) { return a->start < b->start; });

            QVector<qint64> laneEnds;
            QVector<int> laneOf;
            for (const CalendarView::Occurrence* o : on) {
                int lane = 0;
                while (lane < laneEnds.size() && laneEnds[lane] > o->start) ++lane;
                if (lane == laneEnds.size()) laneEnds.append(0);
                laneEnds[lane] = std::max(o->end, o->start + 30 * 60 * 1000);
                laneOf.append(lane);
            }

            const int lanes = std::max<int>(1, int(laneEnds.size()));

            for (int i = 0; i < on.size(); ++i) {
                const CalendarView::Occurrence& o = *on[i];
                const qint64 from = std::max(o.start, dayStart);
                const qint64 to = std::min(std::max(o.end, o.start + 30 * 60 * 1000), dayEnd);
                const int y1 = 4 + int((from - dayStart) * kHour / 3600000);
                const int y2 = std::max(y1 + 18, 4 + int((to - dayStart) * kHour / 3600000));
                const int laneW = (colW - 4) / lanes;
                const QRect r(kHourColumn + d * colW + 2 + laneOf[i] * laneW, y1 + 1, laneW - 2, y2 - y1 - 2);
                const bool selected = o.eventId == view_->selectedId_ && o.start == view_->selectedAt_;

                QPainterPath shape;
                shape.addRoundedRect(QRectF(r), 4, 4);
                QColor fill = o.colour;
                fill.setAlpha(selected ? 150 : 90);
                p.fillPath(shape, fill);
                p.save();
                p.setClipPath(shape);
                p.fillRect(QRect(r.left(), r.top(), 3, r.height()), o.colour);
                p.restore();

                if (selected) {
                    p.setPen(QPen(token("accent"), 2));
                    p.setBrush(Qt::NoBrush);
                    p.drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 4, 4);
                }

                p.setFont(meta);
                p.setPen(token("text-bright"));
                const QFontMetrics fm(meta);
                QRect words = r.adjusted(7, 2, -4, -2);
                words.setLeft(words.left() + paintBadge(p, words, o, words.top(), fm.height()));
                p.setFont(meta);
                p.setPen(token("text-bright"));
                p.drawText(words, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
                           fm.elidedText(pillText(o), Qt::ElideRight, words.width() * std::max(1, words.height() / fm.height())));
                hits_.append({ r, o.eventId, o.start });
            }
        }

        // Now, across today.
        const QDateTime now = QDateTime::currentDateTime();
        const int todayColumn = int(first.daysTo(now.date()));
        if (todayColumn >= 0 && todayColumn < 7) {
            const int y = 4 + (now.time().hour() * 60 + now.time().minute()) * kHour / 60;
            p.fillRect(QRect(kHourColumn + todayColumn * colW, y, colW, 2), token("accent"));
        }
    }

    void contextMenuEvent(QContextMenuEvent* event) override {
        if (menuOnHit(event)) return;

        // The empty part of a day's column, at the hour under the pointer.
        const int colW = (width() - kHourColumn) / 7;
        const int x = event->pos().x() - kHourColumn;
        if (x < 0 || colW <= 0 || x >= 7 * colW) return;

        const int hour = std::clamp((event->pos().y() - 4) / kHour, 0, 23);
        emit view_->dayContextRequested(CalendarView::weekStart(view_->anchor_).addDays(std::min(6, x / colW)), QTime(hour, 0), event->globalPos());
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        const int colW = (width() - kHourColumn) / 7;
        const int x = event->position().toPoint().x() - kHourColumn;
        if (x < 0 || colW <= 0) return;

        emit view_->dayActivated(CalendarView::weekStart(view_->anchor_).addDays(std::min(6, x / colW)));
    }
};
