#include "CalendarController.h"
#include "src/controllers/sources/CalendarSource.h"
#include "src/ui/base/Menu.h"
#include "src/ui/channels/calendar/EventPanel.h"
#include "src/ui/chat/ChannelBar.h"
#include "src/ui/pages/chat/ChatPage.h"
#include "src/ui/shell/OverlayMessages.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QPushButton>

#include <algorithm>

namespace synapsys::controller {

namespace {
    QString text(const char* key) { return QCoreApplication::translate("CalendarController", key); }
}

CalendarController::CalendarController(CalendarSource* source, ChatPage* page, CalendarView* view, EventPanel* panel,
                                       const char* owner, QObject* parent)
    : QObject(parent), source_(source), page_(page), view_(view), panel_(panel), owner_(owner) {}

void CalendarController::connectSignals() {
    ChannelBar* bar = page_->channelBar();

    // The bar: the views, stepping through them, and "New event".
    connect(bar, &ChannelBar::tabClicked, this, [this](int index) {
        if (source_->isShown()) showAt(static_cast<CalendarView::Mode>(std::clamp(index, 0, 2)), anchor_);
    });
    auto step = [this](int direction) {
        if (source_->isShown()) showAt(mode_, CalendarView::stepped(mode_, anchor_, direction));
    };
    connect(bar, &ChannelBar::navigatePrevious, this, [step] { step(-1); });
    connect(bar, &ChannelBar::navigateNext, this, [step] { step(1); });
    connect(bar, &ChannelBar::navigateToday, this, [step] { step(0); });
    connect(bar->actionButton(), &QPushButton::clicked, this, [this, bar] {
        if (source_->isShown() && ChannelBar::owns(bar->actionButton(), owner_)) newEvent(CalendarView::firstNewDay(mode_, anchor_));
    });

    // The view; a day's More, that day's week, where all of it shows.
    connect(view_, &CalendarView::occurrenceActivated, this, &CalendarController::select);
    connect(view_, &CalendarView::occurrenceContextRequested, this, &CalendarController::showEventMenu);
    connect(view_, &CalendarView::dayContextRequested, this, &CalendarController::showDayMenu);
    connect(view_, &CalendarView::dayActivated, this, [this](const QDate& day) { newEvent(day); });
    connect(view_, &CalendarView::dayMoreRequested, this, [this](const QDate& day) {
        if (source_->isShown()) showAt(CalendarView::Mode::Week, day);
    });

    // The open event's panel.
    connect(panel_, &EventPanel::closeRequested, this, [this] { select(QString(), 0); });
    connect(panel_, &EventPanel::editRequested, this, [this] { if (!openId_.isEmpty()) source_->edit(openId_); });
    connect(panel_, &EventPanel::deleteRequested, this, &CalendarController::deleteOpen);
    connect(panel_, &EventPanel::reminderRequested, this, &CalendarController::pickReminder);
}

void CalendarController::showAt(CalendarView::Mode mode, const QDate& anchor) {
    mode_ = mode;
    anchor_ = anchor.isValid() ? anchor : QDate::currentDate();
    CalendarView::showModesIn(page_->channelBar(), mode_);
    view_->setMode(mode_);
    page_->channelBar()->setNavigator(CalendarView::spanText(mode_, anchor_));

    const auto [from, to] = CalendarView::spanMs(mode_, anchor_);
    source_->viewChanged(mode_, from, to);
    refreshView();
}

QVector<CalendarView::Occurrence> CalendarController::refreshView() {
    if (!source_->isShown()) return {};

    const auto [from, to] = CalendarView::spanMs(mode_, anchor_);
    const QVector<CalendarView::Occurrence> items = source_->occurrences(from, to);
    view_->setOccurrences(items, anchor_);
    view_->setSelected(openId_, openOccurrence_);
    view_->showMessage(QString());
    return items;
}

void CalendarController::refreshPanel() {
    if (!source_->isShown() || openId_.isEmpty()) {
        if (page_->sidePanel() == panel_) page_->setSidePanel(nullptr);
        return;
    }

    EventPanel::Data d;
    if (!source_->fillPanel(openId_, openOccurrence_, d)) return;
    d.reminder = CalendarView::reminderText(source_->reminder(openId_));
    panel_->setData(d);
    if (page_->sidePanel() != panel_) page_->setSidePanel(panel_);
}

void CalendarController::select(const QString& eventId, qint64 occurrence) {
    openId_ = source_->isShown() ? eventId : QString();
    openOccurrence_ = openId_.isEmpty() ? 0 : occurrence;
    view_->setSelected(openId_, openOccurrence_);
    source_->opened(openId_, openOccurrence_);
    refreshPanel();
}

void CalendarController::newEvent(const QDate& day, const QTime& time) {
    if (!source_->isShown() || !source_->mayCreate()) return;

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
    source_->create(start);
}

void CalendarController::pickReminder(const QPoint& at) {
    if (openId_.isEmpty()) return;

    // The choices offered, the one now ticked; for the event it was opened for, as another may be open when it closes.
    const QString eventId = openId_;
    const int now = source_->reminder(eventId);
    synapsys::ui::Menu menu(page_);
    for (int minutes : source_->reminderChoices()) {
        QAction* choice = menu.addAction(minutes < 0 ? text("action.calendarNoReminder") : CalendarView::reminderText(minutes), this,
                                         [this, eventId, minutes] { if (openId_ == eventId) source_->setReminder(eventId, minutes); });
        choice->setCheckable(true);
        choice->setChecked(minutes == now);
    }
    menu.exec(at);
}

void CalendarController::deleteOpen() {
    const auto [title, body] = source_->deleteQuestion(openId_);
    if (title.isEmpty()) return;
    synapsys::ui::askToConfirm(page_, title, body, [this, id = openId_] { source_->remove(id); });
}

void CalendarController::showEventMenu(const QString& eventId, qint64 occurrence, const QPoint& at) {
    if (!source_->isShown()) return;

    // What the source offers for it; changing it only for whoever may.
    synapsys::ui::Menu menu(page_);
    source_->addMenuItems(eventId, menu);
    if (source_->mayChange(eventId)) {
        if (!menu.isEmpty()) menu.addSeparator();
        menu.addAction(synapsys::ui::menuIcon(u"edit"), text("action.calendarEdit"), this,
                       [this, eventId] { if (openId_ == eventId) source_->edit(eventId); });
        menu.addSeparator();
        synapsys::ui::Menu::markDanger(menu.addAction(text("action.calendarDelete"), this,
                                                      [this, eventId] { if (openId_ == eventId) deleteOpen(); }), u"del");
    }
    if (menu.isEmpty()) return;

    // What is pointed at is what the panel shows, and what the menu is for.
    select(eventId, occurrence);
    menu.exec(at);
}

void CalendarController::showDayMenu(const QDate& day, const QTime& time, const QPoint& at) {
    if (!source_->isShown() || !day.isValid() || !source_->mayCreate()) return;
    synapsys::ui::Menu menu(page_);
    menu.addAction(synapsys::ui::menuIcon(u"plus"), text("action.calendarNewEvent"), this, [this, day, time] { newEvent(day, time); });
    menu.exec(at);
}

}
