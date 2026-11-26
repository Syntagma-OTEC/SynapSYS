/**
 * @file ServerProfileSection.cpp
 * @brief Implementation of ServerProfileSection.h.
 * @author SashexSRB
 */

#include "ServerProfileSection.h"
#include "src/ui/base/Avatars.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/media/ImageCropDialog.h"
#include "src/ui/base/widgets/BusyOverlay.h"
#include "src/ui/servers/ServerHeader.h"
#include "src/ui/shell/Overlay.h"
#include "src/ui/shell/OverlayMessages.h"
#include "src/ui/pages/settings/SettingsCard.h"
#include "src/media/AnimatedPicture.h"
#include "src/media/AvatarCache.h"

#include <QBuffer>
#include <QFile>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPainter>
#include <QPlainTextEdit>
#include <QTextBlock>
#include <QTextLayout>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtConcurrent>

using synapsys::ui::SettingsCard;

namespace {

    /** @brief How large the picture is shown, and the header preview's width, as in the left column. */
    constexpr int kPreview = 96;
    constexpr int kHeaderWidth = 232;

    /** @brief The message of the day's box: room for three lines. */
    constexpr int kMotdHeight = 64;

    /** @brief Edge a still picture is sent at, as the server stores it. */
    constexpr int kStillEdge = 256;

    /** @brief What the cache keeps the preview under, apart from any member's picture. */
    const QString kPreviewKey = QStringLiteral("serverProfilePreview");

    /** @return @p pixmap as a PNG of at most kStillEdge across, base64. */
    QString pngBase64(const QPixmap& pixmap) {
        const QPixmap scaled = (pixmap.width() > kStillEdge || pixmap.height() > kStillEdge)
            ? pixmap.scaled(kStillEdge, kStillEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation) : pixmap;
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        scaled.save(&buffer, "PNG");
        return QString::fromLatin1(bytes.toBase64());
    }

    /** @return The message of the day as it is kept: one line, its spaces single. */
    QString oneLine(const QString& text) { return text.simplified(); }

    QLabel* fieldLabel(QWidget* parent) {
        auto* label = new QLabel(parent);
        label->setProperty("class", "fieldLabel");
        return label;
    }

    QLabel* hint(QWidget* parent) {
        auto* label = new QLabel(parent);
        label->setObjectName(QStringLiteral("settingsRowHint"));
        label->setWordWrap(true);
        return label;
    }
}

ServerProfileSection::ServerProfileSection(QWidget* parent) : SettingsSection(parent) {
    setObjectName(QStringLiteral("serverProfileSection"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    auto* column = new synapsys::ui::SettingsColumn(this);
    v->addWidget(column);

    // The picture: as it shows, what it may be, and the two things to do with it.
    auto* pictureCard = new SettingsCard(column);
    auto* picture = new QWidget(pictureCard);
    auto* pictureRow = new QHBoxLayout(picture);
    pictureRow->setContentsMargins(16, 16, 16, 16);
    pictureRow->setSpacing(18);
    preview_ = new QLabel(picture);
    preview_->setObjectName(QStringLiteral("serverProfilePicture"));
    preview_->setFixedSize(kPreview, kPreview);
    pictureRow->addWidget(preview_, 0, Qt::AlignVCenter);

    auto* words = new QVBoxLayout;
    words->setSpacing(4);
    pictureTitle_ = new QLabel(picture);
    pictureTitle_->setObjectName(QStringLiteral("settingsCardTitle"));
    pictureHint_ = hint(picture);
    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(0, 6, 0, 0);
    buttons->setSpacing(8);
    upload_ = new QPushButton(picture);
    upload_->setCursor(Qt::PointingHandCursor);
    remove_ = new QPushButton(picture);
    remove_->setProperty("class", "destructive");
    remove_->setCursor(Qt::PointingHandCursor);
    buttons->addWidget(upload_);
    buttons->addWidget(remove_);
    buttons->addStretch(1);
    words->addWidget(pictureTitle_);
    words->addWidget(pictureHint_);
    words->addLayout(buttons);
    pictureRow->addLayout(words, 1);
    pictureCard->addBlock(picture, false);
    pictureCard->addWrappingRow(buttons);
    column->addCard(pictureCard);

    // The name and the message of the day, each with what it may be, and the header they make.
    auto* textCard = new SettingsCard(column);
    auto* text = new QWidget(textCard);
    auto* fields = new QVBoxLayout(text);
    fields->setContentsMargins(16, 16, 16, 16);
    fields->setSpacing(6);
    nameLabel_ = fieldLabel(text);
    name_ = new QLineEdit(text);
    name_->setMaxLength(kMaxName);
    nameLabel_->setBuddy(name_);
    nameCount_ = hint(text);
    motdLabel_ = fieldLabel(text);
    motd_ = new QPlainTextEdit(text);
    motd_->setFixedHeight(kMotdHeight);
    motd_->setTabChangesFocus(true);

    // As tall as its text, from three lines to all two hundred characters in a narrow window: never a scroll bar.
    motd_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    motd_->installEventFilter(this);
    motdLabel_->setBuddy(motd_);
    motdCount_ = hint(text);
    previewLabel_ = fieldLabel(text);
    header_ = new ServerHeader(text);
    header_->setPreview();
    header_->setFixedWidth(kHeaderWidth);
    header_->setFocusPolicy(Qt::NoFocus);

    fields->addWidget(nameLabel_);
    fields->addWidget(name_);
    fields->addWidget(nameCount_);
    fields->addSpacing(6);
    fields->addWidget(motdLabel_);
    fields->addWidget(motd_);
    fields->addWidget(motdCount_);
    fields->addSpacing(6);
    fields->addWidget(previewLabel_);
    fields->addWidget(header_, 0, Qt::AlignLeft);
    textCard->addBlock(text, false);

    // What a refusal says comes from the server: shown as text, never as markup.
    status_ = synapsys::ui::plainLabel(textCard->addNote(QString()));
    status_->hide();
    column->addCard(textCard);

    bar_ = new synapsys::ui::SaveBar(column);
    column->addCard(bar_);
    preparing_ = new BusyOverlay(this);

    connect(upload_, &QPushButton::clicked, this, &ServerProfileSection::choosePicture);
    connect(remove_, &QPushButton::clicked, this, &ServerProfileSection::removePicture);
    connect(name_, &QLineEdit::textChanged, this, &ServerProfileSection::refresh);
    connect(motd_, &QPlainTextEdit::textChanged, this, [this] {
        // One line, and no longer than the server keeps: a pasted paragraph is cut here, not refused there.
        QString typed = motd_->toPlainText();
        QString kept = typed;
        kept.replace(QLatin1Char('\n'), QLatin1Char(' '));
        if (kept.size() > kMaxMotd) kept.truncate(kMaxMotd);
        if (kept != typed) {
            const int position = std::min<int>(motd_->textCursor().position(), kept.size());
            const QSignalBlocker block(motd_);
            motd_->setPlainText(kept);
            QTextCursor cursor = motd_->textCursor();
            cursor.setPosition(position);
            motd_->setTextCursor(cursor);
        }
        refresh();
    });
    // The picture lands once it is decoded: drawn again then, not left at its initials.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this](const QString& key) {
        if (key == kPreviewKey) refreshPicture();
    });
    connect(bar_, &synapsys::ui::SaveBar::saveRequested, this, &ServerProfileSection::save);
    connect(bar_, &synapsys::ui::SaveBar::discardRequested, this, &ServerProfileSection::discard);

    retranslate();
    refresh();
}

bool ServerProfileSection::eventFilter(QObject* watched, QEvent* event) {
    if (watched == motd_ && event->type() == QEvent::Resize) fitMotd();
    return QWidget::eventFilter(watched, event);
}

void ServerProfileSection::fitMotd() {
    // The lines the text wraps into at the box's width now.
    int lines = 0;
    for (QTextBlock block = motd_->document()->begin(); block.isValid(); block = block.next())
        lines += std::max(1, block.layout() ? block.layout()->lineCount() : 1);
    const int frame = 2 * motd_->frameWidth() + int(2 * motd_->document()->documentMargin())
                      + motd_->contentsMargins().top() + motd_->contentsMargins().bottom();
    const int wanted = std::clamp(lines * motd_->fontMetrics().lineSpacing() + frame, kMotdHeight, 3 * kMotdHeight);
    if (motd_->height() != wanted) motd_->setFixedHeight(wanted);
}

void ServerProfileSection::retranslate() {
    pictureTitle_->setText(tr("label.serverPicture"));
    pictureHint_->setText(tr("label.serverPictureHint"));
    upload_->setText(tr("button.uploadPicture"));
    remove_->setText(tr("button.removePicture"));
    nameLabel_->setText(tr("label.serverNameField"));
    motdLabel_->setText(tr("label.motdField"));
    previewLabel_->setText(tr("label.headerPreview"));
    refresh();
}

void ServerProfileSection::setProfile(const QString& name, const QString& motd, const QString& stillBase64,
                                      const QString& gifBase64) {
    const bool edited = hasUnsavedChanges();
    savedName_ = name;
    savedMotd_ = motd;
    savedStill_ = stillBase64;
    savedGif_ = gifBase64;

    // What is being edited stays; otherwise the fields show what the server has now.
    if (!edited) {
        const QSignalBlocker blockName(name_);
        const QSignalBlocker blockMotd(motd_);
        name_->setText(name);
        motd_->setPlainText(motd);
    }
    refresh();
}

void ServerProfileSection::onSaved() {
    pending_ = false;
    pictureEdit_ = PictureEdit::Kept;
    pickedStill_.clear();
    pickedGif_.clear();
    setStatus(QString());
    refresh();
}

void ServerProfileSection::onRefused(const QString& error) {
    // What was refused stays in the fields, to change or discard.
    pending_ = false;
    setStatus(error);
    refresh();
}

void ServerProfileSection::onConnectionEnded() {
    if (!pending_) return;
    pending_ = false;
    setStatus(tr("label.connectionEnded"));
    refresh();
}

bool ServerProfileSection::hasUnsavedChanges() const {
    return name_->text().trimmed() != savedName_ || oneLine(motd_->toPlainText()) != savedMotd_
           || pictureEdit_ != PictureEdit::Kept;
}

void ServerProfileSection::choosePicture() {
    namespace AP = synapsys::utils::AnimatedPicture;
    const QString filePath = QFileDialog::getOpenFileName(this, tr("label.selectServerPictureTitle"), QString(),
                                                          tr("label.imagesFilter"));
    if (filePath.isEmpty()) return;

    // Held to its size before anything reads it.
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        synapsys::ui::showNotice(this, synapsys::ui::Notice::Warning, tr("label.invalidImageTitle"), tr("errorMsg.invalidImage"));
        return;
    }
    if (file.size() > AP::kMaxSourceBytes) {
        synapsys::ui::showNotice(this, synapsys::ui::Notice::Warning, tr("label.pictureTooLargeTitle"), tr("errorMsg.pictureFileTooLarge"));
        return;
    }

    const QByteArray bytes = file.readAll();
    QPixmap selected;
    if (!selected.loadFromData(bytes)) {
        synapsys::ui::showNotice(this, synapsys::ui::Notice::Warning, tr("label.invalidImageTitle"), tr("errorMsg.invalidImage"));
        return;
    }
    const bool animated = AP::isAnimation(bytes);

    // Cropped on the first frame, which is also what shows before sign-in; an animation has every frame cropped the same.
    auto* crop = new ImageCropDialog(selected);
    connect(crop, &QDialog::accepted, this, [this, crop, bytes, animated] {
        const QPixmap still = crop->croppedPixmap();
        if (!animated) {
            setPicked(still, QByteArray());
            return;
        }

        const QRectF area = crop->sourceRect();
        preparing_->start(tr("label.preparingPicture"), 150);
        auto* watcher = new QFutureWatcher<AP::Result>(this);
        connect(watcher, &QFutureWatcher<AP::Result>::finished, this, [this, watcher, still] {
            const AP::Result made = watcher->result();
            watcher->deleteLater();
            preparing_->stop();

            const auto megabytes = [](qint64 b) { return QLocale().toString(b / (1024.0 * 1024.0), 'f', 1); };
            switch (made.error) {
                case AP::Error::None:
                    setPicked(still, made.gif);
                    break;
                case AP::Error::TooLarge:
                    synapsys::ui::showNotice(this, synapsys::ui::Notice::Warning, tr("label.pictureTooLargeTitle"),
                                             tr("errorMsg.animatedTooLarge").arg(megabytes(made.bytes), megabytes(AP::kMaxAvatarBytes)));
                    break;
                case AP::Error::TooManyFrames:
                    synapsys::ui::showNotice(this, synapsys::ui::Notice::Warning, tr("label.pictureTooLargeTitle"), tr("errorMsg.animatedTooLong"));
                    break;
                case AP::Error::Unreadable:
                    synapsys::ui::showNotice(this, synapsys::ui::Notice::Warning, tr("label.invalidImageTitle"), tr("errorMsg.invalidImage"));
                    break;
            }
        });
        watcher->setFuture(QtConcurrent::run([bytes, area] {
            return AP::make(bytes, area, QSize(kStillEdge, kStillEdge), AP::kMaxAvatarBytes);
        }));
    });
    synapsys::ui::Overlay::open(crop, this);
}

void ServerProfileSection::setPicked(const QPixmap& still, const QByteArray& gif) {
    pictureEdit_ = PictureEdit::Picked;
    pickedStill_ = pngBase64(still);
    pickedGif_ = QString::fromLatin1(gif.toBase64());
    refresh();
}

void ServerProfileSection::removePicture() {
    pictureEdit_ = PictureEdit::Removed;
    pickedStill_.clear();
    pickedGif_.clear();
    refresh();
}

void ServerProfileSection::save() {
    if (pending_ || !hasUnsavedChanges()) return;

    // Only what changed: the rest stays as the server has it.
    QJsonObject changes;
    const QString name = name_->text().trimmed();
    const QString motd = oneLine(motd_->toPlainText());
    if (name != savedName_) changes["name"] = name;
    if (motd != savedMotd_) changes["motd"] = motd;
    if (pictureEdit_ == PictureEdit::Removed) {
        changes["picture"] = QString();
    } else if (pictureEdit_ == PictureEdit::Picked) {
        // A GIF goes with its first frame, which is what shows before anyone signs in.
        changes["picture"] = pickedGif_.isEmpty() ? pickedStill_ : pickedGif_;
        if (!pickedGif_.isEmpty()) changes["still"] = pickedStill_;
    }

    pending_ = true;
    setStatus(QString());
    refresh();
    emit requestSave(changes);
}

void ServerProfileSection::discard() {
    pictureEdit_ = PictureEdit::Kept;
    pickedStill_.clear();
    pickedGif_.clear();
    const QSignalBlocker blockName(name_);
    const QSignalBlocker blockMotd(motd_);
    name_->setText(savedName_);
    motd_->setPlainText(savedMotd_);
    setStatus(QString());
    refresh();
}

QString ServerProfileSection::shownPicture() const {
    switch (pictureEdit_) {
        case PictureEdit::Removed: return QString();
        case PictureEdit::Picked:  return pickedGif_.isEmpty() ? pickedStill_ : pickedGif_;
        default:                   return savedGif_.isEmpty() ? savedStill_ : savedGif_;
    }
}

bool ServerProfileSection::shownIsAnimated() const {
    switch (pictureEdit_) {
        case PictureEdit::Removed: return false;
        case PictureEdit::Picked:  return !pickedGif_.isEmpty();
        default:                   return !savedGif_.isEmpty();
    }
}

void ServerProfileSection::refreshPicture() {
    const QString name = name_->text().trimmed();
    const QString shownName = name.isEmpty() ? savedName_ : name;

    // The picture's first frame, round, with a mark when it moves. Decoded off the UI thread: its initials until then.
    QPixmap round = synapsys::ui::avatar::of(shownName, shownPicture(), kPreview, true, kPreviewKey);
    if (shownIsAnimated()) {
        QPainter p(&round);
        p.setRenderHint(QPainter::Antialiasing, true);
        QFont font = p.font();
        font.setBold(true);
        font.setPixelSize(10);
        p.setFont(font);
        const QString mark = QStringLiteral("GIF");
        const int width = QFontMetrics(font).horizontalAdvance(mark) + 12;
        const QRectF chip(kPreview - width - 2, kPreview - 22, width, 20);
        p.setPen(QPen(palette().color(QPalette::Mid), 1));
        p.setBrush(palette().color(QPalette::Window));
        p.drawRoundedRect(chip, 10, 10);
        p.setPen(palette().color(QPalette::Text));
        p.drawText(chip, Qt::AlignCenter, mark);
    }
    preview_->setPixmap(round);
    remove_->setEnabled(!shownPicture().isEmpty());
}

void ServerProfileSection::refresh() {
    fitMotd();
    const QString name = name_->text().trimmed();
    const QString motd = oneLine(motd_->toPlainText());
    const QString shownName = name.isEmpty() ? savedName_ : name;
    refreshPicture();

    // As members will see it.
    header_->setServer(shownName, shownPicture());
    header_->setMessage(motd);

    nameCount_->setText(tr("label.serverNameCount").arg(kMinName).arg(kMaxName).arg(name.size()));
    motdCount_->setText(tr("label.motdCount").arg(motd_->toPlainText().size()).arg(kMaxMotd));

    const bool nameFits = name.size() >= kMinName && name.size() <= kMaxName;
    bar_->setDirty(hasUnsavedChanges());
    bar_->setSaveEnabled(!pending_ && nameFits);
    upload_->setEnabled(!pending_);
}

void ServerProfileSection::setStatus(const QString& text) {
    status_->setText(text);
    status_->setVisible(!text.isEmpty());
}
