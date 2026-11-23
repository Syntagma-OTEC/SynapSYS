#include "WatchController.h"

#include "src/controllers/MessageController.h"
#include "src/controllers/StreamViewController.h"
#include "src/controllers/UiController.h"
#include "src/controllers/VoiceController.h"
#include "src/model/ChannelType.h"
#include "src/model/Media.h"
#include "src/model/Message.h"
#include "src/model/Role.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/Attachments/FileGlyph.h"
#include "src/ui/components/elements/Voice/StreamPanel.h"
#include "src/ui/components/elements/Voice/WatchPickDialog.h"
#include "src/ui/components/elements/Voice/WatchView.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/content/CardText.h"
#include "src/content/MessageMarkup.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardItemModel>

namespace synapsys::controller {

namespace markup = synapsys::utils::MessageMarkup;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("WatchController", key); }

    /** @brief What the picker's pages of a gallery are told apart by. */
    const QString kPickerRef = QStringLiteral("watch");
}

WatchController::WatchController(ChatPage* page, UiController* uiController, MessageController* messageController,
                                 network::SocketManager* socketManager, session::ClientSession* session, VoiceController* voice,
                                 StreamViewController* streamView, ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), page_(page), uiController_(uiController), messageController_(messageController), socketManager_(socketManager),
      session_(session), voice_(voice), streamView_(streamView), prompts_(prompts) {
    Q_ASSERT(page_ && uiController_ && messageController_ && socketManager_ && session_ && voice_ && streamView_ && prompts_);

    view_ = new WatchView;
    page_->streamPanel()->setWatchView(view_);
}

void WatchController::connectSignals() {
    connect(voice_, &VoiceController::stateChanged, this, &WatchController::callChanged);
    connect(voice_, &VoiceController::callsChanged, this, [this](quint64 channel) {
        if (channel == call_ && !state_.isEmpty()) applyState(state_);
    });
    connect(session_, &session::ClientSession::currentChannelChanged, this, &WatchController::refreshPlace);
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, &WatchController::refreshPlace);
    connect(session_, &session::ClientSession::cleared, this, [this] {
        call_ = 0;
        state_ = {};
        view_->clear();
        if (picker_) picker_->reject();
        refreshPlace();
    });

    connect(streamView_, &StreamViewController::watchTogetherRequested, this, &WatchController::pick);
    connect(streamView_, &StreamViewController::watchWindowRequested, view_, &WatchView::openWindow);

    // What the view asks; the server says what happened.
    connect(view_, &WatchView::playRequested, this, [this](bool play) {
        send(MAGIC_WATCH_CONTROL, { {"channelId", QString::number(call_)}, {"action", play ? "play" : "pause"} });
    });
    connect(view_, &WatchView::seekRequested, this, [this](qint64 ms) {
        send(MAGIC_WATCH_CONTROL, { {"channelId", QString::number(call_)}, {"action", "seek"}, {"positionMs", double(ms)} });
    });
    connect(view_, &WatchView::everyonePauseToggled, this, [this](bool on) {
        send(MAGIC_WATCH_SETTINGS, { {"channelId", QString::number(call_)}, {"everyonePause", on} });
    });
    connect(view_, &WatchView::pickRequested, this, &WatchController::pick);
    connect(view_, &WatchView::stopRequested, this, [this] { send(MAGIC_WATCH_STOP, { {"channelId", QString::number(call_)} }); });
    connect(view_, &WatchView::loadChanged, this, [this](const QString& load, int percent) {
        send(MAGIC_WATCH_STATUS, { {"channelId", QString::number(call_)}, {"load", load}, {"percent", percent} });
    });
    connect(view_, &WatchView::ended, this, [this] {
        // At its end the host's copy ends the session for everyone.
        if (state_.value("hostId").toString().toULongLong() == static_cast<quint64>(session_->user().userId()))
            send(MAGIC_WATCH_STOP, { {"channelId", QString::number(call_)} });
    });

    connect(messageController_, &MessageController::watchFrame, this, [this](quint32 magic, const QJsonObject& obj) {
        switch (magic) {
            case MAGIC_WATCH_STATE:
            case MAGIC_WATCH_GET_RESPONSE:
                if (obj.value("channelId").toString().toULongLong() == call_ && obj.value("error").toString().isEmpty()) applyState(obj);
                return;
            case MAGIC_WATCH_START_RESPONSE:
            case MAGIC_WATCH_CONTROL_RESPONSE:
            case MAGIC_WATCH_SETTINGS_RESPONSE:
            case MAGIC_WATCH_STOP_RESPONSE:
                if (obj.value("status").toString() != QLatin1String("success"))
                    prompts_->warn(text("messageBox.watchFailed.title"),
                                   messageController_->getErrorMessage(obj.value("error").toString(QStringLiteral("ACTION_FAILED"))));
                return;
            default:
                return;
        }
    });
    connect(messageController_, &MessageController::mediaFrame, this, [this](quint32 magic, const QJsonObject& obj) {
        if (magic == MAGIC_MEDIA_LIST_RESPONSE && obj.value("ref").toString() == kPickerRef) pickerPage(obj);
    });
    connect(socketManager_, &network::SocketManager::reconnected, this, [this] {
        call_ = 0;
        callChanged();
    });
}

quint64 WatchController::callChannel() const {
    const quint64 channel = voice_->channel();
    if (channel == 0 || voice_->phase() != VoiceController::Phase::In) return 0;
    return session_->channelType(channel) == model::ChannelType::Streaming ? channel : 0;
}

void WatchController::callChanged() {
    const quint64 now = callChannel();
    if (now == call_) return;

    // Out of the call, or into another: nothing is shown from the last.
    call_ = now;
    state_ = {};
    view_->clear();
    streamView_->setWatchNotes({});
    if (call_ != 0) send(MAGIC_WATCH_GET, { {"channelId", QString::number(call_)} });

    // In the call a video was picked for from outside it: now it starts, if it was picked not long ago.
    if (pending_.channel != 0 && pending_.channel == call_ && QDateTime::currentMSecsSinceEpoch() - pending_.sinceMs < 60000)
        startIn(call_, pending_.sourceChannelId, pending_.itemId, pending_.durationMs);
    if (call_ != 0 || voice_->phase() == VoiceController::Phase::Out) pending_ = {};
    refreshPlace();
}

void WatchController::applyState(const QJsonObject& pushed) {
    QJsonObject state = pushed;

    // Only who has loaded how much changed: merged into the session as it is, which is shown again with it.
    if (state.value("viewersOnly").toBool()) {
        if (state_.isEmpty()) return;
        state = state_;
        state["viewers"] = pushed.value("viewers");
    }

    if (!state.value("active").toBool()) {
        state_ = {};
        view_->clear();
        streamView_->setWatchNotes({});
        refreshPlace();
        return;
    }
    state_ = state;

    // The server's clock against this one's: where it is, as this device counts.
    const qint64 local = QDateTime::currentMSecsSinceEpoch();
    offsetMs_ = qint64(state.value("serverNowMs").toDouble()) - local;

    const quint64 me = static_cast<quint64>(session_->user().userId());
    const quint64 host = state.value("hostId").toString().toULongLong();
    const quint64 source = state.value("sourceChannelId").toString().toULongLong();

    WatchView::Session s;
    s.mayView = state.value("mayView").toBool() && state.contains("item");

    // A session whose item this account may not see comes without its id: told from the one before by this stand-in.
    s.itemId = s.mayView && state.contains("itemId") ? state.value("itemId").toString() : QStringLiteral("hidden");
    s.host = host == me;
    s.mayStop = s.host || session_->canIn(call_, model::MuteMembers);
    s.everyonePause = state.value("everyonePause").toBool();
    s.mayPause = s.host || s.everyonePause;
    s.playing = state.value("playing").toBool();
    s.positionMs = qint64(state.value("positionMs").toDouble());
    s.atLocalMs = qint64(state.value("atMs").toDouble()) - offsetMs_;
    s.durationMs = qint64(state.value("durationMs").toDouble());

    // The item opened as any is: its title, its video and its poster.
    if (s.mayView) {
        const model::Message opened = messageController_->decryptForDisplay(model::Message::fromJsonObject(state.value("item").toObject()));
        const model::media::MediaText words = utils::cards::mediaOf(opened);
        s.title = words.title;
        for (const markup::FileAttachment& f : markup::files(words.body))
            if (f.kind == markup::FileAttachment::Kind::Video) {
                s.video = f;
                break;
            }
        for (const markup::Attachment& a : markup::attachments(words.body))
            if (a.id == s.video.posterId) s.poster = a;
        if (s.video.id.isEmpty()) s.mayView = false;
    }
    if (s.title.isEmpty()) s.title = text("label.watchSomeVideo");

    // Who watches, and how far each is.
    QHash<quint64, QString> notes;
    int inStep = 0;
    const QJsonObject viewers = state.value("viewers").toObject();
    for (auto it = viewers.constBegin(); it != viewers.constEnd(); ++it) {
        const QString load = it.value().toObject().value("load").toString();
        const int percent = it.value().toObject().value("percent").toInt();
        if (load == QLatin1String("ready")) ++inStep;
        notes.insert(it.key().toULongLong(), load == QLatin1String("ready") ? text("label.watchInStep")
                                             : load == QLatin1String("failed") ? text("label.watchCannotWatch")
                                             : text("label.watchLoading").arg(percent));
    }
    notes.insert(host, text("label.watchHosting") + (notes.contains(host) ? QStringLiteral(" · ") + notes.value(host) : QString()));
    streamView_->setWatchNotes(notes);

    const QString starter = uiController_->getMessageModel()->nameForUserId(host);
    const int people = std::max(1, int(voice_->members(call_).size()));
    s.line = text("label.watchLine").arg(channelName(source), starter.isEmpty() ? text("label.watchSomeone") : starter)
           + QStringLiteral(" · ") + text("label.watchInStepCount").arg(inStep).arg(people);

    view_->setSession(s);
    refreshPlace();
}

void WatchController::refreshPlace() {
    if (!page_) return;
    const bool here = !state_.isEmpty() && call_ != 0 && session_->currentDmPeerId().isEmpty() && session_->currentChannelId() == call_;
    page_->streamPanel()->showWatch(here);
}

void WatchController::pick() {
    // In the call, for it; outside, for the streaming channel open, whose call picking joins.
    const quint64 open = session_->currentDmPeerId().isEmpty() ? session_->currentChannelId() : 0;
    const quint64 target = call_ != 0 ? call_ : open;
    if (!page_ || target == 0 || session_->channelType(target) != model::ChannelType::Streaming) return;
    if (!session_->canIn(target, model::ShareScreen) || (call_ == 0 && !session_->canIn(target, model::Connect))) return;
    if (picker_) picker_->reject();

    auto* dialog = new WatchPickDialog;
    picker_ = dialog;
    pickerWaiting_.clear();

    // The videos of every media channel this account sees, a page of each.
    for (quint64 channel : session_->channelIds()) {
        if (session_->channelType(channel) != model::ChannelType::Media || session_->threadParent(channel) != 0) continue;
        if (!session_->canIn(channel, model::ViewChannel)) continue;
        pickerWaiting_.insert(QString::number(channel));
        send(MAGIC_MEDIA_LIST, { {"channelId", QString::number(channel)}, {"filter", "video"}, {"ref", kPickerRef} });
    }

    connect(dialog, &QDialog::accepted, this, [this, dialog, target] {
        const WatchPickDialog::Choice c = dialog->picked();
        if (c.itemId.isEmpty()) return;
        if (call_ == target) {
            startIn(target, c.channelId, c.itemId, c.durationMs);
            return;
        }

        // Not in the call yet: in it to watch, microphone off, as Watch does; it starts once joined.
        pending_ = { target, c.channelId, c.itemId, c.durationMs, QDateTime::currentMSecsSinceEpoch() };
        voice_->join(target, false);
    });
    synapsys::ui::Overlay::open(dialog, page_->window());
    if (pickerWaiting_.isEmpty()) dialog->finish();
}

void WatchController::startIn(quint64 channel, const QString& sourceChannelId, const QString& itemId, qint64 durationMs) {
    send(MAGIC_WATCH_START, { {"channelId", QString::number(channel)}, {"sourceChannelId", sourceChannelId}, {"itemId", itemId},
                              {"durationMs", double(durationMs)} });
}

void WatchController::pickerPage(const QJsonObject& obj) {
    const QString channel = obj.value("channelId").toString();
    if (!picker_ || !pickerWaiting_.remove(channel)) return;

    // Each video by its title, how long and how large; none of someone blocked.
    QVector<WatchPickDialog::Choice> choices;
    for (const QJsonValue& v : obj.value("items").toArray()) {
        const model::Message m = model::Message::fromJsonObject(v.toObject());
        if (m.kind() != model::media::kMedia || m.target() != QLatin1String("video") || m.channelId() != channel) continue;
        const model::media::MediaText words = utils::cards::mediaOf(messageController_->decryptForDisplay(m));
        markup::FileAttachment video;
        for (const markup::FileAttachment& f : markup::files(words.body))
            if (f.kind == markup::FileAttachment::Kind::Video) video = f;
        if (video.id.isEmpty()) continue;

        QStringList meta;
        if (video.durationMs > 0) meta << FileGlyph::durationText(video.durationMs);
        if (video.bytes > 0) meta << FileGlyph::sizeText(video.bytes);
        choices.append({ channel, m.id(), words.title.isEmpty() ? text("label.watchSomeVideo") : words.title, meta.join(QStringLiteral(" · ")),
                         video.durationMs });
    }
    picker_->addChannel(channelName(channel.toULongLong()), choices);
    if (pickerWaiting_.isEmpty()) picker_->finish();
}

QString WatchController::channelName(quint64 channelId) const {
    QStandardItemModel* channels = uiController_->getChannelModel();
    for (int cat = 0; channels && cat < channels->rowCount(); ++cat) {
        const QStandardItem* category = channels->item(cat);
        for (int row = 0; category && row < category->rowCount(); ++row) {
            const QStandardItem* item = category->child(row);
            if (item && item->data(PersistentIdRole).toString().toULongLong() == channelId) return item->text();
        }
    }
    return {};
}

void WatchController::send(quint32 magic, const QJsonObject& request) {
    if (!socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

}
