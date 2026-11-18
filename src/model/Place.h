/**
 * @file Place.h
 * @brief Where the user is: a channel of this server, a conversation, a notebook, or a hub's channel.
 * @author SashexSRB
 *
 * A hub channel carries its full hub key (hubwire::hubKey(), "hostFp/hub"):
 * two hosts can serve a hub with the same id, and a bare id would let their
 * caches meet.
 */
#pragma once

#include <QHash>
#include <QString>

namespace synapsys::model {

    /** @brief What kind of place it is. */
    enum class PlaceKind { Channel, Dm, Notebook, HubChannel };

    /** @brief Who can read what is written there. */
    enum class Confidentiality {
        ServerReadable,   ///< This server or a hub's host can read it.
        EndToEnd,         ///< Only the people in the conversation.
        DeviceOnly,       ///< Never leaves this device.
    };

    /** @return Who can read what is written in a place of kind @p kind. */
    constexpr Confidentiality confidentiality(PlaceKind kind) {
        switch (kind) {
            case PlaceKind::Channel:
            case PlaceKind::HubChannel: return Confidentiality::ServerReadable;
            case PlaceKind::Dm:         return Confidentiality::EndToEnd;
            case PlaceKind::Notebook:   return Confidentiality::DeviceOnly;
        }
        return Confidentiality::DeviceOnly;
    }

    /**
     * @struct Place
     * @brief One place. A default one is no place (isValid() is false).
     */
    struct Place {
        PlaceKind kind = PlaceKind::Channel;
        QString id;      ///< The channel id, the peer's store key, or the notebook id.
        QString hubId;   ///< The hub key, for a hub channel only.

        static Place channel(quint64 channelId) {
            return { PlaceKind::Channel, channelId ? QString::number(channelId) : QString(), {} };
        }
        static Place dm(const QString& peer) { return { PlaceKind::Dm, peer, {} }; }
        static Place notebook(const QString& notebookId) { return { PlaceKind::Notebook, notebookId, {} }; }
        static Place hubChannel(const QString& hubKey, const QString& channelId) {
            return { PlaceKind::HubChannel, channelId, hubKey };
        }

        /** @return Whether it names a place: an id, and for a hub channel its hub too. */
        bool isValid() const { return !id.isEmpty() && (kind == PlaceKind::HubChannel) == !hubId.isEmpty(); }

        bool operator==(const Place& other) const {
            return kind == other.kind && id == other.id && hubId == other.hubId;
        }
        bool operator!=(const Place& other) const { return !(*this == other); }
    };

    inline size_t qHash(const Place& place, size_t seed = 0) {
        return qHashMulti(seed, static_cast<int>(place.kind), place.id, place.hubId);
    }

}
