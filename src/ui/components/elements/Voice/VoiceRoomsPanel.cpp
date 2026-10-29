#include "VoiceRoomsPanel.h"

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
    constexpr int kAddHeight = 34;      ///< 32 and the 2 above it.
    constexpr int kBannerHeight = 48;   ///< 40 and 4 above and below.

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
            note.setPixelSize(DisplayPrefs::textPx(12));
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
            plain.setPixelSize(DisplayPrefs::textPx(13));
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

class VoiceRoomsPanel::List : public QWidget {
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

    /** @brief Where the Join button goes: the lobby row's right end, before the count. */
    QRect joinSlot() const { return QRect(width() - 8 - 40 - 8 - 72, 0, 72, kRoomHeight); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal ratio = devicePixelRatioF();

        for (int i = 0; i < rows_.size(); ++i) {
            const Row& row = rows_[i];
            switch (row.kind) {
                case Row::Room:   paintRoom(p, rooms_[row.room], row.top, i, ratio); break;
                case Row::Person: paintPerson(p, rooms_[row.room].people[row.person], row.top, i == hoveredRow_ || personMenuOpen(row), ratio); break;
                case Row::Add:    paintAdd(p, row.top, i == hoveredRow_, ratio); break;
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
                     synapsys::ui::iconPixmap(u"channel-types/voice", 16, here ? token("text-bright") : token("text-muted"), ratio));
        x += 16 + 8;

        // The count at the right, red when the room is full; the cog before it on hover.
        QFont count = font();
        count.setPixelSize(DisplayPrefs::textPx(12));
        count.setWeight(QFont::DemiBold);
        const int people = int(room.people.size());
        const bool full = room.limit > 0 && people >= room.limit;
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
        if (room.editable && hoveredRow_ == index) {
            right -= 16;
            p.drawPixmap(QPointF(right, top + (kRoomHeight - 16) / 2.0), synapsys::ui::iconPixmap(u"gear", 16, token("text-muted"), ratio));
            right -= 8;
        }
        if (room.id == 0 && joinable_) right = std::min(right, joinSlot().left() - 8);

        // The name, its tag, and where one is.
        QFont name = font();
        name.setPixelSize(DisplayPrefs::textPx(14));
        name.setWeight(here ? QFont::DemiBold : QFont::Medium);
        QFont tagFont = font();
        tagFont.setPixelSize(DisplayPrefs::textPx(10));
        tagFont.setWeight(QFont::DemiBold);
        tagFont.setLetterSpacing(QFont::PercentageSpacing, 104);
        QFont note = font();
        note.setPixelSize(DisplayPrefs::textPx(12));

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

        // Their state at the right: their own mute and deafen, a moderator's in the danger color.
        int right = width() - 8;
        for (const voicepaint::StateIcon& icon : voicepaint::stateIcons(f)) {
            right -= kStateIcon;
            p.drawPixmap(QPointF(right, top + (kPersonHeight - kStateIcon) / 2.0),
                         synapsys::ui::iconPixmap(icon.name, kStateIcon, icon.danger ? token("danger") : token("text-muted"), ratio));
            right -= 6;
        }

        // WHISPERING TO YOU, after the name, for the one they whisper to.
        QFont pillFont = font();
        pillFont.setPixelSize(DisplayPrefs::textPx(10));
        pillFont.setWeight(QFont::DemiBold);
        pillFont.setLetterSpacing(QFont::PercentageSpacing, 104);
        const QString pillText = t("label.voiceWhisperingToYou");
        const int pillWidth = f.whispering ? QFontMetrics(pillFont).horizontalAdvance(pillText) + 14 : 0;

        QFont name = font();
        name.setPixelSize(DisplayPrefs::textPx(14));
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
        f.setPixelSize(DisplayPrefs::textPx(14));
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
        if (e->button() != Qt::LeftButton || i < 0) return;

        const Row& row = rows_[i];
        if (row.kind == Row::Add) {
            emit panel_->addRoomRequested();
            return;
        }
        if (row.kind == Row::Room) {
            const VoiceRoomView& room = rooms_[row.room];
            if (e->position().x() < 4 + 14 + 4) {
                if (!folded_.remove(room.id)) folded_.insert(room.id);
                layoutRows();
                return;
            }
            if (room.editable && cogRect(row).contains(e->position().toPoint())) emit panel_->roomSettingsRequested(room.id);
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
        const bool clickable = row >= 0 && (rows_[row].kind == Row::Add
            || (rows_[row].kind == Row::Room && ((rooms_[rows_[row].room].id == 0 && joinable_) || inCall_ || joinable_)));
        setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }

    void mouseReleaseEvent(QMouseEvent* e) override {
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

    void mouseDoubleClickEvent(QMouseEvent* e) override {
        const int i = rowAt(int(e->position().y()));
        if (i < 0 || rows_[i].kind != Row::Room || e->position().x() < 4 + 14 + 4) return;
        const VoiceRoomView& room = rooms_[rows_[i].room];
        if (room.id == 0 && !inCall_) {
            if (joinable_) emit panel_->joinRequested();
            return;
        }
        if (inCall_ || joinable_) emit panel_->roomActivated(room.id);
    }

    void contextMenuEvent(QContextMenuEvent* e) override {
        const int i = rowAt(e->pos().y());
        if (i < 0) return;
        const Row& row = rows_[i];
        if (row.kind == Row::Person) {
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
        enum Kind { Room, Person, Add } kind = Room;
        int room = 0;
        int person = 0;
        int top = 0;
        int height = 0;
    };

    bool personMenuOpen(const Row& row) const {
        return menuRow_ >= 0 && rows_[menuRow_].kind == Row::Person && rows_[menuRow_].room == row.room
            && rows_[menuRow_].person == row.person;
    }

    QRect cogRect(const Row& row) const {
        const VoiceRoomView& room = rooms_[row.room];
        QFont count = font();
        count.setPixelSize(DisplayPrefs::textPx(12));
        count.setWeight(QFont::DemiBold);
        const QString n = room.limit > 0 ? QStringLiteral("%1/%2").arg(room.people.size()).arg(room.limit) : QString::number(room.people.size());
        const int pillWidth = std::max(40, QFontMetrics(count).horizontalAdvance(n) + 16);
        const int right = width() - 8 - pillWidth - 8;
        return QRect(right - 16 - 4, row.top, 16 + 8, kRoomHeight);
    }

    void layoutRows() {
        rows_.clear();
        int top = 0;
        for (int r = 0; r < rooms_.size(); ++r) {
            rows_.append(Row{ Row::Room, r, 0, top, kRoomHeight });
            top += kRoomHeight;
            if (folded_.contains(rooms_[r].id)) continue;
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

    VoiceRoomsPanel* panel_;
    QVector<VoiceRoomView> rooms_;
    QVector<Row> rows_;
    QSet<quint64> folded_;    ///< Room ids folded on this device, for this run.
    QSet<quint64> movable_;
    quint64 here_ = 0;
    bool inCall_ = false;
    bool joinable_ = false;
    bool canAdd_ = false;
    int hoveredRow_ = -1;
    int menuRow_ = -1;
    int pressRow_ = -1;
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

void VoiceRoomsPanel::setRooms(const QVector<VoiceRoomView>& rooms, quint64 hereRoom, bool inCall, bool joinable, int kbps,
                               bool canAdd, const QSet<quint64>& movable) {
    int people = 0;
    for (const VoiceRoomView& r : rooms) people += int(r.people.size());
    static_cast<Header*>(header_)->setFacts(people, kbps);
    list_->setRooms(rooms, hereRoom, inCall, joinable, canAdd, movable);

    join_->setVisible(joinable);
    join_->adjustSize();
    refit();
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
    if (!list_ || !scroll_ || !join_) return;
    scroll_->setFixedHeight(std::min(list_->contentHeight(), maxListHeight_));
    const QRect slot = list_->joinSlot();
    join_->move(slot.right() - join_->width() + 1, (kRoomHeight - join_->height()) / 2);
    updateGeometry();
}

QSize VoiceRoomsPanel::sizeHint() const {
    const int banner = banner_ && banner_->isVisible() ? kBannerHeight + 2 : 0;
    return QSize(QFrame::sizeHint().width(), 10 + kHeaderHeight + 2 + banner + scroll_->height() + 10);
}
