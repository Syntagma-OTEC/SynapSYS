#include "RoomSharePanel.h"

#include "StreamGrid.h"
#include "VoicePainting.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QToolTip>
#include <QVBoxLayout>

namespace {
    // Board VSWatch: 24 px faces 6 px apart, the speaking ring around them.
    constexpr int kFace = 24;
    constexpr int kFaceGap = 6;
    constexpr int kHeaderHeight = 30;
}

// --- The room's faces, at the header's right ---------------------------------------

class RoomSharePanel::Faces : public QWidget {
public:
    explicit Faces(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("roomShareFaces"));
        setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        setFixedHeight(kHeaderHeight);
    }

    void setFaces(const QVector<VoiceFace>& faces) {
        faces_ = faces;
        updateGeometry();
        update();
    }

    void setSpeaking(const QSet<quint64>& ids) {
        bool changed = false;
        for (VoiceFace& f : faces_) {
            const bool now = ids.contains(f.userId);
            changed = changed || now != f.speaking;
            f.speaking = now;
        }
        if (changed) update();
    }

    QSize sizeHint() const override {
        const int n = int(faces_.size());
        return QSize(n > 0 ? n * kFace + (n - 1) * kFaceGap + 4 : 0, kHeaderHeight);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal ratio = devicePixelRatioF();

        // From the right, so whatever does not fit goes at the left, after the room's name.
        int x = width() - 2 - kFace;
        for (int i = int(faces_.size()) - 1; i >= 0 && x >= 2; --i) {
            const QRectF rect(x, (height() - kFace) / 2.0, kFace, kFace);
            p.drawPixmap(rect.topLeft(), voicepaint::face(faces_[i], kFace, ratio));
            if (faces_[i].speaking) voicepaint::speakingRing(p, rect);
            x -= kFace + kFaceGap;
        }
    }

    bool event(QEvent* e) override {
        // Each face's name as its tooltip, as plain text.
        if (e->type() == QEvent::ToolTip) {
            const auto* help = static_cast<QHelpEvent*>(e);
            int x = width() - 2 - kFace;
            for (int i = int(faces_.size()) - 1; i >= 0; --i, x -= kFace + kFaceGap) {
                if (help->pos().x() < x || help->pos().x() >= x + kFace) continue;
                QToolTip::showText(help->globalPos(), synapsys::ui::plainToolTip(faces_[i].name), this);
                return true;
            }
            QToolTip::hideText();
            return true;
        }
        return QWidget::event(e);
    }

private:
    QVector<VoiceFace> faces_;
};

// --- The panel ------------------------------------------------------------------

RoomSharePanel::RoomSharePanel(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("roomShare"));
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(12, 10, 12, 12);
    column->setSpacing(8);

    // Back to rooms, the room and its facts, its faces.
    auto* head = new QWidget(this);
    head->setObjectName(QStringLiteral("roomShareHeader"));
    auto* row = new QHBoxLayout(head);
    row->setContentsMargins(4, 0, 0, 0);
    row->setSpacing(10);
    back_ = new QPushButton(head);
    back_->setObjectName(QStringLiteral("roomShareBack"));
    back_->setProperty("class", "secondary");
    back_->setIcon(synapsys::ui::tintedIcon(u"chevron-left", QStringLiteral("text-primary")));
    back_->setCursor(Qt::PointingHandCursor);
    connect(back_, &QPushButton::clicked, this, &RoomSharePanel::backClicked);
    row->addWidget(back_);

    QFont caps = font();
    caps = synapsys::theme::textFont(synapsys::theme::Text::Label, caps);
    caps.setWeight(QFont::DemiBold);
    caps.setLetterSpacing(QFont::PercentageSpacing, 104);
    room_ = new ElidedLabel(head);
    room_->setObjectName(QStringLiteral("roomShareRoom"));
    room_->setFont(caps);
    row->addWidget(room_, 0);
    facts_ = synapsys::ui::plainLabel(new QLabel(head));
    facts_->setObjectName(QStringLiteral("roomShareFacts"));
    facts_->setFont(synapsys::theme::textFont(synapsys::theme::Text::Label, font()));
    row->addWidget(facts_, 1);
    faces_ = new Faces(head);
    row->addWidget(faces_);
    column->addWidget(head);

    grid_ = new StreamGrid(this);
    grid_->setCallMode(true);
    column->addWidget(grid_, 1);

    retranslate();
}

void RoomSharePanel::retranslate() {
    back_->setText(tr("button.roomShareBack"));
}

void RoomSharePanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QFrame::changeEvent(event);
}

void RoomSharePanel::setFrames(synapsys::voice::VideoFrames* frames) {
    grid_->setFrames(frames);
}

void RoomSharePanel::setRoom(const QString& roomName, const QString& facts, const QVector<VoiceFace>& faces) {
    // The name takes what the facts and faces leave it, cut short with an ellipsis.
    room_->setFullText(roomName.toUpper());
    room_->setToolTip(synapsys::ui::plainToolTip(roomName));
    facts_->setText(facts);
    faces_->setFaces(faces);
}

void RoomSharePanel::setTile(const StreamView& tile) {
    grid_->setTiles(tile.userId != 0 ? QVector<StreamView>{ tile } : QVector<StreamView>());
    grid_->setLayout(StreamPanel::Layout::Focus, tile.userId);
}

void RoomSharePanel::setSpeaking(const QSet<quint64>& userIds) {
    faces_->setSpeaking(userIds);
    grid_->setSpeaking(userIds);
}
