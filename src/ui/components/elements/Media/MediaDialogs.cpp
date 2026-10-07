#include "MediaDialogs.h"

#include "src/model/Media.h"
#include "src/network/LinkPreviewFetcher.h"
#include "src/ui/PlainText.h"
#include "src/utils/MessageMarkup.h"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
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
