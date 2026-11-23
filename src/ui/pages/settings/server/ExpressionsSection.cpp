#include "ExpressionsSection.h"

#include "src/session/ClientSession.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/Menu.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/widgets/FlowRow.h"
#include "src/ui/shell/OverlayMessages.h"
#include "src/ui/pages/settings/SettingsCard.h"
#include "src/media/AnimatedPicture.h"
#include "src/media/ExpressionCatalog.h"
#include "src/media/ImagePrep.h"

#include <QBuffer>
#include <algorithm>
#include <QImageReader>
#include <QCoreApplication>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

namespace ex = synapsys::model::expressions;
using synapsys::ui::SettingsCard;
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

    /** @brief A tile's edge, and its picture's, for each kind. */
    constexpr int kEmojiTile = 48;
    constexpr int kEmojiPicture = 32;
    constexpr int kStickerTile = 88;
    constexpr int kStickerPicture = 64;

    /** @brief The small menu button in a tile's corner. */
    constexpr int kMoreButton = 20;

    /** @brief Edge of an empty state's icon. */
    constexpr int kEmptyIcon = 28;

    /** @brief Sets a property and lets the style sheet see it. */
    void setStyleProperty(QWidget* widget, const char* name, const QVariant& value) {
        if (widget->property(name) == value) return;
        widget->setProperty(name, value);
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
    }

    /**
     * @class EmptyIcon
     * @brief An icon in the theme's muted colour, looked up whenever it is painted, so a theme change reaches it.
     */
    class EmptyIcon : public QLabel {
    public:
        EmptyIcon(QStringView name, QWidget* parent) : QLabel(parent), icon_(synapsys::ui::themedIcon(name)) {
            setFixedSize(kEmptyIcon, kEmptyIcon);
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter painter(this);
            icon_.paint(&painter, rect());
        }

    private:
        QIcon icon_;
    };
}

ExpressionsSection::ExpressionsSection(synapsys::session::ClientSession* session, QWidget* parent)
    : QWidget(parent), session_(session) {
    setObjectName("expressionsSection");

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    auto* column = new synapsys::ui::SettingsColumn(this);
    v->addWidget(column);

    emoji_ = buildCard(Kind::Emoji, column);
    stickers_ = buildCard(Kind::Sticker, column);
    column->addCard(emoji_.card);
    column->addCard(stickers_.card);

    auto& catalog = ExpressionCatalog::instance();
    connect(&catalog, &ExpressionCatalog::changed, this, &ExpressionsSection::rebuild);

    // Pictures that were not here yet, once they are.
    connect(&catalog, &ExpressionCatalog::framesAdvanced, this, [this] { if (missingPicture_ && isVisible()) rebuild(); });
    if (session_) connect(session_, &synapsys::session::ClientSession::limitsChanged, this, &ExpressionsSection::rebuild);
    rebuild();
}

ExpressionsSection::KindCard ExpressionsSection::buildCard(Kind kind, QWidget* parent) {
    const bool sticker = kind == Kind::Sticker;
    KindCard c;
    c.card = new SettingsCard(parent);

    // Upload in the heading while there is any; the empty state has its own.
    c.upload = synapsys::ui::settingsButton("secondary", c.card);
    c.upload->setText(sticker ? tr("button.uploadSticker") : tr("button.uploadEmoji"));
    c.card->addHeaderWidget(c.upload);
    connect(c.upload, &QPushButton::clicked, this, [this, kind] { upload(kind); });

    // The tiles, on as many lines as the width needs.
    c.grid = new FlowRow(c.card, 8);
    c.grid->layout()->setContentsMargins(16, 12, 16, 14);
    c.card->addBlock(c.grid);

    // None yet: what goes here, how large it may be, and the first upload.
    c.empty = new QWidget(c.card);
    auto* empty = new QVBoxLayout(c.empty);
    empty->setContentsMargins(16, 22, 16, 22);
    empty->setSpacing(8);
    c.emptyText = new QLabel(c.empty);
    c.emptyText->setObjectName("settingsRowHint");
    c.emptyText->setWordWrap(true);
    c.emptyText->setAlignment(Qt::AlignCenter);
    c.emptyText->setText((sticker ? tr("label.noStickers") : tr("label.noEmoji"))
                             .arg(ex::edgeOf(kind)).arg(ex::maxBytesOf(kind) / 1024));
    c.emptyUpload = synapsys::ui::settingsButton("secondary", c.empty);
    c.emptyUpload->setText(c.upload->text());
    connect(c.emptyUpload, &QPushButton::clicked, this, [this, kind] { upload(kind); });
    empty->addWidget(new EmptyIcon(sticker ? u"image" : u"react", c.empty), 0, Qt::AlignHCenter);
    empty->addWidget(c.emptyText);
    empty->addWidget(c.emptyUpload, 0, Qt::AlignHCenter);
    c.card->addBlock(c.empty);

    // Either one comes first under the heading, with its stronger line.
    c.empty->setProperty("first", true);

    // How the last change went: what the server says, shown as text.
    c.status = synapsys::ui::plainLabel(c.card->addNote(QString()));
    c.status->hide();
    return c;
}

void ExpressionsSection::setUploaderNames(NameForId uploader) {
    uploader_ = std::move(uploader);
    rebuild();
}

void ExpressionsSection::rebuild() {
    for (FlowRow* grid : { emoji_.grid, stickers_.grid })
        while (QLayoutItem* item = grid->layout()->takeAt(0)) {
            if (QWidget* w = item->widget()) {
                w->hide();
                w->deleteLater();
            }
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

        FlowRow* grid = sticker ? stickers_.grid : emoji_.grid;
        const int edge = sticker ? kStickerPicture : kEmojiPicture;
        const int tileEdge = sticker ? kStickerTile : kEmojiTile;
        const QString shown = sticker ? e.name : QLatin1Char(':') + e.name + QLatin1Char(':');

        auto* tile = new QToolButton(grid);
        tile->setObjectName("expressionTile");
        tile->setFixedSize(tileEdge, tileEdge);
        tile->setIconSize(QSize(edge, edge));
        tile->setCursor(Qt::PointingHandCursor);
        tile->setContextMenuPolicy(Qt::CustomContextMenu);
        tile->setAccessibleName(shown);
        tile->setProperty("expressionId", QVariant::fromValue<qulonglong>(e.id));
        tile->setProperty("expressionName", e.name);
        tile->setProperty("expressionKind", static_cast<int>(e.kind));

        // Still here: the first frame, so the page does not move.
        const QPixmap pm = catalog.picture(e.id, edge, devicePixelRatioF(), sticker);
        if (!pm.isNull()) tile->setIcon(QIcon(pm));
        else missingPicture_ = true;

        // Its name, whether it moves and who added it, on hover; the name is the server's text.
        const QString by = e.createdBy && uploader_ ? uploader_(e.createdBy) : QString();
        tile->setToolTip(synapsys::ui::plainToolTip(shown
            + (e.animated ? QStringLiteral("  ·  ") + tr("label.animated") : QString())
            + (by.isEmpty() ? QString() : QStringLiteral("\n") + tr("label.uploadedBy").arg(by))));

        // The menu from a click, a right click or the small button that shows on hover and focus.
        auto* more = new QToolButton(tile);
        more->setObjectName("expressionTileMore");
        more->setIcon(synapsys::ui::themedIcon(u"more"));
        more->setIconSize(QSize(14, 14));
        more->setFixedSize(kMoreButton, kMoreButton);
        more->setFocusPolicy(Qt::NoFocus);
        more->setAccessibleName(shown);
        more->setCursor(Qt::PointingHandCursor);
        more->move(tileEdge - kMoreButton - 2, 2);
        more->hide();
        tile->installEventFilter(this);

        connect(tile, &QToolButton::clicked, this, [this, tile] { openMenu(tile, tile->mapToGlobal(QPoint(0, tile->height()))); });
        connect(more, &QToolButton::clicked, this, [this, tile, more] {
            openMenu(tile, more->mapToGlobal(QPoint(0, more->height())));
        });
        connect(tile, &QWidget::customContextMenuRequested, this, [this, tile](const QPoint& at) {
            openMenu(tile, tile->mapToGlobal(at));
        });
        grid->addWidget(tile);
    }

    const int maxStill = session_ ? session_->limit(ex::kMaxStillEmojiSetting, 50) : 50;
    const int maxAnimated = session_ ? session_->limit(ex::kMaxAnimatedEmojiSetting, 50) : 50;
    const int maxStickers = session_ ? session_->limit(ex::kMaxStickersSetting, 30) : 30;
    emoji_.card->setTitle(tr("label.serverEmojiTitle"),
                          tr("label.emojiSlots").arg(still).arg(maxStill).arg(animated).arg(maxAnimated));
    stickers_.card->setTitle(tr("label.serverStickersTitle"), tr("label.stickerSlots").arg(stickers).arg(maxStickers));

    const bool emojiRoom = still < maxStill || animated < maxAnimated;
    const bool stickerRoom = stickers < maxStickers;
    for (QPushButton* b : { emoji_.upload, emoji_.emptyUpload }) b->setEnabled(emojiRoom);
    for (QPushButton* b : { stickers_.upload, stickers_.emptyUpload }) b->setEnabled(stickerRoom);

    // The grid or the empty state; Upload in the heading only beside a grid.
    const bool noEmoji = still + animated == 0;
    const bool noStickers = stickers == 0;
    for (auto [c, none] : { std::pair{ &emoji_, noEmoji }, std::pair{ &stickers_, noStickers } }) {
        c->grid->setVisible(!none);
        c->empty->setVisible(none);
        c->upload->setVisible(!none);
    }

    // One filled button on the page: the first empty state's.
    setStyleProperty(emoji_.emptyUpload, "class", noEmoji ? "primary" : "secondary");
    setStyleProperty(stickers_.emptyUpload, "class", noStickers && !noEmoji ? "primary" : "secondary");
}

bool ExpressionsSection::eventFilter(QObject* watched, QEvent* event) {
    auto* tile = qobject_cast<QToolButton*>(watched);
    if (tile && tile->objectName() == QLatin1String("expressionTile")) {
        const QEvent::Type type = event->type();
        if (type == QEvent::Enter || type == QEvent::FocusIn || type == QEvent::Leave || type == QEvent::FocusOut) {
            const bool shown = type == QEvent::Enter || type == QEvent::FocusIn || tile->underMouse() || tile->hasFocus();
            if (auto* more = tile->findChild<QToolButton*>("expressionTileMore")) more->setVisible(shown);
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ExpressionsSection::openMenu(QToolButton* tile, const QPoint& at) {
    const quint64 id = tile->property("expressionId").toULongLong();
    const QString name = tile->property("expressionName").toString();
    const auto kind = static_cast<Kind>(tile->property("expressionKind").toInt());

    // Not run in place: the catalog can change while it is open, and the tile go with it.
    auto* menu = new synapsys::ui::Menu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    QAction* rename = menu->addAction(synapsys::ui::menuIcon(u"edit"), tr("button.rename"));
    menu->addSeparator();
    QAction* remove = synapsys::ui::Menu::markDanger(menu->addAction(tr("button.remove")), u"del");

    connect(rename, &QAction::triggered, this, [this, id, name, kind] {
        synapsys::ui::askForText(this, tr("label.renameExpressionTitle"), tr("label.expressionNameLabel"), name,
                                 [this, id, kind](const QString& given) {
            const QString wanted = given.trimmed();
            if (!ex::isValidName(wanted)) {
                setStatus(kind, tr("errorMsg.expressionName"));
                return;
            }

            statusKind_ = kind;
            emit requestRename(id, wanted);
        });
    });
    connect(remove, &QAction::triggered, this, [this, id, name, kind] {
        synapsys::ui::askToConfirm(this, tr("label.removeExpressionTitle"), tr("label.removeExpressionBody").arg(name),
                                   [this, id, kind] {
            statusKind_ = kind;
            emit requestDelete(id);
        });
    });
    menu->popup(at);
}

void ExpressionsSection::setStatus(Kind kind, const QString& text) {
    KindCard& shown = kind == Kind::Sticker ? stickers_ : emoji_;
    KindCard& other = kind == Kind::Sticker ? emoji_ : stickers_;
    shown.status->setText(text);
    shown.status->setVisible(!text.isEmpty());
    other.status->clear();
    other.status->hide();
}

void ExpressionsSection::upload(Kind kind) {
    const QString path = QFileDialog::getOpenFileName(this, kind == Kind::Emoji ? tr("button.uploadEmoji") : tr("button.uploadSticker"),
                                                      QString(), tr("label.pictureFiles") + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.gif)"));
    if (path.isEmpty()) return;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > synapsys::utils::AnimatedPicture::kMaxSourceBytes) {
        setStatus(kind, tr("errorMsg.expressionSourceTooLarge"));
        return;
    }

    const QByteArray bytes = file.readAll();
    setStatus(kind, tr("label.preparingExpression"));

    // Scaling and re-encoding take a moment for an animation: not on the GUI thread.
    QPointer<ExpressionsSection> self(this);
    auto* watcher = new QFutureWatcher<Prepared>(this);
    connect(watcher, &QFutureWatcher<Prepared>::finished, this, [this, self, watcher, kind, path] {
        const Prepared p = watcher->result();
        watcher->deleteLater();
        if (!self) return;
        if (!p.error.isEmpty()) {
            setStatus(kind, p.error);
            return;
        }

        setStatus(kind, QString());
        synapsys::ui::askForText(this, kind == Kind::Emoji ? tr("label.nameEmojiTitle") : tr("label.nameStickerTitle"),
                                 tr("label.expressionNameLabel"), suggestedName(path),
                                 [this, kind, base64 = p.base64](const QString& given) {
            const QString name = given.trimmed();
            if (!ex::isValidName(name)) {
                setStatus(kind, tr("errorMsg.expressionName"));
                return;
            }

            statusKind_ = kind;
            setStatus(kind, tr("label.uploadingExpression"));
            emit requestAdd(ex::kindName(kind), name, base64);
        });
    });
    watcher->setFuture(QtConcurrent::run([bytes, kind] { return prepare(bytes, kind); }));
}

void ExpressionsSection::onAnswer(const QString& op, const QJsonObject& answer) {
    if (answer.value("status").toString() == QLatin1String("success")) {
        const auto e = ex::Expression::fromJson(answer.value("expression").toObject());
        const Kind kind = e ? e->kind : statusKind_;
        if (op == QLatin1String("add") && e) setStatus(kind, tr("label.expressionAdded").arg(e->name));
        else if (op == QLatin1String("rename") && e) setStatus(kind, tr("label.expressionRenamed").arg(e->name));
        else setStatus(kind, tr("label.expressionRemoved"));
        return;
    }

    const QString error = answer.value("error").toString();
    QString text;
    if (error == QLatin1String("NAME_TAKEN"))           text = tr("errorMsg.expressionNameTaken");
    else if (error == QLatin1String("INVALID_NAME"))    text = tr("errorMsg.expressionName");
    else if (error == QLatin1String("IMAGE_TOO_LARGE")) text = tr("errorMsg.expressionRefusedSize");
    else if (error == QLatin1String("IMAGE_INVALID"))   text = tr("errorMsg.expressionUnreadable");
    else if (error == QLatin1String("SLOTS_FULL"))      text = tr("errorMsg.expressionSlotsFull").arg(answer.value("max").toInt());
    else if (error == QLatin1String("FORBIDDEN"))       text = tr("errorMsg.expressionForbidden");
    else if (error == QLatin1String("RATE_LIMITED"))    text = tr("errorMsg.expressionTooFast");
    else                                                text = tr("errorMsg.expressionFailed");
    setStatus(statusKind_, text);
}
