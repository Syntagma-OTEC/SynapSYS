#include "VoiceConnectedPanel.h"
#include "src/theme/Typography.h"

#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"

#include <QEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QToolButton>

using synapsys::theme::DisplayPrefs;

namespace {
    // Board Sidebar: padding 8px 8px 8px 12px, a 30 px Leave button.
    constexpr int kHeight = 48;
    constexpr int kLeft = 12;
    constexpr int kRight = 8;
    constexpr int kLeave = 30;
    constexpr int kLeaveIcon = 20;
    constexpr int kLock = 18;
    constexpr int kShareIcon = 18;
    constexpr int kGap = 4;  // Between Share screen and Leave: the column is narrow.

    QColor token(const char* name) {
        return synapsys::theme::ThemeColors::instance().color(QString::fromLatin1(name));
    }
}

VoiceConnectedPanel::VoiceConnectedPanel(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("voiceConnected"));
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    setCursor(Qt::PointingHandCursor);

    leave_ = new QToolButton(this);
    leave_->setObjectName(QStringLiteral("voiceLeave"));
    leave_->setFixedSize(kLeave, kLeave);
    leave_->setIcon(synapsys::ui::tintedIcon(u"hangup", QStringLiteral("danger")));
    leave_->setIconSize(QSize(kLeaveIcon, kLeaveIcon));
    leave_->setCursor(Qt::PointingHandCursor);
    connect(leave_, &QToolButton::clicked, this, &VoiceConnectedPanel::leaveRequested);

    share_ = new QToolButton(this);
    share_->setObjectName(QStringLiteral("voiceShare"));
    share_->setFixedSize(kLeave, kLeave);
    share_->setIconSize(QSize(kShareIcon, kShareIcon));
    share_->setCursor(Qt::PointingHandCursor);
    share_->hide();
    connect(share_, &QToolButton::clicked, this, &VoiceConnectedPanel::shareRequested);

    retranslate();
}

void VoiceConnectedPanel::retranslate() {
    leave_->setToolTip(tr("tooltip.voiceLeave"));
    leave_->setAccessibleName(tr("tooltip.voiceLeave"));
    const QString shareName = sharing_ ? tr("tooltip.roomShareStop") : tr("tooltip.roomShareStart");
    share_->setToolTip(shareTip_.isEmpty() ? shareName : synapsys::ui::plainToolTip(shareTip_));  // It may hold a name.
    share_->setAccessibleName(shareName);
    update();
}

void VoiceConnectedPanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QFrame::changeEvent(event);
}

void VoiceConnectedPanel::setCall(Status status, const QString& where, int roundTripMs) {
    status_ = status;
    where_ = where;
    roundTripMs_ = roundTripMs;
    update();
}

void VoiceConnectedPanel::setTitle(const QString& title) {
    if (title == title_) return;
    title_ = title;
    update();
}

void VoiceConnectedPanel::setShare(bool shown, bool sharing, bool enabled, const QString& tip) {
    sharing_ = sharing;
    shareTip_ = tip;
    share_->setIcon(synapsys::ui::tintedIcon(sharing ? u"screen-stop" : u"screen-share",
                                             sharing ? QStringLiteral("bg-base") : QStringLiteral("text-primary")));
    if (share_->property("sharing").toBool() != sharing) {
        share_->setProperty("sharing", sharing);
        share_->style()->unpolish(share_);
        share_->style()->polish(share_);
    }
    share_->setEnabled(enabled);
    if (share_->isVisible() != shown) {
        share_->setVisible(shown);
        layoutButtons();
    }
    retranslate();
}

void VoiceConnectedPanel::layoutButtons() {
    leave_->move(width() - kRight - kLeave, (height() - kLeave) / 2);
    share_->move(leave_->x() - kGap - kLeave, leave_->y());
    update();
}

QSize VoiceConnectedPanel::sizeHint() const {
    return QSize(200, kHeight);
}

void VoiceConnectedPanel::resizeEvent(QResizeEvent* event) {
    layoutButtons();
    QFrame::resizeEvent(event);
}

void VoiceConnectedPanel::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint())) emit openRequested();
    QFrame::mouseReleaseEvent(event);
}

void VoiceConnectedPanel::paintEvent(QPaintEvent* event) {
    QFrame::paintEvent(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal ratio = devicePixelRatioF();

    // Green when the call carries, quiet while it gets there.
    const bool up = status_ == Status::Connected;
    const QColor tone = up ? token("status-online") : token("status-idle");
    int x = kLeft;
    p.drawPixmap(QPointF(x, (height() - 16) / 2.0), synapsys::ui::iconPixmap(u"signal", 16, tone, ratio));
    x += 16 + 8;

    // The lock, then Leave, at the right. With Share screen beside Leave the column has no room for
    // the lock as well; the rooms' header says the call is encrypted there.
    int room = 0;
    if (share_->isVisible()) {
        room = std::max(0, share_->x() - 6 - x);
    } else {
        const int lockX = width() - kRight - kLeave - 8 - kLock;
        p.drawPixmap(QPointF(lockX, (height() - kLock) / 2.0), synapsys::ui::iconPixmap(u"lock", kLock, token("text-muted"), ratio));
        room = std::max(0, lockX - 8 - x);
    }

    QFont title = font();
    title = synapsys::theme::textFont(synapsys::theme::Text::Body, title);
    title.setWeight(QFont::DemiBold);
    QFont line = font();
    line = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, line);
    const QFontMetrics titleMetrics(title), lineMetrics(line);
    const int top = (height() - titleMetrics.height() - lineMetrics.height()) / 2;

    const QString words = !title_.isEmpty() ? title_
                        : status_ == Status::Connected ? tr("label.voiceConnected")
                        : status_ == Status::Reconnecting ? tr("label.voiceReconnecting") : tr("label.voiceConnecting");
    p.setFont(title);
    p.setPen(tone);
    p.drawText(QRect(x, top, room, titleMetrics.height()), Qt::AlignLeft | Qt::AlignVCenter,
               titleMetrics.elidedText(words, Qt::ElideRight, room));

    const QString where = roundTripMs_ >= 0 && up ? tr("label.voiceWherePing").arg(where_, QString::number(roundTripMs_)) : where_;
    p.setFont(line);
    p.setPen(token("text-muted"));
    p.drawText(QRect(x, top + titleMetrics.height(), room, lineMetrics.height()), Qt::AlignLeft | Qt::AlignVCenter,
               lineMetrics.elidedText(where, Qt::ElideRight, room));
}
