#include "ListController.h"

#include "src/controllers/chat/MessageController.h"
#include "src/controllers/personal/NotificationController.h"
#include "src/controllers/chat/ThreadController.h"
#include "src/controllers/core/UiController.h"
#include "src/model/ChannelType.h"
#include "src/model/Expressions.h"
#include "src/model/Role.h"
#include "src/model/Thread.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/ChannelViews/SidePanel.h"
#include "src/ui/components/elements/Lists/ListDialogs.h"
#include "src/ui/components/elements/Lists/ListItemPanel.h"
#include "src/ui/components/elements/Lists/ListView.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/media/ExpressionCatalog.h"
#include "src/content/ListTemplates.h"
#include "src/content/MessageMarkup.h"
#include "src/shared/NCCrypt.h"
#include "src/content/TextSanitize.h"

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSet>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace synapsys::controller {

namespace lists = synapsys::model::lists;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("ListController", key); }

    /** @brief Whose the bar's action is, while it is this controller's. */
    const char* kOwner = "list";

    QLabel* plainLabel(const QString& words, const char* objectName, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }

    /** @return When something happened, shortly: minutes, hours, days, or the day. */
    QString agoText(qint64 ms) {
        if (ms <= 0) return {};

        const qint64 seconds = std::max<qint64>(0, QDateTime::fromMSecsSinceEpoch(ms).secsTo(QDateTime::currentDateTime()));
        if (seconds < 60) return text("label.listJustNow");
        if (seconds < 3600) return text("label.listMinutes").arg(seconds / 60);
        if (seconds < 86400) return text("label.listHours").arg(seconds / 3600);
        if (seconds < 14 * 86400) return text("label.listDays").arg(seconds / 86400);
        return QLocale().toString(QDateTime::fromMSecsSinceEpoch(ms).date(), QStringLiteral("d MMM"));
    }

}

ListController::ListController(ChatPage* page, UiController* uiController, MessageController* messageController,
                               network::SocketManager* socketManager, session::ClientSession* session,
                               ThreadController* threadController, NotificationController* notifications,
                               ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), page_(page), uiController_(uiController), messageController_(messageController),
      socketManager_(socketManager), session_(session), threadController_(threadController),
      notifications_(notifications), prompts_(prompts) {
    Q_ASSERT(page_ && uiController_ && messageController_ && socketManager_ && session_ && threadController_ && notifications_ && prompts_);

    summary_ = new SidePanel(page_);
    page_->addSidePanel(summary_);
    panel_ = new ListItemPanel(page_);
    page_->addSidePanel(panel_);

    viewTimer_ = new QTimer(this);
    viewTimer_->setSingleShot(true);
    viewTimer_->setInterval(0);
    connect(viewTimer_, &QTimer::timeout, this, &ListController::applyView);
}

bool ListController::listOpen() const {
    const quint64 channel = session_->currentChannelId();
    return session_->currentDmPeerId().isEmpty() && channel != 0 && session_->threadParent(channel) == 0
        && session_->channelType(channel) == model::ChannelType::List;
}

void ListController::connectSignals() {
    ListView* view = page_->listView();
    ChannelBar* bar = page_->channelBar();

    // After the channel is open and its bar says so.
    auto later = [this] { QMetaObject::invokeMethod(this, &ListController::placeChanged, Qt::QueuedConnection); };
    connect(session_, &session::ClientSession::currentChannelChanged, this, later);
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, later);
    connect(session_, &session::ClientSession::permissionsChanged, this, later);
    connect(session_, &session::ClientSession::cleared, this, [this] {
        channel_.clear();
        items_.clear();
        open_.clear();
        known_ = false;
        if (page_ && (page_->sidePanel() == summary_ || page_->sidePanel() == panel_)) page_->setSidePanel(nullptr);
    });

    // The bar: the views, and "New item".
    connect(bar, &ChannelBar::tabClicked, this, [this](int index) {
        if (!listOpen()) return;
        modes_.insert(channel_, index);
        page_->listView()->setMode(static_cast<ListView::Mode>(std::clamp(index, 0, 2)));
    });
    connect(bar->actionButton(), &QPushButton::clicked, this, [this, bar] {
        if (bar->actionButton()->property("owner").toString() != QLatin1String(kOwner)) return;
        newItem(columnIds_.value(0));
    });

    // The view.
    connect(view, &ListView::itemActivated, this, &ListController::openItem);
    connect(view, &ListView::addRequested, this, &ListController::newItem);
    connect(view, &ListView::moveRequested, this, [this](const QString& id, const QString& column, int index) {
        send(MAGIC_LIST_MOVE, QJsonObject{ {"itemId", id}, {"column", column}, {"index", index} });
    });
    connect(view, &ListView::checkToggled, this, [this](const QString& id, bool done) {
        // Done is the last column; not done any more, the first.
        if (columnIds_.isEmpty()) return;
        send(MAGIC_LIST_MOVE, QJsonObject{ {"itemId", id}, {"column", done ? columnIds_.last() : columnIds_.first()}, {"index", 0} });
    });

    // A picture fetched for someone the board shows: the cards, not the board, drawn again.
    if (UsersTreeModel* users = uiController_->getUsersTreeModel()) {
        connect(users, &QStandardItemModel::dataChanged, this, [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
            if (roles.isEmpty() || roles.contains(UsersTreeModel::AvatarBase64Role)) refreshPictures();
        });
        connect(users, &QStandardItemModel::rowsInserted, this, &ListController::refreshPictures);
    }

    // The open item's panel.
    connect(panel_, &ListItemPanel::closeRequested, this, [this] { openItem(QString()); });
    connect(panel_, &ListItemPanel::columnPicked, this, [this](const QString& column) {
        send(MAGIC_LIST_MOVE, QJsonObject{ {"itemId", open_}, {"column", column}, {"index", 0} });
    });
    connect(panel_, &ListItemPanel::assigneePicked, this, [this](quint64 userId) {
        if (userId == static_cast<quint64>(session_->user().userId())) selfAssigned_ << open_;
        send(MAGIC_LIST_EDIT, QJsonObject{ {"itemId", open_}, {"assignee", QString::number(userId)} });
    });
    connect(panel_, &ListItemPanel::duePicked, this, [this](const QString& due) {
        send(MAGIC_LIST_EDIT, QJsonObject{ {"itemId", open_}, {"due", due} });
    });
    connect(panel_, &ListItemPanel::labelPicked, this, [this](const QString& label) {
        send(MAGIC_LIST_EDIT, QJsonObject{ {"itemId", open_}, {"label", label} });
    });
    connect(panel_, &ListItemPanel::voteToggled, this, [this](bool on) {
        send(MAGIC_LIST_VOTE, QJsonObject{ {"itemId", open_}, {"on", on} });
    });
    connect(panel_, &ListItemPanel::checkToggled, this, [this](int index, bool done) {
        send(MAGIC_LIST_CHECK, QJsonObject{ {"itemId", open_}, {"index", index}, {"done", done} });
    });

    // Subtasks added or removed where they are: the item's words sealed again with them, the ticks to match.
    auto saveSubtasks = [this](const QStringList& subtasks, const QVector<bool>& checks) {
        const auto it = items_.constFind(open_);
        if (it == items_.constEnd() || !openLoaded_ || !mayChange(it->info)) return;

        lists::ItemText words = openText_;
        words.checklist = subtasks;
        QJsonArray ticks;
        for (bool c : checks) ticks.append(c);
        send(MAGIC_LIST_EDIT, QJsonObject{ {"itemId", open_}, {"checks", ticks},
                                           {"content", seal(QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact)))} });
    };
    connect(panel_, &ListItemPanel::subtaskAdded, this, [this, saveSubtasks](const QString& words) {
        const auto it = items_.constFind(open_);
        if (it == items_.constEnd() || openText_.checklist.size() >= lists::kMaxChecklist) return;
        QVector<bool> checks = it->info.checks;
        checks.resize(openText_.checklist.size());
        saveSubtasks(openText_.checklist + QStringList{ words.left(lists::kMaxChecklistChars) }, checks << false);
    });
    connect(panel_, &ListItemPanel::subtaskRemoved, this, [this, saveSubtasks](int index) {
        const auto it = items_.constFind(open_);
        if (it == items_.constEnd() || index < 0 || index >= openText_.checklist.size()) return;
        QStringList subtasks = openText_.checklist;
        QVector<bool> checks = it->info.checks;
        checks.resize(subtasks.size());
        subtasks.removeAt(index);
        checks.removeAt(index);
        saveSubtasks(subtasks, checks);
    });
    connect(panel_, &ListItemPanel::repeatPicked, this, [this](int repeat) {
        send(MAGIC_LIST_EDIT, QJsonObject{ {"itemId", open_}, {"repeat", repeat} });
    });

    connect(panel_, &ListItemPanel::sourceRequested, this, [this] {
        if (!openText_.sourceChannel.isEmpty()) emit messageRequested(openText_.sourceChannel, openText_.sourceMessage);
    });
    connect(panel_, &ListItemPanel::commentsRequested, this, &ListController::openComments);
    connect(panel_, &ListItemPanel::editRequested, this, &ListController::editItem);
    connect(panel_, &ListItemPanel::deleteRequested, this, [this] {
        const auto it = items_.constFind(open_);
        if (it == items_.constEnd() || !page_) return;
        synapsys::ui::askToConfirm(page_->window(), text("label.listDeleteTitle"), text("label.listDeleteBody").arg(it->title),
                                   [this, id = open_] { send(MAGIC_LIST_DELETE, QJsonObject{ {"itemId", id} }); });
    });

    // Who is on the server, for assigning: the open item's panel is redone
    // when someone joins, leaves or is named differently, not for presence.
    connect(messageController_, &MessageController::rosterReset, this, [this](const model::Roster& roster) {
        memberNames_.clear();
        for (const model::RosterMember& m : roster) memberNames_.insert(m.userId, m.shownName());
        if (listOpen() && !open_.isEmpty()) refreshPanel();
    });
    connect(messageController_, &MessageController::rosterChanged, this,
            [this](const QVector<model::RosterMember>& changed, const QVector<quint64>& removed) {
        bool differs = false;
        for (const quint64 id : removed) differs |= memberNames_.remove(id) > 0;
        for (const model::RosterMember& m : changed) {
            const auto it = memberNames_.constFind(m.userId);
            if (it != memberNames_.constEnd() && *it == m.shownName()) continue;
            memberNames_.insert(m.userId, m.shownName());
            differs = true;
        }
        if (differs && listOpen() && !open_.isEmpty()) refreshPanel();
    });

    connect(messageController_, &MessageController::listFrame, this, &ListController::handleFrame);
    connect(messageController_, &MessageController::threadChanged, this, [this](const synapsys::model::Thread& t, const QString&) {
        // A comment more on an item here.
        for (auto it = items_.begin(); it != items_.end(); ++it)
            if (it->info.threadId == t.id && it->info.comments != t.messageCount) {
                it->info.comments = t.messageCount;
                if (it.key() == open_) refreshPanel();
            }
    });
    connect(socketManager_, &network::SocketManager::reconnected, this, [this] {
        if (listOpen()) send(MAGIC_LIST_GET, QJsonObject{ {"channelId", channel_} });
    });
}

// --- Where the reader is ---------------------------------------------------------

void ListController::placeChanged() {
    if (!page_) return;
    ChannelBar* bar = page_->channelBar();
    QPushButton* action = bar->actionButton();

    if (!listOpen()) {
        if (action->property("owner").toString() == QLatin1String(kOwner)) {
            action->hide();
            action->setProperty("owner", QVariant());
        }
        if (page_->sidePanel() == summary_ || page_->sidePanel() == panel_) page_->setSidePanel(nullptr);
        channel_.clear();
        return;
    }

    const quint64 channel = session_->currentChannelId();
    action->setProperty("owner", QString::fromLatin1(kOwner));
    action->setText(text("button.listNewItem"));
    action->setVisible(session_->canIn(channel, model::CreateListItems));

    const QString id = QString::number(channel);
    const int mode = modes_.value(id, 0);
    bar->setTabs({ text("tab.listBoard"), text("tab.listTable"), text("tab.listChecklist") }, mode);
    page_->listView()->setMode(static_cast<ListView::Mode>(mode));
    page_->listView()->setCanWrite(session_->canIn(channel, model::CreateListItems) || session_->canIn(channel, model::ManageListItems));

    if (id == channel_) {
        // Only what may be done here changed.
        refreshView();
        refreshPanel();
        return;
    }

    // Another list: its items from the start, nothing open.
    channel_ = id;
    items_.clear();
    columnIds_.clear();
    settings_ = lists::SettingsText{};
    settingsSet_ = false;
    known_ = false;
    open_.clear();
    page_->listView()->showMessage(text("label.listLoading"));
    refreshPanel();
    send(MAGIC_LIST_GET, QJsonObject{ {"channelId", channel_} });
}

void ListController::handleFrame(quint32 magic, const QJsonObject& obj) {
    if (!page_) return;

    const bool ok = obj["status"].toString() == QLatin1String("success");
    const QString error = ok ? QString() : messageController_->getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED")));

    switch (magic) {
        case MAGIC_LIST_GET_RESPONSE:
            if (obj["channelId"].toString() != channel_) break;
            if (ok) showList(obj);
            else page_->listView()->showMessage(error);
            break;

        case MAGIC_LIST_ITEM_RESPONSE:
            if (ok) showItem(obj);
            break;

        case MAGIC_LIST_UPDATE:
            applyUpdate(obj);
            break;

        case MAGIC_LIST_THREAD_RESPONSE:
            if (ok && obj["itemId"].toString() == open_) threadController_->open(obj["threadId"].toString());
            else if (!ok) prompts_->warn(text("messageBox.listFailed.title"), error);
            break;

        case MAGIC_LIST_CREATE_RESPONSE: {
            // What changed reaches everyone, this account too; a new one opens once it is here, in the list open.
            // One made from a message is said to be in its list.
            const QString list = obj["channelId"].toString();
            const bool fromMessage = addedFromMessage_.value(list) > 0;
            if (fromMessage && --addedFromMessage_[list] == 0) addedFromMessage_.remove(list);
            if (!ok) prompts_->warn(text("messageBox.listFailed.title"), error);
            else if (list == channel_ && listOpen()) openItem(obj["itemId"].toString());
            else if (fromMessage)
                prompts_->info(text("messageBox.listAdded.title"),
                               text("messageBox.listAdded.body").arg(uiController_->getMessageModel()->nameForChannelId(list.toULongLong())));
            break;
        }

        case MAGIC_LIST_VOTE_RESPONSE:
            // Whether this account voted comes back only to it: the count
            // goes to everyone, who voted to nobody.
            if (ok) {
                const QString id = obj["itemId"].toString();
                if (!items_.contains(id)) break;
                items_[id].info.votes = std::max(0, obj["votes"].toInt());
                items_[id].info.voted = obj["on"].toBool();
                refreshCard(id);
                if (id == open_) refreshPanel();
                break;
            }

            // Refused (asked too often, no right to, the item gone): said, as every other answer is.
            prompts_->warn(text("messageBox.listFailed.title"), error);
            break;

        case MAGIC_LIST_TEMPLATES_RESPONSE:
            if (!templatesAsked_ || obj["channelId"].toString() != channel_) break;
            templatesAsked_ = false;
            if (ok) showTemplates(obj);
            else prompts_->warn(text("messageBox.listFailed.title"), error);
            break;

        case MAGIC_LIST_TEMPLATE_SAVE_RESPONSE:
            if (ok) prompts_->info(text("messageBox.listTemplateSaved.title"), text("messageBox.listTemplateSaved.body"));
            else prompts_->warn(text("messageBox.listFailed.title"), obj["error"].toString() == QLatin1String("TEMPLATE_LIMIT")
                                ? text("label.listTemplateLimit").arg(lists::kMaxTemplates) : error);
            break;

        case MAGIC_LIST_TEMPLATE_DELETE_RESPONSE:
        case MAGIC_LIST_TEMPLATE_APPLY_RESPONSE:
            // What changed reaches everyone as MAGIC_LIST_UPDATE; only a refusal is said here.
            if (!ok) prompts_->warn(text("messageBox.listFailed.title"), error);
            break;

        case MAGIC_LIST_EDIT_RESPONSE:
        case MAGIC_LIST_MOVE_RESPONSE:
        case MAGIC_LIST_CHECK_RESPONSE:
        case MAGIC_LIST_DELETE_RESPONSE:
        case MAGIC_LIST_SETTINGS_SAVE_RESPONSE:
            if (!ok) {
                prompts_->warn(text("messageBox.listFailed.title"), error);
                // What was dragged or ticked goes back to where it is.
                refreshView();
                refreshPanel();
            }
            break;

        default:
            break;
    }
}

void ListController::showList(const QJsonObject& answer) {
    // Its columns and labels: sealed, by the list's own ids.
    const QString sealed = answer["settings"].toString();
    settingsSet_ = !sealed.isEmpty();
    settings_ = settingsSet_ ? lists::SettingsText::fromJson(QJsonDocument::fromJson(unseal(sealed).toUtf8()).object())
                             : lists::SettingsText{};
    columnIds_.clear();
    for (const QJsonValue& v : answer["columnIds"].toArray())
        if (lists::isId(v.toString())) columnIds_ << v.toString();

    items_.clear();
    for (const QJsonValue& v : answer["items"].toArray()) {
        // No more than a list holds.
        if (items_.size() >= lists::kMaxItems) break;
        Item item;
        item.info = lists::ItemInfo::fromJson(v.toObject());
        if (item.info.id == 0) continue;
        item.title = synapsys::text::displayName(unseal(item.info.title), lists::kMaxTitleChars);
        items_.insert(QString::number(item.info.id), item);
    }
    known_ = true;

    if (!open_.isEmpty() && !items_.contains(open_)) open_.clear();
    refreshView();
    refreshPanel();
}

void ListController::applyUpdate(const QJsonObject& update) {
    if (update["channelId"].toString() != channel_ || !known_) return;
    const QString change = update["change"].toString();
    const quint64 me = static_cast<quint64>(session_->user().userId());

    if (change == QLatin1String("item")) {
        const QJsonObject json = update["item"].toObject();
        Item item;
        item.info = lists::ItemInfo::fromJson(json);
        if (item.info.id == 0) return;
        const QString id = QString::number(item.info.id);
        item.title = synapsys::text::displayName(unseal(item.info.title), lists::kMaxTitleChars);

        // Whether this account voted is its own to know: kept from before.
        const auto before = items_.constFind(id);
        if (before != items_.constEnd()) item.info.voted = before->info.voted;

        // Given to this account by somebody else: told. One it gave itself, here or as it made it, not.
        const bool isNew = before == items_.constEnd();
        const bool newlyMine = item.info.assignee == me && (isNew || before->info.assignee != me);
        const bool ownDoing = selfAssigned_.removeAll(id) > 0 || (isNew && item.info.createdBy == me && selfAssigned_.removeOne(QString()));
        if (newlyMine && !ownDoing) notifications_->onItemAssigned(channel_, item.title);

        items_.insert(id, item);
        refreshCard(id);
        if (id == open_) send(MAGIC_LIST_ITEM, QJsonObject{ {"itemId", id} });
        return;
    }

    if (change == QLatin1String("moved")) {
        for (const QJsonValue& v : update["places"].toArray()) {
            const QJsonObject place = v.toObject();
            const QString id = place["id"].toString();
            if (!items_.contains(id) || !lists::isId(place["column"].toString())) continue;
            items_[id].info.column = place["column"].toString();
            items_[id].info.position = std::max(0, place["position"].toInt());
        }
        refreshView();
        if (items_.contains(open_)) send(MAGIC_LIST_ITEM, QJsonObject{ {"itemId", open_} });
        return;
    }

    if (change == QLatin1String("vote")) {
        const QString id = update["itemId"].toString();
        if (!items_.contains(id)) return;
        items_[id].info.votes = std::max(0, update["votes"].toInt());
        refreshCard(id);
        if (id == open_) refreshPanel();
        return;
    }

    if (change == QLatin1String("deleted")) {
        const QString id = update["itemId"].toString();
        items_.remove(id);
        if (id == open_) open_.clear();
        refreshView();
        refreshPanel();
        return;
    }

    if (change == QLatin1String("settings")) send(MAGIC_LIST_GET, QJsonObject{ {"channelId", channel_} });
}

void ListController::showItem(const QJsonObject& answer) {
    if (answer["channelId"].toString() != channel_) return;

    const lists::ItemInfo info = lists::ItemInfo::fromJson(answer["item"].toObject());
    const QString id = QString::number(info.id);
    if (id != open_) return;

    // The board's copy brought up to date, this account's vote with it.
    Item item;
    item.info = info;
    item.title = synapsys::text::displayName(unseal(info.title), lists::kMaxTitleChars);
    items_.insert(id, item);

    openText_ = lists::ItemText::fromJson(QJsonDocument::fromJson(unseal(answer["content"].toString()).toUtf8()).object());
    openActivity_.clear();
    for (const QJsonValue& v : answer["activity"].toArray()) openActivity_.append(lists::Activity::fromJson(v.toObject()));
    openLoaded_ = true;
    refreshCard(id);
    refreshPanel();
}

// --- Drawing ---------------------------------------------------------------------

QVector<lists::SettingsText::Entry> ListController::columns() const {
    QVector<lists::SettingsText::Entry> out;
    static const char* names[] = { "label.listColumnIdeas", "label.listColumnPlanned", "label.listColumnProgress", "label.listColumnDone" };
    for (const QString& id : columnIds_) {
        if (const auto e = lists::SettingsText::find(settings_.columns, id)) {
            out.append(*e);
            continue;
        }
        // One every list starts with, in this language; any other, by its id until its name is known.
        const int place = int(lists::defaultColumnIds().indexOf(id));
        out.append({ id, place >= 0 ? text(names[place]) : id, place >= 0 ? lists::defaultColumnColour(place) : 0 });
    }
    return out;
}

QVector<QPair<quint64, QString>> ListController::members() const {
    QVector<QPair<quint64, QString>> out;
    for (auto it = memberNames_.constBegin(); it != memberNames_.constEnd(); ++it) {
        const quint64 id = it.key();
        const QString name = nameOf(id);
        if (!name.isEmpty()) out.append({ id, name });
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.second.compare(b.second, Qt::CaseInsensitive) < 0; });
    return out;
}

ListView::Card ListController::cardOf(const QString& id, const Item& item) const {
    const lists::ItemInfo& i = item.info;
    ListView::Card c;
    c.id = id;
    c.column = columnIds_.contains(i.column) ? i.column : columnIds_.value(0);
    c.position = i.position;
    c.title = item.title.isEmpty() ? text("label.listUntitled") : item.title;
    if (const auto label = lists::SettingsText::find(settings_.labels, i.label)) {
        c.label = label->name;
        c.labelColour = QColor(lists::colourOf(label->colour));
    }
    c.votes = i.votes;
    c.voted = i.voted;
    if (i.assignee != 0) {
        c.assignee = nameOf(i.assignee);
        c.assigneeUsername = uiController_->getMessageModel()->usernameForUserId(i.assignee);
    }
    const QDate due = QDate::fromString(i.due, Qt::ISODate);
    c.due = due.isValid() ? QLocale().toString(due, QStringLiteral("d MMM")) : QString();
    c.dueSort = i.due;
    c.checksDone = i.done();
    c.checksTotal = int(i.checks.size());
    c.repeats = i.repeat != lists::NoRepeat && !i.due.isEmpty();
    return c;
}

void ListController::refreshView() {
    // Asked for in bursts (a template applied, a drag, a reflex): drawn once, when they are over.
    viewAll_ = true;
    viewTimer_->start();
}

void ListController::refreshCard(const QString& id) {
    if (!viewAll_) viewCards_.insert(id);
    viewTimer_->start();
}

void ListController::applyView() {
    if (!page_ || !listOpen() || !known_) {
        viewAll_ = false;
        viewCards_.clear();
        return;
    }

    ListView* view = page_->listView();

    // Cards that stayed where they are are changed in place; one that moved, or any other change, is the whole list.
    if (!viewAll_) {
        for (const QString& id : std::exchange(viewCards_, {})) {
            const auto it = items_.constFind(id);
            if (it == items_.constEnd() || !view->updateCard(cardOf(id, *it))) viewAll_ = true;
        }
        if (!viewAll_) {
            refreshPictures();
            return;
        }
    }
    viewAll_ = false;
    viewCards_.clear();

    QVector<ListView::Column> viewColumns;
    for (const auto& c : columns()) viewColumns.append({ c.id, c.name, QColor(lists::colourOf(c.colour)) });

    QVector<ListView::Card> cards;
    cards.reserve(items_.size());
    for (auto it = items_.constBegin(); it != items_.constEnd(); ++it) cards.append(cardOf(it.key(), *it));

    view->setItems(viewColumns, cards);
    view->setOpenItem(open_);
    refreshPictures();
    if (items_.isEmpty() && view->mode() != ListView::Mode::Board) view->showMessage(text("label.listEmpty"));
}

void ListController::refreshPictures() {
    if (!page_ || !listOpen()) return;

    QSet<quint64> wanted;
    for (const Item& item : std::as_const(items_))
        if (item.info.assignee != 0) wanted.insert(item.info.assignee);
    if (wanted.isEmpty()) {
        page_->listView()->setPictures({});
        return;
    }

    // Found by the account, shown under the name the card shows.
    QHash<QString, QString> pictures;
    UsersTreeModel* users = uiController_->getUsersTreeModel();
    for (const quint64 assignee : std::as_const(wanted)) {
        const QString shown = nameOf(assignee);
        if (pictures.contains(shown)) continue;

        const QModelIndex row = users ? users->indexOfUser(assignee) : QModelIndex();
        QString picture = row.isValid() ? row.data(UsersTreeModel::AvatarBase64Role).toString() : QString();
        if (picture.isEmpty()) {
            UiMessageModel* messages = uiController_->getMessageModel();
            picture = messages->avatarForName(messages->usernameForUserId(assignee));
        }
        if (!picture.isEmpty()) pictures.insert(shown, picture);
    }

    page_->listView()->setPictures(pictures);
}

void ListController::refreshPanel() {
    if (!page_ || !listOpen()) return;

    const quint64 channel = session_->currentChannelId();

    // An item open: it, beside the board.
    const auto it = items_.constFind(open_);
    if (it != items_.constEnd()) {
        const lists::ItemInfo& info = it->info;
        ListItemPanel::Data d;
        d.title = it->title;
        d.loading = !openLoaded_;
        d.body = openText_.body;
        if (!openText_.sourceChannel.isEmpty())
            d.source = uiController_->getMessageModel()->nameForChannelId(openText_.sourceChannel.toULongLong());
        d.checklist = openText_.checklist;
        d.checks = info.checks;
        for (const auto& c : columns()) d.columns.append({ c.id, c.name });
        d.column = info.column;
        for (const auto& l : settings_.labels) d.labels.append({ l.id, l.name });
        d.label = info.label;
        d.members = members();
        d.assignee = info.assignee;
        d.assigneeName = nameOf(info.assignee);
        d.due = info.due;
        d.repeat = info.repeat;
        if (info.repeat != lists::NoRepeat && !columns().isEmpty()) {
            // Where and when it comes back, as the server will count it.
            const QDate next = QDate::fromString(lists::nextDue(info.due, info.repeat, QDateTime::currentDateTimeUtc().date()), Qt::ISODate);
            d.nextColumn = columns().first().name;
            if (next.isValid())
                d.nextDue = QLocale().toString(next, next.year() == QDate::currentDate().year() ? QStringLiteral("d MMM") : QStringLiteral("d MMM yyyy"));
        }
        d.votes = info.votes;
        d.voted = info.voted;
        d.comments = info.comments;
        d.mayChange = mayChange(info);
        d.mayVote = session_->canIn(channel, model::SendMessages);
        d.mayComment = d.mayVote;

        // What happened to it, in words, newest first.
        const auto cols = columns();
        auto columnName = [&cols](const QString& id) {
            for (const auto& c : cols) if (c.id == id) return c.name;
            return id;
        };

        for (const lists::Activity& a : std::as_const(openActivity_)) {
            const QString who = nameOf(a.by);
            const QString when = agoText(a.atMs);
            QString line;
            if (a.kind == QLatin1String("created"))        line = text("label.listActCreated").arg(who);
            else if (a.kind == QLatin1String("moved"))     line = text("label.listActMoved").arg(who, columnName(a.to));
            else if (a.kind == QLatin1String("assigned"))  line = a.to == QLatin1String("0") ? text("label.listActUnassigned").arg(who)
                                                                 : text("label.listActAssigned").arg(who, nameOf(a.to.toULongLong()));
            else if (a.kind == QLatin1String("due"))       line = a.to.isEmpty() ? text("label.listActDueCleared").arg(who)
                                                                 : text("label.listActDue").arg(who, a.to);
            else if (a.kind == QLatin1String("label"))     line = text("label.listActLabel").arg(who);
            else if (a.kind == QLatin1String("checked"))   line = text("label.listActChecked").arg(who);
            else if (a.kind == QLatin1String("unchecked")) line = text("label.listActUnchecked").arg(who);
            else if (a.kind == QLatin1String("repeat"))    line = a.to == QLatin1String("0") ? text("label.listActRepeatOff").arg(who)
                                                                 : text("label.listActRepeat").arg(who, listRepeatNames().value(a.to.toInt()));
            else if (a.kind == QLatin1String("repeated"))  line = text("label.listActRepeated").arg(who, a.to);
            else                                           line = text("label.listActEdited").arg(who);
            d.activity << (when.isEmpty() ? line : line + QStringLiteral(" · ") + when);
        }

        panel_->setData(d);
        page_->setSidePanel(panel_);
        return;
    }

    // Nothing open: the list's columns and labels, and who sets them.
    summary_->clear();
    summary_->setTitle(text("label.panelListTitle"));
    QVBoxLayout* columnsSection = summary_->addSection(text("label.listColumnsHeading"));
    QStringList names;
    for (const auto& c : columns()) {
        int count = 0;
        for (const Item& item : std::as_const(items_)) count += item.info.column == c.id ? 1 : 0;
        names << QStringLiteral("%1 · %2").arg(c.name, QString::number(count));
    }
    columnsSection->addWidget(plainLabel(names.join(QLatin1Char('\n')), "sidePanelText", summary_));

    QVBoxLayout* labelsSection = summary_->addSection(text("label.listLabelsHeading"));
    QStringList labelNames;
    for (const auto& l : settings_.labels) labelNames << l.name;
    labelsSection->addWidget(plainLabel(labelNames.isEmpty() ? text("label.listNoLabels") : labelNames.join(QStringLiteral(" · ")),
                                        labelNames.isEmpty() ? "sidePanelMuted" : "sidePanelText", summary_));
    // Beside the title, as the inbox has Mark all read.
    if (session_->canIn(channel, model::ManageChannels)) {
        QPushButton* edit = summary_->addAction(text("button.panelEdit"));
        edit->setToolTip(text("button.listEditSettings"));
        connect(edit, &QPushButton::clicked, this, &ListController::editSettings);
    }
    labelsSection->addWidget(plainLabel(text("label.listPickHint"), "sidePanelMuted", summary_));
    page_->setSidePanel(summary_);
}

// --- Acting ----------------------------------------------------------------------

void ListController::openItem(const QString& itemId) {
    if (!page_ || !listOpen()) return;

    if (itemId != open_) {
        open_ = itemId;
        openText_ = lists::ItemText{};
        openActivity_.clear();
        openLoaded_ = false;
    }
    page_->listView()->setOpenItem(open_);
    refreshPanel();
    if (!open_.isEmpty()) send(MAGIC_LIST_ITEM, QJsonObject{ {"itemId", open_} });
}

void ListController::newItem(const QString& columnId) {
    if (!page_ || !listOpen() || !session_->canIn(session_->currentChannelId(), model::CreateListItems)) return;

    ListItemDialog::Choices choices;
    for (const auto& c : columns()) choices.columns.append({ c.id, c.name });
    for (const auto& l : settings_.labels) choices.labels.append({ l.id, l.name });
    choices.members = members();
    ListItemDialog::Values start;
    start.column = columnId.isEmpty() ? columnIds_.value(0) : columnId;

    auto* dialog = new ListItemDialog(choices, start, false);
    const QString channel = channel_;
    connect(dialog, &QDialog::accepted, this, [this, dialog, channel] {
        if (channel != channel_) return;
        const ListItemDialog::Values v = dialog->values();

        lists::ItemText words;
        words.body = v.body;
        words.checklist = v.checklist;
        QJsonArray checks;
        for (bool c : v.checks) checks.append(c);

        QJsonObject request{ {"channelId", channel}, {"column", v.column}, {"title", seal(v.title)},
                             {"content", seal(QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact)))},
                             {"checks", checks} };
        if (!v.label.isEmpty()) request["label"] = v.label;
        if (v.assignee != 0) {
            request["assignee"] = QString::number(v.assignee);
            if (v.assignee == static_cast<quint64>(session_->user().userId())) selfAssigned_ << QString();
        }
        if (!v.due.isEmpty()) request["due"] = v.due;
        if (v.repeat != lists::NoRepeat) request["repeat"] = v.repeat;
        send(MAGIC_LIST_CREATE, request);
    });
    synapsys::ui::Overlay::open(dialog, page_->window());
}

void ListController::editItem() {
    const auto it = items_.constFind(open_);
    if (!page_ || it == items_.constEnd() || !mayChange(it->info) || !openLoaded_) return;

    ListItemDialog::Choices choices;
    for (const auto& c : columns()) choices.columns.append({ c.id, c.name });
    for (const auto& l : settings_.labels) choices.labels.append({ l.id, l.name });
    choices.members = members();
    ListItemDialog::Values start;
    start.title = it->title;
    start.body = openText_.body;
    start.checklist = openText_.checklist;
    start.checks = it->info.checks;
    start.column = it->info.column;
    start.label = it->info.label;
    start.assignee = it->info.assignee;
    start.due = it->info.due;
    start.repeat = it->info.repeat;

    auto* dialog = new ListItemDialog(choices, start, true);
    const QString id = open_;
    connect(dialog, &QDialog::accepted, this, [this, dialog, id, start] {
        if (!items_.contains(id)) return;
        const ListItemDialog::Values v = dialog->values();

        lists::ItemText words;
        words.body = v.body;
        words.checklist = v.checklist;
        QJsonArray checks;
        for (bool c : v.checks) checks.append(c);

        // Everything it says, and only the fields that changed.
        QJsonObject request{ {"itemId", id}, {"title", seal(v.title)}, {"threadName", v.title.left(model::kThreadNameMax)},
                             {"content", seal(QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact)))},
                             {"checks", checks} };
        if (v.label != start.label) request["label"] = v.label;
        if (v.assignee != start.assignee) {
            request["assignee"] = QString::number(v.assignee);
            if (v.assignee == static_cast<quint64>(session_->user().userId())) selfAssigned_ << id;
        }
        if (v.due != start.due) request["due"] = v.due;
        if (v.repeat != start.repeat) request["repeat"] = v.repeat;
        send(MAGIC_LIST_EDIT, request);
    });
    synapsys::ui::Overlay::open(dialog, page_->window());
}

void ListController::editSettings() {
    if (!page_ || !listOpen() || !session_->canIn(session_->currentChannelId(), model::ManageChannels)) return;

    // What it has: its own, or the four it started with, named in this language.
    lists::SettingsText current = settings_;
    current.columns = columns();

    auto* dialog = new ListSettingsDialog(current);
    const QString channel = channel_;
    connect(dialog, &ListSettingsDialog::templatesRequested, this, [this, channel] { if (channel == channel_) requestTemplates(); });
    connect(dialog, &ListSettingsDialog::saveTemplateRequested, this, [this, channel] { if (channel == channel_) saveTemplate(); });
    connect(dialog, &QDialog::accepted, this, [this, dialog, channel] {
        if (channel != channel_) return;
        const lists::SettingsText next = dialog->settings();
        if (next.columns.isEmpty()) return;

        QStringList columnIds, labelIds;
        for (const auto& c : next.columns) columnIds << c.id;
        for (const auto& l : next.labels) labelIds << l.id;
        const QString sealed = seal(QString::fromUtf8(QJsonDocument(next.toJson()).toJson(QJsonDocument::Compact)));
        if (sealed.size() > lists::kMaxSealedSettingsChars) {
            prompts_->warn(text("messageBox.listFailed.title"), text("label.listSettingsTooLong"));
            return;
        }
        send(MAGIC_LIST_SETTINGS_SAVE, QJsonObject{ {"channelId", channel}, {"content", sealed},
                                                     {"columnIds", QJsonArray::fromStringList(columnIds)},
                                                     {"labelIds", QJsonArray::fromStringList(labelIds)} });
    });
    synapsys::ui::Overlay::open(dialog, page_->window());
}

void ListController::addFromMessage(quint64 listId, const QString& channelId, const QString& messageId, const QString& words) {
    const QString list = QString::number(listId);
    if (listId == 0 || !session_->canIn(listId, model::CreateListItems) || !messageController_->hasChannelKey(list)) return;

    // What it says, as it would be typed: a sticker or only files by what they are, emoji and mentions by name, files left out.
    namespace markup = synapsys::utils::MessageMarkup;
    UiMessageModel* names = uiController_->getMessageModel();
    QString said = markup::body(words);
    if (said.trimmed().isEmpty() || synapsys::model::expressions::stickerTokenPattern().match(said).hasMatch())
        said = MessageDocument::plainExcerpt(words, [names](quint64 id) { return names->nameForUserId(id); }, lists::kMaxTitleChars);
    else
        said = markup::decodeMentions(synapsys::utils::ExpressionCatalog::withNames(said),
            [names](quint64 id) { return names->usernameForUserId(id); },
            [names](quint64 id) { return names->nameForChannelId(id); },
            [names](quint64 id) { return names->nameForRoleId(id); });


    // The first line that says something, as the title; the words as the description, and the way back.
    QString title;
    for (const QString& line : said.split(QLatin1Char('\n'))) {
        title = line.simplified();
        if (!title.isEmpty()) break;
    }
    if (title.isEmpty()) return;

    lists::ItemText item;
    item.body = said.trimmed().left(lists::kMaxBodyChars);
    item.sourceChannel = channelId;
    item.sourceMessage = messageId;

    // Sealed under the list's key, which is not the channel's the message is in.
    QString sealedTitle, sealedContent;
    try {
        NCCrypt crypt(messageController_->getChannelKey(list));
        sealedTitle = QString::fromStdString(crypt.msgEncrypt(title.left(lists::kMaxTitleChars).toStdString()));
        sealedContent = QString::fromStdString(crypt.msgEncrypt(QJsonDocument(item.toJson()).toJson(QJsonDocument::Compact).toStdString()));
    } catch (const std::exception&) {
        return;
    }
    if (sealedTitle.size() > lists::kMaxSealedTitleChars || sealedContent.size() > lists::kMaxSealedContentChars) {
        prompts_->warn(text("messageBox.listFailed.title"), text("label.listMessageTooLong"));
        return;
    }

    ++addedFromMessage_[list];
    send(MAGIC_LIST_CREATE, QJsonObject{ {"channelId", list}, {"column", QString()}, {"title", sealedTitle},
                                         {"content", sealedContent}, {"checks", QJsonArray()} });
}

void ListController::requestTemplates() {
    if (!page_ || !listOpen() || !session_->canIn(session_->currentChannelId(), model::ManageChannels)) return;
    templatesAsked_ = true;
    send(MAGIC_LIST_TEMPLATES, QJsonObject{ {"channelId", channel_} });
}

void ListController::showTemplates(const QJsonObject& answer) {
    // The built-in ones, then the server's, oldest first; each as it would be kept.
    const quint64 me = static_cast<quint64>(session_->user().userId());
    const bool serverWide = session_->can(model::ManageChannels);
    QVector<ListTemplatesDialog::Choice> choices;
    for (const QJsonObject& t : utils::builtInListTemplates())
        if (const auto content = lists::templateFrom(t)) choices.append({ QString(), *content, QString(), false });
    for (const QJsonValue& v : answer["templates"].toArray()) {
        if (choices.size() >= 4 + lists::kMaxTemplates) break;
        const QJsonObject t = v.toObject();
        const auto content = lists::templateFrom(t["template"].toObject());
        const quint64 by = t["createdBy"].toString().toULongLong();
        if (!content || t["id"].toString().isEmpty()) continue;
        choices.append({ t["id"].toString(), *content, nameOf(by), by == me || serverWide });
    }

    auto* dialog = new ListTemplatesDialog(choices);
    const QString channel = channel_;
    connect(dialog, &ListTemplatesDialog::deleteRequested, this, [this, channel](const QString& id) {
        send(MAGIC_LIST_TEMPLATE_DELETE, QJsonObject{ {"channelId", channel}, {"templateId", id} });
    });
    connect(dialog, &QDialog::accepted, this, [this, dialog, channel] {
        if (channel != channel_) return;
        const QJsonObject content = dialog->chosen().content;

        // What it changes, said first: the columns go by place, so what is in them stays where it is.
        const int samples = int(content["items"].toArray().size());
        synapsys::ui::askToConfirm(page_->window(), text("label.listApplyTitle").arg(content["name"].toString()),
                                   samples > 0 ? text("label.listApplyBody").arg(samples == 1
                                                     ? QCoreApplication::translate("ListDialogs", "label.listOneItem")
                                                     : QCoreApplication::translate("ListDialogs", "label.listItemsN").arg(samples))
                                               : text("label.listApplyBodyNoItems"),
                                   [this, content, channel] { if (channel == channel_) applyTemplate(content); });
    });
    synapsys::ui::Overlay::open(dialog, page_->window());
}

void ListController::applyTemplate(const QJsonObject& content) {
    const quint64 channel = session_->currentChannelId();
    if (!listOpen() || !session_->canIn(channel, model::ManageChannels)) return;

    // Each column takes the id of the one in its place, so items stay put; labels are new.
    lists::SettingsText next;
    QStringList taken = columnIds_;
    const QJsonArray columns = content["columns"].toArray();
    for (int i = 0; i < columns.size(); ++i) {
        const QString id = i < columnIds_.size() ? columnIds_[i] : listFreshId(taken);
        taken << id;
        next.columns.append({ id, columns[i].toObject()["name"].toString(), columns[i].toObject()["colour"].toInt() });
    }
    for (const auto& l : settings_.labels) taken << l.id;
    for (const QJsonValue& v : content["labels"].toArray()) {
        const QString id = listFreshId(taken);
        taken << id;
        next.labels.append({ id, v.toObject()["name"].toString(), v.toObject()["colour"].toInt() });
    }

    QStringList columnIds, labelIds;
    for (const auto& c : next.columns) columnIds << c.id;
    for (const auto& l : next.labels) labelIds << l.id;

    // The samples, sealed like any item, nothing ticked.
    QJsonArray items;
    const bool mayAdd = session_->canIn(channel, model::CreateListItems);
    for (const QJsonValue& v : content["items"].toArray()) {
        if (!mayAdd) break;
        const QJsonObject s = v.toObject();
        lists::ItemText words;
        for (const QJsonValue& c : s["checklist"].toArray()) words.checklist << c.toString();
        QJsonArray checks;
        for (int i = 0; i < words.checklist.size(); ++i) checks.append(false);

        QJsonObject item{ {"column", columnIds.value(s["column"].toInt())}, {"title", seal(s["title"].toString())},
                          {"content", seal(QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact)))},
                          {"checks", checks} };
        if (s["label"].toInt(-1) >= 0) item["label"] = labelIds.value(s["label"].toInt());
        items.append(item);
    }

    const QString sealed = seal(QString::fromUtf8(QJsonDocument(next.toJson()).toJson(QJsonDocument::Compact)));
    if (sealed.isEmpty() || sealed.size() > lists::kMaxSealedSettingsChars) return;
    send(MAGIC_LIST_TEMPLATE_APPLY, QJsonObject{ {"channelId", channel_}, {"content", sealed},
                                                 {"columnIds", QJsonArray::fromStringList(columnIds)},
                                                 {"labelIds", QJsonArray::fromStringList(labelIds)}, {"items", items} });
}

void ListController::saveTemplate() {
    const quint64 channel = session_->currentChannelId();
    if (!page_ || !listOpen() || !session_->canIn(channel, model::ManageChannels)) return;

    auto* dialog = new ListTemplateSaveDialog(uiController_->getMessageModel()->nameForChannelId(channel), int(items_.size()));
    const QString channelId = channel_;
    connect(dialog, &QDialog::accepted, this, [this, dialog, channelId] {
        if (channelId != channel_) return;

        // Its columns and labels as they read now; its items' titles, by place, in board order.
        const auto cols = columns();
        QJsonArray columnsOut, labelsOut, itemsOut;
        for (const auto& c : cols) columnsOut.append(QJsonObject{ {"name", c.name}, {"colour", c.colour} });
        for (const auto& l : settings_.labels) labelsOut.append(QJsonObject{ {"name", l.name}, {"colour", l.colour} });

        if (dialog->withItems()) {
            QVector<const Item*> ordered;
            for (const Item& i : std::as_const(items_)) ordered.append(&i);
            const QStringList ids = [&cols] { QStringList out; for (const auto& c : cols) out << c.id; return out; }();
            std::sort(ordered.begin(), ordered.end(), [&ids](const Item* a, const Item* b) {
                const int ca = int(ids.indexOf(a->info.column)), cb = int(ids.indexOf(b->info.column));
                return ca != cb ? ca < cb : a->info.position < b->info.position;
            });
            for (const Item* i : std::as_const(ordered)) {
                if (itemsOut.size() >= lists::kMaxTemplateItems) break;
                const QString title = i->title.simplified().left(lists::kMaxTitleChars);
                int label = -1;
                for (int l = 0; l < settings_.labels.size(); ++l) if (settings_.labels[l].id == i->info.label) label = l;
                if (title.isEmpty()) continue;
                itemsOut.append(QJsonObject{ {"title", title}, {"column", std::max(0, int(ids.indexOf(i->info.column)))},
                                             {"label", label}, {"checklist", QJsonArray()} });
            }
        }

        const auto content = lists::templateFrom(QJsonObject{ {"name", dialog->name()}, {"columns", columnsOut},
                                                              {"labels", labelsOut}, {"items", itemsOut} });
        if (!content) return;
        send(MAGIC_LIST_TEMPLATE_SAVE, QJsonObject{ {"channelId", channel_}, {"template", *content} });
    });
    synapsys::ui::Overlay::open(dialog, page_->window());
}

void ListController::openComments() {
    const auto it = items_.constFind(open_);
    if (it == items_.constEnd()) return;

    // One it has opens; the first is made, named for it.
    if (it->info.threadId != 0) {
        threadController_->open(QString::number(it->info.threadId));
        return;
    }
    const QString name = (it->title.isEmpty() ? text("label.listUntitled") : it->title).left(model::kThreadNameMax);
    send(MAGIC_LIST_THREAD, QJsonObject{ {"itemId", open_}, {"name", name} });
}

// --- Helpers ---------------------------------------------------------------------

bool ListController::mayChange(const lists::ItemInfo& item) const {
    const quint64 channel = session_->currentChannelId();
    const quint64 me = static_cast<quint64>(session_->user().userId());
    if (session_->canIn(channel, model::ManageListItems)) return true;

    const bool own = item.createdBy == me || item.assignee == me;
    return own && (session_->canIn(channel, model::CreateListItems) || session_->canIn(channel, model::SendMessages));
}

QString ListController::seal(const QString& plain) const {
    if (!messageController_->hasChannelKey(channel_)) return {};
    return QString::fromStdString(NCCrypt(messageController_->getChannelKey(channel_)).msgEncrypt(plain.toStdString()));
}

QString ListController::unseal(const QString& sealed) const {
    if (sealed.isEmpty() || !messageController_->hasChannelKey(channel_)) return {};

    // Text that will not open is shown as such. An exception let out of a
    // slot would end the client of everyone who opens the list.
    try {
        return QString::fromStdString(NCCrypt(messageController_->getChannelKey(channel_)).msgDecrypt(sealed.toStdString()));
    } catch (const std::exception&) {
        return text("label.listUnreadable");
    }
}

QString ListController::nameOf(quint64 userId) const {
    if (userId == 0) return {};
    const QString name = uiController_->getMessageModel()->nameForUserId(userId);
    return name.isEmpty() ? text("label.listSomeone") : name;
}

void ListController::send(quint32 magic, const QJsonObject& request) {
    if (!socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

}
