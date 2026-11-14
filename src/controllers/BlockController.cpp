/**
 * @file BlockController.cpp
 * @brief Implementation of BlockController.h.
 * @author SashexSRB
 */

#include "BlockController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/network/BlockedUsers.h"
#include "src/network/PeerRef.h"
#include "src/network/PlexusPeersStore.h"
#include "src/network/SocketManager.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/prompts/IUserPrompts.h"

#include <QDateTime>
#include <QMessageBox>
#include <QPushButton>

namespace synapsys::controller {

BlockController::BlockController(UiController* uiController, MessageController* messageController,
                                 network::SocketManager* socketManager, ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent),
      uiController_(uiController),
      messageController_(messageController),
      socketManager_(socketManager),
      prompts_(prompts)
{
    connect(uiController_, &UiController::blockChangeRequested, this, &BlockController::requestChange);
    connect(uiController_, &UiController::blockKeyChangeRequested, this, &BlockController::requestChangeKey);
    connect(messageController_, &MessageController::blockSetAnswered, this, &BlockController::onAnswered);
}

void BlockController::requestChange(quint64 userId, bool block) {
    if (userId == 0) return;

    // A linked server's person as a model numbers them: by their store key, never as a userId here (17g-3).
    if (network::peer::isRemoteNumber(userId)) {
        const QString key = remoteKeyOf_ ? remoteKeyOf_(userId) : QString();
        if (network::peer::isRemote(key)) requestChangeKey(key, block);
        return;
    }
    requestChangeKey(QString::number(userId), block);
}

void BlockController::requestChangeKey(const QString& peerKey, bool block) {
    if (!network::peer::isKey(peerKey)) return;
    const QString id = peerKey;

    // An address nobody was found at (17g-2b): nothing about it ever leaves, so the block is this device's alone.
    if (network::peer::isUnanswered(id)) {
        network::BlockedUsers::instance().apply(id, block, QDateTime::currentMSecsSinceEpoch());
        return;
    }

    // Unblocking hides nothing and stops nothing: no question.
    if (!block) {
        socketManager_->sendBlockSet(id, false);
        return;
    }
    if (network::BlockedUsers::instance().contains(id)) return;

    // Their name is anyone's text: shown as it is, never as markup.
    // A linked server's person: silent, as the board says (their server is not told; later messages are dropped here).
    QString body = tr("messageBox.blockUser.body");
    if (network::peer::isRemote(id)) {
        const auto server = network::PlexusPeersStore::instance().byTag(network::peer::tagOf(id));
        const QString home = homeName_ ? homeName_() : QString();
        // One call: names holding "%2" stay names.
        body = tr("messageBox.blockRemote.body").arg(server ? server->alias : tr("label.theirServer"), nameOf(id),
                                                     home.isEmpty() ? tr("label.thisServer") : home);
    }
    auto* box = new QMessageBox(QMessageBox::Question, tr("messageBox.blockUser.title").arg(nameOf(id)), body);
    box->setTextFormat(Qt::PlainText);
    // Block stands out as the answer the question is about; Esc, and Cancel, leave everything as it was.
    QPushButton* confirm = box->addButton(tr("button.block"), QMessageBox::AcceptRole);
    QPushButton* cancel = box->addButton(tr("button.cancel"), QMessageBox::RejectRole);
    cancel->setProperty("class", "secondary");
    box->setDefaultButton(confirm);
    box->setEscapeButton(cancel);

    connect(box, &QMessageBox::buttonClicked, this, [this, confirm, id](QAbstractButton* answer) {
        if (answer == confirm) socketManager_->sendBlockSet(id, true);
    });
    synapsys::ui::Overlay::open(box, uiController_->chatPage());
}

void BlockController::onAnswered(const QString& userId, const QString& error) {
    Q_UNUSED(userId);
    if (error.isEmpty()) return;

    prompts_->warn(tr("messageBox.blockFailed.title"), messageController_->getErrorMessage(error));
}

QString BlockController::nameOf(const QString& peerKey) const {
    // A linked server's person: name@alias as their server told it (cleaned when it was taken).
    if (network::peer::isRemote(peerKey)) {
        const QString shown = network::PlexusPeersStore::instance().shownName(peerKey);
        return shown.isEmpty() ? tr("label.thisPerson") : shown;
    }
    const UsersTreeModel* members = uiController_->getUsersTreeModel();
    const QString shown = members ? members->shownNameOf(peerKey.toULongLong()) : QString();
    return shown.isEmpty() ? tr("label.thisPerson") : shown;
}

}
