#include "ReflexMedia.h"

#include "ReflexUi.h"

#include "src/network/ComposerAttachments.h"
#include "src/controllers/reflex/ReflexController.h"
#include "src/ui/components/elements/Attachments/FileGlyph.h"
#include "src/ui/components/elements/DynQTextEdit/AttachmentTray.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/store/AttachmentImages.h"
#include "src/content/MessageMarkup.h"

#include <QCoreApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace synapsys::ui::reflexes {

    namespace {
        using Attachment = utils::MessageMarkup::Attachment;

        /**
         * @brief A name as the server takes it: one line, short enough that its encoding fits the message's token.
         * @param name The name as picked.
         * @param most Characters it may have.
         * @param encoded Characters its percent-encoding may have.
         */
        QString fitName(QString name, int most, int encoded) {
            name.remove(QRegularExpression(QStringLiteral("[\\x00-\\x1f\\x7f]")));
            name = name.left(most);
            while (!name.isEmpty() && QUrl::toPercentEncoding(name).size() > encoded) name.chop(1);
            return name;
        }

        QString keyText(const QByteArray& key) {
            return QString::fromLatin1(key.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
        }

        /** @brief A picture as the step names it. */
        QJsonObject pictureJson(const Attachment& a) {
            return QJsonObject{ {"id", a.id}, {"key", keyText(a.key)}, {"type", a.type}, {"w", a.width}, {"h", a.height},
                                {"bytes", static_cast<double>(a.bytes)}, {"name", fitName(a.name, 64, 300)} };
        }

        /** @brief A picture the step names, as the message will; nothing if it does not read as one. */
        std::optional<Attachment> pictureOf(const QJsonObject& o) {
            Attachment a;
            a.id = o.value("id").toString();
            a.key = QByteArray::fromBase64(o.value("key").toString().toLatin1(), QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
            a.type = o.value("type").toString();
            a.width = o.value("w").toInt();
            a.height = o.value("h").toInt();
            a.bytes = static_cast<qint64>(o.value("bytes").toDouble());
            a.name = o.value("name").toString();
            if (a.id.size() != 32 || a.key.size() != 32 || a.width <= 0 || a.height <= 0) return std::nullopt;
            return a;
        }

        /** @brief The picture that stands for one: itself, or a video's poster. */
        std::optional<Attachment> faceOf(const QJsonObject& o) {
            return o.value("kind").toString() == QLatin1String("video") ? pictureOf(o.value("poster").toObject()) : pictureOf(o);
        }
    }

    MediaBox::MediaBox(EditorContext* ctx, const QJsonArray& media, QWidget* parent)
        : QWidget(parent), ctx_(ctx), kept_(media) {
        setObjectName(QStringLiteral("reflexMedia"));
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(0);

        // Tiles as the composer shows them, lined up with the words above.
        tray_ = new AttachmentTray(this);
        tray_->setInsets(0, 8);
        tray_->setFixedHeight(tray_->contentHeight());
        tray_->show();
        v->addWidget(tray_);

        add_ = linkButton(text("button.addMedia"), this);
        add_->setAccessibleName(text("button.addMedia"));
        connect(add_, &QPushButton::clicked, this, &MediaBox::pick);

        // Uploads go where the composer's do, with the same preparing and the same refusals; only pictures and videos.
        if (network::AttachmentTransfer* transfer = ctx_->reflexes ? ctx_->reflexes->attachmentTransfer() : nullptr) {
            uploads_ = new controller::ComposerAttachments(nullptr, transfer, ctx_->reflexes->prompts(), this);
            uploads_->setPicturesAndVideosOnly(true);
            if (ctx_->reflexes->maxFileBytes() > 0) uploads_->setMaxFileBytes(ctx_->reflexes->maxFileBytes());
            connect(uploads_, &controller::ComposerAttachments::trayChanged, this, [this] {
                refresh();
                emit changed();
            });
        }

        connect(tray_, &AttachmentTray::removeRequested, this, [this](const QString& key) {
            // A kept one goes from the step; the server lets it go when the reflex is saved without it.
            if (key.startsWith(QLatin1Char('k'))) {
                const int i = key.mid(1).toInt();
                if (i >= 0 && i < kept_.size()) kept_.removeAt(i);
                refresh();
                emit changed();
            } else if (uploads_) {
                uploads_->remove(key);
            }
        });

        // A kept one's picture arrives later than the step: drawn again once, after whatever said so.
        connect(&utils::AttachmentImages::instance(), &utils::AttachmentImages::changed, this, [this](const QString& id) {
            if (refreshQueued_) return;
            for (const QJsonValue& m : kept_)
                if (const auto face = faceOf(m.toObject()); face && face->id == id) {
                    refreshQueued_ = true;
                    QTimer::singleShot(0, this, [this] {
                        refreshQueued_ = false;
                        refresh();
                    });
                    return;
                }
        });

        refresh();
    }

    void MediaBox::write(QJsonObject& step) const {
        QJsonArray media = kept_;
        if (uploads_) {
            for (const controller::ComposerAttachments::Ready& r : uploads_->readyInOrder()) {
                if (!r.video) {
                    QJsonObject o = pictureJson(r.image);
                    o["kind"] = QStringLiteral("image");
                    media.append(o);
                    continue;
                }
                QJsonObject o{ {"kind", "video"}, {"id", r.file.id}, {"key", keyText(r.file.key)}, {"w", r.file.width}, {"h", r.file.height},
                               {"ms", static_cast<double>(r.file.durationMs)}, {"bytes", static_cast<double>(r.file.bytes)},
                               {"name", fitName(r.file.name, 128, 1600)} };
                if (r.poster) o["poster"] = pictureJson(*r.poster);
                media.append(o);
            }
        }
        if (!media.isEmpty()) step["media"] = media;
    }

    int MediaBox::count() const {
        return static_cast<int>(kept_.size()) + (uploads_ ? uploads_->shownCount() : 0);
    }

    bool MediaBox::busy() const {
        return uploads_ && !uploads_->isEmpty() && !uploads_->allReady() && !uploads_->anyFailed();
    }

    bool MediaBox::anyFailed() const {
        return uploads_ && uploads_->anyFailed();
    }

    void MediaBox::keep() {
        if (!uploads_ || uploads_->isEmpty() || !uploads_->allReady()) return;

        // What was uploaded is the reflex's now: named as kept, and this machine's copies kept so nothing is fetched back.
        QJsonObject step;
        write(step);
        kept_ = step.value("media").toArray();
        uploads_->commitSent(false, true);
        refresh();
    }

    void MediaBox::discardUploads() {
        if (uploads_) uploads_->clear();
    }

    void discardMedia(QWidget* going) {
        if (!going) return;
        for (MediaBox* box : going->findChildren<MediaBox*>()) box->discardUploads();
    }

    void MediaBox::pick() {
        if (!uploads_) return;

        // Not while a save is on its way: what it keeps once answered is what it sent.
        if (ctx_->saving && ctx_->saving()) return;

        // As many as fit in this post and in the whole reflex.
        const int room = std::min(kMaxMediaPerStep - count(), kMaxMediaPerReflex - (ctx_->mediaCount ? ctx_->mediaCount() : count()));
        IUserPrompts* prompts = ctx_->reflexes ? ctx_->reflexes->prompts() : nullptr;
        if (room <= 0) {
            if (prompts) prompts->warn(text("messageBox.mediaFull.title"), text("messageBox.mediaFull.body").arg(kMaxMediaPerStep).arg(kMaxMediaPerReflex));
            return;
        }

        // Remembered as the composer remembers it.
        QSettings settings;
        const QString start = settings.value(QStringLiteral("composer/attachDir"),
            QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();
        QStringList paths = QFileDialog::getOpenFileNames(window(), QCoreApplication::translate("MediaController", "dialog.mediaPick.title"), start,
            QCoreApplication::translate("MediaController", "dialog.mediaPick.filter")
                + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.gif *.mp4 *.m4v *.mov *.webm *.mkv *.avi *.ogv)"));
        if (paths.isEmpty() || !uploads_) return;
        settings.setValue(QStringLiteral("composer/attachDir"), QFileInfo(paths.first()).absolutePath());

        if (paths.size() > room) {
            paths = paths.mid(0, room);
            if (prompts) prompts->warn(text("messageBox.mediaFull.title"), text("messageBox.mediaFull.body").arg(kMaxMediaPerStep).arg(kMaxMediaPerReflex));
        }
        if (ctx_->reflexes && ctx_->reflexes->maxFileBytes() > 0) uploads_->setMaxFileBytes(ctx_->reflexes->maxFileBytes());
        uploads_->addFiles(paths, QString());
    }

    void MediaBox::refresh() {
        const qreal ratio = qGuiApp ? qGuiApp->devicePixelRatio() : 1.0;
        QVector<AttachmentTray::Item> tiles;
        for (int i = 0; i < kept_.size(); ++i) {
            const QJsonObject m = kept_.at(i).toObject();
            const bool video = m.value("kind").toString() == QLatin1String("video");

            AttachmentTray::Item t;
            t.key = QStringLiteral("k%1").arg(i);
            t.name = utils::MessageMarkup::safeFileName(m.value("name").toString(), 64);
            t.state = AttachmentTray::State::Ready;

            // Its picture as the chat has it, fetched once; a video without a poster as its file's glyph.
            if (const auto face = faceOf(m)) {
                const QSize size = QSize(face->width, face->height).scaled(64, 64, Qt::KeepAspectRatioByExpanding);
                const auto frame = utils::AttachmentImages::instance().frameFor(*face, size, false, true);
                if (frame.state == utils::AttachmentImages::State::Ready) t.thumb = video ? controller::ComposerAttachments::withPlayMark(frame.pixmap) : frame.pixmap;
                if (frame.state == utils::AttachmentImages::State::Failed) t.state = AttachmentTray::State::Failed;
            } else if (video) {
                const QColor ink = qGuiApp ? qGuiApp->palette().text().color() : QColor(Qt::white);
                const QColor paper = qGuiApp ? qGuiApp->palette().base().color() : QColor(Qt::black);
                t.thumb = FileGlyph::pixmap(t.name, QSize(64, 64), ratio, paper, ink);
            }
            tiles.append(t);
        }
        if (uploads_) tiles += uploads_->trayItems();

        // Nothing to show takes no room at all; the link that adds some sits with the step's other links.
        tray_->setItems(tiles);
        setVisible(!tiles.isEmpty());
        updateLink();
    }

    void MediaBox::updateLink() {
        add_->setVisible(uploads_ && count() < kMaxMediaPerStep);
    }
}
