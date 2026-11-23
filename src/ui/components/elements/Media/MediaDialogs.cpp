#include "MediaDialogs.h"

#include "src/model/Media.h"
#include "src/network/LinkPreviewFetcher.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/media/AudioSniff.h"
#include "src/content/MessageMarkup.h"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QCheckBox>
#include <QIcon>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace media = synapsys::model::media;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("MediaDialogs", key); }

    QLabel* sectionLabel(const QString& words, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QStringLiteral("createChannelSection"));
        l->setTextFormat(Qt::PlainText);
        return l;
    }
}

// --- Pictures and videos ---

MediaUploadDialog::MediaUploadDialog(const QStringList& paths, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("mediaUploadDialog"));
    setWindowTitle(text("dialog.mediaUpload.title"));
    setMinimumWidth(520);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);
    root->addWidget(sectionLabel(text("label.mediaUploadTitles"), this));

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("formBuilderQuestions"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("formBuilderInner"));
    rows_ = new QVBoxLayout(inner);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(8);
    rows_->addStretch(1);
    scroll->setWidget(inner);
    scroll->setMinimumHeight(std::min(int(paths.size()), 5) * 46 + 8);
    root->addWidget(scroll, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    upload_ = buttons->addButton(text("button.mediaUpload"), QDialogButtonBox::AcceptRole);
    upload_->setDefault(true);
    root->addWidget(buttons);

    // A row each, once the button they look at is there.
    for (const QString& path : paths) {
        if (files_.size() >= kMaxFiles) break;

        auto* row = new Row;
        row->path = path;
        row->box = new QWidget(inner);
        row->box->setObjectName(QStringLiteral("formChoiceRow"));
        auto* line = new QHBoxLayout(row->box);
        line->setContentsMargins(0, 0, 0, 0);

        const QFileInfo info(path);
        auto* name = new QLabel(info.fileName(), row->box);
        name->setObjectName(QStringLiteral("createChannelWhere"));
        name->setTextFormat(Qt::PlainText);
        name->setFixedWidth(150);
        name->setToolTip(synapsys::ui::plainToolTip(info.fileName()));

        row->title = new QLineEdit(info.completeBaseName().left(media::kMaxTitleChars), row->box);
        row->title->setMaxLength(media::kMaxTitleChars);
        row->title->setPlaceholderText(text("placeholder.mediaTitle"));

        auto* remove = new QToolButton(row->box);
        remove->setObjectName(QStringLiteral("formRowButton"));
        remove->setText(QStringLiteral("✕"));
        remove->setToolTip(text("button.mediaRemoveFile"));
        remove->setCursor(Qt::PointingHandCursor);

        line->addWidget(name);
        line->addWidget(row->title, 1);

        // A sound may have a picture to show for it; nothing is read from the file for one.
        if (synapsys::utils::AudioSniff::looksLikeAudio(info.fileName())) {
            row->coverButton = new QPushButton(text("button.mediaAddCover"), row->box);
            row->coverButton->setProperty("class", "secondary");
            row->coverButton->setCursor(Qt::PointingHandCursor);
            line->addWidget(row->coverButton);
            connect(row->coverButton, &QPushButton::clicked, this, [this, row] {
                const QString picked = QFileDialog::getOpenFileName(window(), text("dialog.mediaCover.title"), QFileInfo(row->path).absolutePath(),
                    QCoreApplication::translate("ComposerAttachments", "dialog.attachImage.filter") + QStringLiteral(" (*.png *.jpg *.jpeg *.webp)"));
                if (picked.isEmpty()) return;
                row->cover = picked;
                row->coverButton->setText(text("button.mediaChangeCover"));
                row->coverButton->setToolTip(synapsys::ui::plainToolTip(QFileInfo(picked).fileName()));
            });
        }
        line->addWidget(remove);
        rows_->insertWidget(rows_->count() - 1, row->box);
        files_.append(row);

        connect(remove, &QToolButton::clicked, this, [this, row] {
            files_.removeAll(row);
            row->box->hide();
            row->box->deleteLater();
            delete row;
            refresh();
        });
        connect(row->title, &QLineEdit::textChanged, this, &MediaUploadDialog::refresh);
    }

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    refresh();
    if (!files_.isEmpty()) files_.first()->title->setFocus();
}

MediaUploadDialog::~MediaUploadDialog() {
    qDeleteAll(files_);
}

void MediaUploadDialog::refresh() {
    if (!upload_) return;

    // Something to upload, and every one of them named.
    bool named = !files_.isEmpty();
    for (const Row* r : std::as_const(files_)) named = named && !r->title->text().simplified().isEmpty();
    upload_->setEnabled(named);
    upload_->setText(files_.size() > 1 ? text("button.mediaUploadCount").arg(files_.size()) : text("button.mediaUpload"));
}

QStringList MediaUploadDialog::paths() const {
    QStringList out;
    for (const Row* r : files_) out << r->path;
    return out;
}

QStringList MediaUploadDialog::titles() const {
    QStringList out;
    for (const Row* r : files_) out << r->title->text().simplified().left(media::kMaxTitleChars);
    return out;
}

QStringList MediaUploadDialog::covers() const {
    QStringList out;
    for (const Row* r : files_) out << r->cover;
    return out;
}

// --- A link ---

MediaLinkDialog::MediaLinkDialog(QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("mediaLinkDialog"));
    setWindowTitle(text("dialog.mediaLink.title"));
    setMinimumWidth(480);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    root->addWidget(sectionLabel(text("label.mediaLink"), this));
    link_ = new QLineEdit(this);
    link_->setMaxLength(synapsys::utils::MessageMarkup::kPreviewUrlMax);
    link_->setPlaceholderText(QStringLiteral("https://"));
    root->addWidget(link_);

    root->addWidget(sectionLabel(text("label.mediaLinkTitle"), this));
    title_ = new QLineEdit(this);
    title_->setMaxLength(media::kMaxTitleChars);
    title_->setPlaceholderText(text("placeholder.mediaLinkTitle"));
    root->addWidget(title_);

    auto* hint = new QLabel(text("label.mediaLinkHint"), this);
    hint->setObjectName(QStringLiteral("createChannelWhere"));
    hint->setWordWrap(true);
    root->addWidget(hint);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    add_ = buttons->addButton(text("button.mediaAddLink"), QDialogButtonBox::AcceptRole);
    add_->setDefault(true);
    add_->setEnabled(false);
    root->addWidget(buttons);

    connect(link_, &QLineEdit::textChanged, this, [this] { add_->setEnabled(isAcceptable(link())); });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    link_->setFocus();
}

QString MediaLinkDialog::link() const {
    return link_->text().trimmed();
}

QString MediaLinkDialog::title() const {
    return title_->text().simplified().left(media::kMaxTitleChars);
}

bool MediaLinkDialog::isAcceptable(const QString& link) {
    const QUrl url(link, QUrl::StrictMode);
    return url.isValid() && url.scheme() == QLatin1String("https") && !url.host().isEmpty()
        && link.size() <= synapsys::utils::MessageMarkup::kPreviewUrlMax
        && synapsys::network::LinkPreviewFetcher::isPublicHost(url.host());
}

// --- Items for an album ---

namespace {
    /** @brief A row that ticks its box wherever it is clicked: the box, its glyph or its words. */
    class PickRow : public QWidget {
    public:
        PickRow(QCheckBox* box, QWidget* parent) : QWidget(parent), box_(box) { setCursor(Qt::PointingHandCursor); }

    protected:
        void mouseReleaseEvent(QMouseEvent* event) override {
            if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint())) box_->toggle();
        }

    private:
        QCheckBox* box_;
    };
}

MediaAlbumPickDialog::MediaAlbumPickDialog(bool named, bool one, QWidget* parent) : QDialog(parent), named_(named && !one), one_(one) {
    setObjectName(QStringLiteral("mediaAlbumPickDialog"));
    setWindowTitle(text(one ? "dialog.albumCover.title" : named ? "dialog.albumNew.title" : "dialog.albumAdd.title"));
    setMinimumWidth(460);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    if (named_) {
        root->addWidget(sectionLabel(text("label.albumName"), this));
        name_ = new QLineEdit(this);
        name_->setMaxLength(media::kMaxAlbumNameChars);
        name_->setPlaceholderText(text("placeholder.albumName"));
        root->addWidget(name_);
        connect(name_, &QLineEdit::textChanged, this, &MediaAlbumPickDialog::refresh);
    }

    root->addWidget(sectionLabel(text(one ? "label.albumPickCover" : named_ ? "label.albumPickFirst" : "label.albumPick"), this));

    // A row each, as the upload dialog has them: the app's own boxes to tick.
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("formBuilderQuestions"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("formBuilderInner"));
    rows_ = new QVBoxLayout(inner);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(2);
    rows_->addStretch(1);
    scroll->setWidget(inner);
    scroll->setMinimumHeight(240);
    root->addWidget(scroll, 1);

    loading_ = new QLabel(text("label.albumPickLoading"), this);
    loading_->setObjectName(QStringLiteral("createChannelWhere"));
    root->addWidget(loading_);

    more_ = new QPushButton(text("button.albumPickMore"), this);
    more_->setProperty("class", "secondary");
    more_->hide();
    root->addWidget(more_, 0, Qt::AlignLeft);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    ok_ = buttons->addButton(text(one ? "button.albumUseCover" : named_ ? "button.albumCreate" : "button.albumAddPicked"), QDialogButtonBox::AcceptRole);
    ok_->setDefault(true);
    root->addWidget(buttons);

    connect(more_, &QPushButton::clicked, this, [this] {
        more_->setEnabled(false);
        emit moreWanted();
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    refresh();
    if (name_) name_->setFocus();
}

void MediaAlbumPickDialog::addChoices(const QVector<Choice>& choices, bool more) {
    QWidget* inner = rows_->parentWidget();
    for (const Choice& c : choices) {
        auto* box = new QCheckBox(inner);
        auto* row = new PickRow(box, inner);
        row->setObjectName(QStringLiteral("formChoiceRow"));
        box->setParent(row);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(4, 4, 4, 4);
        line->setSpacing(8);

        auto* glyph = new QLabel(row);
        glyph->setPixmap(QIcon(c.icon).pixmap(16, 16));
        // Somebody else's words: shown as written, never as markup.
        auto* words = new ElidedLabel(row);
        words->setFullText(c.meta.isEmpty() ? c.title : c.title + QStringLiteral(" · ") + c.meta);
        words->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        row->setToolTip(synapsys::ui::plainToolTip(c.title));

        line->addWidget(box);
        line->addWidget(glyph);
        line->addWidget(words, 1);
        rows_->insertWidget(rows_->count() - 1, row);
        picks_.append({ box, c.id });
        connect(box, &QCheckBox::toggled, this, [this, box](bool on) {
            // One for a cover: ticking it lets go of the one ticked before.
            if (one_ && on)
                for (const Pick& p : std::as_const(picks_))
                    if (p.box != box && p.box->isChecked()) {
                        const QSignalBlocker hold(p.box);
                        p.box->setChecked(false);
                    }
            refresh();
        });
    }
    loading_->setVisible(false);
    if (picks_.isEmpty()) {
        loading_->setText(text("label.albumPickNone"));
        loading_->show();
    }
    more_->setVisible(more);
    more_->setEnabled(true);
    refresh();
}

QString MediaAlbumPickDialog::name() const {
    return name_ ? name_->text().simplified().left(media::kMaxAlbumNameChars) : QString();
}

QStringList MediaAlbumPickDialog::picked() const {
    QStringList out;
    for (const Pick& p : picks_)
        if (p.box->isChecked()) out << p.id;
    return out;
}

void MediaAlbumPickDialog::refresh() {
    // A new album needs a name; adding needs something to add. As many as an album holds.
    const int count = int(picked().size());
    const bool fits = count <= media::kMaxAlbumItems;
    if (one_) {
        ok_->setEnabled(count == 1);
        return;
    }
    ok_->setEnabled(fits && (named_ ? !name().isEmpty() : count > 0));
    if (!named_) ok_->setText(count > 1 ? text("button.albumAddCount").arg(count) : text("button.albumAddPicked"));
}
