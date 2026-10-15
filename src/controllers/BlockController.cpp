/**
 * @file BlockController.cpp
 * @brief Implementation of BlockController.h.
 * @author SashexSRB
 */

#include "BlockController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/network/BlockedUsers.h"
#include "src/network/SocketManager.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/prompts/IUserPrompts.h"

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
    connect(messageController_, &MessageController::blockSetAnswered, this, &BlockController::onAnswered);
}

void BlockController::requestChange(quint64 userId, bool block) {
    if (userId == 0) return;
    const QString id = QString::number(userId);

    // Unblocking hides nothing and stops nothing: no question.
    if (!block) {
        socketManager_->sendBlockSet(id, false);
        return;
    }
    if (network::BlockedUsers::instance().contains(id)) return;

    // Their name is anyone's text: shown as it is, never as markup.
    auto* box = new QMessageBox(QMessageBox::Question, tr("messageBox.blockUser.title").arg(nameOf(userId)),
                                tr("messageBox.blockUser.body"));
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

QString BlockController::nameOf(quint64 userId) const {
    const UsersTreeModel* members = uiController_->getUsersTreeModel();
    const QString shown = members ? members->shownNameOf(userId) : QString();
    return shown.isEmpty() ? tr("label.thisPerson") : shown;
}

}
