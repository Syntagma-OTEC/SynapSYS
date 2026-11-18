#include "StreamGrid.h"
#include "src/theme/Typography.h"

#include "StreamPaint.h"
#include "src/voice/engine/VideoFrames.h"

#include <QMouseEvent>
#include <QPainterPath>
#include <QTimer>

#include <array>
#include <cmath>

using namespace streampaint;
using synapsys::theme::DisplayPrefs;
using synapsys::voice::VideoKind;

namespace {
    // Board VCStreamFocus: the strip's cells, their height, and the gap between them.
    constexpr int kStripCells = 4;
    constexpr int kStripHeight = 100;
    constexpr int kStripGap = 8;
    constexpr int kRoundButton = 28;

    /** @return The picture a tile shows first: their screen, unless they asked for the camera alone. */
    VideoKind mainKind(const StreamView& s) {
        return s.screen && !(s.camera && s.show == StreamShow::Camera) ? VideoKind::Screen : VideoKind::Camera;
    }

    /** @brief A green edge for whoever talks; a plain one otherwise. */
    void edge(QPainter& p, const QRectF& box, bool speaking, qreal radius) {
        p.setBrush(Qt::NoBrush);
        p.setPen(speaking ? QPen(token("status-online"), 2) : QPen(token("border"), 1));
        p.drawRoundedRect(speaking ? box.adjusted(0.5, 0.5, -0.5, -0.5) : box, radius, radius);
    }

    /** @brief A round dark button with an icon, as the board's tile buttons. */
    void roundButton(QPainter& p, const QRectF& at, QStringView icon, qreal ratio) {
        p.setPen(Qt::NoPen);
        p.setBrush(glass());
        p.drawEllipse(at);
        p.drawPixmap(QPointF(at.left() + 6.5, at.top() + 6.5), synapsys::ui::iconPixmap(icon, 15, token("text-primary"), ratio));
    }
}

StreamGrid::StreamGrid(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("streamGrid"));
    setMinimumHeight(90);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMouseTracking(true);
    fpsClock_.start();

    // Sixteen pictures at sixty frames a second are one repaint of what changed every 16 ms, not one of everything per frame.
    repaint_ = new QTimer(this);
    repaint_->setSingleShot(true);
    repaint_->setInterval(16);
    connect(repaint_, &QTimer::timeout, this, &StreamGrid::repaintChanged);
}

void StreamGrid::setFrames(synapsys::voice::VideoFrames* frames) {
    if (frames_) disconnect(frames_, nullptr, this, nullptr);
    frames_ = frames;
    if (frames_) connect(frames_, &synapsys::voice::VideoFrames::updated, this, [this] { framesCame(); });
    update();
}

void StreamGrid::setTiles(const QVector<StreamView>& tiles) {
    tiles_ = tiles.mid(0, StreamPanel::kMaxTiles);
    update();
}

void StreamGrid::setSpeaking(const QSet<quint64>& ids) {
    for (StreamView& s : tiles_) s.speaking = ids.contains(s.userId);
    update();
}

void StreamGrid::setLayout(StreamPanel::Layout layout, quint64 focused) {
    if (layout == layout_ && focused == focused_) return;
    layout_ = layout;
    focused_ = focused;
    update();
}

quint64 StreamGrid::focusedUser() const {
    if (layout_ != StreamPanel::Layout::Focus || tiles_.isEmpty()) return 0;
    return tiles_[focusedIndex()].userId;
}

QVector<StreamGrid::TileSlot> StreamGrid::layoutTiles() const {
    QVector<TileSlot> out;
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

void StreamGrid::paintEvent(QPaintEvent* e) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    hits_.clear();
    exposed_ = e->rect();
    shown_.resize(tiles_.size());
    const QVector<TileSlot> places = layoutTiles();
    for (const TileSlot& place : places) paintTile(p, place);

    // A free cell of the strip says what it is for.
    if (!callMode_ && layout_ == StreamPanel::Layout::Focus && places.size() > 1 && places.size() - 1 < kStripCells) {
        const QRect last = places.last().rect;
        const QRectF hint = QRectF(last.translated(last.width() + kStripGap, 0)).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setPen(QPen(token("border-hover"), 1, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(hint, 6, 6);
        QFont f = font();
        f = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, f);
        p.setFont(f);
        p.setPen(token("text-faint"));
        p.drawText(hint.adjusted(10, 0, -10, 0), Qt::AlignCenter | Qt::TextWordWrap, t("label.streamFocusHint"));
    }
}

void StreamGrid::mousePressEvent(QMouseEvent* e) {
    const Hit* hit = hitAt(e->position());
    if (!hit) return;
    const quint64 userId = tiles_[hit->index].userId;
    if (e->button() == Qt::RightButton) {
        if (!tiles_[hit->index].you) emit optionsRequested(userId, e->globalPosition().toPoint());
        return;
    }
    if (e->button() != Qt::LeftButton) return;

    switch (hit->what) {
    case Hit::Options: emit optionsRequested(userId, mapToGlobal(hit->rect.bottomLeft().toPoint() + QPoint(0, 4))); break;
    case Hit::Resume: emit resumeClicked(userId); break;
    case Hit::BringBack: emit bringBackClicked(userId); break;
    case Hit::Sound: emit soundClicked(userId); break;
    case Hit::ShowScreen: emit showPicked(userId, StreamShow::Screen); break;
    case Hit::ShowCamera: emit showPicked(userId, StreamShow::Camera); break;
    case Hit::ShowBoth: emit showPicked(userId, StreamShow::Both); break;
    case Hit::Tile: emit tileClicked(userId); break;
    }
}

void StreamGrid::mouseDoubleClickEvent(QMouseEvent* e) {
    // On the tile itself, not on one of its buttons: full screen.
    const Hit* hit = hitAt(e->position());
    if (hit && hit->what == Hit::Tile && e->button() == Qt::LeftButton) emit tileDoubleClicked(tiles_[hit->index].userId);
}

void StreamGrid::mouseMoveEvent(QMouseEvent* e) {
    const Hit* hit = hitAt(e->position());
    // A button, or a tile that is not the focused one, does something when clicked.
    const bool clickable = hit && (hit->what != Hit::Tile || layout_ == StreamPanel::Layout::Grid
                                   || hit->index != focusedIndex());
    setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
}

const StreamGrid::Hit* StreamGrid::hitAt(const QPointF& at) const {
    for (auto it = hits_.crbegin(); it != hits_.crend(); ++it)
        if (it->rect.contains(at)) return &*it;
    return nullptr;
}

int StreamGrid::focusedIndex() const {
    for (int i = 0; i < tiles_.size(); ++i)
        if (tiles_[i].userId == focused_) return i;
    return 0;
}

void StreamGrid::framesCame() {
    // The large tile's frames are counted, for its caption.
    const bool big = !tiles_.isEmpty() && (layout_ == StreamPanel::Layout::Focus || tiles_.size() == 1);
    if (frames_ && big) {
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
    if (!repaint_->isActive()) repaint_->start();
}

StreamGrid::Shown StreamGrid::shownFor(const StreamView& s) const {
    Shown out;
    if (!frames_ || s.paused || s.poppedOut) return out;

    const quint64 who = s.you ? 0 : s.userId;
    out.main = frames_->latest(who, mainKind(s)).cacheKey();
    if (s.screen && s.camera && s.show == StreamShow::Both) out.corner = frames_->latest(who, VideoKind::Camera).cacheKey();
    return out;
}

void StreamGrid::repaintChanged() {
    // What a paint did not see is painted again; a size or a tile that changed painted everything already.
    if (shown_.size() != tiles_.size()) {
        update();
        return;
    }
    for (const TileSlot& place : layoutTiles()) {
        const bool captionMoved = place.kind == Kind::Big && fps_ != paintedFps_;
        if (captionMoved || !(shownFor(tiles_[place.index]) == shown_[place.index])) update(place.rect);
    }
}

void StreamGrid::notice(QPainter& p, const QRectF& box, int index, const QString& words, const QString& button, Hit::What what) {
    QFont f = font();
    f = synapsys::theme::textFont(synapsys::theme::Text::Meta, f);
    const int buttonWidth = QFontMetrics(f).horizontalAdvance(button) + 28;
    const QRectF at(box.center().x() - buttonWidth / 2.0, box.center().y() + 4, buttonWidth, 30);
    p.setFont(f);
    p.setPen(token("text-primary"));
    p.drawText(QRectF(box.left() + 8, box.center().y() - 26, box.width() - 16, 22), Qt::AlignCenter,
               QFontMetrics(f).elidedText(words, Qt::ElideRight, int(box.width()) - 16));
    p.setPen(token("border-hover"));
    p.setBrush(token("bg-panel"));
    p.drawRoundedRect(at.adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    p.setPen(token("text-bright"));
    p.drawText(at, Qt::AlignCenter, button);
    hits_.append({ at, index, what });
}

void StreamGrid::paintTile(QPainter& p, const TileSlot& place) {
    const StreamView& s = tiles_[place.index];
    const qreal ratio = devicePixelRatioF();
    const bool big = place.kind == Kind::Big;
    const bool strip = place.kind == Kind::Strip;
    const bool away = s.paused || s.poppedOut;  // Nothing of it is shown here.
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
    const QImage main = frames_ && !away ? frames_->latest(who, mainKind(s)) : QImage();

    // A tile outside what this paint covers draws no pictures (its buttons are still noted, the painter clips the rest).
    const bool exposed = place.rect.intersects(exposed_);
    if (exposed) {
        shown_[place.index] = shownFor(s);
        if (big) paintedFps_ = fps_;
    }
    if (exposed && !main.isNull()) {
        const QSizeF fitted = QSizeF(main.size()).scaled(box.size(), Qt::KeepAspectRatio);
        const QRectF target(box.center().x() - fitted.width() / 2, box.center().y() - fitted.height() / 2,
                            fitted.width(), fitted.height());
        p.setRenderHint(QPainter::SmoothPixmapTransform, fitted.toSize() != main.size());
        p.drawImage(target, main);
    } else if (exposed && (!away || strip || box.height() < 120)) {
        const int size = strip ? 36 : 64;
        p.setOpacity(away ? 0.4 : 1.0);
        p.drawPixmap(QPointF(box.center().x() - size / 2.0, box.center().y() - size / 2.0), voicepaint::face(faceOf(s), size, ratio));
        p.setOpacity(1.0);
    }
    if (exposed && s.screen && s.camera && s.show == StreamShow::Both && !away && !strip && frames_) {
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
    small = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, small);
    QFont label = font();
    label = synapsys::theme::textFont(big ? synapsys::theme::Text::Meta : synapsys::theme::Text::FinePrint, label);
    const QString own = s.screen ? t("label.streamYourScreen") : t("label.streamYourCamera");
    const QString name = s.you ? own : (s.title.isEmpty() ? s.name : t("label.streamNameTitle").arg(s.name, s.title));

    // In the strip: who, in a corner, "paused" after them when it is.
    if (strip) {
        const QString who_ = s.you ? own : s.name;
        const QString text = s.paused ? t("label.streamNamePaused").arg(who_) : s.poppedOut ? t("label.streamNamePoppedOut").arg(who_) : who_;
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

    // Paused or in a window of its own: the words and a way back, where the picture was.
    if (box.height() >= 120) {
        if (s.poppedOut) notice(p, box, place.index, t("label.streamInOwnWindow"), t("button.streamBringBack"), Hit::BringBack);
        else if (s.paused) notice(p, box, place.index, t("label.streamPausedForYou"), t("button.streamResume"), Hit::Resume);
    }

    // A small tile shows LIVE alone; the rest would not fit it.
    if (box.width() < 220) {
        if (!callMode_) liveMark(p, QPointF(box.left() + 6, box.top() + 6));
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
    lf = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, lf);
    lf.setWeight(QFont::Bold);
    const int liveWidth = QFontMetrics(lf).horizontalAdvance(t("label.streamLive")) + 12;
    qreal right = box.right() - (big ? 10 : 8);
    if (!big && !callMode_) {
        const QString watching = QString::number(s.watching);
        const int ww = 12 + 12 + 4 + QFontMetrics(small).horizontalAdvance(watching);
        pill(p, QPointF(right - ww, box.top() + 8), watching, u"eye", small, ratio, glass());
        right -= ww + 4;
    }
    if (!callMode_) {
        liveMark(p, QPointF(right - liveWidth, box.top() + (big ? 14 : 9)));
        right -= liveWidth + 6;
    }
    if (s.screen && s.camera && (big || box.width() >= 480)) showSwitch(p, s, place.index, QPointF(right, box.top() + (big ? 10 : 8)));

    // Bottom: the stream's sound, what is received on the large tile, the menu's button; none on one's own tile.
    const qreal inset = big ? 10 : 8;
    qreal captionLeft = box.left() + 12;
    if (s.sound && !s.you) {
        const QRectF button(box.left() + inset, box.bottom() - 8 - kRoundButton, kRoundButton, kRoundButton);
        roundButton(p, button, s.soundMuted ? u"sound-off" : u"sound", ratio);
        hits_.append({ button, place.index, Hit::Sound });
        captionLeft = button.right() + 12;
    }
    if (big && !main.isNull()) {
        // The frame rate once a second of frames was counted; before that, nothing rather than "0 fps".
        const QString caption = fps_ > 0 ? t("label.streamCaption").arg(main.width()).arg(main.height()).arg(fps_).arg(s.quality)
                                         : t("label.streamCaptionSize").arg(main.width()).arg(main.height()).arg(s.quality);
        p.setFont(small);
        p.setPen(token("text-muted"));
        const int room = int(box.right() - captionLeft) - 48;
        p.drawText(QRectF(captionLeft, box.bottom() - 30, room, 22), Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetrics(small).elidedText(caption, Qt::ElideRight, room));
    }
    if (!s.you) {
        const QRectF button(box.right() - inset - kRoundButton, box.bottom() - 8 - kRoundButton, kRoundButton, kRoundButton);
        roundButton(p, button, u"more-vertical", ratio);
        hits_.append({ button, place.index, Hit::Options });
    }

    edge(p, box, s.speaking, radius);
}

void StreamGrid::showSwitch(QPainter& p, const StreamView& s, int index, const QPointF& topRight) {
    QFont f = font();
    f = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, f);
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
