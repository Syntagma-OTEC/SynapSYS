#include "HubThreadSource.h"

#include "src/controllers/hub/HubController.h"
#include "src/network/BlockedUsers.h"
#include "src/utils/DateTimeFormat.h"

#include <QCoreApplication>
#include <QLocale>

#include <utility>

namespace synapsys::controller {

namespace {
    QString text(const char* key) { return QCoreApplication::translate("HubThreadSource", key); }
}

QString HubThreadSource::repliesText(int replies) {
    return replies == 1 ? text("label.hubOneReply") : text("label.hubReplies").arg(QLocale().toString(replies));
}

HubThreadSource::HubThreadSource(HubController* hubs, const QString& hubKey, const QString& channelId, UiMessageModel* replies,
                                 QObject* parent)
    : ThreadSource(parent), hubs_(hubs), hubKey_(hubKey), channelId_(channelId), replies_(replies) {
    connect(hubs_, &HubController::threadsChanged, this, [this] { if (open_) give(); });
    connect(&network::BlockedUsers::instance(), &network::BlockedUsers::changed, this, [this] { if (open_) give(); });
    connect(hubs_, &HubController::threadChanged, this, [this] {
        const bool open = here() && !hubs_->openThreadRoot().isEmpty();
        if (std::exchange(threadOpen_, open) != open) hubs_->setMembersShown(!open);
        emit threadChanged();
    });
    connect(hubs_, &HubController::hubsChanged, this, [this] { if (threadOpen_) emit threadChanged(); });
}

bool HubThreadSource::here() const {
    return hubs_->isOpen() && hubs_->openHub() == hubKey_ && hubs_->openChannel() == channelId_;
}

void HubThreadSource::open() {
    // Asked afresh each time the list opens; dropped when it closes.
    if (!open_) hubs_->setThreadsShown(true);
    open_ = true;
    give();
}

void HubThreadSource::close() {
    if (std::exchange(open_, false)) hubs_->setThreadsShown(false);
}

void HubThreadSource::loadMore(int) {
    hubs_->loadMoreThreads();
}

bool HubThreadSource::openThread(const QString& rootPostId) {
    hubs_->openThread(rootPostId);
    return true;
}

ThreadSource::Shown HubThreadSource::shown() const {
    const auto root = hubs_->threadRootPost();
    const hubwire::Channel* c = hubs_->channel(hubKey_, channelId_);
    if (!here() || !root || !c || !replies_) return {};
    // "Thread" over "#lobby · 3 replies"; one call: a name holding "%2" stays a name.
    const auto words = [](const char* key) { return QCoreApplication::translate("HubUiController", key); };
    return { words("label.hubThread"), words("label.hubThreadLine").arg(c->name, repliesText(root->replies)), replies_ };
}

void HubThreadSource::closeThread() {
    if (here()) hubs_->closeThread();
}

void HubThreadSource::loadOlderReplies() {
    if (here()) hubs_->loadOlderReplies();
}

void HubThreadSource::give() {
    if (!here()) return;
    const HubController::ListState& threads = hubs_->threads();
    if (!threads.loaded) {
        emit loading();
        return;
    }
    const HubTrust& trust = hubs_->trust();
    Page page;
    for (const hubwire::Post& p : threads.posts) {
        if (trust.blocked(hubKey_, p.authorFp, p.authorId)) continue;
        ThreadListPanel::Entry e;
        e.threadId = p.postId;
        e.name = trust.excerpt(hubKey_, p, threads.checks.value(p.postId, hubwire::Check::NoCard));
        e.messages = p.replies;
        e.lastActivity = QDateTime::fromMSecsSinceEpoch(p.repliesLast).toUTC();
        // One call: the words around the count and the time as the language puts them.
        e.summary = text("label.hubThreadSummary").arg(repliesText(p.replies), DateTimeFormat::instance().messageTimestamp(e.lastActivity.toLocalTime()));
        page.threads.append(e);
    }
    page.more = threads.more;
    emit firstPage(page);
}

}
