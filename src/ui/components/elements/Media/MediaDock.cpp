#include "MediaDock.h"
#include "CoverArt.h"

#include "src/media/SoundQueue.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/Attachments/FileGlyph.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/store/AttachmentImages.h"

#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <climits>
#include <functional>

using synapsys::utils::AttachmentImages;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("MediaDock", key); }

    constexpr int kCover = 40;
    constexpr int kSideCover = 32;

    /** @brief The sidebar's bar: its two lines, the buttons at their full size. */
    constexpr int kSideHeight = 92;

    /** @brief The least it asks for: cover, words, play, position, queue and stop at their least. */
    constexpr int kLeastWidth = 380;

    QColor themed(const char* role) {
        const QColor c = synapsys::theme::ThemeColors::instance().color(QLatin1String(role));
        return c.isValid() ? c : QColor(Qt::gray);
    }

    QPushButton* iconButton(const char* icon, const QString& tip, int size, QWidget* parent) {
        auto* b = new QPushButton(parent);
        b->setObjectName(QStringLiteral("videoControl"));
        b->setCursor(Qt::PointingHandCursor);
        b->setToolTip(tip);
        b->setFixedSize(size, size);
        b->setIcon(QIcon(UiMessageDelegate::tintedIcon(QLatin1String(icon), 16, themed("text-primary"))));
        b->setIconSize(QSize(16, 16));
        return b;
    }
}

MediaDock::MediaDock(SoundQueue* queue, Spot place, QWidget* parent) : QFrame(parent), queue_(queue), place_(place) {
    Q_ASSERT(queue_);
    setObjectName(QStringLiteral("mediaDock"));
    setProperty("inCard", place == Spot::Card);
    setProperty("inSidebar", place == Spot::Side);
    setFixedHeight(place == Spot::Side ? kSideHeight : 64);

    cover_ = new QLabel(this);
    cover_->setObjectName(QStringLiteral("mediaDockCover"));
    const int cover = place == Spot::Side ? kSideCover : kCover;
    cover_->setFixedSize(cover, cover);
    cover_->setAlignment(Qt::AlignCenter);
    cover_->setVisible(place != Spot::Card);

    auto* words = new QVBoxLayout;
    words->setSpacing(0);
    title_ = new ElidedLabel(this);
    title_->setObjectName(QStringLiteral("mediaDockTitle"));
    by_ = new ElidedLabel(this);
    by_->setObjectName(QStringLiteral("mediaMeta"));
    for (QLabel* l : { static_cast<QLabel*>(title_), static_cast<QLabel*>(by_) }) l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    words->addStretch(1);
    words->addWidget(title_);
    words->addWidget(by_);
    words->addStretch(1);
    words_ = new QWidget(this);
    words_->setObjectName(QStringLiteral("mediaPage"));
    words_->setLayout(words);
    words->setContentsMargins(0, 0, 0, 0);

    previous_ = iconButton(":/icons/assets/icons/media/previous.svg", text("tooltip.dockPrevious"), 30, this);
    play_ = new QPushButton(this);
    play_->setObjectName(QStringLiteral("mediaDockPlay"));
    play_->setCursor(Qt::PointingHandCursor);
    const int disc = place == Spot::Side ? 30 : 36;
    play_->setFixedSize(disc, disc);
    play_->setIconSize(QSize(16, 16));
    next_ = iconButton(":/icons/assets/icons/media/next.svg", text("tooltip.dockNext"), 30, this);

    at_ = new QLabel(this);
    length_ = new QLabel(this);
    for (QLabel* l : { at_, length_ }) {
        l->setObjectName(QStringLiteral("mediaMeta"));
        l->setTextFormat(Qt::PlainText);
    }
    position_ = new QSlider(Qt::Horizontal, this);
    position_->setToolTip(text("tooltip.dockPosition"));
    position_->setMinimumWidth(60);

    volumeIcon_ = new QLabel(this);
    volumeIcon_->setPixmap(UiMessageDelegate::tintedIcon(QStringLiteral(":/icons/assets/icons/sound.svg"), 16, themed("text-muted")));
    volume_ = new QSlider(Qt::Horizontal, this);
    volume_->setRange(0, 100);
    volume_->setFixedWidth(70);
    volume_->setToolTip(QCoreApplication::translate("VideoPlayerDialog", "tooltip.volume"));
    volume_->setValue(queue_->volume());

    shuffle_ = iconButton(":/icons/assets/icons/media/shuffle.svg", text("tooltip.dockShuffle"), 30, this);
    shuffle_->setCheckable(true);
    loop_ = iconButton(":/icons/assets/icons/media/loop.svg", text("tooltip.dockLoopAll"), 30, this);
    stop_ = iconButton(":/icons/assets/icons/close.svg", text("tooltip.dockStop"), 30, this);

    if (place == Spot::Side) {
        // Two lines: what plays, then its buttons.
        auto* column = new QVBoxLayout(this);
        column->setContentsMargins(10, 8, 10, 8);
        column->setSpacing(4);
        auto* top = new QHBoxLayout;
        top->setSpacing(10);
        top->addWidget(cover_);
        top->addWidget(words_, 1);
        auto* buttons = new QHBoxLayout;
        buttons->setSpacing(4);
        buttons->addWidget(previous_);
        buttons->addWidget(play_);
        buttons->addWidget(next_);
        buttons->addStretch(1);
        buttons->addWidget(shuffle_);
        buttons->addWidget(loop_);
        buttons->addWidget(stop_);
        column->addLayout(top);
        column->addLayout(buttons);
        words_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
        for (QWidget* w : std::initializer_list<QWidget*>{ at_, position_, length_, volumeIcon_, volume_ }) w->hide();

        // Its title takes one back to where it plays from.
        words_->installEventFilter(this);
        words_->setToolTip(text("tooltip.dockGoBack"));
    } else {
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(14, 0, 14, 0);
        row->setSpacing(14);
        words_->setFixedWidth(190);
        row->addWidget(cover_);
        row->addWidget(words_);
        row->addWidget(previous_);
        row->addWidget(play_);
        row->addWidget(next_);
        row->addWidget(at_);
        row->addWidget(position_, 3);
        row->addWidget(length_);
        row->addWidget(volumeIcon_);
        row->addWidget(volume_);
        row->addWidget(shuffle_);
        row->addWidget(loop_);
        row->addWidget(stop_);
    }

    connect(play_, &QPushButton::clicked, queue_, &SoundQueue::togglePause);
    connect(previous_, &QPushButton::clicked, queue_, &SoundQueue::previous);
    connect(next_, &QPushButton::clicked, queue_, &SoundQueue::next);
    connect(stop_, &QPushButton::clicked, queue_, &SoundQueue::stop);
    connect(shuffle_, &QPushButton::toggled, queue_, &SoundQueue::setShuffle);
    connect(position_, &QSlider::sliderMoved, queue_, [this](int ms) { queue_->seek(ms); });
    connect(volume_, &QSlider::valueChanged, queue_, &SoundQueue::setVolume);

    // No loop, then the whole queue, then this one alone.
    connect(loop_, &QPushButton::clicked, queue_, &SoundQueue::cycleLoop);

    connect(queue_, &SoundQueue::changed, this, &MediaDock::showCurrent);
    connect(queue_, &SoundQueue::durationChanged, this, [this](qint64 d) {
        position_->setRange(0, int(std::min<qint64>(d, INT_MAX)));
        showTime();
    });
    connect(queue_, &SoundQueue::positionChanged, this, [this](qint64 p) {
        if (!position_->isSliderDown()) position_->setValue(int(std::min<qint64>(p, INT_MAX)));
        showTime();
    });

    showCurrent();
}

bool MediaDock::eventFilter(QObject* watched, QEvent* event) {
    if (watched == words_ && event->type() == QEvent::MouseButtonRelease
        && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton && queue_->current()
        && !queue_->current()->channelId.isEmpty()) {
        emit sourceRequested(queue_->current()->channelId);
        return true;
    }
    return QFrame::eventFilter(watched, event);
}

void MediaDock::showCurrent() {
    const SoundQueue::Entry* entry = queue_->current();
    const SoundQueue::Entry none;
    const SoundQueue::Entry& e = entry ? *entry : none;

    // Its cover, or the glyph for what it is.
    QPixmap shown;
    const int cover = place_ == Spot::Side ? kSideCover : kCover;
    if (!e.picture.id.isEmpty()) {
        const auto frame = AttachmentImages::instance().frameFor(e.picture, QSize(cover, cover), e.dm);
        if (frame.state == AttachmentImages::State::Ready) shown = frame.pixmap;
    }
    // A sound without one: its gradient, as in its gallery; nothing playing, or a video without a poster: the glyph.
    if (shown.isNull() && !e.video && !e.file.id.isEmpty())
        shown = synapsys::ui::cover::pixmap(e.file.id, QSize(cover, cover), devicePixelRatioF());
    if (shown.isNull())
        shown = UiMessageDelegate::tintedIcon(e.video ? QStringLiteral(":/icons/assets/icons/media/play.svg")
                                                      : QStringLiteral(":/icons/assets/icons/media/wave.svg"),
                                              cover / 2, themed("accent"));
    cover_->setPixmap(shown);

    title_->setFullText(e.title);
    title_->setToolTip(synapsys::ui::plainToolTip(e.title));
    const QString line = !queue_->status().isEmpty() ? queue_->status()
                       : e.video && queue_->inVideoWindow() ? text("label.dockInWindow")
                       : !e.note.isEmpty() ? e.note : text("label.dockBy").arg(e.by);
    by_->setFullText(line);

    const bool playing = queue_->isPlaying() && !queue_->inVideoWindow();
    play_->setIcon(QIcon(UiMessageDelegate::tintedIcon(playing ? QStringLiteral(":/icons/assets/icons/pause.svg")
                                                               : QStringLiteral(":/icons/assets/icons/media/play.svg"),
                                                       16, themed("bg-base"))));
    play_->setToolTip(playing ? text("tooltip.dockPause") : text("tooltip.dockPlay"));
    previous_->setEnabled(entry);
    next_->setEnabled(entry && queue_->index() + 1 < queue_->queue().size());
    {
        const QSignalBlocker quiet(shuffle_);
        shuffle_->setChecked(queue_->shuffled());
    }
    shuffle_->setIcon(QIcon(UiMessageDelegate::tintedIcon(QStringLiteral(":/icons/assets/icons/media/shuffle.svg"), 16,
                                                          themed(queue_->shuffled() ? "accent" : "text-primary"))));
    shuffle_->setToolTip(queue_->shuffled() ? text("tooltip.dockShuffleOff") : text("tooltip.dockShuffle"));

    // The loop as it is now, and what a click makes it.
    const SoundQueue::Loop loop = queue_->loop();
    loop_->setIcon(QIcon(UiMessageDelegate::tintedIcon(loop == SoundQueue::Loop::One ? QStringLiteral(":/icons/assets/icons/media/loop-one.svg")
                                                                                     : QStringLiteral(":/icons/assets/icons/media/loop.svg"),
                                                       16, themed(loop == SoundQueue::Loop::Off ? "text-primary" : "accent"))));
    loop_->setToolTip(loop == SoundQueue::Loop::Off ? text("tooltip.dockLoopAll")
                      : loop == SoundQueue::Loop::All ? text("tooltip.dockLoopOne") : text("tooltip.dockLoopOff"));
    if (place_ == Spot::Side) words_->setCursor(entry && !e.channelId.isEmpty() ? Qt::PointingHandCursor : Qt::ArrowCursor);

    // A video's own window has its controls.
    const bool sound = entry && !e.video;
    for (QWidget* w : std::initializer_list<QWidget*>{ play_, position_, at_, length_ }) w->setEnabled(sound);
    {
        const QSignalBlocker quiet(volume_);
        volume_->setValue(queue_->volume());
    }
    fitWidth();
    showTime();
}

void MediaDock::showTime() {
    at_->setText(FileGlyph::durationText(queue_->position()));
    length_->setText(FileGlyph::durationText(queue_->duration()));
}

QSize MediaDock::minimumSizeHint() const {
    return place_ == Spot::Side ? QSize(0, kSideHeight) : QSize(kLeastWidth, 64);
}

QSize MediaDock::sizeHint() const {
    return minimumSizeHint();
}

void MediaDock::resizeEvent(QResizeEvent* event) {
    QFrame::resizeEvent(event);
    if (event->size().width() != event->oldSize().width()) fitWidth();
}

void MediaDock::fitWidth() {
    const bool many = queue_->queue().size() > 1;
    if (place_ == Spot::Side) {
        shuffle_->setVisible(many);
        loop_->setVisible(true);
        previous_->setVisible(many);
        next_->setVisible(many);
        return;
    }

    // What fits, measured: everything the row holds at once, with the gaps between, inside its margins. What is
    // least needed goes first: the volume, the times, the name's room, shuffle, then the loop, then previous and next.
    const int across = width();
    const int gap = 14;
    const int timeWidth = at_->fontMetrics().horizontalAdvance(QStringLiteral("00:00:00"));
    struct Part { QWidget* widget; int width; };
    const QVector<Part> fixedParts = {
        { cover_, place_ == Spot::Card ? 0 : kCover }, { play_, play_->width() }, { position_, position_->minimumWidth() },
        { stop_, stop_->width() },
    };
    int words = place_ == Spot::Card ? 140 : 190;
    bool volume = true, times = true, shuffle = many && place_ != Spot::Card, loop = true, steps = many;

    auto needed = [&] {
        int sum = 28 + words;
        int count = 1;
        for (const Part& p : fixedParts)
            if (p.width > 0) {
                sum += p.width;
                ++count;
            }
        const auto add = [&](bool on, int width, int parts) {
            if (!on) return;
            sum += width;
            count += parts;
        };
        add(volume, 16 + volume_->width(), 2);
        add(times, 2 * timeWidth, 2);
        add(shuffle, shuffle_->width(), 1);
        add(loop, loop_->width(), 1);
        add(steps, previous_->width() + next_->width(), 2);
        return sum + gap * (count - 1);
    };

    for (const auto& drop : std::initializer_list<std::function<void()>>{
             [&] { volume = false; }, [&] { times = false; }, [&] { words = std::min(words, 140); }, [&] { shuffle = false; },
             [&] { words = 80; }, [&] { loop = false; }, [&] { steps = false; } }) {
        if (needed() <= across) break;
        drop();
    }

    volumeIcon_->setVisible(volume);
    volume_->setVisible(volume);
    at_->setVisible(times);
    length_->setVisible(times);
    shuffle_->setVisible(shuffle);
    loop_->setVisible(loop);
    previous_->setVisible(steps);
    next_->setVisible(steps);
    words_->setFixedWidth(words);
}
