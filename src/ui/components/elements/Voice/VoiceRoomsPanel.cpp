#include "VoiceRoomsPanel.h"

#include "VoicePainting.h"

#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Icons.h"

#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

using synapsys::theme::DisplayPrefs;

namespace {
    // Board VCRooms.
    constexpr int kHeaderHeight = 28;
    constexpr int kRoomHeight = 32;
    constexpr int kPersonHeight = 30;
    constexpr int kPersonIndent = 50;
    constexpr int kFace = 22;
    constexpr int kStateIcon = 15;

    QColor token(const char* name) {
        return synapsys::theme::ThemeColors::instance().color(QString::fromLatin1(name));
    }

    QColor surface(const char* name) {
        return synapsys::theme::ThemeColors::instance().surface(QString::fromLatin1(name));
    }

    /** @brief The panel's words; its painted parts are not QObjects of their own. */
    QString t(const char* key, int n = -1) {
        return QCoreApplication::translate("VoiceRoomsPanel", key, nullptr, n);
    }
}

// --- The header: ROOMS, how many, and the lock -------------------------------

namespace {
    class Header : public QWidget {
    public:
        explicit Header(QWidget* parent) : QWidget(parent) {
            setObjectName(QStringLiteral("voiceRoomsHeader"));
            setFixedHeight(kHeaderHeight);
        }

        void setFacts(int people, int kbps) {
            people_ = people;
            kbps_ = kbps;
            update();
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            const qreal ratio = devicePixelRatioF();

            // The pill at the right: encrypted, and at what quality.
            QFont small = font();
            small.setPixelSize(DisplayPrefs::textPx(11));
            const QString lockText = t("label.voiceEncryptedKbps").arg(kbps_);
            const int pillWidth = QFontMetrics(small).horizontalAdvance(lockText) + 16 + 12 + 6;
            const QRectF pill(width() - 4 - pillWidth, (height() - 22) / 2.0, pillWidth, 22);
            p.setPen(QPen(token("border"), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(pill.adjusted(0.5, 0.5, -0.5, -0.5), 11, 11);
            p.drawPixmap(QPointF(pill.left() + 8, pill.center().y() - 6), synapsys::ui::iconPixmap(u"lock", 12, token("text-muted"), ratio));
            p.setFont(small);
            p.setPen(token("text-muted"));
            p.drawText(pill.adjusted(8 + 12 + 6, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, lockText);

            // ROOMS, then how many are in voice and how to move.
            QFont caps = font();
            caps.setPixelSize(DisplayPrefs::textPx(12));
            caps.setWeight(QFont::DemiBold);
            caps.setLetterSpacing(QFont::PercentageSpacing, 104);
            const QString title = t("label.voiceRooms");
            const QFontMetrics capsMetrics(caps);
            p.setFont(caps);
            p.setPen(token("text-muted"));
            const QRect titleRect(4, 0, capsMetrics.horizontalAdvance(title), height());
            p.drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft, title);

            QFont note = font();
            note.setPixelSize(DisplayPrefs::textPx(12));
            p.setFont(note);
            p.setPen(token("text-faint"));
            const QString rest = QStringLiteral(" · ") + t("label.voiceInVoice").arg(people_) + QStringLiteral(" · ")
                               + t("label.voiceDoubleClickHint");
            const int room = int(pill.left()) - 10 - titleRect.right();
            p.drawText(QRect(titleRect.right() + 1, 0, std::max(0, room), height()), Qt::AlignVCenter | Qt::AlignLeft,
                       QFontMetrics(note).elidedText(rest, Qt::ElideRight, std::max(0, room)));
        }

    private:
        int people_ = 0;
        int kbps_ = 96;
    };
}

// --- The list: rooms and people -----------------------------------------------

class VoiceRoomsPanel::List : public QWidget {
public:
    explicit List(VoiceRoomsPanel* panel) : QWidget(panel), panel_(panel) {
        setMouseTracking(true);
        setAttribute(Qt::WA_Hover, true);
    }

    void setCall(const QVector<VoiceFace>& people, bool here, bool joinable) {
        people_ = people;
        here_ = here;
        joinable_ = joinable;
        setFixedHeight(contentHeight());
        update();
    }

    void setSpeaking(const QSet<quint64>& ids) {
        for (VoiceFace& f : people_) f.speaking = ids.contains(f.userId);
        update();
    }

    int contentHeight() const { return kRoomHeight + int(people_.size()) * kPersonHeight + 4; }

    /** @brief Where the Join button goes: the lobby row's right end, before the count. */
    QRect joinSlot() const { return QRect(width() - 8 - 40 - 8 - 72, 0, 72, kRoomHeight); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal ratio = devicePixelRatioF();

        // The lobby, lit as the place one is.
        const QRectF room(0.5, 0.5, width() - 1, kRoomHeight - 1);
        if (here_) {
            QColor fill = token("accent");
            fill.setAlphaF(0.22);
            p.setBrush(fill);
            p.setPen(QPen(token("accent"), 1));
            p.drawRoundedRect(room, 6, 6);
        } else if (hoveredRow_ == 0) {
            p.setPen(Qt::NoPen);
            p.setBrush(surface("hover-surface"));
            p.drawRoundedRect(room, 6, 6);
        }

        int x = 4;
        p.drawPixmap(QPointF(x, (kRoomHeight - 14) / 2.0), synapsys::ui::iconPixmap(u"chevron-down", 14, token("text-muted"), ratio));
        x += 14 + 8;
        const QColor glyph = here_ ? token("text-bright") : token("text-muted");
        p.drawPixmap(QPointF(x, (kRoomHeight - 16) / 2.0), synapsys::ui::iconPixmap(u"channel-types/voice", 16, glyph, ratio));
        x += 16 + 8;

        QFont name = font();
        name.setPixelSize(DisplayPrefs::textPx(14));
        name.setWeight(here_ ? QFont::DemiBold : QFont::Medium);
        p.setFont(name);
        p.setPen(token("text-bright"));
        const QString lobby = t("label.voiceLobby");
        const int nameWidth = QFontMetrics(name).horizontalAdvance(lobby);
        p.drawText(QRect(x, 0, nameWidth + 2, kRoomHeight), Qt::AlignVCenter | Qt::AlignLeft, lobby);
        x += nameWidth + 8;

        if (here_) {
            QFont note = font();
            note.setPixelSize(DisplayPrefs::textPx(12));
            p.setFont(note);
            p.setPen(token("chip-danger-text"));
            p.drawText(QRect(x, 0, width() - x - 60, kRoomHeight), Qt::AlignVCenter | Qt::AlignLeft, t("label.voiceYouAreHere"));
        }

        // How many, in a pill at the right.
        QFont count = font();
        count.setPixelSize(DisplayPrefs::textPx(12));
        count.setWeight(QFont::DemiBold);
        const QString n = QString::number(people_.size());
        const int pillWidth = std::max(40, QFontMetrics(count).horizontalAdvance(n) + 16);
        const QRectF pill(width() - 8 - pillWidth, (kRoomHeight - 22) / 2.0, pillWidth, 22);
        p.setFont(count);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(token("border-hover"), 1));
        p.drawRoundedRect(pill.adjusted(0.5, 0.5, -0.5, -0.5), 11, 11);
        p.setPen(token("text-primary"));
        p.drawText(pill, Qt::AlignCenter, n);

        // Everyone in it, under it.
        for (int i = 0; i < people_.size(); ++i) paintPerson(p, people_[i], kRoomHeight + i * kPersonHeight, hoveredRow_ == i + 1, ratio);
    }

    void paintPerson(QPainter& p, const VoiceFace& f, int top, bool hovered, qreal ratio) {
        if (hovered) {
            p.setPen(Qt::NoPen);
            p.setBrush(surface("hover-surface"));
            p.drawRoundedRect(QRectF(0, top, width(), kPersonHeight), 6, 6);
        }

        int x = kPersonIndent;
        const QPixmap face = voicepaint::face(f, kFace, ratio);
        p.drawPixmap(QPointF(x, top + (kPersonHeight - kFace) / 2.0), face);
        if (f.speaking) voicepaint::speakingRing(p, QRectF(x, top + (kPersonHeight - kFace) / 2.0, kFace, kFace));
        x += kFace + 10;

        // Their state at the right: their own mute and deafen, a moderator's in the danger colour.
        int right = width() - 8;
        for (const voicepaint::StateIcon& icon : voicepaint::stateIcons(f)) {
            right -= kStateIcon;
            p.drawPixmap(QPointF(right, top + (kPersonHeight - kStateIcon) / 2.0),
                         synapsys::ui::iconPixmap(icon.name, kStateIcon, icon.danger ? token("danger") : token("text-muted"), ratio));
            right -= 6;
        }

        QFont name = font();
        name.setPixelSize(DisplayPrefs::textPx(14));
        p.setFont(name);
        p.setPen(f.speaking ? token("text-bright") : token("text-primary"));
        const QString shown = f.you ? t("label.voiceYou").arg(f.name) : f.name;
        const int room = right - 8 - x;
        p.drawText(QRect(x, top, std::max(0, room), kPersonHeight), Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetrics(name).elidedText(shown, Qt::ElideRight, std::max(0, room)));
    }

    int rowAt(int y) const {
        if (y < 0) return -1;
        if (y < kRoomHeight) return 0;
        const int i = (y - kRoomHeight) / kPersonHeight;
        return i < people_.size() ? i + 1 : -1;
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        const int row = rowAt(int(e->position().y()));
        if (row != hoveredRow_) {
            hoveredRow_ = row;
            update();
        }
        setCursor(row == 0 && joinable_ ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }

    void leaveEvent(QEvent*) override {
        hoveredRow_ = -1;
        update();
    }

    void resizeEvent(QResizeEvent* e) override {
        QWidget::resizeEvent(e);
        panel_->refit();
    }

    void mouseDoubleClickEvent(QMouseEvent* e) override {
        if (rowAt(int(e->position().y())) == 0 && joinable_) emit panel_->joinRequested();
    }

    void contextMenuEvent(QContextMenuEvent* e) override {
        const int row = rowAt(e->pos().y());
        if (row >= 1) emit panel_->personMenuRequested(people_[row - 1].userId, e->globalPos());
    }

private:
    VoiceRoomsPanel* panel_;
    QVector<VoiceFace> people_;
    bool here_ = false;
    bool joinable_ = false;
    int hoveredRow_ = -1;
};

// --- The panel ------------------------------------------------------------------

VoiceRoomsPanel::VoiceRoomsPanel(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("voiceRooms"));
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(12, 10, 12, 10);
    column->setSpacing(2);

    header_ = new Header(this);
    column->addWidget(header_);

    list_ = new List(this);
    scroll_ = new QScrollArea(this);
    scroll_->setObjectName(QStringLiteral("voiceRoomsScroll"));
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setWidget(list_);
    column->addWidget(scroll_);

    join_ = new QPushButton(list_);
    join_->setProperty("class", "secondary");
    join_->setCursor(Qt::PointingHandCursor);
    connect(join_, &QPushButton::clicked, this, &VoiceRoomsPanel::joinRequested);

    retranslate();
}

void VoiceRoomsPanel::retranslate() {
    join_->setText(tr("button.voiceJoin"));
}

void VoiceRoomsPanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QFrame::changeEvent(event);
}

void VoiceRoomsPanel::setCall(const QVector<VoiceFace>& people, bool here, bool joinable, int kbps) {
    people_ = int(people.size());
    kbps_ = kbps;
    static_cast<Header*>(header_)->setFacts(people_, kbps);
    list_->setCall(people, here, joinable);

    join_->setVisible(joinable);
    join_->adjustSize();
    const QRect slot = list_->joinSlot();
    join_->move(slot.right() - join_->width() + 1, 0);
    refit();
}

void VoiceRoomsPanel::setSpeaking(const QSet<quint64>& userIds) {
    list_->setSpeaking(userIds);
}

void VoiceRoomsPanel::setMaxListHeight(int px) {
    maxListHeight_ = std::max(kRoomHeight + kPersonHeight, px);
    refit();
}

void VoiceRoomsPanel::refit() {
    scroll_->setFixedHeight(std::min(list_->contentHeight(), maxListHeight_));
    const QRect slot = list_->joinSlot();
    join_->move(slot.right() - join_->width() + 1, 0);
    updateGeometry();
}

QSize VoiceRoomsPanel::sizeHint() const {
    return QSize(QFrame::sizeHint().width(), 10 + kHeaderHeight + 2 + scroll_->height() + 10);
}
