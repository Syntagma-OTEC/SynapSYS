#include "NotificationController.h"

#include "src/network/BlockedUsers.h"
#include "src/controllers/AnnouncementController.h"
#include "src/model/ChannelType.h"
#include "src/model/Forum.h"
#include "src/utils/CardText.h"

#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/notify/DesktopNotifier.h"
#include "src/utils/MessageMarkup.h"
#include "src/utils/NotificationPrefs.h"

#include <QCoreApplication>
#include <QGuiApplication>

namespace synapsys::controller {

namespace MessageMarkup = synapsys::utils::MessageMarkup;
namespace Prefs = synapsys::utils::NotificationPrefs;

namespace {
    constexpr int kExcerptLength = 180;
    const QString kChannelKey = QStringLiteral("channel:");
    const QString kDmKey      = QStringLiteral("dm:");
}

NotificationController::NotificationController(QWidget* window, UiController* uiController, MessageController* messageController,
                                               session::ClientSession* session, QObject* parent)
    : QObject(parent), uiController_(uiController), messageController_(messageController), session_(session),
      notifier_(new ui::DesktopNotifier(window, this))
{
    Q_ASSERT(uiController_);
    Q_ASSERT(messageController_);
    Q_ASSERT(session_);
}

void NotificationController::connectSignals() {
    connect(messageController_, &MessageController::channelMessageArrived,
            this, &NotificationController::onChannelMessageArrived);
    connect(notifier_, &ui::DesktopNotifier::activated, this, &NotificationController::onActivated);
}

bool NotificationController::inFront() {
    return QGuiApplication::applicationState() == Qt::ApplicationActive;
}

NotificationController::Reason NotificationController::reasonFor(const model::Message& message, QString& plaintext, quint64& roleId) const {
    const quint64 me = static_cast<quint64>(session_->user().userId());
    if (me == 0 || message.deleted() || message.userId() == me) return Reason::None;

    // Someone blocked reaches nobody here: not by a mention, a reply or anything else.
    if (synapsys::network::BlockedUsers::instance().contains(QString::number(message.userId()))) return Reason::None;

    const model::Message opened = messageController_->decryptForDisplay(message);

    // A post mentions whoever its body does: an announcement's, a forum post's.
    plaintext = message.kind() == synapsys::model::posts::kPost || message.kind() == synapsys::model::forum::kForum
              ? synapsys::utils::cards::postOf(opened).body
              : message.kind() == synapsys::model::media::kMedia ? synapsys::utils::cards::mediaOf(opened).title
              : opened.content();

    if (MessageMarkup::replyPing(plaintext) == me) return Reason::Reply;
    if (MessageMarkup::mentions(plaintext, me))    return Reason::Mention;

    // A role of ours, where the server let the author ping it.
    const QVector<quint64> mine = session_->user().roles();
    const QVector<quint64> stamped = message.mentionRoles();
    for (quint64 role : MessageMarkup::mentionedRoles(MessageMarkup::body(plaintext))) {
        if (stamped.contains(role) && mine.contains(role)) {
            roleId = role;
            return Reason::Role;
        }
    }

    // The server stamped whether the author could ping everyone; from anyone
    // who could not, @everyone and @here are just words.
    if (message.mentionEveryone() && Prefs::everyone()) {
        const QString body = MessageMarkup::body(plaintext);
        if (MessageMarkup::mentionsEveryone(body) || MessageMarkup::mentionsHere(body)) return Reason::Everyone;
    }
    return Reason::None;
}

bool NotificationController::held() const {
    return session_->presenceChoice() == model::Presence::DoNotDisturb;
}

void NotificationController::onChannelMessageArrived(const model::Message& message) {
    if (!Prefs::enabled() || inFront() || held()) return;

    QString plaintext;
    quint64 roleId = 0;
    const Reason reason = reasonFor(message, plaintext, roleId);

    // A post tells of itself as this device was asked for its channel: every one, when it mentions, or never.
    const bool post = message.kind() == synapsys::model::posts::kPost && !message.deleted();
    if (post) {
        const auto notify = AnnouncementController::notifyFor(message.channelId());
        if (notify == AnnouncementController::Notify::Off) return;
        if (notify == AnnouncementController::Notify::Mentions && reason == Reason::None) return;
        if (message.userId() == static_cast<quint64>(session_->user().userId())) return;

        UiMessageModel* model = uiController_->getMessageModel();
        const QString channel = model->nameForChannelId(message.channelId().toULongLong());
        const QString shown = Prefs::showText() ? synapsys::utils::cards::postOf(messageController_->decryptForDisplay(message)).title
                                                : QString();

        notifier_->notify(kChannelKey + message.channelId(),
                          QCoreApplication::translate("NotificationController", "label.notificationNewPost").arg(channel),
                          shown.isEmpty() ? QCoreApplication::translate("NotificationController", "label.notificationPostBody") : shown);
        return;
    }

    UiMessageModel* model = uiController_->getMessageModel();
    // Said in a thread: named, and opened, by its channel.
    const quint64 thread = message.channelId().toULongLong();
    const quint64 parent = session_->threadParent(thread);

    // A reply to a forum post this account follows tells of itself, mentioning it or not.
    if (reason == Reason::None) {
        const QString followed = parent != 0 && session_->channelType(parent) == model::ChannelType::Forum && followed_
                               ? followed_(thread) : QString();
        if (followed.isEmpty()) return;

        QString body;
        if (Prefs::showText())
            body = MessageDocument::plainExcerpt(plaintext, [model](quint64 id) { return model->nameForUserId(id); },
                                                 kExcerptLength, [model](quint64 id) { return model->nameForChannelId(id); },
                                                 [model](quint64 id) { return model->nameForRoleId(id); });

        notifier_->notify(kChannelKey + QString::number(parent),
                          QCoreApplication::translate("NotificationController", "label.notificationForumReply").arg(message.username(), followed),
                          body.trimmed().isEmpty() ? QCoreApplication::translate("NotificationController", "label.notificationForumReplyBody") : body);
        return;
    }

    const QString place = parent != 0 ? QString::number(parent) : message.channelId();
    const QString channel = model->nameForChannelId(place.toULongLong());
    const QString title = channel.isEmpty()
        ? message.username()
        : QCoreApplication::translate("NotificationController", "label.notificationChannelTitle").arg(message.username(), channel);

    // The same excerpt the DM list shows, which also says how many images.
    // A card as what it asks, not as the words it is kept in.
    if (synapsys::model::cards::isCardKind(message.kind()))
        plaintext = synapsys::utils::cards::summary(messageController_->decryptForDisplay(message));

    QString body;
    if (Prefs::showText())
        body = MessageDocument::plainExcerpt(plaintext, [model](quint64 id) { return model->nameForUserId(id); },
                                             kExcerptLength, [model](quint64 id) { return model->nameForChannelId(id); },
                                             [model](quint64 id) { return model->nameForRoleId(id); });

    if (body.trimmed().isEmpty()) {
        switch (reason) {
            case Reason::Reply:    body = QCoreApplication::translate("NotificationController", "label.notificationReplied"); break;
            case Reason::Everyone: body = QCoreApplication::translate("NotificationController", "label.notificationEveryone"); break;
            case Reason::Role:     body = QCoreApplication::translate("NotificationController", "label.notificationRole").arg(model->nameForRoleId(roleId)); break;
            default:               body = QCoreApplication::translate("NotificationController", "label.notificationMentioned"); break;
        }
    }

    notifier_->notify(kChannelKey + place, title, body);
}

void NotificationController::onDirectMessageArrived(const QString& fromUserId, const QString& displayName) {
    if (!Prefs::enabled() || !Prefs::directMessages() || inFront() || held()) return;
    if (synapsys::network::BlockedUsers::instance().contains(fromUserId)) return;

    // Never the text: a notification leaves the encryption and the desktop may keep it.
    notifier_->notify(kDmKey + fromUserId, displayName,
                      QCoreApplication::translate("NotificationController", "label.notificationDirectMessage"));
}

// A title is channel content, which the desktop may keep: shown only where
// excerpts are, a word for what it is otherwise.

void NotificationController::onItemAssigned(const QString& channelId, const QString& itemTitle) {
    if (!Prefs::enabled() || held()) return;
    notifier_->notify(kChannelKey + channelId, QCoreApplication::translate("NotificationController", "label.notificationAssigned"),
                      Prefs::showText() ? itemTitle
                                        : QCoreApplication::translate("NotificationController", "label.notificationAssignedBody"));
}

void NotificationController::onEventStarting(const QString& channelId, const QString& title, const QString& when) {
    if (!Prefs::enabled() || held()) return;
    notifier_->notify(kChannelKey + channelId,
                      Prefs::showText() ? QCoreApplication::translate("NotificationController", "label.notificationEventStarting").arg(title)
                                        : QCoreApplication::translate("NotificationController", "label.notificationEventStartingHidden"),
                      when);
}

void NotificationController::onPollReminder(const QString& channelId, const QString& title, const QString& askedBy) {
    if (!Prefs::enabled() || held()) return;
    notifier_->notify(kChannelKey + channelId,
                      QCoreApplication::translate("NotificationController", "label.notificationPollReminder").arg(askedBy),
                      Prefs::showText() ? title
                                        : QCoreApplication::translate("NotificationController", "label.notificationPollReminderBody"));
}

void NotificationController::onActivated(const QString& key) {
    if (key.startsWith(kChannelKey))  emit openChannelRequested(key.mid(kChannelKey.size()));
    else if (key.startsWith(kDmKey))  emit openDirectMessageRequested(key.mid(kDmKey.size()));
}

}
