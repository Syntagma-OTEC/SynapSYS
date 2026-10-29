#include "StreamPanel.h"

#include "VoicePainting.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Icons.h"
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
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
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
        setMouseTracking(true);
        fpsClock_.start();
    }

    void setFrames(synapsys::voice::VideoFrames* frames) {
        if (frames_) disconnect(frames_, nullptr, this, nullptr);
        frames_ = frames;
        if (frames_) connect(frames_, &synapsys::voice::VideoFrames::updated, this, [this] { framesCame(); });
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

    void setLayout(StreamPanel::Layout layout, quint64 focused) {
        if (layout == layout_ && focused == focused_) return;
        layout_ = layout;
        focused_ = focused;
        update();
    }

    /** @brief Where a tile goes, and how it is drawn there. */
    enum class Kind { Grid, Big, Strip };
    struct Place {
        int index = 0;  ///< Into tiles().
        QRect rect;
        Kind kind = Kind::Grid;
    };

    /** @return Each tile's place for the current size; in Focus the large one first. */
    QVector<Place> layoutTiles() const {
        QVector<Place> out;
        const int n = int(tiles_.size());
        if (n == 0) return out;

        if (layout_ == StreamPanel::Layout::Focus) {
            // The focused tile over the whole width, the others in one row under it (board VCStreamFocus).
            const int big = focusedIndex();
            if (n == 1) {
                out.append({ big, rect(), Kind::Big });
                return out;
            }
            const int cells = std::max(kStripCells, n - 1);
            const int cell = (width() - (cells - 1) * kStripGap) / cells;
            const int stripHeight = cell >= 140 ? kStripHeight : std::max(48, cell * 3 / 4);
            out.append({ big, QRect(0, 0, width(), std::max(0, height() - stripHeight - kTileGap)), Kind::Big });
            int slot = 0;
            for (int i = 0; i < n; ++i) {
                if (i == big) continue;
                out.append({ i, QRect(slot * (cell + kStripGap), height() - stripHeight, cell, stripHeight), Kind::Strip });
                ++slot;
            }
            return out;
        }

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
            out.append({ i, QRect(left + (i % columns) * (w + kTileGap), (i / columns) * (h + kTileGap), w, h), Kind::Grid });
        return out;
    }

    const QVector<StreamView>& tiles() const { return tiles_; }

protected:
    void resizeEvent(QResizeEvent*) override { emit panel_->tilesResized(); }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        hits_.clear();
        const QVector<Place> places = layoutTiles();
        for (const Place& place : places) paintTile(p, place);

        // A free cell of the strip says what it is for.
        if (layout_ == StreamPanel::Layout::Focus && places.size() > 1 && places.size() - 1 < kStripCells) {
            const QRect last = places.last().rect;
            const QRectF hint = QRectF(last.translated(last.width() + kStripGap, 0)).adjusted(0.5, 0.5, -0.5, -0.5);
            QPen dashed(token("border-hover"), 1, Qt::DashLine);
            p.setPen(dashed);
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(hint, 6, 6);
            QFont f = font();
            f.setPixelSize(DisplayPrefs::textPx(11));
            p.setFont(f);
            p.setPen(token("text-faint"));
            p.drawText(hint.adjusted(10, 0, -10, 0), Qt::AlignCenter | Qt::TextWordWrap, t("label.streamFocusHint"));
        }
    }

    void mousePressEvent(QMouseEvent* e) override {
        const Hit* hit = hitAt(e->position());
        if (!hit) return;
        const quint64 userId = tiles_[hit->index].userId;
        if (e->button() == Qt::RightButton) {
            if (!tiles_[hit->index].you) emit panel_->optionsRequested(userId, e->globalPosition().toPoint());
            return;
        }
        if (e->button() != Qt::LeftButton) return;

        switch (hit->what) {
        case Hit::Options:
            emit panel_->optionsRequested(userId, mapToGlobal(hit->rect.bottomLeft().toPoint() + QPoint(0, 4)));
            break;
        case Hit::Resume: emit panel_->resumeClicked(userId); break;
        case Hit::ShowScreen: emit panel_->showPicked(userId, StreamShow::Screen); break;
        case Hit::ShowCamera: emit panel_->showPicked(userId, StreamShow::Camera); break;
        case Hit::ShowBoth: emit panel_->showPicked(userId, StreamShow::Both); break;
        case Hit::Tile: emit panel_->tileClicked(userId); break;
        }
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        const Hit* hit = hitAt(e->position());
        // A button, or a tile that is not the focused one, does something when clicked.
        const bool clickable = hit && (hit->what != Hit::Tile || layout_ == StreamPanel::Layout::Grid
                                       || hit->index != focusedIndex());
        setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }

private:
    // Board VCStreamFocus: the strip's cells, their height, and the gap between them.
    static constexpr int kStripCells = 4;
    static constexpr int kStripHeight = 100;
    static constexpr int kStripGap = 8;
    static constexpr int kRoundButton = 28;

    /** @brief Something clickable on a tile, as last painted; the tile itself comes first, its buttons after. */
    struct Hit {
        enum What { Tile, Options, Resume, ShowScreen, ShowCamera, ShowBoth };
        QRectF rect;
        int index = 0;
        What what = Tile;
    };

    const Hit* hitAt(const QPointF& at) const {
        for (auto it = hits_.crbegin(); it != hits_.crend(); ++it)
            if (it->rect.contains(at)) return &*it;
        return nullptr;
    }

    int focusedIndex() const {
        for (int i = 0; i < tiles_.size(); ++i)
            if (tiles_[i].userId == focused_) return i;
        return 0;
    }

    /** @return The picture a tile shows first: their screen, unless they asked for the camera alone. */
    static VideoKind mainKind(const StreamView& s) {
        return s.screen && !(s.camera && s.show == StreamShow::Camera) ? VideoKind::Screen : VideoKind::Camera;
    }

    /** @brief Counts the focused picture's frames, for its caption, and repaints. */
    void framesCame() {
        if (frames_ && layout_ == StreamPanel::Layout::Focus && !tiles_.isEmpty()) {
            const StreamView& s = tiles_[focusedIndex()];
            const qint64 key = frames_->latest(s.you ? 0 : s.userId, mainKind(s)).cacheKey();
            if (key != lastFrame_) {
                lastFrame_ = key;
                ++frameCount_;
            }
            if (fpsClock_.elapsed() >= 1000) {
                fps_ = int(std::lround(frameCount_ * 1000.0 / double(fpsClock_.restart())));
                frameCount_ = 0;
            }
        }
        update();
    }

    void paintTile(QPainter& p, const Place& place) {
        const StreamView& s = tiles_[place.index];
        const qreal ratio = devicePixelRatioF();
        const bool big = place.kind == Kind::Big;
        const bool strip = place.kind == Kind::Strip;
        const qreal radius = strip ? 6 : 8;
        const QRectF box = QRectF(place.rect).adjusted(0.5, 0.5, -0.5, -0.5);
        hits_.append({ box, place.index, Hit::Tile });

        QPainterPath clip;
        clip.addRoundedRect(box, radius, radius);
        p.save();
        p.setClipPath(clip);
        p.fillRect(box, token("bg-base"));

        // The picture: their screen, else their camera; a camera beside a screen sits in a corner.
        const quint64 who = s.you ? 0 : s.userId;
        const QImage main = frames_ && !s.paused ? frames_->latest(who, mainKind(s)) : QImage();
        if (!main.isNull()) {
            const QSizeF fitted = QSizeF(main.size()).scaled(box.size(), Qt::KeepAspectRatio);
            const QRectF target(box.center().x() - fitted.width() / 2, box.center().y() - fitted.height() / 2,
                                fitted.width(), fitted.height());
            p.setRenderHint(QPainter::SmoothPixmapTransform, fitted.toSize() != main.size());
            p.drawImage(target, main);
        } else if (!s.paused || strip || box.height() < 120) {
            const int size = strip ? 36 : 64;
            p.setOpacity(s.paused ? 0.4 : 1.0);
            p.drawPixmap(QPointF(box.center().x() - size / 2.0, box.center().y() - size / 2.0), voicepaint::face(faceOf(s), size, ratio));
            p.setOpacity(1.0);
        }
        if (s.screen && s.camera && s.show == StreamShow::Both && !s.paused && !strip && frames_) {
            const QImage corner = frames_->latest(who, VideoKind::Camera);
            if (!corner.isNull()) {
                const QSizeF size = QSizeF(corner.size()).scaled(QSizeF(box.width() / 4, box.height() / 4), Qt::KeepAspectRatio);
                const QRectF target(box.right() - 10 - size.width(), box.bottom() - 44 - size.height(), size.width(), size.height());
                QPainterPath round;
                round.addRoundedRect(target, 6, 6);
                p.save();
                p.setClipPath(round);
                p.drawImage(target, corner);
                p.restore();
            }
        }
        p.restore();

        QFont small = font();
        small.setPixelSize(DisplayPrefs::textPx(11));
        QFont label = font();
        label.setPixelSize(DisplayPrefs::textPx(big ? 13 : 12));
        const QString name = s.you ? (s.screen ? t("label.streamYourScreen") : t("label.streamYourCamera"))
                                   : (s.title.isEmpty() ? s.name : t("label.streamNameTitle").arg(s.name, s.title));

        // In the strip: who, in a corner, "paused" after them when it is.
        if (strip) {
            const QString text = s.paused ? t("label.streamNamePaused").arg(s.you ? t("label.streamYourScreen") : s.name)
                                          : (s.you ? (s.screen ? t("label.streamYourScreen") : t("label.streamYourCamera")) : s.name);
            const QFontMetrics fm(small);
            const QString shown = fm.elidedText(text, Qt::ElideRight, int(box.width()) - 24);
            const QRectF pillBox(box.left() + 6, box.bottom() - 6 - 18, fm.horizontalAdvance(shown) + 12, 18);
            p.setPen(Qt::NoPen);
            p.setBrush(glass());
            p.drawRoundedRect(pillBox, 4, 4);
            p.setFont(small);
            p.setPen(token("text-primary"));
            p.drawText(pillBox, Qt::AlignCenter, shown);
            edge(p, box, s.speaking, radius);
            return;
        }

        // Paused for this device: the words and a way back, where the picture was.
        if (s.paused && box.height() >= 120) {
            QFont words = font();
            words.setPixelSize(DisplayPrefs::textPx(13));
            const QString resume = t("button.streamResume");
            const QRectF button(box.center().x() - (QFontMetrics(words).horizontalAdvance(resume) + 28) / 2.0,
                                box.center().y() + 4, QFontMetrics(words).horizontalAdvance(resume) + 28, 30);
            p.setFont(words);
            p.setPen(token("text-primary"));
            p.drawText(QRectF(box.left(), box.center().y() - 26, box.width(), 22), Qt::AlignCenter, t("label.streamPausedForYou"));
            p.setPen(token("border-hover"));
            p.setBrush(token("bg-panel"));
            p.drawRoundedRect(button.adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
            p.setPen(token("text-bright"));
            p.drawText(button, Qt::AlignCenter, resume);
            hits_.append({ button, place.index, Hit::Resume });
        }

        // A small tile shows LIVE alone; the rest would not fit it.
        if (box.width() < 220) {
            liveMark(p, QPointF(box.left() + 6, box.top() + 6));
            edge(p, box, s.speaking, radius);
            return;
        }

        // Who it is, top left.
        const int face = big ? 20 : kTileFace;
        const int pillHeight = big ? 26 : 24;
        p.setPen(Qt::NoPen);
        p.setBrush(glass());
        p.setFont(label);
        const int nameWidth = std::min(int(box.width()) - 120, QFontMetrics(label).horizontalAdvance(name) + 12 + face + 6);
        const QRectF nameBox(box.left() + (big ? 10 : 8), box.top() + (big ? 10 : 8), std::max(40, nameWidth), pillHeight);
        p.drawRoundedRect(nameBox, pillHeight / 2.0, pillHeight / 2.0);
        p.drawPixmap(QPointF(nameBox.left() + 3, nameBox.top() + (pillHeight - face) / 2.0), voicepaint::face(faceOf(s), face, ratio));
        p.setPen(token("text-bright"));
        p.drawText(nameBox.adjusted(face + 9, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetrics(label).elidedText(name, Qt::ElideRight, int(nameBox.width()) - face - 15));

        // Top right: Screen, Camera or Both when there are two, LIVE, and on a grid tile how many watch.
        QFont lf;
        lf.setPixelSize(DisplayPrefs::textPx(10));
        lf.setWeight(QFont::Bold);
        const int liveWidth = QFontMetrics(lf).horizontalAdvance(t("label.streamLive")) + 12;
        qreal right = box.right() - (big ? 10 : 8);
        if (!big) {
            const QString watching = QString::number(s.watching);
            const int ww = 12 + 12 + 4 + QFontMetrics(small).horizontalAdvance(watching);
            pill(p, QPointF(right - ww, box.top() + 8), watching, u"eye", small, ratio, glass());
            right -= ww + 4;
        }
        liveMark(p, QPointF(right - liveWidth, box.top() + (big ? 14 : 9)));
        right -= liveWidth + 6;
        if (s.screen && s.camera && (big || box.width() >= 480)) showSwitch(p, s, place.index, QPointF(right, box.top() + (big ? 10 : 8)));

        // Bottom: what is received, on the large tile; the menu's button on every tile but one's own.
        if (big && !main.isNull()) {
            const QString caption = t("label.streamCaption").arg(main.width()).arg(main.height()).arg(fps_).arg(s.quality);
            p.setFont(small);
            p.setPen(token("text-muted"));
            p.drawText(QRectF(box.left() + 12, box.bottom() - 30, box.width() - 60, 22), Qt::AlignVCenter | Qt::AlignLeft,
                       QFontMetrics(small).elidedText(caption, Qt::ElideRight, int(box.width()) - 60));
        }
        if (!s.you) {
            const QRectF button(box.right() - (big ? 10 : 8) - kRoundButton, box.bottom() - 8 - kRoundButton, kRoundButton, kRoundButton);
            p.setPen(Qt::NoPen);
            p.setBrush(glass());
            p.drawEllipse(button);
            p.drawPixmap(QPointF(button.left() + 6.5, button.top() + 6.5), synapsys::ui::iconPixmap(u"more-vertical", 15, token("text-primary"), ratio));
            hits_.append({ button, place.index, Hit::Options });
        }

        edge(p, box, s.speaking, radius);
    }

    /** @brief Screen, Camera and Both, its right edge at @p topRight; the one shown filled. */
    void showSwitch(QPainter& p, const StreamView& s, int index, const QPointF& topRight) {
        QFont f = font();
        f.setPixelSize(DisplayPrefs::textPx(11));
        const QFontMetrics fm(f);
        const std::array<std::pair<StreamShow, QString>, 3> parts{ { { StreamShow::Screen, t("label.streamShowScreen") },
                                                                     { StreamShow::Camera, t("label.streamShowCamera") },
                                                                     { StreamShow::Both, t("label.streamShowBoth") } } };
        qreal width = 4;
        for (const auto& part : parts) width += fm.horizontalAdvance(part.second) + 16 + 2;
        const QRectF frame(topRight.x() - width, topRight.y(), width, 26);
        p.setPen(Qt::NoPen);
        p.setBrush(glass());
        p.drawRoundedRect(frame, 6, 6);
        qreal x = frame.left() + 2;
        p.setFont(f);
        for (const auto& [show, words] : parts) {
            const QRectF part(x, frame.top() + 2, fm.horizontalAdvance(words) + 16, 22);
            const bool on = s.show == show;
            if (on) {
                p.setPen(Qt::NoPen);
                p.setBrush(token("text-bright"));
                p.drawRoundedRect(part, 4, 4);
            }
            p.setPen(on ? token("bg-base") : token("text-primary"));
            p.drawText(part, Qt::AlignCenter, words);
            hits_.append({ part, index, show == StreamShow::Screen ? Hit::ShowScreen : show == StreamShow::Camera ? Hit::ShowCamera : Hit::ShowBoth });
            x += part.width() + 2;
        }
    }

    /** @brief A green edge for whoever talks; a plain one otherwise. */
    static void edge(QPainter& p, const QRectF& box, bool speaking, qreal radius) {
        p.setBrush(Qt::NoBrush);
        p.setPen(speaking ? QPen(token("status-online"), 2) : QPen(token("border"), 1));
        p.drawRoundedRect(speaking ? box.adjusted(0.5, 0.5, -0.5, -0.5) : box, radius, radius);
    }

    StreamPanel* panel_;
    synapsys::voice::VideoFrames* frames_ = nullptr;
    QVector<StreamView> tiles_;
    StreamPanel::Layout layout_ = StreamPanel::Layout::Grid;
    quint64 focused_ = 0;
    QVector<Hit> hits_;

    // The focused picture's frame rate, counted over a second.
    QElapsedTimer fpsClock_;
    qint64 lastFrame_ = 0;
    int frameCount_ = 0;
    int fps_ = 0;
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

void StreamPanel::setLayout(Layout layout, quint64 focused) {
    grid_->setLayout(layout, focused);
    emit tilesResized();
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

    for (const StreamGrid::Place& place : grid_->layoutTiles()) {
        const StreamView& s = grid_->tiles()[place.index];
        if (s.you) continue;
        out.append({ s.userId, s.screen, s.camera, place.rect.size() });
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
