#include "PinController.h"

#include "src/controllers/ChannelController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/controllers/sources/ChannelSource.h"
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
}

PinController::PinController(const ControllerContext& context, DmMessageController* dmMessages, DmConversationController* dmConversations, QObject* parent)
    : QObject(parent), context_(context), dmMessages_(dmMessages), dmConversations_(dmConversations), panel_(context_.page->pinsPanel()) {
    Q_ASSERT(context_.page && context_.ui && context_.messages && context_.socket && context_.session
             && context_.channels && dmMessages_ && dmConversations_ && context_.prompts);
}

void PinController::connectSignals() {
    connect(context_.page->button(ChatPage::RightPanel::Pins), &QToolButton::clicked, this, [this] {
        context_.page->isShown(ChatPage::RightPanel::Pins) ? closePanel() : openPanel();
    });
    connect(panel_, &PinsPanel::closeRequested, this, &PinController::closePanel);
    connect(panel_, &PinsPanel::jumpRequested, this, [this](const QString& id) {
        if (listened_) listened_->jump(id);
        else context_.channels->jumpToMessage(id);
    });
    connect(panel_, &PinsPanel::unpinRequested, this, [this](const QString& id) { setPinned(id, false); });
    connect(panel_, &PinsPanel::moreWanted, this, [this] { if (listened_) listened_->loadMore(); });
    connect(panel_, &PinsPanel::searchChanged, this, [this] {
        if (!context_.session->currentDmPeerId().isEmpty()) showConversationPins();
        else if (listened_) listened_->open(panel_->searchText());
    });
    connect(context_.ui, &UiController::pinMessageRequested, this, &PinController::setPinned);

    // The button is for whatever is open; a change of place closes the list.
    auto placeChanged = [this] {
        context_.page->button(ChatPage::RightPanel::Pins)->setEnabled(pins() || !context_.session->currentDmPeerId().isEmpty());
        closePanel();
    };
    connect(context_.session, &session::ClientSession::currentChannelChanged, this, placeChanged);
    connect(context_.session, &session::ClientSession::currentDmPeerChanged, this, placeChanged);
    connect(context_.session, &session::ClientSession::placeChanged, this, placeChanged);
    connect(context_.session, &session::ClientSession::cleared, this, placeChanged);

    connect(context_.messages, &MessageController::limitsReceived, this, [this](const QJsonObject& limits) {
        QHash<QString, int> values;
        for (auto it = limits.constBegin(); it != limits.constEnd(); ++it) values.insert(it.key(), it.value().toInt());
        context_.session->setLimits(values);
    });

    connect(context_.messages, &MessageController::pinAnswered, this, [this](const QString&, bool ok, const QString& error) {
        if (ok) return;
        context_.prompts->warn(QCoreApplication::translate("PinController", "messageBox.pinFailed.title"), error);
    });

    connect(context_.messages, &MessageController::pinChanged, this,
            [this](const QString& channelId, const QString& messageId, bool pinned, quint64 by, const QDateTime& at) {
        // Empty while a conversation is open: its rows are not the server's to mark.
        if (channelId.isEmpty() || channelId != QString::number(context_.session->currentChannelId())) return;

        context_.ui->getMessageModel()->setPinned(messageId, pinned ? at.toLocalTime() : QDateTime(), by);

        // An open list follows, from its first page.
        if (context_.page->isShown(ChatPage::RightPanel::Pins) && listened_) listened_->open(panel_->searchText());
    });

    connect(dmMessages_, &DmMessageController::pinsChanged, this, [this](const QString& peer) {
        if (context_.page->isShown(ChatPage::RightPanel::Pins) && peer == context_.session->currentDmPeerId()) showConversationPins();
    });

    // A notice of a pin leads to what was pinned.
    auto* delegate = context_.ui->chatPage()->form()->listMessages->ownDelegate();
    connect(delegate, &UiMessageDelegate::noticeClicked, context_.channels, &ChannelController::jumpToMessage);
}

PinSource* PinController::pins() const {
    if (!context_.session->currentDmPeerId().isEmpty()) return nullptr;
    const ChannelSource* source = context_.sources->current();
    return source ? source->pins() : nullptr;
}

void PinController::listen(PinSource* source) {
    if (source == listened_) return;
    for (const QMetaObject::Connection& c : std::as_const(listening_)) disconnect(c);
    listening_.clear();
    if (listened_) listened_->close();
    listened_ = source;
    if (!source) return;

    listening_ << connect(source, &PinSource::loading, panel_, &PinsPanel::setLoading)
               << connect(source, &PinSource::firstPage, panel_, [this](const PinSource::Page& page) {
                      if (context_.page->isShown(ChatPage::RightPanel::Pins)) panel_->setPins(page.pins, page.total, page.more, page.mayUnpin);
                  })
               << connect(source, &PinSource::nextPage, panel_, [this](const PinSource::Page& page) {
                      if (context_.page->isShown(ChatPage::RightPanel::Pins)) panel_->appendPins(page.pins, page.more);
                  });
}

void PinController::setPinned(const QString& messageId, bool pin) {
    const QString peer = context_.session->currentDmPeerId();
    if (!peer.isEmpty()) {
        dmMessages_->sendDmPin(peer, messageId, pin);
        return;
    }

    PinSource* source = pins();
    if (!source) return;
    const MessageSource::Outcome outcome = source->setPinned(messageId, pin);
    if (!outcome.done && !outcome.title.isEmpty()) context_.prompts->warn(outcome.title, outcome.text);
}

void PinController::openPanel() {
    const bool opening = !context_.page->isShown(ChatPage::RightPanel::Pins);
    // Opened afresh, the list is all the pins again.
    if (opening) panel_->clearSearch();

    if (!context_.session->currentDmPeerId().isEmpty()) {
        listen(nullptr);
        panel_->setSearchShown(true);
        showConversationPins();
    } else if (PinSource* source = pins()) {
        listen(source);
        // A hub's pins have no search.
        panel_->setSearchShown(source->searchable());
        if (opening) panel_->setLoading();
        // Shown first: a page that is already here (a hub's) fills it at once.
        if (opening) context_.page->show(ChatPage::RightPanel::Pins, true);
        source->open(panel_->searchText());
        return;
    } else {
        return;
    }

    if (opening) context_.page->show(ChatPage::RightPanel::Pins, true);
}

void PinController::closePanel() {
    context_.page->show(ChatPage::RightPanel::Pins, false);
    listen(nullptr);
}

void PinController::showConversationPins() {
    QList<Message> pinned;
    for (const Message& m : dmConversations_->timelineFor(context_.session->currentDmPeerId()))
        if (m.pinned() && !m.deleted() && !UiMessageModel::isDivider(m)) pinned.append(m);
    std::stable_sort(pinned.begin(), pinned.end(), [](const Message& a, const Message& b) { return a.pinnedAt() > b.pinnedAt(); });

    // All of them are here: the words are looked for here too.
    QVector<PinsPanel::Entry> pins = HomePinSource::entriesFor(pinned, context_.ui->getMessageModel());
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
