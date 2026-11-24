/**
 * @file MessageRef.h
 * @brief A message as a list row shows it: which it is, where, who wrote it, when and what it says.
 * @author SashexSRB
 */

#pragma once

#include <QDateTime>
#include <QString>

namespace synapsys::ui {

    /** @brief One message in a list; every text is anyone's and is drawn as it is. */
    struct MessageRef {
        QString   messageId; ///< The message.
        QString   channelId; ///< Where it is: a channel or a thread; empty in a conversation.
        QString   where;     ///< "#channel", "#channel › thread", or a conversation's name.
        QString   author;    ///< Who wrote it.
        QDateTime sent;      ///< When.
        QString   text;      ///< What it says, plain and on one line.
    };

    /** @return What a screen reader says for @p ref's row. */
    inline QString spoken(const MessageRef& ref) {
        return (ref.where.isEmpty() ? QString() : ref.where + QStringLiteral(": ")) + ref.author + QLatin1Char(' ') + ref.text;
    }
}
