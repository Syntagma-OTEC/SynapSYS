/**
 * @file DmControl.h
 * @brief Control markers carried inside a direct conversation's own encryption.
 * @author SashexSRB
 *
 * Switching history on or off, and telling the other side the conversation
 * was saved, travel as ordinary direct messages: sealed under the ratchet
 * like any text, so the server can neither read nor forge them, and ordered
 * with the messages around them, which is what lets each side know exactly
 * which messages came before a switch and which after.
 *
 * A marker is told apart from text by a leading NUL, which nothing typed can
 * produce: stripTyped() removes any from what the composer sends.
 */

#pragma once

#include <QString>

namespace synapsys::utils::DmControl {

    /** @brief What a marker says. */
    enum class Kind {
        None,          ///< Not a marker: an ordinary message.
        RequestOn,     ///< The sender asks to keep history from here.
        RequestOff,    ///< The sender asks to stop keeping history.
        SetOn,         ///< The sender keeps what it sends from here.
        SetOff,        ///< The sender stops keeping what it sends from here.
        DeclinedOn,    ///< The sender turned down keeping history.
        DeclinedOff,   ///< The sender turned down turning history off.
        Exported       ///< The sender saved a copy of the conversation.
    };

    /** @brief Starts every marker, and nothing typed. */
    inline constexpr QChar kLead = QChar(u'\0');

    /**
     * @brief The text a marker is sent as.
     * @param kind The marker; None yields an empty string.
     */
    inline QString encode(Kind kind) {
        const char* name = nullptr;
        switch (kind) {
            case Kind::RequestOn:   name = "history:request:on";   break;
            case Kind::RequestOff:  name = "history:request:off";  break;
            case Kind::SetOn:       name = "history:set:on";       break;
            case Kind::SetOff:      name = "history:set:off";      break;
            case Kind::DeclinedOn:  name = "history:declined:on";  break;
            case Kind::DeclinedOff: name = "history:declined:off"; break;
            case Kind::Exported:    name = "exported";             break;
            case Kind::None:        return {};
        }
        return QString(kLead) + QLatin1String(name);
    }

    /**
     * @brief Reads a decrypted message as a marker.
     * @param plaintext What arrived.
     * @return The marker, None for text; an unknown marker is also None,
     *         and is dropped rather than shown by the caller.
     */
    inline Kind parse(const QString& plaintext) {
        if (!plaintext.startsWith(kLead)) return Kind::None;
        for (Kind k : { Kind::RequestOn, Kind::RequestOff, Kind::SetOn, Kind::SetOff,
                        Kind::DeclinedOn, Kind::DeclinedOff, Kind::Exported })
            if (plaintext == encode(k)) return k;
        return Kind::None;
    }

    /** @return Whether the text is a marker at all, known or not. */
    inline bool isMarker(const QString& plaintext) { return plaintext.startsWith(kLead); }

    /**
     * @brief Makes typed text unable to pass for a marker.
     * @param typed What the composer is about to send.
     * @return It without NUL characters.
     */
    inline QString stripTyped(QString typed) { return typed.remove(kLead); }

}
