#include "DmCallPanel.h"
#include "src/theme/Typography.h"

#include "StreamGrid.h"
#include "StreamPaint.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/theme/WallpaperSurface.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainterPath>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

using namespace streampaint;

namespace {
    // Board DMCallVoice: the panel's height with faces only, the faces, the gap between them.
    constexpr int kVoiceHeight = 340;
    constexpr int kFace = 96;
    constexpr int kFaceGap = 64;

    QString tc(const char* key) {
        return QCoreApplication::translate("DmCallPanel", key);
    }
}

// --- The two faces --------------------------------------------------------------------

class CallFaces : public QWidget {
public:
    explicit CallFaces(QWidget* parent) : QWidget(parent) { setObjectName(QStringLiteral("dmCallFaces")); }

    void set(const VoiceFace& me, const VoiceFace& peer, bool waiting, const QString& peerNote) {
        me_ = me;
        peer_ = peer;
        waiting_ = waiting;
        peerNote_ = peerNote;
        update();
    }

    void setSpeaking(const QSet<quint64>& ids) {
        me_.speaking = ids.contains(me_.userId);
        peer_.speaking = ids.contains(peer_.userId);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()), 8, 8);
        p.fillPath(clip, token("bg-base"));
        const qreal ratio = devicePixelRatioF();

        QFont name = font();
        name = synapsys::theme::textFont(synapsys::theme::Text::Body, name);
        QFont note = font();
        note = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, note);
        const int block = kFace + 10 + 20 + 18;
        const int top = (height() - block) / 2;
        const int left = width() / 2 - kFace - kFaceGap / 2;
        auto one = [&](const VoiceFace& f, int x, bool dim, const QString& sub) {
            p.setOpacity(dim ? 0.45 : 1.0);
            const QRectF at(x, top, kFace, kFace);
            p.drawPixmap(at.topLeft(), voicepaint::face(f, kFace, ratio));
            if (f.speaking) {
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(token("status-online"), 3));
                p.drawEllipse(at.adjusted(-5, -5, 5, 5));
            }
            p.setFont(name);
            p.setPen(token("text-primary"));
            const QRectF nameBox(x - 60, top + kFace + 10, kFace + 120, 20);
            p.drawText(nameBox, Qt::AlignCenter, QFontMetrics(name).elidedText(f.name, Qt::ElideRight, int(nameBox.width())));
            p.setFont(note);
            p.setPen(token("text-muted"));
            p.drawText(QRectF(x - 60, top + kFace + 30, kFace + 120, 18), Qt::AlignCenter, sub);
            p.setOpacity(1.0);
        };
        one(me_, left, false, tc("label.callYou"));
        one(peer_, left + kFace + kFaceGap, waiting_, peerNote_);
    }

private:
    VoiceFace me_;
    VoiceFace peer_;
    bool waiting_ = false;
    QString peerNote_;
};

// --- The panel ------------------------------------------------------------------------

DmCallPanel::DmCallPanel(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("dmCallPanel"));
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(16, 16, 16, 12);
    column->setSpacing(14);

    stage_ = new QStackedWidget(this);
    stage_->setObjectName(QStringLiteral("dmCallStage"));
    faces_ = new CallFaces(stage_);
    grid_ = new StreamGrid(stage_);
    grid_->setCallMode(true);
    stage_->addWidget(faces_);
    stage_->addWidget(grid_);
    column->addWidget(stage_, 1);

    // How it stands, the round controls, and the extras.
    auto* bar = new QHBoxLayout;
    bar->setSpacing(10);
    // The status and the extras share what the controls leave, equally, so the controls stay centred;
    // narrow, the status gives way.
    status_ = new ElidedLabel(this);
    status_->setObjectName(QStringLiteral("dmCallStatus"));
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    bar->addWidget(status_, 1);
    auto control = [&](QStringView icon, const char* tip, auto signal) {
        auto* b = new QToolButton(this);
        b->setObjectName(QStringLiteral("streamControl"));
        b->setFixedSize(kControl, kControl);
        b->setIconSize(QSize(kControlIcon, kControlIcon));
        b->setIcon(synapsys::ui::themedIcon(icon));
        b->setToolTip(t(tip));
        b->setAccessibleName(t(tip));
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QToolButton::clicked, this, signal);
        bar->addWidget(b);
        return b;
    };
    share_ = control(u"screen-share", "tooltip.streamShareScreen", &DmCallPanel::shareScreenClicked);
    camera_ = control(u"camera-off", "tooltip.streamCamera", &DmCallPanel::cameraClicked);
    mic_ = control(u"mic", "tooltip.streamMicrophone", &DmCallPanel::microphoneClicked);
    deafen_ = control(u"headphones", "tooltip.streamDeafen", &DmCallPanel::deafenClicked);
    end_ = control(u"hangup", "tooltip.streamLeave", &DmCallPanel::endClicked);
    end_->setProperty("danger", true);
    end_->setIcon(synapsys::ui::tintedIcon(u"hangup", QStringLiteral("selected-text")));

    auto* extrasBox = new QWidget(this);
    extrasBox->setObjectName(QStringLiteral("dmCallExtras"));
    extrasBox->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    extrasBox->setMinimumWidth(36);
    auto* extras = new QHBoxLayout(extrasBox);
    extras->setContentsMargins(0, 0, 0, 0);
    extras->setSpacing(2);
    extras->addStretch(1);
    auto extra = [&](QStringView icon, const char* tip, auto signal) {
        auto* b = new QToolButton(extrasBox);
        b->setObjectName(QStringLiteral("streamExtra"));
        b->setFixedSize(36, 36);
        b->setIconSize(QSize(20, 20));
        b->setIcon(synapsys::ui::themedIcon(icon));
        b->setToolTip(t(tip));
        b->setAccessibleName(t(tip));
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QToolButton::clicked, this, signal);
        extras->addWidget(b);
        return b;
    };
    popOut_ = extra(u"pop-out", "tooltip.streamPopOut", &DmCallPanel::popOutClicked);
    theatre_ = extra(u"theatre", "tooltip.streamTheatre", &DmCallPanel::theatreClicked);
    fullScreen_ = extra(u"fullscreen", "tooltip.streamFullScreen", &DmCallPanel::fullScreenClicked);
    extra(u"gear", "tooltip.streamSettings", &DmCallPanel::settingsClicked);
    bar->addWidget(extrasBox, 1);
    column->addLayout(bar);

    setTiles({}, 0);
}

void DmCallPanel::setFrames(synapsys::voice::VideoFrames* frames) {
    grid_->setFrames(frames);
}

void DmCallPanel::setPeople(const VoiceFace& me, const VoiceFace& peer, bool peerWaiting, const QString& peerNote,
                            const QString& status) {
    faces_->set(me, peer, peerWaiting, peerNote);
    status_->setFullText(status);
}

void DmCallPanel::setTiles(const QVector<StreamView>& tiles, quint64 focused) {
    grid_->setTiles(tiles);
    grid_->setLayout(StreamPanel::Layout::Focus, focused);
    const bool pictures = !tiles.isEmpty();
    stage_->setCurrentIndex(pictures ? 1 : 0);

    // Faces keep to the board's height; pictures take what the conversation leaves.
    if (pictures) {
        setMinimumHeight(260);
        setMaximumHeight(QWIDGETSIZE_MAX);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    } else {
        setFixedHeight(kVoiceHeight);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    }

    // Pop out and full screen are for the other's pictures; theater for any.
    const bool theirs = std::any_of(tiles.cbegin(), tiles.cend(), [](const StreamView& v) { return !v.you; });
    popOut_->setVisible(theirs);
    fullScreen_->setVisible(theirs);
    theatre_->setVisible(pictures);
}

bool DmCallPanel::showsTiles() const {
    return stage_->currentIndex() == 1;
}

void DmCallPanel::setControls(const StreamPanel::Controls& c, bool ringing) {
    auto set = [](QToolButton* b, bool on, QStringView icon, bool enabled) {
        b->setProperty("on", on);
        b->setIcon(on ? synapsys::ui::tintedIcon(icon, QStringLiteral("bg-base")) : synapsys::ui::themedIcon(icon));
        b->setEnabled(enabled);
        b->style()->unpolish(b);
        b->style()->polish(b);
    };
    set(share_, c.sharing, u"screen-share", !ringing);
    set(camera_, c.camera, c.camera ? u"camera" : u"camera-off", !ringing);
    set(mic_, false, c.muted || c.deafened ? u"mic-off" : u"mic", true);
    set(deafen_, c.deafened, c.deafened ? u"headphones-off" : u"headphones", true);
    end_->setToolTip(ringing ? tc("tooltip.callCancel") : tc("tooltip.callEnd"));
    end_->setAccessibleName(end_->toolTip());
    theatre_->setProperty("on", c.theatre);
    theatre_->style()->unpolish(theatre_);
    theatre_->style()->polish(theatre_);
}

void DmCallPanel::setSpeaking(const QSet<quint64>& userIds) {
    faces_->setSpeaking(userIds);
    grid_->setSpeaking(userIds);
}
