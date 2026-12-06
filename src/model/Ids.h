/**
 * @file Ids.h
 * @brief The one rule for each kind of id the client checks.
 * @author SashexSRB
 *
 * A server writes a decimal id one way only, so "007" and "7" are never both
 * accepted: block, friend and note lists compare ids as strings, and two
 * spellings of one person would be two entries.
 */
#pragma once

#include <QString>
#include <QVector>

namespace synapsys::model::ids {

    /** @return Whether @p id is a decimal id as a server writes it (user, channel, message): 1..20 digits, no leading zero, not 0, and small enough for 64 bits. */
    inline bool isDecimalId(const QString& id) {
        if (id.isEmpty() || id.size() > 20 || id.at(0) == u'0') return false;
        for (const QChar c : id)
            if (c < u'0' || c > u'9') return false;

        bool ok = false;
        id.toULongLong(&ok);
        return ok;
    }

    /** @return Whether @p id is a userId as a server writes it (isDecimalId()). */
    inline bool isUserId(const QString& id) { return isDecimalId(id); }

    /** @return Whether @p text is exactly @p length lower-case hex digits. */
    inline bool isLowerHex(const QString& text, qsizetype length) {
        if (text.size() != length) return false;
        for (const QChar c : text) {
            const char16_t u = c.unicode();
            if (!((u >= u'0' && u <= u'9') || (u >= u'a' && u <= u'f'))) return false;
        }
        return true;
    }

    /** @return Whether @p id is a random 128-bit id (hub, channel, post, file, attachment): 32 lower-case hex digits. */
    inline bool isHexId(const QString& id) { return isLowerHex(id, 32); }

    /** @return Whether @p id is a device id: 32 lower-case hex digits, made by each device for itself. */
    inline bool isDeviceId(const QString& id) { return isHexId(id); }

    /** @return Whether @p tag is a server tag (LocalVault::serverTag()): 32 lower-case hex digits. */
    inline bool isTag(const QString& tag) { return isHexId(tag); }

}

namespace synapsys::model {

    /** @brief A channel, role, member or room as a list offers it: its shown name and its id. */
    struct NamedId {
        QString name;
        quint64 id = 0;
    };
    using NamedIds = QVector<NamedId>;

}
