/**
 * @file MessageMarkup.h
 * @brief The small markup a message's text carries for mentions and replies.
 * @author SashexSRB
 *
 * Both live inside the text itself, so they are encrypted with it: NCCrypt in
 * a channel, the ratchet in a DM. The server stores and relays nothing it
 * could read about who mentioned or replied to whom.
 *
 * A mention is `<@userId>`. It names the account, not the name, so a rename
 * shows up in every message at once and a mention cannot go stale. A reply is
 * one `<reply:id>` header at the very start of the text, where id is the
 * parent's message id in a channel and its timestamp in a DM. A reply that
 * notifies the parent's author says so in the header, `<reply:id@userId>`,
 * which is what the composer's mention switch on a reply sets.
 * `<@everyone>` and `<@here>` name everybody and everybody online. Whether
 * those notify is decided by whoever reads them, from the author's role: the
 * server cannot see them to enforce anything.
 *
 * A channel is `<#channelId>`, typed as "#" and its name, and shown by the
 * channel's current name, so it follows a rename.
 *
 * A forward has a header of its own in the reply's place, saying where the
 * copy that follows came from; see model/Forward.h.
 *
 * Images follow the reply header, one `<img:...>` each, before the text. A
 * token carries everything needed to show the image without asking anyone:
 * the server's id for the encrypted blob, the key it is encrypted under,
 * its type, its size in pixels and bytes, and its file name. The key is
 * what makes the blob readable, which is why it lives here and nowhere else.
 *
 * Files and videos come after the images, one `<file:...>` or `<video:...>`
 * each: the blob's id and key, the file's size and name, and for a video its
 * size in pixels, its length and the image that is its poster. The poster is
 * an image token like any other, sealed and fetched the same way; the video
 * only names it, and a card draws it.
 */

#pragma once

#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

namespace synapsys::utils::MessageMarkup {

    /**
     * @struct Mention
     * @brief One mention in rendered text.
     */
    struct Mention {
        /** @brief What a mention names. */
        enum class Kind { User, Everyone, Here, Role };

        int     start  = 0;          ///< Offset of the '@' in the rendered text.
        int     length = 0;          ///< Length of "@name".
        quint64 userId = 0;          ///< The account, or for Kind::Role the role; 0 for everyone and here.
        Kind    kind   = Kind::User; ///< Whom it names.
    };

    /**
     * @struct Rendered
     * @brief Text as it is shown, with where its mentions are.
     */
    struct Rendered {
        QString          text;     ///< Mentions replaced by "@name".
        QVector<Mention> mentions; ///< One entry per mention, in order.
    };

    /**
     * @struct Attachment
     * @brief One image a message carries.
     */
    struct Attachment {
        QString    id;         ///< The server's name for the encrypted blob, 32 hex characters.
        QByteArray key;        ///< The 32-byte key the blob is encrypted under.
        QString    type;       ///< "png", "jpeg", "webp" or "gif".
        int        width = 0;  ///< In pixels.
        int        height = 0; ///< In pixels.
        qint64     bytes = 0;  ///< Size of the image itself.
        QString    name;       ///< File name, as sent.

        /** @brief Equal when every field is. */
        bool operator==(const Attachment& o) const {
            return id == o.id && key == o.key && type == o.type && width == o.width
                && height == o.height && bytes == o.bytes && name == o.name;
        }
    };

    /**
     * @struct FileAttachment
     * @brief One file, video or sound a message carries.
     *
     * Nothing about the file is read to show it: a file is its name and size,
     * a video its poster and a sound its cover, which are images, and the
     * bytes are only ever decrypted for a save, or for playing once somebody
     * asks. A sound plays in its card, as in a media channel.
     */
    struct FileAttachment {
        /** @brief How the file is shown. */
        enum class Kind {
            File,  ///< A card to save it from.
            Video, ///< A poster to play it from.
            Audio  ///< A sound to play, from a card or a media channel.
        };

        Kind       kind = Kind::File; ///< How it is shown.
        QString    id;                ///< The server's name for the encrypted blob, 32 hex characters.
        QByteArray key;               ///< The 32-byte key the blob is encrypted under.
        qint64     bytes = 0;         ///< Size of the file itself.
        QString    name;              ///< File name, as sent.
        int        width = 0;         ///< A video's width in pixels; 0 if unknown.
        int        height = 0;        ///< A video's height in pixels; 0 if unknown.
        qint64     durationMs = 0;    ///< A video's or a sound's length; 0 if unknown.
        QString    posterId;          ///< The image that is a video's poster or a sound's cover; empty for none.

        /** @brief Equal when every field is. */
        bool operator==(const FileAttachment& o) const {
            return kind == o.kind && id == o.id && key == o.key && bytes == o.bytes && name == o.name
                && width == o.width && height == o.height && durationMs == o.durationMs && posterId == o.posterId;
        }
    };

    /** @brief Longest file name a file or video carries. */
    inline constexpr int kFileNameMax = 128;

    /**
     * @brief Most images, and most files, a message is taken to carry.
     *
     * What the composer lets one message hold (a video counts twice, for its
     * poster). Receivers act on no more than this many of each, however many
     * tokens a crafted message strings together; the rest are not shown or
     * fetched, and are left out of the body as the others are.
     */
    inline constexpr int kMaxPerMessage = 10;

    /**
     * @struct LinkPreview
     * @brief The card a message shows for a link, as its sender's client fetched it.
     *
     * Only ever what the sender says: readers never contact the site. The
     * card shows the link's real host, and opening it goes through the usual
     * "open link?" question, so a title that lies does not get far.
     */
    struct LinkPreview {
        QString url;          ///< The link, https only.
        QString site;         ///< The site's own name, or its host.
        QString title;        ///< Its title.
        QString description;  ///< A line or two about it.
        QString imageId;      ///< The attachment that is its picture; empty for none.

        /** @return Whether it has what a card needs: a link and something to say about it. */
        bool isValid() const { return !url.isEmpty() && (!title.isEmpty() || !description.isEmpty()); }

        /** @brief Equal when every field is. */
        bool operator==(const LinkPreview& o) const {
            return url == o.url && site == o.site && title == o.title && description == o.description && imageId == o.imageId;
        }
    };

    /** @brief Longest link a preview carries. */
    inline constexpr int kPreviewUrlMax = 2048;
    /** @brief Longest site name. */
    inline constexpr int kPreviewSiteMax = 100;
    /** @brief Longest title. */
    inline constexpr int kPreviewTitleMax = 200;
    /** @brief Longest description. */
    inline constexpr int kPreviewDescriptionMax = 300;

    /** @brief Resolves a user id to the name to show; the caller supplies any fallback. */
    using NameForId = std::function<QString(quint64)>;

    /** @brief Resolves a typed name to a user id, 0 if there is no such user. */
    using IdForName = std::function<quint64(const QString&)>;

    /**
     * @brief Whether a message is a forward: a copy of another, under a header saying where from (model/Forward.h).
     * @param text The message text, markup included.
     */
    bool isForward(const QString& text);

    /**
     * @brief The reply reference at the start of a message.
     * @param text The message text, markup included.
     * @return The parent's id, empty if this is not a reply.
     */
    QString replyRef(const QString& text);

    /**
     * @brief Who a reply notifies, if anyone.
     * @param text The message text, markup included.
     * @return The parent's author when the reply mentions them, otherwise 0.
     */
    quint64 replyPing(const QString& text);

    /**
     * @brief The message text without its reply header and images.
     * @param text The message text, markup included.
     * @return What was typed.
     */
    QString body(const QString& text);

    /**
     * @brief The images a message carries.
     * @param text The message text, markup included.
     * @return The images, in order; tokens that do not parse, or come after kMaxPerMessage, are left out.
     */
    QVector<Attachment> attachments(const QString& text);

    /**
     * @brief The files and videos a message carries.
     * @param text The message text, markup included.
     * @return Them, in order; tokens that do not parse, or come after kMaxPerMessage, are left out.
     */
    QVector<FileAttachment> files(const QString& text);

    /**
     * @brief Every attachment id the tokens at the start of a message name: images, files, posters and covers, a
     *        preview's picture, in order, each once.
     *
     * What a send to a linked server's person names as the files to push with it (17g-3).
     *
     * @param text The message text, markup included.
     * @return The ids, 32 lower-case hex digits each.
     */
    QStringList attachmentIds(const QString& text);

    /**
     * @brief The same message with every attachment id in its tokens put through @p map (17g-3).
     *
     * Exactly the tokens attachments(), files() and linkPreview() read, each id at its own place: images, files,
     * videos and sounds with their posters and covers, and a preview's picture. The words after the tokens, and
     * anything a token does not read, stay as they are. A map that answers anything but 32 lower-case hex digits
     * leaves zeros there, so no id survives unmapped.
     *
     * @param text The message text, markup included.
     * @param map From the id the message names to the one kept.
     * @return The message, the same length.
     */
    QString rewriteAttachmentIds(const QString& text, const std::function<QString(const QString&)>& map);

    /**
     * @brief A file name fit to suggest for saving: one component, nothing hidden or special.
     *
     * A name cut to fit keeps its extension.
     *
     * @param name The name as it came, from a message somebody else wrote.
     * @param max The longest it may be.
     * @return The name reduced to its last path component and trimmed, possibly empty.
     */
    QString safeFileName(const QString& name, int max = 64);

    /**
     * @brief Puts image tokens in front of a body.
     *
     * Goes inside withReply(), so the reply header stays first.
     *
     * @param attachments The images.
     * @param body The text after them.
     * @return The combined text.
     */
    QString withAttachments(const QVector<Attachment>& attachments, const QString& body);

    /**
     * @brief Puts file and video tokens in front of a body.
     *
     * Goes inside withAttachments() and outside withLinkPreview(), so the
     * order is reply header, images, files, preview, then what was typed.
     *
     * @param files The files and videos.
     * @param body The text after them.
     * @return The combined text.
     */
    QString withFiles(const QVector<FileAttachment>& files, const QString& body);

    /**
     * @brief Puts a link preview in front of a body.
     *
     * Goes inside withFiles(), so the order is reply header, images, files,
     * preview, then what was typed. Fields are cut to their limits; a preview
     * that is not valid, or not https, is left out.
     *
     * @param preview The preview.
     * @param body The text after it.
     * @return The combined text.
     */
    QString withLinkPreview(const LinkPreview& preview, const QString& body);

    /**
     * @brief The link preview a message carries.
     * @param text The message text, markup included.
     * @return The preview; invalid if there is none or it does not parse.
     */
    LinkPreview linkPreview(const QString& text);

    /**
     * @brief Whether a preview is for a link the message itself shows.
     *
     * The card is the sender's word, and nothing ties it to the text: a
     * message could say one address and carry a card for another. The
     * card's host must be the host of an https link in the body. Hosts and
     * not whole links, because the composer turns an @name or a #channel
     * inside a link's path into a token of its own.
     *
     * @param preview The preview the message carries.
     * @param body The message's body, after its tokens.
     * @return true if the card may be shown.
     */
    bool previewFitsBody(const LinkPreview& preview, const QString& body);

    /**
     * @brief The line a preview card shows above its title.
     *
     * The link's real host first, in ASCII (punycode for any other script),
     * since that is what the card is for; then the name the site gave
     * itself, if it says anything more. That name is whatever the sender's
     * client was told and may claim to be anyone.
     *
     * @param preview The preview.
     * @return The line.
     */
    QString previewSiteLine(const LinkPreview& preview);

    /**
     * @brief The first link worth a preview in what was typed.
     *
     * An https link outside code, with trailing punctuation that belongs to
     * the sentence taken off.
     *
     * @param body What was typed.
     * @return The link, empty for none.
     */
    QString firstPreviewableLink(const QString& body);

    /**
     * @brief Puts a reply header in front of a body.
     * @param ref The parent's id; empty for no header.
     * @param body The text after it.
     * @param pingUserId The parent's author to notify, 0 for a quiet reply.
     * @return The combined text.
     */
    QString withReply(const QString& ref, const QString& body, quint64 pingUserId = 0);

    /**
     * @brief Whether a message names an account, in its body or by replying with a mention.
     * @param text The message text, markup included.
     * @param userId The account.
     * @return true if it does.
     */
    bool mentions(const QString& text, quint64 userId);

    /**
     * @brief Turns typed "@name" into mention tokens.
     *
     * Only names that resolve are turned; anything else is left as typed.
     * "@everyone" and "@here" are turned only for someone allowed to use them,
     * and otherwise go through the name lookup like any other word.
     *
     * @param text What the user typed.
     * @param idForName Name lookup.
     * @param allowEveryone Whether "@everyone" and "@here" become tokens.
     * @return The text with tokens in place of the names that resolved.
     */
    QString encodeMentions(const QString& text, const IdForName& idForName, bool allowEveryone = false);

    /**
     * @brief Turns typed "#name" into channel tokens.
     *
     * Names may have spaces, so each '#' takes the longest channel name that
     * follows it, ignoring case. Anything that names no channel, a colour
     * code or any other hash, stays as typed.
     *
     * @param text What the user typed.
     * @param channels Every channel's name and id.
     * @return The text with tokens in place of the channels that resolved.
     */
    QString encodeChannelMentions(const QString& text, const QVector<QPair<QString, quint64>>& channels);

    /**
     * @brief Turns mention and channel tokens back into "@name" and "#name", for editing.
     *
     * For an edit, people are named by username: that is what is typed, and
     * what the mention is made of again on the way out. A display name is
     * anyone's text, and in the editor it would be read as Markdown.
     *
     * @param body The body, without a reply header.
     * @param nameForId Id lookup; a person it has no name for stays a token.
     * @param nameForChannel Channel name lookup; channel tokens are left alone without it.
     * @param nameForRole Role name lookup; role tokens are left alone without it.
     * @return The text as the user would have typed it.
     */
    QString decodeMentions(const QString& body, const NameForId& nameForId, const NameForId& nameForChannel = {},
                           const NameForId& nameForRole = {});

    /**
     * @brief Turns typed "@Role Name" into role tokens.
     *
     * Role names may have spaces, so each '@' takes the longest role name
     * that follows it, ignoring case. Run after encodeMentions(), so a user
     * and a role of the same name resolve to the user; an '@' already in a
     * token is left alone.
     *
     * @param text What the user typed, user mentions already encoded.
     * @param roles Each role that may be mentioned here, by name and id.
     * @return The text with tokens in place of the roles that resolved.
     */
    QString encodeRoleMentions(const QString& text, const QVector<QPair<QString, quint64>>& roles);

    /**
     * @brief Every role a body mentions.
     * @param body The body, without a reply header.
     * @return The role ids, once each, in the order they first appear.
     */
    QVector<quint64> mentionedRoles(const QString& body);

    /**
     * @brief The text to show, and where its mentions are.
     * @param body The body, without a reply header.
     * @param nameForId Id lookup.
     * @param nameForChannel Channel name lookup; channel tokens are left alone without it.
     * @param nameForRole Role name lookup; role tokens are left alone without it.
     * @return The rendered text and its mention spans.
     */
    Rendered render(const QString& body, const NameForId& nameForId, const NameForId& nameForChannel = {},
                    const NameForId& nameForRole = {});

    /**
     * @brief Every account a body mentions.
     * @param body The body, without a reply header.
     * @return The user ids, once each.
     */
    QSet<quint64> mentionedUsers(const QString& body);

    /**
     * @brief Whether a body contains @everyone.
     * @param body The body, without a reply header.
     * @return true if it does.
     */
    bool mentionsEveryone(const QString& body);

    /**
     * @brief Whether a body contains @here.
     * @param body The body, without a reply header.
     * @return true if it does.
     */
    bool mentionsHere(const QString& body);

    /**
     * @brief Makes every line break in a body a hard break, the way chat expects.
     *
     * Markdown joins consecutive lines into one paragraph; in a message a
     * new line should stay one. Code fences are left alone, and so are blank
     * lines, which still separate paragraphs. A quote also ends with the last
     * line that starts with '>', where Markdown would carry on into the next,
     * and a blank line after a quote becomes an invisible paragraph, so two
     * quotes one after the other stay two.
     *
     * @param body The body, as typed.
     * @return The same body with each non-blank line outside code ending in a hard break.
     */
    QString withHardLineBreaks(const QString& body);

    /**
     * @brief How many task list items ("- [ ]", "- [x]") a text has, outside code fences.
     * @param text The message text.
     * @return The count.
     */
    int taskCount(const QString& text);

    /**
     * @brief Ticks or unticks one task list item.
     * @param text The message text, markup included.
     * @param taskIndex Which item, in order, counting from 0.
     * @return The text with that item flipped, or unchanged if there is no such item.
     */
    QString toggleTask(const QString& text, int taskIndex);

}
