/**
 * @file MessageSource.h
 * @brief A channel's messages as the list and the composer use them, whoever serves them.
 * @author SashexSRB
 */
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

namespace synapsys::controller {

    /**
     * @class MessageSource
     * @brief Sends, edits and takes down a channel's messages, and loads older ones (ChannelSource::messages()).
     *
     * The channel argument is the open channel or a thread in it, as the composer that calls names it. What the
     * composer writes arrives already put together (mentions, a reply, pictures); the source only delivers it.
     */
    class MessageSource : public QObject {
        Q_OBJECT
    public:
        using QObject::QObject;

        /** @brief How a send went. */
        enum class SendResult {
            Sent,     ///< On its way.
            NoKey,    ///< The channel's key is not known here yet: nothing went.
        };

        /** @brief Sends @p content, with the uploaded pictures and files @p attachmentIds, to @p channelId. */
        virtual SendResult send(const QString& channelId, const QString& content, const QStringList& attachmentIds) = 0;

        /** @brief Replaces the words of message @p messageId in @p channelId with @p content. */
        virtual void edit(const QString& messageId, const QString& channelId, const QString& content) = 0;

        /** @brief Takes down message @p messageId in @p channelId (asked first by whoever calls). */
        virtual void remove(const QString& messageId, const QString& channelId) = 0;

        /** @brief Asks for the page before the oldest message shown, when there is one. */
        virtual void loadOlder() = 0;
    };

}
