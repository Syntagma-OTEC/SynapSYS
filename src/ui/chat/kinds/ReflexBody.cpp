#include "src/ui/chat/kinds/ReflexBody.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/chat/UiMessageDelegate.h"
#include "src/ui/chat/UiMessageModel.h"

#include <QPainter>
#include <QPainterPath>

namespace {
    constexpr int REFLEX_GAP = 6;       // between a reflex post's words and its card
    constexpr int REFLEX_CARD_W = 520;  // a reflex's card, at most
    constexpr int REFLEX_STRIP = 4;     // its colour down the left
    constexpr int REFLEX_BUTTON_H = 30;
    constexpr int REFLEX_MENU_W = 300;  // a reflex's dropdown of roles, at most

    /** @return A card's tone as a colour: the theme's where it has one. */
    QColor reflexTone(const QString& tone) {
        const auto& colors = synapsys::theme::ThemeColors::instance();
        if (tone == QLatin1String("red")) return colors.color(QStringLiteral("danger"));
        if (tone == QLatin1String("amber")) return colors.color(QStringLiteral("status-idle"));
        if (tone == QLatin1String("green")) return colors.color(QStringLiteral("status-online"));
        if (tone == QLatin1String("grey")) return colors.color(QStringLiteral("text-faint"));
        if (tone == QLatin1String("teal")) return QColor(0x2a, 0x9d, 0x8f);
        if (tone == QLatin1String("blue")) return QColor(0x3b, 0x82, 0xf6);
        if (tone == QLatin1String("purple")) return QColor(0x8b, 0x5c, 0xf6);
        return colors.color(QStringLiteral("accent"));
    }
}

int ReflexBody::top(const MessageLayout* layout, const QModelIndex& index) {
    // Nothing above the card when the post says everything in it.
    if (!layout || index.data(UiMessageModel::BodyRole).toString().trimmed().isEmpty()) return 0;
    return layout->size.height() + REFLEX_GAP;
}

ReflexBody::Geometry ReflexBody::geometry(const UiMessageDelegate& d, const QModelIndex& index, const QFont& font, int width) {
    Geometry g;
    const QJsonObject card = index.data(UiMessageModel::ReflexCardRole).toJsonObject();
    if (card.isEmpty() || width <= 0) return g;
    const auto* model = qobject_cast<const UiMessageModel*>(index.model());

    // A value's words as plain text: mentions and links by name, the escapes taken off.
    const auto plain = [model](QString text) {
        static const QRegularExpression person(QStringLiteral("<@([0-9]{1,20})>"));
        static const QRegularExpression role(QStringLiteral("<@&([0-9]{1,20})>"));
        static const QRegularExpression channel(QStringLiteral("<#([0-9]{1,20})>"));
        static const QRegularExpression escaped(QStringLiteral("\\\\([!-/:-@\\[-`{-~])"));
        const auto swap = [&](const QRegularExpression& re, QChar mark, auto nameOf) {
            QString out;
            int last = 0;
            for (auto it = re.globalMatch(text); it.hasNext();) {
                const auto m = it.next();
                out += text.mid(last, m.capturedStart() - last) + mark + nameOf(m.captured(1).toULongLong());
                last = m.capturedEnd();
            }
            text = out + text.mid(last);
        };
        swap(role, QLatin1Char('@'), [model](quint64 id) { return model ? model->context()->nameForRoleId(id) : QString(); });
        swap(person, QLatin1Char('@'), [model](quint64 id) { return model ? model->context()->nameForUserId(id) : QString(); });
        swap(channel, QLatin1Char('#'), [model](quint64 id) { return model ? model->context()->nameForChannelId(id) : QString(); });
        text.replace(escaped, QStringLiteral("\\1"));
        // Each drawn on one line: a break would garble it, a direction mark reorder it.
        return synapsys::text::withoutControls(text);
    };

    const QFont title = CardBody::titleFont(font);
    const QFont meta = CardBody::metaFont(font);
    const QFontMetrics fm(font), tfm(title), sfm(meta);
    int y = 0;

    // The card: a strip of its colour, a title, fields two across where they fit, a footer, a bar.
    if (card.value("style").toString() == QLatin1String("card")) {
        const int boxW = std::min(width, REFLEX_CARD_W);
        const int innerX = REFLEX_STRIP + CardBody::kPad;
        const int innerW = boxW - innerX - CardBody::kPad;
        int cy = CardBody::kPad;
        using Line = Geometry::Line;

        const QStringList titleLines = CardBody::wrapped(plain(card.value("title").toString()), title, innerW, 3);
        for (int i = 0; i < titleLines.size(); ++i)
            g.lines.append(Line{ QPoint(innerX, cy + i * tfm.lineSpacing()), titleLines[i], 1, QStringLiteral("text-bright") });
        cy += static_cast<int>(titleLines.size()) * tfm.lineSpacing() + (titleLines.isEmpty() ? 0 : 6);

        const QJsonArray fields = card.value("fields").toArray();
        const int columns = innerW >= 320 ? 2 : 1;
        const int columnW = (innerW - (columns - 1) * CardBody::kPad) / columns;
        for (int i = 0; i < fields.size(); i += columns) {
            int rowHeight = 0;
            for (int c = 0; c < columns && i + c < fields.size(); ++c) {
                const QJsonObject f = fields[i + c].toObject();
                const int x = innerX + c * (columnW + CardBody::kPad);
                const QString name = sfm.elidedText(plain(f.value("name").toString()), Qt::ElideRight, columnW);
                g.lines.append(Line{ QPoint(x, cy), name, 2, QStringLiteral("text-muted") });
                const QStringList value = CardBody::wrapped(plain(f.value("value").toString()), font, columnW, 4);
                for (int v = 0; v < value.size(); ++v)
                    g.lines.append(Line{ QPoint(x, cy + sfm.lineSpacing() + v * fm.lineSpacing()), value[v], 0,
                                         QStringLiteral("text-primary") });
                rowHeight = std::max(rowHeight, sfm.lineSpacing() + static_cast<int>(value.size()) * fm.lineSpacing());
            }
            cy += rowHeight + 8;
        }

        // A bar for a number out of another.
        const QJsonObject progress = card.value("progress").toObject();
        if (progress.value("max").toDouble() > 0) {
            g.share = std::clamp(progress.value("value").toDouble() / progress.value("max").toDouble(), 0.0, 1.0);
            g.bar = QRect(innerX, cy + 2, innerW, 6);
            const QString count = QStringLiteral("%1 / %2").arg(progress.value("value").toInteger()).arg(progress.value("max").toInteger());
            g.lines.append(Line{ QPoint(innerX, cy + 12), count, 2, QStringLiteral("text-muted") });
            cy += 12 + sfm.lineSpacing() + 4;
        }

        const QStringList footer = CardBody::wrapped(plain(card.value("footer").toString()), meta, innerW, 2);
        for (int i = 0; i < footer.size(); ++i)
            g.lines.append(Line{ QPoint(innerX, cy + i * sfm.lineSpacing()), footer[i], 2, QStringLiteral("text-muted") });
        cy += static_cast<int>(footer.size()) * sfm.lineSpacing();

        g.boxWidth = boxW;
        g.boxHeight = cy + CardBody::kPad - (fields.isEmpty() && footer.isEmpty() && g.bar.isNull() ? 6 : 0);
        g.tone = card.value("color").toString();
        y += g.boxHeight;
    }

    // A dropdown of roles: what this account holds of them, or what it says before anything is picked; greyed
    // for those it isn't for, and said so under it.
    const QJsonObject menu = card.value("menu").toObject();
    if (!menu.isEmpty()) {
        if (y > 0) y += REFLEX_GAP;
        QVector<quint64> who;
        for (const QJsonValue& r : menu.value("who").toArray()) who.append(r.toString().toULongLong());
        const bool may = who.isEmpty() || who.contains(1) || !d.mayPress_ || d.mayPress_(who);
        const QVector<quint64> held = d.heldRoles_ ? d.heldRoles_() : QVector<quint64>();
        QStringList picked;
        for (const QJsonValue& r : menu.value("roles").toArray())
            if (held.contains(r.toString().toULongLong()) && model) picked << model->context()->nameForRoleId(r.toString().toULongLong());
        const bool multiple = menu.value("multiple").toBool();
        QString shown;
        if (!picked.isEmpty())
            shown = picked.size() <= 2 ? picked.join(QStringLiteral(", "))
                                       : UiMessageDelegate::tr("label.menuPickedMore").arg(picked.mid(0, 2).join(QStringLiteral(", ")), QString::number(picked.size() - 2));
        else if (!menu.value("placeholder").toString().isEmpty()) shown = synapsys::text::withoutControls(menu.value("placeholder").toString());
        else shown = multiple ? UiMessageDelegate::tr("label.menuPickRoles") : UiMessageDelegate::tr("label.menuPickRole");

        g.menu = QRect(0, y, std::min(width, REFLEX_MENU_W), REFLEX_BUTTON_H + 4);
        g.menuEnabled = may;
        g.menuPicked = !picked.isEmpty();
        g.menuText = fm.elidedText(shown, Qt::ElideRight, g.menu.width() - 42);
        QString only;
        if (!may) {
            QStringList names;
            for (quint64 r : who)
                if (const QString name = model ? model->context()->nameForRoleId(r) : QString(); !name.isEmpty()) names << name;
            if (!names.isEmpty()) only = UiMessageDelegate::tr("label.onlyRoles").arg(names.join(QStringLiteral(", ")));
        }
        if (!only.isEmpty()) g.menuOnly = sfm.elidedText(only, Qt::ElideRight, width);

        y = g.menu.bottom() + 1;
        if (!only.isEmpty()) y += 4 + sfm.lineSpacing();
    }

    const QJsonArray buttons = card.value("buttons").toArray();
    const QJsonObject decided = card.value("decided").toObject();

    // Decided: who, with which button, and what the reflex noted, where the buttons were.
    if (!decided.isEmpty()) {
        if (y > 0) y += REFLEX_GAP;
        QStringList said;
        const int button = decided.value("button").toInt(-1);
        if (button >= 0 && button < buttons.size()) said << plain(buttons[button].toObject().value("label").toString());
        const QString by = model ? model->context()->nameForUserId(decided.value("by").toString().toULongLong()) : QString();
        if (!by.isEmpty()) said << by;
        const QString note = decided.value("note").toString().simplified();
        g.decided = CardBody::wrapped(QStringLiteral("✓ ") + (note.isEmpty() ? said.join(QStringLiteral(" · ")) : plain(note)), meta, width, 2);
        g.decidedTop = y;
        y += static_cast<int>(g.decided.size()) * sfm.lineSpacing();
        g.height = y;
        return g;
    }

    // Buttons in a row, wrapping; greyed for roles this account doesn't hold, and said so under them.
    if (!buttons.isEmpty()) {
        if (y > 0) y += REFLEX_GAP;
        int x = 0;
        int rowTop = y;
        QStringList onlyFor;
        for (const QJsonValue& v : buttons) {
            const QJsonObject b = v.toObject();
            const QString label = plain(b.value("label").toString());
            const int w = std::min(width, std::max(64, fm.horizontalAdvance(label) + 28));
            if (x > 0 && x + w > width) {
                x = 0;
                rowTop += REFLEX_BUTTON_H + 6;
            }
            QVector<quint64> roles;
            for (const QJsonValue& r : b.value("roles").toArray()) roles.append(r.toString().toULongLong());
            const bool may = roles.isEmpty() || !d.mayPress_ || d.mayPress_(roles);
            if (!may)
                for (quint64 r : roles)
                    if (const QString name = model ? model->context()->nameForRoleId(r) : QString(); !name.isEmpty() && !onlyFor.contains(name)) onlyFor << name;
            g.buttons.append(QRect(x, rowTop, w, REFLEX_BUTTON_H));
            g.enabled.append(may);
            g.labels.append(fm.elidedText(label, Qt::ElideRight, w - 20));
            g.styles.append(b.value("style").toString());
            x += w + 8;
        }
        y = rowTop + REFLEX_BUTTON_H;
        g.buttonsBottom = y;
        const QString only = onlyFor.isEmpty() ? QString() : UiMessageDelegate::tr("label.onlyRoles").arg(onlyFor.join(QStringLiteral(", ")));
        if (!only.isEmpty()) {
            g.buttonsOnly = sfm.elidedText(only, Qt::ElideRight, width);
            y += 4 + sfm.lineSpacing();
        }
    }
    g.height = y;
    return g;
}

void ReflexBody::draw(QPainter* painter, const Geometry& g, const QFont& font, int width, const QPoint& at, const QPoint& hover, bool open) {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QFont title = CardBody::titleFont(font);
    const QFont meta = CardBody::metaFont(font);
    const QFontMetrics sfm(meta);

    // The card, its lines where geometry() put them.
    if (g.boxWidth > 0) {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QRectF box(at.x() + 0.5, at.y() + 0.5, g.boxWidth - 1, g.boxHeight - 1);
        painter->setPen(QPen(colors.color(QStringLiteral("border")), 1));
        painter->setBrush(colors.surface(QStringLiteral("bg-elevated")));
        painter->drawRoundedRect(box, 8, 8);
        QPainterPath strip;
        strip.addRoundedRect(QRectF(at.x(), at.y(), REFLEX_STRIP + 8, g.boxHeight), 8, 8);
        QPainterPath clip;
        clip.addRect(QRectF(at.x(), at.y(), REFLEX_STRIP, g.boxHeight));
        painter->fillPath(strip.intersected(clip), reflexTone(g.tone));
        for (const Geometry::Line& line : g.lines) {
            const QFont& lineFont = line.font == 1 ? title : line.font == 2 ? meta : font;
            painter->setFont(lineFont);
            painter->setPen(colors.color(line.colour));
            const QFontMetrics lm(lineFont);
            painter->drawText(QRect(at.x() + line.at.x(), at.y() + line.at.y(), g.boxWidth - line.at.x() - CardBody::kPad, lm.lineSpacing()),
                              Qt::AlignLeft | Qt::AlignVCenter, line.text);
        }
        if (!g.bar.isNull()) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(colors.surface(QStringLiteral("hover-surface")));
            painter->drawRoundedRect(QRectF(g.bar.translated(at)), 3, 3);
            painter->setBrush(reflexTone(g.tone));
            painter->drawRoundedRect(QRectF(g.bar.translated(at)).adjusted(0, 0, -(1.0 - g.share) * g.bar.width(), 0), 3, 3);
        }
        painter->restore();
    }

    // The dropdown: lit under the pointer, in the accent while it is open.
    if (!g.menu.isNull()) {
        const bool may = g.menuEnabled;
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QRect r = g.menu.translated(at);
        const bool over = may && r.contains(hover);
        painter->setPen(QPen(colors.color(open ? QStringLiteral("accent") : over ? QStringLiteral("border-hover") : QStringLiteral("border")), 1));
        painter->setBrush(colors.color(may ? QStringLiteral("bg-elevated") : QStringLiteral("hover-surface")));
        painter->drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
        painter->setFont(font);
        painter->setPen(colors.color(!may ? QStringLiteral("text-disabled")
                                          : !g.menuPicked ? QStringLiteral("text-muted") : QStringLiteral("text-primary")));
        painter->drawText(r.adjusted(12, 0, -30, 0), Qt::AlignLeft | Qt::AlignVCenter, g.menuText);

        // The chevron, drawn: a font's arrow sits at its own height.
        const QPointF c(r.right() - 16, r.center().y() + 0.5);
        painter->setPen(QPen(colors.color(may ? QStringLiteral("text-muted") : QStringLiteral("text-disabled")), 1.6,
                             Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        if (open) painter->drawPolyline(QPolygonF{ c + QPointF(-4, 2), c + QPointF(0, -2), c + QPointF(4, 2) });
        else painter->drawPolyline(QPolygonF{ c + QPointF(-4, -2), c + QPointF(0, 2), c + QPointF(4, -2) });
        if (!g.menuOnly.isEmpty()) {
            painter->setFont(meta);
            painter->setPen(colors.color(QStringLiteral("text-muted")));
            painter->drawText(QRect(at.x(), r.bottom() + 5, width, sfm.lineSpacing()), Qt::AlignLeft | Qt::AlignVCenter, g.menuOnly);
        }
        painter->restore();
    }

    // Decided: who and how, where the buttons were.
    if (!g.decided.isEmpty()) {
        painter->save();
        painter->setFont(meta);
        painter->setPen(colors.color(QStringLiteral("text-muted")));
        for (int i = 0; i < g.decided.size(); ++i)
            painter->drawText(QRect(at.x(), at.y() + g.decidedTop + i * sfm.lineSpacing(), width, sfm.lineSpacing()),
                              Qt::AlignLeft | Qt::AlignVCenter, g.decided[i]);
        painter->restore();
    }

    if (g.buttons.isEmpty()) return;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setFont(font);
    for (int i = 0; i < g.buttons.size(); ++i) {
        const QRect r = g.buttons[i].translated(at);
        const QString& style = g.styles[i];
        const bool over = g.enabled[i] && r.contains(hover);
        QColor fill, pen = Qt::transparent, text;
        if (!g.enabled[i]) {
            fill = colors.surface(QStringLiteral("hover-surface"));
            text = colors.color(QStringLiteral("text-disabled"));
        } else if (style == QLatin1String("primary") || (style == QLatin1String("danger") && over)) {
            const bool danger = style == QLatin1String("danger");
            fill = colors.color(over && !danger ? QStringLiteral("accent-hover") : QStringLiteral("accent"));
            text = colors.color(QStringLiteral("selected-text"));
        } else {
            fill = style == QLatin1String("danger") ? QColor(Qt::transparent) : colors.surface(QStringLiteral("bg-panel"));
            pen = colors.color(over ? QStringLiteral("border-hover") : QStringLiteral("border"));
            text = colors.color(style == QLatin1String("danger") ? QStringLiteral("danger") : QStringLiteral("text-primary"));
        }
        painter->setPen(pen == Qt::transparent ? QPen(Qt::NoPen) : QPen(pen, 1));
        painter->setBrush(fill);
        painter->drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
        painter->setPen(text);
        painter->drawText(r.adjusted(10, 0, -10, 0), Qt::AlignCenter, g.labels[i]);
    }
    if (!g.buttonsOnly.isEmpty()) {
        painter->setFont(meta);
        painter->setPen(colors.color(QStringLiteral("text-muted")));
        painter->drawText(QRect(at.x(), at.y() + g.buttonsBottom + 4, width, sfm.lineSpacing()), Qt::AlignLeft | Qt::AlignVCenter,
                          g.buttonsOnly);
    }
    painter->restore();
}

const ReflexBody::Geometry* ReflexBody::measured(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index) {
    const int width = d.availableContentWidth(itemRect, index);
    MessageLayout* layout = d.layoutAt(index, width);
    if (!layout || layout->reflexHeight == 0) return nullptr;
    const auto* m = d.measureAt(layout, width);
    return m ? &m->reflex : nullptr;
}

QPoint ReflexBody::origin(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index) {
    const MessageLayout* layout = d.layoutAt(index, d.availableContentWidth(itemRect, index));
    return d.contentOrigin(d.bodyAt(itemRect, index), index) + QPoint(0, top(layout, index));
}

QRect ReflexBody::menuOnScreen(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index) {
    if (!index.isValid() || d.bulkModeActive_ || !index.data(UiMessageModel::ReflexCardRole).isValid()) return {};
    const Geometry* g = measured(d, itemRect, index);
    if (!g || g->menu.isNull() || !g->menuEnabled) return {};
    return g->menu.translated(origin(d, itemRect, index));
}

int ReflexBody::height(const UiMessageDelegate&, const MessageLayout* layout, const QModelIndex& index) const {
    return top(layout, index) + layout->reflexHeight;  // its words, then its card and buttons
}

void ReflexBody::paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, MessageLayout* layout) const {
    const QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
    const QPoint at = d.contentOrigin(option, index);
    if (top(layout, index) > 0)
        MessageDocument::paint(painter, layout->built, at, layout->style, d.revealedSpoilers_.value(messageId));
    const QPoint hover = index == d.hoveredIndex_ ? d.hoveredPos_ : QPoint(-1, -1);
    const bool open = !d.openMenu_.isEmpty() && messageId == d.openMenu_;
    const int width = d.availableContentWidth(option.rect, index);
    if (const auto* m = d.measureAt(layout, width))
        draw(painter, m->reflex, option.font, width, at + QPoint(0, top(layout, index)), hover, open);
}

QVector<QRect> ReflexBody::parts(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index) const {
    const Geometry* g = measured(d, itemRect, index);
    if (!g) return {};

    const QPoint at = origin(d, itemRect, index);
    QVector<QRect> parts{ g->menu.translated(at) };
    for (const QRect& r : g->buttons) parts << r.translated(at);
    return parts;
}

int ReflexBody::partAt(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const {
    if (!index.isValid() || d.bulkModeActive_ || !index.data(UiMessageModel::ReflexCardRole).isValid()) return -1;
    const Geometry* g = measured(d, itemRect, index);
    if (!g) return -1;

    // A button where it was painted, if this account may press it; else the dropdown.
    const QPoint at = pos - origin(d, itemRect, index);
    for (int i = 0; i < g->buttons.size(); ++i)
        if (g->buttons[i].contains(at)) return g->enabled[i] ? i : -1;
    return menuOnScreen(d, itemRect, index).contains(pos) ? kMenu : -1;
}

void ReflexBody::press(UiMessageDelegate& d, const QStyleOptionViewItem& row, const QModelIndex& index, int part) const {
    const QString id = index.data(UiMessageModel::MessageIdRole).toString();
    if (part != kMenu) emit d.reflexButtonClicked(id, part);
    else emit d.reflexMenuClicked(id, index.data(UiMessageModel::ReflexCardRole).toJsonObject().value("menu").toObject(),
                                  UiMessageDelegate::globalRect(row.widget, menuOnScreen(d, row.rect, index)));
}
