/**
 * @file TrackPermissions.h
 * @brief Who may take which of this device's tracks: the voice by the talk route, the pictures by their own audience.
 */

#pragma once

#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

namespace synapsys::voice {

    /** @brief One person's permission: everything, or the tracks named. */
    struct TrackPermission {
        quint64 userId = 0;
        bool all = false;
        QStringList sids;  ///< When not all.

        bool operator==(const TrackPermission& o) const { return userId == o.userId && all == o.all && sids == o.sids; }
    };

    /**
     * @brief The permissions to give the media server, as a voice channel needs them.
     *
     * The voice goes to its audience (a whisper's targets, a broadcast's channel, one's room),
     * the pictures and their sound to theirs (one's room). Whoever is in both, or anyone while
     * nothing but the voice goes out, may take everything; anyone else only the tracks named,
     * so a picture published later reaches nobody before it is named here. Whoever is in
     * neither gets nothing.
     *
     * @param pictures Whether a picture or its sound goes out, or is about to.
     * @param micSid The microphone's track once published, else empty.
     * @param pictureSids The pictures' and their sound's tracks published so far.
     */
    inline QVector<TrackPermission> trackPermissions(const QSet<quint64>& voiceAudience, const QSet<quint64>& pictureAudience,
                                                     bool pictures, const QString& micSid, const QStringList& pictureSids) {
        QVector<TrackPermission> out;
        for (const quint64 id : voiceAudience | pictureAudience) {
            const bool hears = voiceAudience.contains(id);
            const bool sees = pictureAudience.contains(id);
            TrackPermission p;
            p.userId = id;
            if (hears && (sees || !pictures)) {
                p.all = true;
            } else {
                if (hears && !micSid.isEmpty()) p.sids.append(micSid);
                if (sees) p.sids.append(pictureSids);
                if (p.sids.isEmpty()) continue;
            }
            out.append(p);
        }
        return out;
    }

}
