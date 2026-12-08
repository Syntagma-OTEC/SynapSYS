#include "DocsCommentsController.h"
#include "DocsController.h"
#include "DocsParts.h"

#include "src/controllers/chat/MessageController.h"
#include "src/controllers/core/UiController.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/pages/chat/ChatPage.h"
#include "src/ui/base/Avatars.h"
#include "src/ui/base/TimeText.h"
#include "src/ui/base/panels/SidePanel.h"
#include "src/ui/channels/docs/DocsComments.h"
#include "src/ui/channels/docs/DocsPageView.h"
#include "src/ui/channels/docs/DocsView.h"
#include "src/ui/people/UsersTreeModel.h"
#include "src/ui/shell/Overlay.h"
#include "src/ui/shell/OverlayMessages.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace synapsys::controller {

namespace docs = synapsys::model::docs;
namespace text_ = synapsys::utils::docs;

DocsCommentsController::DocsCommentsController(const ControllerContext& context, const DocsController& docs, SidePanel* panel, QObject* parent)
    : QObject(parent), context_(context), docs_(docs), state_(docs.state()), panel_(panel) {
    commentsRefresh_ = new QTimer(this);
    commentsRefresh_->setSingleShot(true);
    commentsRefresh_->setInterval(300);
    connect(commentsRefresh_, &QTimer::timeout, this, [this] {
        if (!state_.open.isEmpty() && state_.open == commentsPage_) requestComments();
    });

    // What selected text is said about, and where marked text leads.
    DocsView* view = context_.page->docsView();
    connect(view->page(), &DocsPageView::commentRequested, this, [this](const DocsPageView::Anchor& a) {
        writeComment(QString(), a.quote, a.block, a.from, false);
    });
    connect(view->page(), &DocsPageView::suggestRequested, this, [this](const DocsPageView::Anchor& a) {
        writeComment(QString(), a.quote, a.block, a.from, true);
    });
    connect(view->page(), &DocsPageView::highlightActivated, this, &DocsCommentsController::goToThread);

    connect(context_.session, &session::ClientSession::cleared, this, [this] {
        commentsRefresh_->stop();
        commentAsks_.clear();
        commentsPaging_ = false;
        commentsPages_ = 0;
    });
    connect(context_.socket, &network::SocketManager::reconnected, this, [this] { commentsPage_.clear(); });
}

void DocsCommentsController::reset() {
    commentsPage_.clear();
    comments_.clear();
    commentsPaging_ = false;
    commentsPages_ = 0;
    ++commentsGeneration_;
}

void DocsCommentsController::pageShown(const QString& id) {
    // What is said about it: asked for when it is another page; marked again on the new words either way.
    if (id != commentsPage_) {
        reset();
        commentsPage_ = id;
        currentThread_.clear();
        showResolved_ = false;
        requestComments();
    }
    refreshHighlights();
}

void DocsCommentsController::changedOn(const QString& pageId) {
    if (pageId == state_.open && state_.open == commentsPage_) commentsRefresh_->start();
}

const DocsCommentsController::Talk* DocsCommentsController::find(const QString& id) const {
    const auto it = std::find_if(comments_.cbegin(), comments_.cend(), [&id](const Talk& t) { return QString::number(t.info.id) == id; });
    return it == comments_.cend() ? nullptr : &*it;
}

bool DocsCommentsController::canComment() const {
    return !state_.open.isEmpty() && state_.pages.contains(state_.open) && docs_.may(ChannelAction::Post);
}

void DocsCommentsController::requestComments(const QString& after) {
    if (!docs_.isOpen() || state_.open.isEmpty() || !context_.socket->isConnected()) return;

    // A first page starts the list again: answers to an older ask are told apart by their generation.
    if (after.isEmpty()) ++commentsGeneration_;
    commentAsks_.append(commentsGeneration_);

    QJsonObject request{ {"pageId", state_.open} };
    if (!after.isEmpty()) request["after"] = after;
    context_.send(MAGIC_DOCS_COMMENTS, request);
}

void DocsCommentsController::showComments(const QJsonObject& answer, bool ok) {
    // Answers come in the order asked: this one is the oldest ask's.
    if (commentAsks_.isEmpty()) return;
    const bool current = commentAsks_.takeFirst() == commentsGeneration_;
    if (!current || answer["pageId"].toString() != state_.open) return;

    // A page of them: the first replaces what was shown, the rest follow it.
    const bool first = !commentsPaging_;
    commentsPaging_ = false;
    if (first) commentsAsLoaded_ = std::exchange(comments_, {});

    // A refusal leaves what was shown as it was.
    if (!ok && first) comments_ = commentsAsLoaded_;

    // No more than a page keeps, each opened under the channel's key, unless it is the one opened before.
    const qsizetype most = qsizetype(docs::kMaxOpenThreads + docs::kMaxResolvedThreads) * (docs::kMaxReplies + 1);
    QHash<quint64, const Talk*> known;
    for (const Talk& t : std::as_const(commentsAsLoaded_)) known.insert(t.info.id, &t);

    if (ok) {
        for (const QJsonValue& v : answer["comments"].toArray()) {
            if (comments_.size() >= most) break;

            Talk t;
            t.info = docs::Comment::fromJson(v.toObject());
            if (t.info.id == 0 || QString::number(t.info.pageId) != state_.open) continue;

            const auto before = known.constFind(t.info.id);
            if (before != known.constEnd() && (*before)->info.content == t.info.content) {
                t.words = (*before)->words;
            } else {
                t.words = text_::CommentWords::fromJson(QJsonDocument::fromJson(docs_.unwrap(t.info.content, state_.channel).toUtf8()).object());
                if (t.words.text.isEmpty() && t.words.quote.isEmpty()) t.words.text = text("label.docsCommentUnreadable");
            }
            comments_.append(t);
        }
    }

    // The next page, while the server has one and the most this page keeps is not yet reached.
    static constexpr int kMostPages = 64;
    const QString next = answer["after"].toString();
    const bool digits = !next.isEmpty() && std::all_of(next.cbegin(), next.cend(), [](QChar c) { return c.isDigit(); });
    if (ok && answer["more"].toBool() && digits && next != commentsAfter_ && comments_.size() < most && ++commentsPages_ < kMostPages) {
        commentsPaging_ = true;
        commentsAfter_ = next;
        requestComments(next);
        return;
    }

    commentsAsLoaded_.clear();
    commentsAfter_.clear();
    commentsPages_ = 0;
    refreshHighlights();
    emit changed();
}

void DocsCommentsController::refreshHighlights() {
    stale_.clear();
    where_.clear();
    DocsPageView* view = context_.page->docsView()->page();
    if (!docs_.isOpen() || state_.open.isEmpty() || state_.open != commentsPage_) {
        view->setHighlights({});
        return;
    }

    // Each open thread's text where it is now; one no longer there is noted, not marked.
    const QStringList texts = view->blockTexts();
    QVector<DocsPageView::Highlight> marks;
    for (const Talk& t : std::as_const(comments_)) {
        if (!t.info.isThread() || t.info.resolved || t.words.block < 0) continue;

        const QString id = QString::number(t.info.id);
        const QPair<int, int> at = text_::findQuote(texts, t.words.block, t.words.from, t.words.quote);
        if (at.first < 0) {
            stale_.insert(id);
            continue;
        }
        where_.insert(id, at);
        marks.append({ id, at.first, at.second, int(t.words.quote.size()), t.info.kind == docs::Comment::Suggestion });
    }
    view->setHighlights(marks);
}

void DocsCommentsController::fillTab() {
    // What is said about it: the open threads counted on the tab.
    int open = 0;
    for (const Talk& t : std::as_const(comments_)) open += t.info.isThread() && !t.info.resolved ? 1 : 0;
    commentsTab_ = panel_->addTab(open > 0 ? text("tab.docsCommentsCount").arg(open) : text("tab.docsComments"), QStringLiteral("comments"));
    QVBoxLayout* into = panel_->addSection(QString(), commentsTab_);

    const quint64 me = context_.session->user().userId();
    const bool editor = docs_.canEditPage(state_.open);
    const bool moderator = docs_.may(ChannelAction::ManageItems);
    UsersTreeModel* users = context_.ui->getUsersTreeModel();

    const auto entryOf = [&](const Talk& t) {
        DocsThreadCard::Entry e;
        e.id = QString::number(t.info.id);
        e.author = docs_.nameOf(t.info.authorId);
        const QString username = users->usernameOf(t.info.authorId);
        e.avatar = synapsys::ui::avatar::of(username.isEmpty() ? e.author : username, users->avatarOf(t.info.authorId), 22);
        e.when = synapsys::ui::TimeText::ago(t.info.createdAtMs);
        e.text = t.words.text;
        e.deletable = t.info.authorId == me || moderator;
        return e;
    };

    // Threads with their replies, in page order: where their text is now, the ones whose text is gone last.
    QVector<const Talk*> threads;
    QHash<quint64, QVector<const Talk*>> replies;
    for (const Talk& t : std::as_const(comments_)) {
        if (t.info.isThread()) threads.append(&t);
        else replies[t.info.threadId].append(&t);
    }
    std::stable_sort(threads.begin(), threads.end(), [this](const Talk* a, const Talk* b) {
        const QPair<int, int> none{ INT_MAX, INT_MAX };
        return where_.value(QString::number(a->info.id), none) < where_.value(QString::number(b->info.id), none);
    });

    int resolved = 0;
    const auto addCard = [&](const Talk* t) {
        DocsThreadCard::Thread c;
        c.id = QString::number(t->info.id);
        c.suggestion = t->info.kind == docs::Comment::Suggestion;
        c.state = t->info.state;
        c.resolved = t->info.resolved;
        c.stale = stale_.contains(c.id);
        c.quote = t->words.quote;
        c.replacement = t->words.replacement;
        c.first = entryOf(*t);
        for (const Talk* r : replies.value(t->info.id)) c.replies.append(entryOf(*r));
        c.canReply = canComment();
        c.canResolve = t->info.authorId == me || editor;
        c.canSettle = editor;

        auto* card = new DocsThreadCard(c, panel_);
        card->setCurrent(c.id == currentThread_);
        connect(card, &DocsThreadCard::activated, this, [this](const QString& id) {
            // The text it is about, on the page.
            currentThread_ = id;
            for (DocsThreadCard* other : panel_->findChildren<DocsThreadCard*>()) other->setCurrent(other->threadId() == id);
            if (where_.contains(id)) {
                DocsView* view = context_.page->docsView();
                const int y = view->page()->yOf(where_.value(id).first, where_.value(id).second);
                if (y >= 0) view->scrollPageTo(std::max(0, y - 48));
            }
        });
        connect(card, &DocsThreadCard::replyRequested, this, [this, quote = c.quote](const QString& id) {
            writeComment(id, quote, -1, 0, false);
        });
        connect(card, &DocsThreadCard::resolveRequested, this, [this](const QString& id, bool on) {
            context_.send(MAGIC_DOCS_COMMENT_RESOLVE, QJsonObject{ {"commentId", id}, {"resolved", on} });
        });
        connect(card, &DocsThreadCard::settleRequested, this, [this](const QString& id, bool accepted) {
            if (accepted) emit acceptRequested(id);
            else context_.send(MAGIC_DOCS_SUGGESTION_SETTLE, QJsonObject{ {"commentId", id}, {"accepted", false} });
        });
        connect(card, &DocsThreadCard::deleteRequested, this, [this](const QString& id) {
            synapsys::ui::askToConfirm(context_.page->window(), text("label.docsDeleteCommentTitle"), text("label.docsDeleteCommentBody"),
                                       [this, id] { context_.send(MAGIC_DOCS_COMMENT_DELETE, QJsonObject{ {"commentId", id} }); });
        });
        into->addWidget(card);
    };

    for (const Talk* t : std::as_const(threads)) {
        if (t->info.resolved) ++resolved;
        else addCard(t);
    }

    // The resolved ones, counted, and shown on asking.
    if (resolved > 0) {
        QPushButton* toggle = linkButton(text(showResolved_ ? "button.docsHideResolved" : "button.docsShowResolved").arg(resolved), panel_);
        toggle->setProperty("current", false);
        connect(toggle, &QPushButton::clicked, this, [this] {
            showResolved_ = !showResolved_;
            emit changed();
        });
        into->addWidget(toggle, 0, Qt::AlignLeft);
        if (showResolved_)
            for (const Talk* t : std::as_const(threads))
                if (t->info.resolved) addCard(t);
    }

    // How to start one, for whoever may.
    if (threads.isEmpty()) into->addWidget(plainLabel(text("label.docsNoComments"), "sidePanelMuted", panel_));
    if (canComment()) into->addWidget(plainLabel(text("label.docsCommentHint"), "sidePanelMuted", panel_));
}

void DocsCommentsController::writeComment(const QString& threadId, const QString& quote, int block, int from, bool suggestion) {
    if (!canComment()) return;
    if (threadId.isEmpty() && quote.size() > docs::kMaxQuoteChars) {
        context_.prompts->warn(text("messageBox.docsCommentFailed.title"), text("label.docsQuoteTooLong").arg(docs::kMaxQuoteChars));
        return;
    }

    const auto kind = suggestion ? DocsCommentDialog::Kind::Suggestion
                    : threadId.isEmpty() ? DocsCommentDialog::Kind::Comment : DocsCommentDialog::Kind::Reply;
    auto* dialog = new DocsCommentDialog(kind, quote);
    connect(dialog, &QDialog::accepted, this, [this, dialog, threadId, quote, block, from, suggestion,
                                               channel = state_.channel, pageId = state_.open] {
        if (channel != state_.channel || pageId != state_.open || !canComment()) return;

        // Sealed as one: what it says, and for a new thread the text it is about.
        text_::CommentWords words;
        words.text = dialog->words();
        if (threadId.isEmpty()) {
            words.quote = quote;
            words.block = block;
            words.from = from;
        }
        if (suggestion) words.replacement = dialog->replacement();
        const QString sealed = context_.messages->wrap(state_.channel, QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact)));
        if (sealed.isEmpty()) return;
        if (sealed.size() > docs::kMaxSealedCommentChars) {
            context_.prompts->warn(text("messageBox.docsCommentFailed.title"), text("label.docsCommentTooLongSealed"));
            return;
        }

        context_.send(MAGIC_DOCS_COMMENT_ADD, QJsonObject{ {"pageId", pageId}, {"threadId", threadId.isEmpty() ? QStringLiteral("0") : threadId},
                                                  {"kind", suggestion ? int(docs::Comment::Suggestion) : int(docs::Comment::Note)},
                                                  {"content", sealed} });
    });
    synapsys::ui::Overlay::open(dialog, context_.page->window());
}

void DocsCommentsController::goToThread(const QString& id) {
    if (!docs_.isOpen() || commentsTab_ < 0) return;

    // A resolved one shown, if it is one.
    const Talk* it = find(id);
    if (!it) return;
    currentThread_ = id;
    if (it->info.resolved) showResolved_ = true;
    emit changed();

    panel_->showTab(commentsTab_);

    // The panel's old cards wait to be deleted and are listed before the new ones: the last is the one that stays.
    QPointer<DocsThreadCard> found;
    for (DocsThreadCard* card : panel_->findChildren<DocsThreadCard*>())
        if (card->threadId() == id) found = card;

    // After the panel is laid out, so where the card is is known.
    if (found) QTimer::singleShot(0, found, [this, found] { if (found) panel_->reveal(found); });
}

}
