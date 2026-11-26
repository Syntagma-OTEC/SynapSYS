#include "RulesController.h"

#include "src/controllers/chat/MessageController.h"
#include "src/controllers/core/UiController.h"
#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/chat/ChannelBar.h"
#include "src/ui/base/panels/SidePanel.h"
#include "src/ui/channels/rules/RulesEditorDialog.h"
#include "src/ui/channels/rules/RulesView.h"
#include "src/ui/sidebar/ChannelTreeRoles.h"
#include "src/ui/chat/UiMessageModel.h"
#include "src/ui/people/UsersTreeModel.h"
#include "src/ui/pages/chat/ChatPage.h"
#include "src/ui/shell/Overlay.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/prefs/DateTimeFormat.h"
#include "src/shared/NCCrypt.h"
#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QPushButton>
#include <QStandardItemModel>
#include <QVBoxLayout>

namespace synapsys::controller {

namespace rules = synapsys::model::rules;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("RulesController", key); }

    /** @brief Whose the channel bar's action button is, while it is this controller's. */

    QLabel* plainLabel(const QString& words, const char* objectName, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }
}

RulesController::RulesController(const ControllerContext& context, QObject* parent)
    : ChannelTypeController(context, model::ChannelType::Rules, "rules", parent) {
    panel_ = new SidePanel(context_.page);
    context_.page->addSidePanel(panel_);
}

void RulesController::connectSignals() {
    // After the channel is open and its bar says so.
    watchPlace();
    // Every login, a reconnect too, asks afresh: nothing said while away arrived.
    connect(context_.messages, &MessageController::loginSuccessful, this, [this] { askedFor_ = 0; });
    connect(context_.session, &session::ClientSession::cleared, this, [this] {
        words_ = rules::RulesText{};
        shownVersion_ = 0;
        if (context_.page->sidePanel() == panel_) context_.page->setSidePanel(nullptr);
    });

    connect(context_.page->channelBar()->actionButton(), &QPushButton::clicked, this, [this] {
        if (ChannelBar::owns(context_.page->channelBar()->actionButton(), owner())) edit();
    });
    connect(context_.page->rulesView(), &RulesView::agreeRequested, this, &RulesController::agree);

    // Where the rules stand: with the login, and whenever they change.
    connect(context_.messages, &MessageController::rulesStateReceived, this, [this](const QJsonObject& state) {
        session::ClientSession::RulesState next = context_.session->rules();
        next.channel = state["channelId"].toString().toULongLong();
        next.version = std::max(0, state["version"].toInt());
        next.required = std::clamp(state["requiredVersion"].toInt(), 0, next.version);
        if (state.contains(QStringLiteral("agreedVersion"))) next.agreed = std::max(0, state["agreedVersion"].toInt());

        context_.session->setRules(next);
        if (isOpen()) context_.send(MAGIC_RULES_GET, {});
    });
    connect(context_.messages, &MessageController::rulesReceived, this, &RulesController::showRules);
    connect(context_.messages, &MessageController::rulesMissing, this, [this] {
        if (!isOpen()) return;

        if (context_.page->sidePanel() == panel_) context_.page->setSidePanel(nullptr);
        context_.page->rulesView()->setEmpty(context_.session->canIn(context_.session->currentChannelId(), model::ManageChannels));
    });
    connect(context_.messages, &MessageController::rulesSaved, this, [this](bool ok, const QString& error) {
        if (!ok) {
            context_.prompts->warn(text("messageBox.rulesFailed.title"), error);
            return;
        }

        if (isOpen()) context_.send(MAGIC_RULES_GET, {});
    });
    connect(context_.messages, &MessageController::rulesAgreed, this, [this](bool ok, int version, const QString& error) {
        if (!ok) {
            context_.prompts->warn(text("messageBox.rulesFailed.title"), error);
            if (isOpen()) context_.send(MAGIC_RULES_GET, {});
            return;
        }

        session::ClientSession::RulesState next = context_.session->rules();
        next.agreed = std::max(next.agreed, version);
        context_.session->setRules(next);
        if (isOpen()) context_.send(MAGIC_RULES_GET, {});
    });
}

void RulesController::openRules() {
    const quint64 channel = context_.session->rules().channel;
    if (channel == 0) return;

    // As a click on it in the tree would.
    QStandardItemModel* channels = context_.ui->getChannelModel();
    for (int cat = 0; cat < channels->rowCount(); ++cat)
        for (int r = 0; r < channels->item(cat)->rowCount(); ++r)
            if (channels->item(cat)->child(r)->data(PersistentIdRole).toString() == QString::number(channel)) {
                context_.page->form()->channelTree->setCurrentIndex(channels->item(cat)->child(r)->index());
                return;
            }
}

void RulesController::placeLeft() {
    askedFor_ = 0;
    if (context_.page->sidePanel() == panel_) context_.page->setSidePanel(nullptr);
}

void RulesController::placeChanged() {
    QPushButton* action = context_.page->channelBar()->actionButton();

    // Those who manage the channel write the rules; the server gives them that, rules or no rules.
    const bool mayEdit = context_.session->canIn(context_.session->currentChannelId(), model::ManageChannels);
    context_.page->channelBar()->showButton(action, u"edit", text("button.editRules"), owner(), mayEdit);

    // Asked once per opening; a change to them is told, and asked for then.
    if (askedFor_ == context_.session->currentChannelId()) return;
    askedFor_ = context_.session->currentChannelId();

    if (shownVersion_ == 0) context_.page->rulesView()->setLoading();
    context_.send(MAGIC_RULES_GET, {});
}

void RulesController::showRules(const QJsonObject& r) {
    if (!isOpen() || r["channelId"].toString() != QString::number(context_.session->currentChannelId())) return;

    const QString channel = r["channelId"].toString();
    const int version = std::max(0, r["version"].toInt());

    session::ClientSession::RulesState state = context_.session->rules();
    state.channel = channel.toULongLong();
    state.version = version;
    state.required = std::clamp(r["requiredVersion"].toInt(), 0, version);
    state.agreed = std::max(0, r["agreedVersion"].toInt());
    context_.session->setRules(state);

    const bool mayEdit = context_.session->canIn(context_.session->currentChannelId(), model::ManageChannels);
    UiMessageModel* names = context_.ui->getMessageModel();

    // The words, opened with the channel's key.
    words_ = rules::RulesText{};
    if (version > 0 && context_.messages->hasChannelKey(channel)) {
        try {
            const QString plain = QString::fromStdString(
                NCCrypt(context_.messages->getChannelKey(channel)).msgDecrypt(r["content"].toString().toStdString()));
            words_ = rules::RulesText::fromJson(QJsonDocument::fromJson(plain.toUtf8()).object());
        } catch (const std::exception&) {
            words_.title = QCoreApplication::translate("MessageController", "label.undecodableMessage");
        }
    }

    shownVersion_ = version;
    RulesView* view = context_.page->rulesView();
    if (version == 0) {
        view->setEmpty(mayEdit);
    } else {
        view->setRules(words_, version, names->nameForUserId(r["updatedBy"].toString().toULongLong()),
                       QDateTime::fromString(r["updatedAt"].toString(), Qt::ISODateWithMs));
        if (r["mustAgree"].toBool()) view->setAgreement(RulesView::Agreement::Needed);
        else if (state.agreed > 0) view->setAgreement(RulesView::Agreement::Agreed, state.agreed);
        else view->setAgreement(RulesView::Agreement::None);
    }

    // Beside them: how many have agreed, and how they came to be. Nothing to say before there are any;
    // the members are there instead.
    panel_->clear();
    panel_->setTitle(text("label.panelRulesTitle"));
    if (version == 0) {
        if (context_.page->sidePanel() == panel_) context_.page->setSidePanel(nullptr);
        return;
    }

    context_.page->setSidePanel(panel_);

    int members = 0;
    const UsersTreeModel* roster = context_.ui->getUsersTreeModel();
    for (int group = 0; group < roster->rowCount(); ++group) members += roster->rowCount(roster->index(group, 0));

    // How many have agreed, and how the rules came to be: a tab each.
    panel_->addTab(text("tab.rulesAgreed"));
    QVBoxLayout* agreed = panel_->addSection(QString());
    agreed->addWidget(plainLabel(state.required > 0 ? text("label.rulesAgreedCount").arg(r["agreed"].toInt()).arg(members)
                                                    : text("label.rulesNoAgreement"),
                                 "sidePanelText", panel_));

    panel_->addTab(text("tab.rulesChanges"));
    QVBoxLayout* history = panel_->addSection(QString());
    const QJsonArray changes = r["history"].toArray();
    for (int i = static_cast<int>(changes.size()) - 1; i >= 0; --i) {
        const QJsonObject c = changes[i].toObject();
        auto* line = plainLabel(text("label.rulesChange").arg(c["version"].toInt())
                                    .arg(names->nameForUserId(c["by"].toString().toULongLong()),
                                         DateTimeFormat::instance().messageTimestamp(
                                             QDateTime::fromString(c["at"].toString(), Qt::ISODateWithMs).toLocalTime())),
                                "sidePanelText", panel_);
        history->addWidget(line);
        history->addWidget(plainLabel(c["reagree"].toBool() ? text("label.rulesAskedAgain") : text("label.rulesMinorChange"),
                                      "sidePanelMuted", panel_));
    }
}

void RulesController::edit() {
    if (!isOpen() || !context_.session->canIn(context_.session->currentChannelId(), model::ManageChannels)) return;

    const QString channel = QString::number(context_.session->currentChannelId());
    auto* dialog = new RulesEditorDialog(words_);
    connect(dialog, &QDialog::accepted, this, [this, dialog, channel] {
        if (!context_.messages->hasChannelKey(channel)) return;

        const QString plain = QString::fromUtf8(QJsonDocument(dialog->words().toJson()).toJson(QJsonDocument::Compact));
        const QString sealed = QString::fromStdString(NCCrypt(context_.messages->getChannelKey(channel)).msgEncrypt(plain.toStdString()));

        if (sealed.size() > rules::kMaxContentChars) {
            context_.prompts->warn(text("messageBox.rulesFailed.title"), text("messageBox.rulesTooLong.body"));
            return;
        }

        context_.send(MAGIC_RULES_SAVE, QJsonObject{ {"channelId", channel}, {"content", sealed}, {"reagree", dialog->askAgain()} });
    });

    synapsys::ui::Overlay::open(dialog, context_.page->window());
}

void RulesController::agree() {
    if (!isOpen() || shownVersion_ <= 0) return;
    context_.send(MAGIC_RULES_AGREE, QJsonObject{ {"version", shownVersion_} });
}

}
