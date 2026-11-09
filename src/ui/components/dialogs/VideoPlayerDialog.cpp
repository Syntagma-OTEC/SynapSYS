#include "VideoPlayerDialog.h"

#include "src/ui/components/elements/Attachments/VideoPlayer.h"

#include <QKeyEvent>
#include <QVBoxLayout>

namespace {
    /** @brief Every window open, so the end of a login can close them. */
    QList<QPointer<VideoPlayerDialog>>& openWindows() {
        static QList<QPointer<VideoPlayerDialog>> windows;
        return windows;
    }
}

VideoPlayerDialog::VideoPlayerDialog(const synapsys::utils::MessageMarkup::FileAttachment& video,
                                     const synapsys::utils::MessageMarkup::Attachment& poster, bool dm, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(video.name.isEmpty() ? tr("label.videoTitle") : video.name);
    adopt(new VideoPlayer(video, poster, dm, this));
}

VideoPlayerDialog::VideoPlayerDialog(VideoPlayer* player, const QString& title, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(title.isEmpty() ? tr("label.videoTitle") : title);
    adopt(player);
}

VideoPlayerDialog::~VideoPlayerDialog() {
    openWindows().removeAll(this);
}

void VideoPlayerDialog::adopt(VideoPlayer* player) {
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("videoPlayer"));
    openWindows().append(this);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(10, 10, 10, 10);

    player_ = player;
    player->setParent(this);
    v->addWidget(player);
    player->show();

    // As large as the video, within most of the screen.
    resize(player->naturalSize().boundedTo(QSize(1280, 800)).expandedTo(QSize(560, 360)) + QSize(20, 60));
    player->setFocus();
}

VideoPlayer* VideoPlayerDialog::player() const {
    return player_;
}

VideoPlayer* VideoPlayerDialog::takePlayer() {
    VideoPlayer* player = player_;
    player_ = nullptr;

    if (player) {
        layout()->removeWidget(player);
        player->setParent(nullptr);
    }

    close();
    return player;
}

void VideoPlayerDialog::closeAll() {
    VideoPlayer::stopAll();

    const QList<QPointer<VideoPlayerDialog>> windows = openWindows();
    for (const QPointer<VideoPlayerDialog>& w : windows)
        if (w) w->close();
}

void VideoPlayerDialog::keyPressEvent(QKeyEvent* event) {
    if (player_ && player_->handleKey(event->key())) return;
    QDialog::keyPressEvent(event);
}
