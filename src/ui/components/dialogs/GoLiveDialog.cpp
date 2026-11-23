#include "GoLiveDialog.h"
#include "src/ui/BoldSafe.h"
#include "src/theme/Typography.h"

#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/Icons.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"
#include "src/voice/capture/x11/X11Windows.h"
#include "src/voice/capture/x11/X11WindowGrabber.h"

#include <QButtonGroup>
#include <QCameraDevice>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMediaDevices>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QSettings>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindowCapture>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <functional>

using synapsys::theme::DisplayPrefs;
using synapsys::voice::VideoSource;

namespace {
    /** @brief The longest title, as the server takes it. */
    constexpr int kMaxTitle = 64;

    // Board VCGoLive: two cards a row, each its picture over its name and what it is.
    constexpr int kColumns = 2;
    constexpr int kGap = 10;
    constexpr int kPad = 8;
    constexpr int kPicture = 108;
    constexpr int kWords = 40;
    constexpr int kCardHeight = kPad + kPicture + 8 + kWords;

    /** @brief The most windows shown; their pictures are taken as the tab opens. */
    constexpr int kMaxWindowCards = 40;

    QColor token(const char* name) {
        return synapsys::theme::ThemeColors::instance().color(QString::fromLatin1(name));
    }

    QLabel* plain(const QString& words, const char* name, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QLatin1String(name));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }

    /** @return A section's label: small capitals, as the board has them. */
    QLabel* section(const QString& words, QWidget* parent) {
        QLabel* l = plain(words.toUpper(), "createChannelSection", parent);
        l->setWordWrap(false);
        QFont f = l->font();
        f.setLetterSpacing(QFont::PercentageSpacing, 104);
        l->setFont(f);
        return l;
    }
}

// --- The cards to pick from --------------------------------------------------------

class SourceGrid : public QWidget {
public:
    struct Card {
        QPixmap picture;    ///< Empty: the icon instead.
        QString icon;
        QString name;
        QString detail;
        VideoSource source;
        bool enabled = true;  ///< false: shown, dimmed, not pickable (a window on another workspace).
    };

    explicit SourceGrid(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("goLiveSources"));
        setFocusPolicy(Qt::StrongFocus);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    }

    void setCards(const QVector<Card>& cards) {
        cards_ = cards;
        current_ = -1;
        for (int i = 0; i < cards_.size() && current_ < 0; ++i)
            if (cards_[i].enabled) current_ = i;
        updateGeometry();
        update();
    }

    /** @brief Gives the card that @p matches its picture; the rest stay as they are. */
    void setPicture(const std::function<bool(const Card&)>& matches, const QPixmap& picture) {
        for (Card& c : cards_)
            if (matches(c)) c.picture = picture;
        update();
    }

    const Card* current() const { return current_ >= 0 && current_ < cards_.size() ? &cards_[current_] : nullptr; }

    /** @brief Where the picked card is, to scroll it into view; empty without one. */
    QRect currentPlace() const { return current_ >= 0 && current_ < cards_.size() ? place(current_) : QRect(); }

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int) const override {
        const int rows = (int(cards_.size()) + kColumns - 1) / kColumns;
        return std::max(1, rows) * (cardHeight() + kGap) - kGap;
    }
    QSize sizeHint() const override { return { 460, heightForWidth(460) }; }

    std::function<void()> changed;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        QFont name = font();
        name = synapsys::theme::textFont(synapsys::theme::Text::Body, name);
        name.setWeight(QFont::DemiBold);
        QFont detail = font();
        detail = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, detail);

        for (int i = 0; i < cards_.size(); ++i) {
            const Card& c = cards_[i];
            const QRectF box = QRectF(place(i)).adjusted(0.5, 0.5, -0.5, -0.5);
            const bool on = i == current_;
            p.setOpacity(c.enabled ? 1.0 : 0.45);

            // The card: the picked one in the accent, with its fill.
            p.setPen(on ? QPen(token("accent"), 2) : QPen(token("border"), 1));
            p.setBrush(on ? token("chip-danger-surface") : token("bg-elevated"));
            p.drawRoundedRect(on ? box.adjusted(0.5, 0.5, -0.5, -0.5) : box, 8, 8);

            // Its picture, whole, on the dark of a screen.
            const QRectF picture(box.left() + kPad, box.top() + kPad, box.width() - 2 * kPad, kPicture);
            QPainterPath clip;
            clip.addRoundedRect(picture, 5, 5);
            p.save();
            p.setClipPath(clip);
            p.fillRect(picture, token("bg-base"));
            if (!c.picture.isNull()) {
                const QSizeF size = QSizeF(c.picture.deviceIndependentSize()).scaled(picture.size(), Qt::KeepAspectRatio);
                p.drawPixmap(QRectF(picture.center().x() - size.width() / 2, picture.center().y() - size.height() / 2,
                                    size.width(), size.height()), c.picture, c.picture.rect());
            } else if (!c.icon.isEmpty()) {
                p.drawPixmap(QPointF(picture.center().x() - 16, picture.center().y() - 16),
                             synapsys::ui::iconPixmap(c.icon, 32, token("text-muted"), devicePixelRatioF()));
            }
            p.restore();

            // Its name and what it is.
            const int textWidth = int(box.width()) - 2 * kPad;
            p.setFont(name);
            p.setPen(token("text-bright"));
            p.drawText(QRectF(box.left() + kPad, picture.bottom() + 8, textWidth, 18), Qt::AlignLeft | Qt::AlignVCenter,
                       QFontMetrics(name).elidedText(c.name, Qt::ElideRight, textWidth));
            p.setFont(detail);
            p.setPen(token("text-muted"));
            p.drawText(QRectF(box.left() + kPad, picture.bottom() + 26, textWidth, 16), Qt::AlignLeft | Qt::AlignVCenter,
                       QFontMetrics(detail).elidedText(c.detail, Qt::ElideRight, textWidth));
        }
        p.setOpacity(1.0);

        if (hasFocus() && current_ >= 0) {
            p.setPen(QPen(token("text-bright"), 1, Qt::DotLine));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(place(current_)).adjusted(3, 3, -3, -3), 6, 6);
        }
    }

    void mousePressEvent(QMouseEvent* e) override {
        for (int i = 0; i < cards_.size(); ++i)
            if (cards_[i].enabled && place(i).contains(e->position().toPoint())) pick(i);
    }

    void keyPressEvent(QKeyEvent* e) override {
        const int step = e->key() == Qt::Key_Left ? -1 : e->key() == Qt::Key_Right ? 1
                       : e->key() == Qt::Key_Up ? -kColumns : e->key() == Qt::Key_Down ? kColumns : 0;
        if (step == 0 || cards_.isEmpty()) {
            QWidget::keyPressEvent(e);
            return;
        }
        // The next card that can be picked that way, skipping the dimmed ones.
        for (int i = current_ + step; i >= 0 && i < cards_.size(); i += step) {
            if (!cards_[i].enabled) continue;
            pick(i);
            return;
        }
    }

private:
    int cardHeight() const { return kCardHeight; }

    QRect place(int i) const {
        const int w = (width() - (kColumns - 1) * kGap) / kColumns;
        return QRect((i % kColumns) * (w + kGap), (i / kColumns) * (cardHeight() + kGap), w, cardHeight());
    }

    void pick(int i) {
        current_ = i;
        update();
        if (changed) changed();
    }

    QVector<Card> cards_;
    int current_ = -1;
};

// --- The pop-up ---------------------------------------------------------------------

GoLiveDialog::GoLiveDialog(const QString& channelName, int videoCap, int liveNow, int maxStreams, Tab tab, bool switching,
                           int level, QWidget* parent)
    : QDialog(parent) {
    setObjectName(QStringLiteral("goLiveDialog"));
    if (tab == Tab::Camera) setWindowTitle(switching ? tr("dialog.goLiveCameraSwitch.title") : tr("dialog.goLiveCamera.title"));
    else setWindowTitle(switching ? tr("dialog.goLiveSwitch.title") : tr("dialog.goLive.title"));
    setMinimumWidth(520);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(6);

    // Heading: what this is, and where.
    heading_ = plain(windowTitle(), "createChannelTitle", this);
    root->addWidget(heading_);
    where_ = plain(tr("label.goLiveWhere").arg(channelName), "createChannelWhere", this);
    root->addWidget(where_);
    root->addSpacing(8);

    // Screens, windows, the camera.
    auto* tabRow = new QHBoxLayout;
    tabRow->setSpacing(2);
    tabs_ = new QButtonGroup(this);
    const QString tabNames[] = { tr("label.goLiveScreens"), tr("label.goLiveWindows"), tr("label.goLiveCamera") };
    for (int i = 0; i < 3; ++i) {
        auto* b = new synapsys::ui::BoldSafe<QPushButton>(tabNames[i], this);
        b->setCheckable(true);
        b->setProperty("class", "sidebarTab");
        tabs_->addButton(b, i);
        tabRow->addWidget(b);
    }
    tabRow->addStretch(1);
    root->addLayout(tabRow);
    root->addSpacing(4);

    // The cards, one row high in every tab; more rows scroll, a row at a time.
    scroll_ = new QScrollArea(this);
    scroll_->setObjectName(QStringLiteral("goLiveScroll"));
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setFixedHeight(kCardHeight);
    scroll_->verticalScrollBar()->setSingleStep(kCardHeight + kGap);
    sources_ = new SourceGrid(scroll_);
    sources_->setAccessibleName(tr("label.goLiveSource"));
    sources_->changed = [this] {
        // Picked with the keys in a row out of sight: brought into the one that shows.
        const QRect r = sources_->currentPlace();
        if (!r.isNull()) scroll_->ensureVisible(r.center().x(), r.center().y(), 0, r.height() / 2);
        refreshGoLive();
    };
    scroll_->setWidget(sources_);
    root->addWidget(scroll_);
    root->addSpacing(8);

    // Quality, never above the channel's.
    static const char* const capNames[] = { "label.goLiveCap720p30", "label.goLiveCap1080p30", "label.goLiveCap1080p60" };
    auto* qualityHead = new QHBoxLayout;
    qualityHead->addWidget(section(tr("label.goLiveQuality"), this));
    qualityHead->addWidget(plain(tr(capNames[std::clamp(videoCap, 0, 2)]), "createChannelWhere", this), 1);
    root->addLayout(qualityHead);
    auto* qualityRow = new QHBoxLayout;
    quality_ = new QButtonGroup(this);
    const QString qualityNames[] = { tr("label.goLive720p30"), tr("label.goLive1080p30"), tr("label.goLive1080p60") };
    for (int i = 0; i < 3; ++i) {
        auto* r = new QRadioButton(qualityNames[i], this);
        r->setEnabled(i <= videoCap);
        quality_->addButton(r, i);
        qualityRow->addWidget(r);
    }
    qualityRow->addStretch(1);
    quality_->button(std::min(std::clamp(level, 0, 2), std::clamp(videoCap, 0, 2)))->setChecked(true);
    root->addLayout(qualityRow);
    root->addSpacing(8);

    // The sound beside a screen or window, where this build can read it; as picked last time.
    soundRow_ = new QWidget(this);
    soundRow_->setObjectName(QStringLiteral("goLiveToggleRow"));
    auto* soundLine = new QHBoxLayout(soundRow_);
    soundLine->setContentsMargins(0, 0, 0, 0);
    auto* soundText = new QVBoxLayout;
    soundText->setSpacing(2);
    soundText->addWidget(plain(tr("label.goLiveSound"), "voiceRoomPttTitle", soundRow_));
    soundText->addWidget(plain(tr("label.goLiveSoundNote"), "createChannelWhere", soundRow_));
    soundLine->addLayout(soundText, 1);
    sound_ = new ToggleSwitch(soundRow_);
    sound_->setAccessibleName(tr("label.goLiveSound"));
    sound_->setChecked(QSettings().value(QStringLiteral("voice/streamIncludeSound"), true).toBool());
    soundLine->addWidget(sound_, 0, Qt::AlignVCenter);
    root->addWidget(soundRow_);
    connect(this, &QDialog::accepted, this, [this] {
        if (soundRow_->isVisible()) QSettings().setValue(QStringLiteral("voice/streamIncludeSound"), sound_->isChecked());
    });

    // The camera beside a screen.
    alsoCameraRow_ = new QWidget(this);
    alsoCameraRow_->setObjectName(QStringLiteral("goLiveToggleRow"));
    auto* cameraRow = new QHBoxLayout(alsoCameraRow_);
    cameraRow->setContentsMargins(0, 0, 0, 0);
    auto* cameraText = new QVBoxLayout;
    cameraText->setSpacing(2);
    cameraText->addWidget(plain(tr("label.goLiveAlsoCamera"), "voiceRoomPttTitle", alsoCameraRow_));
    cameraText->addWidget(plain(tr("label.goLiveAlsoCameraNote"), "createChannelWhere", alsoCameraRow_));
    cameraRow->addLayout(cameraText, 1);
    alsoCamera_ = new ToggleSwitch(alsoCameraRow_);
    alsoCamera_->setAccessibleName(tr("label.goLiveAlsoCamera"));
    alsoCamera_->setEnabled(!QMediaDevices::videoInputs().isEmpty());
    cameraRow->addWidget(alsoCamera_, 0, Qt::AlignVCenter);
    root->addWidget(alsoCameraRow_);
    root->addSpacing(8);

    // An optional title.
    auto* titleHead = new QHBoxLayout;
    titleSection_ = section(tr("label.goLiveTitle"), this);
    titleHead->addWidget(titleSection_);
    titleOptional_ = plain(tr("label.goLiveOptional"), "createChannelWhere", this);
    titleHead->addWidget(titleOptional_, 1);
    root->addLayout(titleHead);
    title_ = new QLineEdit(this);
    title_->setMaxLength(kMaxTitle);
    title_->setPlaceholderText(tr("placeholder.goLiveTitle"));
    root->addWidget(title_);
    root->addSpacing(12);

    // How many are live, then Cancel and Go live.
    auto* buttons = new QHBoxLayout;
    count_ = plain(tr("label.goLiveCount").arg(liveNow).arg(maxStreams).arg(channelName), "createChannelWhere", this);
    buttons->addWidget(count_, 1);
    auto* cancel = new QPushButton(tr("button.cancel"), this);
    cancel->setProperty("class", "secondary");
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    buttons->addWidget(cancel);
    goLive_ = new QPushButton(switching ? tr("button.goLiveSwitch") : tr("button.goLive"), this);
    goLive_->setProperty("class", "primary");
    goLive_->setDefault(true);
    connect(goLive_, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(goLive_);
    root->addLayout(buttons);

    // A full channel takes nobody new; someone live already only changes what they show.
    full_ = !switching && liveNow >= maxStreams;

    // Windows are picked in the system's picker on Wayland, with screens.
    tabs_->button(int(Tab::Windows))->setVisible(!onWayland());
    if (onWayland() && tab == Tab::Windows) tab = Tab::Screens;
    connect(tabs_, &QButtonGroup::idClicked, this, [this](int id) { showTab(Tab(id)); });
    tabs_->button(int(tab))->setChecked(true);
    showTab(tab);
}

void GoLiveDialog::forRoom(const QString& where, const QString& note) {
    room_ = true;
    full_ = false;
    setWindowTitle(tr("dialog.roomShare.title"));
    heading_->setText(windowTitle());
    where_->setText(where);
    count_->setText(note);
    goLive_->setText(tr("button.roomShare"));

    // Cameras stay in streaming channels and DM calls; a room's screen has no title.
    tabs_->button(int(Tab::Camera))->hide();
    if (tab_ == Tab::Camera) {
        tabs_->button(int(Tab::Screens))->setChecked(true);
        showTab(Tab::Screens);
    }
    for (QWidget* w : std::initializer_list<QWidget*>{ titleSection_, titleOptional_, title_ }) w->hide();
    alsoCameraRow_->hide();
    refreshGoLive();
}

bool GoLiveDialog::onWayland() {
    return QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
}

void GoLiveDialog::showTab(Tab tab) {
    tab_ = tab;
    alsoCameraRow_->setVisible(!room_ && tab != Tab::Camera);
    soundRow_->setVisible(tab != Tab::Camera && synapsys::voice::VoiceEngine::streamSoundAvailable());
    QVector<SourceGrid::Card> cards;
    QList<quint64> pendingWindows;

    switch (tab) {
        case Tab::Screens: {
            // On Wayland the app sees no screen and no window: the system's own picker asks on Go live,
            // and only what is picked there reaches the app (board VCGoLive).
            if (onWayland()) {
                SourceGrid::Card c;
                c.icon = QStringLiteral("screen-share");
                c.name = tr("label.goLiveSystemPicker");
                c.detail = tr("label.goLiveSystemPickerNote");
                c.source.kind = VideoSource::Kind::Screen;
                cards.append(c);
                break;
            }

            // A card for each at once, its small picture following; the first named "main" when it is.
            const QList<QScreen*> screens = QGuiApplication::screens();
            for (int i = 0; i < screens.size(); ++i) {
                QScreen* s = screens[i];
                const QSize px = s->size() * s->devicePixelRatio();
                SourceGrid::Card c;
                c.picture = screenPictures_.value(i);
                c.icon = QStringLiteral("screen");
                c.name = tr("label.goLiveScreenName").arg(i + 1);
                c.detail = s == QGuiApplication::primaryScreen() ? tr("label.goLiveScreenMain").arg(px.width()).arg(px.height())
                                                                 : tr("label.goLiveScreenSize").arg(px.width()).arg(px.height());
                c.source.kind = VideoSource::Kind::Screen;
                c.source.screen = i;
                cards.append(c);
            }
            break;
        }
        case Tab::Windows: {
            // On X11 the window manager's list, with a picture of each; elsewhere Qt's
            // (on Wayland the system's own picker opens on Go live instead).
            if (synapsys::voice::x11::available()) {
                // Each window's own picture, also where others cover it; none for one not drawn now. The
                // pictures come after the cards, from workers: a 4K window is tens of milliseconds to take.
                QList<quint64> wanted;
                for (const auto& w : synapsys::voice::x11::shareableWindows()) {
                    if (cards.size() >= kMaxWindowCards) break;
                    SourceGrid::Card c;
                    if (w.shown) {
                        c.picture = windowPictures_.value(w.id);
                        wanted.append(w.id);
                    }
                    c.icon = QStringLiteral("screen");
                    c.name = w.title;
                    c.detail = w.shown ? w.app : tr("label.goLiveOtherWorkspace");
                    c.enabled = w.shown;
                    c.source.kind = VideoSource::Kind::Window;
                    c.source.nativeWindow = w.id;
                    c.source.soundPid = w.pid;
                    cards.append(c);
                }
                pendingWindows = wanted;
                break;
            }
            for (const QCapturableWindow& w : QWindowCapture::capturableWindows()) {
                if (cards.size() >= kMaxWindowCards) break;
                if (!w.isValid() || w.description().trimmed().isEmpty()) continue;
                SourceGrid::Card c;
                c.icon = QStringLiteral("screen");
                c.name = w.description().simplified().left(200);
                c.source.kind = VideoSource::Kind::Window;
                c.source.window = w;
                cards.append(c);
            }
            if (cards.isEmpty()) {
                SourceGrid::Card c;
                c.icon = QStringLiteral("screen");
                c.name = tr("label.goLiveSystemPicker");
                c.source.kind = VideoSource::Kind::Window;
                cards.append(c);
            }
            break;
        }
        case Tab::Camera:
            for (const QCameraDevice& d : QMediaDevices::videoInputs()) {
                SourceGrid::Card c;
                c.icon = QStringLiteral("camera");
                c.name = d.description();
                c.detail = d == QMediaDevices::defaultVideoInput() ? tr("label.goLiveCameraDefault") : QString();
                c.source.kind = VideoSource::Kind::Camera;
                c.source.camera = d.id();
                cards.append(c);
            }
            break;
    }

    sources_->setCards(cards);
    scroll_->verticalScrollBar()->setValue(0);  // Another tab starts at its first row.
    scroll_->verticalScrollBar()->setValue(0);
    refreshGoLive();

    if (tab == Tab::Screens && !onWayland()) captureScreens();
    if (!pendingWindows.isEmpty()) captureWindows(pendingWindows);
}

void GoLiveDialog::captureScreens() {
    const int count = int(QGuiApplication::screens().size());

    // One screen a turn of the event loop: the dialog is on screen, with its placeholders, before the first.
    for (int i = 0; i < count; ++i) {
        if (screenPictures_.contains(i)) continue;

        QTimer::singleShot(0, this, [this, i] {
            const QList<QScreen*> screens = QGuiApplication::screens();
            if (i >= screens.size() || screenPictures_.contains(i)) return;

            QPixmap picture = screens[i]->grabWindow(0).scaled(QSize(320, 180) * devicePixelRatioF(), Qt::KeepAspectRatio,
                                                               Qt::SmoothTransformation);
            picture.setDevicePixelRatio(devicePixelRatioF());
            screenPictures_.insert(i, picture);
            if (tab_ == Tab::Screens)
                sources_->setPicture([i](const SourceGrid::Card& c) { return c.source.kind == VideoSource::Kind::Screen && c.source.screen == i; }, picture);
        });
    }
}

void GoLiveDialog::captureWindows(const QList<quint64>& windows) {
    const QSize box = QSize(320, 180) * devicePixelRatioF();

    for (const quint64 id : windows) {
        if (windowPictures_.contains(id) || capturing_.contains(id)) continue;

        capturing_.insert(id);
        auto* watcher = new QFutureWatcher<QImage>(this);
        connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, id] {
            const QImage image = watcher->result();
            watcher->deleteLater();
            capturing_.remove(id);

            // Kept even when empty: a window that gave nothing is not asked again.
            QPixmap picture = QPixmap::fromImage(image);
            picture.setDevicePixelRatio(devicePixelRatioF());
            windowPictures_.insert(id, picture);
            if (tab_ == Tab::Windows && !picture.isNull())
                sources_->setPicture([id](const SourceGrid::Card& c) { return c.source.kind == VideoSource::Kind::Window && c.source.nativeWindow == id; }, picture);
        });
        watcher->setFuture(QtConcurrent::run([id, box] { return synapsys::voice::X11WindowGrabber::snapshot(id, box); }));
    }
}

void GoLiveDialog::refreshGoLive() {
    goLive_->setEnabled(!full_ && sources_->current());
}

std::optional<VideoSource> GoLiveDialog::screenSource() const {
    const SourceGrid::Card* c = sources_->current();
    if (tab_ == Tab::Camera || !c) return std::nullopt;
    VideoSource source = c->source;
    source.sound = soundRow_->isVisible() && sound_->isChecked();
    return source;
}

std::optional<VideoSource> GoLiveDialog::cameraSource() const {
    if (tab_ == Tab::Camera) {
        const SourceGrid::Card* c = sources_->current();
        if (!c) return std::nullopt;
        return c->source;
    }
    if (!alsoCamera_->isChecked()) return std::nullopt;
    VideoSource s;
    s.kind = VideoSource::Kind::Camera;
    return s;
}

int GoLiveDialog::level() const {
    return std::max(0, quality_->checkedId());
}

QString GoLiveDialog::title() const {
    return title_->text().simplified().left(kMaxTitle);
}
