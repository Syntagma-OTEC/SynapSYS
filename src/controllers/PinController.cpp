#include "PinController.h"

#include "src/controllers/ChannelController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/controllers/dm/DmConversationController.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/model/Role.h"
#include "src/model/SearchText.h"
#include "src/network/BlockedUsers.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/CardText.h"
#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <limits>

namespace synapsys::controller {

namespace {
    namespace search = synapsys::model::search;

    constexpr int kExcerptLength = 200;

    /** @brief The pins' searches count from here, clear of the search panel's, which share the answer. */
    constexpr int kFirstSearchRequest = 1 << 30;
}

PinController::PinController(ChatPage* page, UiController* uiController, MessageController* messageController,
                             network::SocketManager* socketManager, session::ClientSession* session,
                             ChannelController* channelController, DmMessageController* dmMessages,
                             DmConversationController* dmConversations, ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), page_(page), uiController_(uiController), messageController_(messageController),
      socketManager_(socketManager), session_(session), channelController_(channelController),
      dmMessages_(dmMessages), dmConversations_(dmConversations), prompts_(prompts), panel_(page->pinsPanel())
{
    Q_ASSERT(page_ && uiController_ && messageController_ && socketManager_ && session_
             && channelController_ && dmMessages_ && dmConversations_ && prompts_);

    searchRequest_ = kFirstSearchRequest;

    searchRetry_ = new QTimer(this);
    searchRetry_->setSingleShot(true);
    connect(searchRetry_, &QTimer::timeout, this, [this] { requestSearch(); });
}

void PinController::connectSignals() {
    connect(page_->button(ChatPage::RightPanel::Pins), &QToolButton::clicked, this, [this] {
        // A hub channel's pins are its own (HubUiController, 17h-fix).
        if (page_->isHubShown()) return;
        page_->isShown(ChatPage::RightPanel::Pins) ? closePanel() : openPanel();
    });
    connect(panel_, &PinsPanel::closeRequested, this, &PinController::closePanel);
    connect(panel_, &PinsPanel::jumpRequested, channelController_, &ChannelController::jumpToMessage);
    connect(panel_, &PinsPanel::unpinRequested, this, [this](const QString& id) { setPinned(id, false); });
    connect(panel_, &PinsPanel::moreWanted, this, &PinController::requestNextPage);
    connect(panel_, &PinsPanel::searchChanged, this, [this] {
        if (!session_->currentDmPeerId().isEmpty()) showConversationPins();
        else requestFirstPage();
    });
    connect(uiController_, &UiController::pinMessageRequested, this, &PinController::setPinned);

    // The button is for whatever is open; a change of place closes the list.
    auto placeChanged = [this] {
        page_->button(ChatPage::RightPanel::Pins)->setEnabled(!openChannel().isEmpty() || !session_->currentDmPeerId().isEmpty());
        closePanel();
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
        // Empty while a conversation is open: its rows are not the server's to mark.
        if (channelId.isEmpty() || channelId != openChannel()) return;

        uiController_->getMessageModel()->setPinned(messageId, pinned ? at.toLocalTime() : QDateTime(), by);

        // An open list follows, from its first page.
        if (page_->isShown(ChatPage::RightPanel::Pins)) requestFirstPage();
    });

    // Asked too often for the moment: the open list asks for the page it waits for, once it may.
    connect(messageController_, &MessageController::requestRefusedForNow, this,
            [this](quint32 responseMagic, const QString& channelId, int retryAfterSeconds) {
        if (responseMagic != MAGIC_PIN_LIST_RESPONSE) return;

        QTimer::singleShot(std::clamp(retryAfterSeconds, 1, 60) * 1000, this, [this, channelId] {
            if (!page_->isShown(ChatPage::RightPanel::Pins) || channelId != listing_ || listing_ != openChannel()) return;
            if (pageAsked_) {
                pageAsked_ = false;
                requestNextPage();
            } else {
                requestFirstPage();
            }
        });
    });

    connect(messageController_, &MessageController::pinsReceived, this,
            [this](const QString& channelId, const QList<Message>& messages, bool more, int total, bool first) {
        if (!page_->isShown(ChatPage::RightPanel::Pins) || channelId.isEmpty() || channelId != listing_ || channelId != openChannel()) return;

        // While words are typed, the list is what the search found.
        if (!panel_->searchText().isEmpty()) return;
        if (!first && !pageAsked_) return;

        pageAsked_ = false;
        if (!messages.isEmpty()) {
            nextAt_ = messages.last().pinnedAt();
            nextId_ = messages.last().id();
        }

        // A cursor that cannot be sent back ends the paging rather than asking for the same page again.
        const bool canContinue = more && nextAt_.isValid() && !nextId_.isEmpty();
        if (first) panel_->setPins(entriesFor(messages), total, canContinue,
                                   session_->canIn(session_->currentChannelId(), model::PinMessages));
        else       panel_->appendPins(entriesFor(messages), canContinue);
    });
    connect(messageController_, &MessageController::searchAnswered, this, &PinController::onSearchAnswer);

    connect(dmMessages_, &DmMessageController::pinsChanged, this, [this](const QString& peer) {
        if (page_->isShown(ChatPage::RightPanel::Pins) && peer == session_->currentDmPeerId()) showConversationPins();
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
        dmMessages_->sendDmPin(peer, messageId, pin);
        return;
    }

    if (openChannel().isEmpty() || !socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(MAGIC_PIN_SET,
        QJsonDocument(QJsonObject{ {"messageId", messageId}, {"pinned", pin} }).toJson(QJsonDocument::Compact));
}

void PinController::openPanel() {
    const bool opening = !page_->isShown(ChatPage::RightPanel::Pins);
    // Opened afresh, the list is all the pins again.
    if (opening) panel_->clearSearch();

    if (!session_->currentDmPeerId().isEmpty()) {
        listing_.clear();
        showConversationPins();
    } else if (!openChannel().isEmpty() && socketManager_->isConnected()) {
        if (opening) panel_->setLoading();
        requestFirstPage();
    } else {
        return;
    }

    if (opening) page_->show(ChatPage::RightPanel::Pins, true);
}

void PinController::closePanel() {
    page_->show(ChatPage::RightPanel::Pins, false);
}

void PinController::requestFirstPage() {
    listing_ = openChannel();
    pageAsked_ = false;
    nextAt_ = QDateTime();
    nextId_.clear();
    searchRetry_->stop();

    if (listing_.isEmpty() || !socketManager_->isConnected()) return;

    if (!panel_->searchText().isEmpty()) {
        panel_->setLoading();
        requestSearch();
        return;
    }

    // Answers to a search asked before are no longer wanted.
    ++searchRequest_;
    socketManager_->sendSecureRequest(MAGIC_PIN_LIST,
        QJsonDocument(QJsonObject{ {"channelId", listing_} }).toJson(QJsonDocument::Compact));
}

void PinController::requestNextPage() {
    if (listing_.isEmpty() || listing_ != openChannel() || !socketManager_->isConnected()) return;
    if (!panel_->searchText().isEmpty()) {
        if (!panel_->pins().isEmpty()) requestSearch(panel_->pins().last().messageId);
        return;
    }

    if (pageAsked_ || !nextAt_.isValid() || nextId_.isEmpty()) return;
    pageAsked_ = true;
    socketManager_->sendSecureRequest(MAGIC_PIN_LIST, QJsonDocument(QJsonObject{
        {"channelId", listing_},
        {"beforeAt", nextAt_.toUTC().toString(Qt::ISODateWithMs)},
        {"beforeId", nextId_},
    }).toJson(QJsonDocument::Compact));
}

void PinController::requestSearch(const QString& olderThan) {
    if (listing_.isEmpty() || !socketManager_->isConnected()) return;

    const QString text = panel_->searchText().left(search::kMaxQueryChars);
    if (text.isEmpty()) return;

    // Wrapping around, never into the search panel's numbers.
    searchRequest_ = searchRequest_ == std::numeric_limits<int>::max() ? kFirstSearchRequest : searchRequest_ + 1;
    QJsonObject req{
        {"requestId", searchRequest_},
        {"text", text},
        {"channelIds", QJsonArray{ listing_ }},
        {"pinned", true},
    };

    if (!olderThan.isEmpty()) req["olderThan"] = olderThan;
    searchAppends_ = !olderThan.isEmpty();
    socketManager_->sendSecureRequest(MAGIC_SEARCH, QJsonDocument(req).toJson(QJsonDocument::Compact));
}

void PinController::onSearchAnswer(const QJsonObject& answer) {
    // Only answers to this panel's latest search.
    if (answer.value("requestId").toInt() != searchRequest_ || searchRequest_ < kFirstSearchRequest) return;
    if (!page_->isShown(ChatPage::RightPanel::Pins) || listing_ != openChannel() || panel_->searchText().isEmpty()) return;

    const QString error = answer.value("error").toString();
    if (error == QLatin1String("INDEXING")) {
        searchRetry_->start(1000);
        return;
    }
    if (error == QLatin1String("RATE_LIMITED")) {
        searchRetry_->start(std::clamp(answer.value("retryAfterSeconds").toInt(5), 1, 60) * 1000);
        return;
    }
    if (!error.isEmpty()) {
        panel_->setPins({}, 0, false, false);
        return;
    }

    QList<Message> found;
    for (const QJsonValue& v : answer.value("messages").toArray()) {
        const Message m = messageController_->decryptForDisplay(Message::fromJsonObject(v.toObject()));
        // Only what is pinned here, whatever came back.
        if (m.channelId() == listing_ && m.pinned() && !m.deleted()) found.append(m);
    }

    const bool more = answer.value("more").toBool() && !found.isEmpty();
    // A first page replaces the list; a later one, asked from its end, follows it.
    if (searchAppends_) panel_->appendPins(entriesFor(found), more);
    else panel_->setPins(entriesFor(found), static_cast<int>(answer.value("total").toDouble(found.size())), more,
                         session_->canIn(session_->currentChannelId(), model::PinMessages));
}

QVector<PinsPanel::Entry> PinController::entriesFor(const QList<Message>& messages) const {
    UiMessageModel* model = uiController_->getMessageModel();
    QVector<PinsPanel::Entry> pins;
    pins.reserve(messages.size());
    for (const Message& m : messages) {
        // What someone blocked pinned or wrote is not shown here either.
        if (synapsys::network::BlockedUsers::instance().isBlocked(m.userId())) continue;

        const QString text = MessageDocument::plainExcerpt(synapsys::utils::cards::summary(m),
            [model](quint64 id) { return model->nameForUserId(id); }, kExcerptLength,
            [model](quint64 id) { return model->nameForChannelId(id); },
            [model](quint64 id) { return model->nameForRoleId(id); });
        const QString author = m.username().isEmpty() ? model->nameForUserId(m.userId()) : m.username();
        pins.append({ m.id(), author, m.timestamp(), text });
    }
    return pins;
}

void PinController::showConversationPins() {
    QList<Message> pinned;
    for (const Message& m : dmConversations_->timelineFor(session_->currentDmPeerId()))
        if (m.pinned() && !m.deleted() && !UiMessageModel::isDivider(m)) pinned.append(m);
    std::stable_sort(pinned.begin(), pinned.end(), [](const Message& a, const Message& b) { return a.pinnedAt() > b.pinnedAt(); });

    // All of them are here: the words are looked for here too.
    QVector<PinsPanel::Entry> pins = entriesFor(pinned);
    const QString words = panel_->searchText();
    if (!words.isEmpty()) {
        const QVector<search::Term> terms = search::terms(words);
        pins.erase(std::remove_if(pins.begin(), pins.end(), [&terms](const PinsPanel::Entry& e) {
            const QSet<QString> w = search::words(e.excerpt + QLatin1Char(' ') + e.author);
            return !std::all_of(terms.cbegin(), terms.cend(), [&w](const search::Term& t) {
                return t.exact ? w.contains(t.word)
                               : std::any_of(w.cbegin(), w.cend(), [&t](const QString& word) { return word.startsWith(t.word); });
            });
        }), pins.end());
    }

    panel_->setPins(pins, pins.size(), false, true);
}

}
