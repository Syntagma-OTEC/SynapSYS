/**
 * @file SavedController.cpp
 * @brief Implementation of SavedController.h.
 * @author SashexSRB
 */

#include "SavedController.h"

#include "src/controllers/ChannelController.h"
#include "src/controllers/NotificationController.h"
#include "src/controllers/ThreadController.h"
#include "src/controllers/UiController.h"
#include "src/controllers/dm/DmConversationController.h"
#include "src/network/SavedMessages.h"
#include "src/session/ClientSession.h"
#include "src/ui/Menu.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/Inbox/InboxPanel.h"
#include "src/ui/components/elements/Inbox/SavedPanel.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/elements/Sidebar/PanelButton.h"
#include "src/ui/components/elements/Threads/ThreadPanel.h"
#include "src/ui/components/models/DmConversationsModel.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/views/UiMessageView.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/DateTimeFormat.h"
#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QCursor>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QShortcut>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace synapsys::controller {

using network::SavedMessages;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("SavedController", key); }

    /** @brief Most characters of a saved message's words worked out for its copy. */
    constexpr int kExcerptChars = SavedMessages::kMaxText;

    /** @brief The longest the timer waits before looking again; a QTimer cannot wait for weeks. */
    constexpr qint64 kLongestWaitMs = 60 * 60 * 1000;

    /** @brief The next Monday after today, 09:00 local. */
    QDateTime nextMonday() {
        const QDate today = QDate::currentDate();
        const int ahead = 8 - today.dayOfWeek();   // Monday is 1: from Monday, a week on
        return QDateTime(today.addDays(ahead == 0 ? 7 : ahead), QTime(9, 0));
    }

    /**
     * @class ReminderDialog
     * @brief A date and time, picked: the "Pick a date and time…" of the reminder menu.
     */
    class ReminderDialog : public QDialog {
    public:
        ReminderDialog(qint64 current, QWidget* parent = nullptr) : QDialog(parent) {
            setObjectName(QStringLiteral("reminderDialog"));
            setWindowTitle(text("dialog.reminder.title"));
            setMinimumWidth(360);

            auto* v = new QVBoxLayout(this);
            v->setSpacing(10);
            auto* note = new QLabel(text("label.reminderPick"), this);
            note->setObjectName(QStringLiteral("createChannelWhere"));
            note->setTextFormat(Qt::PlainText);
            note->setWordWrap(true);
            v->addWidget(note);

            // From a minute from now to a year on: nothing in the past, nothing a timer cannot reach.
            const QDateTime now = QDateTime::currentDateTime();
            edit_ = new QDateTimeEdit(this);
            edit_->setCalendarPopup(true);
            edit_->setMinimumDateTime(now.addSecs(60));
            edit_->setMaximumDateTime(now.addDays(365));
            edit_->setDisplayFormat(DateTimeFormat::instance().datePattern() + QLatin1Char(' ')
                                    + DateTimeFormat::instance().timePattern());
            edit_->setDateTime(current > 0 ? QDateTime::fromMSecsSinceEpoch(current) : QDateTime(now.date().addDays(1), QTime(9, 0)));
            v->addWidget(edit_);

            auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
            buttons->button(QDialogButtonBox::Ok)->setText(text("button.setReminder"));
            buttons->button(QDialogButtonBox::Cancel)->setText(text("button.cancel"));
            connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
            connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
            v->addWidget(buttons);
        }

        qint64 chosen() const { return edit_->dateTime().toMSecsSinceEpoch(); }

    private:
        QDateTimeEdit* edit_ = nullptr;
    };
}

SavedController::SavedController(ChatPage* page, UiController* uiController, ChannelController* channelController,
                                 ThreadController* threadController, DmConversationController* dmConversations,
                                 NotificationController* notifications, session::ClientSession* session,
                                 ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), page_(page), uiController_(uiController), channelController_(channelController),
      threadController_(threadController), dmConversations_(dmConversations), notifications_(notifications),
      session_(session), prompts_(prompts), panel_(page->inboxPanel()) {
    Q_ASSERT(page_ && uiController_ && channelController_ && threadController_ && dmConversations_ && notifications_
             && session_ && prompts_);

    timer_ = new QTimer(this);
    timer_->setSingleShot(true);
}

void SavedController::connectSignals() {
    auto& saved = SavedMessages::instance();
    connect(&saved, &SavedMessages::changed, this, &SavedController::refresh);
    connect(timer_, &QTimer::timeout, this, &SavedController::remindDue);

    // From a message's menu, or Ctrl+S over one, in the channel's list or the thread's.
    connect(uiController_, &UiController::saveMessageRequested, this, [this](const QModelIndex& index) {
        toggle(index, QCursor::pos());
    });

    auto* shortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_S), page_);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(shortcut, &QShortcut::activated, this, [this] {
        for (UiMessageView* view : { page_->form()->listMessages, page_->threadPanel()->view() }) {
            if (!view->isVisible() || !view->underMouse()) continue;

            const auto* delegate = static_cast<UiMessageDelegate*>(view->itemDelegate());
            const QModelIndex hovered = delegate->hoveredIndex();
            if (hovered.isValid()) toggle(hovered, view->viewport()->mapToGlobal(view->visualRect(hovered).topLeft()));
            return;
        }
    });

    // The rows mark what is saved.
    const auto isSaved = [](const QString& messageId) { return SavedMessages::instance().containsMessage(messageId); };
    static_cast<UiMessageDelegate*>(page_->form()->listMessages->itemDelegate())->setSavedTest(isSaved);
    static_cast<UiMessageDelegate*>(page_->threadPanel()->view()->itemDelegate())->setSavedTest(isSaved);

    // The Saved page's buttons.
    connect(panel_->saved(), &SavedPanel::jumpRequested, this, &SavedController::jump);
    connect(panel_->saved(), &SavedPanel::remindRequested, this, &SavedController::remindAgain);
    connect(panel_->saved(), &SavedPanel::doneRequested, this, [](const QString& key) { SavedMessages::instance().remove(key); });

    // A reminder's notification, clicked: the Saved page.
    connect(notifications_, &NotificationController::openSavedRequested, this, [this] {
        panel_->setTab(InboxPanel::Tab::Saved);
        if (!page_->isInboxShown()) page_->inboxButton()->click();
    });

    // Its "Due now" and "Tomorrow" go by the clock.
    auto* tick = new QTimer(this);
    tick->setInterval(60 * 1000);
    connect(tick, &QTimer::timeout, this, [this] { if (page_->isInboxShown() && panel_->tab() == InboxPanel::Tab::Saved) refresh(); });
    tick->start();

    refresh();
}

QString SavedController::placeOf(const UiMessageModel* model, bool* dm) const {
    *dm = false;
    if (model == uiController_->getMessageModel()) {
        if (!session_->currentDmPeerId().isEmpty()) {
            *dm = true;
            return session_->currentDmPeerId();
        }
        return session_->currentChannelId() != 0 ? QString::number(session_->currentChannelId()) : QString();
    }
    if (model == threadController_->model() && threadController_->openThreadId() != 0)
        return QString::number(threadController_->openThreadId());
    return QString();
}

bool SavedController::describe(const QModelIndex& index, SavedMessages::Entry* out) const {
    if (!index.isValid()) return false;
    const auto* model = qobject_cast<const UiMessageModel*>(index.model());
    if (!model || index.row() >= model->messages().size()) return false;
    if (index.data(UiMessageModel::DividerRole).toBool() || index.data(UiMessageModel::DeletedRole).toBool()
        || index.data(UiMessageModel::PrivateRole).toBool())
        return false;

    bool dm = false;
    const QString place = placeOf(model, &dm);
    const model::Message& m = model->messages().at(index.row());
    if (place.isEmpty() || m.id().isEmpty()) return false;

    SavedMessages::Entry entry;
    entry.dm = dm;
    entry.placeId = place;
    entry.messageId = m.id();

    // Where it is, as it is named now: a channel, a thread in one, or the other person.
    const quint64 channel = place.toULongLong();
    if (dm) {
        const DmConversationsModel* conversations = dmConversations_->model();
        for (int r = 0; r < conversations->rowCount(); ++r) {
            const QModelIndex row = conversations->index(r, 0);
            if (row.data(DmConversationsModel::PeerUserIdRole).toString() == place)
                entry.where = row.data(DmConversationsModel::PeerUsernameRole).toString();
        }
    } else if (const quint64 parent = session_->threadParent(channel); parent != 0) {
        entry.where = text("label.inThread").arg(model->nameForChannelId(parent), threadController_->knownThread(channel).name);
    } else {
        entry.where = QStringLiteral("#") + model->nameForChannelId(channel);
    }

    entry.authorId = m.userId() != 0 ? QString::number(m.userId()) : QString();
    entry.author = index.data(UiMessageModel::ShownNameRole).toString();
    entry.sentMs = m.timestamp().toMSecsSinceEpoch();
    entry.text = MessageDocument::plainExcerpt(index.data(UiMessageModel::BodyRole).toString(),
        [model](quint64 id) { return model->nameForUserId(id); }, kExcerptChars,
        [model](quint64 id) { return model->nameForChannelId(id); },
        [model](quint64 id) { return model->nameForRoleId(id); });
    *out = entry;
    return true;
}

void SavedController::toggle(const QModelIndex& index, const QPoint& at) {
    auto& saved = SavedMessages::instance();
    SavedMessages::Entry entry;
    if (!saved.isOpen() || !describe(index, &entry)) return;

    // Saved already: off the list.
    if (saved.find(entry.key())) {
        saved.remove(entry.key());
        return;
    }

    if (!saved.add(entry)) {
        if (saved.entries().size() >= SavedMessages::kMaxEntries)
            prompts_->warn(text("messageBox.savedFull.title"), text("messageBox.savedFull.body").arg(SavedMessages::kMaxEntries));
        return;
    }

    // Saved: when to be reminded, if at all.
    const QString key = entry.key();
    askReminder(at, 0, true, [key](qint64 when) { SavedMessages::instance().setReminder(key, when); });
}

void SavedController::askReminder(const QPoint& at, qint64 current, bool justSaved, const std::function<void(qint64)>& picked) {
    synapsys::ui::Menu menu(page_);
    menu.setObjectName(QStringLiteral("reminderMenu"));
    const QString heading = justSaved ? text("menu.savedRemind")
                          : current > 0 ? text("menu.remindSet").arg(reminderText(current, QDateTime::currentMSecsSinceEpoch()))
                                        : text("menu.remind");
    synapsys::ui::Menu::addHeading(menu, heading);

    // The usual times, each with the time it comes to.
    const QDateTime now = QDateTime::currentDateTime();
    const QDateTime inOne = now.addSecs(3600);
    const QDateTime inThree = now.addSecs(3 * 3600);
    const QDateTime tomorrow(now.date().addDays(1), QTime(9, 0));
    const QDateTime monday = nextMonday();
    const auto timeOf = [](const QDateTime& when) { return DateTimeFormat::instance().formatTime(when.time()); };

    struct Choice { QString words; QString hint; qint64 at; };
    const Choice choices[] = {
        { text("menu.remindNever"),    QString(),        0 },
        { text("menu.remindHour"),     timeOf(inOne),    inOne.toMSecsSinceEpoch() },
        { text("menu.remindHours"),    timeOf(inThree),  inThree.toMSecsSinceEpoch() },
        { text("menu.remindTomorrow"), timeOf(tomorrow), tomorrow.toMSecsSinceEpoch() },
        { text("menu.remindMonday"),   timeOf(monday),   monday.toMSecsSinceEpoch() },
    };

    // The one set now carries a tick; an exclusive group would draw them all as danger (ui::Menu).
    qint64 chosen = -1;
    for (const Choice& c : choices) {
        const QString words = c.hint.isEmpty() ? c.words : synapsys::ui::withHint(c.words, c.hint);
        QAction* a = c.at == 0 && current == 0 ? menu.addAction(synapsys::ui::menuIcon(u"read"), words) : menu.addAction(words);
        const qint64 when = c.at;
        connect(a, &QAction::triggered, this, [&chosen, when] { chosen = when; });
    }

    bool own = false;
    menu.addAction(synapsys::ui::menuIcon(u"calendar"), text("menu.remindPick"), this, [&own] { own = true; });
    menu.exec(at);

    if (chosen >= 0) {
        picked(chosen);
        return;
    }
    if (!own) return;

    // A time of one's own, in a dialog of its own; the menu has closed by now.
    auto* dialog = new ReminderDialog(current);
    connect(dialog, &QDialog::accepted, this, [dialog, picked] { picked(dialog->chosen()); });
    ui::Overlay::open(dialog, page_);
}

QString SavedController::reminderText(qint64 remindMs, qint64 nowMs) {
    if (remindMs <= 0) return text("label.noReminder");
    if (remindMs <= nowMs) return text("label.reminderDue");

    // Today by its time, tomorrow by name, later by date and time.
    const QDateTime when = QDateTime::fromMSecsSinceEpoch(remindMs).toLocalTime();
    const QDate today = QDateTime::fromMSecsSinceEpoch(nowMs).toLocalTime().date();
    const QString time = DateTimeFormat::instance().formatTime(when.time());
    if (when.date() == today) return time;
    if (when.date() == today.addDays(1)) return text("label.reminderTomorrow").arg(time);
    return DateTimeFormat::instance().formatDate(when.date()) + QLatin1Char(' ') + time;
}

void SavedController::refresh() {
    const auto& saved = SavedMessages::instance();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    QVector<SavedPanel::Item> items;
    items.reserve(saved.entries().size());
    for (const SavedMessages::Entry& e : saved.entries()) {
        SavedPanel::Item item;
        item.key = e.key();
        item.where = e.dm ? text("label.savedFromDm").arg(e.where) : e.where;
        item.author = e.author;
        item.sent = e.sentMs > 0 ? QDateTime::fromMSecsSinceEpoch(e.sentMs) : QDateTime();
        item.text = e.text.simplified();
        item.remind = reminderText(e.remindMs, now);
        item.due = e.remindMs > 0 && e.remindMs <= now;
        items.append(item);
    }
    panel_->saved()->setItems(items);
    panel_->setSavedCount(static_cast<int>(items.size()));

    repaintLists();
    remindDue();
}

void SavedController::remindDue() {
    // Marking one shown saves the list and refreshes, which comes back here: once is enough.
    if (reminding_) return;
    timer_->stop();
    auto& saved = SavedMessages::instance();
    if (!saved.isOpen()) return;

    // Each due one once, come due now or while the app was closed.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    reminding_ = true;
    for (const QString& key : saved.due(now)) {
        if (const SavedMessages::Entry* e = saved.find(key))
            notifications_->onSavedReminder(e->author, e->text.simplified().left(200));
        saved.markReminded(key);
    }
    reminding_ = false;

    if (const qint64 next = saved.nextReminderMs(); next > 0)
        timer_->start(static_cast<int>(std::clamp<qint64>(next - now, 1000, kLongestWaitMs)));
}

void SavedController::jump(const QString& key) {
    const SavedMessages::Entry* e = SavedMessages::instance().find(key);
    if (!e) return;
    const QString messageId = e->messageId;

    // A DM: its conversation, then the message in it, once its history is in.
    if (e->dm) {
        dmConversations_->switchToDmConversation(e->placeId);
        QTimer::singleShot(0, channelController_, [this, messageId] { channelController_->jumpToMessage(messageId); });
        return;
    }

    // A thread's: the thread, beside its channel, at the message.
    const quint64 place = e->placeId.toULongLong();
    if (session_->threadParent(place) != 0) {
        const model::Thread thread = threadController_->knownThread(place);
        if (thread.id != 0) {
            threadController_->openAt(thread, messageId);
            return;
        }
        channelController_->openMessage(QString::number(session_->threadParent(place)), messageId);
        return;
    }
    channelController_->openMessage(e->placeId, messageId);
}

void SavedController::remindAgain(const QString& key, const QPoint& at) {
    const SavedMessages::Entry* e = SavedMessages::instance().find(key);
    if (!e) return;
    askReminder(at, e->remindMs, false, [key](qint64 when) { SavedMessages::instance().setReminder(key, when); });
}

void SavedController::repaintLists() {
    page_->form()->listMessages->viewport()->update();
    page_->threadPanel()->view()->viewport()->update();
}

}

