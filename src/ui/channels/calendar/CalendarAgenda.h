/** @file CalendarAgenda.h @brief The agenda inside CalendarView; included by CalendarView.cpp alone. */

#pragma once

#include "CalendarParts.h"

/** @brief The days coming, each named, with what happens on it as a row: when, what, and how many are going. */
class CalendarAgenda : public CalendarHits {
public:
    explicit CalendarAgenda(CalendarView* view) : CalendarHits(view) {
        setObjectName(QStringLiteral("calendarAgenda"));
    }

    void refresh() {
        // As tall as its days and rows.
        int h = 0;
        for (const auto& [day, rows] : days()) h += kDayHead + int(rows.size()) * (kRow + kRowGap) + 8;
        setMinimumHeight(std::max(h, 40));
        update();
    }

    /** @return Whether there is nothing to list. */
    bool empty() const { return days().isEmpty(); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        hits_.clear();
        joins_.clear();

        const QLocale locale;
        const QDate today = QDate::currentDate();
        const QFont head = synapsys::theme::textFont(synapsys::theme::Text::Label, font());
        const QFont when = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
        const QFont title = synapsys::theme::textFont(synapsys::theme::Text::Heading, font());

        // The times' column as wide as the widest a time can be written, the titles all lined up after it.
        const QFontMetrics whenMetrics(when);
        const qint64 late = QDateTime(QDate::currentDate(), QTime(23, 58)).toMSecsSinceEpoch();
        const int spanW = std::max({ 110, whenMetrics.horizontalAdvance(timeText(late) + QStringLiteral("–") + timeText(late)),
                                     whenMetrics.horizontalAdvance(text("label.calendarAllDay")) });

        int y = 0;
        for (const auto& [day, rows] : days()) {
            p.setFont(head);
            p.setPen(day == today ? token("accent") : token("text-muted"));
            p.drawText(QRect(4, y, width() - 8, kDayHead), Qt::AlignLeft | Qt::AlignVCenter,
                       locale.toString(day, QStringLiteral("dddd d MMMM")).toUpper());
            y += kDayHead;

            for (const CalendarView::Occurrence* o : rows) {
                const QRect r(0, y, width(), kRow);
                const bool selected = o->eventId == view_->selectedId_ && o->start == view_->selectedAt_;

                QPainterPath shape;
                shape.addRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
                p.fillPath(shape, token("bg-elevated"));
                p.setPen(QPen(selected ? token("accent") : token("border"), selected ? 2 : 1));
                p.setBrush(Qt::NoBrush);
                p.drawPath(shape);
                p.fillRect(QRect(r.left() + 10, r.top() + 10, 4, r.height() - 20), o->colour);

                const QString span = o->allDay ? text("label.calendarAllDay")
                                               : timeText(o->start) + QStringLiteral("–") + timeText(o->end);
                p.setFont(when);
                p.setPen(token("text-muted"));
                p.drawText(QRect(r.left() + 24, r.top(), spanW, r.height()), Qt::AlignLeft | Qt::AlignVCenter, span);

                const QString going = o->going > 0 ? text("label.calendarGoingCount").arg(o->going) : QString();
                const int goingW = QFontMetrics(when).horizontalAdvance(going) + 16;
                p.drawText(QRect(r.right() - goingW, r.top(), goingW - 12, r.height()), Qt::AlignRight | Qt::AlignVCenter, going);

                // Joining, while it is near: in the colour of success, greyed for one who may not connect there.
                QRect join;
                if (o->joinOpen && !o->place.isEmpty()) {
                    const QFont label = synapsys::theme::textFont(synapsys::theme::Text::Label, font());
                    const QString words = QFontMetrics(label).elidedText(text("button.calendarJoinPlace").arg(o->place), Qt::ElideRight,
                                                                         std::max(60, r.width() * 2 / 5 - 24));
                    const int w = QFontMetrics(label).horizontalAdvance(words) + 24;
                    join = QRect(r.right() - goingW - w, r.top() + (r.height() - kJoinH) / 2, w, kJoinH);
                    QPainterPath button;
                    button.addRoundedRect(QRectF(join), 8, 8);
                    p.fillPath(button, o->mayJoin ? token("success") : token("hover-surface"));
                    p.setFont(label);
                    p.setPen(o->mayJoin ? token("selected-text") : token("text-disabled"));
                    p.drawText(join, Qt::AlignCenter, words);
                    if (o->mayJoin) joins_.append({ join, o->eventId, o->start });
                }

                // Its title, and the call it is in under it.
                const int badged = paintBadge(p, QRect(r.left() + 40 + spanW, r.top(), kBadge, r.height()), *o,
                                              r.top(), o->place.isEmpty() ? r.height() : QFontMetrics(title).height() * 2);
                const int wordsLeft = r.left() + 40 + spanW + badged;
                const int wordsRight = join.isNull() ? r.right() - goingW : join.left() - 12;
                const QRect words(wordsLeft, r.top(), std::max(0, wordsRight - wordsLeft), r.height());
                p.setFont(title);
                p.setPen(token("text-bright"));
                if (o->place.isEmpty()) {
                    p.drawText(words, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(title).elidedText(o->title, Qt::ElideRight, words.width()));
                } else {
                    const QFontMetrics tm(title), wm(when);
                    const int top = r.top() + (r.height() - tm.height() - wm.height()) / 2;
                    p.drawText(QRect(words.left(), top, words.width(), tm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                               tm.elidedText(o->title, Qt::ElideRight, words.width()));
                    const int iconY = top + tm.height() + (wm.height() - 13) / 2;
                    p.drawPixmap(words.left(), iconY, synapsys::ui::iconPixmap(o->placeStreaming ? u"channel-types/streaming" : u"channel-types/voice",
                                                                               13, token("text-muted"), devicePixelRatioF()));
                    const int placeW = std::max(0, words.width() - 19);
                    p.setFont(when);
                    p.setPen(token("text-muted"));
                    p.drawText(QRect(words.left() + 19, top + tm.height(), placeW, wm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                               wm.elidedText(o->place, Qt::ElideRight, placeW));
                }
                hits_.append({ r, o->eventId, o->start });
                y += kRow + kRowGap;
            }

            y += 8;
        }
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        const Hit* join = event->button() == Qt::LeftButton ? hitAt(joins_, event->position().toPoint()) : nullptr;
        if (join) emit view_->joinRequested(join->eventId, join->occurrence);
        else CalendarHits::mouseReleaseEvent(event);
    }

private:
    static constexpr int kDayHead = 30;
    static constexpr int kRow = 48;
    static constexpr int kRowGap = 6;
    static constexpr int kJoinH = 32;

    /** @return Each day in the agenda's span with something on it, and what, in order. */
    QVector<QPair<QDate, QVector<const CalendarView::Occurrence*>>> days() const {
        QVector<QPair<QDate, QVector<const CalendarView::Occurrence*>>> out;
        const auto [first, last] = CalendarView::span(CalendarView::Mode::Agenda, view_->anchor_);

        for (QDate day = first; day <= last; day = day.addDays(1)) {
            QVector<const CalendarView::Occurrence*> rows;
            for (const CalendarView::Occurrence& o : std::as_const(view_->items_))
                if (o.firstDay == day || (day == first && o.firstDay < first && o.lastDay >= first)) rows.append(&o);
            if (rows.isEmpty()) continue;

            std::sort(rows.begin(), rows.end(), [](auto* a, auto* b) { return a->allDay != b->allDay ? a->allDay : a->start < b->start; });
            out.append({ day, rows });
        }

        return out;
    }

    QVector<Hit> joins_;
};
