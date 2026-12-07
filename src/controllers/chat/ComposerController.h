/**
 * @file ComposerController.h
 * @brief Owns the message composer: its edit state, and dispatching send, edit and delete to whichever conversation is on screen.
 * @author SashexSRB
 */

#pragma once

#include <QObject>
#include <QModelIndex>
#include <QString>

#include "src/controllers/sources/MessageSource.h"
#include "src/controllers/sources/ChannelSources.h"
#include "src/controllers/sources/MentionCodec.h"
#include "src/controllers/sources/SourceBinding.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/content/MessageMarkup.h"
#include "src/ui/composer/GifPicker.h"

#include <QHash>
#include <QSet>

#include <functional>

class DynQTextEdit;
class QTimer;
class UiMessageModel;
class UiMessageView;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; class AttachmentTransfer; class GifService; class LinkPreviewFetcher; }

namespace synapsys::controller {

class UiController;
class ChannelController;
class NotesController;
class DmMessageSource;
class NoteMessageSource;
class DmMessageController;
class ComposerAttachments;

/** @brief Drives the composer widget and routes its output to a channel or a DM. */
class ComposerController : public QObject {
    Q_OBJECT
public:
    /** @brief What one composer writes in, and where it sends: the channel's, or a thread's. */
    struct Target {
        DynQTextEdit*            input = nullptr; ///< The composer.
        UiMessageView*           view = nullptr;  ///< The list it writes under.
        UiMessageModel*          model = nullptr; ///< What that list shows.
        std::function<quint64()> channel;         ///< Where it sends, as it is now; 0 for nowhere.
        bool                     main = false;    ///< The channel's own: it also writes to conversations.
        const ChannelSources*    sources = nullptr; ///< Whose messages a channel's words go to (MessageSource).
    };

    /** @brief Builds the controller. */
    explicit ComposerController(
        const Target&         target,
        UiController*           uiController,
        network::SocketManager* socketManager,
        session::ClientSession* session,
        ui::IUserPrompts*       prompts,
        ChannelController*      channelController,
        DmMessageController*    dmMessageController,
        network::AttachmentTransfer* attachmentTransfer,
        network::GifService*    gifService,
        QObject*                parent = nullptr
    );

    /** @brief Uploads again the images that failed only because the connection went. */
    void retryAttachments();

    /** @brief How large a file the server takes, as it said at login. @p bytes: The limit; 0 for a server that did not say. */
    void setMaxFileBytes(qint64 bytes);

    /**
     * @brief How large a file a conversation with a linked server's person takes: 0 for none at all
     *        (plexuspeople::fileCapBytes(): their server's maxFileMb, the conversation open both ways).
     * @param cap Given the person's store key and this server's limit.
     */
    void setRemoteFileCap(std::function<qint64(const QString& peer, qint64 homeBytes)> cap) { remoteCap_ = std::move(cap); }

    /** @return The largest file this composer takes for @p peer now (this server's limit for a channel or someone here); 0 for none. */
    qint64 fileCapFor(const QString& peer) const;

    /** @brief Connects the composer widget's and MessageListController's message signals. Call once. */
    void connectSignals();

    /** @brief Where it sends changed: ends an edit or reply, and keeps what was written for when it comes back. */
    void placeChanged();

    /** @brief Makes the attach button a menu that can also start a thread in the open channel. */
    void setThreadStarter(std::function<void()> start) { threadStarter_ = std::move(start); }

    /** @brief Where the main composer writes while a personal notebook is open: there, never to the server. */
    void setNotes(NotesController* notes);

    /** @brief Adds polls and forms to the attach button's menu. */
    void setCardStarter(std::function<void(const QString& kind, quint64 channelId)> start) { cardStarter_ = std::move(start); }

    /**
     * @brief Text as typed, made ready to send where this composer writes: mentions of
     *        people, roles and channels, and the server's emoji, turned into their tokens.
     */
    QString encodeOutgoing(const QString& typed) const;

public slots:
    /** @brief Sends, or commits an edit of, whatever is in the composer. */
    void sendMessage();

    /** @brief Loads a message into the composer as an in-progress edit. */
    void beginMessageEdit(const QModelIndex& index);

    /** @brief Abandons any in-progress edit and clears the composer. */
    void cancelMessageEdit();

    /** @brief Starts a reply: the next message sent answers this one. */
    void beginReply(const QModelIndex& index);

    /** @brief Drops the reply in progress, keeping whatever has been typed. */
    void cancelReply();

    /** @brief Ends any edit or reply, for a change of channel, conversation or session. */
    void resetComposerMode();

    /** @brief Keys each draft by the server it was written on, as @p server names it now. */
    void setServerKey(std::function<QString()> server) { server_ = std::move(server); }

    /** @brief Whether the drafts outlive the session that ends next: a switch keeps each server's, a sign-out none. */
    void setKeepDrafts(bool keep) { keepDrafts_ = keep; }

    /** @brief Starts editing the newest message of your own in view, if there is one. */
    void editLastOwnMessage();

    /**
     * @brief Ticks or unticks a checkbox in one of your own messages, by editing it.
     *
     * The tick is part of the text, so everyone else sees it the way they see
     * any edit, and the server never needs to know what a checkbox is.
     *
     * @param index The message.
     * @param taskIndex Which task, in order, counting from 0.
     */
    void toggleTask(const QModelIndex& index, int taskIndex);

    /** @brief Deletes a message, asking the user first unless told not to. */
    void deleteMessage(const QModelIndex& index, bool confirm);

signals:
    /** @brief Escape was pressed with no reply or edit to end: free for the chat to use. */
    void escapeUnused(Qt::KeyboardModifiers modifiers);

private:
    /** @brief See Target. */
    DynQTextEdit*            input_;
    UiMessageView*           view_;
    UiMessageModel*          model_;
    std::function<quint64()> channel_;
    bool                     main_;
    const ChannelSources*    sources_;

    /** @return Where it sends now; 0 for nowhere. */
    quint64 channelId() const;

    /** @return Where its words go: the open notebook, conversation or channel; nullptr while none is open. */
    MessageSource* messages() const;

    /** @return Where it writes: this server's channel or thread by id, else its source's channel or open thread. */
    QString where() const;

    /** @return Where its files go up to: the conversation's peer, or its source's target. */
    QString uploadTarget() const;

    /** @return The open place's own @ and # directory; nullptr where this server's is it. */
    MentionCodec* ownMentions() const;

    /** @return Whether @p outcome is done; its warning shown when it is not. */
    bool shown(const MessageSource::Outcome& outcome) const;

    /** @brief See setThreadStarter(). */
    std::function<void()> threadStarter_;

    /** @brief See setCardStarter(). */
    std::function<void(const QString&, quint64)> cardStarter_;

    /** @brief The attach button's menu: a file, or a thread; or straight to the file picker where there is no thread to start. */
    void attachClicked();

    /** @return The conversation it writes to; empty for a channel, or for a composer that writes to none. */
    QString dmPeer() const;

    /**
     * @brief Whether files may go where this composer writes now, a linked server's person's conversation weighed
     *        by fileCapFor(); sets the attachment trays' limit to it.
     * @return false for a linked server's person who takes none: nothing is to be added.
     */
    bool prepareAttachTarget();

    /** @brief This server's limit, as the login said (the trays' default until then). */
    qint64 homeMaxBytes_ = 25ll * 1024 * 1024;

    /** @brief See setRemoteFileCap(). */
    std::function<qint64(const QString&, qint64)> remoteCap_;

    /** @brief Manages page switching and the UI models. */
    UiController*           uiController_;

    /** @brief The connection to the server. */
    network::SocketManager* socketManager_;

    /** @brief The per-login session state. */
    session::ClientSession* session_;

    /** @brief How the user is asked questions. */
    ui::IUserPrompts*       prompts_;

    /** @brief Where channel messages are routed. */
    ChannelController*      channelController_;
    NotesController*        notes_ = nullptr;

    /** @return Whether this composer writes into a personal notebook now. */
    bool inNotebook() const;

    /** @brief Where direct messages are routed. */
    DmMessageController*    dmMessageController_;
    DmMessageSource*        dms_;
    NoteMessageSource*      notebook_ = nullptr;

    /** @brief The message being edited, empty when composing a new one. */
    QString editingMessageId_;

    /** @brief The channel the message being edited belongs to. */
    QString editingChannelId_;

    /** @brief True while an edit is in progress. */
    bool    isEditingMessage_ = false;

    /** @brief The reply header of the message being edited, kept so the edit does not drop it. */
    QString editingReplyRef_;

    /** @brief The message being replied to, empty when not replying. */
    QString replyingToId_;

    /** @brief Its author, whom the reply mentions if the banner's switch is on. */
    quint64 replyingToAuthor_ = 0;

    /** @brief The mention an edited reply carried, kept like its header. */
    quint64 editingReplyPing_ = 0;

    /** @brief The images of the message being edited, kept like its header. */
    QVector<utils::MessageMarkup::Attachment> editingAttachments_;

    /** @brief The files and videos of the message being edited, kept like its images. */
    QVector<utils::MessageMarkup::FileAttachment> editingFiles_;

    /** @brief The images, files and videos attached to the message being written. */
    ComposerAttachments* attachments_ = nullptr;

    /**
     * @brief What was left written in each channel and conversation, until a sign-out.
     *
     * Keyed by draftKey(); only ever in memory, never written anywhere.
     */
    QHash<QString, QString> drafts_;

    std::function<QString()> server_;
    bool keepDrafts_ = false;

    /** @brief The channel or conversation the composer is writing in, as draftKey() named it. */
    QString draftKey_;

    /** @return The key the composer's text is kept under now: the server, "c" and a channel id or "d" and a peer; "n" and a notebook, on every server; or empty. */
    QString draftKey() const;

    /** @brief Keeps what is written for the place being left and brings back what was left in the new one. */
    void swapDraft();

    /** @brief The source's words and file cap on the composer while it gives them (a hub's); then the defaults again. */
    void applyPrompt();
    SourceBinding<MessageSource> prompting_;
    bool prompted_ = false;

    /** @brief Set when Return was pressed before the images finished uploading. */
    bool sendWhenReady_ = false;

    /** @brief Opens the file picker and attaches what is chosen. */
    void pickAttachments();

    /** @brief Sends a message on to the current channel or DM. @return false if it could not be sent; the user has been told. */
    bool deliver(const QString& content, ComposerAttachments* images, ComposerAttachments* previewImage = nullptr);

    /** @brief Opens the GIF picker above the composer. */
    void openGifPicker(QWidget* anchor);

    /** @brief Sends a picked GIF as a message of its own, once its file is here and uploaded. */
    void sendGif(const GifPicker::Choice& choice);

    /** @brief Sends whatever GIFs have finished uploading. */
    void sendQueuedGifs();

    /** @brief Sends one of the server's stickers, a message of its own. */
    void sendSticker(quint64 id);

    /** @brief Where GIF searches and files come from. */
    network::GifService* gifs_ = nullptr;

    /** @brief The picker, made on first use. */
    GifPicker* gifPicker_ = nullptr;

    /** @brief Picked GIFs on their way up; no tray, they go as soon as they are. */
    ComposerAttachments* gifSend_ = nullptr;

    /** @brief KLIPY GIFs being fetched to be sent, with the name each goes under. */
    QHash<QString, QString> gifsToSend_;

    /** @brief The reply the picked GIFs answer, taken from the composer when picked. */
    QString gifReplyRef_;

    /** @brief Who that reply mentions, 0 for nobody. */
    quint64 gifReplyPing_ = 0;

    /** @brief Whether the composer is writing into a channel rather than a DM. @return true in a channel; mentions exist only there. */
    bool inChannel() const;

    /** @brief Everyone on the roster, for the @ autocomplete. @return Their names; empty in a DM. */
    QStringList mentionCandidates() const;

    /** @brief The roles that can be mentioned in the open channel, by name and id. @return The roles. */
    model::NamedIds mentionableRoles() const;

    /** @brief The roster as the @ autocomplete and mention encoding read it. */
    struct MentionIndex {
        QStringList names;                 ///< Every username, in no particular order.
        QHash<QString, QString> labels;    ///< Display name by username, for those with one.
        QHash<QString, quint64> idByName;  ///< User id by lowercased username.
    };

    /** @brief The index, rebuilt first if the roster changed since. @return The index. */
    const MentionIndex& mentionIndex() const;

    /** @brief See mentionIndex(). */
    mutable MentionIndex mentionIndex_;

    /** @brief Whether mentionIndex_ has to be rebuilt before it is read. */
    mutable bool mentionIndexStale_ = true;

    /** @brief Turns what was typed into what is sent: mentions encoded, reply header added. @return The message text, markup included. */
    QString composeOutgoing(const QString& typed, const QString& replyRef, quint64 replyPing,
                            const QVector<utils::MessageMarkup::Attachment>& attachments,
                            const QVector<utils::MessageMarkup::FileAttachment>& files,
                            const utils::MessageMarkup::LinkPreview& preview = {}) const;

    // --- Link previews: fetched by the sender, carried in the message ---

    /** @return Whether a link typed here gets a preview: the setting, and not in an ephemeral DM or an edit. */
    bool previewsAllowedHere() const;

    /** @brief Looks at what is typed and fetches, keeps or drops the preview. */
    void refreshLinkPreview();

    /** @brief Forgets the preview being shown. */
    void clearLinkPreview(bool releaseImage);

    /** @brief Shows the preview as it stands in the composer's card. */
    void showLinkPreview();

    /** @brief The preview to send with what is typed, and its picture if that is ready. */
    utils::MessageMarkup::LinkPreview previewForSend(const QString& typed, utils::MessageMarkup::Attachment* image) const;

    /** @brief Fetches what previews show. */
    network::LinkPreviewFetcher* previewFetcher_ = nullptr;

    /** @brief The preview's picture on its way up; no tray, and no complaints if it fails. */
    ComposerAttachments* previewImage_ = nullptr;

    /** @brief Waits for typing to pause before a link is looked at. */
    QTimer* previewDebounce_ = nullptr;

    /** @brief The link the preview is for, fetched or being fetched; empty for none. */
    QString previewLink_;

    /** @brief The preview once it has come; invalid while it is being fetched. */
    utils::MessageMarkup::LinkPreview preview_;

    /** @brief Links whose preview was taken off, which are not fetched again in this message. */
    QSet<QString> dismissedLinks_;

    /** @brief The preview of the message being edited, kept while its link stays in the text. */
    utils::MessageMarkup::LinkPreview editingPreview_;
};

} // namespace synapsys::controller