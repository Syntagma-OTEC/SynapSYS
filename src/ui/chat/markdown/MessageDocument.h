/**
 * @file MessageDocument.h
 * @brief Turns a message's Markdown into a laid-out rich-text document.
 * @author SashexSRB
 *
 * GitHub-flavoured Markdown through Qt's own importer: emphasis, headings,
 * lists and task lists, quotes, code, tables, links. On top of it, the
 * message markup (mentions), ||spoilers||, GitHub's alerts
 * (> [!NOTE] and the rest), syntax colouring in fenced code, and the emoji
 * enlargement plain messages always had.
 *
 * The text comes from other people, so three things are refused outright:
 * raw HTML is never interpreted, images are never loaded (an image path
 * would otherwise make every reader's client open a file of its choosing),
 * and links are only ever opened by the caller, after a click.
 */

#pragma once

#include <QPixmap>
#include <functional>

#include <QAbstractTextDocumentLayout>
#include <QColor>
#include <QFont>
#include <QHash>
#include <QPointF>
#include <QRectF>
#include <QSet>
#include <QString>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QVector>
#include <functional>
#include <memory>

class QPainter;

namespace MessageDocument {

    /** @brief Resolves a user id to the name a mention shows. */
    using NameForId = std::function<QString(quint64)>;

    /**
     * @struct Roles
     * @brief What a document needs to show role mentions.
     */
    struct Roles {
        NameForId                      name;    ///< The role's name; without it role tokens show as typed.
        std::function<QColor(quint64)> colour;  ///< The role's colour; invalid for the accent.
        QSet<quint64>                  pinging; ///< The roles the server stamped as pinging; the rest show as plain text.
    };

    /**
     * @struct Style
     * @brief The colours and fonts a document is built and painted with.
     */
    struct Style {
        QFont  font;                  ///< Body text.
        QColor text;                  ///< Ordinary text.
        QColor link;                  ///< Links.
        QColor mention;               ///< Mention wash.
        QColor mentionText;           ///< Mention text.
        QColor codeBackground;        ///< Behind inline code and code blocks.
        QColor codeBorder;            ///< Around them.
        QColor rule;                  ///< Quote bars and the rule under a table header.
        QColor spoiler;               ///< What covers a hidden spoiler.
        bool   dark = true;           ///< Picks the dark or light code and alert colours.
    };

    /** @brief GitHub's alert kinds, as in "> [!NOTE]". */
    enum class Alert { Note = 1, Tip, Important, Warning, Caution };

    /**
     * @struct BlockRun
     * @brief A run of consecutive blocks drawn as one unit: a code block, an alert.
     */
    struct BlockRun {
        int   first = 0;          ///< Number of the first block.
        int   last  = 0;          ///< Number of the last block.
        Alert alert = Alert::Note; ///< Which alert, for an alert run.
    };

    /**
     * @struct Spoiler
     * @brief Where one spoiler sits in the document.
     */
    struct Spoiler {
        int start = 0; ///< First character.
        int end   = 0; ///< One past the last.
    };

    /**
     * @struct Built
     * @brief A laid-out message and what can be clicked in it.
     */
    struct Built {
        std::unique_ptr<QTextDocument> doc; ///< The document, width already set.
        QVector<Spoiler> spoilers;          ///< In document order.
        QVector<Spoiler> inlineCode;        ///< Inline code runs, drawn as pills.
        QVector<Spoiler> mentions;          ///< Mentions of people and channels, drawn as pills.
        QHash<int, QColor> mentionColours;  ///< A pill's own colour by its start, for role mentions.
        QVector<BlockRun> codeBlocks;       ///< Fenced code, drawn in a box.
        QVector<BlockRun> alerts;           ///< GitHub alerts.
        int tasks = 0;                      ///< Task list items, in document order.
    };

    /**
     * @brief Builds a message body.
     * @param body The body, reply header already removed.
     * @param nameForId Names for mentions.
     * @param allowEveryone Whether the author's @everyone and @here are mentions.
     * @param style Fonts and colours.
     * @param width Wrap width in pixels.
     * @param nameForChannel Names for channel links; without it they show as typed.
     * @param roles Names, colours and stamps for role mentions.
     * @return The document.
     */
    Built build(const QString& body, const NameForId& nameForId, bool allowEveryone, const Style& style, int width,
                const NameForId& nameForChannel = {}, const Roles& roles = {});

    /** @brief The address a channel link carries, followed by the channel's id. */
    inline constexpr const char* kChannelLinkScheme = "synapsys-channel:";

    /** @brief The address a mention of a person carries, followed by their user id; it opens their card. */
    inline constexpr const char* kUserLinkScheme = "synapsys-user:";

    /**
     * @brief Builds text that is not Markdown, such as the deleted-message label.
     * @param text The text.
     * @param style Fonts and colours; the font should already carry any italics.
     * @param width Wrap width in pixels.
     * @return The document.
     */
    Built buildPlain(const QString& text, const Style& style, int width);

    /**
     * @brief Paints a document, covering the spoilers that are not revealed.
     * @param painter The painter.
     * @param built The document.
     * @param topLeft Where its top-left corner goes.
     * @param style The colours it was built with.
     * @param revealed Indices of the spoilers to show.
     * @param selections Text marked as selected, for a reader that selects; none in a message.
     */
    void paint(QPainter* painter, const Built& built, const QPointF& topLeft, const Style& style, const QSet<int>& revealed,
               const QVector<QAbstractTextDocumentLayout::Selection>& selections = {});

    /**
     * @struct Link
     * @brief A link that was pointed at.
     */
    struct Link {
        QString href; ///< Where it goes; empty if there was no link.
        QString text; ///< What it says, which may be something else entirely.
    };

    /**
     * @brief The link under a point.
     * @param built The document.
     * @param pos The point, relative to the document's top-left corner.
     * @return The link, with an empty address if there is none.
     */
    Link linkAt(const Built& built, const QPointF& pos);

    /**
     * @brief The spoiler under a point.
     * @param built The document.
     * @param pos The point, relative to the document's top-left corner.
     * @return Its index, -1 if there is none.
     */
    int spoilerAt(const Built& built, const QPointF& pos);

    /**
     * @brief The task checkbox under a point.
     * @param built The document.
     * @param pos The point, relative to the document's top-left corner.
     * @return The task's index in document order, -1 if there is none.
     */
    int taskAt(const Built& built, const QPointF& pos);

    /**
     * @brief A one-line, formatting-free excerpt, for reply previews and the DM list.
     * @param text The message text, markup included.
     * @param nameForId Names for mentions.
     * @param maxChars Longest excerpt, before the ellipsis.
     * @param nameForChannel Names for channel links.
     * @param nameForRole Names for role mentions.
     * @return The excerpt, with spoilers masked; for a message of only images, how many.
     */
    QString plainExcerpt(const QString& text, const NameForId& nameForId, int maxChars, const NameForId& nameForChannel = {},
                         const NameForId& nameForRole = {});


    /**
     * @brief Where the server's emoji come from, for build() to draw them.
     *
     * Set once by the app; until then, and in anything that never sets it,
     * each one is shown by its :name:.
     */
    struct CustomEmoji {
        std::function<bool(quint64 id)> known;                          ///< Whether the server has it.
        std::function<QPixmap(quint64 id, int edge, qreal ratio)> picture; ///< What it looks like now.
    };

    /** @brief Says where the server's emoji come from; see CustomEmoji. */
    void setCustomEmoji(const CustomEmoji& source);

    /**
     * @brief The format of a character that draws one of the server's emoji, as a message beside text in @p font does.
     *
     * For an editor that shows them as they are typed: QChar::ObjectReplacementCharacter
     * in this format, in a document registerCustomEmoji() was called for.
     *
     * @param base The format around it, which it keeps the rest of.
     */
    QTextCharFormat customEmojiFormat(const QTextCharFormat& base, quint64 id, const QFont& font);

    /** @brief Lets @p doc draw what customEmojiFormat() makes. */
    void registerCustomEmoji(QTextDocument* doc);

    /** @return The server emoji a character in @p format draws; 0 for any other character. */
    quint64 customEmojiId(const QTextFormat& format);

}
