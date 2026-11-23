#include "VoiceRoomsPanel.h"
#include "VoiceRoomsList.h"
#include "src/theme/Typography.h"

#include "VoicePainting.h"

#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/Icons.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>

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

        void setEncryptedBy(const QString& host) {
            host_ = host;
            update();
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            const qreal ratio = devicePixelRatioF();

            // The pill at the right: encrypted, and at what quality.
            QFont small = font();
            small = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, small);
            // A hub's call is the host's to read (it makes the key): the pill says by whom. One call: a name holding "%2"
            // stays a name.
            const QString lockText = host_.isEmpty() ? t("label.voiceEncryptedKbps").arg(kbps_)
                                                     : t("label.voiceEncryptedByKbps").arg(host_, QString::number(kbps_));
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
            caps = synapsys::theme::textFont(synapsys::theme::Text::Label, caps);
            caps.setWeight(QFont::DemiBold);
            caps.setLetterSpacing(QFont::PercentageSpacing, 104);
            const QString title = t("label.voiceRooms");
            const QFontMetrics capsMetrics(caps);
            p.setFont(caps);
            p.setPen(token("text-muted"));
            const QRect titleRect(4, 0, capsMetrics.horizontalAdvance(title), height());
            p.drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft, title);

            QFont note = font();
            note = synapsys::theme::textFont(synapsys::theme::Text::Meta, note);
            p.setFont(note);
            p.setPen(token("text-faint"));
            // A hub's voice channel has no rooms to click through: no hint.
            QString rest = QStringLiteral(" · ") + t("label.voiceInVoice").arg(people_);
            if (host_.isEmpty()) rest += QStringLiteral(" · ") + t("label.voiceClickHint");
            const int room = int(pill.left()) - 10 - titleRect.right();
            p.drawText(QRect(titleRect.right() + 1, 0, std::max(0, room), height()), Qt::AlignVCenter | Qt::AlignLeft,
                       QFontMetrics(note).elidedText(rest, Qt::ElideRight, std::max(0, room)));
        }

    private:
        int people_ = 0;
        int kbps_ = 96;
        QString host_;
    };
}

// --- The banner: someone broadcasting to every room ---------------------------

namespace {
    class Banner : public QWidget {
    public:
        explicit Banner(QWidget* parent) : QWidget(parent) {
            setObjectName(QStringLiteral("voiceBroadcastBanner"));
            setFixedHeight(kBannerHeight);
            setAccessibleName(QString());
            hide();
        }

        void setBroadcast(const QString& who, const QString& channel) {
            who_ = who;
            channel_ = channel;
            setVisible(!who.isEmpty());
            setAccessibleDescription(who.isEmpty() ? QString() : t("label.voiceBroadcasting").arg(who, channel));
            update();
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            const QRectF box(0.5, 4.5, width() - 1, height() - 9);
            QColor fill = token("accent");
            fill.setAlphaF(0.22);
            p.setBrush(fill);
            p.setPen(QPen(token("accent"), 1));
            p.drawRoundedRect(box, 8, 8);

            int x = 12;
            p.drawPixmap(QPointF(x, box.center().y() - 9), synapsys::ui::iconPixmap(u"broadcast", 18, token("text-bright"), devicePixelRatioF()));
            x += 18 + 10;

            // Right: what it means for one's own room.
            QFont note = font();
            note = synapsys::theme::textFont(synapsys::theme::Text::Meta, note);
            const QString heard = t("label.voiceHeardOverRoom");
            const int heardWidth = QFontMetrics(note).horizontalAdvance(heard);
            const int right = width() - 12;
            const bool roomForNote = right - heardWidth - 16 > x + 120;
            if (roomForNote) {
                p.setFont(note);
                p.setPen(token("chip-danger-text"));
                p.drawText(QRect(right - heardWidth, int(box.top()), heardWidth, int(box.height())), Qt::AlignVCenter | Qt::AlignRight, heard);
            }

            // "<who> is broadcasting to every room in <channel>", the name in bold. Names are drawn, never parsed.
            const QString line = t("label.voiceBroadcasting");
            const int at = std::max(0, int(line.indexOf(QStringLiteral("%1"))));
            const QString before = line.left(at);
            const QString after = line.mid(at + 2).replace(QStringLiteral("%2"), channel_);
            QFont plain = font();
            plain = synapsys::theme::textFont(synapsys::theme::Text::Body, plain);
            QFont bold = plain;
            bold.setWeight(QFont::Bold);
            const int limit = (roomForNote ? right - heardWidth - 16 : right) - x;
            const QFontMetrics pm(plain), bm(bold);
            const QString name = bm.elidedText(who_, Qt::ElideRight, std::max(40, limit / 2));
            const QRect band(0, int(box.top()), 0, int(box.height()));

            p.setPen(token("text-bright"));
            p.setFont(plain);
            p.drawText(QRect(x, band.top(), pm.horizontalAdvance(before) + 1, band.height()), Qt::AlignVCenter | Qt::AlignLeft, before);
            int used = pm.horizontalAdvance(before);
            p.setFont(bold);
            p.drawText(QRect(x + used, band.top(), bm.horizontalAdvance(name) + 1, band.height()), Qt::AlignVCenter | Qt::AlignLeft, name);
            used += bm.horizontalAdvance(name);
            p.setFont(plain);
            const int rest = std::max(0, limit - used);
            p.drawText(QRect(x + used, band.top(), rest, band.height()), Qt::AlignVCenter | Qt::AlignLeft,
                       pm.elidedText(after, Qt::ElideRight, rest));
        }

    private:
        QString who_;
        QString channel_;
    };
}

// --- The list: rooms and people -----------------------------------------------

// --- Oneself in a stage room: listening or on stage, and the button for it ------

namespace {
    class StageBar : public QFrame {
    public:
        StageBar(VoiceRoomsPanel* panel, QWidget* parent) : QFrame(parent), panel_(panel) {
            setObjectName(QStringLiteral("voiceStageBar"));
            setMinimumHeight(kStageBarHeight);
            auto* row = new QHBoxLayout(this);
            row->setContentsMargins(12, 8, 12, 8);
            row->setSpacing(10);
            icon_ = new QLabel(this);
            icon_->setObjectName(QStringLiteral("voiceStageIcon"));
            row->addWidget(icon_, 0, Qt::AlignVCenter);
            auto* text = new QVBoxLayout;
            text->setSpacing(1);
            title_ = new QLabel(this);
            title_->setObjectName(QStringLiteral("voiceStageTitle"));
            title_->setTextFormat(Qt::PlainText);
            note_ = new QLabel(this);
            note_->setObjectName(QStringLiteral("voiceStageNote"));
            note_->setTextFormat(Qt::PlainText);
            note_->setWordWrap(true);
            text->addWidget(title_);
            text->addWidget(note_);
            row->addLayout(text, 1);
            button_ = new QPushButton(this);
            button_->setProperty("class", QStringLiteral("secondary"));
            button_->setCursor(Qt::PointingHandCursor);
            row->addWidget(button_, 0, Qt::AlignVCenter);
            QObject::connect(button_, &QPushButton::clicked, this, [this] { emit panel_->stageSelfRequested(action_); });
            hide();
        }

        void setPlace(VoiceRoomsPanel::StagePlace place, int inLine, bool hands) {
            setVisible(place != VoiceRoomsPanel::StagePlace::None);
            if (place == VoiceRoomsPanel::StagePlace::None) return;

            const bool up = place == VoiceRoomsPanel::StagePlace::OnStage;
            icon_->setPixmap(synapsys::ui::iconPixmap(up ? u"mic" : u"hand", 18, up ? token("text-muted") : token("warning-icon"),
                                                      devicePixelRatioF()));
            title_->setText(up ? t("label.stageOnStage") : t("label.stageListening"));
            QString note = up ? t("label.stageOnStageNote") : t("label.stageListeningNote");
            if (!up && inLine > 0) note += QLatin1Char(' ') + t("label.stageInLine").arg(inLine);
            note_->setText(note);

            // On stage: down again. Listening: a hand up or down, while the room takes them.
            action_ = up ? QStringLiteral("leave") : inLine > 0 ? QStringLiteral("lower") : QStringLiteral("raise");
            button_->setText(up ? t("button.stageLeave") : inLine > 0 ? t("button.stageLowerHand") : t("button.stageRaiseHand"));
            button_->setVisible(up || inLine > 0 || hands);
        }

    private:
        VoiceRoomsPanel* panel_;
        QLabel* icon_ = nullptr;
        QLabel* title_ = nullptr;
        QLabel* note_ = nullptr;
        QPushButton* button_ = nullptr;
        QString action_;
    };
}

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

    banner_ = new Banner(this);
    column->addWidget(banner_);

    list_ = new List(this);
    scroll_ = new QScrollArea(this);
    scroll_->setObjectName(QStringLiteral("voiceRoomsScroll"));
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setWidget(list_);
    column->addWidget(scroll_);

    stageBar_ = new StageBar(this, this);
    column->addWidget(stageBar_);
}

void VoiceRoomsPanel::setStagePlace(StagePlace place, int inLine, bool hands) {
    static_cast<StageBar*>(stageBar_)->setPlace(place, inLine, hands);
    refit();
}

void VoiceRoomsPanel::resizeEvent(QResizeEvent* event) {
    QFrame::resizeEvent(event);
    if (stageBar_ && stageBar_->isVisible()) updateGeometry();
}

void VoiceRoomsPanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) header_->update();
    QFrame::changeEvent(event);
}

void VoiceRoomsPanel::setRooms(const QVector<VoiceRoomView>& rooms, quint64 hereRoom, bool inCall, bool joinable, int kbps,
                               bool canAdd, const QSet<quint64>& movable) {
    int people = 0;
    for (const VoiceRoomView& r : rooms) people += int(r.people.size());
    static_cast<Header*>(header_)->setFacts(people, kbps);
    list_->setRooms(rooms, hereRoom, inCall, joinable, canAdd, movable);
    refit();
}

void VoiceRoomsPanel::setEncryptedBy(const QString& host) {
    static_cast<Header*>(header_)->setEncryptedBy(host);
}

void VoiceRoomsPanel::setBroadcast(const QString& who, const QString& channelName) {
    static_cast<Banner*>(banner_)->setBroadcast(who, channelName);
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
    if (!list_ || !scroll_) return;
    scroll_->setFixedHeight(std::min(list_->contentHeight(), maxListHeight_));
    updateGeometry();
}

QSize VoiceRoomsPanel::sizeHint() const {
    const int banner = banner_ && banner_->isVisible() ? kBannerHeight + 2 : 0;
    // The bar under the rooms is as tall as its words at its width: a narrow panel wraps them.
    int stage = 0;
    if (stageBar_ && stageBar_->isVisible()) {
        const QLayout* bar = stageBar_->layout();
        const int high = bar && bar->hasHeightForWidth() ? bar->totalHeightForWidth(stageBar_->width()) : stageBar_->sizeHint().height();
        stage = std::max(kStageBarHeight, high) + 2;
    }
    return QSize(QFrame::sizeHint().width(), 10 + kHeaderHeight + 2 + banner + scroll_->height() + stage + 10);
}
