/**
 * @file CardText.h
 * @brief What a poll or a form says, read from its message once decrypted.
 * @author SashexSRB
 *
 * A card's content is its words as JSON (see model/Card.h). Wherever a
 * message is shown as a line of text, an excerpt, a reply's preview, a pin,
 * a search result or a notification, a card is shown as what it asks
 * instead of as that JSON.
 */

#pragma once

#include "src/model/Card.h"
#include "src/model/Media.h"
#include "src/model/Post.h"
#include "src/model/Message.h"
#include "TextSanitize.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>

namespace synapsys::utils::cards {

    /** @return A card's words, as its decrypted content holds them; empty for anything else, or for words that do not parse. */
    inline QJsonObject wordsOf(const synapsys::model::Message& m) {
        if (!synapsys::model::cards::isCardKind(m.kind()) || m.deleted()) return {};
        // Bounded like any message: the content is at most a message's length.
        const QJsonDocument doc = QJsonDocument::fromJson(m.content().toUtf8());
        return doc.isObject() ? doc.object() : QJsonObject();
    }

    /**
     * @return A poll's words as they may be shown.
     *
     * The author sealed them where the server cannot clean them: each is one
     * line, nothing invisible or reordering, so an option cannot reorder the
     * line it is drawn in or look like another.
     */
    inline synapsys::model::cards::PollText pollTextOf(const QJsonObject& words) {
        namespace c = synapsys::model::cards;
        c::PollText t = c::PollText::fromJson(words);
        t.question = synapsys::text::displayName(t.question, c::kMaxQuestionChars);
        for (QString& option : t.options) option = synapsys::text::displayName(option, c::kMaxOptionChars);
        return t;
    }

    /** @return A form's words as they may be shown; as pollTextOf(), the description keeping its own line breaks. */
    inline synapsys::model::cards::FormText formTextOf(const QJsonObject& words) {
        namespace c = synapsys::model::cards;
        c::FormText t = c::FormText::fromJson(words);
        t.title = synapsys::text::displayName(t.title, c::kMaxTitleChars);
        t.description = synapsys::text::withoutControlsKeepingLines(t.description, c::kMaxDescriptionChars);
        for (c::FormText::Item& item : t.questions) {
            item.label = synapsys::text::displayName(item.label, c::kMaxQuestionChars);
            for (QString& choice : item.choices) choice = synapsys::text::displayName(choice, c::kMaxOptionChars);
        }
        return t;
    }

    /** @return A post's words, as its decrypted content holds them; empty for anything else. */
    inline synapsys::model::posts::PostText postOf(const synapsys::model::Message& m) {
        // An announcement's and a forum post's words are the same shape.
        if ((m.type() != synapsys::model::MessageKind::Post && m.type() != synapsys::model::MessageKind::Forum) || m.deleted()) return {};
        const QJsonDocument doc = QJsonDocument::fromJson(m.content().toUtf8());
        synapsys::model::posts::PostText words = synapsys::model::posts::PostText::fromJson(doc.isObject() ? doc.object() : QJsonObject());

        // A member wrote the title, sealed where the server cannot clean it:
        // one line, nothing invisible or reordering, wherever it is shown.
        words.title = synapsys::text::displayName(words.title, synapsys::model::posts::kMaxTitleChars);
        return words;
    }

    /** @return A media item's title and the markup of what it shows, as its decrypted content holds them; empty for anything else. */
    inline synapsys::model::media::MediaText mediaOf(const synapsys::model::Message& m) {
        if (m.type() != synapsys::model::MessageKind::Media || m.deleted()) return {};
        const QJsonDocument doc = QJsonDocument::fromJson(m.content().toUtf8());
        synapsys::model::media::MediaText words = synapsys::model::media::MediaText::fromJson(doc.isObject() ? doc.object() : QJsonObject());
        words.title = synapsys::text::displayName(words.title, synapsys::model::media::kMaxTitleChars);
        return words;
    }

    /** @return A message as one line: a card as what it asks, a post or an item by its title, anything else as its content. */
    inline QString summary(const synapsys::model::Message& m) {
        namespace c = synapsys::model::cards;

        if (m.type() == synapsys::model::MessageKind::Post)
            return QCoreApplication::translate("CardText", "label.postSummary").arg(postOf(m).title);
        if (m.type() == synapsys::model::MessageKind::Forum)
            return QCoreApplication::translate("CardText", "label.forumSummary").arg(postOf(m).title);

        if (m.type() == synapsys::model::MessageKind::Media) {
            const QString title = mediaOf(m).title;
            if (m.target() == QLatin1String("video"))
                return QCoreApplication::translate("CardText", "label.videoSummary").arg(title);
            if (m.target() == QLatin1String("link"))
                return QCoreApplication::translate("CardText", "label.linkSummary").arg(title);
            return QCoreApplication::translate("CardText", "label.pictureSummary").arg(title);
        }

        if (m.type() == synapsys::model::MessageKind::Poll) {
            const c::PollText t = pollTextOf(wordsOf(m));
            return QCoreApplication::translate("CardText", "label.pollSummary").arg(t.question);
        }

        if (m.type() == synapsys::model::MessageKind::Form) {
            const c::FormText t = formTextOf(wordsOf(m));
            return QCoreApplication::translate("CardText", "label.formSummary").arg(t.title);
        }

        return m.content();
    }
}
