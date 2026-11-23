#include "WatchView.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/Attachments/FileGlyph.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"
#include "src/store/AttachmentFiles.h"
#include "src/media/MediaFocus.h"
#include "src/media/VideoSniff.h"

#include <QAudioOutput>
#include <QCoreApplication>
#include <QDateTime>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QIODevice>
#include <QLabel>
#include <QMediaPlayer>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QStackedWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QVideoWidget>

#include <algorithm>
#include <climits>
#include <cstdlib>

using synapsys::utils::AttachmentFiles;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("WatchView", key); }

    qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

    /** @brief How often it looks whether it is still where it should be. */
    constexpr int kFollowMs = 500;
}

WatchView::WatchView(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("watchView"));

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(10);

    // What is watched, from where and by whom, and the host's buttons.
    auto* head = new QHBoxLayout;
    head->setSpacing(10);
    auto* words = new QVBoxLayout;
    words->setSpacing(0);
    auto* heading = new QLabel(text("label.watchTogether"), this);
    heading->setObjectName(QStringLiteral("watchHeading"));
    title_ = new ElidedLabel(this);
    title_->setObjectName(QStringLiteral("watchTitle"));
    line_ = new ElidedLabel(this);
    line_->setObjectName(QStringLiteral("watchLine"));
    for (QLabel* l : { heading, static_cast<QLabel*>(title_), static_cast<QLabel*>(line_) }) {
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        words->addWidget(l);
    }
    pick_ = new QPushButton(text("button.watchPickAnother"), this);
    pick_->setProperty("class", "secondary");
    stop_ = new QPushButton(text("button.watchStop"), this);
    stop_->setProperty("class", "destructive");
    for (QPushButton* b : { pick_, stop_ }) b->setCursor(Qt::PointingHandCursor);
    head->addLayout(words, 1);
    head->addWidget(pick_);
    head->addWidget(stop_);
    column->addLayout(head);

    // The picture, or why there is none yet.
    screen_ = new QStackedWidget(this);
    screen_->setObjectName(QStringLiteral("watchScreen"));
    video_ = new QVideoWidget(screen_);
    video_->setAspectRatioMode(Qt::KeepAspectRatio);
    // The video's own size is no hint: put back from its window, a large one would push the side columns away.
    video_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    screen_->addWidget(video_);
    auto* waiting = new QWidget(screen_);
    waiting->setObjectName(QStringLiteral("watchWaiting"));
    auto* waitColumn = new QVBoxLayout(waiting);
    waitColumn->addStretch(1);
    message_ = new QLabel(waiting);
    message_->setObjectName(QStringLiteral("watchMessage"));
    message_->setTextFormat(Qt::PlainText);
    message_->setAlignment(Qt::AlignCenter);
    message_->setWordWrap(true);
    progress_ = new QProgressBar(waiting);
    progress_->setRange(0, 100);
    progress_->setTextVisible(false);
    progress_->setFixedWidth(220);
    waitColumn->addWidget(message_);
    waitColumn->addWidget(progress_, 0, Qt::AlignHCenter);
    waitColumn->addStretch(1);
    screen_->addWidget(waiting);

    // While the picture is in a window of its own: that it is, and the way back.
    away_ = new QWidget(screen_);
    away_->setObjectName(QStringLiteral("watchWaiting"));
    auto* awayColumn = new QVBoxLayout(away_);
    awayColumn->addStretch(1);
    auto* awayWords = new QLabel(text("label.watchInWindow"), away_);
    awayWords->setObjectName(QStringLiteral("watchMessage"));
    awayWords->setAlignment(Qt::AlignCenter);
    auto* back = new QPushButton(text("button.watchBringBack"), away_);
    back->setProperty("class", "secondary");
    back->setCursor(Qt::PointingHandCursor);
    awayColumn->addWidget(awayWords);
    awayColumn->addWidget(back, 0, Qt::AlignHCenter);
    awayColumn->addStretch(1);
    screen_->addWidget(away_);
    connect(back, &QPushButton::clicked, this, &WatchView::bringBack);

    // A video someone else started: nothing is fetched, decoded or played until it is asked for, as with every other video.
    ask_ = new QWidget(screen_);
    ask_->setObjectName(QStringLiteral("watchWaiting"));
    auto* askColumn = new QVBoxLayout(ask_);
    askColumn->addStretch(1);
    auto* askWords = new QLabel(text("label.watchAsk"), ask_);
    askWords->setObjectName(QStringLiteral("watchMessage"));
    askWords->setTextFormat(Qt::PlainText);
    askWords->setAlignment(Qt::AlignCenter);
    askWords->setWordWrap(true);
    auto* watch = new QPushButton(text("button.watchStart"), ask_);
    watch->setCursor(Qt::PointingHandCursor);
    askColumn->addWidget(askWords);
    askColumn->addWidget(watch, 0, Qt::AlignHCenter);
    askColumn->addStretch(1);
    screen_->addWidget(ask_);
    connect(watch, &QPushButton::clicked, this, [this] {
        if (started_ || !session_.mayView || session_.itemId.isEmpty()) return;

        accepted_ = session_.itemId;
        showMessage(QCoreApplication::translate("VideoPlayerDialog", "label.fileDownloading").arg(0), true);
        AttachmentFiles::instance().fetch(session_.video, false);
        refreshFile();
    });
    column->addWidget(screen_, 1);
    video_->installEventFilter(this);

    // Play or pause for everyone, where it is, the volume here, and the host's switch.
    auto* controls = new QHBoxLayout;
    controls->setSpacing(12);
    play_ = new QPushButton(this);
    play_->setObjectName(QStringLiteral("mediaDockPlay"));
    play_->setCursor(Qt::PointingHandCursor);
    play_->setFixedSize(36, 36);
    play_->setIconSize(QSize(16, 16));
    at_ = new QLabel(this);
    length_ = new QLabel(this);
    for (QLabel* l : { at_, length_ }) {
        l->setObjectName(QStringLiteral("watchLine"));
        l->setTextFormat(Qt::PlainText);
    }
    position_ = new QSlider(Qt::Horizontal, this);
    position_->setToolTip(text("tooltip.watchPosition"));
    volume_ = new QSlider(Qt::Horizontal, this);
    volume_->setRange(0, 100);
    volume_->setFixedWidth(80);
    volume_->setToolTip(QCoreApplication::translate("VideoPlayerDialog", "tooltip.volume"));
    everyoneLabel_ = new QLabel(text("label.watchEveryonePause"), this);
    everyoneLabel_->setObjectName(QStringLiteral("watchLine"));
    everyone_ = new ToggleSwitch(this);
    everyone_->setToolTip(text("label.watchEveryonePause"));
    controls->addWidget(play_);
    controls->addWidget(at_);
    controls->addWidget(position_, 1);
    controls->addWidget(length_);
    controls->addWidget(volume_);
    controls->addWidget(everyoneLabel_);
    controls->addWidget(everyone_);
    column->addLayout(controls);

    player_ = new QMediaPlayer(this);
    audio_ = new QAudioOutput(this);
    player_->setAudioOutput(audio_);
    player_->setVideoOutput(video_);
    volume_->setValue(std::clamp(QSettings().value(QStringLiteral("player/volume"), 80).toInt(), 0, 100));
    audio_->setVolume(volume_->value() / 100.0f);

    follower_ = new QTimer(this);
    follower_->setInterval(kFollowMs);
    connect(follower_, &QTimer::timeout, this, &WatchView::follow);

    connect(volume_, &QSlider::valueChanged, this, [this](int v) {
        audio_->setVolume(v / 100.0f);
        QSettings().setValue(QStringLiteral("player/volume"), v);
    });
    connect(play_, &QPushButton::clicked, this, [this] { emit playRequested(!session_.playing); });
    connect(position_, &QSlider::sliderReleased, this, [this] { emit seekRequested(position_->value()); });
    connect(everyone_, &QAbstractButton::toggled, this, &WatchView::everyonePauseToggled);
    connect(pick_, &QPushButton::clicked, this, &WatchView::pickRequested);
    connect(stop_, &QPushButton::clicked, this, &WatchView::stopRequested);

    connect(player_, &QMediaPlayer::positionChanged, this, [this](qint64 p) {
        if (!position_->isSliderDown()) position_->setValue(int(std::min<qint64>(p, INT_MAX)));
        showTime();
    });
    connect(player_, &QMediaPlayer::playbackStateChanged, this, [this](QMediaPlayer::PlaybackState s) {
        // The session's sound and picture, not another's: whatever else plays pauses.
        if (s == QMediaPlayer::PlayingState) synapsys::utils::MediaFocus::instance().claim(this);
    });
    connect(player_, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus s) {
        if (s == QMediaPlayer::EndOfMedia) emit ended();
    });
    connect(player_, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error e, const QString&) {
        if (e == QMediaPlayer::NoError) return;
        release();
        showMessage(QCoreApplication::translate("VideoPlayerDialog", "label.videoCannotPlay"), false);
        report(QStringLiteral("failed"), 0);
    });
    connect(&AttachmentFiles::instance(), &AttachmentFiles::changed, this, [this](const QString& id) {
        if (!started_ && session_.mayView && id == session_.video.id && wanted()) refreshFile();
    });
}

WatchView::~WatchView() {
    release();
    // The window has no parent to take it along.
    delete window_;
}

void WatchView::openWindow(bool fullScreen) {
    if (!started_) return;

    // Already out: only full screen or not changes.
    if (!window_) {
        window_ = new QWidget(nullptr, Qt::Window);
        window_->setAttribute(Qt::WA_DeleteOnClose, false);
        window_->setStyleSheet(QStringLiteral("background: black;"));
        auto* l = new QVBoxLayout(window_);
        l->setContentsMargins(0, 0, 0, 0);
        screen_->removeWidget(video_);
        l->addWidget(video_);
        video_->show();
        window_->installEventFilter(this);
        screen_->setCurrentWidget(away_);
    }
    window_->setWindowTitle(session_.title);
    if (fullScreen) {
        window_->showFullScreen();
    } else {
        window_->showNormal();
        window_->resize(960, 540);
    }
    window_->activateWindow();
}

void WatchView::bringBack() {
    if (!window_) return;

    // Back here, and the window it was in goes.
    QWidget* window = window_;
    window_ = nullptr;
    window->removeEventFilter(this);
    screen_->insertWidget(0, video_);
    screen_->setCurrentWidget(started_ ? static_cast<QWidget*>(video_) : static_cast<QWidget*>(screen_->widget(1)));
    window->hide();
    window->deleteLater();
}

bool WatchView::eventFilter(QObject* watched, QEvent* event) {
    if (watched == video_ && event->type() == QEvent::MouseButtonDblClick) {
        // Double click: full screen, or back from it.
        if (window_ && window_->isFullScreen()) bringBack();
        else openWindow(true);
        return true;
    }
    if (watched == window_ && event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        bringBack();
        return true;
    }
    // Closing it, as a window manager may offer, is bringing it back.
    if (watched == window_ && event->type() == QEvent::Close) {
        event->ignore();
        bringBack();
        return true;
    }
    return QFrame::eventFilter(watched, event);
}

void WatchView::setSession(const Session& session) {
    const bool another = session.itemId != session_.itemId;
    session_ = session;

    title_->setFullText(session.title);
    title_->setToolTip(synapsys::ui::plainToolTip(session.title));
    line_->setFullText(session.line);
    pick_->setVisible(session.host);
    stop_->setVisible(session.mayStop);
    play_->setEnabled(session.mayPause && started_);
    position_->setEnabled(session.host && started_);
    everyoneLabel_->setVisible(session.host);
    everyone_->setVisible(session.host);
    {
        const QSignalBlocker quiet(everyone_);
        everyone_->setChecked(session.everyonePause);
    }
    const QColor ink = synapsys::theme::ThemeColors::instance().color(QStringLiteral("bg-base"));
    play_->setIcon(QIcon(UiMessageDelegate::tintedIcon(session.playing ? QStringLiteral(":/icons/assets/icons/pause.svg")
                                                                       : QStringLiteral(":/icons/assets/icons/media/play.svg"),
                                                       16, ink.isValid() ? ink : QColor(Qt::black))));
    play_->setToolTip(session.playing ? text("tooltip.watchPauseAll") : text("tooltip.watchPlayAll"));
    if (session.durationMs > 0) position_->setRange(0, int(std::min<qint64>(session.durationMs, INT_MAX)));

    // Another video: let go of the last, fetch this one. The same one: follow where it is now.
    if (another) {
        bringBack();
        release();
        lastLoad_.clear();
        lastPercent_ = -1;
        if (!session.mayView) {
            showMessage(text("label.watchCannotView"), false);
            report(QStringLiteral("failed"), 0);
            return;
        }

        // The host's own copy starts at once; the others' when they press Watch.
        accepted_ = session.host ? session.itemId : QString();
        if (!wanted()) {
            bringBack();
            screen_->setCurrentWidget(ask_);
            return;
        }
        AttachmentFiles::instance().fetch(session.video, false);
        refreshFile();
        return;
    }

    // Became the host of the one shown (it was handed over): its copy is wanted from now.
    if (session.host) accepted_ = session.itemId;
    follow();
}

bool WatchView::wanted() const {
    return !session_.itemId.isEmpty() && (session_.host || accepted_ == session_.itemId);
}

void WatchView::clear() {
    bringBack();
    release();
    session_ = Session{};
    accepted_.clear();
    lastLoad_.clear();
    lastPercent_ = -1;
}

void WatchView::refreshFile() {
    if (started_) return;

    const AttachmentFiles::Status st = AttachmentFiles::instance().statusFor(session_.video, false);
    if (st.state == AttachmentFiles::State::Ready) {
        start();
        return;
    }
    if (st.state == AttachmentFiles::State::Failed) {
        showMessage(QCoreApplication::translate("VideoPlayerDialog", "label.fileUnavailable"), false);
        report(QStringLiteral("failed"), 0);
        return;
    }

    const int percent = st.total > 0 ? int(100 * st.received / st.total) : 0;
    progress_->setValue(percent);
    showMessage(QCoreApplication::translate("VideoPlayerDialog", "label.fileDownloading").arg(percent), true);
    report(QStringLiteral("loading"), percent);
}

void WatchView::start() {
    reader_ = AttachmentFiles::instance().openReader(session_.video, false, this);
    if (!reader_) {
        showMessage(QCoreApplication::translate("VideoPlayerDialog", "label.videoCannotPlay"), false);
        report(QStringLiteral("failed"), 0);
        return;
    }

    // Played only if its own first bytes say it is a video container; the backend is told the name of that, never the sender's.
    namespace Sniff = synapsys::utils::VideoSniff;
    const Sniff::Container container = Sniff::container(reader_->read(Sniff::kHeadBytes));
    if (container == Sniff::Container::Unknown || !reader_->seek(0)) {
        release();
        showMessage(QCoreApplication::translate("VideoPlayerDialog", "label.videoNotAVideo"), false);
        report(QStringLiteral("failed"), 0);
        return;
    }

    started_ = true;
    if (!window_) screen_->setCurrentWidget(video_);
    player_->setSourceDevice(reader_, QUrl(Sniff::formatHint(container)));
    player_->setPosition(expected());
    if (session_.playing) player_->play();
    else player_->pause();
    play_->setEnabled(session_.mayPause);
    position_->setEnabled(session_.host);
    follower_->start();
    report(QStringLiteral("ready"), 100);
}

void WatchView::release() {
    follower_->stop();
    // The player reads on its own thread; it lets go before the file does.
    player_->stop();
    player_->setSourceDevice(nullptr);
    delete reader_;
    reader_ = nullptr;
    started_ = false;
}

qint64 WatchView::expected() const {
    qint64 at = session_.positionMs + (session_.playing ? std::max<qint64>(0, nowMs() - session_.atLocalMs) : 0);
    if (session_.durationMs > 0) at = std::min(at, session_.durationMs);
    return std::max<qint64>(0, at);
}

void WatchView::follow() {
    if (!started_) return;

    // At its end, ahead of the host's copy and its stop: not started again from the top, as play() would.
    if (player_->mediaStatus() == QMediaPlayer::EndOfMedia) return;

    // Playing or paused as the session is, and where it should be, give or take kDrift.
    if (session_.playing && player_->playbackState() != QMediaPlayer::PlayingState) player_->play();
    if (!session_.playing && player_->playbackState() == QMediaPlayer::PlayingState) player_->pause();
    const qint64 want = expected();
    if (std::abs(player_->position() - want) > kDrift && (player_->duration() <= 0 || want < player_->duration())) player_->setPosition(want);
}

void WatchView::showTime() {
    at_->setText(FileGlyph::durationText(player_->position()));
    length_->setText(FileGlyph::durationText(player_->duration() > 0 ? player_->duration() : session_.durationMs));
}

void WatchView::showMessage(const QString& words, bool progress) {
    // Words are said here, on the panel: a picture out in its window comes back first.
    bringBack();
    message_->setText(words);
    progress_->setVisible(progress);
    screen_->setCurrentIndex(1);
}

void WatchView::report(const QString& load, int percent) {
    // Said again only when it is news: a new state, or ten percent more.
    if (load == lastLoad_ && (load != QLatin1String("loading") || std::abs(percent - lastPercent_) < 10)) return;
    lastLoad_ = load;
    lastPercent_ = percent;
    emit loadChanged(load, percent);
}
