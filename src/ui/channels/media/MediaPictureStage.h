/** @file MediaPictureStage.h @brief One picture, shown whole in the room it has, on the stage's dark ground: MediaView's viewer; included by MediaView.cpp alone. */

#pragma once

#include "MediaViewParts.h"

class MediaPictureStage : public QWidget {
    Q_OBJECT
public:
    explicit MediaPictureStage(QWidget* parent) : QWidget(parent) {
        setMinimumHeight(kStageMinimum);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

        QObject::connect(&AttachmentImages::instance(), &AttachmentImages::changed, this, [this](const QString& id) {
            if (id == picture_.id) update();
        });
    }

    void setPicture(const Attachment& picture) {
        picture_ = picture;
        update();
    }

    /** @brief A play mark over the picture, for a video's poster or a sound's cover. */
    void setPlayMark(bool on) { playMark_ = on; update(); }

    /** @brief The glyph shown with no picture: a picture's, or a sound's. */
    void setGlyph(const QString& icon) { glyph_ = icon; update(); }

    /** @brief With no picture, its gradient instead of the glyph: a sound's own, by its file. */
    void setGradientSeed(const QString& seed) { seed_ = seed; update(); }

    /** @brief A sound's stage: whether it is the one in the dock, and whether it plays, for its glyph and its mark. */
    void setSoundState(bool current, bool playing) {
        current_ = current;
        playing_ = playing;
        update();
    }

signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent*) override {
        // With reduce motion on, the picture moves while the pointer is over it.
        const synapsys::theme::DisplayPrefs::Play play(underMouse());

        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);

        QPainterPath ground;
        ground.addRoundedRect(QRectF(rect()), 8, 8);
        p.fillPath(ground, token("bg-base"));
        p.setClipPath(ground);

        // The picture whole, in the middle; a glyph while it comes, or if it cannot.
        bool drawn = false;
        if (!picture_.id.isEmpty()) {
            const QSize shown = pictureSize(picture_, size(), false);
            const auto frame = AttachmentImages::instance().frameFor(picture_, shown, false);
            if (frame.state == AttachmentImages::State::Ready && !frame.pixmap.isNull()) {
                const QRect at(QPoint((width() - shown.width()) / 2, (height() - shown.height()) / 2), shown);
                p.drawPixmap(at, frame.pixmap);
                drawn = true;
            }
        }

        // No picture: its gradient, as a square cover would be.
        if (!drawn && !seed_.isEmpty()) {
            const int side = std::min(width(), height());
            const QRectF square((width() - side) / 2.0, (height() - side) / 2.0, side, side);
            QPainterPath round;
            round.addRoundedRect(square, 8, 8);
            p.save();
            p.setClipPath(round, Qt::IntersectClip);
            synapsys::ui::cover::paint(p, square, seed_);
            p.restore();
            drawn = true;
        }

        const bool sound = glyph_ != kPictureIcon;
        if (!drawn && (!playMark_ || sound)) {
            // A sound's glyph lights up while it is the one in the dock.
            const int glyph = sound ? 64 : 40;
            const int lift = playMark_ ? 84 : 0;
            p.drawPixmap(QRect((width() - glyph) / 2, (height() - glyph) / 2 - lift, glyph, glyph),
                         synapsys::ui::tintedIcon(glyph_, glyph, token(sound && current_ ? "accent" : "text-faint")));
        }

        // A video's: the board's play mark, on a dark disc where there is a poster under it.
        // A sound's: always on a disc, and its pause mark while it plays.
        if (playMark_) {
            const int disc = 76;
            const QRectF circle((width() - disc) / 2.0, (height() - disc) / 2.0, disc, disc);
            const bool pointed = underMouse();
            if (drawn || sound) {
                QColor shade = token(sound && !drawn ? (pointed ? "hover-surface" : "bg-elevated") : "bg-base");
                if (drawn) shade.setAlpha(170);
                p.setPen(sound && !drawn ? QPen(token(pointed ? "border-hover" : "border"), 1) : QPen(Qt::NoPen));
                p.setBrush(shade);
                p.drawEllipse(circle);
            }

            const bool pause = sound && playing_;
            const int glyph = sound ? 40 : 56;
            p.drawPixmap(QRect((width() - glyph) / 2 + (pause ? 0 : glyph / 18), (height() - glyph) / 2, glyph, glyph),
                         synapsys::ui::tintedIcon(pause ? kPauseIcon : kPlayIcon, glyph,
                                                       token(drawn || sound ? "text-bright" : "text-faint")));
        }
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint())) {
            // Later: what it does may take this widget away.
            QMetaObject::invokeMethod(this, [this] { emit clicked(); }, Qt::QueuedConnection);
        }
    }

    void enterEvent(QEnterEvent*) override {
        setCursor(Qt::PointingHandCursor);
        update();
    }
    void leaveEvent(QEvent*) override { update(); }

private:
    Attachment picture_;
    bool playMark_ = false;
    QString glyph_ = kPictureIcon;
    QString seed_;
    bool current_ = false;
    bool playing_ = false;
};
