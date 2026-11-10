/**
 * @file MyCalendarController.cpp
 * @brief Implementation of MyCalendarController.h.
 * @author SashexSRB
 */

#include "MyCalendarController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/NotificationController.h"
#include "src/controllers/UiController.h"
#include "src/model/Lists.h"
#include "src/session/ClientSession.h"
#include "src/ui/Menu.h"
#include "src/ui/components/elements/Calendar/PersonalEventPanel.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/Sidebar/PersonalList.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/pages/Overlay.h"
#include "src/utils/DateTimeFormat.h"
#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QLocale>
#include <QPushButton>
#include <QTimeZone>
#include <QTimer>

#include <algorithm>

using synapsys::network::PersonalCalendar;

namespace synapsys::controller {

namespace ev = synapsys::model::events;

namespace {

    /** @brief Whose the bar's "New event" button is while My calendar is open. */
    constexpr const char* kOwner = "myCalendar";

    /** @brief How far ahead reminders are set; the rest are set as the time comes nearer. */
    constexpr qint64 kReminderWindowMs = 48LL * 3600 * 1000;

    /** @brief How far back a reminder missed while the app was closed is still told of. */
    constexpr qint64 kMissedWindowMs = 7LL * 24 * 3600 * 1000;

    /** @brief Most missed reminders told of at a start: the latest. */
    constexpr int kMostMissed = 5;

    /** @brief How far ahead what comes next is looked for. */
    constexpr qint64 kUpcomingWindowMs = 400LL * 24 * 3600 * 1000;

    QTimeZone zoneOf(const PersonalCalendar::Event& e) {
        const QTimeZone zone = ev::isZone(e.zone) ? QTimeZone(e.zone.toUtf8()) : QTimeZone();
        return zone.isValid() ? zone : QTimeZone::systemTimeZone();
    }

    QString deviceZone() {
        const QString zone = QString::fromUtf8(QTimeZone::systemTimeZoneId());
        return ev::isZone(zone) ? zone : QStringLiteral("UTC");
    }

    QString calendarText(const char* key) { return QCoreApplication::translate("CalendarController", key); }

    /** @return "17 – 23 October 2026", "28 September – 4 October 2026", "28 December 2026 – 3 January 2027". */
    QString rangeText(const QDate& first, const QDate& last) {
        const QLocale locale;
        if (first == last) return locale.toString(first, QStringLiteral("d MMMM yyyy"));
        if (first.year() != last.year())
            return locale.toString(first, QStringLiteral("d MMMM yyyy")) + QStringLiteral(" – ") + locale.toString(last, QStringLiteral("d MMMM yyyy"));
        if (first.month() != last.month())
            return locale.toString(first, QStringLiteral("d MMMM")) + QStringLiteral(" – ") + locale.toString(last, QStringLiteral("d MMMM yyyy"));
        return QString::number(first.day()) + QStringLiteral(" – ") + locale.toString(last, QStringLiteral("d MMMM yyyy"));
    }

    QString occurrenceKey(const QString& eventId, qint64 start) { return eventId + QLatin1Char('|') + QString::number(start); }
}

MyCalendarController::MyCalendarController(session::ClientSession* session, MessageController* messageController,
                                           UiController* uiController, NotificationController* notifications, Ui::ChatPage* ui,
                                           QObject* parent)
    : QObject(parent), session_(session), messageController_(messageController), uiController_(uiController),
      notifications_(notifications), ui_(ui) {
    panel_ = new PersonalEventPanel;
    uiController_->chatPage()->addSidePanel(panel_);

    reschedule_ = new QTimer(this);
    reschedule_->setInterval(30 * 60 * 1000);
}

QString MyCalendarController::text(const char* key) const {
    return QCoreApplication::translate("MyCalendarController", key);
}

bool MyCalendarController::isOpen() const {
    return session_->myCalendarOpen();
}

void MyCalendarController::connectSignals() {
    auto& calendar = PersonalCalendar::instance();
    ChatPage* page = uiController_->chatPage();
    ChannelBar* bar = page->channelBar();
    CalendarView* view = page->myCalendarView();

    // Its events changed, or it was opened or locked with the notes.
    connect(&calendar, &PersonalCalendar::changed, this, [this] {
        if (openId_.isEmpty() || !PersonalCalendar::instance().event(openId_)) {
            openId_.clear();
            openOccurrence_ = 0;
        }
        refreshView();
        refreshPanel();
        refreshUpcoming();
        scheduleReminders();
    });
    connect(session_, &session::ClientSession::myCalendarOpenChanged, this, &MyCalendarController::placeChanged);

    // In the Personal tab: My calendar, and the next few under it.
    PersonalList* list = page->personalList();
    connect(list, &PersonalList::myCalendarActivated, this, [this] { open(); });
    connect(list, &PersonalList::upcomingActivated, this, &MyCalendarController::open);
    connect(notifications_, &NotificationController::openMyCalendarRequested, this, [this] { open(); });

    // The bar: the views, stepping through them, and "New event".
    connect(bar, &ChannelBar::tabClicked, this, [this](int index) {
        if (!isOpen()) return;
        mode_ = static_cast<CalendarView::Mode>(std::clamp(index, 0, 2));
        uiController_->chatPage()->myCalendarView()->setMode(mode_);
        refreshBar();
        refreshView();
    });
    auto step = [this](int direction) {
        if (!isOpen()) return;
        if (direction == 0) anchor_ = QDate::currentDate();
        else if (mode_ == CalendarView::Mode::Month) anchor_ = QDate(anchor_.year(), anchor_.month(), 1).addMonths(direction);
        else if (mode_ == CalendarView::Mode::Week) anchor_ = anchor_.addDays(7 * direction);
        else anchor_ = anchor_.addDays(direction * (CalendarView::span(mode_, anchor_).first.daysTo(CalendarView::span(mode_, anchor_).second) + 1));
        refreshBar();
        refreshView();
    };
    connect(bar, &ChannelBar::navigatePrevious, this, [step] { step(-1); });
    connect(bar, &ChannelBar::navigateNext, this, [step] { step(1); });
    connect(bar, &ChannelBar::navigateToday, this, [step] { step(0); });
    connect(bar->actionButton(), &QPushButton::clicked, this, [this, bar] {
        if (!isOpen() || bar->actionButton()->property("owner").toString() != QLatin1String(kOwner)) return;
        // Today, if it is shown; the first day of what is shown otherwise.
        const auto [first, last] = CalendarView::span(mode_, anchor_);
        const QDate today = QDate::currentDate();
        newEvent(today >= first && today <= last ? today : (mode_ == CalendarView::Mode::Month ? QDate(anchor_.year(), anchor_.month(), 1) : first));
    });

    // The view.
    connect(view, &CalendarView::occurrenceActivated, this, &MyCalendarController::select);
    connect(view, &CalendarView::occurrenceContextRequested, this, &MyCalendarController::showEventMenu);
    connect(view, &CalendarView::dayContextRequested, this, &MyCalendarController::showDayMenu);
    connect(view, &CalendarView::dayActivated, this, [this](const QDate& day) { if (isOpen()) newEvent(day); });
    connect(view, &CalendarView::dayMoreRequested, this, [this, bar](const QDate& day) {
        if (!isOpen()) return;
        // That day's week, where all of it shows.
        mode_ = CalendarView::Mode::Week;
        anchor_ = day;
        bar->setTabs({ calendarText("tab.calendarMonth"), calendarText("tab.calendarWeek"), calendarText("tab.calendarAgenda") }, int(mode_));
        uiController_->chatPage()->myCalendarView()->setMode(mode_);
        refreshBar();
        refreshView();
    });

    // The panel.
    connect(panel_, &PersonalEventPanel::closeRequested, this, [this] { select(QString(), 0); });
    connect(panel_, &PersonalEventPanel::editRequested, this, &MyCalendarController::editOpen);
    connect(panel_, &PersonalEventPanel::deleteRequested, this, &MyCalendarController::deleteOpen);
    connect(panel_, &PersonalEventPanel::nextActivated, this, &MyCalendarController::open);

    // Every so often: the reminders ahead set, the rows' days kept true.
    connect(reschedule_, &QTimer::timeout, this, [this] {
        scheduleReminders();
        refreshUpcoming();
        refreshPanel();
    });
    reschedule_->start();

    refreshUpcoming();
    scheduleReminders();
}

void MyCalendarController::open(const QString& eventId, qint64 occurrence) {
    if (!PersonalCalendar::instance().isOpen()) return;
    ChatPage* page = uiController_->chatPage();

    // Neither a channel, a conversation nor a notebook is the open one: their lists show none chosen.
    {
        const QSignalBlocker hold(ui_->channelTree->selectionModel());
        ui_->channelTree->selectionModel()->clearCurrentIndex();
    }
    ui_->channelTree->clearSelection();
    ui_->channelTree->viewport()->update();
    {
        const QSignalBlocker hold(ui_->dmConversationsView->selectionModel());
        ui_->dmConversationsView->selectionModel()->clearCurrentIndex();
    }
    ui_->dmConversationsView->clearSelection();

    session_->setCurrentChannelId(0);
    session_->setCurrentDmPeerId(QString());
    messageController_->setCurrentChannelId(QString());
    session_->setMyCalendarOpen(true);
    page->showMyCalendar();

    // At the occurrence asked for, open beside it.
    if (!eventId.isEmpty() && PersonalCalendar::instance().event(eventId)) {
        anchor_ = QDateTime::fromMSecsSinceEpoch(occurrence).date();
        openId_ = eventId;
        openOccurrence_ = occurrence;
    }
    placeChanged(true);
}

void MyCalendarController::placeChanged(bool open) {
    ChatPage* page = uiController_->chatPage();
    ChannelBar* bar = page->channelBar();
    QPushButton* action = bar->actionButton();

    if (!open) {
        if (action->property("owner").toString() == QLatin1String(kOwner)) {
            action->hide();
            action->setProperty("owner", QVariant());
        }
        if (page->sidePanel() == panel_) page->setSidePanel(nullptr);
        page->personalList()->setCalendarChosen(false);
        return;
    }

    if (!anchor_.isValid()) anchor_ = QDate::currentDate();
    page->personalList()->setCurrent(QString());
    page->personalList()->setCalendarChosen(true);
    page->setSidePanel(panel_);

    // The bar as a calendar's, once whatever else reacts to the place changing has.
    const auto setUp = [this] {
        if (!isOpen()) return;
        ChannelBar* bar = uiController_->chatPage()->channelBar();
        bar->setMyCalendar(text("label.myCalendar"));
        bar->setTabs({ calendarText("tab.calendarMonth"), calendarText("tab.calendarWeek"), calendarText("tab.calendarAgenda") }, int(mode_));
        QPushButton* action = bar->actionButton();
        action->setProperty("owner", QString::fromLatin1(kOwner));
        action->setText(calendarText("button.calendarNewEvent"));
        action->setEnabled(true);
        action->show();
        uiController_->chatPage()->myCalendarView()->setMode(mode_);
        refreshBar();
    };
    setUp();
    QMetaObject::invokeMethod(this, setUp, Qt::QueuedConnection);

    refreshView();
    refreshPanel();
}

QPair<qint64, qint64> MyCalendarController::spanMs() const {
    // A day more each side: a day-long event made where the day starts sooner or later still shows on its day.
    const auto [first, last] = CalendarView::span(mode_, anchor_);
    const qint64 from = QDateTime(first.addDays(-1), QTime(0, 0)).toMSecsSinceEpoch();
    const qint64 to = QDateTime(last.addDays(2), QTime(0, 0)).toMSecsSinceEpoch();
    return { std::max<qint64>(0, from), to };
}

QString MyCalendarController::spanText() const {
    const auto [first, last] = CalendarView::span(mode_, anchor_);
    if (mode_ == CalendarView::Mode::Month) {
        const QLocale locale;
        return locale.standaloneMonthName(anchor_.month()) + QLatin1Char(' ') + QString::number(anchor_.year());
    }
    return rangeText(first, last);
}

void MyCalendarController::refreshBar() {
    if (!isOpen()) return;
    uiController_->chatPage()->channelBar()->setNavigator(spanText());
}

CalendarView::Occurrence MyCalendarController::occurrenceOf(const PersonalCalendar::Event& e, qint64 start) const {
    CalendarView::Occurrence o;
    o.eventId = e.id;
    o.start = start;
    o.end = start + std::max<qint64>(0, e.endMs - e.startMs);
    o.allDay = e.allDay;
    o.title = e.title;
    o.colour = QColor(model::lists::colourOf(e.colour));

    // A day-long one on its days where it was made; anything else on the days it covers here.
    const QTimeZone zone = e.allDay ? zoneOf(e) : QTimeZone::systemTimeZone();
    o.firstDay = QDateTime::fromMSecsSinceEpoch(o.start, zone).date();
    o.lastDay = o.end > o.start ? QDateTime::fromMSecsSinceEpoch(o.end - 1, zone).date() : o.firstDay;
    return o;
}

void MyCalendarController::refreshView() {
    if (!isOpen()) return;
    const auto [from, to] = spanMs();
    QVector<CalendarView::Occurrence> items;
    for (const PersonalCalendar::Event& e : PersonalCalendar::instance().events())
        for (qint64 start : ev::occurrences(e.info(), from, to))
            items.append(occurrenceOf(e, start));

    CalendarView* view = uiController_->chatPage()->myCalendarView();
    view->setOccurrences(items, anchor_);
    view->setSelected(openId_, openOccurrence_);
    view->showMessage(QString());
}

QString MyCalendarController::whenText(const PersonalCalendar::Event& e, qint64 occurrence) const {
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

QString MyCalendarController::bylineOf(const PersonalCalendar::Event& e) const {
    // Where, and how often.
    QStringList byline;
    if (!e.place.isEmpty()) byline << e.place;
    switch (e.repeat) {
        case ev::Repeat::Daily:    byline << calendarText("label.calendarRepeatsDaily"); break;
        case ev::Repeat::Weekly:   byline << calendarText("label.calendarRepeatsWeekly"); break;
        case ev::Repeat::Biweekly: byline << calendarText("label.calendarRepeatsBiweekly"); break;
        case ev::Repeat::Monthly:  byline << calendarText("label.calendarRepeatsMonthly"); break;
        case ev::Repeat::Yearly:   byline << calendarText("label.calendarRepeatsYearly"); break;
        case ev::Repeat::None:     byline << text("label.doesNotRepeat"); break;
    }
    return byline.join(QStringLiteral(" · "));
}

QString MyCalendarController::reminderLine(const PersonalCalendar::Event& e, qint64 occurrence) const {
    if (e.reminder < 0) return QString();
    const char* key = e.reminder == 0 ? "label.reminderAtStart" : e.reminder == 15 ? "label.reminder15"
                    : e.reminder == 60 ? "label.reminder60" : "label.reminderDay";
    const QDateTime at = QDateTime::fromMSecsSinceEpoch(occurrence - qint64(e.reminder) * 60 * 1000);
    QString when = DateTimeFormat::instance().formatTime(at.time());
    if (at.date() != QDateTime::fromMSecsSinceEpoch(occurrence).date()) when = shortDay(at.date()) + QLatin1Char(' ') + when;
    return QCoreApplication::translate("EventDialog", key) + QStringLiteral(" · ") + when;
}

QString MyCalendarController::shortDay(const QDate& day) {
    const QDate today = QDate::currentDate();
    if (day == today) return QCoreApplication::translate("MyCalendarController", "label.today");
    if (day == today.addDays(1)) return QCoreApplication::translate("MyCalendarController", "label.tomorrow");
    const QLocale locale;
    if (day > today && day < today.addDays(7)) return locale.dayName(day.dayOfWeek(), QLocale::ShortFormat);
    return locale.toString(day, QStringLiteral("d MMM"));
}

QVector<QPair<QString, qint64>> MyCalendarController::upcoming(int most) const {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QVector<QPair<qint64, QString>> found;
    for (const PersonalCalendar::Event& e : PersonalCalendar::instance().events())
        for (qint64 start : ev::occurrences(e.info(), now, now + kUpcomingWindowMs, most))
            found.append({ start, e.id });
    std::sort(found.begin(), found.end());

    QVector<QPair<QString, qint64>> out;
    for (qsizetype i = 0; i < std::min<qsizetype>(most, found.size()); ++i) out.append({ found.at(i).second, found.at(i).first });
    return out;
}

void MyCalendarController::refreshUpcoming() {
    QVector<PersonalList::Upcoming> rows;
    QVector<PersonalEventPanel::Next> next;
    for (const auto& [id, start] : upcoming(5)) {
        const PersonalCalendar::Event* e = PersonalCalendar::instance().event(id);
        if (!e) continue;
        const QDate day = e->allDay ? QDateTime::fromMSecsSinceEpoch(start, zoneOf(*e)).date() : QDateTime::fromMSecsSinceEpoch(start).date();
        const QString title = e->allDay ? e->title
                                        : DateTimeFormat::instance().formatTime(QDateTime::fromMSecsSinceEpoch(start).time())
                                              + QLatin1Char(' ') + e->title;
        const QColor colour(model::lists::colourOf(e->colour));
        const bool today = day == QDate::currentDate();
        if (rows.size() < 3) rows.append({ id, start, shortDay(day), title, colour, today });
        next.append({ id, start, shortDay(day), title, colour, today });
    }
    uiController_->chatPage()->personalList()->setUpcoming(rows);
    panel_->setNext(next);
}

void MyCalendarController::refreshPanel() {
    PersonalEventPanel::Data d;
    const PersonalCalendar::Event* e = openId_.isEmpty() ? nullptr : PersonalCalendar::instance().event(openId_);
    if (e) {
        d.shown = true;
        d.when = whenText(*e, openOccurrence_).toUpper();
        d.title = e->title;
        d.byline = bylineOf(*e);
        d.description = e->description;
        d.reminder = reminderLine(*e, openOccurrence_);
    }
    panel_->setData(d);
    refreshUpcoming();
}

void MyCalendarController::select(const QString& eventId, qint64 occurrence) {
    openId_ = eventId;
    openOccurrence_ = occurrence;
    if (isOpen()) uiController_->chatPage()->myCalendarView()->setSelected(openId_, openOccurrence_);
    refreshPanel();
}

void MyCalendarController::newEvent(const QDate& day, const QTime& time) {
    if (dialog_ || !PersonalCalendar::instance().isOpen()) return;

    // The hour that was pointed at; else the next whole hour today, or seven in the evening on another day; an hour long.
    EventDialog::Values start;
    const QDateTime now = QDateTime::currentDateTime();
    if (time.isValid())
        start.start = QDateTime(day, time);
    else if (day == now.date() && now.time().hour() < 23)
        start.start = QDateTime(day, QTime(now.time().hour() + 1, 0));
    else
        start.start = QDateTime(day, QTime(19, 0));
    start.end = start.start.addSecs(3600);
    start.reminder = 60;

    EventDialog::Choices choices;
    choices.personal = true;
    auto* dialog = new EventDialog(choices, start, false);
    dialog_ = dialog;
    connect(dialog, &QDialog::accepted, this, [this, dialog] { save(QString(), dialog->values()); });
    ui::Overlay::open(dialog, uiController_->chatPage());
}

void MyCalendarController::editOpen() {
    const PersonalCalendar::Event* e = PersonalCalendar::instance().event(openId_);
    if (!e || dialog_) return;

    EventDialog::Values v;
    v.title = e->title;
    v.description = e->description;
    v.place = e->place;
    v.allDay = e->allDay;
    if (e->allDay) {
        const QTimeZone zone = zoneOf(*e);
        v.start = QDateTime(QDateTime::fromMSecsSinceEpoch(e->startMs, zone).date(), QTime(0, 0));
        v.end = QDateTime(QDateTime::fromMSecsSinceEpoch(e->endMs, zone).date(), QTime(0, 0));
    } else {
        v.start = QDateTime::fromMSecsSinceEpoch(e->startMs);
        v.end = QDateTime::fromMSecsSinceEpoch(e->endMs);
    }
    v.repeat = e->repeat;
    if (e->untilMs > 0) v.until = QDateTime::fromMSecsSinceEpoch(e->untilMs, zoneOf(*e)).date();
    v.colour = e->colour;
    v.reminder = e->reminder;

    EventDialog::Choices choices;
    choices.personal = true;
    auto* dialog = new EventDialog(choices, v, true);
    dialog_ = dialog;
    const QString id = e->id;
    connect(dialog, &QDialog::accepted, this, [this, dialog, id] { save(id, dialog->values()); });
    ui::Overlay::open(dialog, uiController_->chatPage());
}

void MyCalendarController::save(const QString& id, const EventDialog::Values& v) {
    auto& calendar = PersonalCalendar::instance();
    PersonalCalendar::Event e;
    if (!id.isEmpty()) {
        const PersonalCalendar::Event* was = calendar.event(id);
        if (!was) return;
        e = *was;
    }

    // As written, in this device's time; a day-long one by its days, where it is made.
    e.title = v.title;
    e.description = v.description;
    e.place = v.place;
    e.allDay = v.allDay;
    e.zone = deviceZone();
    const QTimeZone zone(e.zone.toUtf8());
    if (v.allDay) {
        e.startMs = QDateTime(v.start.date(), QTime(0, 0), zone).toMSecsSinceEpoch();
        e.endMs = QDateTime(v.end.date(), QTime(0, 0), zone).toMSecsSinceEpoch();
    } else {
        e.startMs = v.start.toMSecsSinceEpoch();
        e.endMs = v.end.toMSecsSinceEpoch();
    }
    e.repeat = v.repeat;
    e.untilMs = v.repeat != ev::Repeat::None && v.until.isValid()
                    ? QDateTime(v.until, QTime(23, 59, 59, 999), zone).toMSecsSinceEpoch() : 0;
    e.colour = v.colour;
    e.reminder = v.reminder;

    QString added;
    const PersonalCalendar::Result result = id.isEmpty() ? calendar.add(e, &added) : calendar.update(e);
    if (result == PersonalCalendar::Result::Full) {
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Warning, text("messageBox.calendarRefused.title"),
                                 text("messageBox.calendarFull.body").arg(PersonalCalendar::kMaxEvents));
        return;
    }
    if (result != PersonalCalendar::Result::Ok) return;

    // The one just written, open beside the calendar, on its first day.
    const QString shown = id.isEmpty() ? added : id;
    if (const PersonalCalendar::Event* kept = calendar.event(shown)) {
        anchor_ = QDateTime::fromMSecsSinceEpoch(kept->startMs).date();
        select(shown, kept->startMs);
        refreshBar();
        refreshView();
    }
}

void MyCalendarController::deleteOpen() {
    const PersonalCalendar::Event* e = PersonalCalendar::instance().event(openId_);
    if (!e) return;
    const QString id = e->id;
    synapsys::ui::askToConfirm(uiController_->chatPage(), text("messageBox.deleteEvent.title"),
                               text("messageBox.deleteEvent.body").arg(e->title), [this, id] {
        if (PersonalCalendar::instance().remove(id) == PersonalCalendar::Result::Ok && openId_ == id) select(QString(), 0);
    });
}

void MyCalendarController::showEventMenu(const QString& eventId, qint64 occurrence, const QPoint& at) {
    if (!isOpen() || !PersonalCalendar::instance().event(eventId)) return;

    // What is pointed at is what the panel shows, and what the menu is for.
    select(eventId, occurrence);
    synapsys::ui::Menu menu(uiController_->chatPage());
    menu.addAction(synapsys::ui::menuIcon(u"edit"), calendarText("action.calendarEdit"), this, &MyCalendarController::editOpen);
    menu.addSeparator();
    synapsys::ui::Menu::markDanger(menu.addAction(calendarText("action.calendarDelete"), this, &MyCalendarController::deleteOpen), u"del");
    menu.exec(at);
}

void MyCalendarController::showDayMenu(const QDate& day, const QTime& time, const QPoint& at) {
    if (!isOpen() || !day.isValid()) return;
    synapsys::ui::Menu menu(uiController_->chatPage());
    menu.addAction(synapsys::ui::menuIcon(u"plus"), calendarText("action.calendarNewEvent"), this, [this, day, time] { newEvent(day, time); });
    menu.exec(at);
}

void MyCalendarController::scheduleReminders() {
    for (QTimer* t : std::as_const(timers_)) t->deleteLater();
    timers_.clear();
    auto& calendar = PersonalCalendar::instance();
    if (!calendar.isOpen()) return;

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 since = calendar.remindedUntil();

    // Missed while the app was closed: told once, the latest few, within a week.
    if (since > 0 && since < now) {
        QVector<QPair<qint64, QPair<QString, qint64>>> missed;
        const qint64 from = std::max(since, now - kMissedWindowMs);
        for (const PersonalCalendar::Event& e : calendar.events()) {
            if (e.reminder < 0) continue;
            const qint64 lead = qint64(e.reminder) * 60 * 1000;
            for (qint64 start : ev::occurrences(e.info(), from + lead, now + lead + 1)) {
                const qint64 at = start - lead;
                if (at > from && at <= now) missed.append({ at, { e.id, start } });
            }
        }
        std::sort(missed.begin(), missed.end());
        for (qsizetype i = std::max<qsizetype>(0, missed.size() - kMostMissed); i < missed.size(); ++i)
            remind(missed.at(i).second.first, missed.at(i).second.second);
    }
    calendar.setRemindedUntil(now);

    // Those ahead, a timer each.
    for (const PersonalCalendar::Event& e : calendar.events()) {
        if (e.reminder < 0) continue;
        const qint64 lead = qint64(e.reminder) * 60 * 1000;
        for (qint64 start : ev::occurrences(e.info(), now + lead, now + lead + kReminderWindowMs + 1)) {
            const qint64 at = start - lead;
            if (at <= now) continue;
            auto* timer = new QTimer(this);
            timer->setSingleShot(true);
            timer->setInterval(static_cast<int>(std::min<qint64>(at - now, kReminderWindowMs)));
            const QString id = e.id;
            connect(timer, &QTimer::timeout, this, [this, id, start, at] {
                timers_.remove(occurrenceKey(id, start));
                remind(id, start);
                PersonalCalendar::instance().setRemindedUntil(at);
            });
            timers_.insert(occurrenceKey(id, start), timer);
            timer->start();
        }
    }
}

void MyCalendarController::remind(const QString& eventId, qint64 occurrence) {
    const PersonalCalendar::Event* e = PersonalCalendar::instance().event(eventId);
    if (!e) return;
    notifications_->onMyEventStarting(e->title, whenText(*e, occurrence));
}

}
