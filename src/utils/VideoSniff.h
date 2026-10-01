/**
 * @file VideoSniff.h
 * @brief Which container a received video is, from its first bytes alone.
 * @author SashexSRB
 *
 * The media backend guesses the format of what it is given, and it guesses
 * from the name as well as the bytes. A sender who names a playlist
 * "clip.mp4", or who sends one with no name at all, would have it read as a
 * playlist (#EXTM3U, ffconcat and the like) that tells the backend to fetch
 * addresses or open local files. So nothing is handed to the backend unless
 * its own bytes say it is one of the three containers videos are sent in, and
 * the name the backend is told is chosen here from that, never the sender's.
 */

#pragma once

#include <QByteArray>
#include <QString>

namespace synapsys::utils::VideoSniff {

    /** @brief The containers a video may come in. */
    enum class Container {
        Unknown, ///< Not a video this client plays.
        IsoBmff, ///< MP4, MOV, M4V: an ISO base media file, "ftyp" at offset 4.
        Ebml,    ///< WebM and Matroska: the EBML magic 1A 45 DF A3.
        Ogg      ///< Ogg: "OggS".
    };

    /** @brief How many bytes container() looks at. */
    inline constexpr int kHeadBytes = 12;

    /**
     * @brief Which container the bytes begin.
     * @param head The first bytes of the file; kHeadBytes is enough.
     * @return The container, or Unknown for anything else.
     */
    inline Container container(const QByteArray& head) {
        if (head.size() >= 8 && head.mid(4, 4) == QByteArrayLiteral("ftyp")) {
            // The box's size counts its own eight bytes, or is 1 for a 64-bit size that follows.
            const quint32 boxSize = (quint32(quint8(head[0])) << 24) | (quint32(quint8(head[1])) << 16)
                                  | (quint32(quint8(head[2])) << 8) | quint32(quint8(head[3]));
            if (boxSize == 1 || boxSize >= 8) return Container::IsoBmff;
        }
        if (head.startsWith(QByteArrayLiteral("\x1A\x45\xDF\xA3"))) return Container::Ebml;
        if (head.startsWith(QByteArrayLiteral("OggS"))) return Container::Ogg;
        return Container::Unknown;
    }

    /**
     * @brief The name to tell the media backend, matching the container.
     * @param c The container; not Unknown.
     * @return A fixed file URL whose extension names the container, or an empty one for Unknown.
     */
    inline QString formatHint(Container c) {
        switch (c) {
            case Container::IsoBmff: return QStringLiteral("file:///video.mp4");
            case Container::Ebml:    return QStringLiteral("file:///video.webm");
            case Container::Ogg:     return QStringLiteral("file:///video.ogg");
            case Container::Unknown: break;
        }
        return {};
    }

}
