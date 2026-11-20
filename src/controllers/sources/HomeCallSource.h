#pragma once

#include "src/controllers/sources/CallSource.h"

class QStandardItemModel;
class UsersTreeModel;

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    /** The calls of this server's voice and streaming channels: VoiceController, the roster and the channel list. */
    class HomeCallSource : public CallSource {
        Q_OBJECT
    public:
        HomeCallSource(VoiceController* voice, session::ClientSession* session, UsersTreeModel* members,
                       QStandardItemModel* channels, QObject* parent = nullptr);

        bool streaming(const model::Place& place) const override;
        QVector<CallMember> members(const model::Place& place) const override;
        quint64 me(const model::Place& place) const override;
        bool here(const model::Place& place) const override;
        quint64 sharer(const model::Place& place) const override;
        quint64 watching(const model::Place& place) const override;
        void watch(const model::Place& place, quint64 number) override;
        VoiceChannelSetup setup(const model::Place& place) const override;
        void ask(const model::Place& place) override;
        void join(const model::Place& place, bool voice) override;
        void joinRoom(const model::Place& place, quint64 roomId) override;
        void goLive(const model::Place& place, const std::optional<voice::VideoSource>& screen,
                    const std::optional<voice::VideoSource>& camera, int level, const QString& title) override;
        void moderate(const model::Place& place, quint64 number, const QString& action) override;
        bool may(const model::Place& place, ChannelAction action, quint64 whom = 0) const override;
        QString name(const model::Place& place) const override;
        QString where(const model::Place& place) const override { return name(place); }
        bool roster() const override { return true; }

    protected:
        void nameFaces(const model::Place& place, QVector<CallFace>& faces) const override;

    private:
        session::ClientSession* session_;
        UsersTreeModel* members_;
        QStandardItemModel* channels_;
    };

}
