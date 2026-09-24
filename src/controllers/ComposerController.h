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

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

namespace synapsys::controller {

class UiController;
class ChannelController;
class DmMessageController;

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
        QObject*                parent = nullptr
    );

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
};

} // namespace synapsys::controller