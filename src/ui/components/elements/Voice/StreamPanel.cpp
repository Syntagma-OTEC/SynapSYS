#include "StreamPanel.h"

#include "VoicePainting.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Icons.h"
#include "src/voice/engine/VideoFrames.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

using synapsys::theme::DisplayPrefs;
using synapsys::voice::VideoKind;

namespace {
    // Boards VCStreamJoin and VCStream.
    constexpr int kCardPicture = 128;
    constexpr int kCardFace = 52;
    constexpr int kTileGap = 10;
    constexpr int kTileFace = 18;
    constexpr int kControl = 46;

    QColor token(const char* name) {
        return synapsys::theme::ThemeColors::instance().color(QString::fromLatin1(name));
    }

    QString t(const char* key, int n = -1) {
        return QCoreApplication::translate("StreamPanel", key, nullptr, n);
    }

    /** @return How long someone has been live, as the cards say it: "42 min", "2 h 5 min". */
    QString liveFor(qint64 sinceMs) {
        const qint64 minutes = std::max<qint64>(0, (QDateTime::currentMSecsSinceEpoch() - sinceMs) / 60000);
        if (minutes < 60) return t("label.streamLiveMinutes").arg(minutes);
        return t("label.streamLiveHours").arg(minutes / 60).arg(minutes % 60);
    }

    /** @brief A small pill on a picture: dark glass, light words, an icon first when given. */
    int pill(QPainter& p, const QPointF& at, const QString& text, QStringView icon, const QFont& font, qreal ratio,
             const QColor& background) {
        const QFontMetrics fm(font);
        const int iconSize = icon.isEmpty() ? 0 : 12;
        const int w = 12 + iconSize + (iconSize ? 4 : 0) + fm.horizontalAdvance(text);
        const QRectF box(at, QSizeF(w, 20));
        p.setPen(Qt::NoPen);
        p.setBrush(background);
        p.drawRoundedRect(box, 4, 4);
        qreal x = box.left() + 6;
        if (iconSize) {
            p.drawPixmap(QPointF(x, box.top() + 4), synapsys::ui::iconPixmap(icon, iconSize, token("text-primary"), ratio));
            x += iconSize + 4;
        }
        p.setFont(font);
        p.setPen(token("text-primary"));
        p.drawText(QRectF(x, box.top(), w, box.height()), Qt::AlignVCenter | Qt::AlignLeft, text);
        return w;
    }

    QColor glass() {
        QColor c = token("bg-base");
        c.setAlphaF(0.85);
        return c;
    }

    /** @brief The red LIVE mark. */
    void liveMark(QPainter& p, const QPointF& at) {
        QFont f = QFont();
        f.setPixelSize(DisplayPrefs::textPx(10));
        f.setWeight(QFont::Bold);
        f.setLetterSpacing(QFont::PercentageSpacing, 104);
        const QString text = t("label.streamLive");
        const QRectF box(at, QSizeF(QFontMetrics(f).horizontalAdvance(text) + 12, 18));
        p.setPen(Qt::NoPen);
        p.setBrush(token("accent"));
        p.drawRoundedRect(box, 4, 4);
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(box, Qt::AlignCenter, text);
    }

    VoiceFace faceOf(const StreamView& s) {
        VoiceFace f;
        f.userId = s.userId;
        f.name = s.name;
        f.username = s.username;
        f.avatar = s.avatar;
        return f;
    }
}

// --- Outside the call: who is live, without pictures -----------------------------

class LiveCards : public QWidget {
public:
    explicit LiveCards(QWidget* parent) : QWidget(parent) { setObjectName(QStringLiteral("streamCards")); }

    void setLive(const QVector<StreamView>& live) {
        live_ = live;
        updateGeometry();
        update();
    }

    QSize sizeHint() const override { return { 600, heightFor(width()) }; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override { return heightFor(w); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal ratio = devicePixelRatioF();

        // LIVE NOW · 3 · pictures start when you watch
        QFont caps = font();
        caps.setPixelSize(DisplayPrefs::textPx(12));
        caps.setWeight(QFont::DemiBold);
        caps.setLetterSpacing(QFont::PercentageSpacing, 104);
        QFont note = font();
        note.setPixelSize(DisplayPrefs::textPx(12));
        const QString head = t("label.streamLiveNow").arg(live_.size());
        p.setFont(caps);
        p.setPen(token("text-muted"));
        p.drawText(QRect(0, 0, width(), 18), Qt::AlignVCenter | Qt::AlignLeft, head);
        if (!live_.isEmpty()) {
            p.setFont(note);
            p.setPen(token("text-faint"));
            p.drawText(QRect(QFontMetrics(caps).horizontalAdvance(head), 0, width(), 18), Qt::AlignVCenter | Qt::AlignLeft,
                       t("label.streamPicturesWhenWatching"));
        }

        const int columns = 3;
        const int cardWidth = (width() - (columns - 1) * 12) / columns;
        QFont name = font();
        name.setPixelSize(DisplayPrefs::textPx(14));
        name.setWeight(QFont::DemiBold);
        QFont small = font();
        small.setPixelSize(DisplayPrefs::textPx(11));
        for (int i = 0; i < live_.size(); ++i) {
            const StreamView& s = live_[i];
            const int x = (i % columns) * (cardWidth + 12);
            const int y = 32 + (i / columns) * (kCardPicture + 56);
            const QRectF picture(x + 0.5, y + 0.5, cardWidth - 1, kCardPicture - 1);
            p.setPen(token("border"));
            p.setBrush(token("bg-base"));
            p.drawRoundedRect(picture, 8, 8);

            // Their face where the picture will be, the marks on it.
            const QPixmap face = voicepaint::face(faceOf(s), kCardFace, ratio);
            p.drawPixmap(QPointF(picture.center().x() - kCardFace / 2.0, picture.center().y() - kCardFace / 2.0), face);
            liveMark(p, QPointF(x + 8, y + 8));
            const QString watching = QString::number(s.watching);
            const int ww = 12 + 12 + 4 + QFontMetrics(small).horizontalAdvance(watching);
            pill(p, QPointF(x + cardWidth - 8 - ww, y + 8), watching, u"eye", small, ratio, glass());
            qreal kx = x + 8;
            if (s.screen) kx += pill(p, QPointF(kx, y + kCardPicture - 28), t("label.streamScreen"), u"screen", small, ratio, glass()) + 4;
            if (s.camera) pill(p, QPointF(kx, y + kCardPicture - 28), t("label.streamCamera"), u"camera", small, ratio, glass());

            // Who, and what for how long.
            p.setFont(name);
            p.setPen(token("text-bright"));
            p.drawText(QRect(x, y + kCardPicture + 8, cardWidth, 20), Qt::AlignLeft | Qt::AlignVCenter,
                       QFontMetrics(name).elidedText(s.name, Qt::ElideRight, cardWidth));
            const QString what = s.title.isEmpty() ? t("label.streamLiveSince").arg(liveFor(s.liveSinceMs))
                                                   : t("label.streamTitleLiveSince").arg(s.title, liveFor(s.liveSinceMs));
            p.setFont(note);
            p.setPen(token("text-muted"));
            p.drawText(QRect(x, y + kCardPicture + 28, cardWidth, 18), Qt::AlignLeft | Qt::AlignVCenter,
                       QFontMetrics(note).elidedText(what, Qt::ElideRight, cardWidth));
        }
    }

private:
    int heightFor(int) const {
        const int rows = (int(live_.size()) + 2) / 3;
        return 32 + rows * (kCardPicture + 56);
    }

    QVector<StreamView> live_;
};

// --- Inside the call: the tiles ---------------------------------------------------

class StreamGrid : public QWidget {
public:
    explicit StreamGrid(StreamPanel* panel) : QWidget(panel), panel_(panel) {
        setObjectName(QStringLiteral("streamGrid"));
        setMinimumHeight(90);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setFrames(synapsys::voice::VideoFrames* frames) {
        if (frames_) disconnect(frames_, nullptr, this, nullptr);
        frames_ = frames;
        if (frames_) connect(frames_, &synapsys::voice::VideoFrames::updated, this, qOverload<>(&QWidget::update));
        update();
    }

    void setTiles(const QVector<StreamView>& tiles) {
        tiles_ = tiles.mid(0, StreamPanel::kMaxTiles);
        update();
    }

    void setSpeaking(const QSet<quint64>& ids) {
        for (StreamView& s : tiles_) s.speaking = ids.contains(s.userId);
        update();
    }

    /** @return Each tile's place, in order, for the current size. */
    QVector<QRect> layoutTiles() const {
        QVector<QRect> out;
        const int n = int(tiles_.size());
        if (n == 0) return out;

        // Columns as the count asks, then the tallest 16:9 tiles the room allows.
        const int columns = n == 1 ? 1 : n <= 4 ? 2 : n <= 9 ? 3 : 4;
        const int rows = (n + columns - 1) / columns;
        int w = (width() - (columns - 1) * kTileGap) / columns;
        int h = w * 9 / 16;
        if (rows * h + (rows - 1) * kTileGap > height()) {
            h = (height() - (rows - 1) * kTileGap) / rows;
            w = h * 16 / 9;
        }
        const int left = (width() - (columns * w + (columns - 1) * kTileGap)) / 2;
        for (int i = 0; i < n; ++i)
            out.append(QRect(left + (i % columns) * (w + kTileGap), (i / columns) * (h + kTileGap), w, h));
        return out;
    }

    const QVector<StreamView>& tiles() const { return tiles_; }

protected:
    void resizeEvent(QResizeEvent*) override { emit panel_->tilesResized(); }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal ratio = devicePixelRatioF();
        const QVector<QRect> places = layoutTiles();
        QFont small = font();
        small.setPixelSize(DisplayPrefs::textPx(11));
        QFont label = font();
        label.setPixelSize(DisplayPrefs::textPx(12));

        for (int i = 0; i < tiles_.size(); ++i) {
            const StreamView& s = tiles_[i];
            const QRectF box = QRectF(places[i]).adjusted(0.5, 0.5, -0.5, -0.5);
            QPainterPath clip;
            clip.addRoundedRect(box, 8, 8);
            p.save();
            p.setClipPath(clip);
            p.fillRect(box, token("bg-base"));

            // The picture: their screen, else their camera; a camera beside a screen sits in a corner.
            const quint64 who = s.you ? 0 : s.userId;
            const QImage main = frames_ ? frames_->latest(who, s.screen ? VideoKind::Screen : VideoKind::Camera) : QImage();
            if (!main.isNull()) {
                const QSizeF fitted = QSizeF(main.size()).scaled(box.size(), Qt::KeepAspectRatio);
                const QRectF target(box.center().x() - fitted.width() / 2, box.center().y() - fitted.height() / 2,
                                    fitted.width(), fitted.height());
                p.setRenderHint(QPainter::SmoothPixmapTransform, fitted.toSize() != main.size());
                p.drawImage(target, main);
            } else {
                const QPixmap face = voicepaint::face(faceOf(s), 64, ratio);
                p.drawPixmap(QPointF(box.center().x() - 32, box.center().y() - 32), face);
            }
            if (s.screen && s.camera && frames_) {
                const QImage corner = frames_->latest(who, VideoKind::Camera);
                if (!corner.isNull()) {
                    const QSizeF size = QSizeF(corner.size()).scaled(QSizeF(box.width() / 4, box.height() / 4), Qt::KeepAspectRatio);
                    const QRectF target(box.right() - 10 - size.width(), box.bottom() - 40 - size.height(), size.width(), size.height());
                    QPainterPath round;
                    round.addRoundedRect(target, 6, 6);
                    p.save();
                    p.setClipPath(round);
                    p.drawImage(target, corner);
                    p.restore();
                }
            }
            p.restore();

            // A small tile shows LIVE alone; the rest would not fit it.
            if (box.width() < 220) {
                liveMark(p, QPointF(box.left() + 6, box.top() + 6));
                p.setBrush(Qt::NoBrush);
                p.setPen(s.speaking ? QPen(token("status-online"), 2) : QPen(token("border"), 1));
                p.drawRoundedRect(s.speaking ? box.adjusted(0.5, 0.5, -0.5, -0.5) : box, 8, 8);
                continue;
            }

            // Who it is, top left; LIVE and how many watch, top right.
            p.setPen(Qt::NoPen);
            p.setBrush(glass());
            p.setFont(label);
            const QString who_ = s.you ? (s.screen ? t("label.streamYourScreen") : t("label.streamYourCamera"))
                                       : (s.title.isEmpty() ? s.name : t("label.streamNameTitle").arg(s.name, s.title));
            const int nameWidth = std::min(int(box.width()) - 120, QFontMetrics(label).horizontalAdvance(who_) + 12 + kTileFace + 6);
            const QRectF nameBox(box.left() + 8, box.top() + 8, std::max(40, nameWidth), 24);
            p.drawRoundedRect(nameBox, 12, 12);
            p.drawPixmap(QPointF(nameBox.left() + 3, nameBox.top() + 3), voicepaint::face(faceOf(s), kTileFace, ratio));
            p.setPen(token("text-bright"));
            p.drawText(nameBox.adjusted(kTileFace + 9, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft,
                       QFontMetrics(label).elidedText(who_, Qt::ElideRight, int(nameBox.width()) - kTileFace - 15));
            const QString watching = QString::number(s.watching);
            const int ww = 12 + 12 + 4 + QFontMetrics(small).horizontalAdvance(watching);
            pill(p, QPointF(box.right() - 8 - ww, box.top() + 8), watching, u"eye", small, ratio, glass());
            QFont lf;
            lf.setPixelSize(DisplayPrefs::textPx(10));
            lf.setWeight(QFont::Bold);
            liveMark(p, QPointF(box.right() - 8 - ww - 4 - (QFontMetrics(lf).horizontalAdvance(t("label.streamLive")) + 12), box.top() + 9));

            // A green edge for whoever talks; a plain one otherwise.
            p.setBrush(Qt::NoBrush);
            p.setPen(s.speaking ? QPen(token("status-online"), 2) : QPen(token("border"), 1));
            p.drawRoundedRect(s.speaking ? box.adjusted(0.5, 0.5, -0.5, -0.5) : box, 8, 8);
        }
    }

private:
    StreamPanel* panel_;
    synapsys::voice::VideoFrames* frames_ = nullptr;
    QVector<StreamView> tiles_;
};

// --- Who talks along: a few faces and how many -------------------------------------

class VoiceStack : public QWidget {
public:
    explicit VoiceStack(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("streamVoiceStack"));
        setFixedHeight(kControl);
    }

    void setFaces(const QVector<VoiceFace>& faces) {
        faces_ = faces;
        const QString text = t("label.streamInVoice").arg(faces_.size());
        QFont f = font();
        f.setPixelSize(DisplayPrefs::textPx(12));
        setFixedWidth(std::min<int>(int(faces_.size()), 5) * 20 + 10 + QFontMetrics(f).horizontalAdvance(text));
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal ratio = devicePixelRatioF();
        int x = 0;
        const int top = (height() - 24) / 2;
        for (int i = 0; i < std::min<int>(int(faces_.size()), 5); ++i) {
            p.drawPixmap(QPointF(x, top), voicepaint::face(faces_[i], 24, ratio));
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(faces_[i].speaking ? token("status-online") : synapsys::theme::ThemeColors::instance().surface(QStringLiteral("bg-panel")), 2));
            p.drawEllipse(QRectF(x, top, 24, 24).adjusted(-1, -1, 1, 1));
            x += 20;
        }
        QFont f = font();
        f.setPixelSize(DisplayPrefs::textPx(12));
        p.setFont(f);
        p.setPen(token("text-muted"));
        p.drawText(QRect(x + 10, 0, width() - x - 10, height()), Qt::AlignVCenter | Qt::AlignLeft,
                   t("label.streamInVoice").arg(faces_.size()));
    }

private:
    QVector<VoiceFace> faces_;
};

// --- The panel ------------------------------------------------------------------

StreamPanel::StreamPanel(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("streamPanel"));
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(12, 12, 12, 12);
    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("streamPages"));
    outer->addWidget(pages_);

    // Outside: the live ones, then Watch and Join voice and what they mean; it scrolls when the room is short.
    auto* scroll = new QScrollArea(pages_);
    scroll->setObjectName(QStringLiteral("streamOutsideScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* outside = new QWidget(scroll);
    outside->setObjectName(QStringLiteral("streamOutside"));
    auto* out = new QVBoxLayout(outside);
    out->setContentsMargins(6, 6, 6, 6);
    out->setSpacing(14);
    cards_ = new LiveCards(outside);
    out->addWidget(cards_);
    out->addSpacing(4);
    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(10);
    buttons->addStretch(1);
    watch_ = new QPushButton(synapsys::ui::tintedIcon(u"eye", QStringLiteral("selected-text")), t("button.streamWatch"), outside);
    watch_->setProperty("class", "primary");
    joinVoice_ = new QPushButton(synapsys::ui::themedIcon(u"mic"), t("button.streamJoinVoice"), outside);
    joinVoice_->setProperty("class", "secondary");
    buttons->addWidget(watch_);
    buttons->addWidget(joinVoice_);
    buttons->addStretch(1);
    out->addLayout(buttons);
    explain_ = new QLabel(outside);
    explain_->setObjectName(QStringLiteral("streamExplain"));
    explain_->setWordWrap(true);
    explain_->setAlignment(Qt::AlignHCenter);
    explain_->setTextFormat(Qt::RichText);
    explain_->setText(t("label.streamWatchOrJoin") + QStringLiteral("<br><span style=\"font-size:small\">")
                      + t("label.streamNothingBeforeChoosing") + QStringLiteral("</span>"));
    out->addWidget(explain_);
    out->addStretch(1);
    scroll->setWidget(outside);
    pages_->addWidget(scroll);
    connect(watch_, &QPushButton::clicked, this, &StreamPanel::watchRequested);
    connect(joinVoice_, &QPushButton::clicked, this, &StreamPanel::joinVoiceRequested);

    // Inside: the tiles, then who talks along and the round controls.
    auto* inside = new QWidget(pages_);
    inside->setObjectName(QStringLiteral("streamInside"));
    auto* in = new QVBoxLayout(inside);
    in->setContentsMargins(0, 0, 0, 0);
    in->setSpacing(12);
    grid_ = new StreamGrid(this);
    grid_->setParent(inside);
    in->addWidget(grid_, 1);
    auto* bar = new QHBoxLayout;
    bar->setSpacing(10);
    voiceStack_ = new VoiceStack(inside);
    bar->addWidget(voiceStack_);
    bar->addStretch(1);
    auto control = [&](QStringView icon, const char* tip, auto signal) {
        auto* b = new QToolButton(inside);
        b->setObjectName(QStringLiteral("streamControl"));
        b->setFixedSize(kControl, kControl);
        b->setIconSize(QSize(20, 20));
        b->setIcon(synapsys::ui::themedIcon(icon));
        b->setToolTip(t(tip));
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QToolButton::clicked, this, signal);
        bar->addWidget(b);
        return b;
    };
    share_ = control(u"screen-share", "tooltip.streamShareScreen", &StreamPanel::shareScreenClicked);
    camera_ = control(u"camera-off", "tooltip.streamCamera", &StreamPanel::cameraClicked);
    mic_ = control(u"mic", "tooltip.streamMicrophone", &StreamPanel::microphoneClicked);
    deafen_ = control(u"headphones", "tooltip.streamDeafen", &StreamPanel::deafenClicked);
    leave_ = control(u"hangup", "tooltip.streamLeave", &StreamPanel::leaveClicked);
    leave_->setProperty("danger", true);
    leave_->setIcon(synapsys::ui::tintedIcon(u"hangup", QStringLiteral("selected-text")));
    bar->addStretch(1);
    bar->addSpacing(voiceStack_->width());
    in->addLayout(bar);
    pages_->addWidget(inside);
}

void StreamPanel::setFrames(synapsys::voice::VideoFrames* frames) {
    grid_->setFrames(frames);
}

void StreamPanel::showOutside(const QVector<StreamView>& live, bool canWatch, bool canSpeak) {
    cards_->setLive(live);
    watch_->setEnabled(canWatch);
    joinVoice_->setVisible(canSpeak);
    joinVoice_->setEnabled(canWatch);
    pages_->setCurrentIndex(0);
}

void StreamPanel::showInside(const QVector<StreamView>& tiles, const QVector<VoiceFace>& inVoice, const Controls& controls) {
    const bool resized = tiles.size() != grid_->tiles().size() || pages_->currentIndex() != 1;
    grid_->setTiles(tiles);
    voiceStack_->setFaces(inVoice);
    controls_ = controls;
    refreshControls();
    pages_->setCurrentIndex(1);
    if (resized) emit tilesResized();
}

void StreamPanel::setSpeaking(const QSet<quint64>& userIds) {
    grid_->setSpeaking(userIds);
}

QWidget* StreamPanel::shareButton() const {
    return share_;
}

QWidget* StreamPanel::cameraButton() const {
    return camera_;
}

QVector<StreamPanel::TileSize> StreamPanel::tileSizes() const {
    QVector<TileSize> out;
    if (pages_->currentIndex() != 1 || !isVisible()) return out;

    const QVector<QRect> places = grid_->layoutTiles();
    for (int i = 0; i < grid_->tiles().size() && i < places.size(); ++i) {
        const StreamView& s = grid_->tiles()[i];
        if (s.you) continue;
        out.append({ s.userId, s.screen, s.camera, places[i].size() });
    }
    return out;
}

void StreamPanel::refreshControls() {
    // On: the light fill; the microphone shows itself off while muted or only watching.
    auto set = [](QToolButton* b, bool on, QStringView icon, bool enabled) {
        b->setProperty("on", on);
        b->setIcon(on ? synapsys::ui::tintedIcon(icon, QStringLiteral("bg-base")) : synapsys::ui::themedIcon(icon));
        b->setEnabled(enabled);
        b->style()->unpolish(b);
        b->style()->polish(b);
    };
    set(share_, controls_.sharing, u"screen-share", controls_.canShare || controls_.sharing);
    set(camera_, controls_.camera, controls_.camera ? u"camera" : u"camera-off", controls_.canCamera || controls_.camera);
    const bool micOff = !controls_.inVoice || controls_.muted || controls_.deafened;
    set(mic_, false, micOff ? u"mic-off" : u"mic", controls_.canSpeak);
    set(deafen_, controls_.deafened, controls_.deafened ? u"headphones-off" : u"headphones", true);
    mic_->setToolTip(controls_.inVoice ? t("tooltip.streamMicrophone") : t("tooltip.streamJoinVoice"));
}
