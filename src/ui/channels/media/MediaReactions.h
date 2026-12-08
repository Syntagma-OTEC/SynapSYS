/** @file MediaReactions.h @brief An item's reactions as chips, as messages have them, and the chip that adds one; included by MediaView.cpp alone. */

#pragma once

#include "MediaViewParts.h"

class MediaReactions : public QWidget {
    Q_OBJECT
public:
    explicit MediaReactions(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("mediaReactions"));
        setMouseTracking(true);
        setFixedHeight(kChipHeight + 2);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void setReactions(const QVector<synapsys::model::Reaction>& reactions, quint64 me, bool canReact) {
        reactions_ = reactions;
        me_ = me;
        canReact_ = canReact;
        layoutChips();
        update();
    }

signals:
    void toggled(const QString& key, bool on);
    void addRequested(const QRect& anchor);

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal ratio = devicePixelRatioF();
        QFont count = font();
        count.setBold(true);

        for (const Chip& chip : std::as_const(chips_)) {
            const bool over = chip.rect.contains(pointer_);
            const QRectF edge = QRectF(chip.rect).adjusted(0.5, 0.5, -0.5, -0.5);
            if (chip.key.isEmpty()) {
                p.setPen(QPen(token(over ? "border-hover" : "border"), 1));
                p.setBrush(token("bg-elevated"));
                p.drawRoundedRect(edge, kChipHeight / 2.0, kChipHeight / 2.0);
                QColor tint = token("text-primary");
                tint.setAlpha(over ? 255 : 165);
                const int icon = kChipEmoji - 2;
                p.drawPixmap(QRect(chip.rect.center() - QPoint(icon / 2 - 1, icon / 2 - 1), QSize(icon, icon)),
                             synapsys::ui::tintedIcon(kReactIcon, icon, tint));
                continue;
            }

            QColor fill = chip.mine ? token("accent") : token("bg-elevated");
            if (chip.mine) fill.setAlpha(55);
            p.setPen(QPen(chip.mine ? token("accent") : token(over ? "border-hover" : "border"), 1));
            p.setBrush(fill);
            p.drawRoundedRect(edge, kChipHeight / 2.0, kChipHeight / 2.0);

            const qreal middle = QRectF(chip.rect).center().y();
            UiMessageDelegate::paintReactionEmoji(&p, QRect(chip.rect.left() + 8, qRound(middle - kChipEmoji / 2.0), kChipEmoji, kChipEmoji),
                                                  chip.key, ratio);

            p.setFont(count);
            p.setPen(token(chip.mine ? "text-bright" : "text-primary"));
            p.drawText(QPointF(chip.rect.left() + 8 + kChipEmoji + 5, middle + QFontMetricsF(count).capHeight() / 2),
                       QString::number(chip.count));
        }
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        pointer_ = event->position().toPoint();
        const bool overChip = std::any_of(chips_.cbegin(), chips_.cend(), [this](const Chip& c) { return c.rect.contains(pointer_); });
        setCursor(overChip && canReact_ ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }

    void leaveEvent(QEvent*) override {
        pointer_ = QPoint(-1, -1);
        update();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton || !canReact_) return;

        const QPoint at = event->position().toPoint();
        for (const Chip& chip : std::as_const(chips_)) {
            if (!chip.rect.contains(at)) continue;

            if (chip.key.isEmpty()) emit addRequested(QRect(mapToGlobal(chip.rect.topLeft()), chip.rect.size()));
            else emit toggled(chip.key, !chip.mine);
            return;
        }
    }

private:
    struct Chip {
        QString key;    ///< Empty for the chip that adds one.
        int count = 0;
        bool mine = false;
        QRect rect;
    };

    void layoutChips() {
        chips_.clear();
        QFont count = font();
        count.setBold(true);
        const QFontMetrics fm(count);

        int x = 0;
        for (const synapsys::model::Reaction& r : std::as_const(reactions_)) {
            if (r.users.isEmpty()) continue;

            Chip chip;
            chip.key = r.key;
            chip.count = int(r.users.size());
            chip.mine = me_ != 0 && r.users.contains(me_);

            const int width = 8 + kChipEmoji + 5 + fm.horizontalAdvance(QString::number(chip.count)) + 9;
            chip.rect = QRect(x, 1, width, kChipHeight);
            chips_.append(chip);
            x += width + 6;
        }

        if (canReact_) {
            Chip add;
            add.rect = QRect(x, 1, 34, kChipHeight);
            chips_.append(add);
        }
    }

    QVector<synapsys::model::Reaction> reactions_;
    QVector<Chip> chips_;
    quint64 me_ = 0;
    bool canReact_ = false;
    QPoint pointer_{ -1, -1 };
};
