#include "ForumDialogs.h"
#include "src/theme/Typography.h"

#include "src/model/Post.h"
#include "src/ui/PlainText.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace f = synapsys::model::forum;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("ForumDialogs", key); }

    /** @brief The longest a post's words may be, beside its title, once sealed in a message. */
    constexpr int kMaxBodyChars = 6000;
    /** @brief The most files a post carries, as a message does. */
    constexpr int kMaxFiles = 10;

    QLabel* sectionLabel(const QString& words, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QStringLiteral("createChannelSection"));
        l->setTextFormat(Qt::PlainText);
        return l;
    }

    QLabel* noteLabel(const QString& words, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QStringLiteral("createChannelWhere"));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }

    /** @brief Keeps a plain text field to a number of characters, cutting what is pasted past it. */
    void limitPlainText(QPlainTextEdit* edit, int max) {
        QObject::connect(edit, &QPlainTextEdit::textChanged, edit, [edit, max] {
            const QString words = edit->toPlainText();
            if (words.size() <= max) return;

            const QSignalBlocker hold(edit);
            edit->setPlainText(words.left(max));
            edit->moveCursor(QTextCursor::End);
        });
    }

    /**
     * @class StatePill
     * @brief ANSWERED or SOLVED as the forum's list paints it: bold small words on their color, faintly filled.
     */
    class StatePill : public QWidget {
    public:
        StatePill(const QString& words, QWidget* parent) : QWidget(parent), words_(words) {
            QFont f = font();
            f = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, f);
            f.setBold(true);
            setFont(f);
            setFixedSize(QFontMetrics(f).horizontalAdvance(words_) + 14, 18);
            setAccessibleName(words_);
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            const QColor green = synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-online"));
            QColor fill = green;
            fill.setAlpha(40);
            p.setPen(Qt::NoPen);
            p.setBrush(fill);
            p.drawRoundedRect(rect(), 4, 4);
            p.setPen(green);
            p.drawText(rect(), Qt::AlignCenter, words_);
        }

    private:
        QString words_;
    };

    /** @brief A post found, on one line: its title, whether it is answered or solved, its replies. */
    QWidget* postLine(const QString& title, bool solved, int replies, bool answers, QWidget* parent) {
        auto* row = new QWidget(parent);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(10);

        auto* name = new ElidedLabel(row);
        name->setObjectName(QStringLiteral("forumFoundTitle"));
        name->setFullText(title);
        name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        line->addWidget(name, 1);

        if (solved) line->addWidget(new StatePill(answers ? text("label.foundAnswered") : text("label.foundSolved"), row), 0, Qt::AlignVCenter);

        auto* count = new QLabel(replies == 1 ? text("label.foundOneReply") : text("label.foundReplies").arg(replies), row);
        count->setObjectName(QStringLiteral("forumFoundCount"));
        line->addWidget(count);
        return row;
    }

    /** @return A tag's id that no tag in @p taken has: lower-case letters and digits, as the server takes them. */
    QString freshTagId(const QStringList& taken) {
        static const char kAlphabet[] = "abcdefghijklmnopqrstuvwxyz0123456789";
        for (;;) {
            QString id;
            for (int i = 0; i < 8; ++i) id += QLatin1Char(kAlphabet[QRandomGenerator::system()->bounded(36)]);
            if (!taken.contains(id)) return id;
        }
    }
}

// --- A post ---

ForumPostDialog::ForumPostDialog(const QVector<QPair<QString, QString>>& tags, const QString& title, const QString& body,
                                 const QStringList& chosen, bool editing, QWidget* parent)
    : QDialog(parent), hasTags_(!tags.isEmpty()), editing_(editing) {
    setObjectName(QStringLiteral("forumPostDialog"));
    setWindowTitle(editing ? text("dialog.editForumPost.title") : text("dialog.newForumPost.title"));
    setMinimumSize(580, 520);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    root->addWidget(sectionLabel(text("label.forumPostTitle"), this));
    title_ = new QLineEdit(title, this);
    title_->setMaxLength(synapsys::model::posts::kMaxTitleChars);
    title_->setPlaceholderText(text("placeholder.forumPostTitle"));
    root->addWidget(title_);

    // Posts like it, once looked for: under the title, while it is typed.
    if (!editing) {
        similar_ = new QWidget(this);
        similar_->setObjectName(QStringLiteral("forumSimilar"));
        auto* column = new QVBoxLayout(similar_);
        column->setContentsMargins(0, 2, 0, 2);
        column->setSpacing(6);
        similarHead_ = sectionLabel(QString(), similar_);
        column->addWidget(similarHead_);
        similarRows_ = new QVBoxLayout;
        similarRows_->setSpacing(6);
        column->addLayout(similarRows_);
        column->addWidget(noteLabel(text("label.similarNote"), similar_));
        similar_->hide();
        root->addWidget(similar_);
    }

    // Its tags: chips to pick, at least one where the forum has any, five at most.
    if (hasTags_) {
        root->addWidget(sectionLabel(text("label.forumPostTags"), this));

        auto* chips = new QWidget(this);
        chips->setObjectName(QStringLiteral("forumPostTags"));

        auto* row = new QHBoxLayout(chips);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(6);

        tagGroup_ = new QButtonGroup(this);
        tagGroup_->setExclusive(false);

        for (const auto& t : tags) {
            // A moderator's text: every '&' in it shown, none a shortcut.
            auto* b = new QPushButton(synapsys::ui::literalMnemonic(t.second), chips);
            b->setObjectName(QStringLiteral("forumTag"));
            b->setCheckable(true);
            b->setChecked(chosen.contains(t.first));
            b->setCursor(Qt::PointingHandCursor);
            b->setProperty("tagId", t.first);
            tagGroup_->addButton(b);
            row->addWidget(b);
        }

        row->addStretch(1);

        connect(tagGroup_, &QButtonGroup::buttonToggled, this, [this](QAbstractButton* button, bool on) {
            // No more than a post may carry.
            if (on && this->tags().size() > f::kMaxTagsPerPost) {
                const QSignalBlocker hold(tagGroup_);
                button->setChecked(false);
            }

            refresh();
        });

        root->addWidget(chips);

        tagNote_ = noteLabel(text("label.forumPostTagsNote").arg(f::kMaxTagsPerPost), this);
        root->addWidget(tagNote_);
    }

    root->addWidget(sectionLabel(text("label.forumPostBody"), this));
    body_ = new QPlainTextEdit(body, this);
    body_->setPlaceholderText(text("placeholder.forumPostBody"));
    limitPlainText(body_, kMaxBodyChars);

    connect(body_, &QPlainTextEdit::textChanged, this, &ForumPostDialog::refresh);
    root->addWidget(body_, 1);

    // What a new post carries: pictures, videos, files. A post being changed keeps what it has.
    root->addWidget(sectionLabel(text("label.forumPostFiles"), this));
    if (editing) {
        root->addWidget(noteLabel(text("label.forumPostFilesKept"), this));
    } else {
        fileList_ = new QWidget(this);
        fileList_->setObjectName(QStringLiteral("forumPostFiles"));
        fileRows_ = new QVBoxLayout(fileList_);
        fileRows_->setContentsMargins(0, 0, 0, 0);
        fileRows_->setSpacing(2);

        root->addWidget(fileList_);

        auto* attach = new QPushButton(text("button.attachFiles"), this);
        attach->setProperty("class", QStringLiteral("link"));
        attach->setCursor(Qt::PointingHandCursor);

        connect(attach, &QPushButton::clicked, this, [this] {
            QSettings settings;
            const QString start = settings.value(QStringLiteral("composer/attachDir"),
                                                 QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();
            const QStringList picked = QFileDialog::getOpenFileNames(this, text("dialog.attachFiles.title"), start);
            if (picked.isEmpty()) return;

            settings.setValue(QStringLiteral("composer/attachDir"), QFileInfo(picked.first()).absolutePath());

            for (const QString& path : picked)
                if (!files_.contains(path) && files_.size() < kMaxFiles) files_ << path;
            showFiles();
        });

        auto* attachRow = new QHBoxLayout;
        attachRow->addWidget(attach);
        attachRow->addStretch(1);
        root->addLayout(attachRow);

        showFiles();
    }

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    post_ = buttons->addButton(editing ? text("button.saveForumPost") : text("button.publishForumPost"), QDialogButtonBox::AcceptRole);
    post_->setDefault(true);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(title_, &QLineEdit::textChanged, this, &ForumPostDialog::refresh);

    root->addWidget(buttons);

    refresh();
    title_->setFocus();
}

QString ForumPostDialog::title() const {
    return title_->text().simplified().left(synapsys::model::posts::kMaxTitleChars);
}

QString ForumPostDialog::body() const {
    return body_->toPlainText().trimmed().left(kMaxBodyChars);
}

QStringList ForumPostDialog::tags() const {
    QStringList ids;
    if (!tagGroup_) return ids;

    for (QAbstractButton* b : tagGroup_->buttons())
        if (b->isChecked()) ids << b->property("tagId").toString();
    return ids;
}

void ForumPostDialog::offerSimilar(bool answers) {
    if (editing_ || similarPause_) return;
    answers_ = answers;
    if (answers) setWindowTitle(text("dialog.newQuestion.title"));

    // Asked for once a pause in typing settles it, and only for a title long enough to say something.
    similarPause_ = new QTimer(this);
    similarPause_->setSingleShot(true);
    similarPause_->setInterval(400);
    connect(similarPause_, &QTimer::timeout, this, [this] {
        askedFor_ = title_->text().trimmed();
        emit similarWanted(askedFor_);
    });
    connect(title_, &QLineEdit::textChanged, this, [this] {
        const QString now = title_->text().trimmed();
        if (now.size() >= f::kSimilarMinChars) {
            similarPause_->start();
            return;
        }
        similarPause_->stop();
        askedFor_.clear();
        setSimilar(QString(), {});
    });
}

void ForumPostDialog::setSimilar(const QString& title, const QVector<Similar>& posts) {
    if (!similar_ || title != askedFor_ || (!title.isEmpty() && title != title_->text().trimmed())) return;

    while (QLayoutItem* item = similarRows_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }

    similar_->setVisible(!posts.isEmpty());
    if (post_) post_->setText(posts.isEmpty() ? text("button.publishForumPost") : text("button.postAnyway"));
    if (posts.isEmpty()) return;

    similarHead_->setText((answers_ ? text("label.similarQuestions") : text("label.similarPosts")).arg(posts.size()));
    for (const Similar& p : posts) {
        auto* row = new QFrame(similar_);
        row->setObjectName(QStringLiteral("forumSimilarRow"));
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(10, 4, 4, 4);
        line->setSpacing(10);
        line->addWidget(postLine(p.title, p.solved, p.replies, answers_, row), 1);

        auto* open = new QPushButton(text("button.openSimilar"), row);
        open->setProperty("class", QStringLiteral("secondary"));
        open->setCursor(Qt::PointingHandCursor);
        connect(open, &QPushButton::clicked, this, [this, id = p.id] { emit openRequested(id); });
        line->addWidget(open);
        similarRows_->addWidget(row);
    }
}

void ForumPostDialog::refresh() {
    // Called as fields fill in, which may be before the button it sets is made.
    if (!post_) return;

    const int picked = static_cast<int>(tags().size());
    post_->setEnabled(!title().isEmpty() && !body().isEmpty() && (!hasTags_ || (picked >= 1 && picked <= f::kMaxTagsPerPost)));
}

void ForumPostDialog::showFiles() {
    if (!fileRows_) return;

    while (QLayoutItem* item = fileRows_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }

    if (files_.isEmpty()) {
        fileRows_->addWidget(noteLabel(text("label.noFilesAttached"), fileList_));
        return;
    }

    for (const QString& path : std::as_const(files_)) {
        auto* row = new QWidget(fileList_);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        line->addWidget(noteLabel(QFileInfo(path).fileName(), row), 1);

        auto* drop = new QPushButton(text("button.removeFile"), row);
        drop->setProperty("class", QStringLiteral("link"));
        drop->setCursor(Qt::PointingHandCursor);

        connect(drop, &QPushButton::clicked, this, [this, path] {
            files_.removeAll(path);
            showFiles();
        });

        line->addWidget(drop);
        fileRows_->addWidget(row);
    }
}

// --- A forum's guidelines and tags ---

ForumSettingsDialog::ForumSettingsDialog(const f::SettingsText& current, bool qa, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("forumSettingsDialog"));
    setWindowTitle(text("dialog.forumSettings.title"));
    // As tall as what it holds: the pop-up scrolls it whole when the window is shorter.
    setMinimumWidth(520);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    root->addWidget(sectionLabel(text("label.forumGuidelines"), this));
    guidelines_ = new QPlainTextEdit(current.guidelines, this);
    guidelines_->setPlaceholderText(text("placeholder.forumGuidelines"));
    guidelines_->setMaximumHeight(120);
    limitPlainText(guidelines_, f::kMaxGuidelinesChars);
    root->addWidget(guidelines_);

    // Question and answer mode: replies are answers, voted on, the accepted one first.
    root->addWidget(sectionLabel(text("label.forumMode"), this));
    qa_ = new QCheckBox(text("checkbox.forumQa"), this);
    qa_->setChecked(qa);
    qa_->setCursor(Qt::PointingHandCursor);
    root->addWidget(qa_);
    root->addWidget(noteLabel(text("label.forumQaNote"), this));

    root->addWidget(sectionLabel(text("label.forumTags"), this));
    root->addWidget(noteLabel(text("label.forumTagsNote"), this));

    auto* inner = new QWidget(this);
    inner->setObjectName(QStringLiteral("formBuilderInner"));

    tagRows_ = new QVBoxLayout(inner);
    tagRows_->setContentsMargins(0, 0, 0, 0);
    tagRows_->setSpacing(6);
    tagRows_->addStretch(1);
    root->addWidget(inner);

    add_ = new QPushButton(text("button.addTag"), this);
    add_->setProperty("class", QStringLiteral("link"));
    add_->setCursor(Qt::PointingHandCursor);
    connect(add_, &QPushButton::clicked, this, [this] {
        QStringList taken;
        for (const TagRow* r : std::as_const(tags_)) taken << r->id;
        addTag(freshTagId(taken), QString());
        tags_.last()->name->setFocus();
    });

    // On a line that holds its height: a link's style lets it be squeezed, and a short window scrolls the pop-up instead.
    auto* addHolder = new QWidget(this);
    addHolder->setObjectName(QStringLiteral("formBuilderInner"));
    auto* addRow = new QHBoxLayout(addHolder);
    addRow->setContentsMargins(0, 0, 0, 0);
    addRow->addWidget(add_);
    addRow->addStretch(1);
    add_->ensurePolished();
    addHolder->setMinimumHeight(add_->sizeHint().height());
    root->addWidget(addHolder);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    save_ = buttons->addButton(text("button.saveForumSettings"), QDialogButtonBox::AcceptRole);
    save_->setDefault(true);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    root->addWidget(buttons);

    // The tags it has, once the buttons each one's row looks at are there.
    for (const auto& t : current.tags) addTag(t.id, t.name);
    refresh();
}

void ForumSettingsDialog::addTag(const QString& id, const QString& name) {
    auto* row = new TagRow;
    row->id = id;

    row->box = new QWidget(this);
    row->box->setObjectName(QStringLiteral("formChoiceRow"));

    auto* line = new QHBoxLayout(row->box);
    line->setContentsMargins(0, 0, 0, 0);

    row->name = new QLineEdit(name, row->box);
    row->name->setMaxLength(f::kMaxTagNameChars);
    row->name->setPlaceholderText(text("placeholder.tagName"));
    line->addWidget(row->name, 1);

    auto* remove = new QToolButton(row->box);
    remove->setText(QStringLiteral("✕"));
    remove->setAutoRaise(true);
    remove->setCursor(Qt::PointingHandCursor);
    remove->setAccessibleName(text("button.removeTag"));

    line->addWidget(remove);

    connect(remove, &QToolButton::clicked, this, [this, row] {
        tags_.removeOne(row);
        row->box->deleteLater();
        delete row;
        refresh();
    });

    connect(row->name, &QLineEdit::textChanged, this, &ForumSettingsDialog::refresh);

    tagRows_->insertWidget(tagRows_->count() - 1, row->box);
    tags_.append(row);
    refresh();
}

void ForumSettingsDialog::refresh() {
    if (!add_ || !save_) return;

    add_->setEnabled(tags_.size() < f::kMaxTags);

    // Every tag named, each name once.
    QSet<QString> names;
    bool ok = true;

    for (const TagRow* r : std::as_const(tags_)) {
        const QString name = r->name->text().simplified().toCaseFolded();
        if (name.isEmpty() || names.contains(name)) ok = false;
        names.insert(name);
    }

    save_->setEnabled(ok);
}

f::SettingsText ForumSettingsDialog::settings() const {
    f::SettingsText s;
    s.guidelines = guidelines_->toPlainText().trimmed().left(f::kMaxGuidelinesChars);

    for (const TagRow* r : tags_) {
        const QString name = r->name->text().simplified().left(f::kMaxTagNameChars);
        if (!name.isEmpty() && f::isTagId(r->id)) s.tags.append({ r->id, name });
    }
    return s;
}

bool ForumSettingsDialog::qa() const {
    return qa_ && qa_->isChecked();
}

// --- Another post ---

ForumPostPickDialog::ForumPostPickDialog(const QString& title, const QString& note, const QString& action, bool answers, QWidget* parent)
    : QDialog(parent), answers_(answers) {
    setObjectName(QStringLiteral("forumPostPickDialog"));
    setWindowTitle(title);
    setMinimumWidth(460);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);
    root->addWidget(noteLabel(note, this));

    search_ = new QLineEdit(this);
    search_->setPlaceholderText(text("placeholder.findPost"));
    search_->setClearButtonEnabled(true);
    search_->setMaxLength(200);
    root->addWidget(search_);

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("formBuilderQuestions"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("formBuilderInner"));
    rows_ = new QVBoxLayout(inner);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(4);
    empty_ = noteLabel(text("label.findPostLoading"), inner);
    rows_->addWidget(empty_);
    rows_->addStretch(1);
    scroll->setWidget(inner);
    scroll->setMinimumHeight(240);
    root->addWidget(scroll, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    action_ = buttons->addButton(action, QDialogButtonBox::AcceptRole);
    action_->setEnabled(false);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] { if (!picked_.isEmpty()) accept(); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    // Asked for once typing settles.
    pause_ = new QTimer(this);
    pause_->setSingleShot(true);
    pause_->setInterval(300);
    connect(pause_, &QTimer::timeout, this, [this] { emit queryChanged(query()); });
    connect(search_, &QLineEdit::textChanged, pause_, qOverload<>(&QTimer::start));
    search_->setFocus();
}

QString ForumPostPickDialog::query() const {
    return search_->text().trimmed();
}

void ForumPostPickDialog::setChoices(const QString& query, const QVector<Choice>& choices) {
    if (query != this->query()) return;

    QWidget* inner = rows_->parentWidget();
    while (rows_->count() > 2) {
        QLayoutItem* item = rows_->takeAt(1);
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }

    // What was picked stays picked while it is still found.
    bool still = false;
    for (const Choice& c : choices) still = still || c.id == picked_;
    if (!still) picked_.clear();
    action_->setEnabled(!picked_.isEmpty());

    empty_->setText(text("label.findPostNone"));
    empty_->setVisible(choices.isEmpty());

    auto* group = new QButtonGroup(inner);
    group->setExclusive(true);
    for (const Choice& c : choices) {
        // A row each, the whole of it a button: the one picked is what the action is done with.
        auto* row = new QPushButton(inner);
        row->setObjectName(QStringLiteral("forumPickRow"));
        row->setCheckable(true);
        row->setChecked(c.id == picked_);
        row->setCursor(Qt::PointingHandCursor);
        row->setToolTip(synapsys::ui::plainToolTip(c.title));
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(10, 0, 10, 0);
        line->addWidget(postLine(c.title, c.solved, c.replies, answers_, row), 1);
        group->addButton(row);
        connect(row, &QPushButton::toggled, this, [this, id = c.id](bool on) {
            if (!on) return;
            picked_ = id;
            action_->setEnabled(true);
        });
        rows_->insertWidget(rows_->count() - 1, row);
    }
}
