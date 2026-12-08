#include "MediaPictureStage.h"
#include "MediaTiles.h"
#include "MediaReactions.h"
#include "src/ui/chat/ChannelBar.h"

#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/widgets/CurrentPageStack.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/media/ImageViewerDialog.h"
#include "src/ui/media/VideoPlayerDialog.h"
#include "src/ui/chat/attachments/VideoPlayer.h"
#include "MediaAlbums.h"
#include "MediaDock.h"
#include "src/media/SoundQueue.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {
    QPushButton* outlinedButton(const QString& words, const QString& icon, QWidget* parent) {
        auto* b = new QPushButton(words, parent);
        b->setObjectName(QStringLiteral("mediaOutlined"));
        b->setCursor(Qt::PointingHandCursor);
        if (!icon.isEmpty()) {
            b->setIcon(QIcon(synapsys::ui::tintedIcon(icon, 15, token("text-primary"))));
            b->setIconSize(QSize(15, 15));
        }
        return b;
    }

    QLabel* plainLabel(const QString& words, const char* objectName, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        return l;
    }
}

MediaView::MediaView(SoundQueue* sounds, QWidget* parent) : QWidget(parent), sounds_(sounds) {
    Q_ASSERT(sounds_);
    setObjectName(QStringLiteral("mediaView"));
    setAttribute(Qt::WA_StyledBackground, true);
    // A panel: with a wallpaper, it lets it through at the chosen opacity.
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    // The pages inside the panel's edge; the dock along its foot, edge to edge.
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    auto* inside = new QVBoxLayout;
    inside->setContentsMargins(12, 12, 12, 12);
    outer->addLayout(inside, 1);

    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("mediaPages"));
    inside->addWidget(pages_);

    dock_ = new MediaDock(sounds_, MediaDock::Spot::Foot, this);
    dock_->hide();
    outer->addWidget(dock_);
    connect(sounds_, &SoundQueue::currentChanged, this, [this](const QString& itemId) {
        playing_ = itemId;
        refreshTiles();
        refreshSoundStage();
    });
    connect(sounds_, &SoundQueue::playingChanged, this, &MediaView::refreshSoundStage);

    // --- The gallery: its filters over its tiles. ---
    gallery_ = new QWidget(pages_);
    gallery_->setObjectName(QStringLiteral("mediaPage"));
    auto* galleryColumn = new QVBoxLayout(gallery_);
    galleryColumn->setContentsMargins(0, 0, 0, 0);
    galleryColumn->setSpacing(10);

    auto* head = new QHBoxLayout;
    head->setSpacing(10);
    head->addStretch(1);

    status_ = plainLabel(QString(), "mediaStatus", gallery_);
    status_->hide();
    head->addWidget(status_);
    galleryColumn->addLayout(head);

    galleryBody_ = new QStackedWidget(gallery_);
    galleryBody_->setObjectName(QStringLiteral("mediaPages"));
    grid_ = new MediaTileList(false, galleryBody_);
    grid_->setItemDelegate(new MediaTileDelegate(this, nullptr, &playing_, kTileGap, grid_));
    galleryBody_->addWidget(grid_);

    message_ = plainLabel(QString(), "mediaMessage", galleryBody_);
    message_->setAlignment(Qt::AlignCenter);
    message_->setWordWrap(true);
    galleryBody_->addWidget(message_);

    albumGrid_ = new MediaAlbumGrid(false, galleryBody_);
    galleryBody_->addWidget(albumGrid_);
    galleryColumn->addWidget(galleryBody_, 1);
    pages_->addWidget(gallery_);

    // --- The viewer: as the board has it. ---
    viewer_ = new QWidget(pages_);
    viewer_->setObjectName(QStringLiteral("mediaPage"));
    auto* viewerColumn = new QVBoxLayout(viewer_);
    viewerColumn->setContentsMargins(0, 0, 0, 0);
    viewerColumn->setSpacing(10);

    auto* bar = new QHBoxLayout;
    bar->setSpacing(10);
    auto* back = outlinedButton(text("button.mediaGallery"), kBackIcon, viewer_);

    auto* words = new QVBoxLayout;
    words->setSpacing(0);
    title_ = plainLabel(QString(), "mediaTitle", viewer_);
    meta_ = plainLabel(QString(), "mediaMeta", viewer_);
    for (QLabel* l : { title_, meta_ }) l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    words->addWidget(title_);
    words->addWidget(meta_);

    menu_ = new QPushButton(viewer_);
    menu_->setObjectName(QStringLiteral("mediaMenu"));
    menu_->setCursor(Qt::PointingHandCursor);
    menu_->setToolTip(text("tooltip.mediaMenu"));
    menu_->setIcon(QIcon(synapsys::ui::tintedIcon(kMoreIcon, 16, token("text-muted"))));
    menu_->setIconSize(QSize(16, 16));

    popOut_ = outlinedButton(text("button.mediaPopOut"), kExternalIcon, viewer_);
    bar->addWidget(back);
    bar->addLayout(words, 1);
    bar->addWidget(menu_);
    bar->addWidget(popOut_);
    viewerColumn->addLayout(bar);

    // As tall as what it shows needs: a link's card asks more than a picture does.
    stage_ = new synapsys::ui::CurrentPageStack(viewer_);
    stage_->setObjectName(QStringLiteral("mediaPages"));

    picture_ = new MediaPictureStage(stage_);
    connect(picture_, &MediaPictureStage::clicked, this, [this] {
        const Item* item = itemById(open_);
        if (item && !item->picture.id.isEmpty())
            (new ImageViewerDialog({ item->picture }, 0, window()))->show();
    });
    stage_->addWidget(picture_);

    poster_ = new QWidget(stage_);
    auto* posterColumn = new QVBoxLayout(poster_);
    posterColumn->setContentsMargins(0, 0, 0, 0);
    posterPicture_ = new MediaPictureStage(poster_);
    posterPicture_->setPlayMark(true);
    posterPicture_->setToolTip(text("tooltip.mediaPlay"));
    connect(posterPicture_, &MediaPictureStage::clicked, this, &MediaView::play);
    posterColumn->addWidget(posterPicture_);
    stage_->addWidget(poster_);

    // A sound: its cover, or its glyph, to play it in the dock from.
    soundStage_ = new QWidget(stage_);
    auto* soundColumn = new QVBoxLayout(soundStage_);
    soundColumn->setContentsMargins(0, 0, 0, 0);
    soundPicture_ = new MediaPictureStage(soundStage_);
    soundPicture_->setPlayMark(true);
    soundPicture_->setGlyph(kWaveIcon);
    soundPicture_->setToolTip(text("tooltip.mediaPlaySound"));
    connect(soundPicture_, &MediaPictureStage::clicked, this, &MediaView::play);
    soundColumn->addWidget(soundPicture_);
    stage_->addWidget(soundStage_);

    // The player's own controls lie on the panel, as the board has them; only its picture is dark.
    playerPage_ = new QWidget(stage_);
    playerPage_->setObjectName(QStringLiteral("mediaPage"));
    auto* playerColumn = new QVBoxLayout(playerPage_);
    playerColumn->setContentsMargins(0, 0, 0, 0);
    stage_->addWidget(playerPage_);

    poppedPage_ = new QWidget(stage_);
    poppedPage_->setObjectName(QStringLiteral("mediaPopped"));
    poppedPage_->setAttribute(Qt::WA_StyledBackground, true);
    auto* poppedColumn = new QVBoxLayout(poppedPage_);
    poppedColumn->setAlignment(Qt::AlignCenter);
    poppedColumn->setSpacing(10);

    auto* poppedWords = plainLabel(text("label.mediaPoppedOut"), "mediaMessage", poppedPage_);
    poppedWords->setAlignment(Qt::AlignCenter);

    auto* bringBack = outlinedButton(text("button.mediaBringBack"), QString(), poppedPage_);
    poppedColumn->addWidget(poppedWords);
    poppedColumn->addWidget(bringBack, 0, Qt::AlignHCenter);
    stage_->addWidget(poppedPage_);

    linkCard_ = new QWidget(stage_);
    linkCard_->setObjectName(QStringLiteral("mediaLinkCard"));
    linkCard_->setAttribute(Qt::WA_StyledBackground, true);
    auto* linkColumn = new QVBoxLayout(linkCard_);
    linkColumn->setContentsMargins(16, 16, 16, 16);
    linkColumn->setSpacing(8);

    linkPicture_ = new MediaPictureStage(linkCard_);
    linkSite_ = plainLabel(QString(), "mediaMeta", linkCard_);
    linkTitle_ = plainLabel(QString(), "mediaLinkTitle", linkCard_);
    linkDescription_ = plainLabel(QString(), "mediaLinkText", linkCard_);
    for (QLabel* l : { linkTitle_, linkDescription_ }) l->setWordWrap(true);
    auto* openLink = new QPushButton(text("button.mediaOpenLink"), linkCard_);
    openLink->setCursor(Qt::PointingHandCursor);
    openLink->setIcon(QIcon(synapsys::ui::tintedIcon(kExternalIcon, 15, Qt::white)));

    // Its picture taking the room; without one, its words in the middle.
    linkColumn->addStretch(1);
    linkColumn->addWidget(linkPicture_, 6);
    linkColumn->addWidget(linkSite_);
    linkColumn->addWidget(linkTitle_);
    linkColumn->addWidget(linkDescription_);
    linkColumn->addWidget(openLink, 0, Qt::AlignLeft);
    linkColumn->addStretch(1);
    for (QLabel* l : { linkSite_, linkTitle_, linkDescription_ }) l->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    stage_->addWidget(linkCard_);
    viewerColumn->addWidget(stage_, 1);

    auto* foot = new QHBoxLayout;
    foot->setSpacing(10);
    reactions_ = new MediaReactions(viewer_);
    comments_ = new QPushButton(viewer_);
    comments_->setObjectName(QStringLiteral("sidePanelLink"));
    comments_->setCursor(Qt::PointingHandCursor);
    foot->addWidget(reactions_, 1);
    foot->addWidget(comments_);
    viewerColumn->addLayout(foot);

    strip_ = new MediaTileList(true, viewer_);
    strip_->setItemDelegate(new MediaTileDelegate(this, &open_, nullptr, 8, strip_));
    viewerColumn->addWidget(strip_);
    pages_->addWidget(viewer_);

    // --- An album. ---
    albumPage_ = new MediaAlbumPage(pages_);
    pages_->addWidget(albumPage_);
    connect(sounds_, &SoundQueue::currentChanged, albumPage_, &MediaAlbumPage::setPlaying);

    // What is asked for here goes to the controller.
    connect(grid_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (more_ && value >= grid_->verticalScrollBar()->maximum() - grid_->cell().height()) emit moreWanted();
    });
    connect(grid_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { emit itemActivated(item->data(kIdRole).toString()); });
    connect(strip_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { emit itemActivated(item->data(kIdRole).toString()); });

    connect(back, &QPushButton::clicked, this, &MediaView::backRequested);
    connect(popOut_, &QPushButton::clicked, this, &MediaView::popOut);
    connect(bringBack, &QPushButton::clicked, this, &MediaView::bringBack);

    connect(menu_, &QPushButton::clicked, this, [this] {
        if (!open_.isEmpty()) emit menuRequested(open_, menu_->mapToGlobal(QPoint(0, menu_->height())));
    });
    connect(openLink, &QPushButton::clicked, this, [this] {
        const Item* item = itemById(open_);
        if (item && !item->link.url.isEmpty()) emit linkOpenRequested(item->link.url, item->link.title);
    });

    connect(linkPicture_, &MediaPictureStage::clicked, openLink, &QPushButton::click);
    connect(comments_, &QPushButton::clicked, this, [this] { if (!open_.isEmpty()) emit commentsRequested(open_); });
    connect(reactions_, &MediaReactions::toggled, this, [this](const QString& key, bool on) { if (!open_.isEmpty()) emit reactionToggled(open_, key, on); });
    connect(reactions_, &MediaReactions::addRequested, this, [this](const QRect& anchor) { if (!open_.isEmpty()) emit reactionPickerRequested(open_, anchor); });

    showMessage(QString());
}

QSize MediaView::minimumSizeHint() const {
    // With room, it asks only for what it needs once short; short, for what it needs as it is,
    // so a window too short even for that grows rather than cutting the viewer off.
    const QSize needed = QWidget::minimumSizeHint();
    return roomy_ ? QSize(needed.width(), std::min(needed.height(), kShortHeight)) : needed;
}

void MediaView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    fitToHeight();
}

void MediaView::fitToHeight() {
    const bool roomy = height() >= kRoomyHeight;
    if (roomy == roomy_) return;
    roomy_ = roomy;

    // Short of room, the other items' strip goes first, then a link's description; the pictures may get smaller.
    strip_->setVisible(roomy_);
    for (MediaPictureStage* stage : { picture_, posterPicture_, soundPicture_, linkPicture_ })
        stage->setMinimumHeight(roomy_ ? kStageMinimum : kStageMinimumShort);

    const Item* item = itemById(open_);
    if (item && item->kind == Kind::Link) linkDescription_->setVisible(roomy_ && !item->link.description.isEmpty());

    // What it asks for changed with it.
    updateGeometry();
}

MediaView::~MediaView() {
    // A player here goes with the view; one popped out keeps playing in its window.
    dropPlayer();
}

const MediaView::Item* MediaView::itemById(const QString& id) const {
    const auto it = rows_.constFind(id);
    if (it != rows_.constEnd()) return &items_[*it];

    // One of an album's that the gallery has not shown.
    for (const Item& item : albumItems_)
        if (item.id == id) return &item;
    return nullptr;
}

void MediaView::setItems(const QVector<Item>& items, bool more) {
    items_ = items;
    more_ = more;
    rows_.clear();
    for (int i = 0; i < items_.size(); ++i) rows_.insert(items_[i].id, i);

    // The tiles, kept where they were scrolled to.
    const int scrolled = grid_->verticalScrollBar()->value();
    const int across = strip_->horizontalScrollBar()->value();
    for (MediaTileList* list : { grid_, strip_ }) {
        list->clear();
        for (const Item& item : std::as_const(items_)) {
            auto* tile = new QListWidgetItem(list);
            tile->setData(kIdRole, item.id);
            // Somebody else's words: never taken for markup.
            tile->setToolTip(synapsys::ui::plainToolTip(item.title));
        }
        list->relayout();
    }

    grid_->verticalScrollBar()->setValue(scrolled);
    strip_->horizontalScrollBar()->setValue(across);

    // The one open, gone: back to the gallery.
    if (!open_.isEmpty() && !itemById(open_) && pages_->currentWidget() == viewer_) showGallery();
    else if (!open_.isEmpty()) showOpen();
}

void MediaView::appendItems(const QVector<Item>& items, bool more) {
    more_ = more;
    for (const Item& item : items) {
        if (rows_.contains(item.id)) continue;

        rows_.insert(item.id, int(items_.size()));
        items_.append(item);
        for (MediaTileList* list : { grid_, strip_ }) {
            auto* tile = new QListWidgetItem(list);
            tile->setData(kIdRole, item.id);
            tile->setToolTip(synapsys::ui::plainToolTip(item.title));
        }
    }

    for (MediaTileList* list : { grid_, strip_ }) list->relayout();
}

void MediaView::prependItem(const Item& item) {
    if (rows_.contains(item.id)) return;

    items_.prepend(item);
    rows_.clear();
    for (int i = 0; i < items_.size(); ++i) rows_.insert(items_[i].id, i);

    for (MediaTileList* list : { grid_, strip_ }) {
        auto* tile = new QListWidgetItem;
        tile->setData(kIdRole, item.id);
        tile->setToolTip(synapsys::ui::plainToolTip(item.title));
        list->insertItem(0, tile);
        list->relayout();
    }
}

void MediaView::removeItem(const QString& id) {
    const auto at = rows_.constFind(id);
    if (at == rows_.constEnd()) return;

    const int row = *at;
    items_.removeAt(row);
    rows_.clear();
    for (int i = 0; i < items_.size(); ++i) rows_.insert(items_[i].id, i);

    for (MediaTileList* list : { grid_, strip_ }) {
        delete list->takeItem(row);
        list->relayout();
    }

    // The one open, gone: back to the gallery.
    if (id == open_ && pages_->currentWidget() == viewer_ && !itemById(open_)) showGallery();
}

void MediaView::updateItem(const Item& item) {
    for (Item& kept : albumItems_)
        if (kept.id == item.id) kept = item;
    const auto it = rows_.constFind(item.id);
    if (it == rows_.constEnd()) {
        if (item.id == open_ && pages_->currentWidget() == viewer_) showOpen();
        return;
    }

    items_[*it] = item;
    refreshTiles();
    if (item.id == open_ && pages_->currentWidget() == viewer_) showOpen();
}

void MediaView::refreshTiles() {
    grid_->viewport()->update();
    strip_->viewport()->update();
}

void MediaView::showGallery() {
    dropPlayer();
    open_.clear();
    fromAlbum_ = false;
    albumItems_.clear();
    pages_->setCurrentWidget(gallery_);
    refreshTiles();
}

void MediaView::showAlbumGrid() {
    galleryBody_->setCurrentWidget(albumGrid_);
}

void MediaView::showAlbum(const QVector<Item>& items) {
    dropPlayer();
    open_.clear();
    albumItems_ = items;
    fromAlbum_ = true;
    albumPage_->setPlaying(sounds_->currentItemId());
    pages_->setCurrentWidget(albumPage_);
}

bool MediaView::albumOpen() const {
    return fromAlbum_ && (pages_->currentWidget() == albumPage_ || pages_->currentWidget() == viewer_);
}

void MediaView::goBack() {
    if (!fromAlbum_ || pages_->currentWidget() != viewer_) {
        showGallery();
        return;
    }
    dropPlayer();
    open_.clear();
    pages_->setCurrentWidget(albumPage_);
}

void MediaView::openItem(const QString& itemId) {
    if (!itemById(itemId)) return;

    // From the gallery's tiles, the album is left behind.
    if (pages_->currentWidget() == gallery_) {
        fromAlbum_ = false;
        albumItems_.clear();
    }
    if (itemId != open_) dropPlayer();
    open_ = itemId;
    pages_->setCurrentWidget(viewer_);
    showOpen();

    // The strip at the one open, where it has a tile there.
    if (rows_.contains(itemId))
        if (QListWidgetItem* tile = strip_->item(rows_.value(itemId))) strip_->scrollToItem(tile, QAbstractItemView::PositionAtCenter);
    refreshTiles();
}

void MediaView::showOpen() {
    const Item* item = itemById(open_);
    if (!item) return;

    title_->setText(item->title);
    meta_->setText(item->meta);
    menu_->setVisible(item->mayChange);
    popOut_->setVisible(item->kind == Kind::Video);
    popOut_->setEnabled(!(popped_ && poppedId_ == item->id));

    switch (item->kind) {
        case Kind::Picture:
            picture_->setPicture(item->picture);
            stage_->setCurrentWidget(picture_);
            break;

        case Kind::Video:
            // Playing here, playing in its window, or its poster until it is played.
            if (player_ && player_->video().id == item->video.id) {
                stage_->setCurrentWidget(playerPage_);
            } else if (popped_ && poppedId_ == item->id) {
                stage_->setCurrentWidget(poppedPage_);
            } else {
                posterPicture_->setPicture(item->picture);
                stage_->setCurrentWidget(poster_);
            }
            break;

        case Kind::Audio:
            soundPicture_->setPicture(item->picture);
            soundPicture_->setGradientSeed(item->sound.id);
            refreshSoundStage();
            stage_->setCurrentWidget(soundStage_);
            break;

        case Kind::Link:
            linkPicture_->setPicture(item->picture);
            linkPicture_->setVisible(!item->picture.id.isEmpty());
            linkSite_->setText(synapsys::utils::MessageMarkup::previewSiteLine(item->link));
            linkTitle_->setText(item->link.title);
            linkDescription_->setText(item->link.description);
            linkDescription_->setVisible(roomy_ && !item->link.description.isEmpty());
            stage_->setCurrentWidget(linkCard_);
            break;
    }

    reactions_->setReactions(item->reactions, me_, canReact_);
    comments_->setText(item->comments > 1 ? text("button.mediaComments").arg(item->comments)
                       : item->comments == 1 ? text("button.mediaCommentOne") : text("button.mediaComment"));
    comments_->setVisible(item->comments > 0 || !item->threadId.isEmpty() || canReact_);
}

void MediaView::play() {
    const Item* item = itemById(open_);
    if (item && item->kind == Kind::Audio && !item->sound.id.isEmpty()) {
        // The one in the queue already plays or pauses; another starts there.
        if (sounds_->currentItemId() == item->id) {
            sounds_->togglePause();
            return;
        }
        SoundQueue::Entry entry;
        entry.itemId = item->id;
        entry.title = item->title;
        entry.by = item->by;
        entry.channelId = channelId_;
        entry.file = item->sound;
        entry.picture = item->picture;
        sounds_->play({ entry }, 0);
        return;
    }
    if (!item || item->kind != Kind::Video || item->video.id.isEmpty()) return;

    dropPlayer();
    player_ = new VideoPlayer(item->video, item->picture, false, playerPage_);
    playerPage_->layout()->addWidget(player_);
    stage_->setCurrentWidget(playerPage_);
    player_->setFocus();
}

void MediaView::popOut() {
    const Item* item = itemById(open_);
    if (!item || item->kind != Kind::Video) return;

    // Not playing yet: it starts in its window.
    if (!player_) {
        if (popped_) popped_->close();
        popped_ = new VideoPlayerDialog(item->video, item->picture, false, window());
        poppedId_ = item->id;
        popped_->show();
        watchPopped();
        popOut_->setEnabled(false);
        stage_->setCurrentWidget(poppedPage_);
        return;
    }

    // The player itself moves, still playing, into a window of its own.
    VideoPlayer* moving = player_;
    player_ = nullptr;
    playerPage_->layout()->removeWidget(moving);
    if (popped_) popped_->close();
    popped_ = new VideoPlayerDialog(moving, item->title, window());
    poppedId_ = item->id;
    popped_->show();
    watchPopped();
    popOut_->setEnabled(false);
    stage_->setCurrentWidget(poppedPage_);
}

void MediaView::watchPopped() {
    // Its window closed: the item shows its poster again, to play here.
    connect(popped_, &QObject::destroyed, this, [this, id = poppedId_] {
        if (poppedId_ == id) poppedId_.clear();
        if (open_ == id && pages_->currentWidget() == viewer_) showOpen();
    });
}

void MediaView::bringBack() {
    if (!popped_ || poppedId_ != open_) return;

    VideoPlayer* coming = popped_->takePlayer();
    popped_ = nullptr;
    poppedId_.clear();
    if (!coming) {
        showOpen();
        return;
    }

    dropPlayer();
    player_ = coming;
    coming->setParent(playerPage_);
    playerPage_->layout()->addWidget(coming);
    coming->show();
    stage_->setCurrentWidget(playerPage_);
    popOut_->setEnabled(true);
}

void MediaView::dropPlayer() {
    if (!player_) return;

    // Later, not now: this can run from a click inside it.
    VideoPlayer* going = player_;
    player_ = nullptr;
    playerPage_->layout()->removeWidget(going);
    going->pause();
    going->hide();
    going->deleteLater();

    // Its width goes with it: the stage no longer holds the view as wide as the player's controls.
    playerPage_->layout()->invalidate();
    stage_->updateGeometry();
}

void MediaView::showMessage(const QString& words) {
    message_->setText(words);
    galleryBody_->setCurrentWidget(words.isEmpty() ? static_cast<QWidget*>(grid_) : static_cast<QWidget*>(message_));
}

void MediaView::showFiltersIn(ChannelBar* bar, int filter) {
    bar->setTabs({ text("tab.mediaAll"), text("tab.mediaPictures"), text("tab.mediaVideos"), text("tab.mediaSounds"), text("tab.mediaLinks"),
                   text("tab.mediaAlbums") },
                 std::clamp(filter, 0, 5),
                 { QStringLiteral("layout-grid"), QStringLiteral("image"), QStringLiteral("video"), QStringLiteral("sound"), QStringLiteral("link"),
                   QStringLiteral("album") });
}

void MediaView::setStatus(const QString& words) {
    status_->setText(words);
    status_->setVisible(!words.isEmpty());
}

void MediaView::setCanReact(bool canReact) {
    canReact_ = canReact;
    if (!open_.isEmpty() && pages_->currentWidget() == viewer_) showOpen();
}

void MediaView::refreshSoundStage() {
    const bool current = !open_.isEmpty() && sounds_->currentItemId() == open_;
    soundPicture_->setSoundState(current, current && sounds_->isPlaying());
    soundPicture_->setToolTip(current && sounds_->isPlaying() ? text("tooltip.mediaPauseSound") : text("tooltip.mediaPlaySound"));
}

void MediaView::setDockShown(bool shown) {
    dock_->setVisible(shown);
}

void MediaView::clear() {
    dropPlayer();
    if (popped_) popped_->close();
    popped_ = nullptr;
    poppedId_.clear();
    open_.clear();
    items_.clear();
    rows_.clear();
    albumItems_.clear();
    fromAlbum_ = false;
    grid_->clear();
    strip_->clear();
    pages_->setCurrentWidget(gallery_);
}
