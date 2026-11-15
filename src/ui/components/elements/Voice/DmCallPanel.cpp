#include "DmCallPanel.h"
#include "src/theme/Typography.h"

#include "CallComparePanel.h"
#include "StreamGrid.h"
#include "StreamPaint.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/theme/WallpaperSurface.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainterPath>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

using namespace streampaint;

namespace {
    // Board DMCallVoice: the panel's height with faces only, the faces, the gap between them.
    constexpr int kVoiceHeight = 340;

    // The least it gives way to on a low window (800x480 with the call's line in the left column, 17g-4b): the faces,
    // their names and the controls still whole.
    constexpr int kVoiceLeast = 260;
    constexpr int kFace = 96;
    constexpr int kFaceGap = 64;

    // Board CallCompare: the panel's width, the least the faces keep beside it, and the call's width
    // from which the compare pill says its words.
    constexpr int kComparePanel = 420;
    constexpr int kStageLeast = 260;
    constexpr int kCompareWords = 720;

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

    // Comparing safety words: the panel beside the faces, 12 px off (board CallCompare).
    auto* stageRow = new QHBoxLayout;
    stageRow->setSpacing(12);
    stageRow->addWidget(stage_, 1);
    compareScroll_ = new QScrollArea(this);
    compareScroll_->setObjectName(QStringLiteral("callCompareScroll"));
    compareScroll_->setFrameShape(QFrame::NoFrame);
    compareScroll_->setWidgetResizable(true);
    compareScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    comparePanel_ = new CallComparePanel(compareScroll_);
    compareScroll_->setWidget(comparePanel_);
    comparePanel_->installEventFilter(this);
    compareScroll_->hide();
    stageRow->addWidget(compareScroll_);
    column->addLayout(stageRow, 1);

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
    // Comparing safety words, before Leave: a pill with its words, an icon alone when the call is narrow.
    compare_ = new QToolButton(this);
    compare_->setObjectName(QStringLiteral("streamCompare"));
    compare_->setFixedHeight(kControl);
    compare_->setIconSize(QSize(20, 20));
    compare_->setIcon(synapsys::ui::themedIcon(u"shield"));
    compare_->setText(tc("button.compareSafetyWords"));
    compare_->setToolTip(tc("button.compareSafetyWords"));
    compare_->setAccessibleName(compare_->toolTip());
    compare_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    compare_->setCheckable(true);
    compare_->setCursor(Qt::PointingHandCursor);
    compare_->hide();
    connect(compare_, &QToolButton::clicked, this, &DmCallPanel::compareClicked);
    bar->addWidget(compare_);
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
    pictures_ = pictures;
    refit();

    // Pop out and full screen are for the other's pictures; theater for any.
    const bool theirs = std::any_of(tiles.cbegin(), tiles.cend(), [](const StreamView& v) { return !v.you; });
    popOut_->setVisible(theirs);
    fullScreen_->setVisible(theirs);
    theatre_->setVisible(pictures);
}

void DmCallPanel::setCompareAvailable(bool available) {
    compare_->setVisible(available);
    if (!available) showCompare(false);
}

void DmCallPanel::showCompare(bool shown) {
    compareScroll_->setVisible(shown);
    compare_->setChecked(shown);
    if (shown) comparePanel_->layout()->activate();
    refit();
}

bool DmCallPanel::comparing() const {
    return !compareScroll_->isHidden();
}

void DmCallPanel::resizeEvent(QResizeEvent* event) {
    QFrame::resizeEvent(event);
    refit();
}

void DmCallPanel::refit() {
    // The panel's words beside the faces where both fit; across the call alone, four to a row, where not.
    const int room = width() - 32;
    const bool comparing = !compareScroll_->isHidden();
    const bool narrow = comparing && room < kComparePanel + 12 + kStageLeast;
    stage_->setVisible(!narrow);
    comparePanel_->setColumns(narrow ? 4 : 2);
    if (narrow) {
        compareScroll_->setMinimumWidth(0);
        compareScroll_->setMaximumWidth(QWIDGETSIZE_MAX);
    } else {
        compareScroll_->setFixedWidth(kComparePanel);
    }
    compareScroll_->setSizePolicy(narrow ? QSizePolicy::Expanding : QSizePolicy::Fixed, QSizePolicy::Preferred);

    // The pill says its words where the row has room for them.
    compare_->setToolButtonStyle(width() >= kCompareWords ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
    compare_->setMinimumWidth(compare_->toolButtonStyle() == Qt::ToolButtonIconOnly ? kControl : 0);

    // Pictures take what the conversation leaves. Faces keep to the board's height, and grow to hold the
    // panel where the window has room; where it has none, the panel scrolls and the call gives way only so far.
    if (pictures_) {
        setMinimumHeight(260);
        setMaximumHeight(QWIDGETSIZE_MAX);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
        return;
    }
    const int panelWidth = narrow ? room : kComparePanel;
    const int panelHeight = comparing ? std::max(comparePanel_->layout()->totalHeightForWidth(panelWidth),
                                                 comparePanel_->minimumSizeHint().height()) : 0;
    // What is around the panel's row: the margins, the gap and the controls, as laid out once shown.
    const int around = comparing && compareScroll_->height() > 0 && height() > compareScroll_->height()
        ? height() - compareScroll_->height() : 16 + 12 + 14 + kControl;
    const int wanted = std::max(kVoiceHeight, comparing ? panelHeight + around : 0);

    // The board's height where the window has it; on a low one it gives way down to kVoiceLeast, never more.
    setMinimumHeight(kVoiceLeast);
    setMaximumHeight(wanted);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    wantedHeight_ = wanted;
    updateGeometry();
}

bool DmCallPanel::eventFilter(QObject* watched, QEvent* event) {
    // The panel's words wrapped anew, or its fonts settled once shown: the height to hold it again.
    if (watched == comparePanel_ && (event->type() == QEvent::LayoutRequest || event->type() == QEvent::Polish))
        QMetaObject::invokeMethod(this, &DmCallPanel::refit, Qt::QueuedConnection);
    return QFrame::eventFilter(watched, event);
}

QSize DmCallPanel::sizeHint() const {
    return QSize(QFrame::sizeHint().width(), pictures_ ? QFrame::sizeHint().height() : wantedHeight_);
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
