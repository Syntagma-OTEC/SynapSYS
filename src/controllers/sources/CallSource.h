#pragma once

#include "src/controllers/voice/VoiceController.h"
#include "src/controllers/sources/CallFace.h"
#include "src/controllers/sources/ChannelAction.h"
#include "src/model/Place.h"

#include <QObject>
#include <QVector>

#include <optional>

namespace synapsys::controller {

    /** A place's call as the voice and streaming views show it, whoever serves it; participants go by engine number. */
    class CallSource : public QObject {
        Q_OBJECT
    public:
        explicit CallSource(VoiceController* voice, QObject* parent = nullptr) : QObject(parent), voice_(voice) {}

        virtual bool streaming(const model::Place& place) const = 0;
        virtual QVector<CallMember> members(const model::Place& place) const = 0;

        /** @return members() as faces, in the same order: named, with their voice state. */
        QVector<CallFace> faces(const model::Place& place) const;

        /** @return This device's number in the call. */
        virtual quint64 me(const model::Place& place) const = 0;

        /** @return Whether this device is in the call, joining included. */
        virtual bool here(const model::Place& place) const = 0;

        /** @return Whose screen is shared in a voice call, and whose this device watches; 0 for none. */
        virtual quint64 sharer(const model::Place& place) const = 0;
        virtual quint64 watching(const model::Place& place) const = 0;
        virtual void watch(const model::Place& place, quint64 number) = 0;

        virtual VoiceChannelSetup setup(const model::Place& place) const = 0;

        /** @brief Asks for what the views show of the call: its rooms, who is in it. */
        virtual void ask(const model::Place& place) = 0;

        virtual void join(const model::Place& place, bool voice) = 0;
        virtual void joinRoom(const model::Place& place, quint64 roomId) = 0;
        virtual void goLive(const model::Place& place, const std::optional<voice::VideoSource>& screen,
                            const std::optional<voice::VideoSource>& camera, int level, const QString& title) = 0;
        virtual void moderate(const model::Place& place, quint64 number, const QString& action) = 0;

        /** @return Whether this device may do @p action there now; with @p whom, to that participant. */
        virtual bool may(const model::Place& place, ChannelAction action, quint64 whom = 0) const = 0;

        /** @return Why the call cannot be joined from here; empty when it can. */
        virtual QString blockedWhy(const model::Place&) const { return {}; }

        /** @return The channel's name; where the call is, as the call panel says it; who encrypts it, empty for this server. */
        virtual QString name(const model::Place& place) const = 0;
        virtual QString where(const model::Place& place) const = 0;
        virtual QString encryptedBy(const model::Place&) const { return {}; }

        /** @return Whether its people are this server's roster: a profile to show, a message to write. */
        virtual bool roster() const = 0;

    signals:
        /** @brief Names, pictures or who is in a call changed. */
        void changed();

    protected:
        /** @brief Fills each face's name, username and picture. */
        virtual void nameFaces(const model::Place& place, QVector<CallFace>& faces) const = 0;

        VoiceController* voice_;
    };

}
