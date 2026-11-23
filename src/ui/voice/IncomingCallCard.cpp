#include "IncomingCallCard.h"

#include "VoicePainting.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>

namespace {
    // Board DMCallIncoming.
    constexpr int kWidth = 320;
    constexpr int kFace = 80;
    constexpr int kButton = 52;
    constexpr int kMargin = 24;

    QColor token(const char* name) {
        return synapsys::theme::ThemeColors::instance().color(QString::fromLatin1(name));
    }
}

IncomingCallCard::IncomingCallCard(QWidget* window) : QFrame(window), window_(window) {
    setObjectName(QStringLiteral("incomingCall"));
    setFixedWidth(kWidth);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(20, 20, 20, 16);
    column->setSpacing(10);
    column->setAlignment(Qt::AlignHCenter);

    face_ = new QLabel(this);
    face_->setFixedSize(kFace + 16, kFace + 16);
    face_->setAlignment(Qt::AlignCenter);
    column->addWidget(face_, 0, Qt::AlignHCenter);
    name_ = synapsys::ui::plainLabel(new QLabel(this));
    name_->setObjectName(QStringLiteral("incomingCallName"));
    name_->setAlignment(Qt::AlignHCenter);
    column->addWidget(name_);
    kind_ = new QLabel(this);
    kind_->setObjectName(QStringLiteral("incomingCallKind"));
    kind_->setAlignment(Qt::AlignHCenter);
    column->addWidget(kind_);
    note_ = synapsys::ui::plainLabel(new QLabel(this));
    note_->setObjectName(QStringLiteral("incomingCallNote"));
    note_->setAlignment(Qt::AlignHCenter);
    note_->setWordWrap(true);
    column->addWidget(note_);

    // Decline, Accept with camera, Accept, each with its word under it.
    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(14);
    auto* captions = new QHBoxLayout;
    captions->setSpacing(14);
    auto add = [&](QStringView icon, const char* objectName, const char* word, auto onClick) {
        auto* b = new QToolButton(this);
        b->setObjectName(QString::fromLatin1(objectName));
        b->setFixedSize(kButton, kButton);
        b->setIconSize(QSize(24, 24));
        b->setIcon(synapsys::ui::tintedIcon(icon, QStringLiteral("selected-text")));
        b->setToolTip(tr(word));
        b->setAccessibleName(tr(word));
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QToolButton::clicked, this, onClick);
        buttons->addWidget(b);
        auto* caption = new QLabel(tr(word), this);
        caption->setObjectName(QStringLiteral("incomingCallCaption"));
        caption->setFixedWidth(kButton + 8);
        caption->setAlignment(Qt::AlignHCenter);
        captions->addWidget(caption);
    };
    add(u"hangup", "incomingDecline", "button.callDecline", [this] { emit declined(); });
    add(u"camera", "incomingCamera", "button.callAcceptCamera", [this] { emit accepted(true); });
    add(u"phone", "incomingAccept", "button.callAccept", [this] { emit accepted(false); });
    column->addSpacing(4);
    column->addLayout(buttons);
    column->addLayout(captions);

    window_->installEventFilter(this);
    hide();
}

void IncomingCallCard::setCall(const CallFace& caller, bool video, const QString& note) {
    video_ = video;

    // Their face, ringed in green while it rings.
    const qreal ratio = devicePixelRatioF();
    QPixmap pm(QSize(kFace + 16, kFace + 16) * ratio);
    pm.setDevicePixelRatio(ratio);
    pm.fill(Qt::transparent);
    {
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.drawPixmap(QPointF(8, 8), voicepaint::face(caller, kFace, ratio));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(token("status-online"), 3));
        p.drawEllipse(QRectF(8, 8, kFace, kFace).adjusted(-5, -5, 5, 5));
    }
    face_->setPixmap(pm);
    name_->setText(caller.name);
    note_->setText(note);
    note_->setVisible(!note.isEmpty());
    setRingingFor(0);
    adjustSize();
    place();
    raise();
}

void IncomingCallCard::setRingingFor(int seconds) {
    const QString kind = video_ ? tr("label.callIncomingVideo") : tr("label.callIncomingVoice");
    kind_->setText(tr("label.callIncomingFor").arg(kind).arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0')));
}

bool IncomingCallCard::eventFilter(QObject* watched, QEvent* event) {
    if (watched == window_ && event->type() == QEvent::Resize) place();
    return QFrame::eventFilter(watched, event);
}

void IncomingCallCard::place() {
    move(window_->width() - width() - kMargin, window_->height() - height() - kMargin);
}
