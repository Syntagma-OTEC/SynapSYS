#include "SchedulingController.h"

#include "CalendarController.h"
#include "src/controllers/chat/MessageController.h"
#include "src/controllers/personal/NotificationController.h"
#include "src/controllers/core/UiController.h"
#include "src/model/ChannelType.h"
#include "src/model/Events.h"
#include "src/model/Role.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/Scheduling/AvailabilityPollDialog.h"
#include "src/ui/components/elements/Scheduling/SchedulingPanel.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/prefs/DateTimeFormat.h"
#include "src/shared/NCCrypt.h"
#include "src/content/TextSanitize.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QPushButton>
#include <QTimeZone>
#include <QTimer>

#include <algorithm>

namespace synapsys::controller {

namespace sc = synapsys::model::scheduling;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("SchedulingController", key); }

    /** @brief Whose the bar's button is while a scheduling channel is open. */
    constexpr const char* kOwner = "scheduling";

    /** @brief How long after the last stroke this account's times go. */
    constexpr int kSaveAfterMs = 600;

    /** @brief The most named among those not yet answered, and among those missing from a best time. */
    constexpr int kNotYetShown = 6;
    constexpr int kMissingShown = 3;

    constexpr qint64 kDayMs = 24ll * 3600 * 1000;

    /** @return "a, b and 4 more", the first @p shown of @p names of @p total in all. */
    QString namesText(const QStringList& names, int total, int shown) {
        const QStringList first = names.mid(0, shown);
        const int more = total - int(first.size());
        if (more <= 0) return first.join(QStringLiteral(", "));
        // One call to arg(): a name with "%2" in it stays a name.
        return text("label.schedulingNamesMore").arg(first.join(QStringLiteral(", ")), QString::number(more));
    }
}

SchedulingController::SchedulingController(ChatPage* page, UiController* uiController, MessageController* messageController,
                                           network::SocketManager* socketManager, session::ClientSession* session,
                                           CalendarController* calendar, NotificationController* notifications,
                                           ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), page_(page), uiController_(uiController), messageController_(messageController),
      socketManager_(socketManager), session_(session), calendar_(calendar), notifications_(notifications), prompts_(prompts) {
    Q_ASSERT(page_ && uiController_ && messageController_ && socketManager_ && session_ && calendar_ && notifications_ && prompts_);

    panel_ = new SchedulingPanel(page_);
    page_->addSidePanel(panel_);

    saveTimer_ = new QTimer(this);
    saveTimer_->setSingleShot(true);
    saveTimer_->setInterval(kSaveAfterMs);
    remindTimer_ = new QTimer(this);
    remindTimer_->setSingleShot(true);
}

bool SchedulingController::schedulingOpen() const {
    const quint64 channel = session_->currentChannelId();
    return page_ && session_->currentDmPeerId().isEmpty() && channel != 0 && session_->threadParent(channel) == 0
        && session_->channelType(channel) == model::ChannelType::Scheduling;
}

bool SchedulingController::mayAnswer() const {
    return poll_ && poll_->open(QDateTime::currentMSecsSinceEpoch()) && session_->canIn(channel_.toULongLong(), model::SendMessages);
}

void SchedulingController::connectSignals() {
    SchedulingView* view = page_->schedulingView();
    ChannelBar* bar = page_->channelBar();

    // After the channel is open and its bar says so.
    auto later = [this] { QMetaObject::invokeMethod(this, &SchedulingController::placeChanged, Qt::QueuedConnection); };
    connect(session_, &session::ClientSession::currentChannelChanged, this, later);
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, later);
    connect(session_, &session::ClientSession::permissionsChanged, this, later);
    connect(session_, &session::ClientSession::cleared, this, [this] {
        channel_.clear();
        poll_.reset();
        loaded_ = false;
        answers_.clear();
        history_.clear();
        unsaved_ = false;
        saveTimer_->stop();
        remindTimer_->stop();
        if (page_ && page_->sidePanel() == panel_) page_->setSidePanel(nullptr);
    });

    // The bar: "My times" or "Everyone", and "New poll".
    connect(bar, &ChannelBar::tabClicked, this, [this](int index) {
        if (!schedulingOpen()) return;

        modes_.insert(channel_, index);
        page_->schedulingView()->setMode(index == 0 ? SchedulingView::Mode::Mine : SchedulingView::Mode::Everyone);
        refresh();
    });
    connect(bar->actionButton(), &QPushButton::clicked, this, [this, bar] {
        if (bar->actionButton()->property("owner").toString() == QLatin1String(kOwner)) newPoll();
    });

    // Painting: kept here at once, sent after the last stroke.
    connect(view, &SchedulingView::mineChanged, this, [this](const QByteArray& bitmap) {
        if (!mayAnswer()) return;

        applyAnswer(static_cast<quint64>(session_->user().userId()), bitmap);
        unsaved_ = true;
        saveTimer_->start();
    });
    connect(saveTimer_, &QTimer::timeout, this, &SchedulingController::flushMine);

    // The panel.
    connect(panel_, &SchedulingPanel::createEventRequested, this, &SchedulingController::createEvent);
    connect(panel_, &SchedulingPanel::remindRequested, this, [this] {
        if (poll_ && mayChange_) send(MAGIC_SCHED_REMIND, QJsonObject{ {"pollId", QString::number(poll_->id)} });
    });
    connect(panel_, &SchedulingPanel::closePollRequested, this, [this] {
        if (!poll_ || !page_) return;
        synapsys::ui::askToConfirm(page_->window(), text("dialog.schedulingClose.title"), text("label.schedulingCloseBody"),
                                   [this, id = poll_->id] { send(MAGIC_SCHED_CLOSE, QJsonObject{ {"pollId", QString::number(id)} }); });
    });
    connect(remindTimer_, &QTimer::timeout, this, &SchedulingController::refreshPanel);

    connect(messageController_, &MessageController::schedulingFrame, this, &SchedulingController::handleFrame);
    connect(socketManager_, &network::SocketManager::reconnected, this, [this] {
        if (schedulingOpen()) request();
    });
}

// --- Where the reader is ---------------------------------------------------------

void SchedulingController::placeChanged() {
    if (!page_) return;
    ChannelBar* bar = page_->channelBar();
    QPushButton* action = bar->actionButton();

    if (!schedulingOpen()) {
        if (action->property("owner").toString() == QLatin1String(kOwner)) {
            action->hide();
            action->setProperty("owner", QVariant());
        }
        if (page_->sidePanel() == panel_) page_->setSidePanel(nullptr);

        // Painted and not yet sent: it goes now.
        flushMine();
        channel_.clear();
        return;
    }

    action->setProperty("owner", QString::fromLatin1(kOwner));
    action->setText(text("button.schedulingNewPoll"));

    const QString id = QString::number(session_->currentChannelId());
    if (id == channel_) {
        // Only what may be done here changed.
        refresh();
        return;
    }

    // Another channel: its poll from the start, what was painted in the last one sent.
    flushMine();
    channel_ = id;
    poll_.reset();
    loaded_ = false;
    answers_.clear();
    history_.clear();
    counts_.clear();
    page_->schedulingView()->showMessage(text("label.schedulingLoading"));
    refresh();
    request();
}

void SchedulingController::flushMine() {
    saveTimer_->stop();
    if (!unsaved_ || !poll_) return;

    unsaved_ = false;
    send(MAGIC_SCHED_ANSWER, QJsonObject{ {"pollId", QString::number(poll_->id)}, {"free", sc::bitmapToString(mine_)} });
}

void SchedulingController::request() {
    if (channel_.isEmpty()) return;
    send(MAGIC_SCHED_GET, QJsonObject{ {"channelId", channel_} });
}

// --- What the server says ------------------------------------------------------------

void SchedulingController::handleFrame(quint32 magic, const QJsonObject& obj) {
    if (!page_) return;
    const bool ok = obj["status"].toString() == QLatin1String("success");
    const QString error = ok ? QString() : messageController_->getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED")));

    switch (magic) {
        case MAGIC_SCHED_GET_RESPONSE:
            if (obj["channelId"].toString() != channel_ || !schedulingOpen()) break;
            if (!ok) {
                page_->schedulingView()->showMessage(error);
                break;
            }
            showPoll(obj);
            break;
        case MAGIC_SCHED_CREATE_RESPONSE:
        case MAGIC_SCHED_CLOSE_RESPONSE:
            if (!ok) prompts_->warn(text("messageBox.schedulingFailed.title"), error);
            break;
        case MAGIC_SCHED_ANSWER_RESPONSE:
            // Not kept: what the server has is what is shown.
            if (!ok) {
                prompts_->warn(text("messageBox.schedulingFailed.title"), error);
                if (schedulingOpen()) request();
            }
            break;
        case MAGIC_SCHED_REMIND_RESPONSE: {
            if (!poll_ || obj["pollId"].toString() != QString::number(poll_->id)) break;
            if (ok) poll_->remindedAtMs = obj["remindedAt"].toInteger();
            else if (obj["error"].toString() == QLatin1String("TOO_SOON") && obj["retryAt"].toInteger() > 0)
                poll_->remindedAtMs = obj["retryAt"].toInteger() - sc::kRemindEveryMs;
            else prompts_->warn(text("messageBox.schedulingFailed.title"), error);
            refreshPanel();
            break;
        }
        case MAGIC_SCHED_UPDATE: {
            const QString change = obj["change"].toString();
            if (obj["channelId"].toString() != channel_ || !schedulingOpen()) break;

            // A poll started, closed or replaced: asked again, with who has not said.
            if (change == QLatin1String("poll")) {
                request();
                break;
            }
            if (change == QLatin1String("answer") && poll_ && obj["pollId"].toString() == QString::number(poll_->id)) {
                bool valid = false;
                const QByteArray free = sc::bitmapFrom(obj["free"].toString(), sc::slotCount(poll_->runs), &valid);
                const quint64 userId = obj["userId"].toString().toULongLong();
                if (!valid || userId == 0) break;

                // This account's own, while it paints more: what it painted stands.
                if (userId == static_cast<quint64>(session_->user().userId()) && unsaved_) break;
                applyAnswer(userId, free);
            }
            break;
        }
        case MAGIC_SCHED_REMINDED: {
            // Asked to say when this account is free: told, by whoever asked, what.
            const QString channelId = obj["channelId"].toString();
            if (channelId.toULongLong() == 0 || session_->channelType(channelId.toULongLong()) != model::ChannelType::Scheduling) break;
            notifications_->onPollReminder(channelId, synapsys::text::displayName(unseal(obj["title"].toString(), channelId), sc::kMaxTitleChars),
                                           nameOf(obj["askedBy"].toString().toULongLong()));
            break;
        }
        default:
            break;
    }
}

void SchedulingController::showPoll(const QJsonObject& answer) {
    loaded_ = true;
    history_.clear();
    for (const QJsonValue& v : answer["history"].toArray()) {
        if (history_.size() == sc::kMaxHistory) break;
        history_.append(sc::PastPoll::fromJson(v.toObject()));
    }

    poll_.reset();
    answers_.clear();
    counts_.clear();
    mine_.clear();
    notYet_.clear();
    unsaved_ = false;
    saveTimer_->stop();
    if (answer.contains(QStringLiteral("poll"))) {
        const sc::PollInfo poll = sc::PollInfo::fromJson(answer["poll"].toObject());
        const int total = sc::slotCount(poll.runs);
        if (poll.id != 0 && total > 0 && QString::number(poll.channelId) == channel_) poll_ = poll;
    }

    if (poll_) {
        const int total = sc::slotCount(poll_->runs);
        title_ = synapsys::text::displayName(unseal(poll_->title, channel_), sc::kMaxTitleChars);
        mayChange_ = answer["mayChange"].toBool();

        // How many are free when, as counted from every answer; the answers themselves as far as they were sent.
        const QJsonArray counts = answer["counts"].toArray();
        counts_ = QVector<int>(total, 0);
        for (int i = 0; i < total && i < counts.size(); ++i) counts_[i] = std::max(0, counts[i].toInt());
        for (const QJsonValue& v : answer["answers"].toArray()) {
            const QJsonObject a = v.toObject();
            bool valid = false;
            const QByteArray free = sc::bitmapFrom(a["free"].toString(), total, &valid);
            const quint64 userId = a["userId"].toString().toULongLong();
            if (valid && userId != 0) answers_.insert(userId, free);
        }
        answersComplete_ = answer["answersComplete"].toBool(true);
        answered_ = std::max(0, answer["answered"].toInt());
        bool valid = false;
        mine_ = answer.contains(QStringLiteral("mine")) ? sc::bitmapFrom(answer["mine"].toString(), total, &valid) : QByteArray();
        if (!valid) mine_ = QByteArray(sc::bitmapBytes(total), '\0');

        for (const QJsonValue& v : answer["notYet"].toArray()) notYet_.append(v.toString());
        notYetCount_ = std::max(int(notYet_.size()), answer["notYetCount"].toInt());

        SchedulingView* view = page_->schedulingView();
        view->setPoll(poll_->runs);
        view->setMine(mine_);

        // Painting first for whoever has not said yet; everyone's otherwise, or as last picked.
        const bool said = answer.contains(QStringLiteral("mine"));
        const int mode = modes_.value(channel_, mayAnswer() && !said ? 0 : 1);
        view->setMode(mode == 0 ? SchedulingView::Mode::Mine : SchedulingView::Mode::Everyone);
    }
    refresh();
}

void SchedulingController::applyAnswer(quint64 userId, const QByteArray& free) {
    if (!poll_) return;
    const int total = sc::slotCount(poll_->runs);
    if (free.size() != sc::bitmapBytes(total)) return;

    // Somebody whose answer was not sent, answering again: only the server can count it.
    const bool known = answers_.contains(userId);
    if (!known && !answersComplete_) {
        request();
        return;
    }

    const QByteArray before = answers_.value(userId, QByteArray(sc::bitmapBytes(total), '\0'));
    for (int i = 0; i < total; ++i)
        counts_[i] = std::max(0, counts_[i] + int(sc::isSet(free, i)) - int(sc::isSet(before, i)));
    answers_.insert(userId, free);
    if (userId == static_cast<quint64>(session_->user().userId())) mine_ = free;

    // A first answer: one more has said, one fewer has not.
    if (!known) {
        ++answered_;
        notYet_.removeAll(QString::number(userId));
        notYetCount_ = std::max(int(notYet_.size()), notYetCount_ - 1);
    }
    refresh();
}

// --- Drawing ----------------------------------------------------------------------

void SchedulingController::refresh() {
    if (!page_ || !schedulingOpen()) return;

    SchedulingView* view = page_->schedulingView();
    if (loaded_ && !poll_) {
        view->showMessage(session_->canIn(channel_.toULongLong(), model::CreateEvents) ? text("label.schedulingNoPollCreate")
                                                                                       : text("label.schedulingNoPoll"));
    } else if (poll_) {
        view->showMessage(QString());
        view->setCounts(counts_, answered_);
        view->setMine(mine_);
        const QVector<sc::Best> best = sc::bestTimes(poll_->runs, counts_, 1);
        view->setBest(best.isEmpty() ? sc::Best{} : best.first());
        view->setEditable(mayAnswer());
    }
    refreshBar();
    refreshPanel();
}

void SchedulingController::refreshBar() {
    if (!page_ || !schedulingOpen()) return;
    ChannelBar* bar = page_->channelBar();

    // "New poll" for whoever may start one, where the one there is may go.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const bool mayStart = session_->canIn(channel_.toULongLong(), model::CreateEvents)
                       && (!poll_ || !poll_->open(now) || mayChange_);
    bar->actionButton()->setVisible(mayStart);

    if (!poll_) {
        bar->setTabs({}, -1);
        bar->setNote(QString());
        return;
    }
    const int mode = page_->schedulingView()->mode() == SchedulingView::Mode::Mine ? 0 : 1;
    bar->setTabs({ text("tab.schedulingMine"), text("tab.schedulingEveryone") }, mode);

    // What it asks, who asked, and when it closes.
    QStringList note{ title_, text("label.schedulingAskedBy").arg(nameOf(poll_->createdBy)) };
    if (!poll_->open(now)) {
        note << text("label.schedulingClosed");
    } else if (poll_->closesAtMs > 0) {
        const QDateTime closes = QDateTime::fromMSecsSinceEpoch(poll_->closesAtMs);
        const QString when = poll_->closesAtMs - now < 6 * kDayMs
                           ? QLocale().dayName(closes.date().dayOfWeek()) + QLatin1Char(' ') + DateTimeFormat::instance().formatTime(closes.time())
                           : QLocale().toString(closes.date(), QStringLiteral("d MMMM"));
        note << text("label.schedulingCloses").arg(when);
    }
    bar->setNote(note.join(QStringLiteral(" · ")));
}

QString SchedulingController::whenText(qint64 startMs, qint64 endMs) {
    const QDateTime from = QDateTime::fromMSecsSinceEpoch(startMs);
    const QDateTime to = QDateTime::fromMSecsSinceEpoch(endMs);
    const QLocale locale;
    const DateTimeFormat& format = DateTimeFormat::instance();

    // Ending at midnight is ending that day.
    if (from.date() == to.date() || (to.time() == QTime(0, 0) && from.date().addDays(1) == to.date()))
        return locale.toString(from.date(), QStringLiteral("dddd d MMM")) + QStringLiteral(", ") + format.formatTime(from.time())
             + QStringLiteral("–") + format.formatTime(to.time());
    return locale.toString(from.date(), QStringLiteral("ddd d MMM")) + QLatin1Char(' ') + format.formatTime(from.time()) + QStringLiteral(" – ")
         + locale.toString(to.date(), QStringLiteral("ddd d MMM")) + QLatin1Char(' ') + format.formatTime(to.time());
}

quint64 SchedulingController::targetCalendar() const {
    for (quint64 id : session_->channelIds())
        if (session_->channelType(id) == model::ChannelType::Calendar && session_->threadParent(id) == 0
            && session_->canIn(id, model::CreateEvents))
            return id;
    return 0;
}

void SchedulingController::refreshPanel() {
    if (!page_ || !schedulingOpen()) return;

    // Beside it while there is a poll, or one before it; the members otherwise.
    if (!loaded_ || (!poll_ && history_.isEmpty())) {
        if (page_->sidePanel() == panel_) page_->setSidePanel(nullptr);
        return;
    }

    SchedulingPanel::Data d;
    d.hasPoll = poll_.has_value();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (poll_) {
        const int total = sc::slotCount(poll_->runs);

        // The best times; who is missing from the first, when everyone's answers are here.
        const QVector<sc::Best> best = sc::bestTimes(poll_->runs, counts_);
        for (int i = 0; i < best.size(); ++i) {
            QString detail = text("label.schedulingFreeOf").arg(best[i].free).arg(answered_);
            if (i == 0 && answersComplete_ && best[i].free < answered_) {
                QStringList missing;
                for (auto it = answers_.cbegin(); it != answers_.cend(); ++it) {
                    bool all = true;
                    for (int s = best[i].first; s < best[i].first + best[i].length && s < total; ++s) all = all && sc::isSet(*it, s);
                    if (!all) missing << nameOf(it.key());
                }
                missing.sort(Qt::CaseInsensitive);
                detail += QStringLiteral(" · ") + text("label.schedulingMissing").arg(namesText(missing, int(missing.size()), kMissingShown));
            }
            d.best.append({ whenText(best[i].startMs, best[i].endMs), detail });
        }
        if (const quint64 calendar = targetCalendar(); calendar != 0 && !best.isEmpty()) {
            // A long name cut short: the panel is narrow.
            QString name = uiController_->getMessageModel()->nameForChannelId(calendar);
            if (name.size() > 24) name = name.left(23) + QStringLiteral("…");
            d.createEvent = text("button.schedulingCreateEvent").arg(name);
        }

        // Answered, and those who have not.
        d.answered = answered_;
        d.couldAnswer = answered_ + notYetCount_;
        if (notYetCount_ > 0) {
            QStringList names;
            for (const QString& id : std::as_const(notYet_)) names << nameOf(id.toULongLong());
            d.notYet = text("label.schedulingNotYet").arg(namesText(names, notYetCount_, kNotYetShown));
        }

        // Reminding: once in twelve hours, and when it may be again.
        const bool open = poll_->open(now);
        d.mayRemind = mayChange_ && open;
        const qint64 again = poll_->remindedAtMs > 0 ? poll_->remindedAtMs + sc::kRemindEveryMs : 0;
        d.remindEnabled = again <= now;
        if (poll_->remindedAtMs > 0) {
            const QString at = DateTimeFormat::instance().messageTimestamp(QDateTime::fromMSecsSinceEpoch(poll_->remindedAtMs));
            d.remindNote = again > now ? text("label.schedulingRemindedUntil").arg(at, DateTimeFormat::instance().messageTimestamp(
                                                                                         QDateTime::fromMSecsSinceEpoch(again)))
                                       : text("label.schedulingReminded").arg(at);
        }
        remindTimer_->stop();
        if (again > now && again - now < sc::kRemindEveryMs + 60000) remindTimer_->start(int(again - now) + 1000);
        d.mayClose = mayChange_ && open;
    }

    // Polls before this one, and what they found.
    for (const sc::PastPoll& p : std::as_const(history_)) {
        QString detail = QLocale().toString(QDateTime::fromMSecsSinceEpoch(p.createdAtMs).date(), QStringLiteral("d MMM"));
        if (!p.best.isEmpty())
            detail += QStringLiteral(" · ") + text("label.schedulingPastBest").arg(whenText(p.best.first().startMs, p.best.first().endMs))
                    + QStringLiteral(" · ") + text("label.schedulingFreeOf").arg(p.best.first().free).arg(p.answered);
        else
            detail += QStringLiteral(" · ") + text("label.schedulingPastNone");
        d.past.append({ synapsys::text::displayName(unseal(p.title, channel_), sc::kMaxTitleChars), detail });
    }

    panel_->setData(d);
    page_->setSidePanel(panel_);
}

// --- Asking --------------------------------------------------------------------------

void SchedulingController::newPoll() {
    if (!schedulingOpen() || !session_->canIn(channel_.toULongLong(), model::CreateEvents)) return;

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const bool replacing = poll_ && poll_->open(now);
    if (replacing && !mayChange_) return;

    auto* dialog = new AvailabilityPollDialog(replacing);
    const QString channelId = channel_;
    connect(dialog, &QDialog::accepted, this, [this, dialog, channelId] {
        const AvailabilityPollDialog::Values v = dialog->values();
        const QString title = seal(v.title, channelId);
        if (title.isEmpty() || title.size() > sc::kMaxSealedTitle) {
            prompts_->warn(text("messageBox.schedulingFailed.title"), messageController_->getErrorMessage(QStringLiteral("ACTION_FAILED")));
            return;
        }

        // Asked in this device's time.
        const QString zone = QString::fromUtf8(QTimeZone::systemTimeZoneId());
        QJsonObject request{ {"channelId", channelId}, {"title", title},
                             {"zone", model::events::isZone(zone) ? zone : QStringLiteral("UTC")},
                             {"firstDay", v.firstDay.toString(Qt::ISODate)}, {"days", v.days}, {"from", v.fromMinute}, {"to", v.toMinute} };

        // When it closes: so long from now, or when its last evening ends; within what the server allows.
        const qint64 at = QDateTime::currentMSecsSinceEpoch();
        qint64 closes = 0;
        switch (v.closes) {
            case AvailabilityPollDialog::Closes::InADay:       closes = at + kDayMs; break;
            case AvailabilityPollDialog::Closes::InThreeDays:  closes = at + 3 * kDayMs; break;
            case AvailabilityPollDialog::Closes::InAWeek:      closes = at + 7 * kDayMs; break;
            case AvailabilityPollDialog::Closes::AfterLastDay:
                closes = QDateTime(v.firstDay.addDays(v.days - 1), QTime(0, 0)).addSecs(qint64(v.toMinute) * 60).toMSecsSinceEpoch();
                break;
            case AvailabilityPollDialog::Closes::ByHand:       break;
        }
        if (closes > at) request["closesAt"] = std::min(closes, at + sc::kMaxOpenMs - 60000);
        send(MAGIC_SCHED_CREATE, request);
    });
    synapsys::ui::Overlay::open(dialog, page_->window());
}

void SchedulingController::createEvent() {
    if (!poll_) return;
    const QVector<sc::Best> best = sc::bestTimes(poll_->runs, counts_, 1);
    const quint64 calendar = targetCalendar();
    if (best.isEmpty() || calendar == 0) return;

    calendar_->newEventIn(calendar, title_, QDateTime::fromMSecsSinceEpoch(best.first().startMs),
                          QDateTime::fromMSecsSinceEpoch(best.first().endMs));
}

// --- Helpers ------------------------------------------------------------------------

QString SchedulingController::seal(const QString& plain, const QString& channelId) const {
    if (channelId.isEmpty() || !messageController_->hasChannelKey(channelId)) return {};
    return QString::fromStdString(NCCrypt(messageController_->getChannelKey(channelId)).msgEncrypt(plain.toStdString()));
}

QString SchedulingController::unseal(const QString& sealed, const QString& channelId) const {
    if (sealed.isEmpty()) return {};
    if (channelId.isEmpty() || !messageController_->hasChannelKey(channelId)) return text("label.schedulingUnreadable");
    try {
        return QString::fromStdString(NCCrypt(messageController_->getChannelKey(channelId)).msgDecrypt(sealed.toStdString()));
    } catch (const std::exception&) {
        return text("label.schedulingUnreadable");
    }
}

QString SchedulingController::nameOf(quint64 userId) const {
    if (userId == 0) return {};
    const QString name = uiController_->getMessageModel()->nameForUserId(userId);
    return name.isEmpty() ? text("label.schedulingSomeone") : name;
}

void SchedulingController::send(quint32 magic, const QJsonObject& request) {
    if (!socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

}
