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

#include <QJsonDocument>
#include <QJsonObject>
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
        Exported,      ///< The sender saved a copy of the conversation.
        End,           ///< The sender ended the conversation.
        Delete,        ///< The sender takes back one of its messages; deleteTarget() says which.
        Edit,          ///< The sender rewrites one of its messages; parseEdit() says which and how.
        Pin,           ///< The sender pins a message, either side's; pinTarget() says which.
        Unpin,         ///< The sender unpins one; pinTarget() says which.
        React,         ///< The sender reacts to a message, either side's; parseReaction() says which and with what.
        Unreact,       ///< The sender takes a reaction back; parseReaction() says which and with what.
        Call           ///< A call's ring, answer or end; parseCall() says which.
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
            case Kind::End:         name = "end";                  break;
            case Kind::Delete:
            case Kind::Edit:
            case Kind::Pin:
            case Kind::Unpin:
            case Kind::React:
            case Kind::Unreact:
            case Kind::Call:        return {};   // carry a payload: see encodeDelete(), encodeEdit(), encodePin(), encodeReaction() and encodeCall()
            case Kind::None:        return {};
        }
        return QString(kLead) + QLatin1String(name);
    }

    /** @brief What a Delete marker starts with, before the message's id. */
    inline QString deletePrefix() { return QString(kLead) + QLatin1String("delete:"); }

    /** @brief What an Edit marker starts with, before the message's id. */
    inline QString editPrefix() { return QString(kLead) + QLatin1String("edit:"); }

    /** @brief What a Pin marker starts with, before the message's id. */
    inline QString pinPrefix() { return QString(kLead) + QLatin1String("pin:"); }

    /** @brief What an Unpin marker starts with, before the message's id. */
    inline QString unpinPrefix() { return QString(kLead) + QLatin1String("unpin:"); }

    /**
     * @brief The text a pin or an unpin is sent as.
     *
     * Inside the ratchet like every marker: the server learns nothing of
     * which message, or that anything was pinned at all.
     *
     * @param messageId The message, by its id; see DmEnvelope.
     * @param pin true to pin, false to unpin.
     */
    inline QString encodePin(const QString& messageId, bool pin) { return (pin ? pinPrefix() : unpinPrefix()) + messageId; }

    /**
     * @brief The message a Pin or Unpin marker names.
     * @param plaintext What arrived.
     * @return Its id, or empty if this is neither.
     */
    inline QString pinTarget(const QString& plaintext) {
        if (plaintext.startsWith(pinPrefix())) return plaintext.mid(pinPrefix().size());
        if (plaintext.startsWith(unpinPrefix())) return plaintext.mid(unpinPrefix().size());
        return {};
    }

    /**
     * @brief The text a deletion is sent as.
     *
     * Inside the ratchet like every marker, so the server cannot make one
     * side drop the other's messages: only the author, sealed under a key the
     * server never had, can take a message back.
     *
     * @param messageId The message, by its id; see DmEnvelope.
     */
    inline QString reactPrefix() { return QString(kLead) + QLatin1String("react:"); }

    inline QString unreactPrefix() { return QString(kLead) + QLatin1String("unreact:"); }

    /** @brief A reaction to a message: its id, a line break, and what with. */
    inline QString encodeReaction(const QString& messageId, const QString& key, bool on) {
        return (on ? reactPrefix() : unreactPrefix()) + messageId + QLatin1Char('\n') + key;
    }

    /**
     * @brief Reads a reaction marker.
     * @return false if it is not one, or says nothing.
     */
    inline bool parseReaction(const QString& plaintext, QString& messageId, QString& key, bool& on) {
        QString rest;
        if (plaintext.startsWith(reactPrefix())) { on = true; rest = plaintext.mid(reactPrefix().size()); }
        else if (plaintext.startsWith(unreactPrefix())) { on = false; rest = plaintext.mid(unreactPrefix().size()); }
        else return false;

        const qsizetype nl = rest.indexOf(QLatin1Char('\n'));
        if (nl <= 0) return false;
        messageId = rest.left(nl);
        key = rest.mid(nl + 1);
        return !key.isEmpty();
    }

    /** @brief Starts a call signal: a ring, an answer, a refusal, an end (DmCallController). */
    inline QString callPrefix() { return QString(kLead) + QLatin1String("call:"); }

    /** @brief The longest call signal read; a ring with its key is about 150 characters. */
    inline constexpr int kMaxCallSignal = 1024;

    /** @return A call signal as a marker: its fields as compact JSON. */
    inline QString encodeCall(const QJsonObject& signal) {
        return callPrefix() + QString::fromUtf8(QJsonDocument(signal).toJson(QJsonDocument::Compact));
    }

    /**
     * @brief Reads a call signal.
     * @param plaintext What arrived.
     * @param signal Its fields, when it is one.
     * @return Whether it is a call signal of a sane size with a JSON object in it.
     */
    inline bool parseCall(const QString& plaintext, QJsonObject& signal) {
        if (!plaintext.startsWith(callPrefix()) || plaintext.size() > kMaxCallSignal) return false;
        const QJsonDocument doc = QJsonDocument::fromJson(plaintext.mid(callPrefix().size()).toUtf8());
        if (!doc.isObject()) return false;
        signal = doc.object();
        return true;
    }

    inline QString encodeDelete(const QString& messageId) { return deletePrefix() + messageId; }

    /**
     * @brief The text an edit is sent as: the target's id, then the new text.
     *
     * The id rides inside the ciphertext so a relay cannot point an edit at a
     * different message than the one its author meant.
     *
     * @param messageId The message, by its id; see DmEnvelope.
     * @param newText The replacement text, already stripped of NULs.
     */
    inline QString encodeEdit(const QString& messageId, const QString& newText) {
        return editPrefix() + messageId + QLatin1Char('\n') + newText;
    }

    /**
     * @brief The message a Delete marker names.
     * @param plaintext What arrived.
     * @return Its id, or empty if this is not a Delete marker.
     */
    inline QString deleteTarget(const QString& plaintext) {
        if (!plaintext.startsWith(deletePrefix())) return {};
        return plaintext.mid(deletePrefix().size());
    }

    /**
     * @brief Splits an Edit marker into the message it names and the new text.
     * @param plaintext What arrived.
     * @param messageId Receives the id.
     * @param newText Receives the text.
     * @return false if this is not an Edit marker or it has no text.
     */
    inline bool parseEdit(const QString& plaintext, QString& messageId, QString& newText) {
        if (!plaintext.startsWith(editPrefix())) return false;
        const qsizetype nl = plaintext.indexOf(QLatin1Char('\n'), editPrefix().size());
        if (nl < 0) return false;
        messageId = plaintext.mid(editPrefix().size(), nl - editPrefix().size());
        newText   = plaintext.mid(nl + 1);
        return !messageId.isEmpty() && !newText.isEmpty();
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
                        Kind::DeclinedOn, Kind::DeclinedOff, Kind::Exported, Kind::End })
            if (plaintext == encode(k)) return k;
        if (!deleteTarget(plaintext).isEmpty()) return Kind::Delete;
        if (!pinTarget(plaintext).isEmpty()) return plaintext.startsWith(pinPrefix()) ? Kind::Pin : Kind::Unpin;

        {
            QString id, key;
            bool on = false;
            if (parseReaction(plaintext, id, key, on)) return on ? Kind::React : Kind::Unreact;
        }

        {
            QJsonObject signal;
            if (parseCall(plaintext, signal)) return Kind::Call;
        }

        QString id, text;
        if (parseEdit(plaintext, id, text)) return Kind::Edit;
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
