#include "PostDialog.h"

#include "src/theme/ThemeColors.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QSvgRenderer>
#include <QToolButton>
#include <QVBoxLayout>

namespace p = synapsys::model::posts;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("PostDialog", key); }

    /** @brief The longest body that fits a message once sealed, with the title beside it. */
    constexpr int kMaxBodyChars = 6000;

    /** @brief A layout's picture, in the theme's colour for @p role. */
    QPixmap layoutPicture(const QString& svg, const QString& role, qreal ratio) {
        const QSize size(48, 36);
        QPixmap pm(size * ratio);
        pm.fill(Qt::transparent);

        {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing, true);
            QSvgRenderer(svg).render(&p, QRectF(QPointF(0, 0), QSizeF(size) * ratio));

            // The files ship their own grey; painted over so they follow the theme.
            p.setCompositionMode(QPainter::CompositionMode_SourceIn);
            p.fillRect(pm.rect(), synapsys::theme::ThemeColors::instance().color(role));
        }
        pm.setDevicePixelRatio(ratio);
        return pm;
    }

    QLabel* sectionLabel(const QString& words, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QStringLiteral("createChannelSection"));
        l->setTextFormat(Qt::PlainText);
        return l;
    }
}

PostDialog::PostDialog(const QString& title, const QString& body, bool hasCover, bool editing, p::Layout layout,
                       QWidget* parent)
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

    // Where the cover goes against the words: four pictures of a card to pick from.
    root->addWidget(sectionLabel(text("label.postLayout"), this));
    auto* layoutRow = new QHBoxLayout;
    layoutRow->setSpacing(8);
    layouts_ = new QButtonGroup(this);
    layouts_->setExclusive(true);

    struct Choice { p::Layout layout; const char* svg; const char* words; };
    const Choice choices[] = {
        { p::Layout::Banner,     ":/icons/assets/icons/post-layout-banner.svg", "button.layoutBanner" },
        { p::Layout::ImageRight, ":/icons/assets/icons/post-layout-right.svg",  "button.layoutRight" },
        { p::Layout::ImageLeft,  ":/icons/assets/icons/post-layout-left.svg",   "button.layoutLeft" },
        { p::Layout::ImageLast,  ":/icons/assets/icons/post-layout-last.svg",   "button.layoutLast" },
    };

    const qreal ratio = devicePixelRatioF();
    for (const Choice& c : choices) {
        auto* button = new QToolButton(this);
        button->setObjectName(QStringLiteral("postLayoutButton"));
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        button->setText(text(c.words));

        QIcon icon;
        icon.addPixmap(layoutPicture(QString::fromLatin1(c.svg), QStringLiteral("text-muted"), ratio), QIcon::Normal, QIcon::Off);
        icon.addPixmap(layoutPicture(QString::fromLatin1(c.svg), QStringLiteral("text-bright"), ratio), QIcon::Normal, QIcon::On);
        icon.addPixmap(layoutPicture(QString::fromLatin1(c.svg), QStringLiteral("text-disabled"), ratio), QIcon::Disabled, QIcon::Off);
        icon.addPixmap(layoutPicture(QString::fromLatin1(c.svg), QStringLiteral("text-disabled"), ratio), QIcon::Disabled, QIcon::On);

        button->setIcon(icon);
        button->setIconSize(QSize(48, 36));
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        layouts_->addButton(button, static_cast<int>(c.layout));
        layoutRow->addWidget(button);
    }

    if (QAbstractButton* chosen = layouts_->button(static_cast<int>(layout))) chosen->setChecked(true);
    else layouts_->button(static_cast<int>(p::Layout::Banner))->setChecked(true);

    root->addLayout(layoutRow);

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

p::Layout PostDialog::layout() const {
    const int id = layouts_->checkedId();
    return id < 0 ? p::Layout::Banner : static_cast<p::Layout>(id);
}

void PostDialog::refresh() {
    if (!post_) return;
    post_->setEnabled(!title().isEmpty() && !body().isEmpty());
}

void PostDialog::showCover() {
    if (!coverPath_.isEmpty()) cover_->setText(QFileInfo(coverPath_).fileName());
    else if (hadCover_ && !coverRemoved_) cover_->setText(text("label.coverKept"));
    else cover_->setText(text("label.noCover"));

    const bool covered = !coverPath_.isEmpty() || (hadCover_ && !coverRemoved_);
    dropCover_->setVisible(covered);

    // Without a cover there is nothing to lay out.
    if (layouts_) for (QAbstractButton* b : layouts_->buttons()) b->setEnabled(covered);
}
