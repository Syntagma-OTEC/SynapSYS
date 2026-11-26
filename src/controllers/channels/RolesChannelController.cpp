#include "RolesChannelController.h"

#include "src/controllers/chat/MessageController.h"
#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/chat/ChannelBar.h"
#include "src/ui/channels/roles/RolesEditorDialog.h"
#include "src/ui/pages/chat/ChatPage.h"
#include "src/ui/shell/Overlay.h"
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
}

RolesChannelController::RolesChannelController(const ControllerContext& context, QObject* parent)
    : ChannelTypeController(context, model::ChannelType::Roles, "roles", parent) {
}

void RolesChannelController::connectSignals() {
    // After the channel is open and its bar says so.
    watchPlace();
    connect(context_.messages, &MessageController::loginSuccessful, this, [this] { askedFor_ = 0; });
    connect(context_.session, &session::ClientSession::cleared, this, [this] {
        shownPage_ = {};
        counts_.clear();
        askedFor_ = 0;
        savesWaiting_ = 0;
    });

    // What is held, and what the roles are called and allow, as the server says.
    connect(context_.session, &session::ClientSession::userChanged, this, [this] {
        if (isOpen()) context_.page->rolesView()->setHeld(held());
    });
    connect(context_.session, &session::ClientSession::rolesChanged, this, [this] {
        // A role renamed or recoloured shows at once; one that may no longer be picked, once the page is asked again.
        if (!isOpen()) return;
        render();
        context_.send(MAGIC_ROLEMENU_GET, { {"channelId", QString::number(context_.session->currentChannelId())} });
    });

    connect(context_.page->channelBar()->actionButton(), &QPushButton::clicked, this, [this] {
        if (ChannelBar::owns(context_.page->channelBar()->actionButton(), owner())) edit();
    });

    connect(context_.page->rolesView(), &RolesView::pickRequested, this, [this](quint64 roleId, bool on) {
        if (!isOpen()) return;
        context_.page->rolesView()->setWaiting(true);
        context_.send(MAGIC_ROLEMENU_PICK, { {"channelId", QString::number(context_.session->currentChannelId())}, {"roleId", QString::number(roleId)},
                                    {"on", on} });
    });

    connect(context_.messages, &MessageController::rolesPageReceived, this, [this](bool ok, const QJsonObject& page) {
        if (!isOpen()) return;

        // An error answer can carry no channel (a limit, a budget): it is taken for the one that is open.
        const bool named = page.contains(QStringLiteral("channelId"));
        if ((ok || named) && page["channelId"].toString() != QString::number(context_.session->currentChannelId())) return;
        if (!ok) {
            shownPage_ = {};
            context_.page->rolesView()->setPage(QString(), QString(), {}, {}, {}, false, RolesView::Held::No);
            updateEditButton();
            return;
        }
        showPage(page);
    });

    connect(context_.messages, &MessageController::rolesPageSaved, this, [this](bool ok, const QString& error) {
        // Only the answers to this page's own saves: a template import saves pages too, and says how they went itself.
        if (savesWaiting_ <= 0) return;
        --savesWaiting_;
        if (!ok) {
            context_.prompts->warn(text("messageBox.rolesFailed.title"), error);
            return;
        }
        if (isOpen()) context_.send(MAGIC_ROLEMENU_GET, { {"channelId", QString::number(context_.session->currentChannelId())} });
    });

    connect(context_.messages, &MessageController::rolePicked, this, [this](bool ok, const QJsonObject& answer, const QString& error) {
        if (!isOpen()) return;
        context_.page->rolesView()->setWaiting(false);
        if (!ok) {
            context_.prompts->warn(text("messageBox.pickFailed.title"), error);
            // What is held now is what the server says; the page as it is now, too.
            context_.page->rolesView()->setHeld(held());
            context_.send(MAGIC_ROLEMENU_GET, { {"channelId", QString::number(context_.session->currentChannelId())} });
            return;
        }

        // Shown at once; the role list the server sends next says the same.
        QSet<quint64> now = held();
        const quint64 role = answer["roleId"].toString().toULongLong();
        if (answer["on"].toBool()) now.insert(role);
        else now.remove(role);
        for (const QJsonValue& v : answer["dropped"].toArray()) now.remove(v.toString().toULongLong());
        context_.page->rolesView()->setHeld(now);
    });

    connect(context_.messages, &MessageController::rolesPageChanged, this, [this](const QJsonObject& change) {
        if (!isOpen() || change["channelId"].toString() != QString::number(context_.session->currentChannelId())) return;

        // New counts after a pick; after a save, the page again.
        if (!change.contains(QStringLiteral("counts"))) {
            context_.send(MAGIC_ROLEMENU_GET, { {"channelId", QString::number(context_.session->currentChannelId())} });
            return;
        }
        QHash<quint64, int> counts;
        const QJsonObject c = change["counts"].toObject();
        for (auto it = c.constBegin(); it != c.constEnd(); ++it) counts.insert(it.key().toULongLong(), it.value().toInt());
        for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) counts_.insert(it.key(), it.value());
        context_.page->rolesView()->setCounts(counts);
    });
}

bool RolesChannelController::mayEdit() const {
    return context_.session->canIn(context_.session->currentChannelId(), model::ManageChannels) && context_.session->can(model::ManageRoles);
}

QSet<quint64> RolesChannelController::held() const {
    const QVector<quint64> roles = context_.session->user().roles();
    return QSet<quint64>(roles.cbegin(), roles.cend());
}

void RolesChannelController::placeLeft() {
    askedFor_ = 0;
}

void RolesChannelController::placeChanged() {
    QPushButton* action = context_.page->channelBar()->actionButton();

    context_.page->channelBar()->showButton(action, u"edit", text("button.editChannel"), owner(), mayEdit() && !shownPage_.isEmpty());

    // Asked once per opening; a change to it is told, and asked for then.
    if (askedFor_ == context_.session->currentChannelId()) return;
    askedFor_ = context_.session->currentChannelId();
    shownPage_ = {};
    action->setVisible(false);
    context_.page->rolesView()->setLoading();
    context_.send(MAGIC_ROLEMENU_GET, { {"channelId", QString::number(askedFor_)} });
}

void RolesChannelController::updateEditButton() {
    QPushButton* action = context_.page->channelBar()->actionButton();
    if (isOpen() && ChannelBar::owns(action, owner())) action->setVisible(mayEdit() && !shownPage_.isEmpty());
}

void RolesChannelController::showPage(const QJsonObject& page) {
    shownPage_ = page;
    updateEditButton();
    counts_.clear();
    const QJsonObject c = page["counts"].toObject();
    for (auto it = c.constBegin(); it != c.constEnd(); ++it) counts_.insert(it.key().toULongLong(), it.value().toInt());
    render();
}

QList<RolesView::Group> RolesChannelController::pageGroups(bool resolved) const {
    QList<RolesView::Group> groups;
    for (const QJsonValue& gv : shownPage_["groups"].toArray()) {
        const QJsonObject go = gv.toObject();
        RolesView::Group g;
        g.name = go["name"].toString();
        g.mode = rm::modeFromKey(go["mode"].toString()).value_or(rm::Mode::Many);
        g.max = go["max"].toInt();
        for (const QJsonValue& rv : go["roles"].toArray()) {
            const QJsonObject ro = rv.toObject();
            const quint64 id = ro["id"].toString().toULongLong();
            if (!resolved) {
                g.roles.append({ id, QString(), 0, ro["about"].toString(), false });
                continue;
            }

            if (const auto role = context_.session->role(id))
                g.roles.append({ role->id, role->name, role->color, ro["about"].toString(), ro["locked"].toBool() });
        }
        groups.append(g);
    }
    return groups;
}

void RolesChannelController::render() {
    if (shownPage_.isEmpty()) return;

    const QList<RolesView::Group> groups = pageGroups(true);

    // Why the reader may look but not pick: the rules first, then a time-out.
    RolesView::Held heldBack = RolesView::Held::No;
    if (!shownPage_["mayPick"].toBool()) heldBack = context_.session->isTimedOut() ? RolesView::Held::TimedOut : RolesView::Held::Rules;

    context_.page->rolesView()->setPage(shownPage_["title"].toString(), shownPage_["description"].toString(), groups, counts_, held(),
                                mayEdit(), heldBack);
}

void RolesChannelController::edit() {
    // Nothing to edit before the page is here: the editor would start empty and save an empty page over it.
    if (!isOpen() || !mayEdit() || shownPage_.isEmpty()) return;

    // What the page has now, and the roles members may pick, highest first.
    const QList<RolesView::Group> groups = pageGroups(false);
    QSet<quint64> onPage;
    for (const RolesView::Group& g : std::as_const(groups))
        for (const RolesView::Role& r : g.roles) onPage.insert(r.id);
    QList<RolesEditorDialog::Choice> choices;
    for (const model::RoleDef& r : context_.session->roles())
        if (!r.divider && !r.isBuiltin() && (r.selfAssignable || onPage.contains(r.id)))
            choices.append({ r.id, r.name, r.color, r.selfAssignable });

    const QString channel = QString::number(context_.session->currentChannelId());
    auto* dialog = new RolesEditorDialog(shownPage_["title"].toString(), shownPage_["description"].toString(), groups, choices);
    connect(dialog, &QDialog::accepted, this, [this, dialog, channel] {
        ++savesWaiting_;
        context_.send(MAGIC_ROLEMENU_SAVE, { {"channelId", channel}, {"title", dialog->title()}, {"description", dialog->description()},
                                    {"groups", dialog->groupsJson()} });
    });
    // It has its own heading, as the board has it.
    synapsys::ui::Overlay::openSelfTitled(dialog, context_.page->window());
}

}
