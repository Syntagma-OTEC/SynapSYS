#include "CallSource.h"

namespace synapsys::controller {

QVector<CallFace> CallSource::faces(const model::Place& place) const {
    const QVector<CallMember> list = members(place);
    const quint64 self = me(place);
    const bool mine = here(place);
    QVector<CallFace> out;
    out.reserve(list.size());
    for (const CallMember& m : list) {
        CallFace f;
        f.userId = m.userId;
        f.you = m.userId == self;
        f.speaking = voice_->speaking(m.userId);
        f.muted = m.muted;
        f.deafened = m.deafened;
        f.serverMuted = m.serverMuted;
        f.serverDeafened = m.serverDeafened;
        f.whispering = mine && voice_->whisperingToMe(m.userId);
        f.live = m.live();
        f.onStage = m.onStage;
        f.handSinceMs = m.handSinceMs;
        out.append(f);
    }
    nameFaces(place, out);
    return out;
}

}
