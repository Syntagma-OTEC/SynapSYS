#include "ReflexController.h"

#include "src/controllers/chat/MessageController.h"
#include "src/model/Events.h"
#include "src/model/Lists.h"
#include "src/network/AttachmentTransfer.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/shared/NCCrypt.h"
#include "src/content/TextSanitize.h"

#include "src/ui/pages/settings/server/reflexes/ReflexUi.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonDocument>

namespace synapsys::controller {

namespace {
    constexpr int kMostChannelsKept = 1000;   ///< Channels whose commands and private answers are remembered at once.
    constexpr int kMostEventsKept = 200;      ///< Events one answer may hold: what the server lists at most.
}

ReflexController::ReflexController(MessageController* messageController, synapsys::network::SocketManager* socketManager,
                                   synapsys::session::ClientSession* session, QObject* parent)
    : QObject(parent), messageController_(messageController), socketManager_(socketManager), session_(session) {
    Q_ASSERT(messageController_ && socketManager_ && session_);
    connect(messageController_, &MessageController::reflexFrame, this, &ReflexController::handleFrame);

    // A list's columns, for whoever asked: answered as the board's answer, its channel the one asked about.
    connect(messageController_, &MessageController::listFrame, this, [this](quint32 magic, const QJsonObject& obj) {
        if (magic != MAGIC_LIST_GET_RESPONSE) return;
        const quint64 list = obj["channelId"].toString().toULongLong();
        const auto waiting = columnsWanted_.take(list);
        if (waiting.isEmpty()) return;

        QVector<QPair<QString, QString>> columns;
        if (obj["status"].toString() == QLatin1String("success") && messageController_->hasChannelKey(QString::number(list))) {
            namespace lists = synapsys::model::lists;
            lists::SettingsText settings;
            const QString sealed = obj["settings"].toString();
            if (!sealed.isEmpty()) {
                try {
                    const std::string plain = NCCrypt(messageController_->getChannelKey(QString::number(list))).msgDecrypt(sealed.toStdString());
                    settings = lists::SettingsText::fromJson(QJsonDocument::fromJson(QByteArray::fromStdString(plain)).object());
                } catch (const std::exception&) {}
            }
            static const char* defaults[] = { "label.listColumnIdeas", "label.listColumnPlanned", "label.listColumnProgress", "label.listColumnDone" };
            for (const QJsonValue& v : obj["columnIds"].toArray()) {
                const QString id = v.toString();
                if (!lists::isId(id) || columns.size() >= lists::kMaxColumns) continue;
                const auto e = lists::SettingsText::find(settings.columns, id);
                const int place = int(lists::defaultColumnIds().indexOf(id));
                columns.append({ id, e ? e->name : place >= 0 ? QCoreApplication::translate("ListController", defaults[place]) : id });
            }
        }
        for (const auto& done : waiting) done(columns);
    });

    // What may be used follows what the user may do; a new login starts with nothing.
    connect(session_, &synapsys::session::ClientSession::permissionsChanged, this, [this] {
        commands_.clear();
        requestActions();
    });
    connect(session_, &synapsys::session::ClientSession::cleared, this, &ReflexController::forget);
}

void ReflexController::forget() {
    commands_.clear();
    messageActions_ = {};
    memberActions_ = {};
    answers_.clear();
    columnsWanted_.clear();
    savesOut_.clear();
    valueSavesOut_.clear();
    emit actionsChanged();
}

void ReflexController::listColumns(quint64 listId, std::function<void(const QVector<QPair<QString, QString>>&)> done) {
    // Nothing sent, nothing waited for: a picker opened while the connection is down asks again when it is next opened.
    if (listId == 0 || !done || !socketManager_->isConnected()) return;
    const bool asked = columnsWanted_.contains(listId);
    columnsWanted_[listId].append(std::move(done));
    if (!asked) send(MAGIC_LIST_GET, QJsonObject{ {"channelId", QString::number(listId)} });
}

void ReflexController::requestList() {
    send(MAGIC_REFLEX_LIST, QJsonObject());
}

void ReflexController::requestReflex(const QString& id) {
    send(MAGIC_REFLEX_GET, QJsonObject{ {"id", id} });
}

void ReflexController::save(const QString& id, const QJsonObject& definition, bool enabled, const QString& picture,
                            bool confirmEveryone, const QString& ref) {
    QJsonObject body{ {"definition", definition}, {"enabled", enabled}, {"ref", ref} };
    savesOut_.append(ref);
    if (confirmEveryone) body["confirmEveryone"] = true;
    if (!id.isEmpty()) body["id"] = id;
    if (!picture.isNull()) body["picture"] = picture;
    send(MAGIC_REFLEX_SAVE, body);
}

void ReflexController::remove(const QString& id) {
    send(MAGIC_REFLEX_DELETE, QJsonObject{ {"id", id} });
}

void ReflexController::setEnabled(const QString& id, bool enabled, bool confirmEveryone) {
    QJsonObject body{ {"id", id}, {"enabled", enabled} };
    if (confirmEveryone) body["confirmEveryone"] = true;
    send(MAGIC_REFLEX_ENABLE, body);
}

void ReflexController::setPausedAll(bool paused) {
    send(MAGIC_REFLEX_PAUSE_ALL, QJsonObject{ {"paused", paused} });
}

synapsys::network::AttachmentTransfer* ReflexController::attachmentTransfer() const {
    return transfer_;
}

void ReflexController::setMediaUploads(synapsys::network::AttachmentTransfer* transfer, synapsys::ui::IUserPrompts* prompts) {
    transfer_ = transfer;
    prompts_ = prompts;
}

QJsonArray ReflexController::commands(quint64 channelId) {
    if (channelId == 0) return {};

    // Half a minute old at most: one asked for since is on its way.
    Commands& known = commands_[channelId];
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!known.asked && now - known.at > 30 * 1000) {
        known.asked = true;
        send(MAGIC_REFLEX_COMMANDS, QJsonObject{ {"channelId", QString::number(channelId)} });
    }
    return known.list;
}

void ReflexController::runCommand(quint64 channelId, const QString& name, const QJsonObject& options) {
    send(MAGIC_REFLEX_COMMAND, QJsonObject{ {"channelId", QString::number(channelId)}, {"name", name}, {"options", options} });
}

void ReflexController::requestActions() {
    if (session_->isAuthenticated()) send(MAGIC_REFLEX_ACTIONS, QJsonObject());
}

void ReflexController::runAction(const QString& id, const QString& messageId, const QString& userId) {
    QJsonObject body{ {"id", id} };
    if (!messageId.isEmpty()) body["messageId"] = messageId;
    else body["userId"] = userId;
    send(MAGIC_REFLEX_ACTION, body);
}

void ReflexController::dismissAnswer(quint64 channelId, const QString& localId) {
    auto it = answers_.find(channelId);
    if (it == answers_.end()) return;
    it->erase(std::remove_if(it->begin(), it->end(), [&](const QJsonObject& a) { return a.value("localId").toString() == localId; }),
              it->end());
    emit privateAnswerDismissed(channelId, localId);
}

void ReflexController::test(const QString& id, const QJsonObject& definition, const QJsonObject& pretend) {
    QJsonObject body{ {"definition", definition}, {"pretend", pretend} };
    if (!id.isEmpty()) body["id"] = id;
    send(MAGIC_REFLEX_TEST, body);
}

void ReflexController::requestHistory(const QString& id) {
    send(MAGIC_REFLEX_HISTORY, id.isEmpty() ? QJsonObject() : QJsonObject{ {"id", id} });
}

void ReflexController::stopRun(const QString& id, const QString& runId) {
    send(MAGIC_REFLEX_STOP_RUN, QJsonObject{ {"id", id}, {"runId", runId} });
}

void ReflexController::runAgain(const QString& id, const QString& runId) {
    send(MAGIC_REFLEX_RUN_AGAIN, QJsonObject{ {"id", id}, {"runId", runId} });
}

void ReflexController::runNow(const QString& id) {
    send(MAGIC_REFLEX_RUN_NOW, QJsonObject{ {"id", id} });
}

void ReflexController::requestVersions(const QString& id) {
    send(MAGIC_REFLEX_VERSIONS, QJsonObject{ {"id", id} });
}

void ReflexController::requestVersion(const QString& id, int n) {
    send(MAGIC_REFLEX_VERSION, QJsonObject{ {"id", id}, {"n", n} });
}

void ReflexController::restore(const QString& id, int n, bool confirmEveryone) {
    QJsonObject body{ {"id", id}, {"n", n} };
    if (confirmEveryone) body["confirmEveryone"] = true;
    send(MAGIC_REFLEX_RESTORE, body);
}

void ReflexController::requestValues() {
    send(MAGIC_REFLEX_VALUES, QJsonObject());
}

void ReflexController::requestEvents(quint64 calendarId, const QVector<quint64>& ids, bool byIds) {
    if (calendarId == 0) return;

    QJsonObject body{ {"channelId", QString::number(calendarId)} };
    if (byIds) {
        QJsonArray list;
        for (quint64 id : ids) list.append(QString::number(id));
        body["ids"] = list;
    }
    send(MAGIC_REFLEX_EVENTS, body);
}

void ReflexController::requestValueEntries(const QString& id) {
    send(MAGIC_REFLEX_VALUE_ENTRIES, QJsonObject{ {"id", id} });
}

void ReflexController::saveValue(const QJsonObject& value, const QString& ref) {
    QJsonObject body = value;
    body["ref"] = ref;
    valueSavesOut_.append(ref);
    send(MAGIC_REFLEX_VALUE_SAVE, body);
}

QString ReflexController::ownerOf(const QJsonObject& answer, QStringList& out) {
    const QString ref = answer.value("ref").toString();
    if (!ref.isEmpty() && out.contains(ref)) {
        out.removeOne(ref);
        return ref;
    }
    return out.isEmpty() ? QString() : out.takeFirst();
}

void ReflexController::deleteValue(const QString& id) {
    send(MAGIC_REFLEX_VALUE_DELETE, QJsonObject{ {"id", id} });
}

void ReflexController::setValue(const QString& id, const QString& user, const QJsonObject& change) {
    QJsonObject body = change;
    body["id"] = id;
    body["user"] = user;
    send(MAGIC_REFLEX_VALUE_SET, body);
}

void ReflexController::press(const QString& messageId, int button) {
    send(MAGIC_REFLEX_BUTTON, QJsonObject{ {"messageId", messageId}, {"button", button} });
}

void ReflexController::pick(const QString& messageId, const QVector<quint64>& roles) {
    QJsonArray ids;
    for (quint64 role : roles) ids.append(QString::number(role));
    send(MAGIC_REFLEX_PICK, QJsonObject{ {"messageId", messageId}, {"roles", ids} });
}

void ReflexController::answerForm(const QString& runId, const QJsonArray& answers) {
    send(MAGIC_REFLEX_FORM_ANSWER, QJsonObject{ {"runId", runId}, {"answers", answers} });
}

void ReflexController::cancelForm(const QString& runId) {
    send(MAGIC_REFLEX_FORM_CANCEL, QJsonObject{ {"runId", runId} });
}

void ReflexController::handleFrame(quint32 magic, const QJsonObject& obj) {
    const bool ok = obj.value("status").toString() == QLatin1String("success");
    switch (magic) {
        case MAGIC_REFLEX_LIST_RESPONSE:
            if (!ok) {
                emit actionFailed(obj.value("error").toString());
                break;
            }
            [[fallthrough]];
        case MAGIC_REFLEX_CHANGED:
            emit listReceived(obj.value("reflexes").toArray(), obj.value("pausedAll").toBool(), obj.value("limit").toInt(50));
            break;

        case MAGIC_REFLEX_GET_RESPONSE:
            if (ok) emit reflexReceived(obj.value("id").toString(), obj.value("definition").toObject(), obj.value("summary").toObject());
            else emit reflexFailed(obj.value("id").toString(), obj.value("error").toString());
            break;

        case MAGIC_REFLEX_SAVE_RESPONSE: {
            const QString owner = ownerOf(obj, savesOut_);
            if (ok) emit saved(obj.value("id").toString(), owner);
            else emit saveFailed(obj.value("error").toString(), obj, owner);
            break;
        }

        case MAGIC_REFLEX_DELETE_RESPONSE:
            if (ok) emit removed(obj.value("id").toString());
            else emit actionFailed(obj.value("error").toString());
            break;

        case MAGIC_REFLEX_ENABLE_RESPONSE:
            if (!ok) emit enableRefused(obj.value("id").toString(), obj.value("error").toString(), obj);
            break;

        case MAGIC_REFLEX_PAUSE_ALL_RESPONSE:
            if (!ok) emit actionFailed(obj.value("error").toString());
            break;

        case MAGIC_REFLEX_NOTICE:
            emit pausedItself(obj.value("id").toString(), obj.value("name").toString(), obj.value("reason").toString(),
                              obj.value("args").toObject());
            break;

        case MAGIC_REFLEX_COMMANDS_RESPONSE: {
            const quint64 channel = obj.value("channelId").toString().toULongLong();
            // Only so many channels remembered: a server naming endless ones fills nothing.
            if (channel == 0 || (!commands_.contains(channel) && commands_.size() >= kMostChannelsKept)) break;
            Commands& known = commands_[channel];
            // Refused (asked too often), what was known stays known; asked again a little later.
            known.asked = false;
            known.at = QDateTime::currentMSecsSinceEpoch();
            if (ok) known.list = obj.value("commands").toArray();
            emit commandsReceived(channel);
            break;
        }

        case MAGIC_REFLEX_COMMAND_RESPONSE:
            emit commandAnswered(obj.value("name").toString(), ok, ok ? QString()
                                        : synapsys::ui::reflexes::useErrorText(obj.value("error").toString(), obj.value("option").toString(),
                                                                               obj.value("retryAfter").toInt()));
            break;

        case MAGIC_REFLEX_ACTION_RESPONSE:
            if (!ok)
                emit actionRefused(synapsys::ui::reflexes::useErrorText(obj.value("error").toString(), QString(),
                                                                        obj.value("retryAfter").toInt()));
            break;

        case MAGIC_REFLEX_ACTIONS_RESPONSE:
            // Asked for, or told because the reflexes changed: the commands are asked for afresh too.
            if (!ok) break;
            commands_.clear();
            messageActions_ = obj.value("messages").toArray();
            memberActions_ = obj.value("members").toArray();
            emit actionsChanged();
            break;

        case MAGIC_REFLEX_TEST_RESPONSE:
            if (ok) emit testDone(obj.value("results").toArray());
            else emit testFailed(obj.value("error").toString(), obj);
            break;

        case MAGIC_REFLEX_HISTORY_RESPONSE: {
            // Every reflex's runs come back under id 0.
            const QString id = obj.value("id").toString();
            if (ok) emit historyReceived(id == QLatin1String("0") ? QString() : id, obj.value("runs").toArray());
            break;
        }

        case MAGIC_REFLEX_STOP_RUN_RESPONSE:
            emit runAnswered(QStringLiteral("stop"), ok ? QString() : obj.value("error").toString());
            break;
        case MAGIC_REFLEX_RUN_AGAIN_RESPONSE:
            emit runAnswered(QStringLiteral("again"), ok ? QString() : obj.value("error").toString());
            break;
        case MAGIC_REFLEX_RUN_NOW_RESPONSE:
            emit runAnswered(QStringLiteral("now"), ok ? QString() : obj.value("error").toString());
            break;

        case MAGIC_REFLEX_VERSIONS_RESPONSE:
            if (ok) emit versionsReceived(obj.value("id").toString(), obj.value("versions").toArray());
            break;
        case MAGIC_REFLEX_VERSION_RESPONSE:
            if (ok) emit versionReceived(obj.value("id").toString(), obj.value("n").toInt(), obj.value("definition").toObject(),
                                         obj.value("enabled").toBool());
            break;
        case MAGIC_REFLEX_RESTORE_RESPONSE:
            if (ok) emit restored(obj.value("id").toString());
            else emit restoreFailed(obj.value("error").toString(), obj);
            break;

        case MAGIC_REFLEX_VALUES_RESPONSE:
            if (ok) emit valuesReceived(obj.value("values").toArray(), obj.value("limit").toInt(20));
            break;
        case MAGIC_REFLEX_EVENTS_RESPONSE: {
            const quint64 calendar = obj.value("channelId").toString().toULongLong();
            if (!ok) {
                emit eventsFailed(calendar, obj.value("error").toString());
                break;
            }

            // Titles are sealed with the calendar's key; one that cannot be opened is left empty. At most as many as
            // the server may list: more is not believed.
            const QString channel = QString::number(calendar);
            const bool keyed = messageController_->hasChannelKey(channel);
            QJsonArray events;
            for (const QJsonValue& v : obj.value("events").toArray()) {
                const QJsonObject e = v.toObject();
                const quint64 id = e.value("id").toString().toULongLong();
                if (id == 0 || events.size() >= kMostEventsKept) continue;

                QString title;
                if (keyed && e.value("title").isString() && !e.value("title").toString().isEmpty()) {
                    try {
                        title = synapsys::text::displayName(
                            QString::fromStdString(NCCrypt(messageController_->getChannelKey(channel))
                                                       .msgDecrypt(e.value("title").toString().toStdString())),
                            synapsys::model::events::kMaxTitleChars);
                    } catch (const std::exception&) {
                        title.clear();
                    }
                }

                QJsonObject kept = e;
                kept["title"] = title;
                events.append(kept);
            }

            QVector<quint64> missing;
            for (const QJsonValue& v : obj.value("missing").toArray())
                if (const quint64 id = v.toString().toULongLong(); id != 0 && missing.size() < kMostEventsKept) missing.append(id);

            emit eventsReceived(calendar, obj.contains("missing"), events, obj.value("more").toBool(), missing);
            break;
        }
        case MAGIC_REFLEX_VALUE_ENTRIES_RESPONSE:
            if (ok) emit valueEntriesReceived(obj.value("id").toString(), obj.value("entries").toArray());
            break;
        case MAGIC_REFLEX_VALUE_SAVE_RESPONSE: {
            QJsonObject details = obj;
            details["ref"] = ownerOf(obj, valueSavesOut_);
            emit valueAnswered(QStringLiteral("save"), ok ? QString() : obj.value("error").toString(), details);
            break;
        }
        case MAGIC_REFLEX_VALUE_DELETE_RESPONSE:
            emit valueAnswered(QStringLiteral("delete"), ok ? QString() : obj.value("error").toString(), obj);
            break;
        case MAGIC_REFLEX_VALUE_SET_RESPONSE:
            emit valueAnswered(QStringLiteral("set"), ok ? QString() : obj.value("error").toString(), obj);
            break;

        case MAGIC_REFLEX_BUTTON_RESPONSE:
            if (!ok) emit buttonRefused(obj.value("error").toString(), obj.value("retryAfterSeconds").toInt());
            break;

        case MAGIC_REFLEX_FORM:
            if (obj.value("form").isObject())
                emit formAsked(obj.value("runId").toString(), obj.value("reflex").toObject(), obj.value("form").toObject(),
                               static_cast<qint64>(obj.value("until").toDouble()));
            break;

        case MAGIC_REFLEX_PICK_RESPONSE:
            if (!ok) emit buttonRefused(obj.value("error").toString(), obj.value("retryAfterSeconds").toInt());
            break;

        // The tree that follows says it was done; only a refusal needs saying.
        case MAGIC_REFLEX_CHANNEL_TAKEOVER_RESPONSE:
            if (!ok) emit takeOverRefused(obj.value("error").toString());
            break;

        case MAGIC_REFLEX_FORM_ANSWER_RESPONSE:
            emit formAnswered(obj.value("runId").toString(), ok ? QString() : obj.value("error").toString());
            break;

        // Closing a form needs no answer: one already gone is closed as well.
        case MAGIC_REFLEX_FORM_CANCEL_RESPONSE:
            break;

        case MAGIC_REFLEX_EPHEMERAL: {
            // Kept here only, a few at a time per channel, and never written anywhere.
            // An action on a member was used nowhere in particular: it answers where the user is.
            quint64 channel = obj.value("channelId").toString().toULongLong();
            if (channel == 0) channel = session_->currentChannelId();
            if (channel == 0 || !obj.value("text").isString()) break;
            if (!answers_.contains(channel) && answers_.size() >= kMostChannelsKept) break;
            QJsonObject answer = obj;
            answer["channelId"] = QString::number(channel);

            // A refused run says why by a code: worded here, in the reader's language. The server's own words stay for a code unknown.
            if (const QString notice = obj.value("notice").toString(); !notice.isEmpty()) {
                const quint64 open = obj.value("channel").toString().toULongLong();
                if (notice == QLatin1String("CHANNELS_OFF")) answer["text"] = tr("notice.channelsOff");
                else if (notice == QLatin1String("ALREADY_OPEN")) answer["text"] = open != 0 ? tr("notice.alreadyOpenAt").arg(QStringLiteral("<#%1>").arg(open)) : tr("notice.alreadyOpen");
                else if (notice == QLatin1String("TOO_FAST")) answer["text"] = tr("notice.tooFast");
                else if (notice == QLatin1String("CHANNEL_LIMIT")) answer["text"] = tr("notice.channelLimit");
                else if (notice == QLatin1String("NO_CHAIN")) answer["text"] = tr("notice.noChain");
            }
            answer["localId"] = QStringLiteral("local-%1").arg(++nextAnswer_);
            QVector<QJsonObject>& kept = answers_[channel];
            kept.append(answer);
            emit privateAnswerArrived(channel, answer);
            if (kept.size() > 20) {
                const QString oldest = kept.takeFirst().value("localId").toString();
                emit privateAnswerDismissed(channel, oldest);
            }
            break;
        }

        default:
            break;
    }
}

void ReflexController::takeOverChannel(quint64 channelId) {
    if (channelId != 0) send(MAGIC_REFLEX_CHANNEL_TAKEOVER, QJsonObject{ {"channelId", QString::number(channelId)} });
}

void ReflexController::send(quint32 magic, const QJsonObject& request) {
    if (!socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

}
