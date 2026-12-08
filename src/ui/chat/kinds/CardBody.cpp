#include "src/ui/chat/kinds/CardBody.h"

#include "src/content/CardText.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/ui/chat/UiMessageDelegate.h"
#include "src/ui/chat/UiMessageModel.h"

#include <QPainter>
#include <QPainterPath>

namespace {
    namespace cards = synapsys::model::cards;

    constexpr int ASK_W        = 440;  // a poll or a form, at most
    constexpr int ASK_OPTION_H = 34;   // one of a poll's options
    constexpr int ASK_OPTION_GAP = 6;
    constexpr int ASK_BUTTON_H = 30;   // a form's buttons

    QString closesIn(const QDateTime& at, const QDateTime& now) {
        const qint64 secs = std::max<qint64>(60, now.secsTo(at));
        if (secs < 60 * 60) return QCoreApplication::translate("UiMessageDelegate", "label.inMinutes").arg((secs + 59) / 60);
        if (secs < 48 * 60 * 60) return QCoreApplication::translate("UiMessageDelegate", "label.inHours").arg((secs + 3599) / 3600);
        return QCoreApplication::translate("UiMessageDelegate", "label.inDays").arg((secs + 86399) / 86400);
    }
}

QStringList CardBody::wrapped(const QString& text, const QFont& font, int width, int maxLines) {
    QStringList lines;
    if (text.isEmpty() || width <= 0) return lines;

    QString flat = text;
    flat.replace(QLatin1Char('\r'), QLatin1Char(' '));
    QTextLayout layout(flat, font);
    layout.beginLayout();
    for (;;) {
        QTextLine line = layout.createLine();
        if (!line.isValid()) break;
        line.setLineWidth(width);

        if (lines.size() == maxLines) {
            const QFontMetrics fm(font);
            lines.last() = fm.elidedText(lines.last() + QStringLiteral(" …"), Qt::ElideRight, width);
            break;
        }

        lines << flat.mid(line.textStart(), line.textLength()).trimmed();
    }

    layout.endLayout();
    return lines;
}

QFont CardBody::titleFont(QFont font) {
    font.setBold(true);
    return font;
}

QFont CardBody::metaFont(const QFont& font) {
    return synapsys::theme::textFont(synapsys::theme::Text::Meta, font);
}

bool CardBody::mayReadAnswers(const UiMessageDelegate& d, const QModelIndex& index) {
    const auto* model = qobject_cast<const UiMessageModel*>(index.model());
    const quint64 me = model ? model->context()->ownUserId() : 0;
    return d.canManageMessages_ || (me != 0 && index.data(UiMessageModel::UserIdRole).toULongLong() == me);
}

CardBody::Geometry CardBody::geometry(const UiMessageDelegate& d, const QModelIndex& index, const QFont& font, int width) {
    Geometry g;
    const QJsonObject card = index.data(UiMessageModel::CardRole).toJsonObject();
    if (card.isEmpty() || width <= 2 * CardBody::kPad + 40) return g;

    const QString kind = card["kind"].toString();
    const QJsonObject words = card["words"].toObject();
    const QJsonObject state = card["state"].toObject();
    g.width = std::min(width, ASK_W);
    const int inner = g.width - 2 * CardBody::kPad;
    const QFont title = CardBody::titleFont(font);
    const QFontMetrics tfm(title), fm(font), sfm(CardBody::metaFont(font));
    int y = CardBody::kPad;

    if (kind == cards::kPoll) {
        const cards::PollText t = synapsys::utils::cards::pollTextOf(words);
        g.title = wrapped(t.question.isEmpty() ? UiMessageDelegate::tr("label.pollUntitled") : t.question, title, inner, 4);
        g.titleTop = y;
        y += static_cast<int>(g.title.size()) * tfm.lineSpacing() + 10;

        const int options = std::clamp(state["options"].toInt(), 0, cards::kMaxPollOptions);
        for (int i = 0; i < options; ++i) {
            g.options.append(QRect(CardBody::kPad, y, inner, ASK_OPTION_H));
            y += ASK_OPTION_H + ASK_OPTION_GAP;
        }

        y += 4;
        g.footer = QRect(CardBody::kPad, y, inner, sfm.height());
        y += sfm.height() + CardBody::kPad;
    } else {
        const cards::FormText t = synapsys::utils::cards::formTextOf(words);
        g.title = wrapped(t.title.isEmpty() ? UiMessageDelegate::tr("label.formUntitled") : t.title, title, inner, 3);
        g.titleTop = y;
        y += static_cast<int>(g.title.size()) * tfm.lineSpacing();
        g.description = wrapped(t.description, font, inner, 4);
        if (!g.description.isEmpty()) {
            y += 4;
            g.descriptionTop = y;
            y += static_cast<int>(g.description.size()) * fm.lineSpacing();
        }

        y += 8;
        g.footer = QRect(CardBody::kPad, y, inner, sfm.height());
        y += sfm.height() + 10;

        const QString fill = state["answered"].toBool() ? UiMessageDelegate::tr("button.changeAnswers") : UiMessageDelegate::tr("button.fillIn");
        g.fill = QRect(CardBody::kPad, y, fm.horizontalAdvance(fill) + 28, ASK_BUTTON_H);
        if (mayReadAnswers(d, index)) {
            const QString read = UiMessageDelegate::tr("button.formAnswers").arg(state["responses"].toInt());
            g.answers = QRect(g.fill.right() + 9, y, fm.horizontalAdvance(read) + 28, ASK_BUTTON_H);
        }

        y += ASK_BUTTON_H + CardBody::kPad;
    }

    g.height = y;
    return g;
}

CardBody::Hit CardBody::hitAt(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index, const QPoint& pos) {
    Hit hit;
    if (!index.isValid() || d.bulkModeActive_ || !index.data(UiMessageModel::CardRole).isValid()) return hit;

    const QStyleOptionViewItem option = d.bodyAt(itemRect, index);

    const QPoint origin = d.contentOrigin(option, index);
    const int width = d.availableContentWidth(itemRect, index);
    const auto* measured = d.measureAt(d.layoutAt(index, width), width);
    const Geometry g = measured ? measured->card : geometry(d, index, d.lastFont_, width);
    if (g.height == 0) return hit;

    const QPoint at = pos - origin;
    const QJsonObject state = index.data(UiMessageModel::CardRole).toJsonObject()["state"].toObject();
    const bool closed = cards::isClosed(state, QDateTime::currentDateTimeUtc());

    for (int i = 0; i < g.options.size(); ++i)
        if (g.options[i].contains(at)) {
            if (!closed) { hit.kind = Hit::Option; hit.option = i; }
            // Closed, an option still says who chose it.
            else if (state["showVoters"].toBool()) { hit.kind = Hit::Option; hit.option = i; }
            return hit;
        }

    if (!closed && g.fill.contains(at)) hit.kind = Hit::Fill;
    else if (!g.answers.isNull() && g.answers.contains(at)) hit.kind = Hit::Answers;
    return hit;
}

void CardBody::paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, MessageLayout*) const {
    const QJsonObject card = index.data(UiMessageModel::CardRole).toJsonObject();
    const int width = d.availableContentWidth(option.rect, index);
    const auto* measured = d.measureAt(d.layoutAt(index, width), width);
    const Geometry g = measured ? measured->card : geometry(d, index, option.font, width);
    if (g.height == 0) return;
    const QJsonObject state = card["state"].toObject();
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const bool closed = cards::isClosed(state, now);
    const QPoint origin = d.contentOrigin(option, index);
    const bool rowHovered = index == d.hoveredIndex_ && !d.bulkModeActive_;
    const QPoint hover = d.hoveredPos_ - origin;
    const QFont title = CardBody::titleFont(option.font), meta = CardBody::metaFont(option.font);
    const QFontMetrics tfm(title), fm(option.font), sfm(meta);

    painter->save();
    painter->translate(origin);
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(colors.color(QStringLiteral("border")), 1));
    painter->setBrush(colors.surface(QStringLiteral("bg-elevated")));
    painter->drawRoundedRect(QRectF(0.5, 0.5, g.width - 1, g.height - 1), 10, 10);

    painter->setFont(title);
    painter->setPen(colors.color(QStringLiteral("text-bright")));
    for (int i = 0; i < g.title.size(); ++i)
        painter->drawText(QRect(CardBody::kPad, g.titleTop + i * tfm.lineSpacing(), g.width - 2 * CardBody::kPad, tfm.lineSpacing()),
                          Qt::AlignLeft | Qt::AlignVCenter, g.title[i]);

    QStringList footer;
    if (card["kind"].toString() == cards::kPoll) {
        const cards::PollText words = synapsys::utils::cards::pollTextOf(card["words"].toObject());
        const QJsonArray counts = state["counts"].toArray();
        const int voters = std::max(0, state["voters"].toInt());

        int most = 0;
        for (const QJsonValue& v : counts) most = std::max(most, v.toInt());
        QSet<int> mine;
        for (const QJsonValue& v : state["mine"].toArray()) mine.insert(v.toInt(-1));
        const bool multiple = state["multiple"].toBool();

        for (int i = 0; i < g.options.size(); ++i) {
            const QRect r = g.options[i];
            const int count = std::max(0, counts.at(i).toInt());
            const bool own = mine.contains(i);
            const bool over = rowHovered && !closed && r.contains(hover);

            // The row, filled as far as its share of the voters.
            painter->setPen(QPen(colors.color(own ? QStringLiteral("accent") : over ? QStringLiteral("border-hover")
                                                                                   : QStringLiteral("border")), 1));
            painter->setBrush(colors.surface(QStringLiteral("bg-panel")));
            painter->drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);

            if (voters > 0 && count > 0) {
                QColor fill = colors.color(QStringLiteral("accent"));
                fill.setAlpha(own ? 110 : (count == most ? 70 : 45));
                const qreal share = std::clamp(static_cast<qreal>(count) / voters, 0.0, 1.0);
                painter->setPen(Qt::NoPen);
                painter->setBrush(fill);
                QPainterPath clip;
                clip.addRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 6, 6);
                painter->save();
                painter->setClipPath(clip);
                painter->drawRect(QRectF(r.left() + 1, r.top() + 1, (r.width() - 2) * share, r.height() - 2));
                painter->restore();
            }

            // A round mark for one pick, a square for several; filled when it is this account's.
            const QRectF mark(r.left() + 10, r.center().y() - 7 + 0.5, 14, 14);
            painter->setPen(QPen(colors.color(own ? QStringLiteral("accent") : QStringLiteral("text-muted")), 1.5));
            painter->setBrush(own ? colors.color(QStringLiteral("accent")) : QColor(Qt::transparent));
            if (multiple) painter->drawRoundedRect(mark, 3, 3);
            else          painter->drawEllipse(mark);

            if (own) {
                painter->setPen(QPen(colors.color(QStringLiteral("selected-text")), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter->drawPolyline(QPolygonF{ mark.center() + QPointF(-3.5, 0), mark.center() + QPointF(-1, 2.6),
                                                 mark.center() + QPointF(3.8, -2.8) });
            }

            const QString figures = voters > 0 ? UiMessageDelegate::tr("label.pollShare").arg(count).arg(qRound(100.0 * count / voters))
                                               : QString::number(count);
            painter->setFont(meta);
            painter->setPen(colors.color(QStringLiteral("text-muted")));
            const int figuresWidth = sfm.horizontalAdvance(figures);
            painter->drawText(QRect(r.right() - 10 - figuresWidth, r.top(), figuresWidth, r.height()),
                              Qt::AlignRight | Qt::AlignVCenter, figures);

            painter->setFont(option.font);
            painter->setPen(colors.color(QStringLiteral("text-primary")));
            const QString label = i < words.options.size() && !words.options[i].isEmpty() ? words.options[i]
                                                                                            : UiMessageDelegate::tr("label.pollOptionNumber").arg(i + 1);
            const int left = static_cast<int>(mark.right()) + 9;
            const int room = std::max(0, r.right() - 18 - figuresWidth - left);
            painter->drawText(QRect(left, r.top(), room, r.height()), Qt::AlignLeft | Qt::AlignVCenter,
                              fm.elidedText(label, Qt::ElideRight, room));
        }

        footer << UiMessageDelegate::tr("label.pollVoters").arg(voters);
        if (!mine.isEmpty()) {
            QStringList picked;
            for (int i : std::as_const(mine)) if (i >= 0 && i < words.options.size()) picked << words.options[i];
            if (!picked.isEmpty()) footer << UiMessageDelegate::tr("label.pollYouVoted").arg(picked.join(QStringLiteral(", ")));
        }

        footer << (state["showVoters"].toBool() ? UiMessageDelegate::tr("label.pollVisible") : UiMessageDelegate::tr("label.pollAnonymous"));
    } else {
        painter->setFont(option.font);
        painter->setPen(colors.color(QStringLiteral("text-muted")));
        for (int i = 0; i < g.description.size(); ++i)
            painter->drawText(QRect(CardBody::kPad, g.descriptionTop + i * fm.lineSpacing(), g.width - 2 * CardBody::kPad, fm.lineSpacing()),
                              Qt::AlignLeft | Qt::AlignVCenter, g.description[i]);

        footer << UiMessageDelegate::tr("label.formQuestions").arg(state["questions"].toArray().size())
               << UiMessageDelegate::tr("label.formResponses").arg(std::max(0, state["responses"].toInt()));
        if (state["answered"].toBool()) footer << UiMessageDelegate::tr("label.formAnswered");

        // Fill in: the accent while it takes answers.
        const bool overFill = rowHovered && !closed && g.fill.contains(hover);
        painter->setPen(Qt::NoPen);
        QColor fill = colors.color(closed ? QStringLiteral("hover-surface") : overFill ? QStringLiteral("accent-hover")
                                                                                       : QStringLiteral("accent"));
        painter->setBrush(fill);
        painter->drawRoundedRect(QRectF(g.fill), 7, 7);
        painter->setPen(colors.color(closed ? QStringLiteral("text-disabled") : QStringLiteral("selected-text")));
        painter->drawText(g.fill, Qt::AlignCenter, state["answered"].toBool() ? UiMessageDelegate::tr("button.changeAnswers") : UiMessageDelegate::tr("button.fillIn"));

        if (!g.answers.isNull()) {
            const bool overAnswers = rowHovered && g.answers.contains(hover);
            painter->setPen(QPen(colors.color(overAnswers ? QStringLiteral("border-hover") : QStringLiteral("border")), 1));
            painter->setBrush(colors.surface(QStringLiteral("bg-panel")));
            painter->drawRoundedRect(QRectF(g.answers).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
            painter->setPen(colors.color(QStringLiteral("text-primary")));
            painter->drawText(g.answers, Qt::AlignCenter, UiMessageDelegate::tr("button.formAnswers").arg(std::max(0, state["responses"].toInt())));
        }
    }

    // When it stops taking answers.
    const QDateTime closesAt = QDateTime::fromString(state["closesAt"].toString(), Qt::ISODateWithMs);
    if (closed) footer << (card["kind"].toString() == cards::kPoll ? UiMessageDelegate::tr("label.pollClosed") : UiMessageDelegate::tr("label.formClosed"));
    else if (closesAt.isValid()) footer << UiMessageDelegate::tr("label.closesIn").arg(closesIn(closesAt, now));

    painter->setFont(meta);
    painter->setPen(colors.color(QStringLiteral("text-faint")));
    painter->drawText(g.footer, Qt::AlignLeft | Qt::AlignVCenter,
                      sfm.elidedText(footer.join(QStringLiteral(" · ")), Qt::ElideRight, g.footer.width()));
    painter->restore();
}

int CardBody::height(const UiMessageDelegate&, const MessageLayout* layout, const QModelIndex&) const {
    return layout->cardHeight;  // a card is all a card's message says
}

QVector<QRect> CardBody::parts(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index) const {
    const int width = d.availableContentWidth(itemRect, index);
    const auto* m = d.measureAt(d.layoutAt(index, width), width);
    if (!m) return {};

    const QPoint origin = d.contentOrigin(d.bodyAt(itemRect, index), index);
    QVector<QRect> parts{ m->card.fill.translated(origin), m->card.answers.translated(origin) };
    for (const QRect& r : m->card.options) parts << r.translated(origin);
    return parts;
}

int CardBody::partAt(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const {
    const Hit hit = hitAt(d, itemRect, index, pos);
    return hit.kind == Hit::Option ? hit.option : hit.kind == Hit::Fill ? kFill : hit.kind == Hit::Answers ? kAnswers : -1;
}

void CardBody::press(UiMessageDelegate& d, const QStyleOptionViewItem&, const QModelIndex& index, int part) const {
    if (part == kFill) emit d.formFillClicked(index);
    else if (part == kAnswers) emit d.formAnswersClicked(index);
    else emit d.pollOptionClicked(index, part);
}
