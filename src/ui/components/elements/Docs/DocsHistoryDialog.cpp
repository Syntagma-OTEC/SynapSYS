#include "DocsHistoryDialog.h"

#include "src/content/LineDiff.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>

namespace diff = synapsys::utils::diff;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("DocsHistoryDialog", key); }

    constexpr int kVersionRole = Qt::UserRole + 1;

    /** @return A version as the comparison reads it: its title on a line of its own, then its words. */
    QString comparable(const DocsPageView::Content& c) {
        return QStringLiteral("# ") + c.title + QStringLiteral("\n\n") + c.body;
    }
}

DocsHistoryDialog::DocsHistoryDialog(const QString& pageTitle, int current, bool canRestore, QWidget* parent)
    : QDialog(parent), current_(current), canRestore_(canRestore) {
    setObjectName(QStringLiteral("docsHistoryDialog"));
    setWindowTitle(text("dialog.docsHistory.title").arg(pageTitle));
    setMinimumSize(900, 600);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(10);

    auto* split = new QHBoxLayout;
    split->setSpacing(12);

    // The versions, newest first.
    auto* left = new QVBoxLayout;
    left->setSpacing(6);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("docsVersions"));
    list_->setFixedWidth(240);
    left->addWidget(list_, 1);

    more_ = new QPushButton(text("button.docsOlderVersions"), this);
    more_->setProperty("class", QStringLiteral("link"));
    more_->setCursor(Qt::PointingHandCursor);
    more_->hide();
    left->addWidget(more_);
    split->addLayout(left);

    // The one picked: as it read, or what changed in it.
    auto* right = new QVBoxLayout;
    right->setSpacing(6);

    auto* modes = new QHBoxLayout;
    modes->setSpacing(4);

    asPage_ = new QPushButton(text("button.docsAsPage"), this);
    asChanges_ = new QPushButton(text("button.docsAsChanges"), this);

    auto* group = new QButtonGroup(this);
    for (QPushButton* b : { asPage_, asChanges_ }) {
        b->setObjectName(QStringLiteral("docsMode"));
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        group->addButton(b);
        modes->addWidget(b);
    }

    asPage_->setChecked(true);
    modes->addStretch(1);
    right->addLayout(modes);

    views_ = new QStackedWidget(this);

    pageScroll_ = new QScrollArea(views_);
    pageScroll_->setObjectName(QStringLiteral("docsPageScroll"));
    pageScroll_->setWidgetResizable(true);
    pageScroll_->setFrameShape(QFrame::NoFrame);

    // Nothing of its own over the rounded panel behind it.
    pageScroll_->viewport()->setAutoFillBackground(false);
    page_ = new DocsPageView(pageScroll_);
    pageScroll_->setWidget(page_);
    views_->addWidget(pageScroll_);

    changes_ = new QTextEdit(views_);
    changes_->setObjectName(QStringLiteral("docsChanges"));
    changes_->setReadOnly(true);
    changes_->setAcceptRichText(false);
    changes_->setLineWrapMode(QTextEdit::WidgetWidth);
    views_->addWidget(changes_);

    note_ = new QLabel(views_);
    note_->setObjectName(QStringLiteral("docsEmptyHint"));
    note_->setAlignment(Qt::AlignCenter);
    note_->setWordWrap(true);
    note_->setTextFormat(Qt::PlainText);
    views_->addWidget(note_);

    right->addWidget(views_, 1);
    split->addLayout(right, 1);
    root->addLayout(split, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    restore_ = buttons->addButton(text("button.docsRestore"), QDialogButtonBox::ActionRole);
    restore_->setVisible(canRestore_);
    restore_->setEnabled(false);

    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* item) {
        shown_ = item ? item->data(kVersionRole).toInt() : 0;
        if (shown_ > 0) want(shown_);
        refresh();
    });

    connect(more_, &QPushButton::clicked, this, &DocsHistoryDialog::moreWanted);
    connect(asPage_, &QPushButton::clicked, this, &DocsHistoryDialog::refresh);
    connect(asChanges_, &QPushButton::clicked, this, &DocsHistoryDialog::refresh);
    connect(restore_, &QPushButton::clicked, this, [this] {
        if (shown_ > 0 && shown_ != current_) emit restoreRequested(shown_);
    });
}

void DocsHistoryDialog::addEntries(const QVector<Entry>& entries, bool more) {
    for (const Entry& e : entries) {
        auto* item = new QListWidgetItem(e.label, list_);
        item->setData(kVersionRole, e.version);
    }
    more_->setVisible(more);
}

void DocsHistoryDialog::setVersion(int version, const DocsPageView::Content& content) {
    contents_.insert(version, content);
    if (version == shown_ || version == shown_ - 1) refresh();
}

void DocsHistoryDialog::setVersionMissing(int version, const QString& why) {
    missing_.insert(version, why);
    if (version == shown_ || version == shown_ - 1) refresh();
}

void DocsHistoryDialog::pick(int version) {
    for (int i = 0; i < list_->count(); ++i)
        if (version == 0 || list_->item(i)->data(kVersionRole).toInt() == version) {
            list_->setCurrentRow(i);
            return;
        }
}

void DocsHistoryDialog::want(int version) {
    if (contents_.contains(version) || missing_.contains(version) || asked_.contains(version)) return;

    asked_.insert(version);
    emit versionWanted(version);
}

void DocsHistoryDialog::refresh() {
    restore_->setEnabled(canRestore_ && shown_ > 0 && shown_ != current_ && contents_.contains(shown_));

    if (shown_ <= 0) {
        note_->setText(QString());
        views_->setCurrentWidget(note_);
        return;
    }

    if (missing_.contains(shown_)) {
        note_->setText(missing_.value(shown_));
        views_->setCurrentWidget(note_);
        return;
    }

    if (!contents_.contains(shown_)) {
        note_->setText(text("label.docsLoading"));
        views_->setCurrentWidget(note_);
        return;
    }

    if (asPage_->isChecked()) {
        page_->setContent(contents_.value(shown_));
        views_->setCurrentWidget(pageScroll_);
        return;
    }

    // What changed: against the version before it, once that is here too.
    const int before = shown_ - 1;
    if (before <= 0 || missing_.contains(before)) {
        note_->setText(text("label.docsNothingBefore"));
        views_->setCurrentWidget(note_);
        return;
    }

    if (!contents_.contains(before)) {
        want(before);
        note_->setText(text("label.docsLoading"));
        views_->setCurrentWidget(note_);
        return;
    }

    const QPalette& pal = palette();
    QTextCharFormat same;
    same.setForeground(pal.text());

    QTextCharFormat added;
    added.setForeground(pal.text());
    added.setBackground(QColor(46, 160, 67, 70));

    QTextCharFormat removed;
    removed.setForeground(pal.text());
    removed.setBackground(QColor(248, 81, 73, 70));
    removed.setFontStrikeOut(true);

    changes_->clear();
    QTextCursor cursor(changes_->document());
    bool first = true;
    int firstChange = -1;

    for (const diff::Line& line : diff::lines(comparable(contents_.value(before)), comparable(contents_.value(shown_)))) {
        if (!first) cursor.insertBlock();
        first = false;

        const QTextCharFormat& format = line.kind == diff::Line::Kind::Added ? added
                                      : line.kind == diff::Line::Kind::Removed ? removed : same;
        const QString sign = line.kind == diff::Line::Kind::Added ? QStringLiteral("+ ")
                           : line.kind == diff::Line::Kind::Removed ? QStringLiteral("− ") : QStringLiteral("  ");

        if (firstChange < 0 && line.kind != diff::Line::Kind::Same) firstChange = cursor.block().position();
        cursor.insertText(sign + line.text, format);
    }

    // Opened where it first changed, a few lines of what came before above it, once it is laid out.
    views_->setCurrentWidget(changes_);
    QTimer::singleShot(0, changes_, [this, firstChange] {
        changes_->moveCursor(QTextCursor::End);
        QTextCursor at(changes_->document());
        if (firstChange >= 0) {
            at.setPosition(firstChange);
            at.movePosition(QTextCursor::PreviousBlock, QTextCursor::MoveAnchor, 3);
        }
        changes_->setTextCursor(at);
        changes_->ensureCursorVisible();
    });

    views_->setCurrentWidget(changes_);
}
