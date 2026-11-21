/**
 * @file MessageSource.h
 * @brief A channel's messages as the list and the composer use them, whoever serves them.
 * @author SashexSRB
 */
#pragma once

#include <QCoreApplication>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>

#include <optional>

namespace synapsys::controller {

    class ComposerAttachments;
    class MentionCodec;

    /** Sends, edits, reacts to and takes down a channel's messages, and loads older ones (ChannelSource::messages()). */
    class MessageSource : public QObject {
        Q_OBJECT
    public:
        using QObject::QObject;

        /** How a send, an edit or a take-down went: done, or why not, as a warning to show. */
        struct Outcome {
            bool done = true;
            QString title;   ///< The warning's title; empty for nothing to show.
            QString text;    ///< Its words.

            static Outcome failed(const QString& title, const QString& text) { return { false, title, text }; }
        };

        /** What is asked before a message is taken down; an empty title asks nothing. */
        struct Question {
            QString title;
            QString text;
            bool always = false;   ///< Asked even where the list would not ask.
        };

        /** @brief Sends @p content with the files of @p trays to @p where; the trays are committed once it went. */
        virtual Outcome send(const QString& where, const QString& content, const QList<ComposerAttachments*>& trays) = 0;

        /** @brief Replaces the words of message @p messageId in @p where with @p content. */
        virtual Outcome edit(const QString& messageId, const QString& where, const QString& content) = 0;

        /** @brief Takes down message @p messageId in @p where (asked first by whoever calls). */
        virtual Outcome remove(const QString& messageId, const QString& where) = 0;

        virtual Outcome react(const QString& messageId, const QString& key, bool on) = 0;

        /** @brief Asks for the page before the oldest message shown, when there is one. */
        virtual void loadOlder() = 0;

        /** @return The question this server asks before a message is deleted. */
        static Question deleteQuestion() {
            return { QCoreApplication::translate("AppController", "messageBox.deleteMessage.title"),
                     QCoreApplication::translate("AppController", "messageBox.deleteMessage.body") };
        }

        virtual Question removeQuestion(const QModelIndex&) const { return deleteQuestion(); }

        /** @return Where its files go up to (AttachmentTransfer's target); empty for this server. */
        virtual QString uploadTarget() const { return {}; }

        /** @return The largest file it takes, given this server's @p home cap; 0 for none. */
        virtual qint64 maxFileBytes(qint64 home) const { return home; }

        /** @return Where a composer writes that has no channel id of this server: the channel, or with @p thread its open thread. */
        virtual QString target(bool) const { return {}; }

        /** @return The number this account's own rows carry, given its id here. */
        virtual quint64 selfNumber(quint64 homeId) const { return homeId; }

        /** @return Whether a row may be taken into the composer for an edit. */
        virtual bool editable(const QModelIndex&) const { return true; }

        /** @return Its own @ and # directory; nullptr where this server's people and channels are the directory. */
        virtual MentionCodec* mentions() { return nullptr; }

        /** What a composer says and takes here: its placeholder, the words at its right end, the largest file. */
        struct Prompt {
            QString placeholder;
            QString capLine;
            bool warn = false;
            bool enabled = true;
            qint64 fileCap = 0;
        };

        /** @return The channel's composer's or (@p thread) the open thread's; nothing where the place's controller sets them. */
        virtual std::optional<Prompt> prompt(bool, qint64) const { return std::nullopt; }

    signals:
        void promptChanged();
    };

}
