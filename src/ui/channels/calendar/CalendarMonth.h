/** @file CalendarMonth.h @brief The month grid inside CalendarView; included by CalendarView.cpp alone. */

#pragma once

#include "CalendarParts.h"

/** @brief The month as the board has it: a row of weekdays, then a row a week, each day with its pills. */
class CalendarMonth : public QWidget {
public:
    explicit CalendarMonth(CalendarView* view) : QWidget(view), view_(view) {
        setObjectName(QStringLiteral("calendarMonth"));
        setMouseTracking(true);
    }

    void refresh() {
        hits_.clear();
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        hits_.clear();

        const auto [first, last] = CalendarView::span(CalendarView::Mode::Month, view_->anchor_);
        const int weeks = int(first.daysTo(last) + 1) / 7;
        const QRect area = rect();
        const int cellW = (area.width() - 6 * kGap) / 7;
        const int cellH = (area.height() - kHeader - weeks * kGap) / std::max(1, weeks);
        const QDate today = QDate::currentDate();
        const int month = view_->anchor_.month();
        const QLocale locale;

        // The weekdays, as the locale names them, shortened and in capitals.
        const QFont head = synapsys::theme::textFont(synapsys::theme::Text::Label, font());
        p.setFont(head);
        p.setPen(token("text-muted"));
        for (int d = 0; d < 7; ++d) {
            const QString name = locale.dayName(first.addDays(d).dayOfWeek(), QLocale::ShortFormat).toUpper();
            p.drawText(QRect(d * (cellW + kGap) + 6, 0, cellW - 6, kHeader), Qt::AlignLeft | Qt::AlignVCenter, name);
        }

        const QFont label = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
        const QFont pill = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
        for (int w = 0; w < weeks; ++w) {
            for (int d = 0; d < 7; ++d) {
                const QDate day = first.addDays(w * 7 + d);
                const QRect cell(d * (cellW + kGap), kHeader + w * (cellH + kGap), cellW, cellH);
                const bool inside = day.month() == month;
                const bool isToday = day == today;

                // The day: raised inside the month, outlined in the accent today.
                if (inside) {
                    p.setPen(isToday ? QPen(token("accent"), 1) : Qt::NoPen);
                    p.setBrush(token("bg-elevated"));
                    p.drawRoundedRect(QRectF(cell).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
                } else if (isToday) {
                    p.setPen(QPen(token("accent"), 1));
                    p.setBrush(Qt::NoBrush);
                    p.drawRoundedRect(QRectF(cell).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
                }

                // Its number; the first of a month with the month's name.
                QFont f = label;
                if (isToday) f.setWeight(QFont::Bold);
                p.setFont(f);
                p.setPen(!inside ? token("text-faint") : isToday ? token("text-bright") : token("text-muted"));
                const QString number = day.day() == 1 ? locale.toString(day, QStringLiteral("d MMM")) : QString::number(day.day());
                p.drawText(QRect(cell.left() + 6, cell.top() + 4, cell.width() - 12, kDayLabel - 4), Qt::AlignLeft | Qt::AlignVCenter,
                           number);

                // Its events, as many as fit, and how many more.
                QVector<const CalendarView::Occurrence*> on;
                for (const CalendarView::Occurrence& o : std::as_const(view_->items_))
                    if (onDay(o, day)) on.append(&o);

                int y = cell.top() + kDayLabel + 2;
                const int bottom = cell.bottom() - 4;
                for (int i = 0; i < on.size(); ++i) {
                    const bool lastRoom = y + 2 * kPill + kGap > bottom;
                    if (lastRoom && i < on.size() - 1) {
                        const QRect more(cell.left() + 6, y, cell.width() - 12, kPill);
                        p.setFont(pill);
                        p.setPen(token("text-muted"));
                        p.drawText(more, Qt::AlignLeft | Qt::AlignVCenter, text("label.calendarMore").arg(on.size() - i));
                        hits_.append({ more, QString(), 0, day });
                        break;
                    }
                    if (y + kPill > bottom) break;

                    const QRect r(cell.left() + 4, y, cell.width() - 8, kPill);
                    const CalendarView::Occurrence& o = *on[i];
                    paintPill(p, r, o, o.eventId == view_->selectedId_ && o.start == view_->selectedAt_, pill);
                    hits_.append({ r, o.eventId, o.start, day });
                    y += kPill + kGap;
                }

                hits_.append({ cell, QString(), -1, day });
            }
        }
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        const Hit* hit = at(event->position().toPoint());
        setCursor(hit && hit->occurrence >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) return;

        const Hit* hit = at(event->position().toPoint());
        if (!hit || hit->occurrence < 0) return;
        if (hit->eventId.isEmpty()) emit view_->dayMoreRequested(hit->day);
        else emit view_->occurrenceActivated(hit->eventId, hit->occurrence);
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        const Hit* hit = at(event->position().toPoint());
        if (hit && hit->occurrence < 0) emit view_->dayActivated(hit->day);
    }

    void contextMenuEvent(QContextMenuEvent* event) override {
        const Hit* hit = at(event->pos());
        if (!hit) return;

        // A pill, or the day under the pointer; a day's "+ more" is neither.
        if (hit->occurrence >= 0 && !hit->eventId.isEmpty()) emit view_->occurrenceContextRequested(hit->eventId, hit->occurrence, event->globalPos());
        else if (hit->occurrence < 0 && hit->day.isValid()) emit view_->dayContextRequested(hit->day, QTime(), event->globalPos());
    }

private:
    /** @brief Something clicked: a pill, a day's "+ more" (no id, 0), or a day itself (no id, -1). */
    struct Hit {
        QRect rect;
        QString eventId;
        qint64 occurrence = 0;
        QDate day;
    };

    const Hit* at(const QPoint& pos) const {
        for (const Hit& h : hits_)
            if (h.rect.contains(pos)) return &h;
        return nullptr;
    }

    CalendarView* view_;
    QVector<Hit> hits_;
};
