#include "TemplateImportController.h"

#include "src/controllers/MessageController.h"
#include "src/model/ChannelType.h"
#include "src/model/Forum.h"
#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/utils/NCCrypt.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QTimer>

namespace forum = synapsys::model::forum;
namespace templates = synapsys::templates;
namespace tmpl = synapsys::model::tmpl;

namespace synapsys::controller {

namespace {
    /** @brief How often to look whether the new forums' keys are here. */
    constexpr int kKeyPollMs = 250;

    /** @brief How long to wait for them before giving up on the forums' settings. */
    constexpr int kKeyWaitMs = 15000;

    /** @brief The largest import the server takes; a plan never comes near it. */
    constexpr int kMaxRequestBytes = 1024 * 1024;

    /** @brief How long an export waits for its forums' settings before writing without the rest. */
    constexpr int kExportWaitMs = 10000;
}

TemplateImportController::TemplateImportController(MessageController* messageController, synapsys::network::SocketManager* socketManager,
                                                   synapsys::session::ClientSession* session, QObject* parent)
    : QObject(parent), messageController_(messageController), socketManager_(socketManager), session_(session) {
    Q_ASSERT(messageController_ && socketManager_ && session_);

    keyWait_ = new QTimer(this);
    keyWait_->setSingleShot(true);
    keyWait_->setInterval(kKeyPollMs);
    connect(keyWait_, &QTimer::timeout, this, &TemplateImportController::settleNext);

    connect(messageController_, &MessageController::templateFrame, this, &TemplateImportController::handleFrame);
    connect(messageController_, &MessageController::forumSettingsSaved, this, [this](bool ok, const QString&) {
        if (awaitingSave_) onForumSaved(ok);
    });

    exportWait_ = new QTimer(this);
    exportWait_->setSingleShot(true);
    exportWait_->setInterval(kExportWaitMs);
    connect(exportWait_, &QTimer::timeout, this, &TemplateImportController::finishExport);
    connect(messageController_, &MessageController::forumSettingsReceived, this, &TemplateImportController::onForumSettings);

    // A logout ends whatever was under way.
    connect(session_, &synapsys::session::ClientSession::cleared, this, [this] {
        keyWait_->stop();
        exportWait_->stop();
        exportForums_.clear();
        exportPath_.clear();
        pending_.clear();
        awaitingSave_ = false;
        busy_ = false;
    });
}

void TemplateImportController::requestState() {
    send(MAGIC_TEMPLATE_STATE, QJsonObject());
}

void TemplateImportController::importPlan(const templates::Draft& draft, const tmpl::Plan& plan) {
    // One at a time; a section opened again meanwhile is told so instead of waiting for nothing.
    if (busy_) {
        emit importFailed(tr("messageBox.templateBusy.error"));
        return;
    }

    const QByteArray body = QJsonDocument(plan.toJson()).toJson(QJsonDocument::Compact);
    if (body.size() > kMaxRequestBytes) {
        emit importFailed(tr("messageBox.templateTooLarge.error"));
        return;
    }
    if (!socketManager_->isConnected()) {
        emit importFailed(tr("messageBox.templateNotConnected.error"));
        return;
    }

    draft_ = draft;
    busy_ = true;
    socketManager_->sendSecureRequest(MAGIC_TEMPLATE_IMPORT, body);
}

void TemplateImportController::handleFrame(quint32 magic, const QJsonObject& obj) {
    const bool ok = obj["status"].toString() == QLatin1String("success");

    if (magic == MAGIC_TEMPLATE_STATE_RESPONSE) {
        if (ok) emit stateReceived(obj["replaceAllowed"].toBool());
        return;
    }

    if (magic != MAGIC_TEMPLATE_IMPORT_RESPONSE || !busy_) return;

    if (!ok) {
        busy_ = false;
        emit importFailed(refusalText(obj));
        return;
    }
    onImported(obj);
}

void TemplateImportController::onImported(const QJsonObject& obj) {
    const QJsonObject channels = obj["channels"].toObject();
    emit imported(obj["roles"].toObject().size(), obj["categories"].toObject().size(), channels.size());

    // The forums that have something to set, by the ids their references were given.
    pending_.clear();
    saved_.clear();
    failed_.clear();
    for (int i = 0; i < draft_.items.size(); ++i) {
        const templates::DraftItem& item = draft_.items[i];
        if (item.type != synapsys::model::ChannelType::Forum || (item.guidelines.isEmpty() && item.tags.isEmpty())) continue;

        const QString id = channels.value(templates::itemRef(draft_, i)).toString();
        if (id.isEmpty()) continue;
        pending_.append({ id, item.name, item.guidelines, item.tags });
    }

    waitedMs_ = 0;
    settleNext();
}

void TemplateImportController::settleNext() {
    if (awaitingSave_) return;
    if (pending_.isEmpty()) {
        finishForums();
        return;
    }

    // The keys come with the channel tree, just after the answer.
    const PendingForum& next = pending_.first();
    if (!messageController_->hasChannelKey(next.channelId)) {
        waitedMs_ += kKeyPollMs;
        if (waitedMs_ <= kKeyWaitMs && socketManager_->isConnected()) {
            keyWait_->start();
            return;
        }

        for (const PendingForum& f : std::as_const(pending_)) failed_ << f.name;
        pending_.clear();
        finishForums();
        return;
    }

    forum::SettingsText settings;
    settings.guidelines = next.guidelines;
    for (int t = 0; t < next.tags.size(); ++t) settings.tags.append({ QStringLiteral("t%1").arg(t + 1), next.tags[t] });

    const QString plain = QString::fromUtf8(QJsonDocument(settings.toJson()).toJson(QJsonDocument::Compact));
    const QString sealed = QString::fromStdString(NCCrypt(messageController_->getChannelKey(next.channelId)).msgEncrypt(plain.toStdString()));
    if (sealed.size() > forum::kMaxSettingsContentChars) {
        failed_ << next.name;
        pending_.removeFirst();
        settleNext();
        return;
    }

    QJsonArray ids;
    for (const auto& tag : std::as_const(settings.tags)) ids.append(tag.id);

    awaitingSave_ = true;
    send(MAGIC_FORUM_SETTINGS_SAVE, QJsonObject{ {"channelId", next.channelId}, {"content", sealed}, {"tagIds", ids} });
}

void TemplateImportController::onForumSaved(bool ok) {
    awaitingSave_ = false;
    if (pending_.isEmpty()) return;

    (ok ? saved_ : failed_) << pending_.first().name;
    pending_.removeFirst();
    settleNext();
}

void TemplateImportController::finishForums() {
    if (!busy_) return;
    busy_ = false;
    emit forumsSettled(saved_, failed_);
}

QString TemplateImportController::refusalText(const QJsonObject& obj) const {
    const QString code = obj["error"].toString();

    if (code == QLatin1String("NAME_TAKEN"))          return tr("messageBox.templateNameTaken.error").arg(obj["name"].toString());
    if (code == QLatin1String("INVALID_NAME"))        return tr("messageBox.templateNameInvalid.error").arg(obj["name"].toString());
    if (code == QLatin1String("TOO_MANY_ROLES"))      return tr("messageBox.templateTooManyRoles.error");
    if (code == QLatin1String("TOO_MANY_CHANNELS"))   return tr("messageBox.templateTooManyChannels.error");
    if (code == QLatin1String("RULES_EXISTS"))        return tr("messageBox.templateRulesExists.error");
    if (code == QLatin1String("REPLACE_NOT_ALLOWED")) return tr("messageBox.templateReplaceNotAllowed.error");
    if (code == QLatin1String("IMPORT_BUSY"))         return tr("messageBox.templateBusy.error");
    if (code == QLatin1String("IMPORT_TOO_SOON"))     return tr("messageBox.templateTooSoon.error").arg(obj["retryAfterSeconds"].toInt());
    if (code == QLatin1String("IMPORT_FAILED"))       return tr("messageBox.templateFailed.error");
    if (code == QLatin1String("INVALID_FORMAT"))      return tr("messageBox.templateRefused.error");
    return messageController_->getErrorMessage(code.isEmpty() ? QStringLiteral("ACTION_FAILED") : code);
}

// --- Exporting ------------------------------------------------------------------

void TemplateImportController::exportTemplate(const templates::ServerShape& shape, const QString& path) {
    if (!exportPath_.isEmpty() || path.isEmpty()) return;

    exportShape_ = shape;
    exportPath_ = path;
    exportForums_.clear();

    // A forum's guidelines and tags are sealed on the server: asked for, then unsealed.
    for (const auto& category : std::as_const(exportShape_.categories))
        for (const auto& channel : category.channels)
            if (channel.type == synapsys::model::ChannelType::Forum && messageController_->hasChannelKey(QString::number(channel.id)))
                exportForums_ << QString::number(channel.id);

    if (exportForums_.isEmpty() || !socketManager_->isConnected()) {
        finishExport();
        return;
    }

    for (const QString& id : std::as_const(exportForums_)) send(MAGIC_FORUM_SETTINGS_GET, QJsonObject{ {"channelId", id} });
    exportWait_->start();
}

void TemplateImportController::onForumSettings(const QJsonObject& obj) {
    const QString id = obj["channelId"].toString();
    if (exportPath_.isEmpty() || !exportForums_.contains(id)) return;
    exportForums_.removeAll(id);

    forum::SettingsText settings;
    const QString sealed = obj["content"].toString();
    if (!sealed.isEmpty() && messageController_->hasChannelKey(id)) {
        try {
            const QString plain = QString::fromStdString(NCCrypt(messageController_->getChannelKey(id)).msgDecrypt(sealed.toStdString()));
            settings = forum::SettingsText::fromJson(QJsonDocument::fromJson(plain.toUtf8()).object());
        } catch (const std::exception&) {
            // Unreadable: the forum is saved without its settings.
        }
    }

    for (auto& category : exportShape_.categories)
        for (auto& channel : category.channels) {
            if (QString::number(channel.id) != id) continue;
            channel.guidelines = settings.guidelines;
            for (const auto& tag : std::as_const(settings.tags)) channel.tags << tag.name;
        }

    if (exportForums_.isEmpty()) finishExport();
}

void TemplateImportController::finishExport() {
    exportWait_->stop();
    if (exportPath_.isEmpty()) return;
    const QString path = exportPath_;
    exportPath_.clear();
    exportForums_.clear();

    // Whole or not at all: never half a file where an earlier one was.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(templates::exportTemplate(exportShape_)) < 0 || !file.commit()) {
        emit exportFailed(tr("messageBox.templateExportFailed.error").arg(file.errorString()));
        return;
    }
    emit exported(path);
}

void TemplateImportController::send(quint32 magic, const QJsonObject& request) {
    if (!socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

}
