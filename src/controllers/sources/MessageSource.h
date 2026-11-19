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

        /**
         * @struct Outcome
         * @brief How a send, an edit or a take-down went: done, or why not, as a warning to show.
         */
        struct Outcome {
            bool done = true;
            QString title;   ///< The warning's title; empty for nothing to show.
            QString text;    ///< Its words.

            static Outcome failed(const QString& title, const QString& text) { return { false, title, text }; }
        };

        /** @brief Sends @p content, with the uploaded pictures and files @p attachmentIds, to @p channelId. */
        virtual Outcome send(const QString& channelId, const QString& content, const QStringList& attachmentIds) = 0;

        /** @brief Replaces the words of message @p messageId in @p channelId with @p content. */
        virtual Outcome edit(const QString& messageId, const QString& channelId, const QString& content) = 0;

        /** @brief Takes down message @p messageId in @p channelId (asked first by whoever calls). */
        virtual Outcome remove(const QString& messageId, const QString& channelId) = 0;

        /** @brief Asks for the page before the oldest message shown, when there is one. */
        virtual void loadOlder() = 0;
    };

}
