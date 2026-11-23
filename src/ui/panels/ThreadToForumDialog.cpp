#include "ThreadToForumDialog.h"

#include "src/model/Forum.h"
#include "src/ui/base/PlainText.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace f = synapsys::model::forum;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("ThreadToForumDialog", key); }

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
}

ThreadToForumDialog::ThreadToForumDialog(int replies, const QVector<QPair<QString, QString>>& forums, QWidget* parent)
    : QDialog(parent) {
    setObjectName(QStringLiteral("threadToForumDialog"));
    setWindowTitle(text("dialog.threadToForum.title"));
    setMinimumWidth(420);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    // What happens: its words copied, its files and the thread kept.
    root->addWidget(noteLabel(replies == 1 ? text("label.threadToForumOne") : text("label.threadToForumMany").arg(replies), this));

    // Which forum: one this account may post in.
    root->addWidget(sectionLabel(text("label.threadToForumForum"), this));
    forum_ = new QComboBox(this);
    forum_->setObjectName(QStringLiteral("threadToForumForum"));
    for (const auto& [id, name] : forums) forum_->addItem(QStringLiteral("#") + name, id);
    root->addWidget(forum_);

    // Its tags: chips to pick, at least one where the forum has any.
    tagBox_ = new QWidget(this);
    tagBox_->setObjectName(QStringLiteral("threadToForumTags"));
    auto* tagColumn = new QVBoxLayout(tagBox_);
    tagColumn->setContentsMargins(0, 0, 0, 0);
    tagColumn->setSpacing(6);
    tagColumn->addWidget(sectionLabel(text("label.threadToForumTags"), tagBox_));
    auto* chips = new QWidget(tagBox_);
    chips->setObjectName(QStringLiteral("forumPostTags"));
    tagRow_ = new QHBoxLayout(chips);
    tagRow_->setContentsMargins(0, 0, 0, 0);
    tagRow_->setSpacing(6);
    tagColumn->addWidget(chips);
    root->addWidget(tagBox_);

    tagNote_ = noteLabel(QString(), this);
    root->addWidget(tagNote_);

    tagGroup_ = new QButtonGroup(this);
    tagGroup_->setExclusive(false);
    connect(tagGroup_, &QButtonGroup::buttonToggled, this, [this](QAbstractButton* button, bool on) {
        // No more than a post may carry.
        if (on && tags().size() > f::kMaxTagsPerPost) {
            const QSignalBlocker hold(tagGroup_);
            button->setChecked(false);
        }
        refresh();
    });

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    create_ = buttons->addButton(text("button.threadToForum"), QDialogButtonBox::AcceptRole);
    create_->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    connect(forum_, &QComboBox::currentIndexChanged, this, [this] {
        tagsOf_.clear();
        setTags(QString(), {});
        if (!forumId().isEmpty()) emit forumChosen(forumId());
    });
    refresh();
}

QString ThreadToForumDialog::forumId() const {
    return forum_->currentData().toString();
}

QStringList ThreadToForumDialog::tags() const {
    QStringList picked;
    for (QAbstractButton* b : tagGroup_->buttons())
        if (b->isChecked()) picked << b->property("tagId").toString();
    return picked;
}

void ThreadToForumDialog::setTags(const QString& forumId, const QVector<QPair<QString, QString>>& tags) {
    if (!forumId.isEmpty() && forumId != this->forumId()) return;

    for (QAbstractButton* b : tagGroup_->buttons()) {
        tagGroup_->removeButton(b);
        b->deleteLater();
    }
    while (QLayoutItem* item = tagRow_->takeAt(0)) delete item;

    tagsOf_ = forumId;
    hasTags_ = !tags.isEmpty();
    for (const auto& [id, name] : tags) {
        // A moderator's text: every '&' in it shown, none a shortcut.
        auto* b = new QPushButton(synapsys::ui::literalMnemonic(name), tagRow_->parentWidget());
        b->setObjectName(QStringLiteral("forumTag"));
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setProperty("tagId", id);
        tagGroup_->addButton(b);
        tagRow_->addWidget(b);
    }
    tagRow_->addStretch(1);
    refresh();
}

void ThreadToForumDialog::refresh() {
    const bool known = !tagsOf_.isEmpty();
    tagBox_->setVisible(known && hasTags_);
    tagNote_->setText(!known ? text("label.threadToForumLoading")
                             : hasTags_ ? text("label.threadToForumTagsNote").arg(f::kMaxTagsPerPost) : QString());
    tagNote_->setVisible(!tagNote_->text().isEmpty());
    create_->setEnabled(known && !forumId().isEmpty() && (!hasTags_ || !tags().isEmpty()));
}
