/**
 * @file AudioSniff.h
 * @brief Which kind of sound a received file is, from its own bytes, and what of it the decoder is shown.
 * @author SashexSRB
 *
 * The same care as VideoSniff: the media backend guesses a format from the
 * name as well as the bytes, and would read a playlist named "song.mp3" as
 * one. So a sound is handed to the backend only if its own first bytes say
 * it is one of the formats sounds are played in, and the name the backend is
 * told is chosen here from that, never the sender's.
 *
 * Tags are not the sound. An ID3 tag at the start (before MP3 or FLAC) and
 * one at the end are cut off: the decoder is shown only what lies between,
 * so nothing in them, pictures least of all, is ever parsed. What the other
 * formats carry beside the sound is never read back or shown, and the player
 * turns off any picture track a file says it has.
 *
 * Every function here takes bytes and nothing else, so it can be fuzzed.
 */

#pragma once

#include <QByteArray>
#include <QString>

namespace synapsys::utils::AudioSniff {

    /** @brief The formats a sound may come in. */
    enum class Format {
        Unknown, ///< Not a sound this client plays.
        Ogg,     ///< Ogg holding Opus or Vorbis.
        Flac,    ///< FLAC.
        Mp3,     ///< MPEG audio, layer III.
        Wav,     ///< RIFF WAVE holding plain samples.
        M4a      ///< An ISO base media file of an audio brand: AAC, mostly.
    };

    /** @brief How many bytes from the start inspect() looks at. */
    inline constexpr int kHeadBytes = 512;

    /** @brief How many bytes at the end an ID3v1 tag takes. */
    inline constexpr int kTailTagBytes = 128;

    /** @brief The longest ID3 tag at the start that is cut off; a file with a longer one is not played. */
    inline constexpr qint64 kMaxLeadingTag = 16 * 1024 * 1024;

    namespace detail {
        inline quint8 at(const QByteArray& b, qsizetype i) { return static_cast<quint8>(b.at(i)); }

        inline quint32 be32(const QByteArray& b, qsizetype i) {
            return (quint32(at(b, i)) << 24) | (quint32(at(b, i + 1)) << 16) | (quint32(at(b, i + 2)) << 8) | quint32(at(b, i + 3));
        }

        inline quint16 le16(const QByteArray& b, qsizetype i) { return quint16(at(b, i) | (at(b, i + 1) << 8)); }

        /** @return Whether the four bytes at @p i are an MPEG audio layer III frame header. */
        inline bool mp3Frame(const QByteArray& b, qsizetype i) {
            if (i < 0 || b.size() < i + 4) return false;
            const quint8 b1 = at(b, i + 1), b2 = at(b, i + 2);
            if (at(b, i) != 0xFF || (b1 & 0xE0) != 0xE0) return false;   // the frame sync
            if (((b1 >> 3) & 0x03) == 0x01) return false;                 // version: reserved
            if (((b1 >> 1) & 0x03) != 0x01) return false;                 // layer: III only
            const int bitrate = b2 >> 4, rate = (b2 >> 2) & 0x03;
            return bitrate != 0 && bitrate != 0x0F && rate != 0x03;
        }

        /** @return Whether an Ogg stream's first page begins an Opus or a Vorbis stream. */
        inline bool oggSound(const QByteArray& b) {
            // A page header is 27 bytes, then its segment table; the first packet follows.
            if (b.size() < 27 || !b.startsWith("OggS") || at(b, 4) != 0) return false;
            const qsizetype payload = 27 + at(b, 26);
            if (b.size() < payload + 8) return false;
            const QByteArray first = b.mid(payload, 8);
            return first == QByteArrayLiteral("OpusHead") || first.startsWith(QByteArrayLiteral("\x01vorbis"));
        }

        /** @return Whether a RIFF file is WAVE whose first chunk says plain samples. */
        inline bool wavSamples(const QByteArray& b) {
            if (b.size() < 22 || !b.startsWith("RIFF") || b.mid(8, 8) != QByteArrayLiteral("WAVEfmt ")) return false;
            const quint16 format = le16(b, 20);
            return format == 0x0001 || format == 0x0003 || format == 0xFFFE;   // PCM, float, extensible
        }

        /** @return Whether an ISO base media file is of a brand sounds are sent as. */
        inline bool m4aBrand(const QByteArray& b) {
            if (b.size() < 12 || b.mid(4, 4) != QByteArrayLiteral("ftyp")) return false;
            const quint32 box = be32(b, 0);
            if (box != 1 && box < 16) return false;
            const QByteArray brand = b.mid(8, 4);
            for (const char* ok : { "M4A ", "M4B ", "mp41", "mp42", "isom", "iso2", "dash" })
                if (brand == QByteArray(ok, 4)) return true;
            return false;
        }

        /** @return The format whose own bytes begin @p b, with no tag before it. */
        inline Format untagged(const QByteArray& b) {
            if (oggSound(b)) return Format::Ogg;
            if (b.startsWith("fLaC")) return Format::Flac;
            if (wavSamples(b)) return Format::Wav;
            if (m4aBrand(b)) return Format::M4a;
            if (mp3Frame(b, 0)) return Format::Mp3;
            return Format::Unknown;
        }
    }

    /**
     * @return How long an ID3v2 tag at the start of @p head is, its header and
     *         footer counted; 0 for none, -1 for one that is not well formed.
     */
    inline qint64 leadingTag(const QByteArray& head) {
        if (head.size() < 10 || !head.startsWith("ID3")) return 0;
        const quint8 version = detail::at(head, 3), flags = detail::at(head, 5);
        if (version < 2 || version > 4 || detail::at(head, 4) == 0xFF) return -1;

        // Its size is four bytes of seven bits each.
        qint64 size = 0;
        for (int i = 6; i < 10; ++i) {
            const quint8 b = detail::at(head, i);
            if (b & 0x80) return -1;
            size = (size << 7) | b;
        }
        const qint64 whole = 10 + size + ((flags & 0x10) && version == 4 ? 10 : 0);
        return whole <= kMaxLeadingTag ? whole : -1;
    }

    /** @return Whether the last kTailTagBytes of a file, given as @p tail, are an ID3v1 tag. */
    inline bool trailingTag(const QByteArray& tail) {
        return tail.size() == kTailTagBytes && tail.startsWith("TAG");
    }

    /**
     * @brief What a file is, from what follows any tag at its start.
     * @param afterTag kHeadBytes from where the sound begins: past leadingTag(), or from the start.
     * @param tagged Whether a tag came first; only MP3 and FLAC come after one.
     * @return The format, or Unknown.
     */
    inline Format format(const QByteArray& afterTag, bool tagged) {
        const Format f = detail::untagged(afterTag);
        if (tagged && f != Format::Mp3 && f != Format::Flac) return Format::Unknown;
        return f;
    }

    /**
     * @brief The name to tell the media backend, matching the format.
     * @param f The format; not Unknown.
     * @return A fixed file URL whose extension names the format, or an empty one for Unknown.
     */
    inline QString formatHint(Format f) {
        switch (f) {
            case Format::Ogg:  return QStringLiteral("file:///sound.ogg");
            case Format::Flac: return QStringLiteral("file:///sound.flac");
            case Format::Mp3:  return QStringLiteral("file:///sound.mp3");
            case Format::Wav:  return QStringLiteral("file:///sound.wav");
            case Format::M4a:  return QStringLiteral("file:///sound.m4a");
            case Format::Unknown: break;
        }
        return {};
    }

    /** @return Whether a local file's name is one a sound is picked by: for the file dialog and the upload's first guess only. */
    inline bool looksLikeAudio(const QString& name) {
        const QString n = name.toLower();
        for (const char* ext : { ".ogg", ".opus", ".oga", ".flac", ".mp3", ".wav", ".m4a" })
            if (n.endsWith(QLatin1String(ext))) return true;
        return false;
    }

}
