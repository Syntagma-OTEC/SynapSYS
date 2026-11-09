#include "MediaAlbums.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/components/elements/Media/CoverArt.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/Attachments/FileGlyph.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/utils/AttachmentImages.h"

#include <QCoreApplication>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <utility>

using synapsys::utils::AttachmentImages;
using synapsys::utils::MessageMarkup::Attachment;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("MediaAlbums", key); }

    constexpr int kCardMinWidth = 170;
    constexpr int kCardHeight = 84;
    constexpr int kCardCoverInset = 10;   ///< Around a card's cover: a 64 px square in its 84 px.
    constexpr int kGap = 10;
    constexpr int kMosaic = 150;
    constexpr int kThumb = 34;

    /** @brief Under this width the mosaic goes, so the name and buttons keep their room. */
    constexpr int kMosaicWidth = 520;

    /** @brief Under this height the other albums fold away, so its own items keep theirs: as the viewer's strip does. */
    constexpr int kOthersHeight = 520;

    QColor themed(const char* role) {
        const QColor c = synapsys::theme::ThemeColors::instance().color(QLatin1String(role));
        return c.isValid() ? c : QColor(Qt::gray);
    }

    QString glyphOf(MediaView::Kind kind) {
        switch (kind) {
            case MediaView::Kind::Video: return QStringLiteral(":/icons/assets/icons/media/play.svg");
            case MediaView::Kind::Audio: return QStringLiteral(":/icons/assets/icons/media/wave.svg");
            case MediaView::Kind::Link:  return QStringLiteral(":/icons/assets/icons/media/external.svg");
            case MediaView::Kind::Picture: break;
        }
        return QStringLiteral(":/icons/assets/icons/media/picture.svg");
    }

    QLabel* plainLabel(const QString& words, const char* objectName, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        return l;
    }

    /**
     * @brief A picture cut to fill @p box, at its middle, on the ground it is given; a sound without one, its gradient by
     *        @p seed; the glyph for what it is while it cannot.
     */
    void paintPicture(QPainter& p, const QRect& box, const Attachment& picture, MediaView::Kind kind, int glyph, const QString& seed = {}) {
        p.fillRect(box, themed("bg-elevated"));
        if (!picture.id.isEmpty()) {
            const QSize natural(std::max(1, picture.width), std::max(1, picture.height));
            const QSize cover = natural.scaled(box.size(), Qt::KeepAspectRatioByExpanding).expandedTo(QSize(1, 1));
            const auto frame = AttachmentImages::instance().frameFor(picture, cover, false);
            if (frame.state == AttachmentImages::State::Ready && !frame.pixmap.isNull()) {
                p.save();
                p.setClipRect(box);
                p.drawPixmap(QRect(box.center() - QPoint(cover.width() / 2, cover.height() / 2), cover), frame.pixmap);
                p.restore();
                return;
            }
        }
        if (kind == MediaView::Kind::Audio && !seed.isEmpty()) {
            synapsys::ui::cover::paint(p, QRectF(box), seed);
            return;
        }
        const QColor ink = kind == MediaView::Kind::Audio ? themed("accent") : themed("text-faint");
        p.drawPixmap(QRect(box.center() - QPoint(glyph / 2, glyph / 2), QSize(glyph, glyph)),
                     UiMessageDelegate::tintedIcon(glyphOf(kind), glyph, ink));
    }

    /** @brief An item's small picture in its row, drawn again when its picture arrives. */
    class Thumb : public QWidget {
    public:
        Thumb(const MediaView::Item& item, QWidget* parent) : QWidget(parent), picture_(item.picture), kind_(item.kind), seed_(item.sound.id) {
            setFixedSize(kThumb, kThumb);
            QObject::connect(&AttachmentImages::instance(), &AttachmentImages::changed, this, [this](const QString& id) {
                if (id == picture_.id) update();
            });
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            QPainterPath shape;
            shape.addRoundedRect(QRectF(rect()), 5, 5);
            p.setClipPath(shape);
            paintPicture(p, rect(), picture_, kind_, 16, seed_);
        }

    private:
        Attachment picture_;
        MediaView::Kind kind_;
        QString seed_;
    };

    /** @brief One item's row: its place or the playing mark, its picture, title, who added it, how long, and its menu. */
    class AlbumRow : public QFrame {
    public:
        std::function<void()> onClick;

    protected:
        void mouseReleaseEvent(QMouseEvent* event) override {
            if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()) && onClick)
                QMetaObject::invokeMethod(this, [this] { if (onClick) onClick(); }, Qt::QueuedConnection);
        }
    };
}

/**
 * @class MediaAlbumCover
 * @brief An album's picture: its cover, cut to fill a rounded square; without one, its own gradient.
 */
class MediaAlbumCover : public QWidget {
public:
    MediaAlbumCover(int side, int radius, QWidget* parent) : QWidget(parent), radius_(radius) {
        setFixedSize(side, side);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        QObject::connect(&AttachmentImages::instance(), &AttachmentImages::changed, this, [this](const QString& id) {
            if (id == cover_.id) update();
        });
    }

    void setAlbum(const MediaAlbum& album) {
        cover_ = album.cover;
        seed_ = album.id;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        QPainterPath shape;
        shape.addRoundedRect(QRectF(rect()), radius_, radius_);
        p.setClipPath(shape);

        // The cover once it is here; its gradient until then, and for good without one.
        synapsys::ui::cover::paint(p, QRectF(rect()), seed_);
        if (cover_.id.isEmpty()) return;
        const QSize natural(std::max(1, cover_.width), std::max(1, cover_.height));
        const QSize shown = natural.scaled(size(), Qt::KeepAspectRatioByExpanding).expandedTo(QSize(1, 1));
        const auto frame = AttachmentImages::instance().frameFor(cover_, shown, false);
        if (frame.state == AttachmentImages::State::Ready && !frame.pixmap.isNull())
            p.drawPixmap(QRect(rect().center() - QPoint(shown.width() / 2, shown.height() / 2), shown), frame.pixmap);
    }

private:
    Attachment cover_;
    QString seed_;
    int radius_ = 10;
};

// --- The cards ---

MediaAlbumGrid::MediaAlbumGrid(bool oneRow, QWidget* parent) : QWidget(parent), oneRow_(oneRow) {
    setObjectName(QStringLiteral("mediaPage"));
    grid_ = new QGridLayout(this);
    grid_->setContentsMargins(0, 0, 0, 0);
    grid_->setSpacing(kGap);
}

void MediaAlbumGrid::setAlbums(const QVector<MediaAlbum>& albums, bool mayCreate) {
    albums_ = albums;
    mayCreate_ = mayCreate;
    columns_ = 0;
    rebuild();
}

void MediaAlbumGrid::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    const int columns = std::max(1, (event->size().width() + kGap) / (kCardMinWidth + kGap));
    if (columns != columns_) rebuild();
}

void MediaAlbumGrid::rebuild() {
    columns_ = std::max(1, (width() + kGap) / (kCardMinWidth + kGap));
    while (QLayoutItem* item = grid_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }

    // An album's with its cover on the left; the new one's, words alone.
    auto card = [this](const QString& name, const QString& line, const MediaAlbum* album) {
        auto* b = new QPushButton(this);
        b->setObjectName(QStringLiteral("mediaAlbumCard"));
        b->setCursor(Qt::PointingHandCursor);
        b->setFixedHeight(kCardHeight);
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        b->setToolTip(synapsys::ui::plainToolTip(name));
        auto* row = new QHBoxLayout(b);
        row->setContentsMargins(album ? kCardCoverInset : 12, album ? kCardCoverInset : 10, 12, album ? kCardCoverInset : 10);
        row->setSpacing(12);
        if (album) {
            auto* cover = new MediaAlbumCover(kCardHeight - 2 * kCardCoverInset, 6, b);
            cover->setAlbum(*album);
            row->addWidget(cover, 0, Qt::AlignVCenter);
        }
        auto* column = new QVBoxLayout;
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(2);
        column->addStretch(1);
        row->addLayout(column, 1);
        // Cut with an ellipsis where the cover leaves too little room.
        auto* title = new ElidedLabel(b);
        title->setObjectName(QStringLiteral("mediaAlbumName"));
        title->setFullText(name);
        auto* meta = new ElidedLabel(b);
        meta->setObjectName(QStringLiteral("mediaMeta"));
        meta->setFullText(line);
        for (QLabel* l : { static_cast<QLabel*>(title), static_cast<QLabel*>(meta) }) {
            l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            l->setAttribute(Qt::WA_TransparentForMouseEvents);
            column->addWidget(l);
        }
        return b;
    };

    // In one row only as many as fit, the new one last.
    const int room = oneRow_ ? columns_ - (mayCreate_ ? 1 : 0) : int(albums_.size());
    int placed = 0;
    for (const MediaAlbum& a : std::as_const(albums_)) {
        if (placed >= room) break;
        QPushButton* b = card(a.name, a.count == 1 ? text("label.albumOneItem") : text("label.albumItems").arg(a.count), &a);
        const QString id = a.id;
        connect(b, &QPushButton::clicked, this, [this, id] { emit albumActivated(id); });
        grid_->addWidget(b, placed / columns_, placed % columns_);
        ++placed;
    }
    if (mayCreate_) {
        QPushButton* b = card(text("label.albumNew"), text("label.albumNewLine"), nullptr);
        connect(b, &QPushButton::clicked, this, &MediaAlbumGrid::newRequested);
        grid_->addWidget(b, placed / columns_, placed % columns_);
        ++placed;
    }
    // Every column as wide as the next; ones left from a wider width take nothing.
    for (int c = 0; c < std::max(columns_, grid_->columnCount()); ++c) grid_->setColumnStretch(c, c < columns_ ? 1 : 0);
    for (int r = 0; r < grid_->rowCount(); ++r) grid_->setRowStretch(r, 0);
    if (!oneRow_) grid_->setRowStretch(placed / columns_ + 1, 1);
}

// --- One album ---

MediaAlbumPage::MediaAlbumPage(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("mediaPage"));
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 4, 6, 0);
    outer->setSpacing(14);

    auto* back = new QPushButton(text("button.albums"), this);
    back->setObjectName(QStringLiteral("mediaOutlined"));
    back->setCursor(Qt::PointingHandCursor);
    back->setIcon(QIcon(UiMessageDelegate::tintedIcon(QStringLiteral(":/icons/assets/icons/media/back.svg"), 15, themed("text-primary"))));
    back->setIconSize(QSize(15, 15));
    outer->addWidget(back, 0, Qt::AlignLeft);

    // Its picture, its name and what it holds, and what may be done with it.
    auto* head = new QHBoxLayout;
    head->setSpacing(18);
    mosaic_ = new MediaAlbumCover(kMosaic, 10, this);
    head->addWidget(mosaic_, 0, Qt::AlignBottom);

    auto* words = new QVBoxLayout;
    words->setSpacing(6);
    words->addStretch(1);
    name_ = new ElidedLabel(this);
    name_->setObjectName(QStringLiteral("mediaAlbumHeading"));
    meta_ = new ElidedLabel(this);
    meta_->setObjectName(QStringLiteral("mediaAlbumMeta"));
    for (ElidedLabel* l : { name_, meta_ }) {
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        words->addWidget(l);
    }

    auto* buttons = new QWidget(this);
    buttons->setObjectName(QStringLiteral("mediaPage"));
    auto* flow = new FlowLayout(buttons, 8);
    flow->setContentsMargins(0, 6, 0, 0);
    playAll_ = new QPushButton(text("button.albumPlayAll"), buttons);
    playAll_->setIcon(QIcon(UiMessageDelegate::tintedIcon(QStringLiteral(":/icons/assets/icons/media/play.svg"), 13, Qt::white)));
    shuffle_ = new QPushButton(text("button.albumShuffle"), buttons);
    shuffle_->setProperty("class", "secondary");
    shuffle_->setIcon(QIcon(UiMessageDelegate::tintedIcon(QStringLiteral(":/icons/assets/icons/media/shuffle.svg"), 14, themed("text-primary"))));
    add_ = new QPushButton(text("button.albumAdd"), buttons);
    cover_ = new QPushButton(text("button.albumCover"), buttons);
    rename_ = new QPushButton(text("button.albumRename"), buttons);
    delete_ = new QPushButton(text("button.albumDelete"), buttons);
    for (QPushButton* b : { add_, cover_, rename_ }) b->setProperty("class", "secondary");
    delete_->setProperty("class", "destructive");
    for (QPushButton* b : { playAll_, shuffle_, add_, cover_, rename_, delete_ }) {
        b->setCursor(Qt::PointingHandCursor);
        flow->addWidget(b);
    }
    words->addWidget(buttons);
    head->addLayout(words, 1);
    outer->addLayout(head);

    // Its items, in order.
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("mediaAlbumScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("mediaPage"));
    rows_ = new QVBoxLayout(inner);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(2);
    empty_ = plainLabel(text("label.albumEmpty"), "mediaMessage", inner);
    empty_->setWordWrap(true);
    rows_->addWidget(empty_);
    rows_->addStretch(1);
    scroll->setWidget(inner);
    outer->addWidget(scroll, 1);

    // The others, along the foot.
    othersHead_ = plainLabel(text("label.albumOthers"), "mediaSectionHead", this);
    others_ = new MediaAlbumGrid(true, this);
    outer->addWidget(othersHead_);
    outer->addWidget(others_);

    connect(back, &QPushButton::clicked, this, &MediaAlbumPage::backRequested);
    connect(playAll_, &QPushButton::clicked, this, &MediaAlbumPage::playAllRequested);
    connect(shuffle_, &QPushButton::clicked, this, &MediaAlbumPage::shuffleRequested);
    connect(add_, &QPushButton::clicked, this, &MediaAlbumPage::addRequested);
    connect(cover_, &QPushButton::clicked, this, [this] { emit coverRequested(cover_->mapToGlobal(QPoint(0, cover_->height()))); });
    connect(rename_, &QPushButton::clicked, this, &MediaAlbumPage::renameRequested);
    connect(delete_, &QPushButton::clicked, this, &MediaAlbumPage::deleteRequested);
    connect(others_, &MediaAlbumGrid::albumActivated, this, &MediaAlbumPage::albumActivated);
    connect(others_, &MediaAlbumGrid::newRequested, this, &MediaAlbumPage::newRequested);
}

void MediaAlbumPage::setAlbum(const MediaAlbum& album, const QVector<MediaView::Item>& items, bool mayEdit, bool mayAdd) {
    album_ = album;
    items_ = items;
    mayEdit_ = mayEdit;

    // Its cover, or its gradient.
    mosaic_->setAlbum(album);

    name_->setFullText(album.name);
    name_->setToolTip(synapsys::ui::plainToolTip(album.name));
    QStringList meta;
    meta << (album.count == 1 ? text("label.albumOneItem") : text("label.albumItems").arg(album.count));
    if (!album.maker.isEmpty()) meta << text("label.albumMadeBy").arg(album.maker);
    meta_->setFullText(meta.join(QStringLiteral(" · ")));

    const bool playable = std::any_of(items.cbegin(), items.cend(), [](const MediaView::Item& i) {
        return i.kind == MediaView::Kind::Audio || i.kind == MediaView::Kind::Video;
    });
    playAll_->setVisible(playable);
    shuffle_->setVisible(std::count_if(items.cbegin(), items.cend(), [](const MediaView::Item& i) {
        return i.kind == MediaView::Kind::Audio || i.kind == MediaView::Kind::Video;
    }) > 1);
    add_->setVisible(mayEdit && mayAdd);
    cover_->setVisible(mayEdit);
    rename_->setVisible(mayEdit);
    delete_->setVisible(mayEdit);
    rebuildRows();
}

void MediaAlbumPage::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    mosaic_->setVisible(event->size().width() >= kMosaicWidth);
    fitOthers();
}

void MediaAlbumPage::setOthers(const QVector<MediaAlbum>& others, bool mayCreate) {
    others_->setAlbums(others, mayCreate);
    anyOthers_ = !others.isEmpty() || mayCreate;
    fitOthers();
}

void MediaAlbumPage::fitOthers() {
    const bool shown = anyOthers_ && height() >= kOthersHeight;
    othersHead_->setVisible(shown);
    others_->setVisible(shown);
}

void MediaAlbumPage::setPlaying(const QString& itemId) {
    if (itemId == playing_) return;

    // Only the two rows that change are marked: a track change anywhere does not rebuild an album of up to 200 rows.
    const QString was = std::exchange(playing_, itemId);
    for (int n = 0; n < items_.size() && n < rowBoxes_.size(); ++n)
        if (items_.at(n).id == was || items_.at(n).id == playing_) markRow(n);
}

void MediaAlbumPage::markRow(int n) {
    QWidget* row = rowBoxes_.at(n);
    QLabel* place = places_.at(n);
    if (!row || !place) return;

    const bool now = items_.at(n).id == playing_;
    row->setProperty("playing", now);
    row->style()->unpolish(row);
    row->style()->polish(row);

    if (now) {
        place->setText(QString());
        place->setPixmap(UiMessageDelegate::tintedIcon(QStringLiteral(":/icons/assets/icons/media/wave.svg"), 14, themed("accent")));
    } else {
        place->setPixmap(QPixmap());
        place->setText(QString::number(n + 1));
    }
}

void MediaAlbumPage::rebuildRows() {
    // Every row but the words for none and the stretch under them.
    while (rows_->count() > 2) {
        QLayoutItem* item = rows_->takeAt(1);
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    empty_->setVisible(items_.isEmpty());
    rowBoxes_.clear();
    places_.clear();

    for (int n = 0; n < items_.size(); ++n) {
        const MediaView::Item& item = items_.at(n);
        auto* row = new AlbumRow;
        row->setObjectName(QStringLiteral("mediaAlbumRow"));
        row->setProperty("playing", item.id == playing_);
        row->setCursor(Qt::PointingHandCursor);
        row->setFixedHeight(52);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(12, 0, 8, 0);
        line->setSpacing(14);

        auto* place = new QLabel(row);
        place->setObjectName(QStringLiteral("mediaMeta"));
        place->setFixedWidth(28);
        place->setAlignment(Qt::AlignCenter);
        if (item.id == playing_) place->setPixmap(UiMessageDelegate::tintedIcon(QStringLiteral(":/icons/assets/icons/media/wave.svg"), 14, themed("accent")));
        else place->setText(QString::number(n + 1));

        auto* title = new ElidedLabel(row);
        title->setObjectName(QStringLiteral("mediaAlbumRowTitle"));
        title->setFullText(item.title);
        title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        auto* by = new ElidedLabel(row);
        by->setObjectName(QStringLiteral("mediaMeta"));
        by->setFullText(text("label.albumBy").arg(item.by));
        by->setFixedWidth(120);
        const qint64 ms = item.kind == MediaView::Kind::Audio ? item.sound.durationMs : item.kind == MediaView::Kind::Video ? item.video.durationMs : 0;
        QLabel* length = plainLabel(ms > 0 ? FileGlyph::durationText(ms) : QString(), "mediaMeta", row);
        length->setFixedWidth(50);
        length->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

        auto* more = new QPushButton(row);
        more->setObjectName(QStringLiteral("mediaMenu"));
        more->setCursor(Qt::PointingHandCursor);
        more->setToolTip(text("tooltip.albumItemMenu"));
        more->setIcon(QIcon(UiMessageDelegate::tintedIcon(QStringLiteral(":/icons/assets/icons/more.svg"), 14, themed("text-muted"))));
        more->setIconSize(QSize(14, 14));
        more->setVisible(mayEdit_);

        line->addWidget(place);
        line->addWidget(new Thumb(item, row));
        line->addWidget(title, 1);
        line->addWidget(by);
        line->addWidget(length);
        line->addWidget(more);
        rows_->insertWidget(rows_->count() - 1, row);
        rowBoxes_.append(row);
        places_.append(place);

        const QString id = item.id;
        row->onClick = [this, id] { emit itemActivated(id); };
        connect(more, &QPushButton::clicked, this, [this, id, more] { emit itemMenuRequested(id, more->mapToGlobal(QPoint(0, more->height()))); });
        row->setToolTip(synapsys::ui::plainToolTip(item.title));
    }
}
