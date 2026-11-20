#include "SearchController.h"

#include "src/controllers/sources/ConversationSearchSource.h"
#include "src/controllers/sources/HomeSearchSource.h"
#include "src/model/Place.h"
#include "src/model/SearchText.h"
#include "src/session/ClientSession.h"
#include "src/ui/pages/ChatPage.h"

#include <QCoreApplication>
#include <QDate>
#include <QLineEdit>
#include <QTimer>
#include <QToolButton>

#include <algorithm>

namespace synapsys::controller {

namespace {
    namespace search = synapsys::model::search;

    /** @brief How long typing has to pause before a search runs. */
    constexpr int kTypingPauseMs = 280;
    /** @brief The most suggestions listed at once. */
    constexpr int kMaxHints = 8;

    /** @brief A text of this controller, in the language chosen. */
    QString text(const QByteArray& key) { return QCoreApplication::translate("SearchController", key.constData()); }
}

SearchController::SearchController(ChatPage* page, UiController* uiController, MessageController* messageController,
                                   network::SocketManager* socketManager, session::ClientSession* session,
                                   ChannelController* channelController, QObject* parent)
    : QObject(parent), page_(page), session_(session), panel_(page->searchPanel()) {
    home_ = new HomeSearchSource(uiController, messageController, socketManager, session, channelController, this);
    conversation_ = new ConversationSearchSource(uiController, session, channelController, this);
    connect(home_, &HomeSearchSource::threadMessageRequested, this, &SearchController::threadMessageRequested);

    debounce_ = new QTimer(this);
    debounce_->setSingleShot(true);
    debounce_->setInterval(kTypingPauseMs);
    connect(debounce_, &QTimer::timeout, this, [this] { run(); });
}

void SearchController::connectSignals() {
    connect(page_->button(ChatPage::RightPanel::Search), &QToolButton::clicked, this, [this] {
        if (page_->isShown(ChatPage::RightPanel::Search)) close();
        else open();
    });

    connect(panel_, &SearchPanel::queryEdited, this, &SearchController::edited);
    connect(panel_, &SearchPanel::submitted, this, [this] { debounce_->stop(); run(); });
    connect(panel_, &SearchPanel::closeRequested, this, &SearchController::close);
    connect(panel_, &SearchPanel::hintChosen, this, &SearchController::chooseHint);
    connect(panel_, &SearchPanel::resultActivated, this, &SearchController::activate);
    connect(panel_, &SearchPanel::moreWanted, this, [this] { if (shown_ && !shownKey_.isEmpty()) shown_->loadMore(); });

    // Each place searches its own: moving between this server's channels keeps what was found, moving to or from a
    // conversation or a hub looks again there.
    auto placeChanged = [this] {
        if (!page_->isShown(ChatPage::RightPanel::Search)) return;
        follow();
        panel_->field()->setPlaceholderText(shown_->placeholder());
        if (!shownKey_.isEmpty() && shownKey_.section(QLatin1Char('\n'), 0, 0) != shown_->placeKey()) run(true);
    };
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, placeChanged);
    connect(session_, &session::ClientSession::currentChannelChanged, this, placeChanged);
    connect(session_, &session::ClientSession::placeChanged, this, placeChanged);
    connect(session_, &session::ClientSession::cleared, this, &SearchController::close);
}

SearchSource* SearchController::current() const {
    if (!session_->currentDmPeerId().isEmpty()) return conversation_;
    if (hub_ && session_->currentChannelId() == 0 && session_->currentPlace().kind == model::PlaceKind::HubChannel) return hub_;
    return home_;
}

void SearchController::follow() {
    SearchSource* source = current();
    if (source == shown_) return;
    for (const QMetaObject::Connection& c : std::as_const(listening_)) disconnect(c);
    listening_.clear();
    if (shown_) shown_->stop();
    shown_ = source;

    listening_ << connect(source, &SearchSource::searching, panel_, &SearchPanel::setSearching)
               << connect(source, &SearchSource::message, panel_, &SearchPanel::setMessage)
               << connect(source, &SearchSource::note, panel_, &SearchPanel::setNote)
               << connect(source, &SearchSource::found, panel_, [this](const QVector<SearchPanel::Result>& results, qint64 total, bool more, bool append) {
                      panel_->setResults(results, total, more, append, search::terms(query_.text));
                  })
               << connect(source, &SearchSource::runAgain, this, [this] {
                      if (page_->isShown(ChatPage::RightPanel::Search) && !shownKey_.isEmpty()) run(true);
                  });
}

void SearchController::open() {
    follow();
    page_->show(ChatPage::RightPanel::Search, true);
    panel_->field()->setPlaceholderText(shown_->placeholder());

    QLineEdit* field = panel_->field();
    field->setFocus(Qt::ShortcutFocusReason);
    field->selectAll();
    if (field->text().trimmed().isEmpty()) edited();
    else run(true);
}

void SearchController::close() {
    debounce_->stop();
    if (shown_) shown_->stop();
    shownKey_.clear();
    page_->show(ChatPage::RightPanel::Search, false);
}

void SearchController::runNow() {
    debounce_->stop();
    run(true);
}

QVector<SearchPanel::Hint> SearchController::hintsFor(const utils::TypedFilter& typed) const {
    QVector<SearchPanel::Hint> hints;
    const SearchSource::Offer offer = shown_->offer();

    if (typed.key.isEmpty()) {
        for (const QString& key : offer.keys)
            if (key.startsWith(typed.value, Qt::CaseInsensitive))
                hints.append({ key, QString(), key + QLatin1Char(':'), text("hint." + key.toLatin1() + "Detail") });
        return hints;
    }

    auto offerValue = [&](const QString& value, const QString& detail) {
        if (hints.size() < kMaxHints) hints.append({ typed.key, value, value, detail });
    };
    // Those matching the prefix first, then only the few shown put in order: this runs per keystroke over a roster
    // that may be thousands.
    auto sorted = [](auto& found) {
        const auto shown = found.begin() + std::min<qsizetype>(found.size(), kMaxHints);
        std::partial_sort(found.begin(), shown, found.end(), [](const auto& a, const auto& b) {
            return a.second.compare(b.second, Qt::CaseInsensitive) < 0;
        });
        return shown;
    };

    if (typed.key == QLatin1String("from") || typed.key == QLatin1String("mentions")) {
        QVector<QPair<quint64, QString>> members;
        for (const auto& member : shown_->names().members)
            if (member.second.startsWith(typed.value, Qt::CaseInsensitive)) members.append(member);
        const auto end = sorted(members);
        for (auto it = members.begin(); it != end; ++it) offerValue(it->second, QString());
    } else if (typed.key == QLatin1String("in")) {
        QString wanted = typed.value;
        if (wanted.startsWith(QLatin1Char('#'))) wanted.remove(0, 1);

        // The channel open first, where the place offers it ("this channel"), then the rest.
        QVector<QPair<QString, QString>> channels;
        for (const auto& channel : shown_->names().channels) {
            if (!channel.second.startsWith(wanted, Qt::CaseInsensitive)) continue;
            if (!offer.openChannel.isEmpty() && channel.first == offer.openChannel) offerValue(channel.second, offer.openChannelDetail);
            else channels.append(channel);
        }
        const auto end = sorted(channels);
        for (auto it = channels.begin(); it != end; ++it) offerValue(it->second, QStringLiteral("#"));
    } else if (typed.key == QLatin1String("has")) {
        for (const QString& kind : offer.kinds)
            if (kind.startsWith(typed.value, Qt::CaseInsensitive))
                offerValue(kind, text("hint.has" + kind.left(1).toUpper().toLatin1() + kind.mid(1).toLatin1()));
    } else if (typed.key == QLatin1String("pinned")) {
        for (const QString& value : { QStringLiteral("yes"), QStringLiteral("no") })
            if (value.startsWith(typed.value, Qt::CaseInsensitive)) offerValue(value, QString());
    } else {
        const QDate today = QDate::currentDate();
        for (const auto& [day, detail] : { std::pair{ today, "hint.today" }, std::pair{ today.addDays(-1), "hint.yesterday" } }) {
            const QString value = day.toString(Qt::ISODate);
            if (value.startsWith(typed.value)) offerValue(value, text(detail));
        }
    }

    return hints;
}

void SearchController::edited() {
    follow();
    QLineEdit* field = panel_->field();
    const QString input = field->text();
    const auto typed = utils::typedFilterAt(input, field->cursorPosition());

    // Finishing a filter: what can follow, rather than a search for half of it.
    if (typed && !typed->key.isEmpty()) {
        const auto hints = hintsFor(*typed);
        const bool done = hints.size() == 1 && hints.first().value.compare(typed->value, Qt::CaseInsensitive) == 0;
        if (!hints.isEmpty() && !done) {
            debounce_->stop();
            shownKey_.clear();
            panel_->showHints(hints);
            return;
        }
    }

    // Nothing typed yet: what it can be narrowed by.
    if (input.trimmed().isEmpty()) {
        debounce_->stop();
        shown_->stop();
        shownKey_.clear();
        panel_->showHints(hintsFor(utils::TypedFilter{}));
        return;
    }

    debounce_->start();
}

void SearchController::run(bool force) {
    follow();
    const QString input = panel_->field()->text();
    const QString key = shown_->placeKey() + QLatin1Char('\n') + input.simplified();
    if (!force && key == shownKey_) return;

    const utils::SearchQuery query = utils::parseSearchQuery(input, shown_->names());
    if (!query.problems.isEmpty()) {
        shownKey_.clear();
        panel_->setMessage(text("label.searchUnknownFilter").arg(query.problems.join(QStringLiteral(", "))));
        return;
    }

    if (query.isEmpty()) {
        shownKey_.clear();
        shown_->stop();
        panel_->showHints(hintsFor(utils::TypedFilter{}));
        return;
    }

    // What this place cannot take (a hub's host takes one of each filter): said, and nothing asked.
    if (const QString refused = shown_->refusal(query); !refused.isEmpty()) {
        shownKey_.clear();
        panel_->setMessage(refused);
        return;
    }

    shownKey_ = key;
    query_ = query;
    shown_->run(query);
}

void SearchController::chooseHint(int index) {
    if (index < 0 || index >= panel_->hints().size()) return;

    const SearchPanel::Hint hint = panel_->hints().at(index);
    QLineEdit* field = panel_->field();
    const auto typed = utils::typedFilterAt(field->text(), field->cursorPosition());
    const utils::TypedFilter at = typed.value_or(utils::TypedFilter{ QString(), QString(), field->cursorPosition(),
                                                                     field->cursorPosition() });

    int cursor = 0;
    field->setText(utils::completeTypedFilter(field->text(), at, hint.key, hint.value, &cursor));
    field->setCursorPosition(cursor);
    field->setFocus();

    if (hint.value.isEmpty()) {
        edited();   // the key is in: now its values
        return;
    }

    debounce_->stop();
    run();
}

void SearchController::activate(int index) {
    if (!shown_ || index < 0 || index >= panel_->results().size()) return;
    shown_->activate(panel_->results().at(index));
}

}
