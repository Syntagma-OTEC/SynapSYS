#include "PinController.h"

#include "src/controllers/ChannelController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/controllers/dm/DmConversationController.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/model/Role.h"
#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/elements/Pins/PinsPanel.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QToolButton>

#include <algorithm>

namespace synapsys::controller {

namespace {
    /** @brief As the server names the setting; its default until the server says. */
    const QString kMaxPins = QStringLiteral("maxPinsPerChannel");
    constexpr int kDefaultMaxPins = 50;
    constexpr int kExcerptLength = 200;
}

PinController::PinController(ChatPage* page, UiController* uiController, MessageController* messageController,
                             network::SocketManager* socketManager, session::ClientSession* session,
                             ChannelController* channelController, DmMessageController* dmMessages,
                             DmConversationController* dmConversations, ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), page_(page), uiController_(uiController), messageController_(messageController),
      socketManager_(socketManager), session_(session), channelController_(channelController),
      dmMessages_(dmMessages), dmConversations_(dmConversations), prompts_(prompts)
{
    Q_ASSERT(page_ && uiController_ && messageController_ && socketManager_ && session_
             && channelController_ && dmMessages_ && dmConversations_ && prompts_);
}

void PinController::connectSignals() {
    connect(page_->pinsButton(), &QToolButton::clicked, this, &PinController::openPanel);
    connect(uiController_, &UiController::pinMessageRequested, this, &PinController::setPinned);

    // The button is for whatever is open; a change of place closes the list.
    auto placeChanged = [this] {
        page_->pinsButton()->setEnabled(!openChannel().isEmpty() || !session_->currentDmPeerId().isEmpty());
        if (panel_) panel_->hide();
    };
    connect(session_, &session::ClientSession::currentChannelChanged, this, placeChanged);
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, placeChanged);
    connect(session_, &session::ClientSession::cleared, this, placeChanged);

    connect(messageController_, &MessageController::limitsReceived, this, [this](const QJsonObject& limits) {
        QHash<QString, int> values;
        for (auto it = limits.constBegin(); it != limits.constEnd(); ++it) values.insert(it.key(), it.value().toInt());
        session_->setLimits(values);
    });

    connect(messageController_, &MessageController::pinAnswered, this, [this](const QString&, bool ok, const QString& error) {
        if (ok) return;
        prompts_->warn(QCoreApplication::translate("PinController", "messageBox.pinFailed.title"), error);
    });

    connect(messageController_, &MessageController::pinChanged, this,
            [this](const QString& channelId, const QString& messageId, bool pinned, quint64 by, const QDateTime& at) {
        if (channelId != openChannel()) return;
        uiController_->getMessageModel()->setPinned(messageId, pinned ? at.toLocalTime() : QDateTime(), by);
        // An open list follows.
        if (panel_ && panel_->isVisible()) openPanel();
    });

    connect(messageController_, &MessageController::pinsReceived, this,
            [this](const QString& channelId, const QList<Message>& messages) {
        if (!panel_ || !panel_->isVisible() || channelId != openChannel()) return;
        UiMessageModel* model = uiController_->getMessageModel();
        QVector<PinsPanel::Entry> pins;
        for (const Message& m : messages) {
            const QString text = MessageDocument::plainExcerpt(m.content(),
                [model](quint64 id) { return model->nameForUserId(id); }, kExcerptLength,
                [model](quint64 id) { return model->nameForChannelId(id); },
                [model](quint64 id) { return model->nameForRoleId(id); });
            pins.append({ m.id(), model->nameForUserId(m.userId()), m.timestamp(), text });
        }
        panel_->setPins(pins, session_->limit(kMaxPins, kDefaultMaxPins),
                        session_->canIn(session_->currentChannelId(), model::PinMessages));
    });

    connect(dmMessages_, &DmMessageController::pinsChanged, this, [this](const QString& peer) {
        if (panel_ && panel_->isVisible() && peer == session_->currentDmPeerId()) showConversationPins();
    });

    // A notice of a pin leads to what was pinned.
    auto* delegate = static_cast<UiMessageDelegate*>(uiController_->chatPage()->form()->listMessages->itemDelegate());
    connect(delegate, &UiMessageDelegate::noticeClicked, channelController_, &ChannelController::jumpToMessage);
}

QString PinController::openChannel() const {
    if (!session_->currentDmPeerId().isEmpty() || session_->currentChannelId() == 0) return {};
    // Pins are messages; a channel of a kind without them has none.
    if (!model::holdsMessages(session_->channelType(session_->currentChannelId()))) return {};
    return QString::number(session_->currentChannelId());
}

void PinController::setPinned(const QString& messageId, bool pin) {
    const QString peer = session_->currentDmPeerId();
    if (!peer.isEmpty()) {
        // As many as a channel holds; the other side is held to it by its own client.
        if (pin) {
            int pinned = 0;
            for (const Message& m : dmConversations_->timelineFor(peer)) pinned += m.pinned() ? 1 : 0;
            const int max = session_->limit(kMaxPins, kDefaultMaxPins);
            if (pinned >= max) {
                prompts_->warn(QCoreApplication::translate("PinController", "messageBox.pinFailed.title"),
                               QCoreApplication::translate("MessageController", "messageBox.pinLimit.error").arg(max));
                return;
            }
        }
        dmMessages_->sendDmPin(peer, messageId, pin);
        return;
    }
    if (openChannel().isEmpty() || !socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(MAGIC_PIN_SET,
        QJsonDocument(QJsonObject{ {"messageId", messageId}, {"pinned", pin} }).toJson(QJsonDocument::Compact));
}

void PinController::openPanel() {
    if (!panel_) {
        panel_ = new PinsPanel(page_->window());
        connect(panel_, &PinsPanel::jumpRequested, channelController_, &ChannelController::jumpToMessage);
        connect(panel_, &PinsPanel::unpinRequested, this, [this](const QString& id) { setPinned(id, false); });
    }
    if (!session_->currentDmPeerId().isEmpty()) {
        showConversationPins();
    } else if (!openChannel().isEmpty() && socketManager_->isConnected()) {
        if (!panel_->isVisible()) panel_->setLoading();
        socketManager_->sendSecureRequest(MAGIC_PIN_LIST,
            QJsonDocument(QJsonObject{ {"channelId", openChannel()} }).toJson(QJsonDocument::Compact));
    } else {
        return;
    }
    if (!panel_->isVisible()) {
        // Under the whole card, flush with its right edge, as it was under the old wide button.
        QWidget* card = page_->controls();
        panel_->popUp(QRect(card->mapToGlobal(QPoint(0, 0)), card->size()));
    }
}

void PinController::showConversationPins() {
    UiMessageModel* model = uiController_->getMessageModel();
    QList<Message> pinned;
    for (const Message& m : dmConversations_->timelineFor(session_->currentDmPeerId()))
        if (m.pinned() && !m.deleted() && !UiMessageModel::isDivider(m)) pinned.append(m);
    std::stable_sort(pinned.begin(), pinned.end(), [](const Message& a, const Message& b) { return a.pinnedAt() > b.pinnedAt(); });

    QVector<PinsPanel::Entry> pins;
    for (const Message& m : pinned) {
        const QString text = MessageDocument::plainExcerpt(m.content(),
            [model](quint64 id) { return model->nameForUserId(id); }, kExcerptLength,
            [model](quint64 id) { return model->nameForChannelId(id); },
            [model](quint64 id) { return model->nameForRoleId(id); });
        pins.append({ m.id(), m.username(), m.timestamp(), text });
    }
    panel_->setPins(pins, session_->limit(kMaxPins, kDefaultMaxPins), true);
}

}
