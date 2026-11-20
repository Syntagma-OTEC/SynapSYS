#pragma once

#include "src/controllers/sources/CallSource.h"
#include "src/ui/components/elements/Hub/HubsPage.h"

#include <QHash>
#include <QSet>

#include <functional>

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class HubController;

    /** The calls of Plexus Hub voice and streaming channels: VoiceController's hub call and HubController's cards and ranks. */
    class HubCallSource : public CallSource {
        Q_OBJECT
    public:
        /** @brief What a server offers for calls with linked servers' people (the login profile's own calls). */
        struct Flags {
            bool host = false;    ///< It has voice (LiveKit).
            bool relay = false;   ///< It has a relay for its members' media.
        };

        HubCallSource(HubController* hubs, VoiceController* voice, session::ClientSession* session, ui::IUserPrompts* prompts,
                      QObject* parent = nullptr);

        void setHomeName(std::function<QString()> homeName) { homeName_ = std::move(homeName); }
        void setErrorText(std::function<QString(const QString&)> errorText) { errorText_ = std::move(errorText); }
        void setOwnFlags(Flags flags);

        /** @brief Logged in again: every hub's calls are asked for anew as its list comes. */
        void onConnected() { listed_.clear(); }

        /** @brief Asks the host for a hub's calls when they were not asked for on this connection. */
        void listCalls(const QString& hubKey, bool again = false);

        /** @return The place of a hub's call channel; empty when there is no such joined call channel. */
        HubCallPlace placeOf(const QString& hubKey, const QString& channelId) const;

        /** @return Why a hub's calls cannot be joined from here; empty when they can. */
        QString blockedWhy(const QString& hubKey) const;

        /** @return Who is in a call channel's call, as the Hubs list's rows under it show them. */
        QVector<HubsPage::CallPerson> peopleOf(const QString& hubKey, const QString& channelId) const;

        bool streaming(const model::Place& place) const override { return placeOf(place).streaming; }
        QVector<CallMember> members(const model::Place& place) const override;
        quint64 me(const model::Place& place) const override;
        bool here(const model::Place& place) const override;
        quint64 sharer(const model::Place& place) const override;
        quint64 watching(const model::Place& place) const override;
        void watch(const model::Place& place, quint64 number) override;
        VoiceChannelSetup setup(const model::Place& place) const override;
        void ask(const model::Place& place) override { listCalls(place.hubId); }
        void join(const model::Place& place, bool voice) override;
        void joinRoom(const model::Place& place, quint64) override { if (!here(place)) join(place, true); }
        void goLive(const model::Place& place, const std::optional<voice::VideoSource>& screen,
                    const std::optional<voice::VideoSource>& camera, int level, const QString& title) override;
        void moderate(const model::Place& place, quint64 number, const QString& action) override;
        bool may(const model::Place& place, ChannelAction action, quint64 whom = 0) const override;
        QString blockedWhy(const model::Place& place) const override { return blockedWhy(place.hubId); }
        QString name(const model::Place& place) const override;
        QString where(const model::Place& place) const override;
        QString encryptedBy(const model::Place& place) const override;
        bool roster() const override { return false; }

    signals:
        /** @brief Who is in a call channel's call changed: the Hubs list's rows under it follow. */
        void peopleChanged(const QString& hubKey, const QString& channelId);

    protected:
        void nameFaces(const model::Place& place, QVector<CallFace>& faces) const override;

    private:
        HubCallPlace placeOf(const model::Place& place) const { return placeOf(place.hubId, place.id); }

        /** @return Who is in @p place's call, with each one's number. */
        QVector<QPair<quint64, hubwire::CallMember>> numbered(const HubCallPlace& place) const;

        /** @brief Every call channel's rows under the list (of @p hubKey, or of all hubs) say again who is in it. */
        void sayPeople(const QString& hubKey = {});

        /** @brief Leaves the hub call when its hub or channel is gone, or this account is no longer in the hub. */
        void checkGone();

        void onRefused(const HubCallPlace& place, const QString& what, const QString& error);
        void onEnded(const HubCallPlace& place, const QString& reason);

        QString hubName(const QString& hubKey) const;
        QString homeName() const { return homeName_ ? homeName_() : QString(); }

        HubController* hubs_;
        session::ClientSession* session_;
        ui::IUserPrompts* prompts_;
        std::function<QString()> homeName_;
        std::function<QString(const QString&)> errorText_;
        Flags own_;
        QSet<QString> listed_;   ///< Hubs whose calls were asked for on this connection.
    };

}
