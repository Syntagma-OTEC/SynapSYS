#include "DocsComments.h"

#include "src/model/Docs.h"
#include "src/ui/Icons.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/ui/PlainText.h"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

namespace docs = synapsys::model::docs;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("DocsComments", key); }

    /** @return One line of someone's words, cut short with an ellipsis where it does not fit. */
    ElidedLabel* elided(const QString& words, const char* objectName, QWidget* parent) {
        auto* l = new ElidedLabel(parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setFullText(words);
        return l;
    }

    QLabel* plainLabel(const QString& words, const char* objectName, QWidget* parent, bool wrap = true) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(wrap);
        return l;
    }

    QPushButton* smallLink(const QString& words, QWidget* parent) {
        auto* b = new QPushButton(words, parent);
        b->setObjectName(QStringLiteral("docsCommentAction"));
        b->setProperty("class", "link");
        b->setCursor(Qt::PointingHandCursor);
        return b;
    }

    /** @return @p words on one line, for a quote: its line breaks as spaces. */
    QString oneLine(const QString& words) {
        return QString(words).replace(QLatin1Char('\n'), QLatin1Char(' ')).simplified();
    }
}

// --- The pop-up --------------------------------------------------------------------

DocsCommentDialog::DocsCommentDialog(Kind kind, const QString& quote, QWidget* parent)
    : QDialog(parent), kind_(kind), quote_(quote) {
    setObjectName(QStringLiteral("docsCommentDialog"));
    setWindowTitle(text(kind == Kind::Suggestion ? "dialog.docsSuggest.title"
                        : kind == Kind::Reply ? "dialog.docsReply.title" : "dialog.docsComment.title"));
    setMinimumWidth(440);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    // What it is about, as the page shows it.
    if (!quote.isEmpty() && kind != Kind::Suggestion) {
        root->addWidget(elided(oneLine(quote), "docsCommentQuote", this));
    }

    // A suggestion: the text as it would read, then why.
    if (kind == Kind::Suggestion) {
        root->addWidget(plainLabel(text("label.docsSuggestNewText"), "docsCommentLabel", this));
        replacement_ = new QPlainTextEdit(this);
        replacement_->setObjectName(QStringLiteral("docsCommentEdit"));
        replacement_->setPlainText(quote);
        replacement_->setTabChangesFocus(true);
        replacement_->setFixedHeight(96);
        root->addWidget(replacement_);
        root->addWidget(plainLabel(text("label.docsSuggestWhy"), "docsCommentLabel", this));
    }

    words_ = new QPlainTextEdit(this);
    words_->setObjectName(QStringLiteral("docsCommentEdit"));
    words_->setPlaceholderText(text(kind == Kind::Suggestion ? "placeholder.docsSuggestWhy"
                                    : kind == Kind::Reply ? "placeholder.docsReply" : "placeholder.docsComment"));
    words_->setTabChangesFocus(true);
    words_->setFixedHeight(kind == Kind::Suggestion ? 64 : 96);
    root->addWidget(words_);

    problem_ = plainLabel(QString(), "docsCommentProblem", this);
    problem_->hide();
    root->addWidget(problem_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    send_ = buttons->addButton(text(kind == Kind::Suggestion ? "button.docsSuggest"
                                    : kind == Kind::Reply ? "button.docsReply" : "button.docsComment"),
                               QDialogButtonBox::AcceptRole);
    send_->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    connect(words_, &QPlainTextEdit::textChanged, this, &DocsCommentDialog::refresh);
    if (replacement_) connect(replacement_, &QPlainTextEdit::textChanged, this, &DocsCommentDialog::refresh);
    refresh();

    QPlainTextEdit* first = replacement_ ? replacement_ : words_;
    first->setFocus();
    if (replacement_) replacement_->selectAll();
}

QString DocsCommentDialog::words() const {
    return words_->toPlainText().trimmed();
}

QString DocsCommentDialog::replacement() const {
    return replacement_ ? replacement_->toPlainText() : QString();
}

void DocsCommentDialog::refresh() {
    // Something to say, within what one comment holds; a suggestion that changes something.
    QString problem;
    if (words_->toPlainText().size() > docs::kMaxCommentChars || replacement().size() > docs::kMaxCommentChars)
        problem = text("label.docsCommentTooLong").arg(docs::kMaxCommentChars);

    const bool said = kind_ == Kind::Suggestion ? replacement() != quote_ : !words().isEmpty();
    problem_->setText(problem);
    problem_->setVisible(!problem.isEmpty());
    send_->setEnabled(said && problem.isEmpty());
}

// --- A thread's card ---------------------------------------------------------------------

DocsThreadCard::DocsThreadCard(const Thread& thread, QWidget* parent) : QFrame(parent), id_(thread.id) {
    setObjectName(QStringLiteral("docsThread"));
    setProperty("suggestion", thread.suggestion);
    setProperty("resolved", thread.resolved);
    setProperty("current", false);
    setAttribute(Qt::WA_StyledBackground, true);
    setCursor(Qt::PointingHandCursor);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(12, 10, 12, 10);
    column->setSpacing(6);

    // A note: the text it is about, quoted on one line, and changed if it no longer is on the page.
    if (!thread.suggestion && !thread.quote.isEmpty()) {
        column->addWidget(elided(oneLine(thread.quote), "docsThreadQuote", this));
    }

    // Who suggests, and what: the old text struck through, then the new.
    if (thread.suggestion) {
        auto* head = new QHBoxLayout;
        head->setSpacing(8);
        auto* avatar = new QLabel(this);
        avatar->setObjectName(QStringLiteral("docsThreadAvatar"));
        avatar->setPixmap(thread.first.avatar);
        avatar->setFixedSize(22, 22);
        head->addWidget(avatar);
        head->addWidget(elided(text("label.docsSuggests").arg(thread.first.author), "docsThreadAuthor", this), 1);
        head->addWidget(plainLabel(thread.first.when, "docsThreadWhen", this, false));
        column->addLayout(head);

        auto* change = new QLabel(this);
        change->setObjectName(QStringLiteral("docsThreadChange"));
        change->setWordWrap(true);
        change->setTextFormat(Qt::RichText);
        const QString removed = thread.replacement.isEmpty() ? text("label.docsSuggestRemoved") : thread.replacement;
        change->setText(QStringLiteral("<s>%1</s> → <span>%2</span>")
                            .arg(oneLine(thread.quote).toHtmlEscaped(), oneLine(removed).toHtmlEscaped()));
        column->addWidget(change);
        if (!thread.first.text.isEmpty()) column->addWidget(plainLabel(thread.first.text, "docsThreadText", this));
    } else {
        column->addWidget(entryWidget(thread.first, false));
    }

    if (thread.stale) column->addWidget(plainLabel(text("label.docsQuoteChanged"), "docsThreadNote", this));
    if (thread.suggestion && thread.state != docs::Comment::Open)
        column->addWidget(plainLabel(text(thread.state == docs::Comment::Accepted ? "label.docsSuggestAccepted" : "label.docsSuggestRejected"),
                                     "docsThreadNote", this));

    for (const Entry& reply : thread.replies) column->addWidget(entryWidget(reply, true));

    // What may be done: accepting or rejecting an open suggestion; replying and resolving.
    auto* actions = new QHBoxLayout;
    actions->setSpacing(12);
    if (thread.suggestion && thread.state == docs::Comment::Open && thread.canSettle) {
        QPushButton* accept = new QPushButton(text("button.docsAccept"), this);
        accept->setObjectName(QStringLiteral("docsAccept"));
        accept->setCursor(Qt::PointingHandCursor);
        connect(accept, &QPushButton::clicked, this, [this] { emit settleRequested(id_, true); });
        QPushButton* reject = new QPushButton(text("button.docsReject"), this);
        reject->setProperty("class", "secondary");
        reject->setCursor(Qt::PointingHandCursor);
        connect(reject, &QPushButton::clicked, this, [this] { emit settleRequested(id_, false); });
        actions->setSpacing(8);
        actions->addWidget(accept);
        actions->addWidget(reject);
    }
    if (thread.canReply && !thread.resolved) {
        QPushButton* reply = smallLink(text("button.docsReplyLink"), this);
        connect(reply, &QPushButton::clicked, this, [this] { emit replyRequested(id_); });
        actions->addWidget(reply);
    }
    if (thread.canResolve && !thread.suggestion) {
        QPushButton* resolve = smallLink(text(thread.resolved ? "button.docsReopen" : "button.docsResolve"), this);
        connect(resolve, &QPushButton::clicked, this, [this, resolved = thread.resolved] { emit resolveRequested(id_, !resolved); });
        actions->addWidget(resolve);
    }
    actions->addStretch(1);
    if (actions->count() > 1) column->addLayout(actions);
    else delete actions;
}

QWidget* DocsThreadCard::entryWidget(const Entry& entry, bool reply) {
    auto* box = new QWidget(this);
    box->setObjectName(QString::fromLatin1(reply ? "docsThreadReply" : "docsThreadEntry"));
    auto* column = new QVBoxLayout(box);
    column->setContentsMargins(reply ? 12 : 0, reply ? 4 : 0, 0, 0);
    column->setSpacing(4);

    auto* head = new QHBoxLayout;
    head->setSpacing(8);
    auto* avatar = new QLabel(box);
    avatar->setObjectName(QStringLiteral("docsThreadAvatar"));
    avatar->setPixmap(entry.avatar);
    avatar->setFixedSize(22, 22);
    head->addWidget(avatar);
    head->addWidget(elided(entry.author, "docsThreadAuthor", box));
    head->addWidget(plainLabel(entry.when, "docsThreadWhen", box, false), 1);

    // Its own menu, to remove it: the thread with its replies for the first.
    if (entry.deletable) {
        auto* more = new QToolButton(box);
        more->setObjectName(QStringLiteral("docsThreadMore"));
        more->setIcon(synapsys::ui::themedIcon(u"more"));
        more->setIconSize(QSize(14, 14));
        more->setFixedSize(22, 22);
        more->setAutoRaise(true);
        more->setCursor(Qt::PointingHandCursor);
        more->setToolTip(text("tooltip.docsCommentMenu"));
        connect(more, &QToolButton::clicked, this, [this, more, id = entry.id, reply] {
            // Heap menu, shown without waiting: it goes with its parent if the panel is closed under it.
            auto* menu = new QMenu(more);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            connect(menu->addAction(text(reply ? "menu.docsDeleteReply" : "menu.docsDeleteThread")), &QAction::triggered,
                    this, [this, id] { emit deleteRequested(id); });
            menu->popup(more->mapToGlobal(QPoint(0, more->height())));
        });
        head->addWidget(more);
    }
    column->addLayout(head);
    column->addWidget(plainLabel(entry.text, "docsThreadText", box));
    return box;
}

void DocsThreadCard::setCurrent(bool current) {
    if (property("current").toBool() == current) return;
    setProperty("current", current);
    style()->unpolish(this);
    style()->polish(this);
}

void DocsThreadCard::mouseReleaseEvent(QMouseEvent* event) {
    QFrame::mouseReleaseEvent(event);
    if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint())) emit activated(id_);
}
