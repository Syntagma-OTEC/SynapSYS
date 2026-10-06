#include "PostDialog.h"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QVBoxLayout>

namespace p = synapsys::model::posts;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("PostDialog", key); }

    /** @brief The longest body that fits a message once sealed, with the title beside it. */
    constexpr int kMaxBodyChars = 6000;

    QLabel* sectionLabel(const QString& words, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QStringLiteral("createChannelSection"));
        l->setTextFormat(Qt::PlainText);
        return l;
    }
}

PostDialog::PostDialog(const QString& title, const QString& body, bool hasCover, bool editing, QWidget* parent)
    : QDialog(parent), hadCover_(hasCover) {
    setObjectName(QStringLiteral("postDialog"));
    setWindowTitle(editing ? text("dialog.editPost.title") : text("dialog.newPost.title"));
    setMinimumSize(560, 480);
    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    root->addWidget(sectionLabel(text("label.postTitle"), this));
    title_ = new QLineEdit(title, this);
    title_->setMaxLength(p::kMaxTitleChars);
    title_->setPlaceholderText(text("placeholder.postTitle"));
    root->addWidget(title_);

    root->addWidget(sectionLabel(text("label.postBody"), this));
    body_ = new QPlainTextEdit(body, this);
    body_->setPlaceholderText(text("placeholder.postBody"));
    connect(body_, &QPlainTextEdit::textChanged, this, [this] {
        const QString words = body_->toPlainText();
        if (words.size() > kMaxBodyChars) {
            const QSignalBlocker hold(body_);
            body_->setPlainText(words.left(kMaxBodyChars));
            body_->moveCursor(QTextCursor::End);
        }
        refresh();
    });
    root->addWidget(body_, 1);

    // A picture at the top, under the title; a post being changed keeps the one it has, or loses it.
    root->addWidget(sectionLabel(text("label.postCover"), this));
    auto* coverRow = new QHBoxLayout;
    cover_ = new QLabel(this);
    cover_->setObjectName(QStringLiteral("createChannelWhere"));
    cover_->setTextFormat(Qt::PlainText);
    pickCover_ = new QPushButton(text("button.pickCover"), this);
    pickCover_->setProperty("class", QStringLiteral("link"));
    pickCover_->setCursor(Qt::PointingHandCursor);
    pickCover_->setVisible(!editing);
    dropCover_ = new QPushButton(text("button.dropCover"), this);
    dropCover_->setProperty("class", QStringLiteral("link"));
    dropCover_->setCursor(Qt::PointingHandCursor);
    coverRow->addWidget(cover_, 1);
    coverRow->addWidget(pickCover_);
    coverRow->addWidget(dropCover_);
    root->addLayout(coverRow);
    connect(pickCover_, &QPushButton::clicked, this, [this] {
        QSettings settings;
        const QString start = settings.value(QStringLiteral("composer/attachDir"),
                                             QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();
        const QString path = QFileDialog::getOpenFileName(this, text("dialog.pickCover.title"), start,
            QCoreApplication::translate("ComposerAttachments", "dialog.attachImage.filter")
                + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.gif)"));
        if (path.isEmpty()) return;
        settings.setValue(QStringLiteral("composer/attachDir"), QFileInfo(path).absolutePath());
        coverPath_ = path;
        showCover();
    });
    connect(dropCover_, &QPushButton::clicked, this, [this] {
        coverPath_.clear();
        if (hadCover_) coverRemoved_ = true;
        showCover();
    });

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    post_ = buttons->addButton(editing ? text("button.savePost") : text("button.publishPost"), QDialogButtonBox::AcceptRole);
    post_->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(title_, &QLineEdit::textChanged, this, &PostDialog::refresh);
    root->addWidget(buttons);
    showCover();
    refresh();
    title_->setFocus();
}

QString PostDialog::title() const {
    return title_->text().simplified().left(p::kMaxTitleChars);
}

QString PostDialog::body() const {
    return body_->toPlainText().trimmed().left(kMaxBodyChars);
}

void PostDialog::refresh() {
    post_->setEnabled(!title().isEmpty() && !body().isEmpty());
}

void PostDialog::showCover() {
    if (!coverPath_.isEmpty()) cover_->setText(QFileInfo(coverPath_).fileName());
    else if (hadCover_ && !coverRemoved_) cover_->setText(text("label.coverKept"));
    else cover_->setText(text("label.noCover"));
    dropCover_->setVisible(!coverPath_.isEmpty() || (hadCover_ && !coverRemoved_));
}
