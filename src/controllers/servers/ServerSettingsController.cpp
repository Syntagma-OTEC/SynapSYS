#include "ServerSettingsController.h"

#include <algorithm>

#include <QDialog>
#include <QJsonDocument>
#include <QStandardItem>

#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/controllers/chat/MessageController.h"
#include "src/controllers/core/UiController.h"
#include "src/controllers/servers/TemplateImportController.h"
#include "src/controllers/reflex/ReflexController.h"
#include "src/ui/chat/UiMessageModel.h"
#include "src/ui/people/UsersTreeModel.h"
#include "src/ui/pages/settings/server/ServerSettingsPage.h"
#include "src/ui/pages/settings/server/AuditLogSection.h"
#include "src/ui/pages/settings/server/ExpressionsSection.h"
#include "src/ui/pages/settings/server/InvitesSection.h"
#include "src/ui/pages/settings/server/LimitsSection.h"
#include "src/ui/pages/settings/server/PlexusSection.h"
#include "src/ui/pages/settings/server/ServerProfileSection.h"
#include "src/ui/pages/settings/server/TemplateSection.h"
#include "src/ui/pages/settings/server/reflexes/ReflexesSection.h"

namespace synapsys::controller {

ServerSettingsController::ServerSettingsController(network::SocketManager* socket, MessageController* messages,
                                                   session::ClientSession* session, UiController* ui,
                                                   TemplateImportController* templates, ReflexController* reflexes,
                                                   QObject* parent)
    : QObject(parent), socket_(socket), messages_(messages), session_(session), ui_(ui), templates_(templates), reflexes_(reflexes) {}

void ServerSettingsController::sendUserAction(const QString& action, quint64 userId, const QString& roleId) {
    QJsonObject obj{ {"action", action}, {"userId", QString::number(userId)} };
    if (!roleId.isEmpty()) obj["roleId"] = roleId;
    socket_->sendRequest(MAGIC_USER_MGMT_ACTION, obj);
}

void ServerSettingsController::wire(ServerSettingsPage* page) {
    // The page's requests: straight passthrough, no branching to do.
    const auto send = [socket = socket_](quint32 magic, const QJsonObject& body) { socket->sendRequest(magic, body); };
    const auto sendSealed = [socket = socket_](quint32 magic, const QJsonObject& body) {
        socket->sendSecureRequest(magic, QJsonDocument(body).toJson(QJsonDocument::Compact));
    };
    connect(page, &ServerSettingsPage::requestUserAction, this, &ServerSettingsController::sendUserAction);
    connect(page, &ServerSettingsPage::requestTimeout, page, [send](quint64 userId, int seconds, const QString& reason) {
        QJsonObject obj{ {"action", QStringLiteral("timeout")}, {"userId", QString::number(userId)}, {"seconds", seconds} };
        if (!reason.isEmpty()) obj["reason"] = reason;
        send(MAGIC_USER_MGMT_ACTION, obj);
    });
    connect(page, &ServerSettingsPage::requestRoleManage, page, [send](const QJsonObject& body) { send(MAGIC_ROLE_MANAGE, body); });
    connect(page, &ServerSettingsPage::requestInvite, page, [send](int hours) { send(MAGIC_INVITE_CREATE, { {"hours", hours} }); });
    connect(page, &ServerSettingsPage::requestInvitePause, page, [send](int minutes) {
        send(MAGIC_INVITE_PAUSE, { {"action", QStringLiteral("pause")}, {"minutes", minutes} });
    });
    connect(page, &ServerSettingsPage::requestInviteResume, page, [send] { send(MAGIC_INVITE_PAUSE, { {"action", QStringLiteral("resume")} }); });
    connect(page, &ServerSettingsPage::requestInvitePauseState, page, [send] { send(MAGIC_INVITE_PAUSE_GET, {}); });
    connect(page, &ServerSettingsPage::requestInviteList, page, [send] { send(MAGIC_INVITE_LIST, {}); });
    connect(page, &ServerSettingsPage::requestInviteRevoke, page, [send](const QString& code) { send(MAGIC_INVITE_REVOKE, { {"code", code} }); });
    connect(page, &ServerSettingsPage::requestAuditLog, page, [send](const QJsonObject& query) { send(MAGIC_AUDIT_LOG_REQUEST, query); });
    connect(page, &ServerSettingsPage::requestPlexus, socket_, &network::SocketManager::sendPlexusRequest);
    connect(page, &ServerSettingsPage::requestHub, socket_, &network::SocketManager::sendHubRequest);
    connect(page, &ServerSettingsPage::requestSettings, page, [sendSealed] { sendSealed(MAGIC_SETTINGS_REQUEST, {}); });
    connect(page, &ServerSettingsPage::requestSettingUpdate, page, [sendSealed](const QString& name, int value) {
        sendSealed(MAGIC_SETTINGS_UPDATE, { {"name", name}, {"value", value} });
    });
    connect(page, &ServerSettingsPage::requestServerProfileSave, page, [sendSealed](const QJsonObject& changes) {
        sendSealed(MAGIC_SERVER_PROFILE_UPDATE, changes);
    });
    connect(page, &ServerSettingsPage::requestExpressionAdd, page, [sendSealed](const QString& kind, const QString& name, const QString& image) {
        sendSealed(MAGIC_EXPRESSION_ADD, { {"kind", kind}, {"name", name}, {"image", image} });
    });
    connect(page, &ServerSettingsPage::requestExpressionRename, page, [sendSealed](quint64 id, const QString& name) {
        sendSealed(MAGIC_EXPRESSION_RENAME, { {"id", QString::number(id)}, {"name", name} });
    });
    connect(page, &ServerSettingsPage::requestExpressionDelete, page, [sendSealed](quint64 id) {
        sendSealed(MAGIC_EXPRESSION_DELETE, { {"id", QString::number(id)} });
    });

    // The server's answers, to the sections while the page is open.
    InvitesSection* invites = page->invites();
    connect(messages_, &MessageController::inviteCreated, invites, &InvitesSection::onInviteCreated);
    connect(messages_, &MessageController::inviteCreateFailed, invites, &InvitesSection::onInviteFailed);
    connect(messages_, &MessageController::invitePauseReceived, invites, &InvitesSection::setPause);
    connect(messages_, &MessageController::invitePauseFailed, invites, &InvitesSection::onPauseFailed);
    connect(messages_, &MessageController::inviteRevokeFailed, invites, &InvitesSection::onRevokeFailed);
    connect(messages_, &MessageController::invitesReceived, invites, [this, invites](const QJsonArray& list) {
        invites->setOwnUserId(session_->user().userId());
        invites->setInvites(list);
    });
    connect(messages_, &MessageController::auditLogReceived, page->auditLog(), &AuditLogSection::onPage);
    connect(messages_, &MessageController::plexusFrame, page->plexus(), &PlexusSection::onFrame);
    connect(messages_, &MessageController::serverSettingsReceived, page->limits(), &LimitsSection::onSettings);
    connect(messages_, &MessageController::serverSettingRefused, page->limits(), &LimitsSection::onRefused);
    connect(messages_, &MessageController::serverProfileSaved, page->profile(), &ServerProfileSection::onSaved);
    connect(messages_, &MessageController::serverProfileRefused, page->profile(), &ServerProfileSection::onRefused);
    connect(messages_, &MessageController::expressionAnswered, page->expressions(), &ExpressionsSection::onAnswer);

    const auto nameOf = [this](quint64 id) { return ui_->getMessageModel()->context()->nameForUserId(id); };
    invites->setMemberNames(nameOf);
    page->expressions()->setUploaderNames(nameOf);

    // The Template section talks to its controller; both ends go with the page.
    TemplateSection* templates = page->templates();
    connect(templates, &TemplateSection::requestState, templates_, &TemplateImportController::requestState);
    connect(templates, &TemplateSection::requestImport, templates_, &TemplateImportController::importPlan);
    connect(templates_, &TemplateImportController::stateReceived, templates, &TemplateSection::onState);
    connect(templates_, &TemplateImportController::importFailed, templates, &TemplateSection::onImportFailed);
    connect(templates_, &TemplateImportController::imported, templates, &TemplateSection::onImported);
    connect(templates_, &TemplateImportController::forumsSettled, templates, &TemplateSection::onForumsSettled);
    connect(templates_, &TemplateImportController::rolesPagesSettled, templates, &TemplateSection::onRolesPagesSettled);
    connect(templates_, &TemplateImportController::reflexesImported, templates, &TemplateSection::onReflexesImported);
    connect(templates, &TemplateSection::requestExport, templates_, &TemplateImportController::exportTemplate);
    connect(templates_, &TemplateImportController::exported, templates, &TemplateSection::onExported);
    connect(templates_, &TemplateImportController::exportFailed, templates, &TemplateSection::onExportFailed);

    // The Reflexes section likewise: requests to its controller, answers back while the page is open.
    ReflexesSection* reflexes = page->reflexes();
    reflexes->setMemberNames(nameOf);
    reflexes->setController(reflexes_);

    // Members to test as and to look up in saved values: everyone in the roster but the banned, by name.
    reflexes->setMemberList([this] {
        const UsersTreeModel* roster = ui_->getUsersTreeModel();
        QVector<QPair<QString, QString>> out;
        for (int g = 0; g < roster->rowCount(); ++g) {
            const QStandardItem* group = roster->item(g);
            for (int r = 0; group && r < group->rowCount(); ++r) {
                const QStandardItem* user = group->child(r);
                if (user->data(UsersTreeModel::StatusRole).toInt() == int(synapsys::model::Shown::Banned)) continue;
                out.append({ user->data(UsersTreeModel::ShownNameRole).toString(),
                             QString::number(user->data(UsersTreeModel::UserIdRole).toULongLong()) });
            }
        }
        std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first.localeAwareCompare(b.first) < 0; });
        return out;
    });
    connect(reflexes, &ReflexesSection::requestList, reflexes_, &ReflexController::requestList);
    connect(reflexes, &ReflexesSection::requestReflex, reflexes_, &ReflexController::requestReflex);
    connect(reflexes, &ReflexesSection::requestSave, reflexes_,
            [this](const QString& id, const QJsonObject& definition, bool enabled, const QString& picture, bool confirmEveryone) {
                reflexes_->save(id, definition, enabled, picture, confirmEveryone, QStringLiteral("editor"));
            });
    connect(reflexes, &ReflexesSection::requestRemove, reflexes_, &ReflexController::remove);
    connect(reflexes, &ReflexesSection::requestEnable, reflexes_, &ReflexController::setEnabled);
    connect(reflexes, &ReflexesSection::requestPauseAll, reflexes_, &ReflexController::setPausedAll);
    connect(reflexes_, &ReflexController::listReceived, reflexes, &ReflexesSection::onList);
    connect(reflexes_, &ReflexController::reflexReceived, reflexes, &ReflexesSection::onReflex);
    connect(reflexes_, &ReflexController::reflexFailed, reflexes, &ReflexesSection::onReflexFailed);
    connect(reflexes_, &ReflexController::saved, reflexes, &ReflexesSection::onSaved);
    connect(reflexes_, &ReflexController::saveFailed, reflexes, &ReflexesSection::onSaveFailed);
    connect(reflexes_, &ReflexController::removed, reflexes, &ReflexesSection::onRemoved);
    connect(reflexes_, &ReflexController::actionFailed, reflexes, &ReflexesSection::onActionFailed);
    connect(reflexes_, &ReflexController::enableRefused, reflexes, &ReflexesSection::onEnableRefused);
}

}
