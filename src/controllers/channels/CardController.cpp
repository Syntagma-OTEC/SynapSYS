#include "CardController.h"

#include "src/controllers/chat/MessageController.h"
#include "src/controllers/core/UiController.h"
#include "src/model/Role.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/chat/UiMessageDelegate.h"
#include "src/ui/channels/cards/CardDialogs.h"
#include "src/content/CardText.h"
#include "src/ui/chat/UiMessageModel.h"
#include "src/ui/shell/Overlay.h"
#include "src/ui/shell/OverlayMessages.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/prefs/DateTimeFormat.h"
#include "src/shared/NCCrypt.h"

#include <QCoreApplication>
#include <QJsonDocument>

namespace synapsys::controller {

namespace cards = synapsys::model::cards;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("CardController", key); }

    /** @brief The longest content the server takes, in UTF-16 units, as it counts a message. */
    constexpr int kMaxSealedContent = 8192;
}

CardController::CardController(const ControllerContext& context, QWidget* window, QObject* parent)
    : QObject(parent), context_(context), window_(window) {
}

void CardController::addList(UiMessageModel* model, UiMessageDelegate* delegate) {
    lists_.append({ model, delegate });
}

void CardController::connectSignals() {
    for (const List& list : std::as_const(lists_)) {
        connect(list.delegate, &UiMessageDelegate::pollOptionClicked, this, &CardController::vote);
        connect(list.delegate, &UiMessageDelegate::formFillClicked, this, &CardController::fill);
        connect(list.delegate, &UiMessageDelegate::formAnswersClicked, this, &CardController::readAnswers);
    }

    connect(context_.ui, &UiController::cardCloseRequested, this, &CardController::close);
    connect(context_.ui, &UiController::cardAnswersRequested, this, &CardController::readAnswers);

    // How a card stands, in whichever list shows it.
    connect(context_.messages, &MessageController::cardChanged, this,
            [this](const QString&, const QString& messageId, const QJsonObject& state) {
        for (const List& list : std::as_const(lists_)) list.model->setCard(messageId, state);
    });
    connect(context_.messages, &MessageController::cardRefused, this, [this](const QString& messageId, const QString& error) {
        if (messageId == filling_.messageId) filling_ = Card();
        context_.prompts->warn(text("messageBox.cardFailed.title"), error);
    });
    connect(context_.messages, &MessageController::cardCreateAnswered, this, [this](bool ok, const QString& error) {
        if (!ok) context_.prompts->warn(text("messageBox.cardFailed.title"), error);
    });

    // A form to fill in, once what this account answered before is here.
    connect(context_.messages, &MessageController::cardMineReceived, this, [this](const QString& messageId, const QJsonValue& given) {
        if (filling_.messageId.isEmpty() || messageId != filling_.messageId) return;

        const Card card = std::exchange(filling_, Card());
        bool ok = false;
        const cards::FormSpec spec = cards::FormSpec::fromJson(card.state, &ok);
        if (!ok) return;

        // Written answers opened to change; the rest as they were.
        QJsonArray opened;
        for (const QJsonValue& v : given.toArray()) {
            QJsonObject a = v.toObject();
            if (a.contains(QStringLiteral("text"))) a[QStringLiteral("text")] = open(card.channelId, a["text"].toString());
            opened.append(a);
        }

        auto* dialog = new FormFillDialog(synapsys::utils::cards::formTextOf(card.words), spec, opened);
        connect(dialog, &QDialog::accepted, this, [this, dialog, card] {
            QJsonArray answers;
            for (const QJsonValue& v : dialog->answers()) {
                QJsonObject a = v.toObject();
                if (a.contains(QStringLiteral("text"))) {
                    const QString sealed = seal(card.channelId, a["text"].toString());
                    if (sealed.isEmpty()) return;
                    a[QStringLiteral("text")] = sealed;
                }
                answers.append(a);
            }

            context_.send(MAGIC_CARD_SUBMIT, QJsonObject{ {"messageId", card.messageId}, {"answers", answers} });
        });

        synapsys::ui::Overlay::open(dialog, window_);
    });

    // A form's answers, a page at a time, into the open table.
    connect(context_.messages, &MessageController::cardAnswersReceived, this,
            [this](const QString& messageId, const QString& channelId, int offset, const QJsonArray& responses, bool more, int total) {
        if (!answers_ || messageId != reading_.messageId || offset != answersShown_) return;

        answersAsked_ = false;
        answersMore_ = more;

        UiMessageModel* names = context_.ui->getMessageModel();
        QVector<FormAnswersDialog::Response> rows;

        for (const QJsonValue& v : responses) {
            const QJsonObject r = v.toObject();
            QJsonArray opened;
            for (const QJsonValue& a : r["answers"].toArray()) {
                QJsonObject answer = a.toObject();
                if (answer.contains(QStringLiteral("text"))) answer[QStringLiteral("text")] = open(channelId, answer["text"].toString());
                opened.append(answer);
            }

            const QDateTime at = QDateTime::fromString(r["at"].toString(), Qt::ISODateWithMs);
            const quint64 userId = r["userId"].toString().toULongLong();
            const QString name = names->nameForUserId(userId);

            // Pictures are found by username: a display name is anyone's to choose.
            const QString username = names->usernameForUserId(userId);
            rows.append({ name, username, names->avatarForName(username),
                          DateTimeFormat::instance().messageTimestamp(at.toLocalTime()), opened });
        }

        answersShown_ += static_cast<int>(responses.size());
        answers_->addResponses(rows, total);
    });
}

CardController::Card CardController::cardAt(const QModelIndex& index) {
    Card c;
    const QJsonObject card = index.data(UiMessageModel::CardRole).toJsonObject();
    if (card.isEmpty()) return c;
    const auto* model = qobject_cast<const UiMessageModel*>(index.model());
    const int row = model ? model->rowForMessageId(index.data(UiMessageModel::MessageIdRole).toString()) : -1;
    if (row < 0) return c;

    c.messageId = index.data(UiMessageModel::MessageIdRole).toString();
    c.channelId = model->messages().at(row).channelId();
    c.kind = card["kind"].toString();
    c.words = card["words"].toObject();
    c.state = card["state"].toObject();
    return c;
}

QString CardController::seal(const QString& channelId, const QString& plain) const {
    if (!context_.messages->hasChannelKey(channelId)) return {};
    return QString::fromStdString(NCCrypt(context_.messages->getChannelKey(channelId)).msgEncrypt(plain.toStdString()));
}

QString CardController::open(const QString& channelId, const QString& sealed) const {
    if (!context_.messages->hasChannelKey(channelId)) return text("label.unreadableAnswer");
    try {
        return QString::fromStdString(NCCrypt(context_.messages->getChannelKey(channelId)).msgDecrypt(sealed.toStdString()));
    } catch (const std::exception&) {
        return text("label.unreadableAnswer");
    }
}

void CardController::start(const QString& kind, quint64 channelId) {
    if (channelId == 0 || !context_.session->canIn(channelId, model::SendMessages) || !cards::isCardKind(kind)) return;

    const QString channel = QString::number(channelId);
    auto post = [this, channel, kind](const QJsonObject& words, const QJsonObject& spec, qint64 closesIn) {
        const QString content = seal(channel, QString::fromUtf8(QJsonDocument(words).toJson(QJsonDocument::Compact)));
        if (content.isEmpty()) return;

        // Sealed, a character can take two places: a message's worth at most, as the server counts it.
        if (content.size() > kMaxSealedContent) {
            context_.prompts->warn(text("messageBox.cardFailed.title"),
                           QCoreApplication::translate("MessageController", "messageBox.messageTooLong.error"));
            return;
        }

        context_.send(MAGIC_CARD_CREATE, QJsonObject{ {"channelId", channel}, {"kind", kind}, {"content", content},
                                             {"spec", spec}, {"closesIn", static_cast<double>(closesIn)} });
    };

    if (kind == cards::kPoll) {
        auto* dialog = new PollDialog;
        connect(dialog, &QDialog::accepted, this, [dialog, post] { post(dialog->words().toJson(), dialog->spec().toJson(), dialog->closesIn()); });
        synapsys::ui::Overlay::open(dialog, window_);
    } else {
        auto* dialog = new FormBuilderDialog;
        connect(dialog, &QDialog::accepted, this, [dialog, post] { post(dialog->words().toJson(), dialog->spec().toJson(), dialog->closesIn()); });
        synapsys::ui::Overlay::open(dialog, window_);
    }
}

void CardController::vote(const QModelIndex& index, int option) {
    const Card card = cardAt(index);
    if (card.kind != cards::kPoll || cards::isClosed(card.state, QDateTime::currentDateTimeUtc())) return;
    if (option < 0 || option >= card.state["options"].toInt()) return;

    // One pick: another replaces it, the same takes it back. Several: each toggles.
    QVector<int> mine;
    for (const QJsonValue& v : card.state["mine"].toArray()) mine.append(v.toInt(-1));

    QVector<int> picks;
    if (card.state["multiple"].toBool()) {
        picks = mine;
        if (picks.contains(option)) picks.removeAll(option);
        else picks.append(option);
    } else if (!(mine.size() == 1 && mine.first() == option)) {
        picks = { option };
    }

    QJsonArray chosen;
    for (int i : picks) chosen.append(i);
    context_.send(MAGIC_CARD_VOTE, QJsonObject{ {"messageId", card.messageId}, {"picks", chosen} });
}

void CardController::fill(const QModelIndex& index) {
    const Card card = cardAt(index);
    if (card.kind != cards::kForm || cards::isClosed(card.state, QDateTime::currentDateTimeUtc())) return;
    if (!context_.session->canIn(card.channelId.toULongLong(), model::SendMessages)) {
        context_.prompts->warn(text("messageBox.cardFailed.title"), text("messageBox.cannotAnswer.body"));
        return;
    }

    filling_ = card;
    context_.send(MAGIC_CARD_MINE, QJsonObject{ {"messageId", card.messageId} });
}

void CardController::readAnswers(const QModelIndex& index) {
    const Card card = cardAt(index);
    if (card.kind != cards::kForm) return;
    bool ok = false;
    const cards::FormSpec spec = cards::FormSpec::fromJson(card.state, &ok);
    if (!ok) return;

    reading_ = card;
    answersShown_ = 0;
    answersMore_ = false;
    answersAsked_ = false;

    auto* dialog = new FormAnswersDialog(synapsys::utils::cards::formTextOf(card.words), spec);
    answers_ = dialog;
    connect(dialog, &FormAnswersDialog::moreWanted, this, [this] { if (answersMore_) requestAnswers(); });
    synapsys::ui::Overlay::open(dialog, window_);
    requestAnswers();
}

void CardController::requestAnswers() {
    if (!answers_ || answersAsked_ || reading_.messageId.isEmpty()) return;
    answersAsked_ = true;
    context_.send(MAGIC_CARD_ANSWERS, QJsonObject{ {"messageId", reading_.messageId}, {"offset", answersShown_} });
}

void CardController::close(const QModelIndex& index) {
    const Card card = cardAt(index);
    if (card.messageId.isEmpty()) return;

    const bool poll = card.kind == cards::kPoll;
    synapsys::ui::askToConfirm(window_, poll ? text("label.closePollTitle") : text("label.closeFormTitle"),
                               poll ? text("label.closePollBody") : text("label.closeFormBody"),
                               [this, id = card.messageId] { context_.send(MAGIC_CARD_CLOSE, QJsonObject{ {"messageId", id} }); });
}

}
