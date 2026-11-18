/**
 * @file DocsText.h
 * @brief Reading a docs page's words: where its pictures, videos and files go, and its links to other pages.
 * @author SashexSRB
 *
 * A page's words are Markdown (model/Docs.h). A paragraph made of nothing but
 * `![caption](media:key)` places, one or several, is a row of the page's
 * files, side by side; everything else is Markdown as a message shows it. A
 * fenced code block is never read for places: what is inside it is shown as
 * written. A link to another page of the channel is `[words](page:id)`.
 */

#pragma once

#include "src/utils/MessageMarkup.h"

#include <QHash>
#include <QJsonObject>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

namespace synapsys::utils::docs {

    /** @brief One place in a row: which file, and the words under it. */
    struct FileSlot {
        QString key;
        QString caption;
    };

    /** @brief A stretch of a page: Markdown, or a row of files. */
    struct Block {
        enum class Kind { Markdown, Media };

        Kind kind = Kind::Markdown;
        QString markdown;         ///< For Markdown.
        QVector<FileSlot> places; ///< For a row.
    };

    /** @return A page's words in the order they are shown. */
    QVector<Block> blocks(const QString& body);

    /** @brief One of a page's files, as its token says. */
    struct Media {
        enum class Kind { Picture, Video, File };

        Kind kind = Kind::Picture;
        MessageMarkup::Attachment picture;      ///< For a picture; a video's poster, when it has one.
        MessageMarkup::FileAttachment file;     ///< For a video or a file.

        /** @return The id of its blob. */
        QString id() const { return kind == Kind::Picture ? picture.id : file.id; }
    };

    /** @return A page's files, in the order its tokens list them; a poster comes with its video, not on its own. */
    QVector<Media> mediaOf(const QStringList& tokens);

    /**
     * @return The file @p key places: the first whose id starts with it. A key is at least
     *         model::docs::kMediaKeyChars long, so two files sharing one is next to never.
     */
    const Media* find(const QVector<Media>& media, const QString& key);

    /** @return The key to place a new file by: the shortest start of its id no file before it shares. */
    QString keyFor(const QString& id, const QVector<Media>& before);

    /** @return The place of the file with @p key, as written: `![caption](media:key)`. */
    QString placeText(const QString& key, const QString& caption);

    /** @return A link to a page, as written: `[title](page:id)`. */
    QString pageLinkText(const QString& pageId, const QString& title);

    /** @return The page a link goes to; empty for a link that is not to a page. */
    QString pageOfLink(const QString& href);

    /** @return The tokens of the files a page has, one each: images first, then files and videos. */
    QStringList tokensOf(const QVector<MessageMarkup::Attachment>& pictures, const QVector<MessageMarkup::FileAttachment>& files);

    /** @return The keys @p body places, each once. */
    QSet<QString> placedKeys(const QString& body);

    /** @return The pages @p body links to, each once, in the order it first does; at most model::docs::kMaxLinks. */
    QStringList linkedPages(const QString& body);

    /** @return @p markdown with every link to a page made its words alone: for a copy that leaves the channel. */
    QString withoutPageLinks(const QString& markdown);

    /**
     * @brief What a comment says, sealed as one: its words, and for the first of a thread the text it is about,
     *        as the page showed it (block, where in its text, and the quote), and a suggestion's new text.
     */
    struct CommentWords {
        QString text;
        QString quote;
        int block = -1;            ///< Which stretch of the page; -1 for a reply.
        int from = 0;              ///< Where the quote started in its text.
        QString replacement;       ///< A suggestion's.

        QJsonObject toJson() const;
        static CommentWords fromJson(const QJsonObject& o);
    };

    /**
     * @return Where @p quote is in @p texts (each stretch's text as shown), as {block, from}: in @p block nearest
     *         @p from, else the first anywhere; {-1, 0} when it is nowhere.
     */
    QPair<int, int> findQuote(const QStringList& texts, int block, int from, const QString& quote);

    /**
     * @return @p body with @p quote in its @p block replaced by @p replacement: the occurrence that is the
     *         @p occurrence-th in that stretch's Markdown, or its last; nothing when the Markdown does not hold the
     *         quote as written (it changed, or formatting runs through it).
     */
    std::optional<QString> withSuggestion(const QString& body, int block, const QString& quote, int occurrence,
                                          const QString& replacement);
}
