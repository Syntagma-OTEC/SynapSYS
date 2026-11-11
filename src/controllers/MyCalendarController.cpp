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
#include "src/ui/Avatars.h"
#include "src/ui/Menu.h"
#include "src/network/PersonalNotes.h"
#include "src/utils/MessageMarkup.h"
#include "src/ui/components/elements/Calendar/EventPanel.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/Sidebar/PersonalList.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/pages/Overlay.h"
#include "src/utils/DateTimeFormat.h"
#include "ui_chatPage.h"

#include "src/ui/components/elements/Calendar/IcsImportDialog.h"
#include "src/utils/IcsExport.h"
#include "src/utils/IcsImport.h"

#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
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
    // A calendar channel's panel, made personal: the same look, nothing of a server's.
    panel_ = new EventPanel(nullptr, true);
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

    // Its events changed, or it was opened or locked with the notes. Once for however many changed together:
    // a server's changes to many saved copies come one by one.
    refreshSoon_ = new QTimer(this);
    refreshSoon_->setSingleShot(true);
    refreshSoon_->setInterval(0);
    connect(refreshSoon_, &QTimer::timeout, this, [this] {
        const PersonalCalendar::Event* open = openId_.isEmpty() ? nullptr : PersonalCalendar::instance().event(openId_);
        if (!open) {
            openId_.clear();
            openOccurrence_ = 0;
        } else if (!ev::isOccurrence(open->info(), openOccurrence_)) {
            // Moved (a change taken from its server, an edit): the open occurrence follows it.
            openOccurrence_ = open->startMs;
        }
        refreshView();
        refreshPanel();
        refreshUpcoming();
        scheduleReminders();
    });
    connect(&calendar, &PersonalCalendar::changed, refreshSoon_, qOverload<>(&QTimer::start));
    connect(session_, &session::ClientSession::myCalendarOpenChanged, this, &MyCalendarController::placeChanged);

    // A disk that would not take the calendar: said once a run; it stays in memory and is tried again.
    connect(&calendar, &PersonalCalendar::writeFailed, this, [this] {
        if (writeFailedShown_) return;
        writeFailedShown_ = true;
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Warning, text("messageBox.calendarRefused.title"),
                                 text("messageBox.calendarNotWritten.body"));
    });

    // The session gone: off the screen, nothing left open, as if it had been left.
    connect(session_, &session::ClientSession::cleared, this, [this] {
        openId_.clear();
        openOccurrence_ = 0;
        placeChanged(false);
    });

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
    connect(panel_, &EventPanel::closeRequested, this, [this] { select(QString(), 0); });
    connect(panel_, &EventPanel::editRequested, this, &MyCalendarController::editOpen);
    connect(panel_, &EventPanel::deleteRequested, this, &MyCalendarController::deleteOpen);
    connect(panel_, &EventPanel::reminderRequested, this, &MyCalendarController::pickReminder);
    connect(panel_, &EventPanel::exportRequested, this, [this] { exportEvents(false); });
    connect(bar, &ChannelBar::myCalendarMenuOpening, this, &MyCalendarController::fillMenu);

    // Where a copy came from: the way back, and a change seen there.
    connect(panel_, &EventPanel::openOnServerRequested, this, [this] {
        const PersonalCalendar::Event* e = PersonalCalendar::instance().event(openId_);
        if (!e || !openOnServer_) return;
        const QJsonObject& s = e->source;
        if (mayOpen_ && mayOpen_(s.value("serverId").toString(), s.value("channelId").toString()))
            openOnServer_(s.value("channelId").toString(), s.value("eventId").toString(), openOccurrence_);
    });
    // A change its server made that does not make a whole event (a hostile server's, out of every bound): told,
    // and the copy kept as it is.
    connect(panel_, &EventPanel::updateRequested, this, [this] {
        if (PersonalCalendar::instance().resolveChange(openId_, true) != PersonalCalendar::Result::Invalid) return;
        PersonalCalendar::instance().resolveChange(openId_, false);
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Warning, text("messageBox.calendarRefused.title"),
                                 text("messageBox.changeNotTaken.body"));
    });
    connect(panel_, &EventPanel::keepMineRequested, this, [this] { PersonalCalendar::instance().resolveChange(openId_, false); });
    connect(panel_, &EventPanel::fromNoteRequested, this, [this] {
        const PersonalCalendar::Event* e = PersonalCalendar::instance().event(openId_);
        if (e && openNote_) openNote_(e->source.value("notebookId").toString(), e->source.value("noteId").toString());
    });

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

void MyCalendarController::setWaysBack(std::function<bool(const QString&, const QString&)> mayOpen,
                                       std::function<void(const QString&, const QString&, qint64)> openOnServer,
                                       std::function<void(const QString&, const QString&)> openNote) {
    mayOpen_ = std::move(mayOpen);
    openOnServer_ = std::move(openOnServer);
    openNote_ = std::move(openNote);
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

    // A copy of a server's event: that server's square before it.
    if (e.source.value("kind").toString() == QLatin1String("server")) {
        const QString server = e.source.value("server").toString();
        o.badge = synapsys::ui::avatar::initialOf(server);
        o.badgeColour = synapsys::ui::avatar::colorFor(server);
    }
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
    for (const auto& [id, start] : upcoming(3)) {
        const PersonalCalendar::Event* e = PersonalCalendar::instance().event(id);
        if (!e) continue;
        const QDate day = e->allDay ? QDateTime::fromMSecsSinceEpoch(start, zoneOf(*e)).date() : QDateTime::fromMSecsSinceEpoch(start).date();
        const QString title = e->allDay ? e->title
                                        : DateTimeFormat::instance().formatTime(QDateTime::fromMSecsSinceEpoch(start).time())
                                              + QLatin1Char(' ') + e->title;
        const QColor colour(model::lists::colourOf(e->colour));
        const bool today = day == QDate::currentDate();
        rows.append({ id, start, shortDay(day), title, colour, today });
    }
    uiController_->chatPage()->personalList()->setUpcoming(rows);
}

void MyCalendarController::refreshPanel() {
    // Beside the calendar only while an event is open, as a calendar channel's.
    ChatPage* page = uiController_->chatPage();
    const PersonalCalendar::Event* e = openId_.isEmpty() ? nullptr : PersonalCalendar::instance().event(openId_);
    if (!e || !isOpen()) {
        if (page->sidePanel() == panel_) page->setSidePanel(nullptr);
        refreshUpcoming();
        return;
    }

    EventPanel::Data d;
    d.when = whenText(*e, openOccurrence_).toUpper();
    d.title = e->title;
    d.byline = bylineOf(*e);
    d.description = e->description;
    d.reminder = reminderWords(e->reminder);
    d.mayChange = true;
    d.deleteText = text("button.deleteEvent");

    // A copy of a server's event: which server, where, the way back, and what changed there since.
    const QJsonObject& s = e->source;
    if (s.value("kind").toString() == QLatin1String("server")) {
        d.fromServer = true;
        d.server = s.value("server").toString();
        d.serverIcon = s.value("serverIcon").toString();
        QStringList where;
        if (const QString channel = s.value("channel").toString(); !channel.isEmpty()) where << QStringLiteral("#") + channel;
        if (const qint64 saved = s.value("savedMs").toString().toLongLong(); saved > 0)
            where << text("label.savedOn").arg(QLocale().toString(QDateTime::fromMSecsSinceEpoch(saved).date(), QStringLiteral("d MMM")));
        d.serverWhere = where.join(QStringLiteral(" · "));
        d.opensOnServer = mayOpen_ && mayOpen_(s.value("serverId").toString(), s.value("channelId").toString());
        d.deleteText = text("button.removeCopy");
        if (s.value("gone").toBool() && !s.value("kept").toBool()) {
            d.changed = text("label.goneOnServer").arg(d.server);
            d.gone = true;
        } else if (const QJsonObject pending = s.value("pending").toObject(); !pending.isEmpty()) {
            d.changed = changeWords(*e, pending);
        }
    } else if (s.value("kind").toString() == QLatin1String("note")) {
        // The note it was made from.
        const qint64 at = s.value("noteMs").toString().toLongLong();
        d.fromNote = s.value("notebook").toString()
                   + (at > 0 ? QStringLiteral(" · ") + QLocale().toString(QDateTime::fromMSecsSinceEpoch(at).date(), QStringLiteral("d MMM")) : QString());
    }
    panel_->setData(d);
    if (page->sidePanel() != panel_) page->setSidePanel(panel_);
    refreshUpcoming();
}

QString MyCalendarController::changeWords(const PersonalCalendar::Event& e, const QJsonObject& pending) const {
    // What became different, as briefly as it can be said: the first of title, time and repeat that differs.
    const QString server = e.source.value("server").toString();
    const QJsonObject was = e.source.value("snap").toObject();
    if (pending.value("start").toString() != was.value("start").toString()) {
        const qint64 start = pending.value("start").toString().toLongLong();
        const QDateTime at = QDateTime::fromMSecsSinceEpoch(start);
        const QString when = pending.value("allDay").toBool() ? QLocale().toString(at.date(), QStringLiteral("d MMMM"))
                           : QDateTime::fromMSecsSinceEpoch(e.startMs).date() == at.date()
                                 ? DateTimeFormat::instance().formatTime(at.time())
                                 : QLocale().toString(at.date(), QStringLiteral("d MMMM")) + QLatin1Char(' ')
                                       + DateTimeFormat::instance().formatTime(at.time());
        return text("label.changedStarts").arg(server, when);
    }
    if (pending.value("title").toString() != was.value("title").toString())
        return text("label.changedTitle").arg(server, pending.value("title").toString());
    return text("label.changedOther").arg(server);
}

QString MyCalendarController::reminderWords(int minutes) {
    switch (minutes) {
        case 0:    return QCoreApplication::translate("MyCalendarController", "label.reminderAtStart");
        case 15:   return calendarText("label.calendarReminder15");
        case 60:   return calendarText("label.calendarReminder60");
        case 1440: return calendarText("label.calendarReminder1440");
        default:   return calendarText("label.calendarNoReminder");
    }
}

void MyCalendarController::pickReminder(const QPoint& at) {
    const PersonalCalendar::Event* e = PersonalCalendar::instance().event(openId_);
    if (!e) return;
    const QString id = e->id;
    const int current = e->reminder;

    // The same choices as the dialog's, the one now ticked.
    synapsys::ui::Menu menu(uiController_->chatPage());
    for (int minutes : PersonalCalendar::kReminders) {
        const char* key = minutes < 0 ? "label.reminderNone" : minutes == 0 ? "label.reminderAtStart" : minutes == 15 ? "label.reminder15"
                        : minutes == 60 ? "label.reminder60" : "label.reminderDay";
        QAction* choice = menu.addAction(QCoreApplication::translate("EventDialog", key), this, [id, minutes] {
            PersonalCalendar::Event changed;
            if (const PersonalCalendar::Event* was = PersonalCalendar::instance().event(id)) changed = *was;
            else return;
            changed.reminder = minutes;
            PersonalCalendar::instance().update(changed);
        });
        choice->setCheckable(true);
        choice->setChecked(minutes == current);
    }
    menu.exec(at);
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

void MyCalendarController::newFromNote(const QString& notebookId, const QString& noteId) {
    using network::PersonalNotes;
    const PersonalNotes::Notebook* notebook = PersonalNotes::instance().notebook(notebookId);
    if (!notebook || dialog_ || !PersonalCalendar::instance().isOpen()) return;
    QString words;
    qint64 noteMs = 0;
    for (const auto& note : PersonalNotes::instance().notes(notebookId))
        if (note.id == noteId) {
            words = utils::MessageMarkup::body(note.plaintext).trimmed();
            noteMs = note.timestampMs;
        }

    // Its first line the title, the rest what it is about; the next whole hour, an hour long.
    EventDialog::Values start;
    const qsizetype cut = words.indexOf(QLatin1Char('\n'));
    start.title = (cut < 0 ? words : words.left(cut)).simplified().left(ev::kMaxTitleChars);
    start.description = cut < 0 ? QString() : words.mid(cut + 1).trimmed().left(ev::kMaxDescriptionChars);
    const QDateTime now = QDateTime::currentDateTime();
    start.start = now.time().hour() < 23 ? QDateTime(now.date(), QTime(now.time().hour() + 1, 0)) : QDateTime(now.date().addDays(1), QTime(9, 0));
    start.end = start.start.addSecs(3600);
    start.reminder = 60;

    EventDialog::Choices choices;
    choices.personal = true;
    choices.fromNote = notebook->name;
    auto* dialog = new EventDialog(choices, start, false);
    dialog_ = dialog;
    const QJsonObject source{ { "kind", "note" }, { "notebook", notebook->name }, { "notebookId", notebookId }, { "noteId", noteId },
                              { "noteMs", QString::number(noteMs) } };
    connect(dialog, &QDialog::accepted, this, [this, dialog, source] {
        pendingSource_ = source;
        save(QString(), dialog->values());
        pendingSource_ = QJsonObject();
    });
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
        if (!was) {
            synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Warning, text("messageBox.calendarRefused.title"),
                                     text("messageBox.calendarNotSaved.body"));
            return;
        }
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
    if (id.isEmpty()) e.source = pendingSource_;

    QString added;
    const PersonalCalendar::Result result = id.isEmpty() ? calendar.add(e, &added) : calendar.update(e);
    if (result == PersonalCalendar::Result::Full) {
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Warning, text("messageBox.calendarRefused.title"),
                                 text("messageBox.calendarFull.body").arg(PersonalCalendar::kMaxEvents));
        return;
    }
    // Locked meanwhile, gone, or not a whole event: said, not lost without a word.
    if (result != PersonalCalendar::Result::Ok) {
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Warning, text("messageBox.calendarRefused.title"),
                                 text("messageBox.calendarNotSaved.body"));
        return;
    }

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

void MyCalendarController::fillMenu(QMenu* menu) {
    if (!isOpen()) return;
    menu->addAction(synapsys::ui::menuIcon(u"upload"), text("action.importCalendar"), this, &MyCalendarController::importFile);
    QAction* out = menu->addAction(synapsys::ui::menuIcon(u"download"), text("action.exportCalendar"), this, [this] { exportEvents(true); });
    out->setEnabled(!PersonalCalendar::instance().events().isEmpty());

    // The copies of each server's events, all at once.
    QVector<QPair<QString, QString>> servers;
    for (const PersonalCalendar::Event& e : PersonalCalendar::instance().events()) {
        if (e.source.value("kind").toString() != QLatin1String("server")) continue;
        const QString id = e.source.value("serverId").toString();
        if (!id.isEmpty() && std::none_of(servers.cbegin(), servers.cend(), [&](const auto& s) { return s.first == id; }))
            servers.append({ id, e.source.value("server").toString() });
    }
    menu->addSeparator();
    QMenu* remove = menu->addMenu(text("action.removeSaved"));
    synapsys::ui::Menu::markDanger(remove->menuAction(), u"del");
    remove->setEnabled(!servers.isEmpty());
    for (const auto& [id, name] : std::as_const(servers))
        remove->addAction(synapsys::ui::Menu::fitted(*remove, name), this, [this, id, name] { removeServer(id, name); });
}

void MyCalendarController::removeServer(const QString& serverId, const QString& name) {
    int count = 0;
    for (const PersonalCalendar::Event& e : PersonalCalendar::instance().events())
        if (e.source.value("kind").toString() == QLatin1String("server") && e.source.value("serverId").toString() == serverId) ++count;
    synapsys::ui::askToConfirm(uiController_->chatPage(), text("messageBox.removeSaved.title"),
                               text("messageBox.removeSaved.body").arg(count).arg(name), [serverId] {
        PersonalCalendar::instance().removeFromServer(serverId);
    });
}

void MyCalendarController::exportEvents(bool all) {
    auto& calendar = PersonalCalendar::instance();
    QVector<utils::ics::Event> out;
    QString name;
    for (const PersonalCalendar::Event& e : calendar.events()) {
        if (!all && e.id != openId_) continue;
        utils::ics::Event file;
        file.uid = QStringLiteral("%1@synapsys-personal").arg(e.id);
        file.title = e.title;
        file.description = e.description;
        file.location = e.place;
        file.startMs = e.startMs;
        file.endMs = e.endMs;
        file.allDay = e.allDay;
        file.zone = zoneOf(e).id();
        file.repeat = e.repeat;
        file.untilMs = e.untilMs;
        out.append(file);
        if (!all) name = e.title;
    }
    if (out.isEmpty()) return;

    // Named after it, or after My calendar, where documents go; nothing in its name a file system would mind.
    if (all) name = text("label.myCalendar");
    name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1f]")), QStringLiteral("_"));
    name = name.simplified().left(80);
    if (name.isEmpty()) name = QStringLiteral("calendar");
    const QString start = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath(name + QStringLiteral(".ics"));
    const QString path = QFileDialog::getSaveFileName(uiController_->chatPage()->window(), calendarText("dialog.calendarExport.title"), start,
                                                      calendarText("dialog.calendarExport.filter") + QStringLiteral(" (*.ics)"));
    if (path.isEmpty()) return;

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(utils::ics::write(out)) < 0 || !file.commit())
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Warning, calendarText("messageBox.calendarFailed.title"),
                                 calendarText("label.calendarExportFailed").arg(file.errorString()));
}

void MyCalendarController::importFile() {
    const QString path = QFileDialog::getOpenFileName(uiController_->chatPage()->window(), calendarText("dialog.calendarImport.title"),
                                                      QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                                                      calendarText("dialog.calendarExport.filter") + QStringLiteral(" (*.ics)"));
    if (!path.isEmpty()) importPath(path);
}

void MyCalendarController::importPath(const QString& path) {
    auto& calendar = PersonalCalendar::instance();
    if (!calendar.isOpen()) return;
    auto warn = [this](const QString& why) {
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Warning, calendarText("messageBox.calendarFailed.title"), why);
    };

    // Looked at before it is read: a file past the limit is never taken into memory.
    constexpr qsizetype kMaxBytes = 5LL * 1024 * 1024;
    const QFileInfo info(path);
    if (!info.isFile() || info.size() > kMaxBytes) return warn(calendarText("label.icsTooLarge").arg(kMaxBytes / 1024));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return warn(calendarText("label.icsUnreadable").arg(file.errorString()));
    const QByteArray bytes = file.read(kMaxBytes + 1);
    file.close();

    // Every year kept, as My calendar has it; as many as it holds.
    utils::ics::Options options;
    options.maxBytes = kMaxBytes;
    options.maxEvents = PersonalCalendar::kMaxEvents;
    options.yearly = true;
    const utils::ics::Parsed parsed = utils::ics::read(bytes, options);
    if (parsed.problem == utils::ics::Parsed::Problem::TooLarge) return warn(calendarText("label.icsTooLarge").arg(kMaxBytes / 1024));
    if (parsed.problem == utils::ics::Parsed::Problem::NotACalendar) return warn(calendarText("label.icsNotACalendar"));

    QStringList left;
    if (parsed.cancelled > 0) left << calendarText("label.icsCancelled").arg(parsed.cancelled);
    if (parsed.changedOccurrences > 0) left << calendarText("label.icsChanged").arg(parsed.changedOccurrences);
    if (parsed.invalid > 0) left << calendarText("label.icsInvalid").arg(parsed.invalid);
    if (parsed.beyondLimit > 0) left << calendarText("label.icsBeyondLimit").arg(options.maxEvents).arg(parsed.beyondLimit);
    if (parsed.events.isEmpty())
        return warn(left.isEmpty() ? calendarText("label.icsNothing") : calendarText("label.icsNothingLeftOut").arg(left.join(QStringLiteral(", "))));
    const int skippedInFile = parsed.cancelled + parsed.changedOccurrences + parsed.invalid + parsed.beyondLimit;

    // What is there already: by its title and start, any case.
    QSet<QString> existing;
    for (const PersonalCalendar::Event& e : calendar.events()) existing.insert(e.title.simplified().toLower() + QLatin1Char('|') + QString::number(e.startMs));

    // Each as an event to make here, and what it is, to pick from.
    const QString zone = deviceZone();
    QVector<PersonalCalendar::Event> made;
    QVector<IcsImportDialog::Row> rows;
    for (const utils::ics::Imported& in : parsed.events) {
        PersonalCalendar::Event e;
        e.title = in.title.isEmpty() ? calendarText("label.icsUntitled") : in.title;
        e.description = in.description;
        e.place = in.location;
        e.allDay = in.allDay;
        e.zone = ev::isZone(in.zone) ? in.zone : zone;
        const QTimeZone where(e.zone.toUtf8());
        e.startMs = in.allDay ? QDateTime(in.start.date(), QTime(0, 0), where).toMSecsSinceEpoch() : in.start.toMSecsSinceEpoch();
        e.endMs = in.allDay ? QDateTime(in.end.date(), QTime(0, 0), where).toMSecsSinceEpoch() : in.end.toMSecsSinceEpoch();
        e.repeat = in.repeat;
        e.untilMs = in.repeat != ev::Repeat::None && in.until.isValid() ? QDateTime(in.until, QTime(23, 59, 59, 999), where).toMSecsSinceEpoch() : 0;
        e.reminder = -1;
        made.append(e);

        IcsImportDialog::Row row;
        row.title = e.title;
        row.when = whenText(e, e.startMs);
        if (e.repeat != ev::Repeat::None) {
            PersonalCalendar::Event repeating;
            repeating.repeat = e.repeat;
            row.when += QStringLiteral(" · ") + bylineOf(repeating);
        }
        QStringList notes;
        const bool already = existing.contains(e.title.simplified().toLower() + QLatin1Char('|') + QString::number(e.startMs));
        if (already) notes << calendarText("label.icsAlready");
        if (in.notes & utils::ics::NoteRepeatDropped) notes << calendarText("label.icsNoteRepeat");
        if (in.notes & utils::ics::NoteDatesLeftOut) notes << calendarText("label.icsNoteDates");
        if (in.notes & utils::ics::NoteZoneUnknown) notes << calendarText("label.icsNoteZone");
        if (in.notes & utils::ics::NoteTextCut) notes << calendarText("label.icsNoteCut");
        if (in.notes & utils::ics::NoteNoEnd) notes << calendarText("label.icsNoteNoEnd");
        row.note = notes.join(QStringLiteral(" · "));
        row.checked = !already;
        rows.append(row);
    }

    auto* dialog = new IcsImportDialog(info.fileName(), rows, left.isEmpty() ? QString() : calendarText("label.icsLeftOut").arg(left.join(QStringLiteral(", "))), 1);
    connect(dialog, &QDialog::accepted, this, [this, dialog, made, skippedInFile] {
        // In at once: one change and one write, not one of each per event of a file of thousands.
        const QVector<int> picked = dialog->picked();
        const int colour = dialog->colour();
        QVector<PersonalCalendar::Event> chosen;
        chosen.reserve(picked.size());
        for (int i : picked) {
            if (i < 0 || i >= made.size()) continue;
            PersonalCalendar::Event e = made.at(i);
            e.colour = colour;
            chosen.append(e);
        }
        const int added = PersonalCalendar::instance().addMany(chosen);
        const int skipped = skippedInFile + int(made.size()) - added;
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Information, text("messageBox.imported.title"),
                                 text("messageBox.imported.body").arg(added).arg(skipped));
    });
    ui::Overlay::open(dialog, uiController_->chatPage()->window());
}

void MyCalendarController::scheduleReminders() {
    for (QTimer* t : std::as_const(timers_)) {
        t->stop();
        t->deleteLater();
    }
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
            // Made or changed since: not missed while the app was closed, only set for a time already gone.
            if (e.reminder < 0 || e.changedMs > since || deletedOnServer(e)) continue;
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

    // Those ahead, a timer each; none for a copy whose event its server deleted.
    for (const PersonalCalendar::Event& e : calendar.events()) {
        if (e.reminder < 0 || deletedOnServer(e)) continue;
        const qint64 lead = qint64(e.reminder) * 60 * 1000;
        for (qint64 start : ev::occurrences(e.info(), now + lead, now + lead + kReminderWindowMs + 1)) {
            const qint64 at = start - lead;
            if (at <= now) continue;
            auto* timer = new QTimer(this);
            timer->setSingleShot(true);
            timer->setInterval(static_cast<int>(std::min<qint64>(at - now, kReminderWindowMs)));
            const QString id = e.id;
            connect(timer, &QTimer::timeout, this, [this, timer, id, start, at] {
                timers_.remove(occurrenceKey(id, start));
                timer->deleteLater();
                remind(id, start);
                PersonalCalendar::instance().setRemindedUntil(at);
            });
            timers_.insert(occurrenceKey(id, start), timer);
            timer->start();
        }
    }
}

bool MyCalendarController::deletedOnServer(const PersonalCalendar::Event& e) {
    const QJsonObject& s = e.source;
    return s.value("kind").toString() == QLatin1String("server") && s.value("gone").toBool() && !s.value("kept").toBool();
}

void MyCalendarController::remind(const QString& eventId, qint64 occurrence) {
    const PersonalCalendar::Event* e = PersonalCalendar::instance().event(eventId);
    if (!e) return;
    notifications_->onMyEventStarting(e->title, whenText(*e, occurrence));
}

}
