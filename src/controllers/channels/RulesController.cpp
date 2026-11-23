#include "RulesController.h"

#include "src/controllers/chat/MessageController.h"
#include "src/controllers/core/UiController.h"
#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/ChannelViews/SidePanel.h"
#include "src/ui/components/elements/Rules/RulesEditorDialog.h"
#include "src/ui/components/elements/Rules/RulesView.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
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
    const char* kOwner = "rules";

    QLabel* plainLabel(const QString& words, const char* objectName, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }
}

RulesController::RulesController(ChatPage* page, UiController* uiController, MessageController* messageController,
                                 network::SocketManager* socketManager, session::ClientSession* session,
                                 ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), page_(page), uiController_(uiController), messageController_(messageController),
      socketManager_(socketManager), session_(session), prompts_(prompts) {
    Q_ASSERT(page_ && uiController_ && messageController_ && socketManager_ && session_ && prompts_);

    panel_ = new SidePanel(page_);
    page_->addSidePanel(panel_);
}

void RulesController::connectSignals() {
    // After the channel is open and its bar says so.
    auto later = [this] { QMetaObject::invokeMethod(this, &RulesController::placeChanged, Qt::QueuedConnection); };
    connect(session_, &session::ClientSession::currentChannelChanged, this, later);
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, later);
    connect(session_, &session::ClientSession::permissionsChanged, this, later);
    // Every login, a reconnect too, asks afresh: nothing said while away arrived.
    connect(messageController_, &MessageController::loginSuccessful, this, [this] { askedFor_ = 0; });
    connect(session_, &session::ClientSession::cleared, this, [this] {
        words_ = rules::RulesText{};
        shownVersion_ = 0;
        if (page_->sidePanel() == panel_) page_->setSidePanel(nullptr);
    });

    connect(page_->channelBar()->actionButton(), &QPushButton::clicked, this, [this] {
        if (page_->channelBar()->actionButton()->property("owner").toString() == QLatin1String(kOwner)) edit();
    });
    connect(page_->rulesView(), &RulesView::agreeRequested, this, &RulesController::agree);

    // Where the rules stand: with the login, and whenever they change.
    connect(messageController_, &MessageController::rulesStateReceived, this, [this](const QJsonObject& state) {
        session::ClientSession::RulesState next = session_->rules();
        next.channel = state["channelId"].toString().toULongLong();
        next.version = std::max(0, state["version"].toInt());
        next.required = std::clamp(state["requiredVersion"].toInt(), 0, next.version);
        if (state.contains(QStringLiteral("agreedVersion"))) next.agreed = std::max(0, state["agreedVersion"].toInt());

        session_->setRules(next);
        if (rulesOpen()) send(MAGIC_RULES_GET, {});
    });
    connect(messageController_, &MessageController::rulesReceived, this, &RulesController::showRules);
    connect(messageController_, &MessageController::rulesMissing, this, [this] {
        if (!rulesOpen()) return;

        if (page_->sidePanel() == panel_) page_->setSidePanel(nullptr);
        page_->rulesView()->setEmpty(session_->canIn(session_->currentChannelId(), model::ManageChannels));
    });
    connect(messageController_, &MessageController::rulesSaved, this, [this](bool ok, const QString& error) {
        if (!ok) {
            prompts_->warn(text("messageBox.rulesFailed.title"), error);
            return;
        }

        if (rulesOpen()) send(MAGIC_RULES_GET, {});
    });
    connect(messageController_, &MessageController::rulesAgreed, this, [this](bool ok, int version, const QString& error) {
        if (!ok) {
            prompts_->warn(text("messageBox.rulesFailed.title"), error);
            if (rulesOpen()) send(MAGIC_RULES_GET, {});
            return;
        }

        session::ClientSession::RulesState next = session_->rules();
        next.agreed = std::max(next.agreed, version);
        session_->setRules(next);
        if (rulesOpen()) send(MAGIC_RULES_GET, {});
    });
}

bool RulesController::rulesOpen() const {
    return session_->currentDmPeerId().isEmpty() && session_->currentChannelId() != 0
        && session_->channelType(session_->currentChannelId()) == model::ChannelType::Rules;
}

void RulesController::send(quint32 magic, const QJsonObject& request) {
    if (!socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

void RulesController::openRules() {
    const quint64 channel = session_->rules().channel;
    if (channel == 0) return;

    // As a click on it in the tree would.
    QStandardItemModel* channels = uiController_->getChannelModel();
    for (int cat = 0; cat < channels->rowCount(); ++cat)
        for (int r = 0; r < channels->item(cat)->rowCount(); ++r)
            if (channels->item(cat)->child(r)->data(PersistentIdRole).toString() == QString::number(channel)) {
                page_->form()->channelTree->setCurrentIndex(channels->item(cat)->child(r)->index());
                return;
            }
}

void RulesController::placeChanged() {
    QPushButton* action = page_->channelBar()->actionButton();
    const bool mine = action->property("owner").toString() == QLatin1String(kOwner);

    if (!rulesOpen()) {
        askedFor_ = 0;
        if (mine) {
            action->hide();
            action->setProperty("owner", QVariant());
        }
        if (page_->sidePanel() == panel_) page_->setSidePanel(nullptr);
        return;
    }

    // Those who manage the channel write the rules; the server gives them that, rules or no rules.
    const bool mayEdit = session_->canIn(session_->currentChannelId(), model::ManageChannels);
    action->setProperty("owner", QString::fromLatin1(kOwner));
    action->setText(text("button.editRules"));
    action->setVisible(mayEdit);

    // Asked once per opening; a change to them is told, and asked for then.
    if (askedFor_ == session_->currentChannelId()) return;
    askedFor_ = session_->currentChannelId();

    if (shownVersion_ == 0) page_->rulesView()->setLoading();
    send(MAGIC_RULES_GET, {});
}

void RulesController::showRules(const QJsonObject& r) {
    if (!rulesOpen() || r["channelId"].toString() != QString::number(session_->currentChannelId())) return;

    const QString channel = r["channelId"].toString();
    const int version = std::max(0, r["version"].toInt());

    session::ClientSession::RulesState state = session_->rules();
    state.channel = channel.toULongLong();
    state.version = version;
    state.required = std::clamp(r["requiredVersion"].toInt(), 0, version);
    state.agreed = std::max(0, r["agreedVersion"].toInt());
    session_->setRules(state);

    const bool mayEdit = session_->canIn(session_->currentChannelId(), model::ManageChannels);
    UiMessageModel* names = uiController_->getMessageModel();

    // The words, opened with the channel's key.
    words_ = rules::RulesText{};
    if (version > 0 && messageController_->hasChannelKey(channel)) {
        try {
            const QString plain = QString::fromStdString(
                NCCrypt(messageController_->getChannelKey(channel)).msgDecrypt(r["content"].toString().toStdString()));
            words_ = rules::RulesText::fromJson(QJsonDocument::fromJson(plain.toUtf8()).object());
        } catch (const std::exception&) {
            words_.title = QCoreApplication::translate("MessageController", "label.undecodableMessage");
        }
    }

    shownVersion_ = version;
    RulesView* view = page_->rulesView();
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
        if (page_->sidePanel() == panel_) page_->setSidePanel(nullptr);
        return;
    }

    page_->setSidePanel(panel_);

    int members = 0;
    const UsersTreeModel* roster = uiController_->getUsersTreeModel();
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
    if (!rulesOpen() || !session_->canIn(session_->currentChannelId(), model::ManageChannels)) return;

    const QString channel = QString::number(session_->currentChannelId());
    auto* dialog = new RulesEditorDialog(words_);
    connect(dialog, &QDialog::accepted, this, [this, dialog, channel] {
        if (!messageController_->hasChannelKey(channel)) return;

        const QString plain = QString::fromUtf8(QJsonDocument(dialog->words().toJson()).toJson(QJsonDocument::Compact));
        const QString sealed = QString::fromStdString(NCCrypt(messageController_->getChannelKey(channel)).msgEncrypt(plain.toStdString()));

        if (sealed.size() > rules::kMaxContentChars) {
            prompts_->warn(text("messageBox.rulesFailed.title"), text("messageBox.rulesTooLong.body"));
            return;
        }

        send(MAGIC_RULES_SAVE, QJsonObject{ {"channelId", channel}, {"content", sealed}, {"reagree", dialog->askAgain()} });
    });

    synapsys::ui::Overlay::open(dialog, page_->window());
}

void RulesController::agree() {
    if (!rulesOpen() || shownVersion_ <= 0) return;
    send(MAGIC_RULES_AGREE, QJsonObject{ {"version", shownVersion_} });
}

}
