#include "ForumDialogs.h"

#include "src/model/Post.h"
#include "src/ui/PlainText.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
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
    : QDialog(parent), hasTags_(!tags.isEmpty()) {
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

ForumSettingsDialog::ForumSettingsDialog(const f::SettingsText& current, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("forumSettingsDialog"));
    setWindowTitle(text("dialog.forumSettings.title"));
    setMinimumSize(520, 560);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    root->addWidget(sectionLabel(text("label.forumGuidelines"), this));
    guidelines_ = new QPlainTextEdit(current.guidelines, this);
    guidelines_->setPlaceholderText(text("placeholder.forumGuidelines"));
    guidelines_->setMaximumHeight(120);
    limitPlainText(guidelines_, f::kMaxGuidelinesChars);
    root->addWidget(guidelines_);

    root->addWidget(sectionLabel(text("label.forumTags"), this));
    root->addWidget(noteLabel(text("label.forumTagsNote"), this));

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("formBuilderQuestions"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);

    auto* inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("formBuilderInner"));

    tagRows_ = new QVBoxLayout(inner);
    tagRows_->setContentsMargins(0, 0, 0, 0);
    tagRows_->setSpacing(6);
    tagRows_->addStretch(1);
    scroll->setWidget(inner);
    root->addWidget(scroll, 1);

    add_ = new QPushButton(text("button.addTag"), this);
    add_->setProperty("class", QStringLiteral("link"));
    add_->setCursor(Qt::PointingHandCursor);

    connect(add_, &QPushButton::clicked, this, [this] {
        QStringList taken;
        for (const TagRow* r : std::as_const(tags_)) taken << r->id;
        addTag(freshTagId(taken), QString());
        tags_.last()->name->setFocus();
    });

    auto* addRow = new QHBoxLayout;
    addRow->addWidget(add_);
    addRow->addStretch(1);
    root->addLayout(addRow);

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
