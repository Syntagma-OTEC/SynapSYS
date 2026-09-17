/**
 * @file ComposerController.h
 * @brief Owns the message composer: its edit state, and dispatching
 *        send/edit/delete to whichever conversation is on screen.
 * @author SashexSRB
 *
 * Stage 4 left this in AppController on the grounds that branching between
 * ChannelController and DmMessageController was composition-root behaviour.
 * On reflection it isn't: the branch always asks the same question (is a DM
 * peer selected?) about the same widget, and the edit state it needs exists
 * for no other reason. That's a controller.
 *
 * Holding both sibling pointers is the same allowance AuthController already
 * has for ServerListController — the no-sibling-pointers rule was scoped to
 * the four DM controllers, not to controllers in general.
 *
 * Translation contexts are deliberately still "AppController": the .ts files
 * key these strings under that context, and renaming it here would silently
 * drop both translations back to the raw keys. Same convention
 * ChannelController follows.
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

    /** @brief Loads @p index's content into the composer as an in-progress edit. */
    void beginMessageEdit(const QModelIndex& index);

    /** @brief Abandons any in-progress edit and clears the composer. No-op if not editing. */
    void cancelMessageEdit();

    /** @brief Confirms with the user, then deletes @p index's message. */
    void confirmAndDeleteMessage(const QModelIndex& index);

private:
    Ui::MainWindow*         ui_;
    UiController*           uiController_;
    network::SocketManager* socketManager_;
    session::ClientSession* session_;
    ui::IUserPrompts*       prompts_;
    ChannelController*      channelController_;
    DmMessageController*    dmMessageController_;

    QString editingMessageId_;
    QString editingChannelId_;
    bool    isEditingMessage_ = false;
};

} // namespace synapsys::controller