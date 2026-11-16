#include "VoiceRoomsPanel.h"
#include "src/theme/Typography.h"

#include "VoicePainting.h"

#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Icons.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QDateTime>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>

using synapsys::theme::DisplayPrefs;

namespace {
    // Board VCRooms.
    constexpr int kHeaderHeight = 28;
    constexpr int kRoomHeight = 32;
    constexpr int kPersonHeight = 30;
    constexpr int kPersonIndent = 50;
    constexpr int kFace = 22;
    constexpr int kStateIcon = 15;
    constexpr int kAddHeight = 34;      ///< 32 and the 2 above it.
    constexpr int kBannerHeight = 48;   ///< 40 and 4 above and below.

    // Board R15cRoom: a stage room's box under it.
    constexpr int kStageIndent = 26;    ///< Where the box starts, under the room's name.
    constexpr int kStageHead = 24;      ///< ON STAGE, HANDS UP: a heading row.
    constexpr int kSpeakerHeight = 44;
    constexpr int kSpeakerFace = 30;
    constexpr int kHandHeight = 36;
    constexpr int kAudienceHeight = 34;
    constexpr int kStageEnd = 8;        ///< Room under the last row, and the gap after the box.
    constexpr int kMaxHandsShown = 25;
    constexpr int kAudienceFaces = 7;
    constexpr int kStageBarHeight = 64;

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

class VoiceRoomsPanel::List : public QWidget {
    struct Row;

public:
    explicit List(VoiceRoomsPanel* panel) : QWidget(panel), panel_(panel) {
        setMouseTracking(true);
        setAttribute(Qt::WA_Hover, true);
    }

    void setRooms(const QVector<VoiceRoomView>& rooms, quint64 here, bool inCall, bool joinable, bool canAdd, const QSet<quint64>& movable) {
        rooms_ = rooms;
        here_ = here;
        inCall_ = inCall;
        joinable_ = joinable;
        canAdd_ = canAdd;
        movable_ = movable;
        layoutRows();
    }

    void setSpeaking(const QSet<quint64>& ids) {
        for (VoiceRoomView& r : rooms_)
            for (VoiceFace& f : r.people) f.speaking = ids.contains(f.userId);
        update();
    }

    int contentHeight() const { return rows_.isEmpty() ? 0 : rows_.last().top + rows_.last().height + 4; }

protected:
    void paintEvent(QPaintEvent* event) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal ratio = devicePixelRatioF();

        // Only the rows in the exposed part: an audience of 200 unfolded is not painted whole for every hover and tick.
        const int exposedTop = event->rect().top() - 2;
        const int exposedBottom = event->rect().bottom() + 2;

        // A stage room's box first, its rows over it.
        for (const QPair<int, int>& box : std::as_const(stageBoxes_)) {
            p.setPen(QPen(token("border"), 1));
            p.setBrush(surface("bg-base"));
            p.drawRoundedRect(QRectF(kStageIndent + 0.5, box.first + 0.5, width() - kStageIndent - 1, box.second - box.first - 1), 8, 8);
        }

        for (int i = 0; i < rows_.size(); ++i) {
            const Row& row = rows_[i];
            if (row.top + row.height < exposedTop || row.top > exposedBottom) continue;

            const bool hovered = i == hoveredRow_ || personMenuOpen(row);
            switch (row.kind) {
                case Row::Room:      paintRoom(p, rooms_[row.room], row.top, i, ratio); break;
                case Row::Person:    paintPerson(p, rooms_[row.room].people[row.person], row.top, hovered, rooms_[row.room].stage, ratio); break;
                case Row::Add:       paintAdd(p, row.top, i == hoveredRow_, ratio); break;
                case Row::StageHead: paintStageHead(p, rooms_[row.room], row, ratio); break;
                case Row::Speaker:   paintSpeaker(p, rooms_[row.room].people[row.person], row.top, hovered, ratio); break;
                case Row::HandsHead: paintHeading(p, row.top, kStageHead, t("label.stageHands").arg(row.count), QString()); break;
                case Row::Hand:      paintHand(p, rooms_[row.room].people[row.person], row.top, hovered, ratio); break;
                case Row::Audience:  paintAudience(p, rooms_[row.room], row, i == hoveredRow_, ratio); break;
                case Row::StageEnd:  break;
            }
        }
    }

    void paintRoom(QPainter& p, const VoiceRoomView& room, int top, int index, qreal ratio) {
        const bool here = inCall_ && room.id == here_;
        const bool target = dragging_ && dropRow_ == index;
        const QRectF box(0.5, top + 0.5, width() - 1, kRoomHeight - 1);
        if (here || target) {
            QColor fill = token("accent");
            fill.setAlphaF(target ? 0.32 : 0.22);
            p.setBrush(fill);
            p.setPen(QPen(token("accent"), 1));
            p.drawRoundedRect(box, 6, 6);
        } else if (hoveredRow_ == index) {
            p.setPen(Qt::NoPen);
            p.setBrush(surface("hover-surface"));
            p.drawRoundedRect(box, 6, 6);
        }

        int x = 4;
        const bool folded = folded_.contains(room.id);
        p.drawPixmap(QPointF(x, top + (kRoomHeight - 14) / 2.0),
                     synapsys::ui::iconPixmap(folded ? u"chevron-right" : u"chevron-down", 14, token("text-muted"), ratio));
        x += 14 + 8;
        p.drawPixmap(QPointF(x, top + (kRoomHeight - 16) / 2.0),
                     synapsys::ui::iconPixmap(room.stage ? u"channel-types/streaming" : u"channel-types/voice", 16,
                                              here ? token("text-bright") : token("text-muted"), ratio));
        x += 16 + 8;

        // The count at the right, red when the room is full; the cog before it on hover.
        QFont count = font();
        count = synapsys::theme::textFont(synapsys::theme::Text::Meta, count);
        count.setWeight(QFont::DemiBold);
        const int people = int(room.people.size());
        const bool full = room.limit > 0 && people >= room.limit + (room.stage ? room.maxSpeakers : 0);
        const QString n = room.limit > 0 ? QStringLiteral("%1/%2").arg(people).arg(room.limit) : QString::number(people);
        const int pillWidth = std::max(40, QFontMetrics(count).horizontalAdvance(n) + 16);
        const QRectF pill(width() - 8 - pillWidth, top + (kRoomHeight - 22) / 2.0, pillWidth, 22);
        p.setFont(count);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(full ? token("accent") : token("border-hover"), 1));
        p.drawRoundedRect(pill.adjusted(0.5, 0.5, -0.5, -0.5), 11, 11);
        p.setPen(full ? token("danger") : token("text-primary"));
        p.drawText(pill, Qt::AlignCenter, n);

        int right = int(pill.left()) - 8;
        if (room.editable && hoveredRow_ == index)
            p.drawPixmap(QPointF(right - 16, top + (kRoomHeight - 16) / 2.0), synapsys::ui::iconPixmap(u"gear", 16, token("text-muted"), ratio));
        // The cog's place; kept beside a Watch button or count, so they do not move under the pointer.
        if (room.editable && (hoveredRow_ == index || !room.watch.isEmpty() || !room.watching.isEmpty())) right -= 16 + 8;

        // Watch on one's own room while someone shares there; how many watch while one shares (board VSShare, VSLive).
        if (!room.watch.isEmpty()) {
            const QRect button = watchRect(room, top);
            p.setPen(Qt::NoPen);
            p.setBrush(token("accent"));
            p.drawRoundedRect(QRectF(button), button.height() / 2.0, button.height() / 2.0);
            p.drawPixmap(QPointF(button.left() + 10, button.center().y() - kWatchIcon / 2.0 + 0.5),
                         synapsys::ui::iconPixmap(u"screen", kWatchIcon, token("selected-text"), ratio));
            p.setFont(watchFont());
            p.setPen(token("selected-text"));
            p.drawText(button.adjusted(10 + kWatchIcon + 6, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft, room.watch);
            right = button.left() - 8;
        } else if (!room.watching.isEmpty()) {
            p.setFont(synapsys::theme::textFont(synapsys::theme::Text::Meta, font()));
            p.setPen(token("text-muted"));
            const int textWidth = QFontMetrics(p.font()).horizontalAdvance(room.watching);
            p.drawText(QRect(right - textWidth, top, textWidth, kRoomHeight), Qt::AlignVCenter | Qt::AlignRight, room.watching);
            right -= textWidth + 8;
        }

        // The name, its tag, and where one is.
        QFont name = font();
        name.setWeight(here ? QFont::DemiBold : QFont::Medium);
        QFont tagFont = font();
        tagFont = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, tagFont);
        tagFont.setWeight(QFont::DemiBold);
        tagFont.setLetterSpacing(QFont::PercentageSpacing, 104);
        QFont note = font();
        note = synapsys::theme::textFont(synapsys::theme::Text::Meta, note);

        const QString shown = room.id == 0 ? t("label.voiceLobby") : room.name;
        const int tagWidth = room.tag.isEmpty() ? 0 : QFontMetrics(tagFont).horizontalAdvance(room.tag) + 12 + 8;
        const QString hereText = t("label.voiceYouAreHere");
        const int hereWidth = here ? QFontMetrics(note).horizontalAdvance(hereText) + 8 : 0;
        const int nameRoom = std::max(0, right - x - tagWidth - hereWidth);
        const QString nameText = QFontMetrics(name).elidedText(shown, Qt::ElideRight, nameRoom);
        p.setFont(name);
        p.setPen(token("text-bright"));
        const int nameWidth = QFontMetrics(name).horizontalAdvance(nameText);
        p.drawText(QRect(x, top, nameWidth + 2, kRoomHeight), Qt::AlignVCenter | Qt::AlignLeft, nameText);
        x += nameWidth + 8;

        if (!room.tag.isEmpty() && x + tagWidth - 8 <= right) {
            const QRectF tag(x, top + (kRoomHeight - 18) / 2.0, tagWidth - 8, 18);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(token("border-hover"), 1));
            p.drawRoundedRect(tag.adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
            p.setFont(tagFont);
            p.setPen(token("text-muted"));
            p.drawText(tag, Qt::AlignCenter, room.tag);
            x += tagWidth;
        }
        if (here && x + hereWidth - 8 <= right) {
            p.setFont(note);
            p.setPen(token("chip-danger-text"));
            p.drawText(QRect(x, top, hereWidth, kRoomHeight), Qt::AlignVCenter | Qt::AlignLeft, hereText);
        }
    }

    void paintPerson(QPainter& p, const VoiceFace& f, int top, bool hovered, bool inStage, qreal ratio) {
        // In a stage's box, the hover stays inside it.
        if (hovered) {
            p.setPen(Qt::NoPen);
            p.setBrush(surface("hover-surface"));
            const QRectF band = inStage ? QRectF(kStageIndent + 5, top, width() - kStageIndent - 10, kPersonHeight)
                                        : QRectF(0, top, width(), kPersonHeight);
            p.drawRoundedRect(band, 6, 6);
        }

        int x = kPersonIndent;
        const QPixmap face = voicepaint::face(f, kFace, ratio);
        p.drawPixmap(QPointF(x, top + (kPersonHeight - kFace) / 2.0), face);
        if (f.speaking) voicepaint::speakingRing(p, QRectF(x, top + (kPersonHeight - kFace) / 2.0, kFace, kFace));
        x += kFace + 10;

        // Their state at the right: their own mute and deafen, a moderator's in the danger color.
        int right = width() - 8;
        for (const voicepaint::StateIcon& icon : voicepaint::stateIcons(f)) {
            right -= kStateIcon;
            p.drawPixmap(QPointF(right, top + (kPersonHeight - kStateIcon) / 2.0),
                         synapsys::ui::iconPixmap(icon.name, kStateIcon, icon.danger ? token("danger") : icon.bright ? token("text-bright")
                                                                                                         : token("text-muted"), ratio));
            right -= 6;
        }

        // WHISPERING TO YOU, after the name, for the one they whisper to.
        QFont pillFont = font();
        pillFont = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, pillFont);
        pillFont.setWeight(QFont::DemiBold);
        pillFont.setLetterSpacing(QFont::PercentageSpacing, 104);
        const QString pillText = t("label.voiceWhisperingToYou");
        const int pillWidth = f.whispering ? QFontMetrics(pillFont).horizontalAdvance(pillText) + 14 : 0;

        QFont name = font();
        const QString shown = f.you ? t("label.voiceYou").arg(f.name) : f.name;
        const int room = std::max(0, right - 8 - x - (pillWidth > 0 ? pillWidth + 10 : 0));
        const QString nameText = QFontMetrics(name).elidedText(shown, Qt::ElideRight, room);
        p.setFont(name);
        p.setPen(f.speaking ? token("text-bright") : token("text-primary"));
        p.drawText(QRect(x, top, room, kPersonHeight), Qt::AlignVCenter | Qt::AlignLeft, nameText);

        if (f.whispering) {
            x += QFontMetrics(name).horizontalAdvance(nameText) + 10;
            const QRectF pill(x, top + (kPersonHeight - 18) / 2.0, pillWidth, 18);
            p.setBrush(token("chip-on-surface"));
            p.setPen(QPen(token("chip-on-border"), 1));
            p.drawRoundedRect(pill.adjusted(0.5, 0.5, -0.5, -0.5), 9, 9);
            p.setFont(pillFont);
            p.setPen(token("chip-on-text"));
            p.drawText(pill, Qt::AlignCenter, pillText);
        }
    }

    /** @brief A heading in a stage's box, and a muted note at its right when it has room. */
    void paintHeading(QPainter& p, int top, int height, const QString& heading, const QString& note) {
        QFont head = font();
        head = synapsys::theme::textFont(synapsys::theme::Text::Label, head);
        head.setWeight(QFont::DemiBold);
        head.setLetterSpacing(QFont::PercentageSpacing, 104);
        const int x = kStageIndent + 12;
        const int right = width() - 12;
        p.setFont(head);
        p.setPen(token("text-muted"));
        const int headWidth = QFontMetrics(head).horizontalAdvance(heading);
        p.drawText(QRect(x, top, right - x, height), Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetrics(head).elidedText(heading, Qt::ElideRight, right - x));

        if (note.isEmpty()) return;
        QFont small = font();
        small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
        const int room = right - (x + headWidth + 12);
        if (room < 80) return;
        p.setFont(small);
        p.drawText(QRect(x + headWidth + 12, top, room, height), Qt::AlignVCenter | Qt::AlignRight,
                   QFontMetrics(small).elidedText(note, Qt::ElideRight, room));
    }

    void paintStageHead(QPainter& p, const VoiceRoomView& room, const Row& row, qreal) {
        paintHeading(p, row.top, kStageHead, t("label.stageHeading").arg(row.count).arg(room.maxSpeakers), t("label.stageHeard"));
    }

    void paintSpeaker(QPainter& p, const VoiceFace& f, int top, bool hovered, qreal ratio) {
        const int left = kStageIndent + 1;
        if (hovered) {
            p.setPen(Qt::NoPen);
            p.setBrush(surface("hover-surface"));
            p.drawRoundedRect(QRectF(left + 4, top, width() - left - 9, kSpeakerHeight), 6, 6);
        }
        int x = kStageIndent + 12;
        const QRectF faceRect(x, top + (kSpeakerHeight - kSpeakerFace) / 2.0, kSpeakerFace, kSpeakerFace);
        p.drawPixmap(faceRect.topLeft(), voicepaint::face(f, kSpeakerFace, ratio));
        if (f.speaking) voicepaint::speakingRing(p, faceRect);
        x += kSpeakerFace + 12;

        // The microphone at the right: red when it is off.
        const bool off = f.muted || f.serverMuted;
        int right = width() - 12 - kStateIcon;
        p.drawPixmap(QPointF(right, top + (kSpeakerHeight - kStateIcon) / 2.0),
                     synapsys::ui::iconPixmap(off ? u"mic-off" : u"mic", kStateIcon, off ? token("danger") : token("text-muted"), ratio));
        right -= 10;

        QFont name = font();
        name.setWeight(QFont::DemiBold);
        const QString shown = f.you ? t("label.voiceYou").arg(f.name) : f.name;
        const int room = std::max(0, right - x);
        p.setFont(name);
        p.setPen(token("text-bright"));
        p.drawText(QRect(x, top, room, kSpeakerHeight), Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetrics(name).elidedText(shown, Qt::ElideRight, room));
    }

    /** @return Where one's own Lower hand button is on a hand row. */
    QRect lowerHandRect(int top) const {
        QFont f = font();
        f = synapsys::theme::textFont(synapsys::theme::Text::Meta, f);
        const int w = QFontMetrics(f).horizontalAdvance(t("button.stageLowerHand")) + 20;
        return QRect(width() - 12 - w, top + (kHandHeight - 26) / 2, w, 26);
    }

    void paintHand(QPainter& p, const VoiceFace& f, int top, bool hovered, qreal ratio) {
        const int left = kStageIndent + 5;
        if (f.you || hovered) {
            p.setPen(Qt::NoPen);
            p.setBrush(surface("hover-surface"));
            p.drawRoundedRect(QRectF(left, top, width() - left - 5, kHandHeight), 6, 6);
        }
        int x = kStageIndent + 12;
        p.drawPixmap(QPointF(x, top + (kHandHeight - 16) / 2.0), synapsys::ui::iconPixmap(u"hand", 16, token("warning-icon"), ratio));
        x += 16 + 10;
        p.drawPixmap(QPointF(x, top + (kHandHeight - kFace) / 2.0), voicepaint::face(f, kFace, ratio));
        x += kFace + 10;

        // How long it has been up; for oneself, the button to lower it.
        QFont small = font();
        small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
        int right = width() - 12;
        if (f.you) {
            const QRect button = lowerHandRect(top);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(token("border-hover"), 1));
            p.drawRoundedRect(QRectF(button).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
            p.setFont(small);
            p.setPen(token("text-primary"));
            p.drawText(button, Qt::AlignCenter, t("button.stageLowerHand"));
            right = button.left() - 10;
        } else {
            const qint64 minutes = std::max<qint64>(0, (QDateTime::currentMSecsSinceEpoch() - f.handSinceMs) / 60000);
            const QString ago = minutes < 1 ? t("label.stageJustNow") : t("label.stageMinutes").arg(minutes);
            const int w = QFontMetrics(small).horizontalAdvance(ago);
            p.setFont(small);
            p.setPen(token("text-faint"));
            p.drawText(QRect(right - w, top, w, kHandHeight), Qt::AlignVCenter | Qt::AlignRight, ago);
            right -= w + 10;
        }

        QFont name = font();
        const QString shown = f.you ? t("label.voiceYou").arg(f.name) : f.name;
        p.setFont(name);
        p.setPen(f.you ? token("text-bright") : token("text-primary"));
        p.drawText(QRect(x, top, std::max(0, right - x), kHandHeight), Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetrics(name).elidedText(shown, Qt::ElideRight, std::max(0, right - x)));
    }

    void paintAudience(QPainter& p, const VoiceRoomView& room, const Row& row, bool hovered, qreal ratio) {
        if (hovered) {
            p.setPen(Qt::NoPen);
            p.setBrush(surface("hover-surface"));
            p.drawRoundedRect(QRectF(kStageIndent + 5, row.top, width() - kStageIndent - 10, kAudienceHeight), 6, 6);
        }

        // AUDIENCE and how many, a few faces, and how many more; the chevron opens them all.
        QFont head = font();
        head = synapsys::theme::textFont(synapsys::theme::Text::Label, head);
        head.setWeight(QFont::DemiBold);
        head.setLetterSpacing(QFont::PercentageSpacing, 104);
        const QString heading = t("label.stageAudience").arg(row.count);
        int x = kStageIndent + 12;
        p.setFont(head);
        p.setPen(token("text-muted"));
        p.drawText(QRect(x, row.top, width(), kAudienceHeight), Qt::AlignVCenter | Qt::AlignLeft, heading);
        x += QFontMetrics(head).horizontalAdvance(heading) + 10;

        const int right = width() - 12 - 14;
        int shown = 0;
        for (const VoiceFace& f : room.people) {
            if (f.onStage || shown >= kAudienceFaces || x + kFace > right - 60) continue;
            p.drawPixmap(QPointF(x, row.top + (kAudienceHeight - kFace) / 2.0), voicepaint::face(f, kFace, ratio));
            x += kFace - 6;
            ++shown;
        }
        if (row.count > shown) {
            QFont small = font();
            small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
            p.setFont(small);
            p.setPen(token("text-muted"));
            p.drawText(QRect(x + 12, row.top, std::max(0, right - x - 12), kAudienceHeight), Qt::AlignVCenter | Qt::AlignLeft,
                       t("label.stageMore").arg(row.count - shown));
        }
        const bool open = !audienceFolded_.contains(room.id);
        p.drawPixmap(QPointF(width() - 12 - 14, row.top + (kAudienceHeight - 14) / 2.0),
                     synapsys::ui::iconPixmap(open ? u"chevron-down" : u"chevron-right", 14, token("text-muted"), ratio));
    }

    void paintAdd(QPainter& p, int top, bool hovered, qreal ratio) {
        const QRectF box(0, top + 2, width(), kRoomHeight);
        if (hovered) {
            p.setPen(Qt::NoPen);
            p.setBrush(surface("hover-surface"));
            p.drawRoundedRect(box, 6, 6);
        }
        const QColor ink = hovered ? token("text-primary") : token("text-muted");
        p.drawPixmap(QPointF(26, box.center().y() - 7.5), synapsys::ui::iconPixmap(u"plus", 15, ink, ratio));
        QFont f = font();
        p.setFont(f);
        p.setPen(ink);
        p.drawText(box.adjusted(26 + 15 + 8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, t("button.voiceAddRoom"));
    }

    int rowAt(int y) const {
        for (int i = 0; i < rows_.size(); ++i)
            if (y >= rows_[i].top && y < rows_[i].top + rows_[i].height) return i;
        return -1;
    }

    /** @return The room row at @p y, or of the person there: where a drop lands. */
    int roomRowAt(int y) const {
        const int i = rowAt(y);
        if (i < 0 || rows_[i].kind == Row::Add) return -1;
        for (int j = i; j >= 0; --j)
            if (rows_[j].kind == Row::Room) return j;
        return -1;
    }

    void mousePressEvent(QMouseEvent* e) override {
        const int i = rowAt(int(e->position().y()));
        pressRow_ = i;
        pressAt_ = e->position().toPoint();
        pressOnControl_ = false;
        if (e->button() != Qt::LeftButton || i < 0) return;

        // The chevron folds, the cog opens the settings; anywhere else on a room is a click into it, on release.
        const Row& row = rows_[i];
        if (row.kind == Row::Add) {
            pressOnControl_ = true;
            emit panel_->addRoomRequested();
            return;
        }
        if (row.kind == Row::Audience) {
            const quint64 id = rooms_[row.room].id;
            if (!audienceFolded_.remove(id)) audienceFolded_.insert(id);
            pressOnControl_ = true;
            layoutRows();
            return;
        }
        if (row.kind == Row::Hand && rooms_[row.room].people[row.person].you && lowerHandRect(row.top).contains(e->position().toPoint())) {
            pressOnControl_ = true;
            emit panel_->stageSelfRequested(QStringLiteral("lower"));
            return;
        }
        if (row.kind == Row::Room) {
            const VoiceRoomView& room = rooms_[row.room];
            if (e->position().x() < 4 + 14 + 4) {
                if (!folded_.remove(room.id)) folded_.insert(room.id);
                layoutRows();
                pressOnControl_ = true;
                return;
            }
            if (room.editable && cogRect(row).contains(e->position().toPoint())) {
                pressOnControl_ = true;
                emit panel_->roomSettingsRequested(room.id);
                return;
            }
            if (!room.watch.isEmpty() && watchRect(room, row.top).contains(e->position().toPoint())) {
                pressOnControl_ = true;
                emit panel_->watchRequested(room.id);
            }
        }
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        const int y = int(e->position().y());

        // A person held and pulled: carried towards a room.
        if ((e->buttons() & Qt::LeftButton) && pressRow_ >= 0 && rows_[pressRow_].kind == Row::Person && !dragging_
            && (e->position().toPoint() - pressAt_).manhattanLength() >= QApplication::startDragDistance()) {
            const VoiceFace& f = rooms_[rows_[pressRow_].room].people[rows_[pressRow_].person];
            if (movable_.contains(f.userId)) {
                dragging_ = true;
                setCursor(Qt::ClosedHandCursor);
            }
        }
        if (dragging_) {
            const int target = roomRowAt(y);
            if (target != dropRow_) {
                dropRow_ = target;
                update();
            }
            return;
        }

        const int row = rowAt(y);
        if (row != hoveredRow_) {
            hoveredRow_ = row;
            update();
        }
        const bool clickable = row >= 0 && (rows_[row].kind == Row::Add || rows_[row].kind == Row::Audience
                                            || (rows_[row].kind == Row::Room && (inCall_ || joinable_))
                                            || (rows_[row].kind == Row::Hand && rooms_[rows_[row].room].people[rows_[row].person].you
                                                && lowerHandRect(rows_[row].top).contains(e->position().toPoint())));
        setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }

    void mouseReleaseEvent(QMouseEvent* e) override {
        // One click on a room joins the call there, or moves into it.
        const int released = rowAt(int(e->position().y()));
        if (!dragging_ && !pressOnControl_ && e->button() == Qt::LeftButton && released >= 0 && released == pressRow_
            && rows_[released].kind == Row::Room && (inCall_ || joinable_)) {
            const VoiceRoomView& room = rooms_[rows_[released].room];
            pressRow_ = -1;
            if (!(inCall_ && room.id == here_)) emit panel_->roomActivated(room.id);
            return;
        }
        if (dragging_) {
            dragging_ = false;
            unsetCursor();
            const int target = roomRowAt(int(e->position().y()));
            if (target >= 0 && pressRow_ >= 0) {
                const Row& from = rows_[pressRow_];
                const quint64 who = rooms_[from.room].people[from.person].userId;
                const quint64 to = rooms_[rows_[target].room].id;
                if (to != rooms_[from.room].id) emit panel_->personDropped(who, to);
            }
            dropRow_ = -1;
            update();
        }
        pressRow_ = -1;
    }

    void leaveEvent(QEvent*) override {
        hoveredRow_ = -1;
        update();
    }

    void resizeEvent(QResizeEvent* e) override {
        QWidget::resizeEvent(e);
        panel_->refit();
    }

    void contextMenuEvent(QContextMenuEvent* e) override {
        const int i = rowAt(e->pos().y());
        if (i < 0) return;
        const Row& row = rows_[i];
        if (row.kind == Row::Person || row.kind == Row::Speaker || row.kind == Row::Hand) {
            menuRow_ = i;
            update();
            emit panel_->personMenuRequested(rooms_[row.room].people[row.person].userId, e->globalPos());
            menuRow_ = -1;
            update();
        } else if (row.kind == Row::Room) {
            emit panel_->roomMenuRequested(rooms_[row.room].id, e->globalPos());
        }
    }

private:
    struct Row {
        enum Kind { Room, Person, Add, StageHead, Speaker, HandsHead, Hand, Audience, StageEnd } kind = Room;
        int room = 0;
        int person = 0;
        int top = 0;
        int height = 0;
        int count = 0;      ///< A heading's or the audience's number.
    };

    bool personMenuOpen(const Row& row) const {
        const auto isPerson = [](Row::Kind k) { return k == Row::Person || k == Row::Speaker || k == Row::Hand; };
        return menuRow_ >= 0 && isPerson(rows_[menuRow_].kind) && isPerson(row.kind) && rows_[menuRow_].room == row.room
            && rows_[menuRow_].person == row.person;
    }

    static constexpr int kWatchIcon = 13;

    QFont watchFont() const {
        QFont f = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
        f.setWeight(QFont::DemiBold);
        return f;
    }

    /** @return Where a room's Watch button is: left of its count, and of its cog's place. */
    QRect watchRect(const VoiceRoomView& room, int top) const {
        QFont count = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
        count.setWeight(QFont::DemiBold);
        const QString n = room.limit > 0 ? QStringLiteral("%1/%2").arg(room.people.size()).arg(room.limit) : QString::number(room.people.size());
        int right = width() - 8 - std::max(40, QFontMetrics(count).horizontalAdvance(n) + 16) - 8;
        if (room.editable) right -= 16 + 8;
        const int w = 10 + kWatchIcon + 6 + QFontMetrics(watchFont()).horizontalAdvance(room.watch) + 10;
        return QRect(right - w, top + (kRoomHeight - 24) / 2, w, 24);
    }

    QRect cogRect(const Row& row) const {
        const VoiceRoomView& room = rooms_[row.room];
        QFont count = font();
        count = synapsys::theme::textFont(synapsys::theme::Text::Meta, count);
        count.setWeight(QFont::DemiBold);
        const QString n = room.limit > 0 ? QStringLiteral("%1/%2").arg(room.people.size()).arg(room.limit) : QString::number(room.people.size());
        const int pillWidth = std::max(40, QFontMetrics(count).horizontalAdvance(n) + 16);
        const int right = width() - 8 - pillWidth - 8;
        return QRect(right - 16 - 4, row.top, 16 + 8, kRoomHeight);
    }

    void layoutRows() {
        rows_.clear();
        stageBoxes_.clear();
        int top = 0;
        for (int r = 0; r < rooms_.size(); ++r) {
            rows_.append(Row{ Row::Room, r, 0, top, kRoomHeight });
            top += kRoomHeight;
            if (folded_.contains(rooms_[r].id)) continue;
            // A stage with nobody in it has nothing to show under its name.
            if (rooms_[r].stage) {
                if (!rooms_[r].people.isEmpty()) top = layoutStage(r, top);
                continue;
            }
            for (int i = 0; i < rooms_[r].people.size(); ++i) {
                rows_.append(Row{ Row::Person, r, i, top, kPersonHeight });
                top += kPersonHeight;
            }
        }
        if (canAdd_) rows_.append(Row{ Row::Add, 0, 0, top, kAddHeight });

        hoveredRow_ = -1;
        pressRow_ = -1;
        dragging_ = false;
        dropRow_ = -1;
        setFixedHeight(contentHeight());
        update();
        panel_->refit();
    }

    /**
     * @brief A stage room's box: who is on stage, the hands up oldest first, and the audience, all of it when opened.
     * @return Where the next row goes.
     */
    int layoutStage(int r, int top) {
        const VoiceRoomView& room = rooms_[r];
        const int boxTop = top + 2;
        top = boxTop + 4;

        QVector<int> speakers, hands, audience;
        for (int i = 0; i < room.people.size(); ++i) {
            const VoiceFace& f = room.people[i];
            if (f.onStage) speakers.append(i);
            else {
                audience.append(i);
                if (f.handSinceMs > 0) hands.append(i);
            }
        }
        std::stable_sort(hands.begin(), hands.end(), [&room](int a, int b) { return room.people[a].handSinceMs < room.people[b].handSinceMs; });

        rows_.append(Row{ Row::StageHead, r, 0, top, kStageHead, int(speakers.size()) });
        top += kStageHead;
        for (int i : std::as_const(speakers)) {
            rows_.append(Row{ Row::Speaker, r, i, top, kSpeakerHeight });
            top += kSpeakerHeight;
        }
        if (!hands.isEmpty()) {
            rows_.append(Row{ Row::HandsHead, r, 0, top + 4, kStageHead, int(hands.size()) });
            top += 4 + kStageHead;
            for (int n = 0; n < hands.size() && n < kMaxHandsShown; ++n) {
                rows_.append(Row{ Row::Hand, r, hands[n], top, kHandHeight });
                top += kHandHeight;
            }
        }
        rows_.append(Row{ Row::Audience, r, 0, top + 4, kAudienceHeight, int(audience.size()) });
        top += 4 + kAudienceHeight;
        if (!audienceFolded_.contains(room.id)) {
            for (int i : std::as_const(audience)) {
                rows_.append(Row{ Row::Person, r, i, top, kPersonHeight });
                top += kPersonHeight;
            }
        }
        rows_.append(Row{ Row::StageEnd, r, 0, top, kStageEnd });
        top += kStageEnd;
        stageBoxes_.append({ boxTop, top });
        return top + 4;
    }

    VoiceRoomsPanel* panel_;
    QVector<VoiceRoomView> rooms_;
    QVector<Row> rows_;
    QVector<QPair<int, int>> stageBoxes_;   ///< Each stage room's box, top and bottom.
    QSet<quint64> audienceFolded_;          ///< Stage rooms whose audience is folded to its faces, on this device.
    QSet<quint64> folded_;    ///< Room ids folded on this device, for this run.
    QSet<quint64> movable_;
    quint64 here_ = 0;
    bool inCall_ = false;
    bool joinable_ = false;
    bool canAdd_ = false;
    int hoveredRow_ = -1;
    int menuRow_ = -1;
    int pressRow_ = -1;
    bool pressOnControl_ = false;  ///< The press was on the chevron, the cog or Add a room.
    QPoint pressAt_;
    bool dragging_ = false;
    int dropRow_ = -1;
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
