#include "TemplateImportController.h"

#include "src/controllers/chat/MessageController.h"
#include "src/controllers/reflex/ReflexController.h"
#include "src/model/ChannelType.h"
#include "src/model/Forum.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/shared/NCCrypt.h"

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
    connect(exportWait_, &QTimer::timeout, this, [this] {
        // Waited long enough for this part: on to the next, or written with what came.
        if (exportPhase_ == ExportPhase::Forums) finishExport();
        else writeExport();
    });

    reflexWait_ = new QTimer(this);
    reflexWait_->setSingleShot(true);
    reflexWait_->setInterval(kExportWaitMs);
    connect(reflexWait_, &QTimer::timeout, this, [this] {
        // An answer that never came counts as refused, and the rest go on.
        if (valuesWaiting_ > 0) {
            valuesWaiting_ = 0;
            saveNextReflex();
        } else if (reflexWaiting_) {
            reflexWaiting_ = false;
            ++reflexesFailed_;
            saveNextReflex();
        }
    });
    connect(messageController_, &MessageController::forumSettingsReceived, this, &TemplateImportController::onForumSettings);

    // Roles pages: on export each one as it comes; on import, the roles made pickable, then each page saved.
    connect(messageController_, &MessageController::rolesPageReceived, this, [this](bool ok, const QJsonObject& page) {
        const QString id = page["channelId"].toString();
        if (exportPath_.isEmpty() || !exportRolePages_.contains(id)) return;
        exportRolePages_.removeAll(id);
        if (ok)
            for (auto& category : exportShape_.categories)
                for (auto& channel : category.channels)
                    if (QString::number(channel.id) == id) channel.rolesPage = page;
        if (exportForums_.isEmpty() && exportRolePages_.isEmpty()) finishExport();
    });
    connect(messageController_, &MessageController::roleManageResult, this, [this](bool, const QString& action, const QString& roleId, const QString&) {
        if (action != QLatin1String("update") || !picksWaiting_.remove(roleId) || !picksWaiting_.isEmpty()) return;
        pageWait_->stop();
        saveNextRolesPage();
    });
    connect(messageController_, &MessageController::rolesPageSaved, this, [this](bool ok, const QString&) {
        if (!pageWaiting_ || pendingPages_.isEmpty()) return;
        pageWaiting_ = false;
        pageWait_->stop();
        (ok ? pagesSaved_ : pagesFailed_) << pendingPages_.takeFirst().name;
        saveNextRolesPage();
    });

    pageWait_ = new QTimer(this);
    pageWait_->setSingleShot(true);
    pageWait_->setInterval(kExportWaitMs);
    connect(pageWait_, &QTimer::timeout, this, [this] {
        // An answer that never came: the roles go on as they are, a page counts as not set up.
        if (!picksWaiting_.isEmpty()) picksWaiting_.clear();
        else if (pageWaiting_ && !pendingPages_.isEmpty()) {
            pageWaiting_ = false;
            pagesFailed_ << pendingPages_.takeFirst().name;
        }
        saveNextRolesPage();
    });

    // A logout ends whatever was under way.
    connect(session_, &synapsys::session::ClientSession::cleared, this, [this] {
        keyWait_->stop();
        exportWait_->stop();
        exportForums_.clear();
        exportPath_.clear();
        pending_.clear();
        awaitingSave_ = false;

        // Reflexes still to save go nowhere: the next login may be another server, or another account.
        reflexWait_->stop();
        pendingReflexes_.clear();
        reflexWaiting_ = false;
        valuesWaiting_ = 0;
        reflexesSaved_ = reflexesFailed_ = 0;
        exportRolePages_.clear();
        pageWait_->stop();
        picksWaiting_.clear();
        pendingPages_.clear();
        pagesSaved_.clear();
        pagesFailed_.clear();
        pageWaiting_ = false;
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
    importedRoles_ = obj["roles"].toObject();
    importedChannels_ = channels;
    importedCategories_ = obj["categories"].toObject();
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
    // Templates carry no question and answer mode: a forum starts as a plain one.
    send(MAGIC_FORUM_SETTINGS_SAVE, QJsonObject{ {"channelId", next.channelId}, {"content", sealed}, {"tagIds", ids}, {"qa", false} });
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
    emit forumsSettled(saved_, failed_);

    // Busy until its Roles pages and reflexes are in too: another import meanwhile would take their answers.
    if (!importRolesPages() && !importReflexes()) busy_ = false;
}

bool TemplateImportController::importRolesPages() {
    // The template's role references, as the server named what it made of them.
    QHash<QString, QString> roles;
    for (int i = 0; i < draft_.roles.size(); ++i) {
        const QString id = importedRoles_.value(templates::roleRef(i)).toString();
        if (!id.isEmpty() && !draft_.roles[i].nativeRef.isEmpty()) roles.insert(draft_.roles[i].nativeRef, id);
    }

    pendingPages_.clear();
    pagesSaved_.clear();
    pagesFailed_.clear();
    for (int i = 0; i < draft_.items.size(); ++i) {
        const templates::DraftItem& item = draft_.items[i];
        if (item.type != synapsys::model::ChannelType::Roles || item.rolesPage.isEmpty()) continue;
        const QString id = importedChannels_.value(templates::itemRef(draft_, i)).toString();
        if (id.isEmpty()) continue;

        // Only roles members will be able to pick: the server refuses a page offering any other.
        const QJsonObject page = templates::rolesPageFor(item.rolesPage, [&](const QString& ref) {
            for (const templates::DraftRole& role : std::as_const(draft_.roles))
                if (role.nativeRef == ref && role.include && role.selfAssignable) return roles.value(ref);
            return QString();
        });
        if (page.isEmpty()) pagesFailed_ << item.name;
        else pendingPages_.append({ id, item.name, page });
    }
    if (pendingPages_.isEmpty() && pagesFailed_.isEmpty()) return false;

    // A page offers only roles members may pick, so those the template lets members pick become so first: the
    // owner saw them in the preview, and the server allows it only for roles with everyday permissions.
    picksWaiting_.clear();
    for (int i = 0; i < draft_.roles.size(); ++i) {
        const templates::DraftRole& role = draft_.roles[i];
        const QString id = roles.value(role.nativeRef);
        if (!role.include || !role.selfAssignable || id.isEmpty()) continue;
        picksWaiting_.insert(id);
        send(MAGIC_ROLE_MANAGE, QJsonObject{ {"action", "update"}, {"roleId", id}, {"selfAssignable", true} });
    }

    if (picksWaiting_.isEmpty() || !socketManager_->isConnected()) {
        picksWaiting_.clear();
        saveNextRolesPage();
    } else {
        pageWait_->start();
    }
    return true;
}

void TemplateImportController::saveNextRolesPage() {
    if (pageWaiting_) return;
    if (pendingPages_.isEmpty() || !socketManager_->isConnected()) {
        for (const PendingPage& p : std::as_const(pendingPages_)) pagesFailed_ << p.name;
        pendingPages_.clear();
        finishRolesPages();
        return;
    }

    QJsonObject request = pendingPages_.first().page;
    request["channelId"] = pendingPages_.first().channelId;
    pageWaiting_ = true;
    pageWait_->start();
    send(MAGIC_ROLEMENU_SAVE, request);
}

void TemplateImportController::finishRolesPages() {
    pageWait_->stop();
    emit rolesPagesSettled(pagesSaved_, pagesFailed_);
    pagesSaved_.clear();
    pagesFailed_.clear();
    if (!importReflexes()) busy_ = false;
}

bool TemplateImportController::importReflexes() {
    if (!reflexes_ || draft_.reflexes.isEmpty()) return false;

    // The template's references, as the server named what it made of them.
    QHash<QString, QString> roles{ { tmpl::everyoneRef(), QString::number(synapsys::model::kEveryoneRoleId) } };
    for (int i = 0; i < draft_.roles.size(); ++i) {
        const QString id = importedRoles_.value(templates::roleRef(i)).toString();
        if (!id.isEmpty() && !draft_.roles[i].nativeRef.isEmpty()) roles.insert(draft_.roles[i].nativeRef, id);
    }
    QHash<QString, QString> channels;
    for (int i = 0; i < draft_.items.size(); ++i) {
        // A category too: a Create channel step names where it makes its channels.
        const QString ref = templates::itemRef(draft_, i);
        const QString id = (draft_.items[i].isCategory() ? importedCategories_ : importedChannels_).value(ref).toString();
        if (!id.isEmpty() && !draft_.items[i].nativeRef.isEmpty()) channels.insert(draft_.items[i].nativeRef, id);
    }

    // One that would come out naming everyone or everywhere, where it named a few, stays behind.
    pendingReflexes_.clear();
    reflexesSaved_ = reflexesFailed_ = 0;
    for (const QJsonObject& definition : std::as_const(draft_.reflexes)) {
        const auto mapped = templates::remapReflex(definition, [&](const QString& ref) { return roles.value(ref); },
                                                   [&](const QString& ref) { return channels.value(ref); });
        if (mapped) pendingReflexes_.append(*mapped);
        else ++reflexesFailed_;
    }

    // The saved values first, so the reflexes that use them can be saved; those there already are refused, which is fine.
    valuesWaiting_ = 0;
    for (const QJsonValue& v : std::as_const(draft_.values)) {
        QJsonObject value = v.toObject();
        value.remove("id");
        reflexes_->saveValue(value, QStringLiteral("import"));
        ++valuesWaiting_;
    }
    if (valuesWaiting_ > 0) reflexWait_->start();
    else saveNextReflex();
    return true;
}

void TemplateImportController::saveNextReflex() {
    if (!reflexes_ || pendingReflexes_.isEmpty()) {
        finishReflexes();
        return;
    }

    // Switched off: whoever imports looks each one over and switches it on, the server checking it as theirs and
    // asking then what it would let anyone do.
    const QJsonObject definition = pendingReflexes_.takeFirst();
    reflexWaiting_ = true;
    reflexWait_->start();
    reflexes_->save(QString(), definition, false, QString(), false, QStringLiteral("import"));
}

void TemplateImportController::finishReflexes() {
    reflexWait_->stop();
    busy_ = false;
    if (reflexesSaved_ + reflexesFailed_ == 0) return;
    emit reflexesImported(reflexesSaved_, reflexesFailed_);
    reflexesSaved_ = reflexesFailed_ = 0;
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
    exportRolePages_.clear();
    exportPhase_ = ExportPhase::Forums;

    // A forum's guidelines and tags are sealed on the server: asked for, then unsealed.
    for (const auto& category : std::as_const(exportShape_.categories))
        for (const auto& channel : category.channels) {
            if (channel.type == synapsys::model::ChannelType::Forum && messageController_->hasChannelKey(QString::number(channel.id)))
                exportForums_ << QString::number(channel.id);
            if (channel.type == synapsys::model::ChannelType::Roles) exportRolePages_ << QString::number(channel.id);
        }

    if ((exportForums_.isEmpty() && exportRolePages_.isEmpty()) || !socketManager_->isConnected()) {
        finishExport();
        return;
    }

    for (const QString& id : std::as_const(exportForums_)) send(MAGIC_FORUM_SETTINGS_GET, QJsonObject{ {"channelId", id} });
    for (const QString& id : std::as_const(exportRolePages_)) send(MAGIC_ROLEMENU_GET, QJsonObject{ {"channelId", id} });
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

    if (exportForums_.isEmpty() && exportRolePages_.isEmpty()) finishExport();
}

void TemplateImportController::setReflexController(ReflexController* reflexes) {
    reflexes_ = reflexes;
    if (!reflexes_) return;

    // On export: the saved values, the list, then each reflex whole.
    connect(reflexes_, &ReflexController::valuesReceived, this, [this](const QJsonArray& values, int) {
        if (exportPath_.isEmpty() || exportPhase_ != ExportPhase::Reflexes) return;
        QJsonArray kept;
        for (const QJsonValue& v : values) {
            const QJsonObject o = v.toObject();
            QJsonObject value{ {"key", o.value("key")}, {"kind", o.value("kind")}, {"scope", o.value("scope")} };
            for (const char* k : { "min", "max", "start" })
                if (o.contains(QLatin1String(k))) value[QLatin1String(k)] = o.value(QLatin1String(k));
            kept.append(value);
        }
        exportShape_.values = kept;
    });
    connect(reflexes_, &ReflexController::listReceived, this, [this](const QJsonArray& list, bool, int) {
        if (exportPath_.isEmpty() || exportPhase_ != ExportPhase::Reflexes || !exportListAsked_) return;
        exportListAsked_ = false;
        for (const QJsonValue& v : list) {
            const QString id = v.toObject().value("id").toString();
            if (!id.isEmpty() && exportReflexIds_.size() < templates::kMaxTemplateReflexes) exportReflexIds_ << id;
        }
        if (exportReflexIds_.isEmpty()) {
            writeExport();
            return;
        }
        for (const QString& id : std::as_const(exportReflexIds_)) reflexes_->requestReflex(id);
    });
    connect(reflexes_, &ReflexController::reflexReceived, this, [this](const QString& id, const QJsonObject& definition, const QJsonObject&) {
        if (exportPath_.isEmpty() || !exportReflexIds_.contains(id)) return;
        exportReflexIds_.removeAll(id);
        exportShape_.reflexes.append(definition);
        if (exportReflexIds_.isEmpty()) writeExport();
    });

    // On import: each answer, in order.
    connect(reflexes_, &ReflexController::valueAnswered, this, [this](const QString& what, const QString&, const QJsonObject& details) {
        if (valuesWaiting_ <= 0 || what != QLatin1String("save") || details.value("ref").toString() != QLatin1String("import")) return;
        if (--valuesWaiting_ == 0) {
            reflexWait_->stop();
            saveNextReflex();
        }
    });
    connect(reflexes_, &ReflexController::saved, this, [this](const QString&, const QString& ref) {
        if (!reflexWaiting_ || ref != QLatin1String("import")) return;
        reflexWaiting_ = false;
        ++reflexesSaved_;
        saveNextReflex();
    });
    connect(reflexes_, &ReflexController::saveFailed, this, [this](const QString&, const QJsonObject&, const QString& ref) {
        if (!reflexWaiting_ || ref != QLatin1String("import")) return;
        reflexWaiting_ = false;
        ++reflexesFailed_;
        saveNextReflex();
    });
}

void TemplateImportController::finishExport() {
    // The forums are in: the reflexes next, where there is someone to ask.
    exportWait_->stop();
    if (exportPath_.isEmpty()) return;
    if (exportPhase_ == ExportPhase::Forums && reflexes_ && socketManager_->isConnected()) {
        exportPhase_ = ExportPhase::Reflexes;
        exportReflexIds_.clear();
        exportListAsked_ = true;
        reflexes_->requestValues();
        reflexes_->requestList();
        exportWait_->start();
        return;
    }
    writeExport();
}

void TemplateImportController::writeExport() {
    exportWait_->stop();
    exportPhase_ = ExportPhase::Forums;
    exportReflexIds_.clear();
    exportListAsked_ = false;
    if (exportPath_.isEmpty()) return;
    const QString path = exportPath_;
    exportPath_.clear();
    exportForums_.clear();
    exportRolePages_.clear();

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
