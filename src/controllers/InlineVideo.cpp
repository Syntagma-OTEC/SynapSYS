#include "InlineVideo.h"

#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/dialogs/VideoPlayerDialog.h"
#include "src/ui/components/elements/Attachments/VideoPlayer.h"
#include "src/ui/components/elements/Media/MediaDock.h"
#include "src/ui/components/elements/Media/SoundQueue.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/views/UiMessageView.h"

#include <QCoreApplication>
#include <QEvent>
#include <QPushButton>
#include <QScrollBar>
#include <QTimer>

namespace synapsys::controller {

namespace {
    QString text(const char* key) { return QCoreApplication::translate("InlineVideo", key); }

    QPushButton* controlButton(const QString& icon, const QString& tip) {
        auto* b = new QPushButton;
        b->setObjectName(QStringLiteral("videoControl"));
        b->setIcon(QIcon(icon));
        b->setToolTip(tip);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    }
}

InlineVideo::InlineVideo(QWidget* window, SoundQueue* sounds, QObject* parent) : QObject(parent), window_(window), sounds_(sounds) {
    Q_ASSERT(sounds_);
    placeTimer_ = new QTimer(this);
    placeTimer_->setSingleShot(true);
    placeTimer_->setInterval(0);
    connect(placeTimer_, &QTimer::timeout, this, &InlineVideo::place);
}

InlineVideo::~InlineVideo() {
    for (const QMetaObject::Connection& c : std::as_const(watching_)) disconnect(c);
}

void InlineVideo::play(UiMessageView* view, const QModelIndex& index, int fileIndex,
                       const utils::MessageMarkup::FileAttachment& video, const utils::MessageMarkup::Attachment& poster, bool dm) {
    if (!view || !index.isValid()) return;

    stop();
    name_ = video.name;
    attach(view, index, fileIndex);

    player_ = new VideoPlayer(video, poster, dm, view->viewport());
    player_->setCompact(true);

    auto* popOut = controlButton(QStringLiteral(":/icons/assets/icons/media/external.svg"), text("tooltip.videoPopOut"));
    auto* close = controlButton(QStringLiteral(":/icons/assets/icons/close.svg"), text("tooltip.videoClose"));
    player_->addControl(popOut);
    player_->addControl(close);
    popOutButton_ = popOut;
    closeButton_ = close;

    connect(popOut, &QPushButton::clicked, this, &InlineVideo::popOut);
    connect(close, &QPushButton::clicked, this, &InlineVideo::stop);

    place();
    if (player_) {
        player_->show();
        player_->setFocus();
    }
}

void InlineVideo::playSound(UiMessageView* view, const QModelIndex& index, int fileIndex,
                            const utils::MessageMarkup::FileAttachment& sound, bool dm, const QString& channelId) {
    if (!view || !index.isValid()) return;

    stop();
    name_ = sound.name;
    attach(view, index, fileIndex);

    // Played in the queue, unless it is what plays already, perhaps since before this channel was left.
    const QString item = messageId_ + QLatin1Char('/') + QString::number(fileIndex);
    if (sounds_->currentItemId() != item) {
        SoundQueue::Entry entry;
        entry.itemId = item;
        entry.title = sound.name.isEmpty() ? QCoreApplication::translate("UiMessageDelegate", "label.unnamedFile") : sound.name;
        entry.by = index.data(UiMessageModel::ShownNameRole).toString();
        entry.channelId = channelId;
        entry.dm = dm;
        entry.file = sound;
        sounds_->play({ entry }, 0);
    }

    // The queue's bar on the card while it is the one playing; it stopping, or another starting, lets the card go.
    sound_ = new MediaDock(sounds_, MediaDock::Place::Card, view->viewport());
    connect(sounds_, &SoundQueue::currentChanged, sound_, [this, item](const QString& playing) { if (playing != item) stop(); });
    emit cardShowsSound(true);

    place();
}

void InlineVideo::attach(UiMessageView* view, const QModelIndex& index, int fileIndex) {
    view_ = view;
    index_ = index;
    messageId_ = index.data(UiMessageModel::MessageIdRole).toString();
    file_ = fileIndex;

    // The card makes room for the controls first, then the player goes on it.
    auto* delegate = static_cast<UiMessageDelegate*>(view->itemDelegate());
    delegate->setInlineVideo(messageId_, fileIndex);
    view->doItemsLayout();

    // Kept on its card however the list moves.
    QAbstractItemModel* model = view->model();
    watching_ << connect(view->verticalScrollBar(), &QScrollBar::valueChanged, this, &InlineVideo::schedule)
              << connect(model, &QAbstractItemModel::rowsInserted, this, &InlineVideo::schedule)
              << connect(model, &QAbstractItemModel::rowsRemoved, this, &InlineVideo::schedule)
              << connect(model, &QAbstractItemModel::rowsMoved, this, &InlineVideo::schedule)
              << connect(model, &QAbstractItemModel::modelReset, this, &InlineVideo::schedule)
              << connect(model, &QAbstractItemModel::layoutChanged, this, &InlineVideo::schedule)
              << connect(model, &QAbstractItemModel::dataChanged, this, &InlineVideo::schedule);
    view->viewport()->installEventFilter(this);
}

QWidget* InlineVideo::shown() const {
    if (player_) return player_;
    return sound_;
}

void InlineVideo::stop() {
    release(false);
}

void InlineVideo::release(bool keepPlayer) {
    for (const QMetaObject::Connection& c : std::as_const(watching_)) disconnect(c);
    watching_.clear();
    placeTimer_->stop();

    if (view_) {
        view_->viewport()->removeEventFilter(this);
        static_cast<UiMessageDelegate*>(view_->itemDelegate())->setInlineVideo(QString(), -1);
        view_->doItemsLayout();
        view_->viewport()->update();
    }

    // Later, not now: this can run from a click on one of its own buttons.
    if (player_ && !keepPlayer) {
        player_->pause();
        player_->hide();
        player_->deleteLater();
    }
    // A sound's card goes; the sound goes on, its bar in the sidebar.
    if (MediaDock* sound = sound_) {
        sound_ = nullptr;
        sound->hide();
        sound->deleteLater();
        emit cardShowsSound(false);
    }

    player_ = nullptr;
    view_ = nullptr;
    index_ = QPersistentModelIndex();
    messageId_.clear();
    file_ = -1;
}

bool InlineVideo::eventFilter(QObject* watched, QEvent* event) {
    if (view_ && watched == view_->viewport() && event->type() == QEvent::Resize) schedule();
    return QObject::eventFilter(watched, event);
}

void InlineVideo::schedule() {
    if (shown() && !placeTimer_->isActive()) placeTimer_->start();
}

void InlineVideo::place() {
    QWidget* player = shown();
    if (!player || !view_) {
        stop();
        return;
    }

    // Its message where it is now: the same row, or found again after the list was filled anew.
    auto* model = qobject_cast<UiMessageModel*>(view_->model());
    QModelIndex index = index_;
    if (!index.isValid() || index.data(UiMessageModel::MessageIdRole).toString() != messageId_) {
        const int row = model ? model->rowForMessageId(messageId_) : -1;
        index = row >= 0 ? model->index(row, 0) : QModelIndex();
        index_ = index;
    }

    if (!index.isValid() || index.data(UiMessageModel::DeletedRole).toBool()) {
        stop();
        return;
    }

    auto* delegate = static_cast<UiMessageDelegate*>(view_->itemDelegate());
    const QRect at = delegate->inlineVideoRect(view_->visualRect(index), index);
    if (at.isNull()) {
        // Not laid out, or laid out without it, as while choosing messages: out of the way until it is.
        player->hide();
        return;
    }

    player->setGeometry(at);
    player->show();
}

void InlineVideo::popOut() {
    if (!player_) return;

    // The player itself moves, still playing; the buttons that were the card's go.
    VideoPlayer* moving = player_;
    for (QPointer<QWidget> button : { popOutButton_, closeButton_ })
        if (button) {
            button->hide();
            button->deleteLater();
        }

    release(true);
    moving->setCompact(false);
    (new VideoPlayerDialog(moving, name_, window_))->show();
}

}
