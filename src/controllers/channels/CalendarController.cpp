#include "CalendarController.h"

#include "src/controllers/chat/MessageController.h"
#include "src/controllers/personal/NotificationController.h"
#include "src/controllers/chat/ThreadController.h"
#include "src/controllers/core/UiController.h"
#include "src/controllers/voice/VoiceController.h"
#include "src/model/Card.h"
#include "src/model/ChannelType.h"
#include "src/model/Lists.h"
#include "src/model/Role.h"
#include "src/model/Thread.h"
#include "src/vault/LocalVault.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/Calendar/EventDialog.h"
#include "src/ui/components/elements/Calendar/EventPanel.h"
#include "src/ui/components/elements/Calendar/IcsImportDialog.h"
#include "src/ui/components/elements/Cards/CardDialogs.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/store/PersonalCalendar.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/prefs/DateTimeFormat.h"
#include "src/content/IcsExport.h"
#include "src/shared/NCCrypt.h"
#include "src/content/TextSanitize.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLocale>
#include <QMenu>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTimeZone>
#include <QTimer>

#include <algorithm>
#include <optional>

namespace synapsys::controller {

namespace events = synapsys::model::events;
namespace cards = synapsys::model::cards;
namespace lists = synapsys::model::lists;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("CalendarController", key); }

    /** @brief Whose the bar's button is while a calendar is open. */
    constexpr const char* kOwner = "calendar";

    /** @brief How far ahead reminders are looked for, and how often. */
    constexpr qint64 kReminderAheadMs = 2ll * 24 * 3600 * 1000;
    constexpr int kReminderCheckMs = 15 * 60 * 1000;
    constexpr int kReminderSoonMs = 3000;

    /** @brief The most calendars looked at for reminders at once. */
    constexpr int kMaxReminderCalendars = 20;

    /** @brief The reminders offered, in minutes before. */
    constexpr int kReminderChoices[] = { 15, 60, 1440 };

    /** @brief The most people going drawn as circles. */
    constexpr int kPeopleShown = 8;

    constexpr qint64 kDayMs = 24ll * 3600 * 1000;

    QString occurrenceKey(const QString& eventId, qint64 occurrence) {
        return eventId + QLatin1Char('|') + QString::number(occurrence);
    }

    /** @return The zone an event is counted in here: its own, when this device knows it; this device's otherwise. */
    QTimeZone zoneOf(const events::EventInfo& e) {
        // Only a name in a zone's shape reaches the time zone database.
        if (!events::isZone(e.zone)) return QTimeZone::systemTimeZone();
        const QTimeZone zone(e.zone.toUtf8());
        return zone.isValid() ? zone : QTimeZone::systemTimeZone();
    }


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
}

CalendarController::CalendarController(const ControllerContext& context, NotificationController* notifications, QObject* parent)
    : QObject(parent), context_(context), notifications_(notifications) {
    Q_ASSERT(context_.page && context_.ui && context_.messages && context_.socket && context_.session && notifications_ && context_.prompts);

    panel_ = new EventPanel(context_.page);
    context_.page->addSidePanel(panel_);
    anchor_ = QDate::currentDate();

    checkTimer_ = new QTimer(this);
    checkTimer_->setInterval(kReminderCheckMs);
    checkSoon_ = new QTimer(this);
    checkSoon_->setSingleShot(true);
    checkSoon_->setInterval(kReminderSoonMs);

    importTimer_ = new QTimer(this);
    importTimer_->setSingleShot(true);
}

bool CalendarController::calendarOpen() const {
    const quint64 channel = context_.session->currentChannelId();
    return context_.page && context_.session->currentDmPeerId().isEmpty() && channel != 0 && context_.session->threadParent(channel) == 0
        && context_.session->channelType(channel) == model::ChannelType::Calendar;
}

void CalendarController::connectSignals() {
    CalendarView* view = context_.page->calendarView();
    ChannelBar* bar = context_.page->channelBar();

    // After the channel is open and its bar says so.
    auto later = [this] { QMetaObject::invokeMethod(this, &CalendarController::placeChanged, Qt::QueuedConnection); };
    connect(context_.session, &session::ClientSession::currentChannelChanged, this, later);
    connect(context_.session, &session::ClientSession::currentDmPeerChanged, this, later);
    connect(context_.session, &session::ClientSession::permissionsChanged, this, later);
    connect(context_.session, &session::ClientSession::cleared, this, [this] {
        channel_.clear();
        asked_.clear();
        events_.clear();
        counts_.clear();
        mine_.clear();
        open_ = Open();
        for (QTimer* t : std::as_const(timers_)) t->deleteLater();
        timers_.clear();
        told_.clear();
        remindersAsked_.clear();
        checkTimer_->stop();
        checkSoon_->stop();
        importTimer_->stop();
        import_ = Import();
        editWhenLoaded_.clear();
        saveWhenLoaded_.clear();
        tick_->stop();
        if (context_.page) context_.page->calendarView()->setSoon({});
        if (answersDialog_) answersDialog_->close();
        if (context_.page && context_.page->sidePanel() == panel_) context_.page->setSidePanel(nullptr);
    });

    // Reminders: soon after the server says what this account may do, and every so often after.
    connect(context_.session, &session::ClientSession::permissionsChanged, this, [this] {
        if (!checkTimer_->isActive()) {
            checkTimer_->start();
            QTimer::singleShot(0, this, &CalendarController::checkReminders);
        }
    });
    connect(checkTimer_, &QTimer::timeout, this, &CalendarController::checkReminders);
    connect(checkSoon_, &QTimer::timeout, this, &CalendarController::checkReminders);

    // The bar: the views, stepping through them, and "New event".
    connect(bar, &ChannelBar::tabClicked, this, [this](int index) {
        if (!calendarOpen()) return;

        mode_ = static_cast<CalendarView::Mode>(std::clamp(index, 0, 2));
        modes_.insert(channel_, index);
        context_.page->calendarView()->setMode(mode_);
        refreshBar();
        requestSpan();
    });
    auto step = [this](int direction) {
        if (!calendarOpen()) return;

        if (direction == 0) anchor_ = QDate::currentDate();
        else if (mode_ == CalendarView::Mode::Month) anchor_ = QDate(anchor_.year(), anchor_.month(), 1).addMonths(direction);
        else if (mode_ == CalendarView::Mode::Week) anchor_ = anchor_.addDays(7 * direction);
        else anchor_ = anchor_.addDays(direction * (CalendarView::span(mode_, anchor_).first.daysTo(CalendarView::span(mode_, anchor_).second) + 1));
        refreshBar();
        requestSpan();
    };
    connect(bar, &ChannelBar::navigatePrevious, this, [step] { step(-1); });
    connect(bar, &ChannelBar::navigateNext, this, [step] { step(1); });
    connect(bar, &ChannelBar::navigateToday, this, [step] { step(0); });
    connect(bar->secondaryButton(), &QPushButton::clicked, this, [this, bar] {
        if (bar->secondaryButton()->property("owner").toString() == QLatin1String(kOwner)) importFile();
    });
    connect(importTimer_, &QTimer::timeout, this, [this] {
        // The looks at the calendar not answered in time: what came is what is checked against.
        if (import_.probing) showImport();
        else importStep();
    });
    connect(bar->actionButton(), &QPushButton::clicked, this, [this, bar] {
        if (bar->actionButton()->property("owner").toString() != QLatin1String(kOwner)) return;

        // Today, if it is shown; the first day of what is shown otherwise.
        const auto [first, last] = CalendarView::span(mode_, anchor_);
        const QDate today = QDate::currentDate();
        newEvent(today >= first && today <= last ? today : (mode_ == CalendarView::Mode::Month ? QDate(anchor_.year(), anchor_.month(), 1) : first));
    });

    // The view.
    connect(view, &CalendarView::occurrenceActivated, this, &CalendarController::openOccurrence);
    connect(view, &CalendarView::occurrenceContextRequested, this, &CalendarController::showEventMenu);
    connect(view, &CalendarView::dayContextRequested, this, &CalendarController::showDayMenu);
    connect(view, &CalendarView::dayActivated, this, [this](const QDate& day) {
        if (calendarOpen() && context_.session->canIn(channel_.toULongLong(), model::CreateEvents)) newEvent(day);
    });
    connect(view, &CalendarView::dayMoreRequested, this, [this, bar](const QDate& day) {
        if (!calendarOpen()) return;

        // That day's week, where all of it shows.
        mode_ = CalendarView::Mode::Week;
        modes_.insert(channel_, int(mode_));
        anchor_ = day;
        bar->setTabs({ text("tab.calendarMonth"), text("tab.calendarWeek"), text("tab.calendarAgenda") }, int(mode_));
        context_.page->calendarView()->setMode(mode_);
        refreshBar();
        requestSpan();
    });

    // The open occurrence's panel.
    connect(panel_, &EventPanel::closeRequested, this, [this] { openOccurrence(QString(), 0); });
    connect(panel_, &EventPanel::rsvpRequested, this, [this](const QString& status) { answer(status, false); });
    connect(panel_, &EventPanel::changeAnswersRequested, this, [this] { answer(open_.mine, true); });
    connect(panel_, &EventPanel::reminderRequested, this, &CalendarController::pickReminder);
    connect(panel_, &EventPanel::exportRequested, this, &CalendarController::exportOpen);
    connect(panel_, &EventPanel::saveCopyRequested, this, [this] { saveCopy(open_.eventId); });
    connect(panel_, &EventPanel::answersRequested, this, &CalendarController::readAnswers);
    connect(panel_, &EventPanel::editRequested, this, &CalendarController::editOpen);
    connect(panel_, &EventPanel::deleteRequested, this, &CalendarController::deleteOpen);
    connect(panel_, &EventPanel::joinRequested, this, [this] { join(open_.eventId, open_.occurrence); });
    connect(panel_, &EventPanel::discussRequested, this, &CalendarController::discuss);
    connect(view, &CalendarView::joinRequested, this, &CalendarController::join);

    // The ways in open a little before an event and close when it ends: looked at again every half minute while a calendar is open.
    tick_ = new QTimer(this);
    tick_->setInterval(30 * 1000);
    connect(tick_, &QTimer::timeout, this, [this] {
        if (!calendarOpen()) return;
        refreshView();
        refreshPanel();
    });

    // A picture fetched for someone going: the panel drawn again.
    if (UsersTreeModel* users = context_.ui->getUsersTreeModel()) {
        connect(users, &QStandardItemModel::dataChanged, this, [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
            if (!open_.eventId.isEmpty() && (roles.isEmpty() || roles.contains(UsersTreeModel::AvatarBase64Role))) refreshPanel();
        });
    }

    connect(context_.messages, &MessageController::eventFrame, this, &CalendarController::handleFrame);
    connect(context_.socket, &network::SocketManager::reconnected, this, [this] {
        if (calendarOpen()) requestSpan();
        if (calendarOpen() && !open_.eventId.isEmpty())
            send(MAGIC_EVENT_GET, QJsonObject{ {"eventId", open_.eventId}, {"occurrence", open_.occurrence} });
        checkReminders();
    });
}

// --- Where the reader is ---------------------------------------------------------

void CalendarController::placeChanged() {
    if (!context_.page) return;
    ChannelBar* bar = context_.page->channelBar();
    QPushButton* action = bar->actionButton();
    QPushButton* secondary = bar->secondaryButton();

    if (!calendarOpen()) {
        for (QPushButton* b : { action, secondary })
            if (b->property("owner").toString() == QLatin1String(kOwner)) {
                b->hide();
                b->setProperty("owner", QVariant());
            }
        if (context_.page->sidePanel() == panel_) context_.page->setSidePanel(nullptr);
        channel_.clear();
        asked_.clear();
        open_ = Open();
        tick_->stop();
        context_.page->calendarView()->setSoon({});
        return;
    }

    const quint64 channel = context_.session->currentChannelId();
    action->setProperty("owner", QString::fromLatin1(kOwner));
    action->setText(text("button.calendarNewEvent"));
    action->setVisible(context_.session->canIn(channel, model::CreateEvents));

    // Next to it, a quieter one: events from a calendar file.
    secondary->setProperty("owner", QString::fromLatin1(kOwner));
    secondary->setText(text("button.calendarImport"));
    secondary->setVisible(context_.session->canIn(channel, model::CreateEvents));
    secondary->setEnabled(!import_.probing && !import_.running);
    action->setEnabled(!import_.running);

    const QString id = QString::number(channel);
    mode_ = static_cast<CalendarView::Mode>(std::clamp(modes_.value(id, 0), 0, 2));
    bar->setTabs({ text("tab.calendarMonth"), text("tab.calendarWeek"), text("tab.calendarAgenda") }, int(mode_));
    context_.page->calendarView()->setMode(mode_);

    if (id == channel_) {
        // Only what may be done here changed.
        refreshBar();
        refreshView();
        refreshPanel();
        return;
    }

    // Another calendar: from today, nothing open; or at the event it was opened for.
    channel_ = id;
    anchor_ = showChannel_ == id ? QDateTime::fromMSecsSinceEpoch(showOccurrence_).date() : QDate::currentDate();
    events_.clear();
    counts_.clear();
    mine_.clear();
    openOccurrence(QString(), 0);
    context_.page->calendarView()->setOccurrences({}, anchor_);
    refreshBar();
    requestSpan();
}

void CalendarController::refreshBar() {
    if (!context_.page || !calendarOpen()) return;
    context_.page->channelBar()->setNavigator(spanText());
}

QString CalendarController::spanText() const {
    const auto [first, last] = CalendarView::span(mode_, anchor_);
    if (mode_ == CalendarView::Mode::Month) {
        const QLocale locale;
        return locale.standaloneMonthName(anchor_.month()) + QLatin1Char(' ') + QString::number(anchor_.year());
    }
    return rangeText(first, last);
}

QPair<qint64, qint64> CalendarController::spanMs() const {
    // A day more each side: a day-long event made where the day starts sooner or later still shows on its day.
    const auto [first, last] = CalendarView::span(mode_, anchor_);
    const qint64 from = QDateTime(first.addDays(-1), QTime(0, 0)).toMSecsSinceEpoch();
    const qint64 to = QDateTime(last.addDays(2), QTime(0, 0)).toMSecsSinceEpoch();
    return { std::max<qint64>(0, from), to };
}

void CalendarController::requestSpan() {
    if (channel_.isEmpty() || !context_.socket->isConnected()) return;

    const auto [from, to] = spanMs();
    asked_ = channel_ + QLatin1Char('|') + QString::number(from) + QLatin1Char('|') + QString::number(to);
    send(MAGIC_EVENT_LIST, QJsonObject{ {"channelId", channel_}, {"from", from}, {"to", to} });
}

// --- What the server says ------------------------------------------------------------

void CalendarController::handleFrame(quint32 magic, const QJsonObject& obj) {
    if (!context_.page) return;
    const bool ok = obj["status"].toString() == QLatin1String("success");
    const QString error = ok ? QString() : context_.messages->getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED")));

    switch (magic) {
        case MAGIC_EVENT_LIST_RESPONSE: {
            const QString answered = obj["channelId"].toString() + QLatin1Char('|') + QString::number(obj["from"].toInteger())
                                   + QLatin1Char('|') + QString::number(obj["to"].toInteger());
            if (ok && import_.probing && import_.pending.contains(answered)) probeAnswered(obj);
            if (ok && remindersAsked_.remove(answered)) scheduleReminders(obj);
            if (ok && answered == asked_) showSpan(obj);
            if (!ok && obj["channelId"].toString() == channel_ && calendarOpen()) context_.page->calendarView()->showMessage(error);
            break;
        }

        case MAGIC_EVENT_THREAD_RESPONSE: {
            // Its discussion, started or found: opened beside the calendar, if the event is still the one open.
            if (!ok) {
                context_.prompts->warn(text("messageBox.calendarFailed.title"), error);
                break;
            }
            if (obj["eventId"].toString() != open_.eventId || !threads_ || !calendarOpen()) break;
            threads_->open(obj["threadId"].toString());
            break;
        }

        case MAGIC_EVENT_GET_RESPONSE: {
            const QJsonObject event = obj["event"].toObject();
            if (!ok) {
                if (obj["eventId"].toString() != open_.eventId) break;
                // Gone, or no longer to be seen: the panel goes with it.
                openOccurrence(QString(), 0);
                context_.prompts->warn(text("messageBox.calendarFailed.title"), error);
                break;
            }

            const events::EventInfo info = events::EventInfo::fromJson(event);
            const QString id = QString::number(info.id);
            if (id != open_.eventId || obj["occurrence"].toInteger() != open_.occurrence) break;
            if (QString::number(info.channelId) != channel_) break;

            Event& known = events_[id];
            known.info = info;
            known.title = synapsys::text::displayName(unseal(info.title), events::kMaxTitleChars);
            open_.loaded = true;
            open_.content = obj["content"].toString();
            open_.going.clear();
            for (const QJsonValue& v : obj["going"].toArray()) open_.going.append(v.toString());

            const QJsonObject counts = obj["counts"].toObject();
            open_.counts[0] = counts["going"].toInt();
            open_.counts[1] = counts["maybe"].toInt();
            open_.counts[2] = counts["cant"].toInt();

            const QJsonObject mine = obj["mine"].toObject();
            open_.mine = mine["status"].toString();
            open_.myAnswers = mine["answers"].toArray();
            open_.mayReadAnswers = obj["mayReadAnswers"].toBool();
            open_.replies = info.threadId != 0 ? std::max(0, obj["threadReplies"].toInt()) : -1;

            // What the views show of it follows what is known now.
            const QString key = occurrenceKey(id, open_.occurrence);
            counts_.insert(key, { open_.counts[0], open_.counts[1], open_.counts[2] });
            if (open_.mine.isEmpty()) mine_.remove(key);
            else mine_.insert(key, open_.mine);
            refreshView();
            refreshPanel();

            // Edit chosen from the menu while this was on its way.
            if (editWhenLoaded_ == id) {
                editWhenLoaded_.clear();
                editOpen();
            }
            // Or a copy into My calendar.
            if (saveWhenLoaded_ == id) {
                saveWhenLoaded_.clear();
                saveCopy(id);
            }
            break;
        }

        case MAGIC_EVENT_CREATE_RESPONSE:
            // An event of an import being made is answered to it, not to the person.
            // (A refusal for asking too often names no channel.)
            if (import_.running && import_.waiting
                && (obj["channelId"].toString() == import_.channel || obj["error"].toString() == QLatin1String("RATE_LIMITED"))) {
                importAnswered(obj);
                break;
            }
            if (!ok) context_.prompts->warn(text("messageBox.calendarFailed.title"), error);
            break;

        case MAGIC_EVENT_EDIT_RESPONSE:
        case MAGIC_EVENT_DELETE_RESPONSE:
            if (!ok) context_.prompts->warn(text("messageBox.calendarFailed.title"), error);
            break;

        case MAGIC_EVENT_RSVP_RESPONSE:
            if (!ok) {
                context_.prompts->warn(text("messageBox.calendarFailed.title"), error);
                break;
            }
            // This account's answers, as now kept.
            if (obj["eventId"].toString() == open_.eventId && obj["occurrence"].toInteger() == open_.occurrence)
                send(MAGIC_EVENT_GET, QJsonObject{ {"eventId", open_.eventId}, {"occurrence", open_.occurrence} });
            break;

        case MAGIC_EVENT_ANSWERS_RESPONSE: {
            if (!answersDialog_) break;
            if (!ok) {
                context_.prompts->warn(text("messageBox.calendarFailed.title"), error);
                break;
            }

            if (obj["eventId"].toString() != open_.eventId || obj["occurrence"].toInteger() != open_.occurrence
                || obj["offset"].toInt() != answersOffset_)
                break;

            UiMessageModel* names = context_.ui->getMessageModel();
            QVector<FormAnswersDialog::Response> rows;
            const QJsonArray responses = obj["responses"].toArray();
            for (const QJsonValue& v : responses) {
                const QJsonObject r = v.toObject();
                QJsonArray opened;
                for (const QJsonValue& a : r["answers"].toArray()) {
                    QJsonObject answer = a.toObject();
                    if (answer.contains(QStringLiteral("text"))) answer[QStringLiteral("text")] = unseal(answer["text"].toString());
                    opened.append(answer);
                }

                // Who, and what they said beside when.
                const quint64 userId = r["userId"].toString().toULongLong();
                const QString name = nameOf(userId);
                const QDateTime at = QDateTime::fromMSecsSinceEpoch(r["at"].toInteger());
                const QString status = r["status"].toString();
                const char* key = status == QLatin1String("going") ? "label.calendarSaidGoing"
                                : status == QLatin1String("maybe") ? "label.calendarSaidMaybe" : "label.calendarSaidCant";
                // Pictures are found by username: a display name is anyone's to choose.
                const QString username = names->usernameForUserId(userId);
                rows.append({ name, username, names->avatarForName(username),
                              text(key) + QStringLiteral(" · ") + DateTimeFormat::instance().messageTimestamp(at.toLocalTime()), opened });
            }

            answersOffset_ += int(responses.size());
            answersMore_ = answersOffset_ < obj["total"].toInt();
            answersDialog_->addResponses(rows, obj["total"].toInt());
            break;
        }

        case MAGIC_EVENT_UPDATE:
            applyUpdate(obj);
            break;
        default:
            break;
    }
}

void CalendarController::showSpan(const QJsonObject& answer) {
    if (!calendarOpen() || answer["channelId"].toString() != channel_) return;

    // The open event stays known while its panel shows, wherever the view has moved.
    const std::optional<Event> open = events_.contains(open_.eventId) ? std::optional<Event>(events_.value(open_.eventId)) : std::nullopt;
    events_.clear();
    counts_.clear();
    mine_.clear();
    if (open) events_.insert(open_.eventId, *open);

    for (const QJsonValue& v : answer["events"].toArray()) {
        // No more than a channel holds: each is laid out per refresh.
        if (events_.size() >= events::kMaxEvents) break;
        const events::EventInfo info = events::EventInfo::fromJson(v.toObject());
        if (info.id == 0 || QString::number(info.channelId) != channel_ || info.endMs < info.startMs) continue;
        events_.insert(QString::number(info.id), Event{ info, synapsys::text::displayName(unseal(info.title), events::kMaxTitleChars) });
    }

    for (const QJsonValue& v : answer["rsvps"].toArray()) {
        if (counts_.size() >= events::kMaxEvents * 4) break;
        const QJsonObject c = v.toObject();
        counts_.insert(occurrenceKey(c["eventId"].toString(), c["occurrence"].toInteger()),
                       { c["going"].toInt(), c["maybe"].toInt(), c["cant"].toInt() });
    }

    for (const QJsonValue& v : answer["mine"].toArray()) {
        if (mine_.size() >= events::kMaxEvents * 4) break;
        const QJsonObject m = v.toObject();
        mine_.insert(occurrenceKey(m["eventId"].toString(), m["occurrence"].toInteger()), m["status"].toString());
    }

    // The event it was opened for, once its span is here.
    if (showChannel_ == channel_ && events_.contains(showEvent_)) {
        const QString event = showEvent_;
        const qint64 occurrence = showOccurrence_;
        showChannel_.clear();
        showEvent_.clear();
        openOccurrence(event, occurrence);
    }

    // What My calendar's copies of these events should know of them now.
    const QStringList asked = asked_.split(QLatin1Char('|'));
    if (asked.size() == 3) noteForCopies(asked.at(1).toLongLong(), asked.at(2).toLongLong());

    refreshView();
}

void CalendarController::applyUpdate(const QJsonObject& update) {
    const QString channelId = update["channelId"].toString();
    const QString change = update["change"].toString();
    const bool here = calendarOpen() && channelId == channel_;

    if (change == QLatin1String("event")) {
        const events::EventInfo info = events::EventInfo::fromJson(update["event"].toObject());
        const QString id = QString::number(info.id);
        if (info.id == 0 || QString::number(info.channelId) != channelId) return;

        // Its reminders follow its new times.
        if (reminderFor(id) >= 0) {
            dropTimers(channelId, id);
            checkRemindersSoon();
        }
        if (!here || (!events_.contains(id) && events_.size() >= events::kMaxEvents)) return;

        events_.insert(id, Event{ info, synapsys::text::displayName(unseal(info.title), events::kMaxTitleChars) });
        if (server_) {
            const QString server = server_().value("serverId").toString();
            network::PersonalCalendar::instance().noteServerEvent(server, id, network::PersonalCalendar::snapshotOf(info, events_.value(id).title));
        }
        refreshView();
        if (id != open_.eventId) return;

        // Open: its words may have changed too; an occurrence no longer there closes.
        if (!events::isOccurrence(info, open_.occurrence)) {
            openOccurrence(QString(), 0);
            return;
        }
        send(MAGIC_EVENT_GET, QJsonObject{ {"eventId", id}, {"occurrence", open_.occurrence} });
        return;
    }

    if (change == QLatin1String("deleted")) {
        const QString id = update["eventId"].toString();
        dropTimers(channelId, id);
        setReminder(channelId, id, -1);
        if (server_) network::PersonalCalendar::instance().noteServerGone(server_().value("serverId").toString(), id);
        if (!here) return;

        events_.remove(id);
        if (id == open_.eventId) openOccurrence(QString(), 0);
        refreshView();
        return;
    }

    if (change == QLatin1String("rsvp") && here) {
        const QString id = update["eventId"].toString();
        const qint64 occurrence = update["occurrence"].toInteger();
        const QString key = occurrenceKey(id, occurrence);
        const QString status = update["status"].toString();
        const QString userId = update["userId"].toString();
        counts_.insert(key, { update["going"].toInt(), update["maybe"].toInt(), update["cant"].toInt() });
        if (userId == QString::number(context_.session->user().userId())) {
            if (status.isEmpty()) mine_.remove(key);
            else mine_.insert(key, status);
        }

        // The open one: its counts, and who is going, without asking again.
        if (id == open_.eventId && occurrence == open_.occurrence) {
            open_.counts[0] = update["going"].toInt();
            open_.counts[1] = update["maybe"].toInt();
            open_.counts[2] = update["cant"].toInt();
            open_.going.removeAll(userId);
            if (status == QLatin1String("going") && open_.going.size() < events::kMaxNamed) open_.going.append(userId);
            if (userId == QString::number(context_.session->user().userId())) open_.mine = status;
            refreshPanel();
        }
        refreshView();
    }
}

// --- Drawing ----------------------------------------------------------------------

CalendarView::Occurrence CalendarController::occurrenceOf(const Event& e, qint64 start) const {
    CalendarView::Occurrence o;
    o.eventId = QString::number(e.info.id);
    o.start = start;
    o.end = start + std::max<qint64>(0, e.info.endMs - e.info.startMs);
    o.allDay = e.info.allDay;
    o.title = e.title;
    o.colour = QColor(lists::colourOf(e.info.colour));

    // A day-long one on its days where it was made; anything else on the days it covers here.
    const QTimeZone zone = e.info.allDay ? zoneOf(e.info) : QTimeZone::systemTimeZone();
    o.firstDay = QDateTime::fromMSecsSinceEpoch(o.start, zone).date();
    o.lastDay = o.end > o.start ? QDateTime::fromMSecsSinceEpoch(o.end - 1, zone).date() : o.firstDay;

    const QString key = occurrenceKey(o.eventId, start);
    o.going = counts_.value(key).value(0);
    o.mine = mine_.value(key);

    // The call it happens in, and the way in while it is near.
    o.place = callPlaceOf(e.info);
    if (!o.place.isEmpty()) {
        o.placeStreaming = context_.session->channelType(e.info.placeChannelId) == model::ChannelType::Streaming;
        o.joinOpen = joinOpen(o.start, o.end, QDateTime::currentMSecsSinceEpoch());
        o.mayJoin = voice_ && context_.session->canIn(e.info.placeChannelId, model::Connect);
    }
    return o;
}

void CalendarController::refreshView() {
    if (!context_.page || !calendarOpen()) return;

    const auto [from, to] = spanMs();
    QVector<CalendarView::Occurrence> items;
    for (const Event& e : std::as_const(events_))
        for (qint64 start : events::occurrences(e.info, from, to))
            items.append(occurrenceOf(e, start));

    CalendarView* view = context_.page->calendarView();
    view->setOccurrences(items, anchor_);
    view->setSelected(open_.eventId, open_.occurrence);
    view->showMessage(QString());
    refreshSoon(items);
    if (!tick_->isActive()) tick_->start();
}

void CalendarController::openOccurrence(const QString& eventId, qint64 occurrence) {
    if (!context_.page) return;

    if (eventId.isEmpty() || !calendarOpen()) {
        open_ = Open();
        if (context_.page->sidePanel() == panel_) context_.page->setSidePanel(nullptr);
        context_.page->calendarView()->setSelected(QString(), 0);
        return;
    }

    // What the views know now; the rest once the server says.
    if (eventId != open_.eventId || occurrence != open_.occurrence) {
        open_ = Open();
        open_.eventId = eventId;
        open_.occurrence = occurrence;
        const QVector<int> counts = counts_.value(occurrenceKey(eventId, occurrence));
        for (int i = 0; i < 3; ++i) open_.counts[i] = counts.value(i);
        open_.mine = mine_.value(occurrenceKey(eventId, occurrence));
    }
    context_.page->calendarView()->setSelected(eventId, occurrence);
    refreshPanel();
    context_.page->setSidePanel(panel_);
    send(MAGIC_EVENT_GET, QJsonObject{ {"eventId", eventId}, {"occurrence", occurrence} });
}

void CalendarController::refreshPanel() {
    if (!context_.page || !calendarOpen() || open_.eventId.isEmpty()) return;
    const auto it = events_.constFind(open_.eventId);
    if (it == events_.constEnd()) return;

    const Event& e = *it;
    const quint64 channel = channel_.toULongLong();
    const quint64 me = static_cast<quint64>(context_.session->user().userId());
    const events::EventText words = open_.loaded ? events::EventText::fromJson(
        QJsonDocument::fromJson(unseal(open_.content).toUtf8()).object()) : events::EventText{};

    EventPanel::Data d;
    d.when = whenText(e.info, open_.occurrence).toUpper();
    d.title = e.title;
    d.loading = !open_.loaded;
    d.description = words.description;
    d.maySaveCopy = network::PersonalCalendar::instance().isOpen();

    // By whom, where, and how often.
    QStringList byline{ text("label.calendarBy").arg(nameOf(e.info.organizerId)) };
    const QString call = callPlaceOf(e.info);
    if (e.info.placeChannelId != 0 && call.isEmpty()) {
        const QString place = context_.ui->getMessageModel()->nameForChannelId(e.info.placeChannelId);
        if (!place.isEmpty()) byline << text("label.calendarIn").arg(place);
    }
    if (!words.place.isEmpty()) byline << text("label.calendarAt").arg(words.place);
    switch (e.info.repeat) {
        case events::Repeat::Daily:    byline << text("label.calendarRepeatsDaily"); break;
        case events::Repeat::Weekly:   byline << text("label.calendarRepeatsWeekly"); break;
        case events::Repeat::Biweekly: byline << text("label.calendarRepeatsBiweekly"); break;
        case events::Repeat::Monthly:  byline << text("label.calendarRepeatsMonthly"); break;
        case events::Repeat::Yearly:   byline << text("label.calendarRepeatsYearly"); break;
        case events::Repeat::None:     break;
    }
    d.byline = byline.join(QStringLiteral(" · "));

    d.going = open_.counts[0];
    d.maybe = open_.counts[1];
    d.cant = open_.counts[2];
    d.mine = open_.mine;
    d.mayAnswer = context_.session->canIn(channel, model::SendMessages) && open_.loaded;

    // What it asks, as this account answered it.
    bool specOk = false;
    const cards::FormSpec spec = cards::FormSpec::fromJson(e.info.spec, &specOk);
    d.asks = specOk && !spec.questions.isEmpty();
    for (int q = 0; d.asks && q < spec.questions.size(); ++q) {
        const QString label = q < words.questions.questions.size() ? words.questions.questions[q].label : QString();
        QString said;
        for (const QJsonValue& v : std::as_const(open_.myAnswers)) {
            const QJsonObject a = v.toObject();
            if (a["q"].toInt(-1) != q) continue;

            if (a.contains(QStringLiteral("text"))) said = unseal(a["text"].toString());
            else if (a.contains(QStringLiteral("picks"))) {
                QStringList picked;
                const QStringList choices = q < words.questions.questions.size() ? words.questions.questions[q].choices : QStringList();
                for (const QJsonValue& p : a["picks"].toArray()) picked << choices.value(p.toInt(-1));
                picked.removeAll(QString());
                said = picked.join(QStringLiteral(", "));
            } else if (a.contains(QStringLiteral("number"))) said = QLocale().toString(a["number"].toDouble());
            else if (a.contains(QStringLiteral("date")))
                said = QLocale().toString(QDate::fromString(a["date"].toString(), Qt::ISODate), QLocale::LongFormat);
            else if (a.contains(QStringLiteral("scale"))) said = QString::number(a["scale"].toInt());
        }
        d.answers.append({ label, said });
    }

    // Who is going, the first few as circles.
    UiMessageModel* names = context_.ui->getMessageModel();
    for (const QString& id : std::as_const(open_.going)) {
        if (d.people.size() == kPeopleShown) break;
        const quint64 userId = id.toULongLong();
        const QString name = nameOf(userId);
        const QString username = names->usernameForUserId(userId);
        d.people.append({ name, username, names->avatarForName(username) });
    }
    d.moreGoing = std::max(0, open_.counts[0] - int(d.people.size()));

    d.reminder = reminderText(reminderFor(open_.eventId));
    d.mayChange = (e.info.organizerId == me && context_.session->canIn(channel, model::CreateEvents))
               || context_.session->canIn(channel, model::ManageEvents);
    d.mayReadAnswers = open_.mayReadAnswers;

    // Where, as a call with its way in; and how much its discussion has.
    d.place = call;
    if (!call.isEmpty()) {
        const qint64 end = open_.occurrence + std::max<qint64>(0, e.info.endMs - e.info.startMs);
        d.placeStreaming = context_.session->channelType(e.info.placeChannelId) == model::ChannelType::Streaming;
        d.joinOpen = joinOpen(open_.occurrence, end, QDateTime::currentMSecsSinceEpoch());
        d.mayJoin = voice_ && context_.session->canIn(e.info.placeChannelId, model::Connect);
    }
    d.replies = e.info.threadId != 0 ? std::max(0, open_.replies) : -1;
    panel_->setData(d);
}

QString CalendarController::whenText(const events::EventInfo& e, qint64 occurrence) const {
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

// --- Answering --------------------------------------------------------------------

void CalendarController::answer(const QString& status, bool askAgain) {
    if (!calendarOpen() || open_.eventId.isEmpty() || !open_.loaded) return;
    const auto it = events_.constFind(open_.eventId);
    if (it == events_.constEnd() || !context_.session->canIn(channel_.toULongLong(), model::SendMessages)) return;

    const QString eventId = open_.eventId;
    const qint64 occurrence = open_.occurrence;
    QJsonObject request{ {"eventId", eventId}, {"occurrence", occurrence}, {"status", status} };

    // Not going, or taking it back: nothing to ask.
    const bool coming = status == QLatin1String("going") || status == QLatin1String("maybe");
    bool specOk = false;
    const cards::FormSpec spec = cards::FormSpec::fromJson(it->info.spec, &specOk);
    if (!coming || !specOk || spec.questions.isEmpty()) {
        send(MAGIC_EVENT_RSVP, request);
        return;
    }

    // Going after maybe, or the other way: what was answered stands.
    const bool answered = open_.mine == QLatin1String("going") || open_.mine == QLatin1String("maybe");
    if (answered && !askAgain) {
        request["answers"] = open_.myAnswers;
        send(MAGIC_EVENT_RSVP, request);
        return;
    }

    // What it asks, first: written answers opened to change, and sealed again to send.
    const events::EventText words = events::EventText::fromJson(QJsonDocument::fromJson(unseal(open_.content).toUtf8()).object());
    cards::FormText form = words.questions;
    form.title = it->title;
    form.description.clear();
    QJsonArray given;
    for (const QJsonValue& v : std::as_const(open_.myAnswers)) {
        QJsonObject a = v.toObject();
        if (a.contains(QStringLiteral("text"))) a[QStringLiteral("text")] = unseal(a["text"].toString());
        given.append(a);
    }

    auto* dialog = new FormFillDialog(form, spec, given);
    const QString channelId = channel_;
    connect(dialog, &QDialog::accepted, this, [this, dialog, request, channelId]() mutable {
        QJsonArray answers;
        for (const QJsonValue& v : dialog->answers()) {
            QJsonObject a = v.toObject();
            if (a.contains(QStringLiteral("text"))) {
                const QString sealed = seal(a["text"].toString(), channelId);
                if (sealed.isEmpty()) return;
                a[QStringLiteral("text")] = sealed;
            }
            answers.append(a);
        }
        request["answers"] = answers;
        send(MAGIC_EVENT_RSVP, request);
    });
    synapsys::ui::Overlay::open(dialog, context_.page->window());
}

void CalendarController::readAnswers() {
    if (!calendarOpen() || open_.eventId.isEmpty() || !open_.loaded || !open_.mayReadAnswers) return;
    const auto it = events_.constFind(open_.eventId);
    if (it == events_.constEnd()) return;

    bool specOk = false;
    const cards::FormSpec spec = cards::FormSpec::fromJson(it->info.spec, &specOk);
    if (!specOk || spec.questions.isEmpty()) return;

    const events::EventText words = events::EventText::fromJson(QJsonDocument::fromJson(unseal(open_.content).toUtf8()).object());
    cards::FormText form = words.questions;
    form.title = it->title;
    form.description.clear();

    if (answersDialog_) answersDialog_->close();
    auto* dialog = new FormAnswersDialog(form, spec);
    answersDialog_ = dialog;
    answersOffset_ = 0;
    answersMore_ = false;
    const QString eventId = open_.eventId;
    const qint64 occurrence = open_.occurrence;
    connect(dialog, &FormAnswersDialog::moreWanted, this, [this, eventId, occurrence] {
        if (!answersMore_ || eventId != open_.eventId || occurrence != open_.occurrence) return;
        answersMore_ = false;   // until this page is here
        send(MAGIC_EVENT_ANSWERS, QJsonObject{ {"eventId", eventId}, {"occurrence", occurrence}, {"offset", answersOffset_} });
    });
    synapsys::ui::Overlay::open(dialog, context_.page->window());
    send(MAGIC_EVENT_ANSWERS, QJsonObject{ {"eventId", eventId}, {"occurrence", occurrence}, {"offset", 0} });
}

// --- Writing events ----------------------------------------------------------------

namespace {
    /** @brief Fills a request with an event as written: sealed words, times as instants, and the rest. */
    bool fillRequest(QJsonObject& request, const EventDialog::Values& v, const QString& zoneId,
                     const std::function<QString(const QString&)>& seal) {
        events::EventText words;
        words.description = v.description;
        words.place = v.place;
        words.questions = v.questions;
        words.questions.title.clear();
        words.questions.description.clear();

        const QString title = seal(v.title);
        const QString content = seal(QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact)));
        if (title.isEmpty() || content.isEmpty()) return false;
        if (title.size() > events::kMaxSealedTitle || content.size() > events::kMaxSealedContent) return false;

        // A day-long one from midnight to midnight where it is made; anything else as the instants written.
        const QTimeZone zone(zoneId.toUtf8());
        const qint64 start = v.allDay ? QDateTime(v.start.date(), QTime(0, 0), zone).toMSecsSinceEpoch() : v.start.toMSecsSinceEpoch();
        const qint64 end = v.allDay ? QDateTime(v.end.date(), QTime(0, 0), zone).toMSecsSinceEpoch() : v.end.toMSecsSinceEpoch();

        request["title"] = title;
        request["content"] = content;
        request["start"] = start;
        request["end"] = end;
        request["allDay"] = v.allDay;
        request["repeat"] = events::repeatKey(v.repeat);
        request["zone"] = zoneId;
        request["colour"] = v.colour;
        if (v.repeat != events::Repeat::None && v.until.isValid())
            request["until"] = std::max(start, QDateTime(v.until.addDays(1), QTime(0, 0), zone).toMSecsSinceEpoch() - 1);
        if (v.placeChannelId != 0) request["placeChannelId"] = QString::number(v.placeChannelId);
        if (v.placeChannelId != 0 && v.placeRoomId != 0) request["placeRoomId"] = QString::number(v.placeRoomId);
        if (!v.spec.questions.isEmpty()) request["spec"] = v.spec.toJson();
        return true;
    }
}

void CalendarController::newEvent(const QDate& day, const QTime& time) {
    if (!calendarOpen() || !context_.session->canIn(channel_.toULongLong(), model::CreateEvents) || import_.running) return;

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
    openNewEvent(channel_, start);
}

void CalendarController::newEventIn(quint64 channelId, const QString& title, const QDateTime& start, const QDateTime& end) {
    if (!context_.page || context_.session->channelType(channelId) != model::ChannelType::Calendar || context_.session->threadParent(channelId) != 0
        || !context_.session->canIn(channelId, model::CreateEvents) || import_.running)
        return;

    EventDialog::Values values;
    values.title = title.simplified().left(events::kMaxTitleChars);
    values.start = start;
    values.end = end;
    openNewEvent(QString::number(channelId), values);
}

EventDialog::Choices CalendarController::placeChoices() const {
    EventDialog::Choices choices;
    UiMessageModel* names = context_.ui->getMessageModel();
    for (quint64 id : context_.session->channelIds()) {
        if (context_.session->threadParent(id) != 0 || !context_.session->canIn(id, model::ViewChannel)) continue;
        const QString name = names->nameForChannelId(id);
        if (name.isEmpty()) continue;
        choices.places.append({ id, name });

        // A voice channel's permanent rooms, as known; asked for once, the dialog told when they come.
        if (context_.session->channelType(id) != model::ChannelType::Voice || !voice_) continue;
        choices.voice.insert(id);
        voice_->requestRooms(id);
        QVector<QPair<quint64, QString>> rooms;
        for (const VoiceRoomInfo& r : voice_->setup(id).rooms)
            if (!r.temporary) rooms.append({ r.id, r.name });
        choices.rooms.insert(id, rooms);
    }
    return choices;
}

void CalendarController::openNewEvent(const QString& channelId, const EventDialog::Values& start) {
    auto* dialog = new EventDialog(placeChoices(), start, false);
    dialog_ = dialog;
    connect(dialog, &QDialog::accepted, this, [this, dialog, channelId] {
        QJsonObject request{ {"channelId", channelId} };
        const QString zone = QString::fromUtf8(QTimeZone::systemTimeZoneId());
        if (!fillRequest(request, dialog->values(), events::isZone(zone) ? zone : QStringLiteral("UTC"),
                         [this, channelId](const QString& plain) { return seal(plain, channelId); })) {
            context_.prompts->warn(text("messageBox.calendarFailed.title"), context_.messages->getErrorMessage(QStringLiteral("ACTION_FAILED")));
            return;
        }
        send(MAGIC_EVENT_CREATE, request);
    });
    synapsys::ui::Overlay::open(dialog, context_.page->window());
}

void CalendarController::editOpen() {
    if (!calendarOpen() || open_.eventId.isEmpty() || !open_.loaded) return;
    const auto it = events_.constFind(open_.eventId);
    if (it == events_.constEnd()) return;

    // As it is, its times in this device's time; a day-long one on its days.
    const events::EventInfo info = it->info;
    const events::EventText words = events::EventText::fromJson(QJsonDocument::fromJson(unseal(open_.content).toUtf8()).object());
    const QTimeZone zone = zoneOf(info);

    EventDialog::Values was;
    was.title = it->title;
    was.description = words.description;
    was.place = words.place;
    was.placeChannelId = info.placeChannelId;
    was.placeRoomId = info.placeRoomId;
    was.allDay = info.allDay;
    if (info.allDay) {
        was.start = QDateTime(QDateTime::fromMSecsSinceEpoch(info.startMs, zone).date(), QTime(0, 0));
        was.end = QDateTime(QDateTime::fromMSecsSinceEpoch(std::max(info.startMs, info.endMs - 1), zone).date().addDays(1), QTime(0, 0));
    } else {
        was.start = QDateTime::fromMSecsSinceEpoch(info.startMs);
        was.end = QDateTime::fromMSecsSinceEpoch(info.endMs);
    }
    was.repeat = info.repeat;
    if (info.untilMs > 0) was.until = QDateTime::fromMSecsSinceEpoch(info.untilMs, zone).date();
    was.colour = info.colour;

    bool specOk = false;
    was.spec = cards::FormSpec::fromJson(info.spec, &specOk);
    if (!specOk) was.spec = cards::FormSpec{};
    was.questions = words.questions;

    auto* dialog = new EventDialog(placeChoices(), was, true);
    dialog_ = dialog;
    const QString eventId = open_.eventId;
    const QString channelId = channel_;
    const QString zoneId = events::isZone(info.zone) ? info.zone : QStringLiteral("UTC");
    connect(dialog, &QDialog::accepted, this, [this, dialog, eventId, channelId, zoneId] {
        QJsonObject request{ {"eventId", eventId} };
        if (!fillRequest(request, dialog->values(), zoneId, [this, channelId](const QString& plain) { return seal(plain, channelId); })) {
            context_.prompts->warn(text("messageBox.calendarFailed.title"), context_.messages->getErrorMessage(QStringLiteral("ACTION_FAILED")));
            return;
        }

        send(MAGIC_EVENT_EDIT, request);
    });

    synapsys::ui::Overlay::open(dialog, context_.page->window());
}

void CalendarController::showDayMenu(const QDate& day, const QTime& time, const QPoint& at) {
    if (!calendarOpen() || !context_.page || !day.isValid() || !context_.session->canIn(channel_.toULongLong(), model::CreateEvents) || import_.running) return;

    QMenu menu(context_.page);
    QAction* create = menu.addAction(text("action.calendarNewEvent"));
    const QString channelId = channel_;

    // For the calendar it was opened in: another may be open by the time it closes.
    if (menu.exec(at) == create && calendarOpen() && channel_ == channelId) newEvent(day, time);
}

void CalendarController::showEventMenu(const QString& eventId, qint64 occurrence, const QPoint& at) {
    if (!calendarOpen() || !context_.page) return;

    const auto it = events_.constFind(eventId);
    if (it == events_.constEnd()) return;

    // A copy into My calendar for anyone; changing it only for whoever may.
    const quint64 channel = channel_.toULongLong();
    const bool mayChange = (it->info.organizerId == static_cast<quint64>(context_.session->user().userId()) && context_.session->canIn(channel, model::CreateEvents))
                        || context_.session->canIn(channel, model::ManageEvents);
    const bool maySave = network::PersonalCalendar::instance().isOpen();
    if (!mayChange && !maySave) return;

    // What is pointed at is what the panel shows, and what the two are for.
    openOccurrence(eventId, occurrence);

    QMenu menu(context_.page);
    QAction* save = maySave ? menu.addAction(text("action.calendarSaveCopy")) : nullptr;
    if (save && mayChange) menu.addSeparator();
    QAction* edit = mayChange ? menu.addAction(text("action.calendarEdit")) : nullptr;
    QAction* remove = mayChange ? menu.addAction(text("action.calendarDelete")) : nullptr;
    QAction* picked = menu.exec(at);

    // For the one it was opened for: another may be open by the time it closes.
    if (!picked || !calendarOpen() || open_.eventId != eventId) return;

    if (picked == save) {
        saveCopy(eventId);
    } else if (picked == remove) {
        deleteOpen();
    } else if (picked == edit) {
        if (open_.loaded) editOpen();
        else editWhenLoaded_ = eventId;
    }
}

void CalendarController::deleteOpen() {
    if (!calendarOpen() || open_.eventId.isEmpty()) return;
    const auto it = events_.constFind(open_.eventId);
    if (it == events_.constEnd()) return;

    const bool repeats = it->info.repeat != events::Repeat::None;
    synapsys::ui::askToConfirm(context_.page->window(), text("dialog.calendarDelete.title"),
                               text(repeats ? "label.calendarDeleteSeries" : "label.calendarDeleteBody").arg(it->title),
                               [this, id = open_.eventId] { send(MAGIC_EVENT_DELETE, QJsonObject{ {"eventId", id} }); });
}

void CalendarController::openEvent(const QString& channelId, const QString& eventId, qint64 occurrence) {
    showChannel_ = channelId;
    showEvent_ = eventId;
    showOccurrence_ = occurrence;

    // Already open: to its month.
    if (calendarOpen() && channel_ == channelId) {
        anchor_ = QDateTime::fromMSecsSinceEpoch(occurrence).date();
        refreshBar();
        requestSpan();
    }
}

void CalendarController::noteForCopies(qint64 fromMs, qint64 toMs) {
    if (!server_ || !network::PersonalCalendar::instance().isOpen()) return;
    const QString server = server_().value("serverId").toString();
    if (server.isEmpty()) return;

    auto& calendar = network::PersonalCalendar::instance();
    QSet<QString> shown;
    for (auto it = events_.cbegin(); it != events_.cend(); ++it) {
        shown.insert(it.key());
        calendar.noteServerEvent(server, it.key(), network::PersonalCalendar::snapshotOf(it->info, it->title));
    }
    calendar.noteServerSpan(server, channel_, fromMs, toMs, shown);
}

void CalendarController::saveCopy(const QString& eventId) {
    auto& calendar = network::PersonalCalendar::instance();
    if (!calendarOpen() || !calendar.isOpen() || eventId.isEmpty()) return;
    const auto it = events_.constFind(eventId);
    if (it == events_.constEnd()) return;

    // Its words are in its details: once they are here.
    if (open_.eventId != eventId || !open_.loaded) {
        saveWhenLoaded_ = eventId;
        if (open_.eventId != eventId) openOccurrence(eventId, it->info.startMs);
        return;
    }

    // Only for a saved server: a copy is followed by its server and event, and found again by them.
    const QJsonObject server = server_ ? server_() : QJsonObject();
    const QString serverId = server.value("serverId").toString();
    if (serverId.isEmpty()) return;
    if (calendar.savedFrom(serverId, eventId)) {
        context_.page->channelBar()->setNote(text("label.alreadyInMyCalendar"));
        QTimer::singleShot(3000, this, [this] { if (context_.page && calendarOpen()) context_.page->channelBar()->setNote(QString()); });
        return;
    }

    // As it is now, with where it came from; nobody's answers.
    const events::EventText words = events::EventText::fromJson(QJsonDocument::fromJson(unseal(open_.content).toUtf8()).object());
    network::PersonalCalendar::Event copy;
    copy.title = it->title;
    copy.description = words.description;
    copy.place = words.place;
    if (copy.place.isEmpty() && it->info.placeChannelId != 0)
        copy.place = context_.ui->getMessageModel()->nameForChannelId(it->info.placeChannelId);
    copy.startMs = it->info.startMs;
    copy.endMs = it->info.endMs;
    copy.allDay = it->info.allDay;
    copy.repeat = it->info.repeat;
    copy.untilMs = it->info.untilMs;
    copy.zone = it->info.zone;
    copy.colour = it->info.colour;
    // No reminder of its own unless one is set: the channel's, if there is one, already reminds.
    copy.reminder = -1;
    copy.source = QJsonObject{
        { "kind", "server" }, { "server", server.value("server").toString() }, { "serverId", serverId },
        { "serverIcon", server.value("serverIcon").toString() }, { "channelId", channel_ },
        { "channel", context_.ui->getMessageModel()->nameForChannelId(channel_.toULongLong()) },
        { "eventId", eventId }, { "organiser", nameOf(it->info.organizerId) },
        { "savedMs", QString::number(QDateTime::currentMSecsSinceEpoch()) },
        { "snap", network::PersonalCalendar::snapshotOf(it->info, it->title) } };

    const network::PersonalCalendar::Result result = calendar.add(copy);
    if (result == network::PersonalCalendar::Result::Full) {
        context_.prompts->warn(text("messageBox.calendarFailed.title"), text("label.myCalendarFull").arg(network::PersonalCalendar::kMaxEvents));
        return;
    }
    if (result != network::PersonalCalendar::Result::Ok) {
        context_.prompts->warn(text("messageBox.calendarFailed.title"), text("label.myCalendarNotSaved"));
        return;
    }
    context_.page->channelBar()->setNote(text("label.savedToMyCalendar"));
    QTimer::singleShot(3000, this, [this] { if (context_.page && calendarOpen()) context_.page->channelBar()->setNote(QString()); });
}

void CalendarController::exportOpen() {
    if (!calendarOpen() || open_.eventId.isEmpty() || !open_.loaded) return;
    const auto it = events_.constFind(open_.eventId);
    if (it == events_.constEnd()) return;

    const events::EventText words = events::EventText::fromJson(QJsonDocument::fromJson(unseal(open_.content).toUtf8()).object());
    utils::ics::Event file;
    file.uid = QStringLiteral("event-%1@synapsys").arg(it->info.id);
    file.title = it->title;
    file.description = words.description;
    file.location = words.place;
    if (file.location.isEmpty() && it->info.placeChannelId != 0)
        file.location = context_.ui->getMessageModel()->nameForChannelId(it->info.placeChannelId);
    file.startMs = it->info.startMs;
    file.endMs = it->info.endMs;
    file.allDay = it->info.allDay;
    file.zone = zoneOf(it->info).id();
    file.repeat = it->info.repeat;
    file.untilMs = it->info.untilMs;

    // Named after it, where documents go; nothing in its name a file system would mind.
    QString name = it->title;
    name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1f]")), QStringLiteral("_"));
    name = name.simplified().left(80);
    if (name.isEmpty()) name = QStringLiteral("event");
    const QString start = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath(name + QStringLiteral(".ics"));
    const QString path = QFileDialog::getSaveFileName(context_.page->window(), text("dialog.calendarExport.title"), start,
                                                      text("dialog.calendarExport.filter") + QStringLiteral(" (*.ics)"));
    if (path.isEmpty()) return;

    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(utils::ics::write(file)) < 0 || !out.commit())
        context_.prompts->warn(text("messageBox.calendarFailed.title"), text("label.calendarExportFailed").arg(out.errorString()));
}

// --- Importing a calendar file -----------------------------------------------------

namespace {
    /** @brief The longest a look at the events already in the calendar is waited for. */
    constexpr int kProbeWaitMs = 6000;

    /** @brief The pause between one event made and the next: the server holds writes to a few a second. */
    constexpr int kImportPaceMs = 400;

    /** @brief Looks at the calendar for the file's dates: windows under the longest one listing takes, so many at most. */
    constexpr int kMostProbes = 8;
    constexpr qint64 kProbeSpanMs = 60ll * 24 * 3600 * 1000;

    /** @brief Failed events named in the report, and refusals for asking too often waited out for one event. */
    constexpr int kMostFailuresShown = 5;
    constexpr int kMostRateRetries = 5;

    /** @return The zone events are written in when the file named none: this device's. */
    QString deviceZone() {
        const QString zone = QString::fromUtf8(QTimeZone::systemTimeZoneId());
        return events::isZone(zone) ? zone : QStringLiteral("UTC");
    }

    /** @return How an event is told apart from another: its title, whatever the case, and when it starts. */
    QString sameness(const QString& title, qint64 startMs) {
        return title.simplified().toLower() + QLatin1Char('|') + QString::number(startMs);
    }

    /** @return The instant an imported event starts, as it is written when made. */
    qint64 startOf(const utils::ics::Imported& e) {
        if (e.allDay) return QDateTime(e.start.date(), QTime(0, 0), QTimeZone(deviceZone().toUtf8())).toMSecsSinceEpoch();
        return e.start.toMSecsSinceEpoch();
    }
}

EventDialog::Values CalendarController::valuesOf(const utils::ics::Imported& e) const {
    EventDialog::Values v;
    v.title = e.title.isEmpty() ? text("label.icsUntitled") : e.title;
    v.description = e.description;
    v.place = e.location;
    v.start = e.start;
    v.end = e.end;
    v.allDay = e.allDay;
    v.repeat = e.repeat;
    v.until = e.until;
    v.colour = import_.colour;
    return v;
}

void CalendarController::importFile() {
    if (!calendarOpen() || !context_.session->canIn(channel_.toULongLong(), model::CreateEvents) || import_.probing || import_.running) return;

    const QString start = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString path = QFileDialog::getOpenFileName(context_.page->window(), text("dialog.calendarImport.title"), start,
                                                      text("dialog.calendarExport.filter") + QStringLiteral(" (*.ics *.ical);;")
                                                      + text("dialog.calendarImport.allFiles") + QStringLiteral(" (*)"));
    if (!path.isEmpty()) importPath(path);
}

void CalendarController::importPath(const QString& path) {
    if (!calendarOpen() || !context_.session->canIn(channel_.toULongLong(), model::CreateEvents) || import_.probing || import_.running) return;
    if (!context_.socket->isConnected()) {
        context_.prompts->warn(text("messageBox.calendarFailed.title"), context_.messages->getErrorMessage(QStringLiteral("ACTION_FAILED")));
        return;
    }

    // Looked at before it is read: a file past the limit is never taken into memory.
    const QFileInfo info(path);
    if (!info.isFile() || info.size() > utils::ics::kMaxFileBytes) {
        context_.prompts->warn(text("messageBox.calendarFailed.title"), text("label.icsTooLarge").arg(utils::ics::kMaxFileBytes / 1024));
        return;
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        context_.prompts->warn(text("messageBox.calendarFailed.title"), text("label.icsUnreadable").arg(file.errorString()));
        return;
    }
    const QByteArray bytes = file.read(utils::ics::kMaxFileBytes + 1);
    file.close();

    const utils::ics::Parsed parsed = utils::ics::read(bytes);
    if (parsed.problem == utils::ics::Parsed::Problem::TooLarge) {
        context_.prompts->warn(text("messageBox.calendarFailed.title"), text("label.icsTooLarge").arg(utils::ics::kMaxFileBytes / 1024));
        return;
    }
    if (parsed.problem == utils::ics::Parsed::Problem::NotACalendar) {
        context_.prompts->warn(text("messageBox.calendarFailed.title"), text("label.icsNotACalendar"));
        return;
    }

    // What is not offered, in words.
    QStringList left;
    if (parsed.cancelled > 0) left << text("label.icsCancelled").arg(parsed.cancelled);
    if (parsed.changedOccurrences > 0) left << text("label.icsChanged").arg(parsed.changedOccurrences);
    if (parsed.invalid > 0) left << text("label.icsInvalid").arg(parsed.invalid);
    if (parsed.beyondLimit > 0) left << text("label.icsBeyondLimit").arg(utils::ics::kMaxImported).arg(parsed.beyondLimit);

    if (parsed.events.isEmpty()) {
        context_.prompts->warn(text("messageBox.calendarFailed.title"),
                       left.isEmpty() ? text("label.icsNothing") : text("label.icsNothingLeftOut").arg(left.join(QStringLiteral(", "))));
        return;
    }

    import_ = Import();
    import_.channel = channel_;

    // The colour picked last time, on this device.
    import_.colour = std::clamp(QSettings().value(QStringLiteral("calendar/importColour"), 1).toInt(), 0, model::lists::kColours - 1);
    import_.fileName = info.fileName();
    import_.events = parsed.events;
    import_.leftOut = left.isEmpty() ? QString() : text("label.icsLeftOut").arg(left.join(QStringLiteral(", ")));

    // The events already in the calendar on the days the file has, so none is made twice: a look at each stretch of two months.
    QVector<qint64> starts;
    for (const utils::ics::Imported& e : std::as_const(import_.events)) starts.append(startOf(e));
    std::sort(starts.begin(), starts.end());

    qint64 reaches = -1;
    for (qint64 at : std::as_const(starts)) {
        if (at < reaches || import_.pending.size() >= kMostProbes) continue;

        const qint64 from = std::max<qint64>(0, at - 24ll * 3600 * 1000);
        const qint64 to = from + kProbeSpanMs;
        reaches = to;

        const QString key = import_.channel + QLatin1Char('|') + QString::number(from) + QLatin1Char('|') + QString::number(to);
        import_.pending.insert(key);
        send(MAGIC_EVENT_LIST, QJsonObject{ {"channelId", import_.channel}, {"from", from}, {"to", to} });
    }

    import_.probing = true;
    context_.page->channelBar()->secondaryButton()->setEnabled(false);
    importTimer_->start(kProbeWaitMs);
}

void CalendarController::probeAnswered(const QJsonObject& answer) {
    const QString key = answer["channelId"].toString() + QLatin1Char('|') + QString::number(answer["from"].toInteger())
                      + QLatin1Char('|') + QString::number(answer["to"].toInteger());
    if (!import_.pending.remove(key)) return;

    // Each by its title and its start: a repeating event is where it first starts.
    for (const QJsonValue& v : answer["events"].toArray()) {
        const events::EventInfo info = events::EventInfo::fromJson(v.toObject());
        const QString title = synapsys::text::displayName(unseal(info.title, import_.channel), events::kMaxTitleChars);
        if (!title.isEmpty() && import_.existing.size() < 20000) import_.existing.insert(sameness(title, info.startMs));
    }

    if (import_.pending.isEmpty()) showImport();
}

void CalendarController::showImport() {
    if (!import_.probing) return;
    import_.probing = false;
    importTimer_->stop();
    import_.pending.clear();

    // The calendar moved away from while the file was looked at: nothing is made anywhere else.
    if (!context_.page || !calendarOpen() || import_.channel != channel_) {
        import_ = Import();
        placeChanged();
        return;
    }

    QVector<IcsImportDialog::Row> rows;
    for (const utils::ics::Imported& e : std::as_const(import_.events)) {
        const EventDialog::Values v = valuesOf(e);
        IcsImportDialog::Row row;
        row.title = v.title;

        // When, as an event's panel says it, and how it repeats.
        events::EventInfo shown;
        shown.startMs = startOf(e);
        shown.endMs = e.allDay ? QDateTime(e.end.date(), QTime(0, 0), QTimeZone(deviceZone().toUtf8())).toMSecsSinceEpoch()
                               : e.end.toMSecsSinceEpoch();
        shown.allDay = e.allDay;
        shown.zone = deviceZone();
        row.when = whenText(shown, shown.startMs);
        switch (e.repeat) {
            case events::Repeat::Daily:    row.when += QStringLiteral(" · ") + text("label.calendarRepeatsDaily"); break;
            case events::Repeat::Weekly:   row.when += QStringLiteral(" · ") + text("label.calendarRepeatsWeekly"); break;
            case events::Repeat::Biweekly: row.when += QStringLiteral(" · ") + text("label.calendarRepeatsBiweekly"); break;
            case events::Repeat::Monthly:  row.when += QStringLiteral(" · ") + text("label.calendarRepeatsMonthly"); break;
            case events::Repeat::Yearly:   row.when += QStringLiteral(" · ") + text("label.calendarRepeatsYearly"); break;
            case events::Repeat::None:     break;
        }
        if (e.repeat != events::Repeat::None && e.until.isValid())
            row.when += QLatin1Char(' ') + text("label.icsUntil").arg(DateTimeFormat::instance().formatDate(e.until));

        // What is amiss: already there, or something the file had that is not kept.
        QStringList notes;
        const bool already = import_.existing.contains(sameness(v.title, startOf(e)));
        if (already) notes << text("label.icsAlready");
        if (e.notes & utils::ics::NoteRepeatDropped) notes << text("label.icsNoteRepeat");
        if (e.notes & utils::ics::NoteDatesLeftOut) notes << text("label.icsNoteDates");
        if (e.notes & utils::ics::NoteZoneUnknown) notes << text("label.icsNoteZone");
        if (e.notes & utils::ics::NoteTextCut) notes << text("label.icsNoteCut");
        if (e.notes & utils::ics::NoteNoEnd) notes << text("label.icsNoteNoEnd");
        row.note = notes.join(QStringLiteral(" · "));
        row.checked = !already;
        rows.append(row);
    }

    auto* dialog = new IcsImportDialog(import_.fileName, rows, import_.leftOut, import_.colour);
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
        const QVector<int> picked = dialog->picked();
        if (picked.isEmpty() || import_.running || !calendarOpen() || import_.channel != channel_) {
            import_ = Import();
            placeChanged();
            return;
        }

        import_.colour = dialog->colour();
        QSettings().setValue(QStringLiteral("calendar/importColour"), import_.colour);
        import_.queue = picked;
        import_.next = 0;
        import_.running = true;
        importStep();
        placeChanged();
    });
    connect(dialog, &QDialog::rejected, this, [this] {
        if (import_.running) return;
        import_ = Import();
        placeChanged();
    });
    synapsys::ui::Overlay::open(dialog, context_.page->window());
}

void CalendarController::importStep() {
    if (!import_.running) return;
    import_.waiting = false;

    if (import_.next >= import_.queue.size()) {
        finishImport(QString());
        return;
    }
    if (!context_.socket->isConnected()) {
        finishImport(text("label.icsConnectionLost"));
        return;
    }

    const int index = import_.queue.at(import_.next);
    if (index < 0 || index >= import_.events.size()) {
        ++import_.next;
        ++import_.failed;
        importStep();
        return;
    }

    // Sealed for the calendar the file was read for, whichever is open now.
    const utils::ics::Imported& e = import_.events.at(index);
    const QString zone = events::isZone(e.zone) ? e.zone : deviceZone();
    QJsonObject request{ {"channelId", import_.channel} };
    if (!fillRequest(request, valuesOf(e), zone, [this](const QString& plain) { return seal(plain, import_.channel); })) {
        import_.failures.append(valuesOf(e).title + QStringLiteral(": ") + text("label.icsNotMade"));
        ++import_.failed;
        ++import_.next;
        importTimer_->start(kImportPaceMs);
        return;
    }

    import_.waiting = true;
    if (calendarOpen() && import_.channel == channel_)
        context_.page->channelBar()->setNote(text("label.icsProgress").arg(import_.next + 1).arg(import_.queue.size()));
    send(MAGIC_EVENT_CREATE, request);
}

void CalendarController::importAnswered(const QJsonObject& answer) {
    import_.waiting = false;
    const bool ok = answer["status"].toString() == QLatin1String("success");
    const QString code = answer["error"].toString();

    if (ok) {
        ++import_.done;
        ++import_.next;
        import_.rateRetries = 0;
        importTimer_->start(kImportPaceMs);
        return;
    }

    // Asked too often: waited out, the same event sent again; not for ever.
    if (code == QLatin1String("RATE_LIMITED")) {
        if (++import_.rateRetries > kMostRateRetries) {
            finishImport(context_.messages->getErrorMessage(code));
            return;
        }
        importTimer_->start(std::clamp(answer["retryAfterSeconds"].toInt(), 1, 60) * 1000);
        return;
    }

    // What no later event could do better: the import ends.
    if (code == QLatin1String("FORBIDDEN") || code == QLatin1String("CHANNEL_NOT_FOUND") || code == QLatin1String("EVENT_LIMIT")) {
        finishImport(context_.messages->getErrorMessage(code));
        return;
    }

    // This one, and on to the next.
    const int index = import_.next < import_.queue.size() ? import_.queue.at(import_.next) : -1;
    if (import_.failures.size() < kMostFailuresShown && index >= 0 && index < import_.events.size())
        import_.failures.append(valuesOf(import_.events.at(index)).title + QStringLiteral(": ") + context_.messages->getErrorMessage(code));
    ++import_.failed;
    ++import_.next;
    import_.rateRetries = 0;
    importTimer_->start(kImportPaceMs);
}

void CalendarController::finishImport(const QString& stoppedBecause) {
    importTimer_->stop();
    const int done = import_.done;
    const int asked = import_.queue.size();
    const QStringList failures = import_.failures;
    const bool problem = import_.failed > 0 || !stoppedBecause.isEmpty();
    const QString channel = import_.channel;
    import_ = Import();

    if (context_.page && calendarOpen() && channel == channel_) context_.page->channelBar()->setNote(QString());
    placeChanged();

    if (!problem) {
        // Said where it was done, for a while.
        if (context_.page && calendarOpen() && channel == channel_) {
            context_.page->channelBar()->setNote(text("label.icsImported").arg(done));
            QTimer::singleShot(6000, this, [this, channel] {
                if (context_.page && calendarOpen() && channel == channel_) context_.page->channelBar()->setNote(QString());
            });
        }
        return;
    }

    QStringList lines{ text("label.icsReport").arg(done).arg(asked) };
    if (!stoppedBecause.isEmpty()) lines << stoppedBecause;
    lines << failures;
    context_.prompts->warn(text("messageBox.calendarFailed.title"), lines.join(QLatin1Char('\n')));
}

// --- Reminders ---------------------------------------------------------------------

QString CalendarController::remindersGroup() const {
    const QString server = network::LocalVault::serverTag(context_.socket->currentServerIdentityKey());
    const qint64 userId = context_.session->user().userId();
    if (server.isEmpty() || userId == 0) return QString();
    return QStringLiteral("calendar/reminders/%1/%2").arg(server, QString::number(userId));
}

int CalendarController::reminderFor(const QString& eventId) const {
    const QString group = remindersGroup();
    if (group.isEmpty() || eventId.isEmpty()) return -1;

    // "channelId:minutes", as setReminder() writes it.
    const QString value = QSettings().value(group + QLatin1Char('/') + eventId).toString();
    const int minutes = value.section(QLatin1Char(':'), 1, 1).toInt();
    for (int choice : kReminderChoices)
        if (choice == minutes) return minutes;
    return -1;
}

void CalendarController::setReminder(const QString& channelId, const QString& eventId, int minutes) {
    const QString group = remindersGroup();
    if (group.isEmpty() || eventId.isEmpty() || eventId.toULongLong() == 0) return;

    QSettings settings;
    const QString key = group + QLatin1Char('/') + eventId;
    if (minutes < 0) settings.remove(key);
    else settings.setValue(key, channelId + QLatin1Char(':') + QString::number(minutes));
}

QString CalendarController::reminderText(int minutes) {
    switch (minutes) {
        case 15:   return text("label.calendarReminder15");
        case 60:   return text("label.calendarReminder60");
        case 1440: return text("label.calendarReminder1440");
        default:   return text("label.calendarNoReminder");
    }
}

void CalendarController::pickReminder(const QPoint& at) {
    if (!calendarOpen() || open_.eventId.isEmpty() || !context_.page) return;

    const int now = reminderFor(open_.eventId);
    QMenu menu(context_.page);
    auto choice = [&](int minutes) {
        QAction* a = menu.addAction(minutes < 0 ? text("action.calendarNoReminder") : reminderText(minutes));
        a->setCheckable(true);
        a->setChecked(minutes == now);
        a->setData(minutes);
    };
    choice(-1);
    for (int minutes : kReminderChoices) choice(minutes);

    // For the event it was opened for: another may be open by the time it closes.
    const QString channelId = channel_;
    const QString eventId = open_.eventId;
    QAction* picked = menu.exec(at);
    if (!picked || eventId != open_.eventId || channelId != channel_) return;

    setReminder(channelId, eventId, picked->data().toInt());
    dropTimers(channelId, eventId);
    refreshPanel();
    checkRemindersSoon();
}

void CalendarController::dropTimers(const QString& channelId, const QString& eventId) {
    const QString prefix = channelId + QLatin1Char('|') + (eventId.isEmpty() ? QString() : eventId + QLatin1Char('|'));
    for (auto it = timers_.begin(); it != timers_.end();) {
        if (!it.key().startsWith(prefix)) {
            ++it;
            continue;
        }
        it.value()->stop();
        it.value()->deleteLater();
        it = timers_.erase(it);
    }
}

void CalendarController::checkReminders() {
    const QString group = remindersGroup();
    if (group.isEmpty() || !context_.socket->isConnected()) return;
    checkSoon_->stop();

    // Earlier asks unanswered by now are let go, and occurrences long past forgotten.
    remindersAsked_.clear();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = told_.begin(); it != told_.end();) {
        if (it->section(QLatin1Char('|'), 1, 1).toLongLong() < now - kDayMs) it = told_.erase(it);
        else ++it;
    }

    // The calendars this account has reminders in, that are still calendars it sees.
    QSettings settings;
    settings.beginGroup(group);
    QSet<QString> channels;
    const QStringList keys = settings.childKeys();
    for (const QString& eventId : keys) {
        const QString channelId = settings.value(eventId).toString().section(QLatin1Char(':'), 0, 0);
        const quint64 channel = channelId.toULongLong();
        if (channel == 0 || context_.session->channelType(channel) != model::ChannelType::Calendar
            || !context_.session->canIn(channel, model::ViewChannel))
            continue;
        channels.insert(QString::number(channel));
        if (channels.size() == kMaxReminderCalendars) break;
    }
    settings.endGroup();

    const qint64 from = now;
    const qint64 to = from + kReminderAheadMs + kDayMs;
    for (const QString& channelId : std::as_const(channels)) {
        remindersAsked_.insert(channelId + QLatin1Char('|') + QString::number(from) + QLatin1Char('|') + QString::number(to));
        send(MAGIC_EVENT_LIST, QJsonObject{ {"channelId", channelId}, {"from", from}, {"to", to} });
    }
}

void CalendarController::checkRemindersSoon() {
    checkSoon_->start();
}

void CalendarController::scheduleReminders(const QJsonObject& answer) {
    const QString channelId = answer["channelId"].toString();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    dropTimers(channelId);

    for (const QJsonValue& v : answer["events"].toArray()) {
        const events::EventInfo info = events::EventInfo::fromJson(v.toObject());
        const QString eventId = QString::number(info.id);
        if (info.id == 0 || QString::number(info.channelId) != channelId) continue;

        const int minutes = reminderFor(eventId);
        if (minutes < 0) continue;

        for (qint64 occurrence : events::occurrences(info, now, now + kReminderAheadMs + kDayMs, 8)) {
            const QString told = occurrenceKey(eventId, occurrence);
            if (occurrence <= now || told_.contains(told)) continue;

            // Due now (the client was not running when it was): told at once; otherwise when it is.
            const qint64 at = occurrence - qint64(minutes) * 60000;
            if (at - now > kReminderAheadMs) continue;
            auto* timer = new QTimer(this);
            timer->setSingleShot(true);
            timer->setInterval(int(std::max<qint64>(0, at - now)));
            const QString key = channelId + QLatin1Char('|') + told;
            connect(timer, &QTimer::timeout, this, [this, key, told, channelId, info, occurrence] {
                if (QTimer* t = timers_.take(key)) t->deleteLater();
                if (told_.contains(told) || reminderFor(QString::number(info.id)) < 0) return;
                told_.insert(told);
                notifications_->onEventStarting(channelId, synapsys::text::displayName(unseal(info.title, channelId), events::kMaxTitleChars),
                                                whenText(info, occurrence));
            });
            timers_.insert(key, timer);
            timer->start();
        }
    }
}

// --- Helpers ------------------------------------------------------------------------

QString CalendarController::seal(const QString& plain, const QString& channelId) const {
    if (channelId.isEmpty() || !context_.messages->hasChannelKey(channelId)) return {};
    return QString::fromStdString(NCCrypt(context_.messages->getChannelKey(channelId)).msgEncrypt(plain.toStdString()));
}

QString CalendarController::unseal(const QString& sealed, const QString& channelId) const {
    // Under the calendar shown, unless another is named.
    const QString channel = channelId.isEmpty() ? channel_ : channelId;
    if (sealed.isEmpty()) return {};
    if (channel.isEmpty() || !context_.messages->hasChannelKey(channel)) return text("label.calendarUnreadable");
    try {
        return QString::fromStdString(NCCrypt(context_.messages->getChannelKey(channel)).msgDecrypt(sealed.toStdString()));
    } catch (const std::exception&) {
        return text("label.calendarUnreadable");
    }
}

QString CalendarController::nameOf(quint64 userId) const {
    if (userId == 0) return {};
    const QString name = context_.ui->getMessageModel()->nameForUserId(userId);
    return name.isEmpty() ? text("label.calendarSomeone") : name;
}

void CalendarController::setVoice(VoiceController* voice) {
    voice_ = voice;

    // Rooms known later: the dialog being written offers them, and the names shown follow.
    connect(voice_, &VoiceController::roomsChanged, this, [this](quint64 channelId) {
        if (dialog_) {
            QVector<QPair<quint64, QString>> rooms;
            for (const VoiceRoomInfo& r : voice_->setup(channelId).rooms)
                if (!r.temporary) rooms.append({ r.id, r.name });
            dialog_->setRooms(channelId, rooms);
        }
        if (!calendarOpen()) return;
        refreshView();
        refreshPanel();
    });
}

QString CalendarController::callPlaceOf(const events::EventInfo& e) const {
    const quint64 channel = e.placeChannelId;
    if (channel == 0 || !context_.session->canIn(channel, model::ViewChannel)) return QString();
    const model::ChannelType type = context_.session->channelType(channel);
    if (type != model::ChannelType::Voice && type != model::ChannelType::Streaming) return QString();

    const QString name = context_.ui->getMessageModel()->nameForChannelId(channel);
    if (name.isEmpty()) return QString();
    if (e.placeRoomId == 0 || !voice_) return name;

    // Its room by name, once the channel's rooms are known; the channel alone until then, or once the room is gone.
    voice_->requestRooms(channel);
    for (const VoiceRoomInfo& r : voice_->setup(channel).rooms)
        if (r.id == e.placeRoomId) return text("label.calendarRoomIn").arg(name, r.name);
    return name;
}

bool CalendarController::joinOpen(qint64 start, qint64 end, qint64 nowMs) {
    return nowMs >= start - events::kJoinEarlyMs && nowMs < std::max(end, start + 60 * 1000);
}

void CalendarController::join(const QString& eventId, qint64 occurrence) {
    const auto it = events_.constFind(eventId);
    if (it == events_.constEnd() || !voice_ || callPlaceOf(it->info).isEmpty()) return;

    const events::EventInfo& e = it->info;
    const qint64 end = occurrence + std::max<qint64>(0, e.endMs - e.startMs);
    if (!joinOpen(occurrence, end, QDateTime::currentMSecsSinceEpoch()) || !context_.session->canIn(e.placeChannelId, model::Connect)) return;

    // A room it names, while it is still there; else the lobby. A streaming channel is watched, its talk joined from there.
    if (context_.session->channelType(e.placeChannelId) == model::ChannelType::Streaming) {
        voice_->join(e.placeChannelId, false);
        return;
    }
    quint64 room = 0;
    for (const VoiceRoomInfo& r : voice_->setup(e.placeChannelId).rooms)
        if (r.id == e.placeRoomId) room = r.id;
    voice_->moveTo(e.placeChannelId, room);
}

void CalendarController::discuss() {
    if (!calendarOpen() || open_.eventId.isEmpty() || !threads_) return;
    const auto it = events_.constFind(open_.eventId);
    if (it == events_.constEnd()) return;

    // One it has opens; the first is started, named for it.
    if (it->info.threadId != 0) {
        threads_->open(QString::number(it->info.threadId));
        return;
    }
    const QString name = (it->title.isEmpty() ? text("label.calendarUntitled") : it->title).left(model::kThreadNameMax);
    send(MAGIC_EVENT_THREAD, QJsonObject{ {"eventId", open_.eventId}, {"name", name} });
}

void CalendarController::refreshSoon(const QVector<CalendarView::Occurrence>& items) {
    // The nearest one this account said it goes to, or may, that happens in a call and may be joined now.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const CalendarView::Occurrence* soonest = nullptr;
    for (const CalendarView::Occurrence& o : items) {
        if (!o.joinOpen || o.place.isEmpty() || (o.mine != QLatin1String("going") && o.mine != QLatin1String("maybe"))) continue;
        if (!soonest || o.start < soonest->start) soonest = &o;
    }

    CalendarView::Soon soon;
    if (soonest) {
        soon.eventId = soonest->eventId;
        soon.occurrence = soonest->start;
        soon.title = soonest->title;
        const int minutes = static_cast<int>((soonest->start - now + 59 * 1000) / (60 * 1000));
        soon.when = soonest->start <= now ? text("label.calendarOnNow")
                  : minutes <= 1 ? text("label.calendarStartsInAMinute") : text("label.calendarStartsIn").arg(minutes);
        soon.streaming = soonest->placeStreaming;
        soon.mayJoin = soonest->mayJoin;
    }
    context_.page->calendarView()->setSoon(soon);
}

void CalendarController::send(quint32 magic, const QJsonObject& request) {
    if (!context_.socket->isConnected()) return;
    context_.socket->sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

}
