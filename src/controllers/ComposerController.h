/**
 * @file ComposerController.h
 * @brief Owns the message composer: its edit state, and dispatching
 *        send, edit and delete to whichever conversation is on screen.
 * @author SashexSRB
 *
 * Translation contexts here are still "AppController" on purpose: the .ts
 * files key these strings under that context, and renaming it would drop both
 * translations back to the raw keys.
 */

#pragma once

#include <QObject>
#include <QModelIndex>
#include <QString>

#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/MessageMarkup.h"

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; class AttachmentTransfer; }

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

namespace synapsys::controller {

class UiController;
class ChannelController;
class DmMessageController;
class ComposerAttachments;

/**
 * @class ComposerController
 * @brief Drives the composer widget and routes its output to a channel or a DM.
 */
class ComposerController : public QObject {
    Q_OBJECT
public:
    /**
     * @brief Builds the controller.
     * @param ui Qt Designer UI pointer for direct widget access.
     * @param uiController Manages page switching and the UI models.
     * @param socketManager The connection to the server.
     * @param session The per-login session state.
     * @param prompts How the user is asked questions.
     * @param channelController Where channel messages are routed.
     * @param dmMessageController Where direct messages are routed.
     * @param attachmentTransfer Where attached images are uploaded.
     * @param parent Qt parent object.
     */
    explicit ComposerController(
        Ui::MainWindow*         ui,
        UiController*           uiController,
        network::SocketManager* socketManager,
        session::ClientSession* session,
        ui::IUserPrompts*       prompts,
        ChannelController*      channelController,
        DmMessageController*    dmMessageController,
        network::AttachmentTransfer* attachmentTransfer,
        QObject*                parent = nullptr
    );

    /** @brief Uploads again the images that failed only because the connection went. */
    void retryAttachments();

    /** @brief Connects the composer widget's and UiController's message signals. Call once. */
    void connectSignals();

public slots:
    /** @brief Sends, or commits an edit of, whatever is in the composer. */
    void sendMessage();

    /**
     * @brief Loads a message into the composer as an in-progress edit.
     * @param index The message to edit.
     */
    void beginMessageEdit(const QModelIndex& index);

    /** @brief Abandons any in-progress edit and clears the composer. */
    void cancelMessageEdit();

    /**
     * @brief Starts a reply: the next message sent answers this one.
     * @param index The message being replied to.
     */
    void beginReply(const QModelIndex& index);

    /** @brief Drops the reply in progress, keeping whatever has been typed. */
    void cancelReply();

    /** @brief Ends any edit or reply, for a change of channel, conversation or session. */
    void resetComposerMode();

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

    /**
     * @brief Confirms with the user, then deletes a message.
     * @param index The message to delete.
     */
    void confirmAndDeleteMessage(const QModelIndex& index);

private:
    /** @brief Qt Designer UI pointer for direct widget access. */
    Ui::MainWindow*         ui_;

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

    /** @brief Where direct messages are routed. */
    DmMessageController*    dmMessageController_;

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

    /** @brief The images attached to the message being written. */
    ComposerAttachments* attachments_ = nullptr;

    /** @brief Set when Return was pressed before the images finished uploading. */
    bool sendWhenReady_ = false;

    /** @brief Opens the file picker and attaches what is chosen. */
    void pickAttachments();

    /**
     * @brief Whether the composer is writing into a channel rather than a DM.
     * @return true in a channel; mentions exist only there.
     */
    bool inChannel() const;

    /**
     * @brief Everyone on the roster, for the @ autocomplete.
     * @return Their names; empty in a DM.
     */
    QStringList mentionCandidates() const;

    /**
     * @brief Turns what was typed into what is sent: mentions encoded, reply header added.
     * @param typed The composer's text.
     * @param replyRef The parent's id, empty if this is not a reply.
     * @param replyPing The parent's author to mention, 0 for none.
     * @param attachments The images it carries.
     * @return The message text, markup included.
     */
    QString composeOutgoing(const QString& typed, const QString& replyRef, quint64 replyPing,
                            const QVector<utils::MessageMarkup::Attachment>& attachments) const;
};

} // namespace synapsys::controller