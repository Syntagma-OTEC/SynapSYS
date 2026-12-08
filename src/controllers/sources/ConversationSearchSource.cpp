/**
 * @file ConversationSearchSource.cpp
 * @brief Implementation of ConversationSearchSource.h.
 * @author SashexSRB
 */

#include "ConversationSearchSource.h"

#include "src/controllers/chat/ChannelController.h"
#include "src/controllers/core/UiController.h"
#include "src/model/SearchText.h"
#include "src/session/ClientSession.h"
#include "src/ui/chat/markdown/MessageDocument.h"
#include "src/ui/chat/UiMessageModel.h"

#include <QCoreApplication>

#include <algorithm>

namespace synapsys::controller {

namespace {
    namespace search = synapsys::model::search;

    /** @brief Longest excerpt of a result, before it is cut to fit. */
    constexpr int kExcerptLength = 400;

    QString text(const char* key) { return QCoreApplication::translate("SearchController", key); }
}

ConversationSearchSource::ConversationSearchSource(UiController* ui, session::ClientSession* session, ChannelController* channels,
                                                   QObject* parent)
    : SearchSource(parent), ui_(ui), session_(session), channels_(channels) {}

QString ConversationSearchSource::placeholder() const {
    return text("placeholder.searchConversation").arg(ui_->getMessageModel()->context()->nameForUserId(session_->currentDmPeerId().toULongLong()));
}

QString ConversationSearchSource::placeKey() const {
    return QStringLiteral("dm:") + session_->currentDmPeerId();
}

utils::SearchNames ConversationSearchSource::names() const {
    // Two people can have written in a conversation.
    utils::SearchNames n;
    const quint64 peer = session_->currentDmPeerId().toULongLong();
    n.members.append({ session_->user().userId(), session_->user().username() });
    n.members.append({ peer, ui_->getMessageModel()->context()->nameForUserId(peer) });
    return n;
}

SearchSource::Offer ConversationSearchSource::offer() const {
    // A conversation is one place: no in:.
    Offer o;
    o.keys = { QStringLiteral("from"), QStringLiteral("mentions"), QStringLiteral("has"), QStringLiteral("pinned"),
               QStringLiteral("before"), QStringLiteral("after"), QStringLiteral("during") };
    o.kinds = { QStringLiteral("link"), QStringLiteral("image"), QStringLiteral("file"), QStringLiteral("video") };
    return o;
}

void ConversationSearchSource::run(const utils::SearchQuery& query) {
    query_ = query;
    const QString peer = session_->currentDmPeerId();
    if (peer != wordsPeer_) {
        words_.clear();
        wordsPeer_ = peer;
    }

    const QVector<search::Term> terms = search::terms(query.text);
    UiMessageModel* model = ui_->getMessageModel();
    const QList<model::Message>& messages = model->messages();

    found_.clear();
    shown_ = 0;
    QSet<QString> seen;
    for (int i = static_cast<int>(messages.size()) - 1; i >= 0; --i) {
        const model::Message& m = messages.at(i);
        if (m.deleted() || m.type() != model::MessageKind::Message || UiMessageModel::isDivider(m)) continue;
        if (!query.authorIds.isEmpty() && !query.authorIds.contains(m.userId())) continue;
        if (query.pinned && m.pinned() != *query.pinned) continue;

        const qint64 at = m.timestamp().toMSecsSinceEpoch();
        if ((query.afterMs && at <= *query.afterMs) || (query.beforeMs && at >= *query.beforeMs)) continue;

        // Split once per message, again only once it is edited.
        seen.insert(m.id());
        auto it = words_.find(m.id());
        if (it == words_.end() || it->content != m.content()) {
            const search::Searchable s = search::searchable(m.content());
            it = words_.insert(m.id(), Words{ m.content(), search::words(s.text), s.has, s.mentions });
        }

        const Words& w = *it;
        if ((w.has & query.has) != query.has) continue;

        if (!query.mentionIds.isEmpty()
            && std::none_of(query.mentionIds.cbegin(), query.mentionIds.cend(), [&](quint64 id) { return w.mentions.contains(id); }))
            continue;

        const bool all = std::all_of(terms.cbegin(), terms.cend(), [&](const search::Term& t) {
            if (t.exact) return w.words.contains(t.word);
            return std::any_of(w.words.cbegin(), w.words.cend(), [&](const QString& word) { return word.startsWith(t.word); });
        });
        if (!all) continue;

        const QString excerpt = MessageDocument::plainExcerpt(m.content(),
            [model](quint64 id) { return model->context()->nameForUserId(id); }, kExcerptLength,
            [model](quint64 id) { return model->context()->nameForChannelId(id); },
            [model](quint64 id) { return model->context()->nameForRoleId(id); });
        found_.append({ m.id(), QString(), QString(), m.username(), m.timestamp(), excerpt });
    }

    // Forgotten once gone from the conversation.
    for (auto it = words_.begin(); it != words_.end();)
        it = seen.contains(it.key()) ? std::next(it) : words_.erase(it);

    const int page = std::min<int>(search::kPageSize, found_.size());
    shown_ = page;
    emit found(found_.mid(0, page), found_.size(), found_.size() > page, false);
}

void ConversationSearchSource::loadMore() {
    const int page = std::min<int>(search::kPageSize, found_.size() - shown_);
    if (page <= 0) return;

    const auto next = found_.mid(shown_, page);
    shown_ += page;
    emit found(next, found_.size(), shown_ < found_.size(), true);
}

void ConversationSearchSource::activate(const SearchPanel::Result& result) {
    channels_->jumpToMessage(result.messageId);
}

}
