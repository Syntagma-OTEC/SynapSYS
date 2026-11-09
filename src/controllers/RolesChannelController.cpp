#include "RolesChannelController.h"

#include "src/controllers/MessageController.h"
#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/Roles/RolesEditorDialog.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/prompts/IUserPrompts.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPushButton>

namespace synapsys::controller {

namespace rm = synapsys::model::rolemenu;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("RolesChannelController", key); }

    /** @brief Whose the channel bar's action button is, while it is this controller's. */
    const char* kOwner = "roles";
}

RolesChannelController::RolesChannelController(ChatPage* page, MessageController* messageController,
                                               network::SocketManager* socketManager, session::ClientSession* session,
                                               ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), page_(page), messageController_(messageController), socketManager_(socketManager), session_(session),
      prompts_(prompts) {
    Q_ASSERT(page_ && messageController_ && socketManager_ && session_ && prompts_);
}

void RolesChannelController::connectSignals() {
    // After the channel is open and its bar says so.
    auto later = [this] { QMetaObject::invokeMethod(this, &RolesChannelController::placeChanged, Qt::QueuedConnection); };
    connect(session_, &session::ClientSession::currentChannelChanged, this, later);
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, later);
    connect(session_, &session::ClientSession::permissionsChanged, this, later);
    connect(messageController_, &MessageController::loginSuccessful, this, [this] { askedFor_ = 0; });
    connect(session_, &session::ClientSession::cleared, this, [this] {
        shownPage_ = {};
        counts_.clear();
        askedFor_ = 0;
        savesWaiting_ = 0;
    });

    // What is held, and what the roles are called and allow, as the server says.
    connect(session_, &session::ClientSession::userChanged, this, [this] {
        if (rolesOpen()) page_->rolesView()->setHeld(held());
    });
    connect(session_, &session::ClientSession::rolesChanged, this, [this] {
        // A role renamed or recoloured shows at once; one that may no longer be picked, once the page is asked again.
        if (!rolesOpen()) return;
        render();
        send(MAGIC_ROLEMENU_GET, { {"channelId", QString::number(session_->currentChannelId())} });
    });

    connect(page_->channelBar()->actionButton(), &QPushButton::clicked, this, [this] {
        if (page_->channelBar()->actionButton()->property("owner").toString() == QLatin1String(kOwner)) edit();
    });

    connect(page_->rolesView(), &RolesView::pickRequested, this, [this](quint64 roleId, bool on) {
        if (!rolesOpen()) return;
        page_->rolesView()->setWaiting(true);
        send(MAGIC_ROLEMENU_PICK, { {"channelId", QString::number(session_->currentChannelId())}, {"roleId", QString::number(roleId)},
                                    {"on", on} });
    });

    connect(messageController_, &MessageController::rolesPageReceived, this, [this](bool ok, const QJsonObject& page) {
        if (!rolesOpen()) return;

        // An error answer can carry no channel (a limit, a budget): it is taken for the one that is open.
        const bool named = page.contains(QStringLiteral("channelId"));
        if ((ok || named) && page["channelId"].toString() != QString::number(session_->currentChannelId())) return;
        if (!ok) {
            shownPage_ = {};
            page_->rolesView()->setPage(QString(), QString(), {}, {}, {}, false, RolesView::Held::No);
            updateEditButton();
            return;
        }
        showPage(page);
    });

    connect(messageController_, &MessageController::rolesPageSaved, this, [this](bool ok, const QString& error) {
        // Only the answers to this page's own saves: a template import saves pages too, and says how they went itself.
        if (savesWaiting_ <= 0) return;
        --savesWaiting_;
        if (!ok) {
            prompts_->warn(text("messageBox.rolesFailed.title"), error);
            return;
        }
        if (rolesOpen()) send(MAGIC_ROLEMENU_GET, { {"channelId", QString::number(session_->currentChannelId())} });
    });

    connect(messageController_, &MessageController::rolePicked, this, [this](bool ok, const QJsonObject& answer, const QString& error) {
        if (!rolesOpen()) return;
        page_->rolesView()->setWaiting(false);
        if (!ok) {
            prompts_->warn(text("messageBox.pickFailed.title"), error);
            // What is held now is what the server says; the page as it is now, too.
            page_->rolesView()->setHeld(held());
            send(MAGIC_ROLEMENU_GET, { {"channelId", QString::number(session_->currentChannelId())} });
            return;
        }

        // Shown at once; the role list the server sends next says the same.
        QSet<quint64> now = held();
        const quint64 role = answer["roleId"].toString().toULongLong();
        if (answer["on"].toBool()) now.insert(role);
        else now.remove(role);
        for (const QJsonValue& v : answer["dropped"].toArray()) now.remove(v.toString().toULongLong());
        page_->rolesView()->setHeld(now);
    });

    connect(messageController_, &MessageController::rolesPageChanged, this, [this](const QJsonObject& change) {
        if (!rolesOpen() || change["channelId"].toString() != QString::number(session_->currentChannelId())) return;

        // New counts after a pick; after a save, the page again.
        if (!change.contains(QStringLiteral("counts"))) {
            send(MAGIC_ROLEMENU_GET, { {"channelId", QString::number(session_->currentChannelId())} });
            return;
        }
        QHash<quint64, int> counts;
        const QJsonObject c = change["counts"].toObject();
        for (auto it = c.constBegin(); it != c.constEnd(); ++it) counts.insert(it.key().toULongLong(), it.value().toInt());
        for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) counts_.insert(it.key(), it.value());
        page_->rolesView()->setCounts(counts);
    });
}

bool RolesChannelController::rolesOpen() const {
    return session_->currentDmPeerId().isEmpty() && session_->currentChannelId() != 0
        && session_->channelType(session_->currentChannelId()) == model::ChannelType::Roles;
}

bool RolesChannelController::mayEdit() const {
    return session_->canIn(session_->currentChannelId(), model::ManageChannels) && session_->can(model::ManageRoles);
}

QSet<quint64> RolesChannelController::held() const {
    const QVector<quint64> roles = session_->user().roles();
    return QSet<quint64>(roles.cbegin(), roles.cend());
}

void RolesChannelController::send(quint32 magic, const QJsonObject& request) {
    if (!socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

void RolesChannelController::placeChanged() {
    QPushButton* action = page_->channelBar()->actionButton();
    const bool mine = action->property("owner").toString() == QLatin1String(kOwner);

    if (!rolesOpen()) {
        askedFor_ = 0;
        if (mine) {
            action->hide();
            action->setProperty("owner", QVariant());
        }
        return;
    }

    action->setProperty("owner", QString::fromLatin1(kOwner));
    action->setText(text("button.editChannel"));
    action->setVisible(mayEdit() && !shownPage_.isEmpty());

    // Asked once per opening; a change to it is told, and asked for then.
    if (askedFor_ == session_->currentChannelId()) return;
    askedFor_ = session_->currentChannelId();
    shownPage_ = {};
    action->setVisible(false);
    page_->rolesView()->setLoading();
    send(MAGIC_ROLEMENU_GET, { {"channelId", QString::number(askedFor_)} });
}

void RolesChannelController::updateEditButton() {
    QPushButton* action = page_->channelBar()->actionButton();
    if (rolesOpen() && action->property("owner").toString() == QLatin1String(kOwner)) action->setVisible(mayEdit() && !shownPage_.isEmpty());
}

void RolesChannelController::showPage(const QJsonObject& page) {
    shownPage_ = page;
    updateEditButton();
    counts_.clear();
    const QJsonObject c = page["counts"].toObject();
    for (auto it = c.constBegin(); it != c.constEnd(); ++it) counts_.insert(it.key().toULongLong(), it.value().toInt());
    render();
}

void RolesChannelController::render() {
    if (shownPage_.isEmpty()) return;

    // Each role by the name and colour it has now; one gone since is left out.
    QList<RolesView::Group> groups;
    for (const QJsonValue& gv : shownPage_["groups"].toArray()) {
        const QJsonObject go = gv.toObject();
        RolesView::Group g;
        g.name = go["name"].toString();
        g.mode = rm::modeFromKey(go["mode"].toString()).value_or(rm::Mode::Many);
        g.max = go["max"].toInt();
        for (const QJsonValue& rv : go["roles"].toArray()) {
            const QJsonObject ro = rv.toObject();
            const auto role = session_->role(ro["id"].toString().toULongLong());
            if (!role) continue;
            g.roles.append({ role->id, role->name, role->color, ro["about"].toString(), ro["locked"].toBool() });
        }
        groups.append(g);
    }

    // Why the reader may look but not pick: the rules first, then a time-out.
    RolesView::Held heldBack = RolesView::Held::No;
    if (!shownPage_["mayPick"].toBool()) heldBack = session_->isTimedOut() ? RolesView::Held::TimedOut : RolesView::Held::Rules;

    page_->rolesView()->setPage(shownPage_["title"].toString(), shownPage_["description"].toString(), groups, counts_, held(),
                                mayEdit(), heldBack);
}

void RolesChannelController::edit() {
    // Nothing to edit before the page is here: the editor would start empty and save an empty page over it.
    if (!rolesOpen() || !mayEdit() || shownPage_.isEmpty()) return;

    // What the page has now, and the roles members may pick, highest first.
    QList<RolesView::Group> groups;
    for (const QJsonValue& gv : shownPage_["groups"].toArray()) {
        const QJsonObject go = gv.toObject();
        RolesView::Group g;
        g.name = go["name"].toString();
        g.mode = rm::modeFromKey(go["mode"].toString()).value_or(rm::Mode::Many);
        g.max = go["max"].toInt();
        for (const QJsonValue& rv : go["roles"].toArray())
            g.roles.append({ rv.toObject()["id"].toString().toULongLong(), QString(), 0, rv.toObject()["about"].toString(), false });
        groups.append(g);
    }
    QSet<quint64> onPage;
    for (const RolesView::Group& g : std::as_const(groups))
        for (const RolesView::Role& r : g.roles) onPage.insert(r.id);
    QList<RolesEditorDialog::Choice> choices;
    for (const model::RoleDef& r : session_->roles())
        if (!r.divider && !r.isBuiltin() && (r.selfAssignable || onPage.contains(r.id)))
            choices.append({ r.id, r.name, r.color, r.selfAssignable });

    const QString channel = QString::number(session_->currentChannelId());
    auto* dialog = new RolesEditorDialog(shownPage_["title"].toString(), shownPage_["description"].toString(), groups, choices);
    connect(dialog, &QDialog::accepted, this, [this, dialog, channel] {
        ++savesWaiting_;
        send(MAGIC_ROLEMENU_SAVE, { {"channelId", channel}, {"title", dialog->title()}, {"description", dialog->description()},
                                    {"groups", dialog->groupsJson()} });
    });
    // It has its own heading, as the board has it.
    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, page_->window(), options);
}

}
