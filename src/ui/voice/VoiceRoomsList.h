/** @file VoiceRoomsList.h @brief The rooms, their people and stages inside VoiceRoomsPanel; included by VoiceRoomsPanel.cpp alone. */

#pragma once

#include "VoiceRoomsPanel.h"
#include "VoiceRoomsParts.h"
#include "src/theme/Typography.h"
#include "VoicePainting.h"
#include "src/ui/base/Icons.h"
#include <QApplication>
#include <QContextMenuEvent>
#include <QEvent>
#include <QDateTime>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <algorithm>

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
            for (CallFace& f : r.people) f.speaking = ids.contains(f.userId);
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

    void paintPerson(QPainter& p, const CallFace& f, int top, bool hovered, bool inStage, qreal ratio) {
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

        // A linked server's person: their server's badge after the name, as a message's author.
        QFont name = font();
        const QString shown = f.you ? t("label.voiceYou").arg(f.name) : f.name;
        const int badge = f.server.name.isEmpty() ? 0 : kBadge + 6;
        const int room = std::max(0, right - 8 - x - badge - (pillWidth > 0 ? pillWidth + 10 : 0));
        const QString nameText = QFontMetrics(name).elidedText(shown, Qt::ElideRight, room);
        p.setFont(name);
        p.setPen(f.speaking ? token("text-bright") : token("text-primary"));
        p.drawText(QRect(x, top, room, kPersonHeight), Qt::AlignVCenter | Qt::AlignLeft, nameText);
        x += QFontMetrics(name).horizontalAdvance(nameText);
        if (badge > 0) synapsys::ui::servericon::paint(&p, QRectF(x + 6, top + (kPersonHeight - kBadge) / 2.0, kBadge, kBadge), f.server, 4);

        if (f.whispering) {
            x += badge + 10;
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

    void paintSpeaker(QPainter& p, const CallFace& f, int top, bool hovered, qreal ratio) {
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

    void paintHand(QPainter& p, const CallFace& f, int top, bool hovered, qreal ratio) {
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
        for (const CallFace& f : room.people) {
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
            const CallFace& f = rooms_[rows_[pressRow_].room].people[rows_[pressRow_].person];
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

    /** @brief Lays out a stage room's box (on stage, hands up oldest first, audience); returns where the next row goes. */
    int layoutStage(int r, int top) {
        const VoiceRoomView& room = rooms_[r];
        const int boxTop = top + 2;
        top = boxTop + 4;

        QVector<int> speakers, hands, audience;
        for (int i = 0; i < room.people.size(); ++i) {
            const CallFace& f = room.people[i];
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
