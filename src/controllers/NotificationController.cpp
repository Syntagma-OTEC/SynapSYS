#include "NotificationController.h"
#include "src/controllers/AppLockController.h"

#include "src/network/BlockedUsers.h"
#include "src/network/NotifySettings.h"
#include "src/model/ChannelType.h"
#include "src/model/Forum.h"
#include "src/utils/CardText.h"

#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/notify/DesktopNotifier.h"
#include "src/ui/notify/NotificationSound.h"
#include "src/utils/MessageMarkup.h"
#include "src/utils/NotificationPrefs.h"
#include "src/utils/Pings.h"

#include <QCoreApplication>
#include <QGuiApplication>

namespace synapsys::controller {

namespace Prefs = synapsys::utils::NotificationPrefs;
using synapsys::network::NotifySettings;
using SoundKind = synapsys::utils::SoundPrefs::Kind;

namespace {
    constexpr int kExcerptLength = 180;
    const QString kChannelKey = QStringLiteral("channel:");
    const QString kDmKey      = QStringLiteral("dm:");
    const QString kSavedKey   = QStringLiteral("saved:");
    const QString kMyCalendarKey = QStringLiteral("my-calendar:");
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

NotificationController::Reason NotificationController::reasonFor(const model::Message& message, QString& plaintext, quint64& roleId,
                                                                  bool everyoneCounts) const {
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

    const utils::PingOf ping = utils::pingOf(plaintext, message, me, session_->user().roles());
    switch (ping.kind) {
        case utils::Ping::Reply:    return Reason::Reply;
        case utils::Ping::Mention:  return Reason::Mention;
        case utils::Ping::Role:     roleId = ping.roleId; return Reason::Role;
        case utils::Ping::Everyone: return everyoneCounts ? Reason::Everyone : Reason::None;
        default:                    return Reason::None;
    }
}

void NotificationController::showOnDesktop(const QString& key, const QString& title, const QString& body) {
    // Behind the app lock, nothing of what it covers is told on the desktop.
    if (AppLockController::isLocked()) return;
    notifier_->notify(key, title, body);
}

bool NotificationController::held() const {
    return session_->presenceChoice() == model::Presence::DoNotDisturb;
}

bool NotificationController::silenced(const QString& channelId) const {
    // A thread is told of as its channel is.
    const quint64 parent = session_->threadParent(channelId.toULongLong());
    const quint64 place = parent != 0 ? parent : channelId.toULongLong();
    const quint64 category = session_->categoryOfChannel(place);
    const QString categoryId = category != 0 ? QString::number(category) : QString();

    const auto& settings = NotifySettings::instance();
    return settings.channelMuted(QString::number(place), categoryId)
        || settings.levelFor(QString::number(place), categoryId, false) == NotifySettings::Level::Nothing;
}

void NotificationController::onChannelMessageArrived(const model::Message& message) {
    // Do Not Disturb holds every notification and every sound; the badges still count.
    if (held() || message.deleted() || message.userId() == static_cast<quint64>(session_->user().userId())) return;

    // Said in a thread: named, opened and set, by its channel.
    const quint64 thread = message.channelId().toULongLong();
    const quint64 parent = session_->threadParent(thread);
    const QString place = parent != 0 ? QString::number(parent) : message.channelId();
    const quint64 category = session_->categoryOfChannel(place.toULongLong());
    const QString categoryId = category != 0 ? QString::number(category) : QString();

    // Muted, or set to nothing: not a word, not a sound.
    const auto& settings = NotifySettings::instance();
    const bool post = message.kind() == synapsys::model::posts::kPost;
    const NotifySettings::Level level = settings.levelFor(place, categoryId, post);
    if (level == NotifySettings::Level::Nothing || settings.channelMuted(place, categoryId)) return;

    QString plaintext;
    quint64 roleId = 0;
    const bool everyoneCounts = Prefs::everyone() && !settings.ignoresEveryone(place, categoryId);
    const Reason reason = reasonFor(message, plaintext, roleId, everyoneCounts);

    // Nobody blocked, whatever the level: reasonFor() says nothing of them either.
    if (synapsys::network::BlockedUsers::instance().contains(QString::number(message.userId()))) return;

    // A reply to a forum post this account follows tells of itself, mentioning it or not.
    QString followed;
    if (reason == Reason::None && parent != 0 && session_->channelType(parent) == model::ChannelType::Forum && followed_)
        followed = followed_(thread);
    if (reason == Reason::None && followed.isEmpty() && level != NotifySettings::Level::All) return;

    // In view already: the inbox does not count it, and it makes no sound.
    const bool front = inFront();
    const bool inView = front && (session_->isOpenChannel(place) || session_->isOpenChannel(message.channelId()));
    if (reason != Reason::None && !inView) emit pinged();
    if (!inView) ui::NotificationSound::shared().play(reason != Reason::None || !followed.isEmpty() ? SoundKind::Mention
                                                                                                   : SoundKind::AllMessages);

    // Desktop notifications only while the window is not in front: inside the app, the badges say it.
    if (!Prefs::enabled() || front) return;
    UiMessageModel* model = uiController_->getMessageModel();
    const QString channel = model->nameForChannelId(place.toULongLong());

    // A post tells of itself by its title.
    if (post) {
        const QString shown = Prefs::showText() ? synapsys::utils::cards::postOf(messageController_->decryptForDisplay(message)).title
                                                : QString();
        showOnDesktop(kChannelKey + message.channelId(),
                          QCoreApplication::translate("NotificationController", "label.notificationNewPost").arg(channel),
                          shown.isEmpty() ? QCoreApplication::translate("NotificationController", "label.notificationPostBody") : shown);
        return;
    }

    // The same excerpt the DM list shows, which also says how many images.
    // A card as what it asks, not as the words it is kept in.
    if (synapsys::model::cards::isCardKind(message.kind()))
        plaintext = synapsys::utils::cards::summary(messageController_->decryptForDisplay(message));

    QString body;
    if (Prefs::showText())
        body = MessageDocument::plainExcerpt(plaintext, [model](quint64 id) { return model->nameForUserId(id); },
                                             kExcerptLength, [model](quint64 id) { return model->nameForChannelId(id); },
                                             [model](quint64 id) { return model->nameForRoleId(id); });

    if (reason == Reason::None && !followed.isEmpty()) {
        showOnDesktop(kChannelKey + place,
                          QCoreApplication::translate("NotificationController", "label.notificationForumReply").arg(message.username(), followed),
                          body.trimmed().isEmpty() ? QCoreApplication::translate("NotificationController", "label.notificationForumReplyBody") : body);
        return;
    }

    const QString title = channel.isEmpty()
        ? message.username()
        : QCoreApplication::translate("NotificationController", "label.notificationChannelTitle").arg(message.username(), channel);

    if (body.trimmed().isEmpty()) {
        switch (reason) {
            case Reason::Reply:    body = QCoreApplication::translate("NotificationController", "label.notificationReplied"); break;
            case Reason::Everyone: body = QCoreApplication::translate("NotificationController", "label.notificationEveryone"); break;
            case Reason::Role:     body = QCoreApplication::translate("NotificationController", "label.notificationRole").arg(model->nameForRoleId(roleId)); break;
            case Reason::Mention:  body = QCoreApplication::translate("NotificationController", "label.notificationMentioned"); break;
            default:               body = QCoreApplication::translate("NotificationController", "label.notificationNewMessage"); break;
        }
    }

    showOnDesktop(kChannelKey + place, title, body);
}

void NotificationController::onDirectMessageArrived(const QString& fromUserId, const QString& displayName) {
    if (held() || synapsys::network::BlockedUsers::instance().contains(fromUserId)) return;
    if (NotifySettings::instance().isMuted(NotifySettings::Kind::Dm, fromUserId)) return;

    // Only for a conversation not in view: the sound in front too, the notification only behind.
    ui::NotificationSound::shared().play(SoundKind::DirectMessage);
    if (!Prefs::enabled() || !Prefs::directMessages() || inFront()) return;

    // Never the text: a notification leaves the encryption and the desktop may keep it.
    showOnDesktop(kDmKey + fromUserId, displayName,
                      QCoreApplication::translate("NotificationController", "label.notificationDirectMessage"));
}

// A title is channel content, which the desktop may keep: shown only where
// excerpts are, a word for what it is otherwise.

void NotificationController::onItemAssigned(const QString& channelId, const QString& itemTitle) {
    if (held() || silenced(channelId)) return;
    ui::NotificationSound::shared().play(SoundKind::Assigned);
    if (!Prefs::enabled()) return;
    showOnDesktop(kChannelKey + channelId, QCoreApplication::translate("NotificationController", "label.notificationAssigned"),
                      Prefs::showText() ? itemTitle
                                        : QCoreApplication::translate("NotificationController", "label.notificationAssignedBody"));
}

void NotificationController::onPostReminder(const QString& channelId, const QString& title, const QString& author) {
    if (held() || silenced(channelId)) return;
    ui::NotificationSound::shared().play(SoundKind::Reminder);
    if (!Prefs::enabled()) return;
    showOnDesktop(kChannelKey + channelId,
                      QCoreApplication::translate("NotificationController", "label.notificationPostReminder").arg(author),
                      Prefs::showText() ? QCoreApplication::translate("NotificationController", "label.notificationPostReminderBody").arg(title)
                                        : QCoreApplication::translate("NotificationController", "label.notificationPostReminderHidden"));
}

void NotificationController::onEventStarting(const QString& channelId, const QString& title, const QString& when) {
    if (held() || silenced(channelId)) return;
    ui::NotificationSound::shared().play(SoundKind::Reminder);
    if (!Prefs::enabled()) return;
    showOnDesktop(kChannelKey + channelId,
                      Prefs::showText() ? QCoreApplication::translate("NotificationController", "label.notificationEventStarting").arg(title)
                                        : QCoreApplication::translate("NotificationController", "label.notificationEventStartingHidden"),
                      when);
}

void NotificationController::onMyEventStarting(const QString& title, const QString& when) {
    if (held()) return;
    ui::NotificationSound::shared().play(SoundKind::Reminder);
    if (!Prefs::enabled()) return;
    showOnDesktop(kMyCalendarKey,
                      Prefs::showText() ? QCoreApplication::translate("NotificationController", "label.notificationEventStarting").arg(title)
                                        : QCoreApplication::translate("NotificationController", "label.notificationEventStartingHidden"),
                      when);
}

void NotificationController::onPollReminder(const QString& channelId, const QString& title, const QString& askedBy) {
    if (held() || silenced(channelId)) return;
    ui::NotificationSound::shared().play(SoundKind::Reminder);
    if (!Prefs::enabled()) return;
    showOnDesktop(kChannelKey + channelId,
                      QCoreApplication::translate("NotificationController", "label.notificationPollReminder").arg(askedBy),
                      Prefs::showText() ? title
                                        : QCoreApplication::translate("NotificationController", "label.notificationPollReminderBody"));
}

void NotificationController::onSavedReminder(const QString& author, const QString& words) {
    if (held()) return;
    ui::NotificationSound::shared().play(SoundKind::Reminder);
    if (!Prefs::enabled()) return;
    showOnDesktop(kSavedKey,
                      QCoreApplication::translate("NotificationController", "label.notificationSavedReminder").arg(author),
                      Prefs::showText() ? words
                                        : QCoreApplication::translate("NotificationController", "label.notificationSavedReminderBody"));
}

void NotificationController::onActivated(const QString& key) {
    if (key.startsWith(kChannelKey))  emit openChannelRequested(key.mid(kChannelKey.size()));
    else if (key.startsWith(kDmKey))  emit openDirectMessageRequested(key.mid(kDmKey.size()));
    else if (key == kSavedKey)        emit openSavedRequested();
    else if (key == kMyCalendarKey)   emit openMyCalendarRequested();
}

}
