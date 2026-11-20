#include "HubPinSource.h"

#include "src/controllers/hub/HubController.h"
#include "src/controllers/sources/HubMessageSource.h"
#include "src/network/BlockedUsers.h"

#include <utility>

namespace synapsys::controller {

using namespace hubwire;

HubPinSource::HubPinSource(HubController* hubs, QObject* parent) : PinSource(parent), hubs_(hubs) {
    connect(hubs_, &HubController::pinsChanged, this, [this] { if (open_) give(); });
    // Blocks changed: the list hides or shows again.
    connect(&network::BlockedUsers::instance(), &network::BlockedUsers::changed, this, [this] { if (open_) give(); });
}

void HubPinSource::open(const QString&) {
    // Asked afresh each time the list opens; dropped when it closes.
    if (!open_) hubs_->setPinsShown(true);
    open_ = true;
    give();
}

void HubPinSource::close() {
    if (!std::exchange(open_, false)) return;
    hubs_->setPinsShown(false);
}

void HubPinSource::loadMore() {
    hubs_->loadMorePins();
}

MessageSource::Outcome HubPinSource::setPinned(const QString& messageId, bool pin) {
    return HubMessageSource::outcomeOf(hubs_->setPinned(messageId, pin));
}

void HubPinSource::give() {
    if (!hubs_->isOpen()) return;
    const HubController::ListState& pins = hubs_->pins();
    if (!pins.loaded) {
        emit loading();
        return;
    }
    const QString key = hubs_->openHub();
    Page page;
    for (const Post& p : pins.posts) {
        // What someone blocked wrote is not listed here either.
        if (hubs_->trust().blocked(key, p.authorFp, p.authorId)) continue;
        const Check check = pins.checks.value(p.postId, Check::NoCard);
        const Card* card = check == Check::Valid ? hubs_->card(key, p.authorFp, p.authorId) : nullptr;
        PinsPanel::Entry e;
        e.messageId = p.postId;
        e.author = card ? (card->displayName.isEmpty() ? card->username : card->displayName) : hubs_->trust().addressOf(key, p.authorFp, p.authorId);
        e.sent = QDateTime::fromMSecsSinceEpoch(p.stored > 0 ? p.stored : p.time).toUTC();
        e.excerpt = hubs_->trust().excerpt(key, p, check);
        page.pins.append(e);
    }
    page.more = pins.more;
    page.mayUnpin = mayPin(hubs_->myRank(key));
    emit firstPage(page);
}

}
