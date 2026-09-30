/**
 * @file DmTranscript.h
 * @brief Writes a direct conversation out as one self-contained HTML file.
 * @author SashexSRB
 *
 * The one deliberate way to keep an ephemeral conversation: the person saving
 * it picks where the file goes, and the other person is told. One file, so it
 * opens in any browser and moves as one thing: names, times, formatting and
 * replies as in the app, images embedded, and the points where history was
 * switched on or off shown where they happened.
 *
 * The file is not encrypted. That is the point of it, and the page says so.
 */

#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QVector>

#include <functional>

#include "src/utils/MessageMarkup.h"

namespace synapsys::utils::DmTranscript {

    /** @brief One line of the conversation. */
    struct Entry {
        QString   id;             ///< The message's id, what replies name.
        QString   author;         ///< Who wrote it; empty for a divider.
        bool      mine = false;   ///< Written by whoever is saving.
        QDateTime when;           ///< When it was sent.
        QString   text;           ///< The message, markup included, or the divider's line.
        bool      edited = false; ///< Whether it was edited.
        bool      divider = false;///< An event rather than a message.
    };

    /** @brief What the page says about itself. */
    struct Header {
        QString peerName;   ///< Who the conversation is with.
        QString savedBy;    ///< Who is saving it.
        QDateTime savedAt;  ///< When.
    };

    /** @brief The decrypted file behind an image, empty if it is not available. */
    using ImageSource = std::function<QByteArray(const MessageMarkup::Attachment&)>;

    /**
     * @brief The page.
     *
     * Everything anyone wrote is escaped: names and text are data in the
     * page, never markup, whoever wrote them.
     *
     * @param header About the conversation.
     * @param entries Its lines, oldest first.
     * @param images Where image files come from.
     * @param names Names for mentions.
     * @return A complete HTML document.
     */
    QString html(const Header& header, const QVector<Entry>& entries,
                 const ImageSource& images, const MessageMarkup::NameForId& names);

}
