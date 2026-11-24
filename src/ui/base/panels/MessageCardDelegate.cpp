/**
 * @file MessageCardDelegate.cpp
 * @brief Implementation of MessageCardDelegate.h.
 * @author SashexSRB
 */

#include "MessageCardDelegate.h"

#include "src/prefs/DateTimeFormat.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/ui/base/rows/RowWash.h"

#include <QAbstractItemView>
#include <QCoreApplication>
#include <QPainter>
#include <QTextLayout>

#include <algorithm>

namespace synapsys::ui {

namespace {
    QString lineOf(const MessageRef& ref) { return ref.author + QLatin1Char(' ') + ref.text; }
}

bool layOutLines(QTextLayout& layout, int width, int ellipsis, int maxLines) {
    auto run = [&](bool roomForEllipsis) {
        layout.clearLayout();
        layout.beginLayout();
        int y = 0, end = 0;
        for (int lines = 0; lines < maxLines; ++lines) {
            QTextLine line = layout.createLine();
            if (!line.isValid()) break;
            line.setLineWidth(roomForEllipsis && lines == maxLines - 1 ? std::max(10, width - ellipsis) : width);
            line.setPosition(QPointF(0, y));
            y += qRound(line.height());
            end = line.textStart() + line.textLength();
        }
        layout.endLayout();
        return end < layout.text().size();
    };

    if (!run(false)) return false;
    run(true);
    return true;
}

QString cardWhen(const QDateTime& sent) {
    if (!sent.isValid()) return QString();
    const QDateTime local = sent.toLocalTime();
    const QDate today = QDate::currentDate();
    if (local.date() == today) return DateTimeFormat::instance().formatTime(local.time());
    if (local.date() == today.addDays(-1)) return QCoreApplication::translate("MessageCardDelegate", "label.yesterday");
    return DateTimeFormat::instance().formatDate(local.date());
}

MessageCardDelegate::MessageCardDelegate(int leastHead, int headGap, QObject* parent)
    : QStyledItemDelegate(parent), leastHead_(leastHead), headGap_(headGap) {}

QFont MessageCardDelegate::smallOf(const QFont& font) {
    return synapsys::theme::textFont(synapsys::theme::Text::Meta, font);
}

int MessageCardDelegate::headHeight(const QFont& font) const {
    return std::max(leastHead_, QFontMetrics(smallOf(font)).height());
}

QSize MessageCardDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const MessageRef* ref = refAt(index);
    if (!ref) return QSize(0, 0);
    const auto* view = qobject_cast<const QAbstractItemView*>(option.widget);
    const int width = std::max(80, option.rect.width() > 0 ? option.rect.width() : view ? view->viewport()->width() : 0);

    QTextLayout layout(lineOf(*ref), option.font);
    layOutLines(layout, width - 2 * kPad, QFontMetrics(option.font).horizontalAdvance(QStringLiteral("…")));
    const int lines = std::max(1, layout.lineCount());
    return QSize(width, kPad + headHeight(option.font) + headGap_ + lines * QFontMetrics(option.font).lineSpacing()
                        + footHeight() + kPad);
}

void MessageCardDelegate::paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const MessageRef* ref = refAt(index);
    if (!ref) return;
    const auto& colors = synapsys::theme::ThemeColors::instance();

    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);

    paintRowWash(p, option, kPad);

    const QRect area = option.rect.adjusted(kPad, kPad, -kPad, -kPad);
    const QFont meta = smallOf(option.font);
    const QFontMetrics metaMetrics(meta);
    const int head = headHeight(option.font);

    // A dot in the gutter beside the words, when the row says so.
    if (const QColor dot = dotAt(index); dot.isValid()) {
        p->setPen(Qt::NoPen);
        p->setBrush(dot);
        p->drawEllipse(QPointF(option.rect.left() + kPad / 2.0, area.top() + head / 2.0), 3, 3);
    }

    // The row's own at the right, then where and when, cut to what is left of the line.
    const int tag = paintTag(p, QRect(area.left(), area.top(), area.width(), head), index);
    QFont where = meta;
    where.setBold(true);
    const QString when = cardWhen(ref->sent).isEmpty() ? QString() : QStringLiteral(" · ") + cardWhen(ref->sent);
    const int room = std::max(0, area.width() - tag - 8 - metaMetrics.horizontalAdvance(when));
    const QString place = QFontMetrics(where).elidedText(ref->where, Qt::ElideRight, room);
    p->setFont(where);
    p->setPen(colors.color(QStringLiteral("text-primary")));
    p->drawText(QRect(area.left(), area.top(), room, head), Qt::AlignLeft | Qt::AlignVCenter, place);
    p->setFont(meta);
    p->setPen(colors.color(QStringLiteral("text-muted")));
    p->drawText(QRect(area.left() + QFontMetrics(where).horizontalAdvance(place), area.top(), area.width(), head),
                Qt::AlignLeft | Qt::AlignVCenter, when);

    // Who and what: the name bold, then the words, two lines at most.
    QTextLayout layout(lineOf(*ref), option.font);
    QTextCharFormat bold;
    bold.setFontWeight(QFont::Bold);
    bold.setForeground(colors.color(QStringLiteral("text-bright")));
    layout.setFormats({ QTextLayout::FormatRange{ 0, static_cast<int>(ref->author.size()), bold } });
    const bool cut = layOutLines(layout, area.width(), QFontMetrics(option.font).horizontalAdvance(QStringLiteral("…")));
    p->setPen(colors.color(QStringLiteral("text-primary")));
    const QPointF origin(area.left(), area.top() + head + headGap_);
    layout.draw(p, origin);
    if (cut && layout.lineCount() > 0) {
        const QTextLine last = layout.lineAt(layout.lineCount() - 1);
        p->setFont(option.font);
        p->drawText(QPointF(origin.x() + last.naturalTextWidth(), origin.y() + last.y() + last.ascent()), QStringLiteral("…"));
    }

    paintFoot(p, area, option);
    p->restore();
}

}
