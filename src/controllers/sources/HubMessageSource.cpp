/**
 * @file HubMessageSource.cpp
 * @brief A hub channel's posts as a MessageSource.
 * @author SashexSRB
 */
#include "HubMessageSource.h"

#include "src/utils/MessageMarkup.h"

#include <QCoreApplication>

namespace synapsys::controller {

namespace {
    QString text(const char* key) { return QCoreApplication::translate("HubUiController", key); }
}

HubMessageSource::HubMessageSource(HubController* hubs, QObject* parent) : MessageSource(parent), hubs_(hubs) {}

MessageSource::Outcome HubMessageSource::outcomeOf(HubController::ActError result) {
    using Act = HubController::ActError;
    if (result == Act::None || result == Act::Empty) return {};
    const QString why = result == Act::TooLong ? text("error.hubTooLong")
                      : result == Act::Moving ? text("error.hubMoving")
                      : result == Act::NotAllowed ? text("error.hubNotAllowed")
                      : result == Act::NoKey ? text("error.hubNoKey")
                      : result == Act::Full ? text("error.hubWaitingFull")
                      : text("error.hubOther").arg(QStringLiteral("SERVER_ERROR"));
    return Outcome::failed(text("messageBox.hubActFailed.title"), why);
}

QString HubMessageSource::keepTokens(const QString& oldText, const QString& body) {
    namespace markup = utils::MessageMarkup;
    return markup::withAttachments(markup::attachments(oldText),
                                   markup::withFiles(markup::files(oldText), markup::withLinkPreview(markup::linkPreview(oldText), body)));
}

MessageSource::Outcome HubMessageSource::send(const QString& channelId, const QString& content, const QStringList& attachmentIds) {
    // Posts go to the open channel; a post with files goes once they are up, through its own path (17g-6b).
    if (channelId != hubs_->openChannel() || !attachmentIds.isEmpty()) return outcomeOf(HubController::ActError::NotAllowed);
    return outcomeOf(hubs_->post(content));
}

MessageSource::Outcome HubMessageSource::edit(const QString& messageId, const QString& channelId, const QString& content) {
    if (channelId != hubs_->openChannel()) return outcomeOf(HubController::ActError::NotAllowed);

    // The list's copy (review 12), else any held.
    auto held = hubs_->heldPost(messageId);
    if (!held) held = hubs_->findPost(messageId);
    if (!held) return outcomeOf(HubController::ActError::NotAllowed);
    return outcomeOf(hubs_->edit(messageId, keepTokens(held->shownText(), content.trimmed()), held->shownFiles()));
}

MessageSource::Outcome HubMessageSource::remove(const QString& messageId, const QString& channelId) {
    Q_UNUSED(channelId);
    if (messageId.startsWith(QLatin1String("hubwait-"))) {
        hubs_->unsend(messageId.mid(8));
        return {};
    }

    // Another's post: a moderator takes it down for everyone (E2); one's own is deleted.
    const auto post = hubs_->findPost(messageId);
    if (!post) return outcomeOf(HubController::ActError::NotFound);
    if (!hubs_->isSelf(post->authorFp, post->authorId)) return outcomeOf(hubs_->removeOther(messageId));
    return outcomeOf(hubs_->remove(messageId));
}

void HubMessageSource::loadOlder() {
    if (hubs_->hasOlder() && !hubs_->historyLoading()) hubs_->loadOlder();
}

}
