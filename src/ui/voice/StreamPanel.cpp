#include "StreamPanel.h"
#include "src/theme/Typography.h"

#include "StreamGrid.h"
#include "StreamPaint.h"

#include "VoicePainting.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/Icons.h"
#include "src/voice/engine/VideoFrames.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

using synapsys::theme::DisplayPrefs;
using synapsys::voice::VideoKind;

using namespace streampaint;

// --- Outside the call: who is live, without pictures -----------------------------

class LiveCards : public QWidget {
public:
    explicit LiveCards(QWidget* parent) : QWidget(parent) { setObjectName(QStringLiteral("streamCards")); }

    void setLive(const QVector<CallFace>& live) {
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
        caps = synapsys::theme::textFont(synapsys::theme::Text::Label, caps);
        caps.setWeight(QFont::DemiBold);
        caps.setLetterSpacing(QFont::PercentageSpacing, 104);
        QFont note = font();
        note = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, note);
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
        name = synapsys::theme::textFont(synapsys::theme::Text::Body, name);
        name.setWeight(QFont::DemiBold);
        QFont small = font();
        small = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, small);
        for (int i = 0; i < live_.size(); ++i) {
            const CallFace& s = live_[i];
            const int x = (i % columns) * (cardWidth + 12);
            const int y = 32 + (i / columns) * (kCardPicture + 56);
            const QRectF picture(x + 0.5, y + 0.5, cardWidth - 1, kCardPicture - 1);
            p.setPen(token("border"));
            p.setBrush(token("bg-base"));
            p.drawRoundedRect(picture, 8, 8);

            // Their face where the picture will be, the marks on it.
            const QPixmap face = voicepaint::face(s, kCardFace, ratio);
            p.drawPixmap(QPointF(picture.center().x() - kCardFace / 2.0, picture.center().y() - kCardFace / 2.0), face);
            liveMark(p, QPointF(x + 8, y + 8));
            const QString watching = QString::number(s.othersInCall);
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

    QVector<CallFace> live_;
};

// --- Who talks along: a few faces and how many -------------------------------------

class VoiceStack : public QWidget {
public:
    explicit VoiceStack(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("streamVoiceStack"));
        setFixedHeight(kControl);
    }

    void setFaces(const QVector<CallFace>& faces) {
        faces_ = faces;
        setFixedWidth(textLeft() + QFontMetrics(textFont()).horizontalAdvance(t("label.streamInVoice").arg(faces_.size())));
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal ratio = devicePixelRatioF();

        // Each face over the one before, ringed; the first one in by the ring's width, so its ring is whole.
        const int top = (height() - kFace) / 2;
        for (int i = 0; i < shown(); ++i) {
            const qreal x = kRing + i * kStep;
            p.drawPixmap(QPointF(x, top), voicepaint::face(faces_[i], kFace, ratio));
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(faces_[i].speaking ? token("status-online") : synapsys::theme::ThemeColors::instance().surface(QStringLiteral("bg-panel")), kRing));
            p.drawEllipse(QRectF(x, top, kFace, kFace).adjusted(-1, -1, 1, 1));
        }
        p.setFont(textFont());
        p.setPen(token("text-muted"));
        p.drawText(QRect(textLeft(), 0, width() - textLeft(), height()), Qt::AlignVCenter | Qt::AlignLeft,
                   t("label.streamInVoice").arg(faces_.size()));
    }

private:
    // Faces as large as the round controls' icons allow beside them; the words as large as a row's.
    static constexpr int kFace = 28;
    static constexpr int kStep = 23;  ///< Each face over the one before by 5 px.
    static constexpr int kRing = 2;
    static constexpr int kMaxFaces = 5;

    int shown() const { return std::min<int>(int(faces_.size()), kMaxFaces); }
    int textLeft() const { return shown() == 0 ? 0 : kRing + (shown() - 1) * kStep + kFace + kRing + 8; }

    QFont textFont() const {
        QFont f = font();
        f = synapsys::theme::textFont(synapsys::theme::Text::Meta, f);
        return f;
    }

    QVector<CallFace> faces_;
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
    explain_->setText(t("label.streamWatchOrJoin") + QStringLiteral("<br><span style=\"font-size:%1px\">").arg(synapsys::theme::textSize(synapsys::theme::Text::FinePrint))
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
    middle_ = new QStackedWidget(inside);
    middle_->setObjectName(QStringLiteral("streamPages"));
    grid_ = new StreamGrid(middle_);
    middle_->addWidget(grid_);
    in->addWidget(middle_, 1);
    connect(grid_, &StreamGrid::resized, this, &StreamPanel::tilesResized);
    connect(grid_, &StreamGrid::tileClicked, this, &StreamPanel::tileClicked);
    connect(grid_, &StreamGrid::tileDoubleClicked, this, &StreamPanel::tileDoubleClicked);
    connect(grid_, &StreamGrid::optionsRequested, this, &StreamPanel::optionsRequested);
    connect(grid_, &StreamGrid::resumeClicked, this, &StreamPanel::resumeClicked);
    connect(grid_, &StreamGrid::bringBackClicked, this, &StreamPanel::bringBackClicked);
    connect(grid_, &StreamGrid::soundClicked, this, &StreamPanel::soundClicked);
    connect(grid_, &StreamGrid::showPicked, this, &StreamPanel::showPicked);
    auto* bar = new QHBoxLayout;
    bar->setSpacing(10);
    voiceStack_ = new VoiceStack(inside);
    bar->addWidget(voiceStack_);
    bar->addStretch(1);
    bar_ = new CallControlBar(inside);
    bar->addWidget(bar_);
    bar->addStretch(1);
    bar->addWidget(bar_->extras());
    in->addLayout(bar);
    pages_->addWidget(inside);
}

void StreamPanel::setWatchView(QWidget* view) {
    view->setParent(middle_);
    middle_->addWidget(view);
}

void StreamPanel::showWatch(bool on) {
    if (middle_->count() < 2) return;
    middle_->setCurrentIndex(on ? 1 : 0);
    refreshControls();
    emit tilesResized();
}

bool StreamPanel::watchShown() const {
    return middle_->currentIndex() == 1;
}

void StreamPanel::setFrames(synapsys::voice::VideoFrames* frames) {
    grid_->setFrames(frames);
}

void StreamPanel::showOutside(const QVector<CallFace>& live, bool canWatch, bool canSpeak) {
    cards_->setLive(live);
    watch_->setEnabled(canWatch);
    joinVoice_->setVisible(canSpeak);
    joinVoice_->setEnabled(canWatch);
    pages_->setCurrentIndex(0);
}

void StreamPanel::showInside(const QVector<CallFace>& tiles, const QVector<CallFace>& inVoice, const CallControlBar::State& controls) {
    const bool resized = tiles.size() != grid_->tiles().size() || pages_->currentIndex() != 1;
    grid_->setTiles(tiles);
    voiceStack_->setFaces(inVoice);
    state_ = controls;
    refreshControls();
    pages_->setCurrentIndex(1);
    if (resized) emit tilesResized();
}

void StreamPanel::setSpeaking(const QSet<quint64>& userIds) {
    grid_->setSpeaking(userIds);
}

void StreamPanel::setLayout(Layout layout, quint64 focused) {
    grid_->setLayout(layout, focused);
    emit tilesResized();
}

QVector<StreamPanel::TileSize> StreamPanel::tileSizes() const {
    QVector<TileSize> out;
    // Under Watch together the tiles are not on screen: no pictures are asked for them.
    if (pages_->currentIndex() != 1 || !isVisible() || watchShown()) return out;

    for (const StreamGrid::TileSlot& place : grid_->layoutTiles()) {
        const CallFace& s = grid_->tiles()[place.index];
        if (s.you || s.poppedOut) continue;
        out.append({ s.userId, s.screen, s.camera, place.rect.size() });
    }
    return out;
}

void StreamPanel::refreshControls() {
    CallControlBar::State s = state_;
    s.canPopOut = s.canPopOut || watchShown();
    bar_->setState(s);
}
