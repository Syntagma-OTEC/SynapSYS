#include "ExpressionsSection.h"

#include "src/session/ClientSession.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/utils/AnimatedPicture.h"
#include "src/utils/ExpressionCatalog.h"
#include "src/utils/ImagePrep.h"

#include <QBuffer>
#include <algorithm>
#include <QImageReader>
#include <QCoreApplication>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

namespace ex = synapsys::model::expressions;
using synapsys::utils::ExpressionCatalog;

namespace {
    /** @brief A picture made ready to send, or why it could not be. */
    struct Prepared {
        QString base64;
        QString error;   ///< Translated; empty on success.
    };

    QString tr(const char* key) { return QCoreApplication::translate("ExpressionsSection", key); }

    /** @brief The part of @p image that is not wholly transparent; all of it if none is. */
    QRect visibleArea(const QImage& image) {
        const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
        int top = argb.height(), bottom = -1, left = argb.width(), right = -1;

        for (int y = 0; y < argb.height(); ++y) {
            const auto* line = reinterpret_cast<const QRgb*>(argb.constScanLine(y));
            for (int x = 0; x < argb.width(); ++x) {
                if (qAlpha(line[x]) <= 8) continue;
                top = std::min(top, y); bottom = std::max(bottom, y);
                left = std::min(left, x); right = std::max(right, x);
            }
        }
        return bottom < 0 ? argb.rect() : QRect(QPoint(left, top), QPoint(right, bottom));
    }

    /** @brief The part of an animation any of its frames shows, at most kMaxFrames of them looked at. */
    QRect visibleArea(const QByteArray& bytes, const QString& type, const QSize& canvas) {
        QByteArray copy = bytes;
        QBuffer buffer(&copy);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, type.toLatin1());
        reader.setAutoTransform(false);

        QRect area;
        for (int n = 0; n < synapsys::utils::AnimatedPicture::kMaxFrames; ++n) {
            const QImage frame = reader.read();
            if (frame.isNull()) break;
            area |= visibleArea(frame);
            if (area.size() == canvas) break;   // nothing left to trim
            if (!reader.canRead()) break;
        }
        return area.isEmpty() ? QRect(QPoint(0, 0), canvas) : area.intersected(QRect(QPoint(0, 0), canvas));
    }

    /**
     * @brief Makes a picked file into what the server takes for @p kind.
     *
     * Runs off the GUI thread; touches nothing but its arguments.
     */
    Prepared prepare(const QByteArray& bytes, ex::Kind kind) {
        namespace AP = synapsys::utils::AnimatedPicture;
        namespace ImagePrep = synapsys::utils::ImagePrep;

        const int edge = ex::edgeOf(kind);
        const qint64 maxBytes = ex::maxBytesOf(kind);
        const QString type = ImagePrep::sniff(bytes);
        if (type.isEmpty()) return { {}, tr("errorMsg.expressionUnreadable") };

        if (AP::isAnimation(bytes)) {
            const QSize canvas = ImagePrep::imageSize(bytes, type);
            if (!canvas.isValid()) return { {}, tr("errorMsg.expressionUnreadable") };

            // A sticker without the empty border around it, where every frame leaves one.
            const QRect area = kind == ex::Kind::Sticker ? visibleArea(bytes, type, canvas) : QRect(QPoint(0, 0), canvas);
            const QSize size = area.width() > edge || area.height() > edge
                ? area.size().scaled(edge, edge, Qt::KeepAspectRatio) : area.size();
            const AP::Result r = AP::make(bytes, QRectF(area), size.expandedTo(QSize(1, 1)), maxBytes);

            switch (r.error) {
            case AP::Error::None:          return { QString::fromLatin1(r.gif.toBase64()), {} };
            case AP::Error::TooLarge:      return { {}, tr("errorMsg.expressionTooLarge").arg(maxBytes / 1024) };
            case AP::Error::TooManyFrames: return { {}, tr("errorMsg.expressionTooManyFrames") };
            case AP::Error::Unreadable:    return { {}, tr("errorMsg.expressionUnreadable") };
            }
        }

        QImage image = ImagePrep::decode(bytes, type);
        if (image.isNull()) return { {}, tr("errorMsg.expressionUnreadable") };

        // A sticker without the empty border around it: what shows fills its box.
        if (kind == ex::Kind::Sticker) image = image.copy(visibleArea(image));
        if (image.width() > edge || image.height() > edge)
            image = image.scaled(edge, edge, Qt::KeepAspectRatio, Qt::SmoothTransformation);

        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        if (!image.convertToFormat(QImage::Format_ARGB32).save(&buffer, "PNG")) return { {}, tr("errorMsg.expressionUnreadable") };
        if (png.size() > maxBytes) return { {}, tr("errorMsg.expressionTooLarge").arg(maxBytes / 1024) };
        return { QString::fromLatin1(png.toBase64()), {} };
    }

    /** @brief A name the file suggests: what it is called, as a name may be written. */
    QString suggestedName(const QString& path) {
        QString name = QFileInfo(path).completeBaseName();
        name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_]+")), QStringLiteral("_"));
        name = name.left(32);
        while (name.endsWith(QLatin1Char('_'))) name.chop(1);
        return name.size() >= 2 ? name : QStringLiteral("emoji");
    }
}

ExpressionsSection::ExpressionsSection(synapsys::session::ClientSession* session, QWidget* parent)
    : QWidget(parent), session_(session) {
    setObjectName("expressionsSection");
    // Rows on the card, not in boxes of their own.
    setStyleSheet(QStringLiteral("#expressionRow, #expressionRow QLabel { background: transparent; border: none; }"));

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(16);

    auto* intro = new QLabel(tr("label.expressionsIntro"), this);
    intro->setObjectName("memberNote");
    intro->setWordWrap(true);
    v->addWidget(intro);

    auto card = [&](const QString& title, QLabel*& count, QPushButton*& add, QVBoxLayout*& rows, Kind kind) {
        auto* frame = new QFrame(this);
        frame->setObjectName("inviteCard");
        auto* column = new QVBoxLayout(frame);
        column->setContentsMargins(18, 16, 18, 18);
        column->setSpacing(10);

        auto* head = new QHBoxLayout;
        auto* name = new QLabel(title, frame);
        QFont bold = name->font();
        bold.setBold(true);
        name->setFont(bold);

        count = new QLabel(frame);
        count->setObjectName("memberNote");
        count->setWordWrap(true);
        add = new QPushButton(frame);
        add->setProperty("class", "secondary");
        add->setCursor(Qt::PointingHandCursor);

        head->addWidget(name);
        head->addSpacing(8);
        head->addWidget(count, 1);
        head->addWidget(add);
        column->addLayout(head);

        rows = new QVBoxLayout;
        rows->setSpacing(6);
        column->addLayout(rows);
        v->addWidget(frame);

        connect(add, &QPushButton::clicked, this, [this, kind] { upload(kind); });
    };

    card(tr("label.serverEmojiTitle"), emojiCount_, addEmoji_, emojiRows_, Kind::Emoji);
    card(tr("label.serverStickersTitle"), stickerCount_, addSticker_, stickerRows_, Kind::Sticker);
    addEmoji_->setText(tr("button.uploadEmoji"));
    addSticker_->setText(tr("button.uploadSticker"));

    status_ = new QLabel(this);
    status_->setObjectName("memberNote");
    status_->setWordWrap(true);
    v->addWidget(status_);
    v->addStretch(1);

    auto& catalog = ExpressionCatalog::instance();
    connect(&catalog, &ExpressionCatalog::changed, this, &ExpressionsSection::rebuild);

    // Pictures that were not here yet, once they are.
    connect(&catalog, &ExpressionCatalog::framesAdvanced, this, [this] { if (missingPicture_ && isVisible()) rebuild(); });
    if (session_) connect(session_, &synapsys::session::ClientSession::limitsChanged, this, &ExpressionsSection::rebuild);
    rebuild();
}

void ExpressionsSection::setUploaderNames(NameForId uploader) {
    uploader_ = std::move(uploader);
    rebuild();
}

void ExpressionsSection::rebuild() {
    for (QVBoxLayout* rows : { emojiRows_, stickerRows_ })
        while (QLayoutItem* item = rows->takeAt(0)) {
            if (QWidget* w = item->widget()) w->deleteLater();
            delete item;
        }

    auto& catalog = ExpressionCatalog::instance();
    missingPicture_ = false;
    int still = 0, animated = 0, stickers = 0;

    for (const auto& e : catalog.all()) {
        const bool sticker = e.kind == Kind::Sticker;
        if (sticker) ++stickers;
        else if (e.animated) ++animated;
        else ++still;

        auto* row = new QWidget(this);
        row->setObjectName(QStringLiteral("expressionRow"));
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(10);

        const int edge = sticker ? 64 : 32;
        auto* picture = new QLabel(row);
        picture->setFixedSize(edge, edge);
        picture->setAlignment(Qt::AlignCenter);

        // Still here: the first frame, so the page does not move.
        const QPixmap pm = catalog.picture(e.id, edge, devicePixelRatioF(), sticker);
        if (!pm.isNull()) picture->setPixmap(pm);
        else missingPicture_ = true;

        auto* text = new QLabel(row);
        text->setTextFormat(Qt::PlainText);
        const QString by = e.createdBy && uploader_ ? uploader_(e.createdBy) : QString();
        text->setText((sticker ? e.name : QLatin1Char(':') + e.name + QLatin1Char(':'))
                      + (e.animated ? QStringLiteral("  ·  ") + tr("label.animated") : QString())
                      + (by.isEmpty() ? QString() : QStringLiteral("\n") + tr("label.uploadedBy").arg(by)));

        auto* rename = new QPushButton(tr("button.rename"), row);
        auto* remove = new QPushButton(tr("button.remove"), row);
        for (QPushButton* b : { rename, remove }) {
            b->setProperty("class", "secondary");
            b->setCursor(Qt::PointingHandCursor);
        }

        h->addWidget(picture);
        h->addWidget(text, 1);
        h->addWidget(rename);
        h->addWidget(remove);
        (sticker ? stickerRows_ : emojiRows_)->addWidget(row);

        const quint64 id = e.id;
        const QString name = e.name;
        connect(rename, &QPushButton::clicked, this, [this, id, name] {
            synapsys::ui::askForText(this, tr("label.renameExpressionTitle"), tr("label.expressionNameLabel"), name,
                                     [this, id](const QString& given) {
                const QString wanted = given.trimmed();
                if (!ex::isValidName(wanted)) {
                    status_->setText(tr("errorMsg.expressionName"));
                    return;
                }

                emit requestRename(id, wanted);
            });
        });
        connect(remove, &QPushButton::clicked, this, [this, id, name] {
            synapsys::ui::askToConfirm(this, tr("label.removeExpressionTitle"), tr("label.removeExpressionBody").arg(name),
                                       [this, id] { emit requestDelete(id); });
        });
    }

    for (QVBoxLayout* rows : { emojiRows_, stickerRows_ }) {
        if (rows->count() > 0) continue;
        auto* none = new QLabel(tr("label.noExpressions"), this);
        none->setObjectName("memberNote");
        rows->addWidget(none);
    }

    const int maxStill = session_ ? session_->limit(ex::kMaxStillEmojiSetting, 50) : 50;
    const int maxAnimated = session_ ? session_->limit(ex::kMaxAnimatedEmojiSetting, 50) : 50;
    const int maxStickers = session_ ? session_->limit(ex::kMaxStickersSetting, 30) : 30;
    emojiCount_->setText(tr("label.emojiSlots").arg(still).arg(maxStill).arg(animated).arg(maxAnimated));
    stickerCount_->setText(tr("label.stickerSlots").arg(stickers).arg(maxStickers));
    addSticker_->setEnabled(stickers < maxStickers);
    addEmoji_->setEnabled(still < maxStill || animated < maxAnimated);
}

void ExpressionsSection::upload(Kind kind) {
    const QString path = QFileDialog::getOpenFileName(this, kind == Kind::Emoji ? tr("button.uploadEmoji") : tr("button.uploadSticker"),
                                                      QString(), tr("label.pictureFiles") + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.gif)"));
    if (path.isEmpty()) return;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > synapsys::utils::AnimatedPicture::kMaxSourceBytes) {
        status_->setText(tr("errorMsg.expressionSourceTooLarge"));
        return;
    }

    const QByteArray bytes = file.readAll();
    status_->setText(tr("label.preparingExpression"));

    // Scaling and re-encoding take a moment for an animation: not on the GUI thread.
    QPointer<ExpressionsSection> self(this);
    auto* watcher = new QFutureWatcher<Prepared>(this);
    connect(watcher, &QFutureWatcher<Prepared>::finished, this, [this, self, watcher, kind, path] {
        const Prepared p = watcher->result();
        watcher->deleteLater();
        if (!self) return;
        if (!p.error.isEmpty()) {
            status_->setText(p.error);
            return;
        }

        status_->clear();
        synapsys::ui::askForText(this, kind == Kind::Emoji ? tr("label.nameEmojiTitle") : tr("label.nameStickerTitle"),
                                 tr("label.expressionNameLabel"), suggestedName(path),
                                 [this, kind, base64 = p.base64](const QString& given) {
            const QString name = given.trimmed();
            if (!ex::isValidName(name)) {
                status_->setText(tr("errorMsg.expressionName"));
                return;
            }

            status_->setText(tr("label.uploadingExpression"));
            emit requestAdd(ex::kindName(kind), name, base64);
        });
    });
    watcher->setFuture(QtConcurrent::run([bytes, kind] { return prepare(bytes, kind); }));
}

void ExpressionsSection::onAnswer(const QString& op, const QJsonObject& answer) {
    if (answer.value("status").toString() == QLatin1String("success")) {
        const auto e = ex::Expression::fromJson(answer.value("expression").toObject());
        if (op == QLatin1String("add") && e) status_->setText(tr("label.expressionAdded").arg(e->name));
        else if (op == QLatin1String("rename") && e) status_->setText(tr("label.expressionRenamed").arg(e->name));
        else status_->setText(tr("label.expressionRemoved"));
        return;
    }

    const QString error = answer.value("error").toString();
    if (error == QLatin1String("NAME_TAKEN"))           status_->setText(tr("errorMsg.expressionNameTaken"));
    else if (error == QLatin1String("INVALID_NAME"))    status_->setText(tr("errorMsg.expressionName"));
    else if (error == QLatin1String("IMAGE_TOO_LARGE")) status_->setText(tr("errorMsg.expressionRefusedSize"));
    else if (error == QLatin1String("IMAGE_INVALID"))   status_->setText(tr("errorMsg.expressionUnreadable"));
    else if (error == QLatin1String("SLOTS_FULL"))      status_->setText(tr("errorMsg.expressionSlotsFull").arg(answer.value("max").toInt()));
    else if (error == QLatin1String("FORBIDDEN"))       status_->setText(tr("errorMsg.expressionForbidden"));
    else if (error == QLatin1String("RATE_LIMITED"))    status_->setText(tr("errorMsg.expressionTooFast"));
    else                                                status_->setText(tr("errorMsg.expressionFailed"));
}
