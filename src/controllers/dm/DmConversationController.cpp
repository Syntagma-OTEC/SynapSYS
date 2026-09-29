#include "DmConversationController.h"

#include <QGuiApplication>
#include <QTimer>
#include "src/network/DmUnreadStore.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QStandardItem>

#include "src/session/ClientSession.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/network/DmSessionStore.h"
#include "src/network/DmHistoryStore.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/model/Message.h"
#include "src/utils/AttachmentImages.h"
#include "src/utils/MessageMarkup.h"
#include "ui_mainwindow.h"

using synapsys::model::Message;
using synapsys::network::DmSessionStore;
using synapsys::network::DmHistoryStore;
using synapsys::network::DmUnreadStore;

namespace synapsys::controller {

DmConversationController::DmConversationController(
    session::ClientSession* session,
    MessageController*      messageController,
    UiController*           uiController,
    Ui::MainWindow*         ui,
    QObject*                parent
)
    : QObject(parent),
      session_(session),
      messageController_(messageController),
      uiController_(uiController),
      ui_(ui),
      model_(new DmConversationsModel(this))
{
    Q_ASSERT(session_);
    Q_ASSERT(messageController_);
    Q_ASSERT(uiController_);
    Q_ASSERT(ui_);

    ui_->dmConversationsView->setConversationsModel(model_);

    // Only there when there is a conversation to show; otherwise the
    // channels have the whole column.
    auto showWhenNotEmpty = [this] { ui_->dmConversationsView->setVisible(model_->rowCount() > 0); };
    connect(model_, &QAbstractItemModel::rowsInserted, this, showWhenNotEmpty);
    connect(model_, &QAbstractItemModel::rowsRemoved, this, showWhenNotEmpty);
    connect(model_, &QAbstractItemModel::modelReset, this, showWhenNotEmpty);
    showWhenNotEmpty();

    unreadSaveTimer_ = new QTimer(this);
    unreadSaveTimer_->setSingleShot(true);
    connect(unreadSaveTimer_, &QTimer::timeout, this, [this] {
        if (unreadLoaded_) DmUnreadStore::save(session_->dmAccountId(), session_->dmMasterKey(), unread_);
    });
}

void DmConversationController::ensureUnreadLoaded() {
    if (unreadLoaded_ || session_->dmAccountId().isEmpty() || session_->dmMasterKey().isEmpty()) return;
    unread_ = DmUnreadStore::load(session_->dmAccountId(), session_->dmMasterKey());
    unreadLoaded_ = true;
}

void DmConversationController::syncUnread(const QString& peerUserId) {
    ensureUnreadLoaded();
    if (!unreadLoaded_) return;
    const int count = model_->unreadCount(peerUserId);
    if (unread_.value(peerUserId) == count) return;
    if (count > 0) unread_.insert(peerUserId, count);
    else           unread_.remove(peerUserId);
    unreadSaveTimer_->start(1000);
}

bool DmConversationController::ensureRow(const QString& peerUserId) {
    if (model_->hasConversation(peerUserId)) return true;
    if (!DmSessionStore::exists(session_->dmAccountId(), peerUserId)) return false;

    bool ephemeral = false;
    try {
        ephemeral = DmSessionStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey()).ephemeral;
    } catch (const std::exception&) {
        return false;
    }
    onConversationUpsertRequested(peerUserId, usernameForUserId(peerUserId),
                                  DmConversationsModel::SessionState::Active, ephemeral);
    return true;
}

void DmConversationController::resetUnreadState() {
    if (unreadLoaded_ && unreadSaveTimer_->isActive()) {
        unreadSaveTimer_->stop();
        DmUnreadStore::save(session_->dmAccountId(), session_->dmMasterKey(), unread_);
    }
    unread_.clear();
    unreadLoaded_ = false;
}

void DmConversationController::connectSignals() {
    connect(ui_->dmConversationsView, &DmConversationsView::deleteHistoryRequested,
        this, &DmConversationController::onDeleteHistoryRequested);
    connect(uiController_->getUsersTreeModel(), &UsersTreeModel::treeRebuilt,
        this, &DmConversationController::onUsersRosterChanged);

    // A conversation left open behind another window piles up a count; coming
    // back to it is reading it.
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive && !session_->currentDmPeerId().isEmpty()) {
            model_->clearUnread(session_->currentDmPeerId());
            syncUnread(session_->currentDmPeerId());
        }
    });
}

QString DmConversationController::usernameForUserId(const QString& userId) const {
    auto* model = uiController_->getUsersTreeModel();
    for (int cat = 0; cat < model->rowCount(); ++cat) {
        QStandardItem* category = model->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* userItem = category->child(row);
            if (userItem->data(UsersTreeModel::UserIdRole).toString() == userId)
                return userItem->data(UsersTreeModel::UsernameRole).toString();
        }
    }
    return userId;
}

DmConversationController::PeerPresence DmConversationController::presenceForUserId(const QString& userId) const {
    PeerPresence result;
    auto* model = uiController_->getUsersTreeModel();
    for (int cat = 0; cat < model->rowCount(); ++cat) {
        QStandardItem* category = model->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* userItem = category->child(row);
            if (userItem->data(UsersTreeModel::UserIdRole).toString() != userId) continue;

            result.found = true;
            auto status = static_cast<UsersTreeModel::UserStatus>(userItem->data(UsersTreeModel::StatusRole).toInt());
            result.online = (status == UsersTreeModel::UserStatus::Online);
            result.mailboxEnabled = userItem->data(UsersTreeModel::MailboxEnabledRole).toBool();
            return result;
        }
    }
    return result;
}

void DmConversationController::insertDivider(const QString& text) {
    Message divider(QString(), text, QDateTime::currentDateTime());
    divider.setId(QString("divider-%1").arg(QDateTime::currentMSecsSinceEpoch()));
    uiController_->getMessageModel()->addMessage(divider);
}

void DmConversationController::switchToDmConversation(const QString& peerUserId) {
    if (peerUserId.isEmpty() || peerUserId == session_->currentDmPeerId()) return;

    dynamic_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate())->setDmContext(true);

    ui_->channelTree->clearSelection();

    session_->setCurrentChannelId(0);
    session_->setCurrentDmPeerId(peerUserId);
    messageController_->setCurrentChannelId(QString());

    // Opened from the users list, a stored conversation may have no row yet.
    ensureRow(peerUserId);
    for (int i = 0; i < model_->rowCount(); ++i) {
        if (model_->item(i)->data(DmConversationsModel::PeerUserIdRole).toString() != peerUserId) continue;
        ui_->dmConversationsView->setCurrentIndex(model_->index(i, 0));
        break;
    }

    model_->clearUnread(peerUserId);
    syncUnread(peerUserId);
    uiController_->getMessageModel()->clear();
    uiController_->getMessageModel()->setRepliesResolveLocally(true);

    refreshDmComposerState();

    // Persisted history survives independently of session state/mode -
    // always try to load it, for both requester and recipient.
    try {
        auto history = DmHistoryStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey());
        QString ownUserId = QString::number(session_->user().userId());
        QList<Message> messages;
        for (const auto& m : history) {
            bool outgoing = (m.fromUserId == ownUserId);
            QString displayName = outgoing ? session_->user().username() : usernameForUserId(peerUserId);
            Message msg(displayName, m.plaintext, QDateTime::fromMSecsSinceEpoch(m.timestampMs));
            msg.setId(QString::number(m.timestampMs));
            msg.setUserId(outgoing ? session_->user().userId() : peerUserId.toULongLong());
            if (m.edited) msg.setEdited(true);
            messages.push_back(msg);
        }
        uiController_->getMessageModel()->setMessages(messages);
    } catch (const std::exception& e) {
        qWarning() << "Failed to load DM history with" << peerUserId << ":" << e.what();
    }

    // Prefer the live session's mode, falling back to a pending outgoing
    // request's intended mode before it has been accepted.
    bool sessionExists = DmSessionStore::exists(session_->dmAccountId(), peerUserId);
    bool ephemeral = false;
    if (sessionExists) {
        try {
            ephemeral = DmSessionStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey()).ephemeral;
        } catch (const std::exception&) {}
    } else if (session_->hasPendingOutgoingDmMode(peerUserId)) {
        ephemeral = session_->pendingOutgoingDmMode(peerUserId);
    }

    if (ephemeral) {
        if (!session_->ephemeralDividerShown(peerUserId)) {
            insertDivider(QCoreApplication::translate("DmConversationController", "label.ephemeralSessionDivider"));
            session_->markEphemeralDividerShown(peerUserId);
        }
        for (const auto& m : session_->ephemeralMessages(peerUserId))
            uiController_->getMessageModel()->addMessage(m);
    }
}

void DmConversationController::refreshDmComposerState() {
    if (session_->currentDmPeerId().isEmpty()) return;

    bool sessionExists = DmSessionStore::exists(session_->dmAccountId(), session_->currentDmPeerId());
    if (!sessionExists) {
        ui_->inputMessage->setEnabled(false);
        ui_->inputMessage->setPlaceholderText(
            QCoreApplication::translate("AppController", "placeholder.messageInput.pendingRequest")
        );
        return;
    }

    PeerPresence presence = presenceForUserId(session_->currentDmPeerId());
    if (presence.found && !presence.online && !presence.mailboxEnabled) {
        ui_->inputMessage->setEnabled(false);
        ui_->inputMessage->setPlaceholderText(
            QCoreApplication::translate("DmConversationController", "placeholder.messageInput.peerOffline"));
        return;
    }

    ui_->inputMessage->setEnabled(true);
    ui_->inputMessage->setPlaceholderText(
        QCoreApplication::translate("AppController", "placeholder.messageInput.text")
    );
}

void DmConversationController::onConversationUpsertRequested(const QString& peerUserId, const QString& displayName,
                                                               DmConversationsModel::SessionState state, bool ephemeral) {
    const bool isNew = !model_->hasConversation(peerUserId);
    model_->upsertConversation(peerUserId, displayName, state, ephemeral);

    ensureUnreadLoaded();
    if (isNew && unread_.value(peerUserId) > 0)
        model_->setUnreadCount(peerUserId, unread_.value(peerUserId));
}

void DmConversationController::onConversationSessionStateChanged(const QString& peerUserId, DmConversationsModel::SessionState state) {
    model_->setSessionState(peerUserId, state);
}

void DmConversationController::onConversationVerifiedChanged(const QString& peerUserId, bool verified) {
    model_->setVerified(peerUserId, verified);
}
    
void DmConversationController::onConversationRemoved(const QString& peerUserId) {
    model_->removeConversation(peerUserId);
    if (unread_.remove(peerUserId) > 0) unreadSaveTimer_->start(1000);
    session_->clearEphemeralMessages(peerUserId);
    session_->clearEphemeralDividerShown(peerUserId);
    session_->clearPendingOutgoingDmMode(peerUserId);

    if (peerUserId == session_->currentDmPeerId()) {
        session_->setCurrentDmPeerId(QString());
        emit needsChannelFallback();
    }
}

void DmConversationController::onConversationDismissed(const QString& peerUserId) {
    model_->removeConversation(peerUserId);
    if (unread_.remove(peerUserId) > 0) unreadSaveTimer_->start(1000);
    session_->clearEphemeralMessages(peerUserId);
    session_->clearEphemeralDividerShown(peerUserId);
    session_->clearPendingOutgoingDmMode(peerUserId);

    if (peerUserId == session_->currentDmPeerId()) {
        session_->setCurrentDmPeerId(QString());
        uiController_->getMessageModel()->clear();
        ui_->inputMessage->setEnabled(false);
    }
}

void DmConversationController::onDmSessionEstablished(const QString& peerUserId, bool ephemeral) {
    if (peerUserId != session_->currentDmPeerId()) return;

    if (ephemeral && !session_->ephemeralDividerShown(peerUserId)) {
        insertDivider(QCoreApplication::translate("DmConversationController", "label.ephemeralSessionDivider"));
        session_->markEphemeralDividerShown(peerUserId);
    }

    // Both the requester's and the responder's acceptance paths land here.
    ui_->inputMessage->setEnabled(true);
    ui_->inputMessage->setPlaceholderText(
        QCoreApplication::translate("AppController", "placeholder.messageInput.text"));
}

void DmConversationController::onLastMessagePreviewChanged(const QString& peerUserId, const QString& preview, bool markUnread) {
    // A message in a stored conversation with no row, from the mailbox at
    // login for one, has to show up somewhere.
    ensureRow(peerUserId);
    model_->setLastMessagePreview(peerUserId, preview, markUnread);
    syncUnread(peerUserId);
}

void DmConversationController::onComposerRefreshNeeded(const QString& peerUserId) {
    if (peerUserId != session_->currentDmPeerId()) return;
    refreshDmComposerState();
}

void DmConversationController::onDeleteHistoryRequested(const QString& peerUserId) {
    if (peerUserId.isEmpty()) return;

    // Its images first: they are only reachable through the history's text.
    try {
        QVector<utils::MessageMarkup::Attachment> images;
        for (const auto& record : DmHistoryStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey()))
            images += utils::MessageMarkup::attachments(record.plaintext);
        utils::AttachmentImages::instance().forget(images);
    } catch (const std::exception& e) {
        qWarning() << "Could not read the history of" << peerUserId << "to remove its images:" << e.what();
    }

    DmHistoryStore::remove(session_->dmAccountId(), peerUserId);
    session_->clearEphemeralMessages(peerUserId);

    if (peerUserId == session_->currentDmPeerId()) {
        uiController_->getMessageModel()->clear();
    }
}

void DmConversationController::onUsersRosterChanged() {
    // Rows restored before the roster arrived were named by id.
    for (const QString& peer : model_->peers())
        model_->setPeerName(peer, usernameForUserId(peer));
    refreshDmComposerState();
}

} // namespace synapsys::controller