#include "CalendarMonth.h"
#include "CalendarWeek.h"
#include "CalendarAgenda.h"
#include "src/ui/chat/ChannelBar.h"
#include "src/ui/base/widgets/ElidedLabel.h"

#include "src/theme/WallpaperSurface.h"
#include "src/model/Lists.h"

#include <QLabel>
#include <QFrame>
#include <QHBoxLayout>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QVBoxLayout>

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
