#include "VideoPlayerDialog.h"

#include "src/ui/components/elements/Attachments/FileGlyph.h"
#include "src/ui/components/elements/Attachments/SaveAttachment.h"
#include "src/utils/AttachmentFiles.h"
#include "src/utils/AttachmentImages.h"
#include "src/utils/VideoSniff.h"

#include <QAudioOutput>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMediaPlayer>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QStackedWidget>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>
#include <QVideoWidget>

using synapsys::utils::AttachmentFiles;
using synapsys::utils::AttachmentImages;

namespace {
    constexpr qint64 kSeekStepMs = 5000;

    /** @brief Every player open, so the end of a login can close them. */
    QList<QPointer<VideoPlayerDialog>>& openPlayers() {
        static QList<QPointer<VideoPlayerDialog>> players;
        return players;
    }
}

VideoPlayerDialog::VideoPlayerDialog(const synapsys::utils::MessageMarkup::FileAttachment& video,
                                     const synapsys::utils::MessageMarkup::Attachment& poster, bool dm, QWidget* parent)
    : QDialog(parent), video_(video), poster_(poster), dm_(dm)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(video_.name.isEmpty() ? tr("label.videoTitle") : video_.name);
    setObjectName("videoPlayer");
    openPlayers().append(this);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(10, 10, 10, 10);
    v->setSpacing(8);

    // While it arrives: the poster, and how far along it is.
    pages_ = new QStackedWidget(this);
    auto* wait = new QWidget(pages_);
    auto* wv = new QVBoxLayout(wait);
    wv->setAlignment(Qt::AlignCenter);
    waitPicture_ = new QLabel(wait);
    waitPicture_->setAlignment(Qt::AlignCenter);
    waitText_ = new QLabel(wait);
    waitText_->setTextFormat(Qt::PlainText);
    waitText_->setAlignment(Qt::AlignCenter);
    waitBar_ = new QProgressBar(wait);
    waitBar_->setRange(0, 1000);
    waitBar_->setTextVisible(false);
    waitBar_->setFixedWidth(280);
    wv->addWidget(waitPicture_);
    wv->addWidget(waitText_);
    wv->addWidget(waitBar_, 0, Qt::AlignHCenter);
    pages_->addWidget(wait);

    screen_ = new QVideoWidget(pages_);
    pages_->addWidget(screen_);
    v->addWidget(pages_, 1);

    auto* controls = new QHBoxLayout;
    controls->setSpacing(8);
    play_ = new QPushButton(this);
    play_->setIcon(style()->standardIcon(QStyle::SP_MediaPlay));
    play_->setToolTip(tr("tooltip.playPause"));
    play_->setProperty("class", "secondary");
    position_ = new QSlider(Qt::Horizontal, this);
    time_ = new QLabel(this);
    time_->setMinimumWidth(time_->fontMetrics().horizontalAdvance(QStringLiteral("00:00:00 / 00:00:00")));
    volume_ = new QSlider(Qt::Horizontal, this);
    volume_->setRange(0, 100);
    volume_->setFixedWidth(90);
    volume_->setToolTip(tr("tooltip.volume"));
    save_ = new QPushButton(tr("button.saveAs"), this);
    save_->setProperty("class", "secondary");
    fullScreen_ = new QPushButton(tr("button.fullScreen"), this);
    fullScreen_->setProperty("class", "secondary");
    controls->addWidget(play_);
    controls->addWidget(position_, 1);
    controls->addWidget(time_);
    controls->addWidget(volume_);
    controls->addWidget(save_);
    controls->addWidget(fullScreen_);
    v->addLayout(controls);
    for (QWidget* w : std::initializer_list<QWidget*>{ play_, position_, volume_ }) w->setEnabled(false);

    player_ = new QMediaPlayer(this);
    audio_ = new QAudioOutput(this);
    player_->setAudioOutput(audio_);
    player_->setVideoOutput(screen_);
    const int remembered = QSettings().value(QStringLiteral("player/volume"), 80).toInt();
    volume_->setValue(std::clamp(remembered, 0, 100));
    audio_->setVolume(volume_->value() / 100.0f);

    connect(play_, &QPushButton::clicked, this, [this] {
        if (player_->playbackState() == QMediaPlayer::PlayingState) player_->pause();
        else player_->play();
    });
    connect(player_, &QMediaPlayer::playbackStateChanged, this, [this](QMediaPlayer::PlaybackState s) {
        play_->setIcon(style()->standardIcon(s == QMediaPlayer::PlayingState ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay));
    });
    connect(player_, &QMediaPlayer::durationChanged, this, [this](qint64 d) {
        position_->setRange(0, int(std::min<qint64>(d, INT_MAX)));
        updateTime();
    });
    connect(player_, &QMediaPlayer::positionChanged, this, [this](qint64 p) {
        if (!position_->isSliderDown()) position_->setValue(int(std::min<qint64>(p, INT_MAX)));
        updateTime();
    });
    connect(position_, &QSlider::sliderMoved, player_, [this](int ms) { player_->setPosition(ms); });
    connect(volume_, &QSlider::valueChanged, this, [this](int value) {
        audio_->setVolume(value / 100.0f);
        QSettings().setValue(QStringLiteral("player/volume"), value);
    });
    connect(player_, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error error, const QString&) {
        if (error != QMediaPlayer::NoError) fail(tr("label.videoCannotPlay"));
    });
    connect(save_, &QPushButton::clicked, this, [this] { SaveAttachment::ask(this, video_, dm_); });
    fullScreen_->setToolTip(tr("tooltip.fullScreen"));
    connect(fullScreen_, &QPushButton::clicked, this, &VideoPlayerDialog::toggleFullScreen);
    screen_->installEventFilter(this);

    connect(&AttachmentFiles::instance(), &AttachmentFiles::changed, this, [this](const QString& id) {
        if (id == video_.id) refresh();
    });
    connect(&AttachmentImages::instance(), &AttachmentImages::changed, this, [this](const QString& id) {
        if (id == poster_.id && !started_) refresh();
    });

    // As large as the video, within most of the screen.
    QSize natural(video_.width, video_.height);
    if (natural.isEmpty()) natural = QSize(960, 540);
    resize(natural.boundedTo(QSize(1280, 800)).expandedTo(QSize(560, 360)) + QSize(20, 60));

    AttachmentFiles::instance().fetch(video_, dm_);
    refresh();
}

VideoPlayerDialog::~VideoPlayerDialog() {
    openPlayers().removeAll(this);
    // The player reads from the reader on its own thread; it stops first.
    player_->stop();
    player_->setSourceDevice(nullptr);
    // The picture's window has no parent to take it along.
    delete fullWindow_;
}

void VideoPlayerDialog::closeAll() {
    const QList<QPointer<VideoPlayerDialog>> players = openPlayers();
    for (const QPointer<VideoPlayerDialog>& p : players) {
        if (!p) continue;
        // Now, not when the deferred delete comes round: the reader's file goes next.
        p->player_->stop();
        p->player_->setSourceDevice(nullptr);
        if (p->fullWindow_) p->fullWindow_->hide();
        p->close();
    }
}

void VideoPlayerDialog::toggleFullScreen() {
    if (!started_) return;
    if (!fullWindow_) {
        fullWindow_ = new QWidget(nullptr, Qt::Window);
        fullWindow_->setAttribute(Qt::WA_DeleteOnClose, false);
        fullWindow_->setWindowTitle(windowTitle());
        fullWindow_->setStyleSheet(QStringLiteral("background: black;"));
        auto* l = new QVBoxLayout(fullWindow_);
        l->setContentsMargins(0, 0, 0, 0);
        pages_->removeWidget(screen_);
        l->addWidget(screen_);
        screen_->show();
        fullWindow_->installEventFilter(this);
        fullWindow_->showFullScreen();
        fullWindow_->activateWindow();
        return;
    }
    // Back into the dialog, and the window it filled the screen in goes.
    QWidget* window = fullWindow_;
    fullWindow_ = nullptr;
    window->removeEventFilter(this);
    pages_->addWidget(screen_);
    pages_->setCurrentWidget(screen_);
    window->hide();
    window->deleteLater();
    activateWindow();
}

bool VideoPlayerDialog::handleKey(int key) {
    switch (key) {
        case Qt::Key_Space:
            play_->click();
            return true;
        case Qt::Key_Left:
            player_->setPosition(std::max<qint64>(0, player_->position() - kSeekStepMs));
            return true;
        case Qt::Key_Right:
            player_->setPosition(std::min(player_->duration(), player_->position() + kSeekStepMs));
            return true;
        case Qt::Key_F:
            toggleFullScreen();
            return true;
        case Qt::Key_Escape:
            if (fullWindow_) {
                toggleFullScreen();
                return true;
            }
            return false;
        default:
            return false;
    }
}

bool VideoPlayerDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == screen_ && event->type() == QEvent::MouseButtonDblClick) {
        toggleFullScreen();
        return true;
    }
    if (watched == fullWindow_ && event->type() == QEvent::KeyPress && started_)
        if (handleKey(static_cast<QKeyEvent*>(event)->key())) return true;
    // Closing the full-screen window, as a window manager may offer, is leaving full screen.
    if (watched == fullWindow_ && event->type() == QEvent::Close) {
        event->ignore();
        toggleFullScreen();
        return true;
    }
    return QDialog::eventFilter(watched, event);
}

void VideoPlayerDialog::refresh() {
    if (started_) return;
    const AttachmentFiles::Status st = AttachmentFiles::instance().statusFor(video_, dm_);
    if (st.state == AttachmentFiles::State::Ready) {
        start();
        return;
    }
    if (st.state == AttachmentFiles::State::Failed) {
        fail(tr("label.fileUnavailable"));
        return;
    }
    if (!poster_.id.isEmpty()) {
        const QSize box = QSize(std::max(1, poster_.width), std::max(1, poster_.height)).scaled(QSize(480, 270), Qt::KeepAspectRatio);
        const auto frame = AttachmentImages::instance().frameFor(poster_, box, dm_);
        if (frame.state == AttachmentImages::State::Ready) waitPicture_->setPixmap(frame.pixmap);
    }
    const int permille = st.total > 0 ? int(1000 * st.received / st.total) : 0;
    waitBar_->setValue(permille);
    waitText_->setText(tr("label.fileDownloading").arg(permille / 10));
}

void VideoPlayerDialog::start() {
    reader_ = AttachmentFiles::instance().openReader(video_, dm_, this);
    if (!reader_) {
        fail(tr("label.videoCannotPlay"));
        return;
    }
    // Played only if its own first bytes say it is a video container; a
    // playlist or anything else the backend would follow is refused here.
    namespace Sniff = synapsys::utils::VideoSniff;
    const Sniff::Container container = Sniff::container(reader_->read(Sniff::kHeadBytes));
    if (container == Sniff::Container::Unknown || !reader_->seek(0)) {
        reader_->deleteLater();
        reader_ = nullptr;
        fail(tr("label.videoNotAVideo"));
        return;
    }
    started_ = true;
    pages_->setCurrentWidget(screen_);
    for (QWidget* w : std::initializer_list<QWidget*>{ play_, position_, volume_ }) w->setEnabled(true);
    // The hint names the container just checked, never what the sender called it.
    player_->setSourceDevice(reader_, QUrl(Sniff::formatHint(container)));
    player_->play();
}

void VideoPlayerDialog::fail(const QString& why) {
    player_->stop();
    pages_->setCurrentIndex(0);
    waitBar_->hide();
    waitText_->setText(why);
    for (QWidget* w : std::initializer_list<QWidget*>{ play_, position_, volume_ }) w->setEnabled(false);
}

void VideoPlayerDialog::updateTime() {
    time_->setText(QStringLiteral("%1 / %2").arg(FileGlyph::durationText(player_->position()),
                                                FileGlyph::durationText(player_->duration())));
}

void VideoPlayerDialog::keyPressEvent(QKeyEvent* event) {
    if (started_ && handleKey(event->key())) return;
    QDialog::keyPressEvent(event);
}
