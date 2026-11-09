#include "VideoPlayer.h"

#include "src/ui/components/elements/Attachments/FileGlyph.h"
#include "src/ui/components/elements/Attachments/SaveAttachment.h"
#include "src/utils/AttachmentFiles.h"
#include "src/utils/AttachmentImages.h"
#include "src/utils/MediaFocus.h"
#include "src/utils/VideoSniff.h"

#include <QAudioOutput>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMediaPlayer>

#include "src/utils/MediaFocus.h"
#include <QPointer>
#include <QProgressBar>
#include <QResizeEvent>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QStackedWidget>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>
#include <QVideoWidget>

#include <algorithm>
#include <climits>

using synapsys::utils::AttachmentFiles;
using synapsys::utils::AttachmentImages;

namespace {
    constexpr qint64 kSeekStepMs = 5000;

    /** @brief Its words are the player window's, where they were first written. */
    QString text(const char* key) { return QCoreApplication::translate("VideoPlayerDialog", key); }

    /** @brief Every player there is, so the end of a login can stop them. */
    QList<QPointer<VideoPlayer>>& allPlayers() {
        static QList<QPointer<VideoPlayer>> players;
        return players;
    }
}

VideoPlayer::VideoPlayer(const synapsys::utils::MessageMarkup::FileAttachment& video,
                         const synapsys::utils::MessageMarkup::Attachment& poster, bool dm, QWidget* parent)
    : QWidget(parent), video_(video), poster_(poster), dm_(dm)
{
    setObjectName(QStringLiteral("videoPlayerWidget"));
    setFocusPolicy(Qt::StrongFocus);
    allPlayers().append(this);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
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
    // The video's own size is no hint: put back from its window, a large one would push the side columns away.
    screen_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    pages_->addWidget(screen_);
    v->addWidget(pages_, 1);

    auto* controls = new QHBoxLayout;
    controls_ = controls;
    controls->setSpacing(8);

    play_ = new QPushButton(this);
    play_->setIcon(style()->standardIcon(QStyle::SP_MediaPlay));
    play_->setToolTip(text("tooltip.playPause"));
    play_->setProperty("class", "secondary");

    position_ = new QSlider(Qt::Horizontal, this);
    time_ = new QLabel(this);
    time_->setMinimumWidth(time_->fontMetrics().horizontalAdvance(QStringLiteral("00:00:00 / 00:00:00")));

    volume_ = new QSlider(Qt::Horizontal, this);
    volume_->setRange(0, 100);
    volume_->setFixedWidth(90);
    volume_->setToolTip(text("tooltip.volume"));

    save_ = new QPushButton(text("button.saveAs"), this);
    save_->setProperty("class", "secondary");
    fullScreen_ = new QPushButton(text("button.fullScreen"), this);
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
        if (s == QMediaPlayer::PlayingState) synapsys::utils::MediaFocus::instance().claim(this);
    });
    connect(player_, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus s) {
        if (s == QMediaPlayer::EndOfMedia) emit ended();
    });

    // One thing plays at a time: another starting pauses this.
    connect(&synapsys::utils::MediaFocus::instance(), &synapsys::utils::MediaFocus::claimed, this, [this](QObject* who) {
        if (who != this) pause();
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
        if (error != QMediaPlayer::NoError) fail(text("label.videoCannotPlay"));
    });

    connect(save_, &QPushButton::clicked, this, [this] { SaveAttachment::ask(this, video_, dm_); });

    fullScreen_->setToolTip(text("tooltip.fullScreen"));
    connect(fullScreen_, &QPushButton::clicked, this, &VideoPlayer::toggleFullScreen);
    screen_->installEventFilter(this);

    connect(&AttachmentFiles::instance(), &AttachmentFiles::changed, this, [this](const QString& id) {
        if (id == video_.id) refresh();
    });
    connect(&AttachmentImages::instance(), &AttachmentImages::changed, this, [this](const QString& id) {
        if (id == poster_.id && !started_) refresh();
    });

    AttachmentFiles::instance().fetch(video_, dm_);
    refresh();
}

VideoPlayer::~VideoPlayer() {
    allPlayers().removeAll(this);

    // The player reads from the reader on its own thread; it stops first.
    player_->stop();
    player_->setSourceDevice(nullptr);

    // The picture's window has no parent to take it along.
    delete fullWindow_;
}

void VideoPlayer::stopAll() {
    const QList<QPointer<VideoPlayer>> players = allPlayers();
    for (const QPointer<VideoPlayer>& p : players) {
        if (!p) continue;

        // Now, not when a deferred delete comes round: the reader's file goes next.
        p->player_->stop();
        p->player_->setSourceDevice(nullptr);
        p->started_ = false;
        if (p->fullWindow_) p->fullWindow_->hide();
    }
}

QSize VideoPlayer::naturalSize() const {
    const QSize natural(video_.width, video_.height);
    return natural.isEmpty() ? QSize(960, 540) : natural;
}

void VideoPlayer::pause() {
    if (player_->playbackState() == QMediaPlayer::PlayingState) player_->pause();
}

void VideoPlayer::setCompact(bool compact) {
    compact_ = compact;

    // Narrow: icons with their words as tips, inside the card's edge, and Save is the card's own.
    auto* column = static_cast<QVBoxLayout*>(layout());
    column->setSpacing(compact ? 6 : 8);
    controls_->setContentsMargins(compact ? 6 : 0, 0, compact ? 6 : 0, compact ? 6 : 0);
    controls_->setSpacing(compact ? 4 : 8);
    fullScreen_->setText(compact ? QString() : text("button.fullScreen"));
    fullScreen_->setIcon(compact ? QIcon(QStringLiteral(":/icons/assets/icons/media/fullscreen.svg")) : QIcon());

    for (QPushButton* b : { play_, fullScreen_ }) {
        b->setObjectName(compact ? QStringLiteral("videoControl") : QString());
        if (compact) {
            b->setFixedSize(28, 28);
        } else {
            b->setMinimumSize(0, 0);
            b->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        }
        b->style()->unpolish(b);
        b->style()->polish(b);
    }

    save_->setVisible(!compact);
    time_->setMinimumWidth(compact ? 0 : time_->fontMetrics().horizontalAdvance(QStringLiteral("00:00:00 / 00:00:00")));
    volume_->setFixedWidth(compact ? 60 : 90);
    fitControls();
}

void VideoPlayer::addControl(QWidget* control) {
    control->setParent(this);
    if (compact_) control->setFixedSize(28, 28);
    controls_->addWidget(control);
}

void VideoPlayer::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (event->size().width() != event->oldSize().width()) fitControls();
}

void VideoPlayer::fitControls() {
    // The position always; the time and the volume where there is room for them.
    const int across = width();
    time_->setVisible(!compact_ || across >= 300);
    volume_->setVisible(!compact_ || across >= 360);
}

void VideoPlayer::toggleFullScreen() {
    if (!started_) return;

    if (!fullWindow_) {
        fullWindow_ = new QWidget(nullptr, Qt::Window);
        fullWindow_->setAttribute(Qt::WA_DeleteOnClose, false);
        fullWindow_->setWindowTitle(video_.name.isEmpty() ? text("label.videoTitle") : video_.name);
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

    // Back here, and the window it filled the screen in goes.
    QWidget* window = fullWindow_;
    fullWindow_ = nullptr;

    window->removeEventFilter(this);
    pages_->addWidget(screen_);
    pages_->setCurrentWidget(screen_);

    window->hide();
    window->deleteLater();
    activateWindow();
    setFocus();
}

bool VideoPlayer::handleKey(int key) {
    if (!started_) return false;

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

void VideoPlayer::keyPressEvent(QKeyEvent* event) {
    if (handleKey(event->key())) return;
    QWidget::keyPressEvent(event);
}

bool VideoPlayer::eventFilter(QObject* watched, QEvent* event) {
    if (watched == screen_ && event->type() == QEvent::MouseButtonDblClick) {
        toggleFullScreen();
        return true;
    }

    if (watched == fullWindow_ && event->type() == QEvent::KeyPress)
        if (handleKey(static_cast<QKeyEvent*>(event)->key())) return true;

    // Closing the full-screen window, as a window manager may offer, is leaving full screen.
    if (watched == fullWindow_ && event->type() == QEvent::Close) {
        event->ignore();
        toggleFullScreen();
        return true;
    }

    return QWidget::eventFilter(watched, event);
}

void VideoPlayer::refresh() {
    if (started_) return;

    const AttachmentFiles::Status st = AttachmentFiles::instance().statusFor(video_, dm_);
    if (st.state == AttachmentFiles::State::Ready) {
        start();
        return;
    }

    if (st.state == AttachmentFiles::State::Failed) {
        fail(text("label.fileUnavailable"));
        return;
    }

    if (!poster_.id.isEmpty()) {
        const QSize box = QSize(std::max(1, poster_.width), std::max(1, poster_.height)).scaled(QSize(480, 270), Qt::KeepAspectRatio);
        const auto frame = AttachmentImages::instance().frameFor(poster_, box, dm_);
        if (frame.state == AttachmentImages::State::Ready) waitPicture_->setPixmap(frame.pixmap);
    }

    const int permille = st.total > 0 ? int(1000 * st.received / st.total) : 0;
    waitBar_->setValue(permille);
    waitText_->setText(text("label.fileDownloading").arg(permille / 10));
}

void VideoPlayer::start() {
    reader_ = AttachmentFiles::instance().openReader(video_, dm_, this);
    if (!reader_) {
        fail(text("label.videoCannotPlay"));
        return;
    }

    // Played only if its own first bytes say it is a video container; a
    // playlist or anything else the backend would follow is refused here.
    namespace Sniff = synapsys::utils::VideoSniff;
    const Sniff::Container container = Sniff::container(reader_->read(Sniff::kHeadBytes));
    if (container == Sniff::Container::Unknown || !reader_->seek(0)) {
        reader_->deleteLater();
        reader_ = nullptr;
        fail(text("label.videoNotAVideo"));
        return;
    }

    started_ = true;
    pages_->setCurrentWidget(screen_);
    for (QWidget* w : std::initializer_list<QWidget*>{ play_, position_, volume_ }) w->setEnabled(true);

    // The hint names the container just checked, never what the sender called it.
    player_->setSourceDevice(reader_, QUrl(Sniff::formatHint(container)));
    player_->play();
}

void VideoPlayer::fail(const QString& why) {
    player_->stop();
    pages_->setCurrentIndex(0);
    waitBar_->hide();
    waitText_->setText(why);
    for (QWidget* w : std::initializer_list<QWidget*>{ play_, position_, volume_ }) w->setEnabled(false);
}

void VideoPlayer::updateTime() {
    time_->setText(QStringLiteral("%1 / %2").arg(FileGlyph::durationText(player_->position()),
                                                FileGlyph::durationText(player_->duration())));
}
