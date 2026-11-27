#include "CalendarView.h"
#include "src/ui/chat/ChannelBar.h"
#include "src/theme/Typography.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/Style.h"
#include "src/ui/base/widgets/ElidedLabel.h"

#include "src/theme/WallpaperSurface.h"
#include "src/prefs/DateTimeFormat.h"
#include "src/model/Lists.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QContextMenuEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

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

    /**
     * @brief Draws the square of the server an event was saved from, if it was, at the start of @p words.
     * @return How far its words move right for it.
     */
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

// --- The month ---------------------------------------------------------------------

/**
 * @class CalendarMonth
 * @brief The month as the board has it: a row of weekdays, then a row a week, each day with its pills.
 */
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

// --- The week ----------------------------------------------------------------------

/**
 * @class CalendarWeekHeader
 * @brief Over the week's hours: each day's name, and what lasts all of it.
 */
class CalendarWeekHeader : public QWidget {
public:
    explicit CalendarWeekHeader(CalendarView* view) : QWidget(view), view_(view) {
        setObjectName(QStringLiteral("calendarWeekHeader"));
        setMouseTracking(true);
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

    void mouseMoveEvent(QMouseEvent* event) override {
        const bool over = std::any_of(hits_.cbegin(), hits_.cend(), [&](const Hit& h) { return h.rect.contains(event->position().toPoint()); });
        setCursor(over ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) return;

        for (const Hit& h : std::as_const(hits_))
            if (h.rect.contains(event->position().toPoint())) {
                emit view_->occurrenceActivated(h.eventId, h.occurrence);
                return;
            }
    }

    void contextMenuEvent(QContextMenuEvent* event) override {
        for (const Hit& h : std::as_const(hits_))
            if (h.rect.contains(event->pos())) {
                emit view_->occurrenceContextRequested(h.eventId, h.occurrence, event->globalPos());
                return;
            }

        // The empty part of a day's column.
        const int colW = (width() - kHourColumn - inset_) / 7;
        const int x = event->pos().x() - kHourColumn;
        if (x >= 0 && colW > 0 && x < 7 * colW)
            emit view_->dayContextRequested(CalendarView::weekStart(view_->anchor_).addDays(std::min(6, x / colW)), QTime(), event->globalPos());
    }

private:
    struct Hit {
        QRect rect;
        QString eventId;
        qint64 occurrence = 0;
    };

    CalendarView* view_;
    QVector<Hit> hits_;
    int inset_ = 0;
};

/**
 * @class CalendarWeek
 * @brief The week's hours: a column a day, each event where its hours are, side by side where they meet.
 */
class CalendarWeek : public QWidget {
public:
    explicit CalendarWeek(CalendarView* view) : QWidget(view), view_(view) {
        setObjectName(QStringLiteral("calendarWeek"));
        setMouseTracking(true);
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
        const QFont small = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());

        // The hours, a line each, and today a shade lighter.
        p.setFont(small);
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

                p.setFont(small);
                p.setPen(token("text-bright"));
                const QFontMetrics fm(small);
                QRect words = r.adjusted(7, 2, -4, -2);
                words.setLeft(words.left() + paintBadge(p, words, o, words.top(), fm.height()));
                p.setFont(small);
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

    void mouseMoveEvent(QMouseEvent* event) override {
        const bool over = std::any_of(hits_.cbegin(), hits_.cend(), [&](const Hit& h) { return h.rect.contains(event->position().toPoint()); });
        setCursor(over ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) return;

        for (const Hit& h : std::as_const(hits_))
            if (h.rect.contains(event->position().toPoint())) {
                emit view_->occurrenceActivated(h.eventId, h.occurrence);
                return;
            }
    }

    void contextMenuEvent(QContextMenuEvent* event) override {
        for (const Hit& h : std::as_const(hits_))
            if (h.rect.contains(event->pos())) {
                emit view_->occurrenceContextRequested(h.eventId, h.occurrence, event->globalPos());
                return;
            }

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

private:
    struct Hit {
        QRect rect;
        QString eventId;
        qint64 occurrence = 0;
    };

    CalendarView* view_;
    QVector<Hit> hits_;
};

// --- What is coming ----------------------------------------------------------------

/**
 * @class CalendarAgenda
 * @brief The days coming, each named, with what happens on it as a row: when, what, and how many are going.
 */
class CalendarAgenda : public QWidget {
public:
    explicit CalendarAgenda(CalendarView* view) : QWidget(view), view_(view) {
        setObjectName(QStringLiteral("calendarAgenda"));
        setMouseTracking(true);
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

    void mouseMoveEvent(QMouseEvent* event) override {
        const bool over = std::any_of(hits_.cbegin(), hits_.cend(), [&](const Hit& h) { return h.rect.contains(event->position().toPoint()); });
        setCursor(over ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) return;

        for (const Hit& h : std::as_const(joins_))
            if (h.rect.contains(event->position().toPoint())) {
                emit view_->joinRequested(h.eventId, h.occurrence);
                return;
            }

        for (const Hit& h : std::as_const(hits_))
            if (h.rect.contains(event->position().toPoint())) {
                emit view_->occurrenceActivated(h.eventId, h.occurrence);
                return;
            }
    }

    void contextMenuEvent(QContextMenuEvent* event) override {
        for (const Hit& h : std::as_const(hits_))
            if (h.rect.contains(event->pos())) {
                emit view_->occurrenceContextRequested(h.eventId, h.occurrence, event->globalPos());
                return;
            }
    }

private:
    static constexpr int kDayHead = 30;
    static constexpr int kRow = 48;
    static constexpr int kRowGap = 6;
    static constexpr int kJoinH = 32;

    struct Hit {
        QRect rect;
        QString eventId;
        qint64 occurrence = 0;
    };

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

    CalendarView* view_;
    QVector<Hit> hits_;
    QVector<Hit> joins_;
};

// --- The view ----------------------------------------------------------------------

CalendarView::CalendarView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("calendarView"));
    setAttribute(Qt::WA_StyledBackground, true);
    // A panel: with a wallpaper, it lets it through at the chosen opacity.
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(10, 10, 10, 10);
    outer->setSpacing(8);

    // What is about to start, with a way in: over every view, while it is near.
    soon_ = new QFrame(this);
    soon_->setObjectName(QStringLiteral("calendarSoon"));
    auto* soonRow = new QHBoxLayout(soon_);
    soonRow->setContentsMargins(14, 6, 6, 6);
    soonRow->setSpacing(10);
    auto* bell = new QLabel(soon_);
    bell->setObjectName(QStringLiteral("calendarSoonIcon"));
    bell->setFixedSize(18, 18);
    bell->setPixmap(synapsys::ui::iconPixmap(u"bell", 18, token("success-text"), devicePixelRatioF()));
    soonRow->addWidget(bell);
    auto* soonTitle = new ElidedLabel(soon_);
    soonTitle->setObjectName(QStringLiteral("calendarSoonTitle"));
    soonTitle_ = soonTitle;
    soonRow->addWidget(soonTitle_);
    soonWhen_ = new QLabel(soon_);
    soonWhen_->setObjectName(QStringLiteral("calendarSoonWhen"));
    soonWhen_->setTextFormat(Qt::PlainText);
    soonRow->addWidget(soonWhen_, 1);
    soonJoin_ = new QPushButton(soon_);
    soonJoin_->setObjectName(QStringLiteral("calendarSoonJoin"));
    soonJoin_->setProperty("class", "success");
    soonJoin_->setCursor(Qt::PointingHandCursor);
    soonRow->addWidget(soonJoin_);
    connect(soonJoin_, &QPushButton::clicked, this, [this] { emit joinRequested(soonShown_.eventId, soonShown_.occurrence); });
    soon_->hide();
    outer->addWidget(soon_);

    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("calendarPages"));
    outer->addWidget(pages_);

    month_ = new CalendarMonth(this);
    pages_->addWidget(month_);

    // The week: its days' names fixed over its hours, which scroll.
    weekPage_ = new QWidget(this);
    weekPage_->setObjectName(QStringLiteral("calendarPage"));
    auto* weekColumn = new QVBoxLayout(weekPage_);
    weekColumn->setContentsMargins(0, 0, 0, 0);
    weekColumn->setSpacing(0);

    weekHeader_ = new CalendarWeekHeader(this);
    weekColumn->addWidget(weekHeader_);

    weekScroll_ = new QScrollArea(weekPage_);
    weekScroll_->setObjectName(QStringLiteral("calendarScroll"));
    weekScroll_->setWidgetResizable(true);
    weekScroll_->setFrameShape(QFrame::NoFrame);
    weekScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    weekScroll_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);

    week_ = new CalendarWeek(this);
    weekScroll_->setWidget(week_);
    weekColumn->addWidget(weekScroll_, 1);
    pages_->addWidget(weekPage_);

    agendaScroll_ = new QScrollArea(this);
    agendaScroll_->setObjectName(QStringLiteral("calendarScroll"));
    agendaScroll_->setWidgetResizable(true);
    agendaScroll_->setFrameShape(QFrame::NoFrame);
    agendaScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    agenda_ = new CalendarAgenda(this);
    agendaScroll_->setWidget(agenda_);
    pages_->addWidget(agendaScroll_);

    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("calendarMessage"));
    message_->setAlignment(Qt::AlignCenter);
    message_->setWordWrap(true);
    message_->setTextFormat(Qt::PlainText);
    pages_->addWidget(message_);

    anchor_ = QDate::currentDate();
    setMode(Mode::Month);
}

QDate CalendarView::weekStart(const QDate& day) {
    const int first = static_cast<int>(QLocale().firstDayOfWeek());
    const int back = (day.dayOfWeek() - first + 7) % 7;
    return day.addDays(-back);
}

QDate CalendarView::stepped(Mode mode, const QDate& anchor, int direction) {
    if (direction == 0) return QDate::currentDate();
    if (mode == Mode::Month) return QDate(anchor.year(), anchor.month(), 1).addMonths(direction);
    if (mode == Mode::Week) return anchor.addDays(7 * direction);
    return anchor.addDays(direction * (span(mode, anchor).first.daysTo(span(mode, anchor).second) + 1));
}

QPair<QDate, QDate> CalendarView::span(Mode mode, const QDate& anchor) {
    switch (mode) {
        case Mode::Week: {
            const QDate first = weekStart(anchor);
            return { first, first.addDays(6) };
        }
        case Mode::Agenda:
            return { anchor, anchor.addDays(kAgendaDays - 1) };
        case Mode::Month:
            break;
    }

    // Whole weeks from the one the month starts in to the one it ends in.
    const QDate firstOfMonth(anchor.year(), anchor.month(), 1);
    const QDate first = weekStart(firstOfMonth);
    const QDate lastOfMonth = firstOfMonth.addDays(firstOfMonth.daysInMonth() - 1);
    const QDate last = weekStart(lastOfMonth).addDays(6);
    return { first, last };
}

void CalendarView::setOccurrences(const QVector<Occurrence>& items, const QDate& anchor) {
    items_ = items;
    std::sort(items_.begin(), items_.end(), [](const Occurrence& a, const Occurrence& b) {
        return a.allDay != b.allDay ? a.allDay : a.start < b.start;
    });

    anchor_ = anchor;
    setMode(mode_);

    month_->refresh();
    weekHeader_->refresh();
    week_->refresh();
    agenda_->refresh();
}

void CalendarView::setMode(Mode mode) {
    mode_ = mode;
    switch (mode) {
        case Mode::Month: pages_->setCurrentWidget(month_); break;
        case Mode::Week:
            pages_->setCurrentWidget(weekPage_);
            weekHeader_->setRightInset(weekScroll_->verticalScrollBar()->sizeHint().width());

            // A week opens at the working day's start, not at midnight; once, so a reader's scrolling stays.
            if (weekStart(anchor_) != weekScrolled_) {
                QTimer::singleShot(0, this, [this] {
                    QScrollBar* bar = weekScroll_->verticalScrollBar();
                    if (mode_ != Mode::Week || bar->maximum() == 0) return;

                    bar->setValue(8 * kHour);
                    weekScrolled_ = weekStart(anchor_);
                });
            }
            break;
        case Mode::Agenda:
            if (agenda_->empty()) {
                message_->setText(text("label.calendarNothingComing"));
                pages_->setCurrentWidget(message_);
            } else {
                pages_->setCurrentWidget(agendaScroll_);
            }
            break;
    }
}

void CalendarView::setSelected(const QString& eventId, qint64 occurrence) {
    selectedId_ = eventId;
    selectedAt_ = occurrence;
    month_->update();
    weekHeader_->update();
    week_->update();
    agenda_->update();
}

void CalendarView::showMessage(const QString& words) {
    if (words.isEmpty()) {
        setMode(mode_);
        return;
    }

    message_->setText(words);
    pages_->setCurrentWidget(message_);
}

void CalendarView::setSoon(const Soon& soon) {
    soonShown_ = soon;
    soon_->setVisible(!soon.eventId.isEmpty());
    if (soon.eventId.isEmpty()) return;

    static_cast<ElidedLabel*>(soonTitle_)->setFullText(soon.title);
    soonWhen_->setText(soon.when);
    soonJoin_->setText(text(soon.streaming ? "button.calendarWatch" : "button.calendarJoinVoice"));
    soonJoin_->setEnabled(soon.mayJoin);
    soonJoin_->setToolTip(soon.mayJoin ? QString() : text("tooltip.calendarCantJoin"));
}

void CalendarView::showModesIn(ChannelBar* bar, Mode mode) {
    const auto word = [](const char* key) { return QCoreApplication::translate("CalendarController", key); };
    bar->setTabs({ word("tab.calendarMonth"), word("tab.calendarWeek"), word("tab.calendarAgenda") }, int(mode),
                 { QStringLiteral("calendar"), QStringLiteral("week"), QStringLiteral("list") });
}

QPair<qint64, qint64> CalendarView::spanMs(Mode mode, const QDate& anchor) {
    // A day more each side: a day-long event made where the day starts sooner or later still shows on its day.
    const auto [first, last] = span(mode, anchor);
    const qint64 from = QDateTime(first.addDays(-1), QTime(0, 0)).toMSecsSinceEpoch();
    const qint64 to = QDateTime(last.addDays(2), QTime(0, 0)).toMSecsSinceEpoch();
    return { std::max<qint64>(0, from), to };
}

QString CalendarView::spanText(Mode mode, const QDate& anchor) {
    const QLocale locale;
    if (mode == Mode::Month) return locale.standaloneMonthName(anchor.month()) + QLatin1Char(' ') + QString::number(anchor.year());

    // "17 – 23 October 2026", "28 September – 4 October 2026", "28 December 2026 – 3 January 2027".
    const auto [first, last] = span(mode, anchor);
    const QString full = QStringLiteral("d MMMM yyyy");
    if (first == last) return locale.toString(first, full);
    if (first.year() != last.year()) return locale.toString(first, full) + QStringLiteral(" – ") + locale.toString(last, full);
    if (first.month() != last.month())
        return locale.toString(first, QStringLiteral("d MMMM")) + QStringLiteral(" – ") + locale.toString(last, full);
    return QString::number(first.day()) + QStringLiteral(" – ") + locale.toString(last, full);
}

QDate CalendarView::firstNewDay(Mode mode, const QDate& anchor) {
    const auto [first, last] = span(mode, anchor);
    const QDate today = QDate::currentDate();
    return today >= first && today <= last ? today : (mode == Mode::Month ? QDate(anchor.year(), anchor.month(), 1) : first);
}

QString CalendarView::whenText(const synapsys::model::events::EventInfo& e, qint64 occurrence) {
    const QLocale locale;
    const QString dayFormat = QStringLiteral("dddd d MMMM");
    const qint64 end = occurrence + std::max<qint64>(0, e.endMs - e.startMs);

    // A day-long one by its days where it was made.
    if (e.allDay) {
        const QTimeZone zone = zoneOf(e);
        const QDate first = QDateTime::fromMSecsSinceEpoch(occurrence, zone).date();
        const QDate last = end > occurrence ? QDateTime::fromMSecsSinceEpoch(end - 1, zone).date() : first;
        const QString allDay = QCoreApplication::translate("CalendarView", "label.calendarAllDay");
        if (first == last) return locale.toString(first, dayFormat) + QStringLiteral(" · ") + allDay;
        return locale.toString(first, dayFormat) + QStringLiteral(" – ") + locale.toString(last, dayFormat);
    }

    // Anything else in this device's time.
    const QDateTime from = QDateTime::fromMSecsSinceEpoch(occurrence);
    const QDateTime to = QDateTime::fromMSecsSinceEpoch(end);
    const QString fromTime = DateTimeFormat::instance().formatTime(from.time());
    const QString toTime = DateTimeFormat::instance().formatTime(to.time());
    if (from.date() == to.date() || (to.time() == QTime(0, 0) && from.date().addDays(1) == to.date()))
        return locale.toString(from.date(), dayFormat) + QStringLiteral(" · ") + fromTime + QStringLiteral("–") + toTime;
    return locale.toString(from.date(), dayFormat) + QLatin1Char(' ') + fromTime + QStringLiteral(" – ")
         + locale.toString(to.date(), dayFormat) + QLatin1Char(' ') + toTime;
}

QTimeZone CalendarView::zoneOf(const synapsys::model::events::EventInfo& e) {
    // Only a name in a zone's shape reaches the time zone database.
    if (!synapsys::model::events::isZone(e.zone)) return QTimeZone::systemTimeZone();
    const QTimeZone zone(e.zone.toUtf8());
    return zone.isValid() ? zone : QTimeZone::systemTimeZone();
}

QString CalendarView::deviceZone() {
    const QString zone = QString::fromUtf8(QTimeZone::systemTimeZoneId());
    return synapsys::model::events::isZone(zone) ? zone : QStringLiteral("UTC");
}

QString CalendarView::occurrenceKey(const QString& eventId, qint64 start) {
    return eventId + QLatin1Char('|') + QString::number(start);
}

QString CalendarView::reminderText(int minutes) {
    const char* context = "CalendarController";
    switch (minutes) {
        case 0:    return QCoreApplication::translate("MyCalendarController", "label.reminderAtStart");
        case 15:   return QCoreApplication::translate(context, "label.calendarReminder15");
        case 60:   return QCoreApplication::translate(context, "label.calendarReminder60");
        case 1440: return QCoreApplication::translate(context, "label.calendarReminder1440");
        default:   return QCoreApplication::translate(context, "label.calendarNoReminder");
    }
}

CalendarView::Occurrence CalendarView::occurrence(const synapsys::model::events::EventInfo& e, const QString& id,
                                                  const QString& title, qint64 start) {
    Occurrence o;
    o.eventId = id;
    o.start = start;
    o.end = start + std::max<qint64>(0, e.endMs - e.startMs);
    o.allDay = e.allDay;
    o.title = title;
    o.colour = QColor(synapsys::model::lists::colourOf(e.colour));

    // A day-long one on its days where it was made; anything else on the days it covers here.
    const QTimeZone zone = e.allDay ? zoneOf(e) : QTimeZone::systemTimeZone();
    o.firstDay = QDateTime::fromMSecsSinceEpoch(o.start, zone).date();
    o.lastDay = o.end > o.start ? QDateTime::fromMSecsSinceEpoch(o.end - 1, zone).date() : o.firstDay;
    return o;
}
