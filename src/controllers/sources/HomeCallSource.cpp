#include "HomeCallSource.h"

#include "src/controllers/sources/HomeChannelSource.h"
#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/models/UsersTreeModel.h"

#include <QCoreApplication>
#include <QStandardItemModel>

namespace synapsys::controller {

namespace {
    quint64 idOf(const model::Place& place) {
        return place.kind == model::PlaceKind::Channel ? place.id.toULongLong() : 0;
    }
}

HomeCallSource::HomeCallSource(VoiceController* voice, session::ClientSession* session, UsersTreeModel* members,
                               QStandardItemModel* channels, QObject* parent)
    : CallSource(voice, parent), session_(session), members_(members), channels_(channels) {
    connect(members_, &UsersTreeModel::membersChanged, this, &CallSource::changed);
}

bool HomeCallSource::streaming(const model::Place& place) const {
    return session_->channelType(idOf(place)) == model::ChannelType::Streaming;
}

QVector<CallMember> HomeCallSource::members(const model::Place& place) const {
    return voice_->members(idOf(place));
}

quint64 HomeCallSource::me(const model::Place&) const {
    return quint64(session_->user().userId());
}

bool HomeCallSource::here(const model::Place& place) const {
    const quint64 id = idOf(place);
    return id != 0 && voice_->channel() == id && voice_->phase() != VoiceController::Phase::Out;
}

quint64 HomeCallSource::sharer(const model::Place& place) const {
    return here(place) ? voice_->roomSharer() : 0;
}

quint64 HomeCallSource::watching(const model::Place& place) const {
    return here(place) ? voice_->watchingScreen() : 0;
}

void HomeCallSource::watch(const model::Place&, quint64 number) {
    voice_->watchScreen(number);
}

VoiceChannelSetup HomeCallSource::setup(const model::Place& place) const {
    return voice_->setup(idOf(place));
}

void HomeCallSource::ask(const model::Place& place) {
    if (const quint64 id = idOf(place)) voice_->requestRooms(id);
}

void HomeCallSource::join(const model::Place& place, bool voice) {
    voice_->join(idOf(place), voice);
}

void HomeCallSource::joinRoom(const model::Place& place, quint64 roomId) {
    voice_->moveTo(idOf(place), roomId);
}

void HomeCallSource::goLive(const model::Place& place, const std::optional<voice::VideoSource>& screen,
                            const std::optional<voice::VideoSource>& camera, int level, const QString& title) {
    voice_->goLive(idOf(place), screen, camera, level, title);
}

void HomeCallSource::moderate(const model::Place& place, quint64 number, const QString& action) {
    voice_->moderate(idOf(place), number, action);
}

bool HomeCallSource::may(const model::Place& place, ChannelAction action, quint64) const {
    // The server checks rank; here only the channel's permission.
    const quint64 id = idOf(place);
    const quint64 permission = HomeChannelSource::permissionFor(action, session_->channelType(id));
    return permission != 0 && session_->canIn(id, static_cast<model::Permission>(permission));
}

QString HomeCallSource::name(const model::Place& place) const {
    const quint64 id = idOf(place);
    for (int cat = 0; cat < channels_->rowCount(); ++cat) {
        const QStandardItem* category = channels_->item(cat);
        for (int row = 0; category && row < category->rowCount(); ++row) {
            const QStandardItem* item = category->child(row);
            if (item && item->data(PersistentIdRole).toString().toULongLong() == id) return item->text();
        }
    }
    return {};
}

void HomeCallSource::nameFaces(const model::Place&, QVector<CallFace>& faces) const {
    for (CallFace& f : faces) {
        f.username = members_->usernameOf(f.userId);
        f.name = members_->shownNameOf(f.userId);
        if (f.name.isEmpty()) f.name = QCoreApplication::translate("VoiceViewController", "label.voiceSomeone");
        f.avatar = members_->avatarOf(f.userId);
    }
}

}
