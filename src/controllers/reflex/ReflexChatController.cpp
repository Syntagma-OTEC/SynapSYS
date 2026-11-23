#include "ReflexChatController.h"

#include "src/controllers/chat/MessageController.h"
#include "ReflexController.h"
#include "src/controllers/core/UiController.h"
#include "src/ui/Menu.h"
#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/Cards/CardDialogs.h"
#include "src/ui/pages/Overlay.h"
#include "src/model/Card.h"
#include "src/ui/components/elements/CommandForm/CommandForm.h"
#include "src/ui/components/elements/ReflexMenu/ReflexMenuPopup.h"
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/components/views/UiMessageView.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/server/reflexes/ReflexUi.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/ui/PlainText.h"
#include "src/content/TextSanitize.h"
#include "ui_chatPage.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QMenu>
#include <QStandardItemModel>
#include <QTimer>

#include <algorithm>
#include <limits>

namespace rx = synapsys::ui::reflexes;

namespace synapsys::controller {

ReflexChatController::ReflexChatController(UiController* ui, MessageController* messages, ReflexController* reflexes,
                                           synapsys::session::ClientSession* session, synapsys::ui::IUserPrompts* prompts,
                                           QObject* parent)
    : QObject(parent), ui_(ui), messages_(messages), reflexes_(reflexes), session_(session), prompts_(prompts) {
    ChatPage* page = ui_->chatPage();
    DynQTextEdit* composer = page->form()->inputMessage;
    CommandForm* form = page->commandForm();
    composer_ = composer;
    form_ = form;
    list_ = page->form()->listMessages;

    // The "/" list: the commands this user may use in the open channel, never in a conversation.
    composer->setCommandProvider([this] {
        const quint64 channel = session_->currentChannelId();
        return session_->currentDmPeerId().isEmpty() && channel != 0 ? reflexes_->commands(channel) : QJsonArray();
    });
    connect(reflexes_, &ReflexController::commandsReceived, composer, [this, composer](quint64 channel) {
        if (channel == session_->currentChannelId()) composer->refreshCommands();
    });
    connect(composer, &DynQTextEdit::commandChosen, this, &ReflexChatController::openForm);

    // What a form picks from: members by the name they are shown by, roles that can be held, channels they see.
    form->setSources(
        [this] {
            CommandForm::Choices out;
            UsersTreeModel* users = ui_->getUsersTreeModel();
            for (int c = 0; c < users->rowCount(); ++c)
                for (int r = 0; r < users->item(c)->rowCount(); ++r) {
                    const QStandardItem* u = users->item(c)->child(r);
                    const QString shown = u->data(UsersTreeModel::DisplayNameRole).toString();
                    out.append({ shown.isEmpty() ? u->data(UsersTreeModel::UsernameRole).toString() : shown,
                                 QString::number(u->data(UsersTreeModel::UserIdRole).toULongLong()) });
                }
            std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first.compare(b.first, Qt::CaseInsensitive) < 0; });
            return out;
        },
        [this] {
            CommandForm::Choices out;
            QVector<synapsys::model::RoleDef> roles = session_->roles();
            std::sort(roles.begin(), roles.end(), [](const auto& a, const auto& b) { return a.position > b.position; });
            for (const auto& r : roles)
                if (synapsys::model::isAssignable(r)) out.append({ r.name, QString::number(r.id) });
            return out;
        },
        [this] {
            CommandForm::Choices out;
            QStandardItemModel* channels = ui_->getChannelModel();
            for (int c = 0; c < channels->rowCount(); ++c)
                for (int r = 0; r < channels->item(c)->rowCount(); ++r) {
                    const QStandardItem* item = channels->item(c)->child(r);
                    const quint64 id = item->data(PersistentIdRole).toULongLong();
                    if (id != 0 && session_->canIn(id, synapsys::model::ViewChannel))
                        out.append({ QLatin1Char('#') + item->text(), QString::number(id) });
                }
            return out;
        });

    connect(form, &CommandForm::submitted, this, [this, form](const QString& name, const QJsonObject& options) {
        form->showError(QString());
        reflexes_->runCommand(session_->currentChannelId(), name, options);
    });
    connect(form, &CommandForm::cancelled, this, &ReflexChatController::closeForm);
    connect(reflexes_, &ReflexController::commandAnswered, form, [this, form](const QString& name, bool taken, const QString& text) {
        // Only the answer to what this form sent: one for a form closed meanwhile says nothing to the next.
        if (!form->sending() || (!name.isEmpty() && form->command() != name)) return;
        form->answered();
        if (taken) closeForm();
        else form->showError(text);
    });
    connect(session_, &synapsys::session::ClientSession::currentChannelChanged, this, [this, form] {
        if (!form->command().isEmpty()) closeForm();
    });

    connect(reflexes_, &ReflexController::actionRefused, this, [this](const QString& text) {
        prompts_->warn(rx::text("messageBox.actionRefused.title"), text);
    });

    // Answers only this user sees: among the open channel's messages, and back after it loads again.
    messages_->setLocalMessages([this] {
        QVector<synapsys::model::Message> out;
        for (const QJsonObject& a : reflexes_->privateAnswers(session_->currentChannelId())) out.append(toMessage(a));
        return out;
    });
    connect(reflexes_, &ReflexController::privateAnswerArrived, this, [this](quint64 channel, const QJsonObject& answer) {
        if (showsChannel(channel)) messages_->showLocalMessage(toMessage(answer));
    });
    connect(reflexes_, &ReflexController::privateAnswerDismissed, this, [this](quint64 channel, const QString& id) {
        if (showsChannel(channel)) messages_->dropLocalMessage(id);
    });
    auto* delegate = page->form()->listMessages->ownDelegate();
    connect(delegate, &UiMessageDelegate::privateAnswerDismissed, this, [this](const QString& id) {
        reflexes_->dismissAnswer(session_->currentChannelId(), id);
    });

    // Buttons under reflex posts, in the channel and in a thread: decided in whichever list shows the post.
    addList(ui_->getMessageModel(), delegate);
    // What a dropdown shows follows the roles this account holds.
    connect(session_, &synapsys::session::ClientSession::userChanged, this, &ReflexChatController::repaintLists);
    connect(session_, &synapsys::session::ClientSession::rolesChanged, this, &ReflexChatController::repaintLists);
    connect(messages_, &MessageController::reflexPostDecided, this, [this](const QString& messageId, const QJsonObject& decided) {
        for (const List& list : std::as_const(lists_))
            if (list.model) list.model->setReflexDecided(messageId, decided);
    });
    connect(reflexes_, &ReflexController::buttonRefused, this, [this](const QString& error, int retryAfterSeconds) {
        // Pressed again too soon says nothing: the first press is on its way.
        if (error == QLatin1String("COOLDOWN")) return;
        const QString text = error == QLatin1String("FORBIDDEN") ? rx::text("press.forbidden")
                           : error == QLatin1String("DECIDED")   ? rx::text("press.decided")
                           : error == QLatin1String("NOT_FOUND") ? rx::text("press.gone")
                                                                 : rx::useErrorText(error, QString(), retryAfterSeconds);
        prompts_->warn(rx::text("messageBox.pressRefused.title"), text);
    });

    // A reflex asks with a form: the app's own, answered or closed; the run waits for it.
    connect(reflexes_, &ReflexController::formAsked, this,
            [this](const QString& runId, const QJsonObject& reflex, const QJsonObject& form, qint64 until) {
        // Within the limits any form keeps, as the server sends it; anything else is declined, so the run goes on.
        namespace cards = synapsys::model::cards;
        // The words as shown: one line each, nothing invisible or reordering;
        // the description keeps its own line breaks.
        cards::FormText words = cards::FormText::fromJson(form);
        words.title = synapsys::text::withoutControls(words.title);
        words.description = synapsys::text::withoutControlsKeepingLines(words.description, cards::kMaxDescriptionChars);
        for (auto& item : words.questions) {
            item.label = synapsys::text::withoutControls(item.label);
            for (QString& choice : item.choices) choice = synapsys::text::withoutControls(choice);
        }
        const QJsonArray questions = form.value("questions").toArray();
        cards::FormSpec spec;
        bool fits = !questions.isEmpty() && questions.size() <= cards::kMaxFormQuestions;

        for (const QJsonValue& v : questions) {
            if (!fits) break;
            const QJsonObject q = v.toObject();
            cards::Question question;
            bool known = false;
            question.type = cards::questionTypeFrom(q.value("type").toString(), &known);
            question.required = q.value("required").toBool();
            question.choices = cards::hasChoices(question.type) ? static_cast<int>(q.value("choices").toArray().size()) : 0;
            fits = known && (!cards::hasChoices(question.type)
                             || (question.choices >= cards::kMinChoices && question.choices <= cards::kMaxChoices));
            spec.questions.append(question);
        }
        if (!fits) {
            reflexes_->cancelForm(runId);
            return;
        }

        // Its own title heads it; which reflex asks is said with it.
        auto* dialog = new FormFillDialog(words, spec, QJsonArray());
        dialog->setWindowTitle(rx::text("dialog.reflexForm.title").arg(synapsys::text::displayName(reflex.value("name").toString(), 100),
                                                                     synapsys::text::displayName(words.title, 200)));
        QPointer<ReflexController> reflexes = reflexes_;
        connect(dialog, &QDialog::accepted, this, [reflexes, dialog, runId] {
            if (reflexes) reflexes->answerForm(runId, dialog->answers());
        });
        connect(dialog, &QDialog::rejected, this, [reflexes, runId] {
            if (reflexes) reflexes->cancelForm(runId);
        });
        if (ui_ && ui_->chatPage()) synapsys::ui::Overlay::open(dialog, ui_->chatPage()->window());
        else dialog->deleteLater();

        // Closed when its time is up: answers after that would only be lost.
        const qint64 left = until - QDateTime::currentMSecsSinceEpoch();
        if (left > 0 && left < std::numeric_limits<int>::max()) {
            const QPointer<FormFillDialog> open(dialog);
            QTimer::singleShot(static_cast<int>(left), this, [open] { if (open) open->reject(); });
        }
    });
    connect(reflexes_, &ReflexController::formAnswered, this, [this](const QString&, const QString& error) {
        if (error.isEmpty()) return;
        prompts_->warn(rx::text("messageBox.formRefused.title"),
                       error == QLatin1String("PAUSED") ? rx::text("press.formPaused") : rx::text("press.formRefused"));
    });

    // The REFLEXES part of the menus.
    ui_->setMessageMenuExtension(page->form()->listMessages, [this](QMenu& menu, const QModelIndex& index) { extendMessageMenu(menu, index); });
    ui_->setMemberMenuExtension([this](QMenu& menu, quint64 userId) { extendMemberMenu(menu, userId); });
}

void ReflexChatController::addList(UiMessageModel* model, UiMessageDelegate* delegate) {
    // Greyed where the roles a button asks for aren't this account's, the owner's and Administrators' aside; pressed on the server.
    delegate->setReflexPressRule([this](const QVector<quint64>& roles) {
        if (!session_ || session_->isOwner() || session_->can(synapsys::model::Administrator)) return true;
        const auto held = session_->user().roles();
        for (quint64 role : roles)
            if (held.contains(role)) return true;
        return false;
    });
    connect(delegate, &UiMessageDelegate::reflexButtonClicked, reflexes_, &ReflexController::press);

    // A dropdown of roles shows what this account holds of them, and opens the role picker as one.
    delegate->setReflexHeldRoles([this] { return session_ ? session_->user().roles() : QVector<quint64>(); });
    connect(delegate, &UiMessageDelegate::reflexMenuClicked, this, &ReflexChatController::openMenu);
    lists_.append({ model, delegate });
}

void ReflexChatController::openMenu(const QString& messageId, const QJsonObject& menu, const QRect& anchor) {
    if (!session_ || !ui_ || !ui_->chatPage()) return;
    if (!menuPicker_) {
        menuPicker_ = new ReflexMenuPopup(ui_->chatPage()->window());
        connect(menuPicker_, &ReflexMenuPopup::picked, this, [this](const QVector<quint64>& roles) {
            if (!menuMessage_.isEmpty()) reflexes_->pick(menuMessage_, roles);
        });

        // Open, the dropdown shows it; closed, it doesn't.
        connect(menuPicker_, &ReflexMenuPopup::closed, this, [this] {
            for (const List& list : std::as_const(lists_))
                if (list.delegate) list.delegate->setOpenReflexMenu(QString());
            repaintLists();
        });
    }

    // Its roles as the server has them now, a role gone since it was posted left out.
    QVector<quint64> offered;
    for (const QJsonValue& v : menu.value("roles").toArray()) offered.append(v.toString().toULongLong());
    menuMessage_ = messageId;
    for (const List& list : std::as_const(lists_))
        if (list.delegate) list.delegate->setOpenReflexMenu(messageId);
    repaintLists();
    menuPicker_->popUp(session_->roles(), offered, session_->user().roles(), menu.value("multiple").toBool(), anchor);
}

void ReflexChatController::repaintLists() {
    for (const List& list : std::as_const(lists_))
        if (auto* view = list.delegate ? qobject_cast<QAbstractItemView*>(list.delegate->parent()) : nullptr) view->viewport()->update();
}

ReflexChatController::~ReflexChatController() {
    for (const List& list : std::as_const(lists_))
        if (list.delegate) {
            list.delegate->setReflexPressRule({});
            list.delegate->setReflexHeldRoles({});
        }
    if (auto* composer = qobject_cast<DynQTextEdit*>(composer_.data())) composer->setCommandProvider({});
    if (auto* form = qobject_cast<CommandForm*>(form_.data())) form->setSources({}, {}, {});
    if (messages_) messages_->setLocalMessages({});
    if (ui_) {
        ui_->setMemberMenuExtension({});
        if (auto* list = qobject_cast<UiMessageView*>(list_.data())) ui_->setMessageMenuExtension(list, {});
    }
}

void ReflexChatController::openForm(const QString& name) {
    for (const QJsonValue& v : reflexes_->commands(session_->currentChannelId())) {
        const QJsonObject command = v.toObject();
        if (command.value("name").toString() != name) continue;
        ui_->chatPage()->commandForm()->open(command);
        ui_->chatPage()->setCommandFormShown(true);
        return;
    }
}

void ReflexChatController::closeForm() {
    ChatPage* page = ui_->chatPage();
    page->commandForm()->open(QJsonObject());
    page->setCommandFormShown(false);
    page->form()->inputMessage->setFocus();
}

bool ReflexChatController::showsChannel(quint64 channelId) const {
    return channelId != 0 && channelId == session_->currentChannelId() && session_->currentDmPeerId().isEmpty();
}

synapsys::model::Message ReflexChatController::toMessage(const QJsonObject& answer) const {
    const QJsonObject reflex = answer.value("reflex").toObject();
    QDateTime at = QDateTime::fromString(answer.value("at").toString(), Qt::ISODateWithMs);
    if (!at.isValid()) at = QDateTime::currentDateTimeUtc();

    // The reflex's, under its name, as its posts are; never anyone's to change.
    synapsys::model::Message msg(reflex.value("name").toString(), answer.value("text").toString(), at, answer.value("channelId").toString());
    msg.setId(answer.value("localId").toString());
    msg.setUserId(synapsys::model::Message::kReflexAuthorId);
    msg.setReflex(reflex.value("id").toString(), reflex.value("name").toString(), reflex.value("picture").toString());

    const QJsonObject invocation = answer.value("invocation").toObject();
    if (!invocation.isEmpty())
        msg.setInvocation(static_cast<quint64>(session_->user().userId()),
                          invocation.value("kind").toString() == QLatin1String("action") ? QStringLiteral("action") : QStringLiteral("command"),
                          invocation.value("name").toString(), invocation.value("args").toString());
    return msg;
}

void ReflexChatController::extendMessageMenu(QMenu& menu, const QModelIndex& index) {
    // An answer only this user sees: its words, and away with it.
    if (index.data(UiMessageModel::PrivateRole).toBool()) {
        const QString id = index.data(UiMessageModel::MessageIdRole).toString();
        const QString text = index.data(UiMessageModel::BodyRole).toString();
        menu.addAction(rx::text("menu.copyText"), this, [text] { QApplication::clipboard()->setText(text); });
        menu.addAction(rx::text("menu.dismiss"), this, [this, id] { reflexes_->dismissAnswer(session_->currentChannelId(), id); });
        return;
    }

    // Actions on a channel's message the server keeps; a conversation's are no reflex's business.
    const QJsonArray actions = reflexes_->messageActions();
    const QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
    if (actions.isEmpty() || !session_->currentDmPeerId().isEmpty() || messageId.isEmpty() || messageId.startsWith(QStringLiteral("local-")))
        return;

    synapsys::ui::Menu::addHeading(menu, rx::text("menu.reflexes"));

    for (const QJsonValue& v : actions) {
        const QString id = v.toObject().value("id").toString();
        QAction* action = menu.addAction(actionIcon(v.toObject()), actionLabel(menu, v.toObject()));
        connect(action, &QAction::triggered, this, [this, id, messageId] { reflexes_->runAction(id, messageId, QString()); });
    }
}

void ReflexChatController::extendMemberMenu(QMenu& menu, quint64 userId) {
    const QJsonArray actions = reflexes_->memberActions();
    if (actions.isEmpty()) return;

    synapsys::ui::Menu::addHeading(menu, rx::text("menu.reflexes"));

    for (const QJsonValue& v : actions) {
        const QString id = v.toObject().value("id").toString();
        QAction* action = menu.addAction(actionIcon(v.toObject()), actionLabel(menu, v.toObject()));
        connect(action, &QAction::triggered, this, [this, id, userId] { reflexes_->runAction(id, QString(), QString::number(userId)); });
    }
}

QIcon ReflexChatController::actionIcon(const QJsonObject& action) {
    // A name from the client's own set, never a picture: anything else is the bolt.
    return synapsys::ui::menuIcon(synapsys::ui::reflexIcon(action.value("icon").toString()));
}

QString ReflexChatController::actionLabel(const QMenu& menu, const QJsonObject& action) {
    // A label someone wrote: shown as it is, an ampersand as an ampersand, on one line, within the menu's width.
    const QString plain = synapsys::text::displayName(action.value("label").toString(), 40);
    return synapsys::ui::literalMnemonic(synapsys::ui::Menu::fitted(menu, plain));
}

}
