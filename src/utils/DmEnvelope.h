/**
 * @file DmEnvelope.h
 * @brief What every direct message carries inside its encryption besides its text.
 * @author SashexSRB
 *
 * Two things the server must not be able to choose or change, sealed with
 * the text under the ratchet:
 *
 * - The keep bit: whether the sender keeps this message. The receiver keeps
 *   a message only if this bit and its own agreement both say so. No relayed
 *   flag, no marker withheld or delivered late, and no peer acting alone can
 *   then make one side keep what the other did not.
 * - The id: 128 random bits the sender chose. Edits and deletions name it,
 *   and are applied only to a message by the same author with that id. A
 *   timestamp, which named a message before, can be sent twice.
 *
 * The layout is fixed-length up to the text: U+0002, the version, '1' or
 * '0', 32 lowercase hex digits, then the text or the marker, so nothing in
 * the text can be read as part of the envelope.
 */

#pragma once

#include <QByteArray>
#include <QString>
#include <optional>
#include <sodium.h>

namespace synapsys::utils::DmEnvelope {

    /** @brief Starts every envelope. */
    inline constexpr QChar kLead = QChar(u'\u0002');

    /** @brief The envelope's version. */
    inline constexpr QChar kVersion = QChar(u'2');

    /** @brief Hex digits in a message id. */
    inline constexpr int kIdLength = 32;

    /** @brief Characters before the text. */
    inline constexpr int kHeaderLength = 3 + kIdLength;

    /** @brief A message as it came out of its envelope. */
    struct Opened {
        bool keep = false; ///< Whether the sender keeps it.
        QString id;        ///< The sender's id for it.
        QString body;      ///< The text, or a marker; see DmControl.
    };

    /** @return Whether @p id has the shape of a message id. */
    inline bool isId(const QString& id) {
        if (id.size() != kIdLength) return false;
        for (const QChar c : id)
            if (!((c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f'))) return false;
        return true;
    }

    /** @return A fresh message id: 128 random bits as lowercase hex. */
    inline QString newId() {
        QByteArray raw(kIdLength / 2, Qt::Uninitialized);
        randombytes_buf(raw.data(), static_cast<size_t>(raw.size()));
        return QString::fromLatin1(raw.toHex());
    }

    /**
     * @brief The plaintext one message is sealed as.
     * @param keep Whether this side keeps the message.
     * @param id The message's id; see newId().
     * @param body The text, or a marker.
     */
    inline QString seal(bool keep, const QString& id, const QString& body) {
        return QString(kLead) + kVersion + QChar(keep ? u'1' : u'0') + id + body;
    }

    /**
     * @brief Reads what came out of the ratchet.
     * @param plaintext The decrypted message.
     * @return Its parts, or nothing if it is not an envelope of this version.
     */
    inline std::optional<Opened> open(const QString& plaintext) {
        if (plaintext.size() < kHeaderLength || plaintext.at(0) != kLead || plaintext.at(1) != kVersion)
            return std::nullopt;
        const QChar bit = plaintext.at(2);
        if (bit != u'0' && bit != u'1') return std::nullopt;
        Opened out;
        out.keep = bit == u'1';
        out.id = plaintext.mid(3, kIdLength);
        if (!isId(out.id)) return std::nullopt;
        out.body = plaintext.mid(kHeaderLength);
        return out;
    }

}
